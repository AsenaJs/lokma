/**
 * What `src/lokma/cut` needs to make a smaller runtime out of the finished one: every section that the linker placed, and
 * every reference from one to another. The trimmable link calls `writeCutTables` while the objects compiled from bitcode
 * are still there. The strip step puts the tables behind the end of the stripped executable, where no header names them.
 *
 * The references are those of the object files, not the ones that `--emit-relocs` writes: only an object says to which
 * section a reference belongs when its address lies outside of it. Each one is computed and compared with the bytes that
 * the linker wrote, and one that differs fails the build.
 */
import { spawnSync } from "node:child_process";
import { closeSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { zstdCompressSync, constants } from "node:zlib";
import type { Config } from "../config.ts";
import { BuildError } from "../error.ts";
import { ArchiveCache, splitArchivePath, type ArchiveMember } from "../trim/archive.ts";
import { readAt, stringAt } from "../trim/binary-reader.ts";
import { openElf, type ElfFile, type SectionHeader } from "../trim/elf-file.ts";
import { foldedSections } from "../trim/elf-objects.ts";
import type { SectionGraph } from "../trim/graph.ts";
import type { Link, Linker } from "../trim/linker.ts";
import { Demangler } from "../trim/report.ts";
import { Arm64, holdsLowBits, isForThreadLocal, lowBitsIn, pageIn, targetIn, waysWithoutReference } from "./cut-arm64.ts";
import { plainName, readMachOTables } from "./cut-macho.ts";
import { lostPlaces, SettledPlaces } from "./cut-places.ts";
import { buildRules, type Rules } from "./cut-rules.ts";
import { distancesIn } from "./cut-text.ts";
import { tablesOf } from "./link-inputs.ts";
import { MachOImage } from "./macho-image.ts";

const tablesVersion = 5;
const magic = "LOKMACUT";
const trailerBytes = 32;
const compressionLevel = 19;
const maxListedFailures = 20;
const codeSections = new Set([".init", ".text", ".fini", ".plt"]);

/** How a place refers to its target. The numbers are those of `ReferenceKind` in `src/lokma/cut/tables.rs`. */
export const Kind = {
  /** Eight bytes with the address of the target. */
  Absolute64: 0,
  /** Four bytes with the address of the target. */
  Absolute32: 1,
  /** Four bytes with the distance from the place to the target. */
  Relative32: 2,
  /** Four bytes with the distance to a place that keeps its address, as the entry of the global offset table for the target does. */
  ToUnmoved32: 3,
  /** A mark: the source needs the target, and no byte says so. */
  Mark: 4,
  /** A branch or a call of arm64. This and what follows stands in one instruction (`src/lokma/cut/arm64.rs`). */
  Branch26: 5,
  /** ADRP: the page of the address that lies `addend` bytes behind the start of the target. */
  Page21: 6,
  /** An addition, a load or a store with the 12 bits of the address below its page. */
  Offset12: 7,
  /** A branch under a condition. */
  Branch19: 8,
  /** A branch that tests one bit. */
  Branch14: 9,
  /** ADR. */
  Adr21: 10,
  /** A load from an address that is near. */
  Literal19: 11,
  /** ADRP with the page of a place that keeps its address. The 12 bits below need no reference. */
  ToUnmovedPage21: 12,
} as const;

export type Kind = (typeof Kind)[keyof typeof Kind];

export interface Reference {
  offset: number;
  kind: Kind;
  target: number;
  /** Of a `Page21`: how far behind the start of the target the address lies whose page the instruction has. */
  addend?: number;
  /**
   * Of a mark: the name that it refers to, and the number that it adds. The name says more than the target, since the
   * linker makes one section of two that are equal.
   */
  mark?: { name: string; number: number };
}

/** The bytes of the executable by their addresses. `flags` are those of ELF: 1 can be written, 4 is code. */
export interface LinkedBytes {
  at(address: number): { address: number; flags: number; bytes: Buffer | undefined } | undefined;
}

interface LoadedSection extends SectionHeader {
  bytes: Buffer | undefined;
}

const X64 = {
  None: 0,
  Absolute64: 1,
  Pc32: 2,
  Plt32: 4,
  GotPcRel: 9,
  Absolute32: 10,
  Absolute32Signed: 11,
  TlsGd: 19,
  TlsLd: 20,
  DtpOff32: 21,
  GotTpOff: 22,
  TpOff32: 23,
  GotPcRelX: 41,
  RexGotPcRelX: 42,
} as const;

/** The dynamic relocation that writes the address of a symbol into an entry of the global offset table, on x64 and arm64. */
const globalData = [6, 1025];

/**
 * A reference to the table of addresses that is not one for an entry: a cut would not know what its reader needs, and lets go what an
 * entry leads to when no reader of the entry stays.
 */
const insideOfTable = "it leads into the table of addresses itself";

/** The names that the linker can take for `name`: `--wrap` and versions of symbols give a name another definition. */
const spellingsOf = (name: string) => [
  name,
  "__wrap_" + name,
  name.replace(/^__real_/, ""),
  name.replace(/@.*$/, ""),
];

/** The linked executable: the bytes at an address, and the addresses of a name. */
export class Linked {
  readonly sections: LoadedSection[];
  /**
   * The symbol whose address the dynamic linker writes into an entry of the global offset table, by the address of the
   * entry. It can still be in the executable, and has a value then: a variable of a library that was copied into it.
   */
  readonly filledByLoader = new Map<number, { name: string; value: number }>();
  readonly #addresses = new Map<string, number[]>();

  constructor(elf: ElfFile, path: string) {
    this.sections = elf.sections
      .filter(section => (section.flags & 2) !== 0 && section.size > 0 && section.name !== ".tbss")
      .map(section => ({
        ...section,
        bytes: section.type === 8 ? undefined : readAt(elf.fd, section.offset, section.size),
      }));
    const table = elf.sections.find(section => section.type === 2);
    if (table === undefined) throw new BuildError(`${path} has no symbol table`);
    const symbols = readAt(elf.fd, table.offset, table.size);
    const strings = readAt(elf.fd, elf.sections[table.link]!.offset, elf.sections[table.link]!.size);
    for (let at = 24; at < symbols.length; at += 24) {
      const type = symbols[at + 4]! & 15;
      if (symbols.readUInt16LE(at + 6) === 0 || type === 3 || type === 4 || type === 6) continue;
      const name = stringAt(strings, symbols.readUInt32LE(at));
      const address = Number(symbols.readBigUInt64LE(at + 8));
      const list = this.#addresses.get(name);
      if (list === undefined) this.#addresses.set(name, [address]);
      else if (!list.includes(address)) list.push(address);
    }
    const relocations = elf.sections.find(section => section.name === ".rela.dyn");
    const exported = elf.sections.find(section => section.type === 11);
    if (relocations === undefined || exported === undefined) return;
    const entries = readAt(elf.fd, relocations.offset, relocations.size);
    const values = readAt(elf.fd, exported.offset, exported.size);
    const names = readAt(elf.fd, elf.sections[exported.link]!.offset, elf.sections[exported.link]!.size);
    for (let at = 0; at < entries.length; at += 24) {
      if (!globalData.includes(entries.readUInt32LE(at + 8))) continue;
      const symbol = entries.readUInt32LE(at + 12) * 24;
      const name = stringAt(names, values.readUInt32LE(symbol));
      const value = Number(values.readBigUInt64LE(symbol + 8));
      this.filledByLoader.set(Number(entries.readBigUInt64LE(at)), { name, value });
    }
  }

  named(name: string): LoadedSection | undefined {
    return this.sections.find(section => section.name === name);
  }

  at(address: number): LoadedSection | undefined {
    return this.sections.find(section => address >= section.address && address < section.address + section.size);
  }

  /** The addresses that a reference to `name` can have. */
  addressesOf(name: string): number[] {
    return spellingsOf(name).flatMap(spelling => this.#addresses.get(spelling) ?? []);
  }
}

interface ObjectSymbols {
  section: (symbol: number) => number;
  value: (symbol: number) => number;
  isLocal: (symbol: number) => boolean;
  isWeak: (symbol: number) => boolean;
  name: (symbol: number) => string;
}

function readSymbols(elf: ElfFile): ObjectSymbols | undefined {
  const table = elf.sections.find(section => section.type === 2);
  if (table === undefined) return undefined;
  const symbols = readAt(elf.fd, table.offset, table.size);
  const strings = readAt(elf.fd, elf.sections[table.link]!.offset, elf.sections[table.link]!.size);
  const extended = elf.sections.find(section => section.type === 18);
  const wide = extended && readAt(elf.fd, extended.offset, extended.size);
  return {
    section(symbol) {
      const section = symbols.readUInt16LE(symbol * 24 + 6);
      if (section === 0xffff && wide !== undefined) return wide.readUInt32LE(symbol * 4);
      return section >= 0xff00 ? 0 : section;
    },
    value: symbol => Number(symbols.readBigUInt64LE(symbol * 24 + 8)),
    isLocal: symbol => symbols[symbol * 24 + 4]! >> 4 === 0,
    isWeak: symbol => symbols[symbol * 24 + 4]! >> 4 === 2,
    name: symbol => stringAt(strings, symbols.readUInt32LE(symbol * 24)),
  };
}

/** Collects what a build has to know before it may trust the tables. */
export class Failures {
  readonly #lines: string[] = [];
  #count = 0;

  add(line: string): void {
    this.#count++;
    if (this.#lines.length < maxListedFailures) this.#lines.push(line);
  }

  throwIfAny(): void {
    if (this.#count === 0) return;
    throw new BuildError(
      `${this.#count} references of the runtime or sections of the runtime are not understood:\n${this.#lines.join("\n")}`,
    );
  }
}

const hex = (address: number) => "0x" + address.toString(16);

class TableBuilder {
  readonly references: Reference[][];
  readonly failures = new Failures();
  readonly #graph: SectionGraph;
  readonly #linked: Linked;
  readonly #folded: Map<string, string>;
  readonly #nodesBySection = new Map<string, number[]>();
  readonly #table: LoadedSection | undefined;
  /** For every entry of the global offset table that code reads, the section whose address it has. */
  readonly #targetOfEntry = new Map<number, number>();
  readonly #isRead: Uint8Array;
  /** The places of the objects that need no reference. */
  readonly settled = new SettledPlaces();
  /** How often the address of a name said which section it is in, and the names that this section does not have. */
  readonly foundByAddress = { count: 0, others: new Map<string, number>() };

  constructor(graph: SectionGraph, linked: Linked, folded: Map<string, string>) {
    this.#graph = graph;
    this.#linked = linked;
    this.#folded = folded;
    this.#table = linked.named(".got");
    this.#isRead = new Uint8Array(graph.count);
    this.references = Array.from({ length: graph.count }, () => []);
    for (let node = 0; node < graph.count; node++) {
      const key = graph.object[node]! + "\0" + graph.section[node]!;
      const list = this.#nodesBySection.get(key);
      if (list === undefined) this.#nodesBySection.set(key, [node]);
      else list.push(node);
    }
  }

  nodeAt(address: number): number {
    const { address: starts, size, count } = this.#graph;
    let low = 0;
    let high = count - 1;
    while (low < high) {
      const middle = (low + high + 1) >> 1;
      if (starts[middle]! <= address) low = middle;
      else high = middle - 1;
    }
    return address >= starts[low]! && address < starts[low]! + size[low]! ? low : -1;
  }

  /** The node of each section of an object. Sections of one name are told apart by size and by where the linker keeps their order. */
  #nodesOf(object: string, sections: SectionHeader[]): Int32Array {
    const { size } = this.#graph;
    const nodes = new Int32Array(sections.length).fill(-1);
    const indexesOf = new Map<string, number[]>();
    sections.forEach((section, index) => {
      if ((section.flags & 2) === 0 || section.size === 0) return;
      const list = indexesOf.get(section.name);
      if (list === undefined) indexesOf.set(section.name, [index]);
      else list.push(index);
    });
    for (const [name, indexes] of indexesOf) {
      const placed = [...(this.#nodesBySection.get(object + "\0" + name) ?? [])];
      const folded = this.#nodesBySection.get(this.#folded.get(object + "\0" + name) ?? "")?.[0];
      for (const index of indexes) {
        const at = placed.findIndex(node => size[node] === sections[index]!.size);
        if (at >= 0) nodes[index] = placed.splice(at, 1)[0]!;
        else if (folded !== undefined && size[folded] === sections[index]!.size) nodes[index] = folded;
      }
    }
    return nodes;
  }

  readObject(object: string, elf: ElfFile): void {
    const { sections, fd } = elf;
    const nodes = this.#nodesOf(object, sections);
    for (const node of nodes) if (node >= 0) this.#isRead[node] = 1;
    const symbols = readSymbols(elf);
    if (symbols === undefined) return;
    for (const section of sections) {
      if (section.type !== 4) continue;
      const source = nodes[section.info]!;
      if (source < 0 || this.#isFoldedAway(object, sections[section.info]!, source)) continue;
      const relocations = readAt(fd, section.offset, section.size);
      if (this.references[source]!.length === 0)
        this.#readRelocations(object, source, relocations, symbols, nodes, sections);
      this.#checkPlaces(source, relocations);
    }
  }

  /** Every place of a section that its object leaves to the linker has a reference, or a reason why it needs none. */
  #checkPlaces(source: number, relocations: Buffer): void {
    const start = this.#graph.address[source]!;
    const offsets: number[] = [];
    for (let at = 0; at < relocations.length; at += 24)
      if (relocations.readUInt32LE(at + 8) !== X64.None) offsets.push(Number(relocations.readBigUInt64LE(at)));
    const known = { references: this.references[source]!, settled: this.settled, before: this.#graph.isArm64 ? 0 : 1 };
    for (const offset of lostPlaces(offsets, start, known))
      this.failures.add(`${this.#describe(source)} + ${hex(offset)} is left to the linker, and no reference says so`);
  }

  #isFoldedAway(object: string, section: SectionHeader, node: number): boolean {
    return this.#graph.object[node] !== object || this.#graph.section[node] !== section.name;
  }

  #readRelocations(
    object: string,
    source: number,
    relocations: Buffer,
    symbols: ObjectSymbols,
    nodes: Int32Array,
    sections: SectionHeader[],
  ): void {
    if (this.#graph.isArm64) return this.#readRelocationsOfArm64(object, source, relocations, symbols, nodes, sections);
    const { address: starts } = this.#graph;
    const start = starts[source]!;
    const output = this.#linked.at(start);
    const bytes = output?.bytes;
    if (output === undefined || bytes === undefined) return this.failures.add(`${this.#describe(source)} has no bytes`);
    const base = start - output.address;
    const list = this.references[source]!;
    let isAfterThreadLocal = false;
    for (let at = 0; at < relocations.length; at += 24) {
      const offset = Number(relocations.readBigUInt64LE(at));
      const type = relocations.readUInt32LE(at + 8);
      const symbol = relocations.readUInt32LE(at + 12);
      const addend = Number(relocations.readBigInt64LE(at + 16));
      const place = start + offset;
      const fail = (reason: string) =>
        this.failures.add(
          `${this.#describe(source)} + ${hex(offset)}, type ${type}, ${symbols.name(symbol) || sections[symbols.section(symbol)]?.name} ${addend}: ${reason}`,
        );
      const isCallForThreadLocal = isAfterThreadLocal && symbols.name(symbol) === "__tls_get_addr";
      isAfterThreadLocal = type === X64.TlsGd || type === X64.TlsLd;
      if (isCallForThreadLocal) {
        this.settled.note(place, "the linker wrote other instructions for a thread local");
        continue;
      }
      if (type === X64.DtpOff32 || type === X64.TpOff32) {
        this.settled.note(place, "a distance in the memory of a thread");
        continue;
      }
      if (isAfterThreadLocal) {
        if (this.#isInTable(place + 4 + bytes.readInt32LE(base + offset)))
          fail("a call for a thread local that was kept");
        else if (type === X64.TlsGd && this.#isInTable(place + 12 + bytes.readInt32LE(base + offset + 8)))
          fail("a thread local that became initial-exec");
        else this.settled.note(place, "the linker wrote other instructions for a thread local");
        continue;
      }
      if (type === X64.GotTpOff) {
        if (this.#isInTable(place + 4 + bytes.readInt32LE(base + offset)))
          list.push({ offset, kind: Kind.ToUnmoved32, target: source });
        else this.settled.note(place, "the linker wrote other instructions for a thread local");
        continue;
      }
      const candidates = this.#addressesOf(symbol, symbols, nodes);
      const known = this.#targetOf(symbol, symbols, nodes);
      const matches = (address: number) =>
        candidates.length > 0
          ? candidates.includes(address) || this.#linked.at(address)?.name === ".plt"
          : this.#linked.at(address)?.name === ".plt" || this.#isUnmoved(address);
      const targetAt = (address: number) =>
        known >= 0 && this.#touches(known, address) ? known : this.#nodeOfName(symbols.name(symbol), address);
      const add = (kind: Kind, address: number, where = offset) => {
        if (this.#isInTable(address)) return fail(insideOfTable);
        const target = targetAt(address);
        if (target >= 0) list.push({ offset: where, kind, target });
        else if (!this.#isUnmoved(address)) fail(`no section at ${hex(address)}`);
        else if (kind === Kind.Relative32) list.push({ offset: where, kind: Kind.ToUnmoved32, target: source });
        else this.settled.note(place, "it leads to what never moves");
      };
      switch (type) {
        case X64.None: {
          if (symbol === 0) break;
          let target = known;
          if (target < 0 && new Set(candidates).size === 1) target = this.nodeAt(candidates[0]!);
          if (target >= 0)
            list.push({ offset, kind: Kind.Mark, target, mark: { name: symbols.name(symbol), number: addend } });
          else fail(`a mark needs one section, the name is at [${[...new Set(candidates)].map(hex)}]`);
          break;
        }
        case X64.Absolute64:
        case X64.Absolute32:
        case X64.Absolute32Signed: {
          const value =
            type === X64.Absolute64
              ? Number(bytes.readBigInt64LE(base + offset))
              : type === X64.Absolute32
                ? bytes.readUInt32LE(base + offset)
                : bytes.readInt32LE(base + offset);
          const address = value - addend;
          const kind = type === X64.Absolute64 ? Kind.Absolute64 : Kind.Absolute32;
          if (matches(address)) add(kind, address);
          else if (this.#isMerged(value, sections[symbols.section(symbol)]!))
            list.push({ offset, kind, target: this.nodeAt(value) });
          else if (address !== 0 || candidates.length > 0)
            fail(`stands for ${hex(address)}, expected ${candidates.map(hex)}`);
          else this.settled.note(place, "the name is not there");
          break;
        }
        case X64.Pc32:
        case X64.Plt32: {
          const value = place + bytes.readInt32LE(base + offset);
          const address = value - addend;
          if (matches(address)) add(Kind.Relative32, address);
          else if (this.#isMerged(value + 4, sections[symbols.section(symbol)]!))
            list.push({ offset, kind: Kind.Relative32, target: this.nodeAt(value + 4) });
          else fail(`stands for ${hex(address)}, expected ${candidates.map(hex)}`);
          break;
        }
        case X64.GotPcRel:
        case X64.GotPcRelX:
        case X64.RexGotPcRelX: {
          const value = place + 4 + bytes.readInt32LE(base + offset);
          const entry = place + bytes.readInt32LE(base + offset) - addend;
          if (this.#isInTable(entry)) {
            const table = this.#table!;
            let held = Number(table.bytes!.readBigUInt64LE(entry - table.address));
            const filled = held === 0 ? this.#linked.filledByLoader.get(entry) : undefined;
            if (filled !== undefined && !spellingsOf(symbols.name(symbol)).includes(filled.name))
              fail(`the dynamic linker writes the address of ${filled.name} into the table`);
            if (held === 0 && filled === undefined && !symbols.isWeak(symbol)) fail("nothing fills its entry of the table");
            if (candidates.length > 0) held ||= filled?.value ?? 0;
            let target = -1;
            if (matches(held)) {
              target = targetAt(held);
              if (target < 0 && !this.#isUnmoved(held)) fail(`no section at ${hex(held)}, which the table holds`);
            } else if (held !== 0 || candidates.length > 0) {
              fail(`the table holds ${hex(held)}, expected ${candidates.map(hex)}`);
            }
            list.push({ offset, kind: Kind.ToUnmoved32, target: target >= 0 ? target : source });
            if (target >= 0) this.#noteReader(entry, target, fail);
          } else if (matches(value)) add(Kind.Relative32, value);
          else if (matches(bytes.readUInt32LE(base + offset))) add(Kind.Absolute32, bytes.readUInt32LE(base + offset));
          else if (matches(value - 1 + bytes.readInt32LE(base + offset - 1) - bytes.readInt32LE(base + offset)))
            add(Kind.Relative32, place + 3 + bytes.readInt32LE(base + offset - 1), offset - 1);
          else fail(`neither the table nor ${candidates.map(hex)}`);
          break;
        }
        default:
          fail("this type is not known");
      }
    }
  }

  /**
   * As above, for arm64. An address that two instructions hold is known when the page of the one and the last bits of the
   * other are those of one place that the symbol can have. Where the linker has put equal texts together, only both
   * instructions together say where the text lies: those of one section with the same symbol and the same addend.
   */
  #readRelocationsOfArm64(
    object: string,
    source: number,
    relocations: Buffer,
    symbols: ObjectSymbols,
    nodes: Int32Array,
    sections: SectionHeader[],
  ): void {
    const start = this.#graph.address[source]!;
    const output = this.#linked.at(start);
    const bytes = output?.bytes;
    if (output === undefined || bytes === undefined) return this.failures.add(`${this.#describe(source)} has no bytes`);
    const base = start - output.address;
    const list = this.references[source]!;
    const entries = Array.from({ length: relocations.length / 24 }, (_, index) => ({
      offset: Number(relocations.readBigUInt64LE(index * 24)),
      type: relocations.readUInt32LE(index * 24 + 8),
      symbol: relocations.readUInt32LE(index * 24 + 12),
      addend: Number(relocations.readBigInt64LE(index * 24 + 16)),
    }));
    const wordAt = (offset: number) => bytes.readUInt32LE(base + offset);
    const isPage = (type: number) => type === Arm64.Page21 || type === Arm64.Page21NoCheck;
    const keyOf = ({ symbol, addend }: { symbol: number; addend: number }) => `${symbol} ${addend}`;
    const pages = new Map<string, Set<number>>();
    const lows = new Map<string, Set<number>>();
    for (const entry of entries) {
      const value = isPage(entry.type)
        ? pageIn(wordAt(entry.offset), start + entry.offset)
        : holdsLowBits(entry.type)
          ? lowBitsIn(wordAt(entry.offset))
          : undefined;
      if (value === undefined) continue;
      const found = isPage(entry.type) ? pages : lows;
      const key = keyOf(entry);
      found.set(key, (found.get(key) ?? new Set()).add(value));
    }
    for (const { offset, type, symbol, addend } of entries) {
      const place = start + offset;
      const name = () => symbols.name(symbol) || sections[symbols.section(symbol)]?.name;
      const fail = (reason: string) =>
        this.failures.add(`${this.#describe(source)} + ${hex(offset)}, type ${type}, ${name()} ${addend}: ${reason}`);
      const candidates = this.#addressesOf(symbol, symbols, nodes);
      const known = this.#targetOf(symbol, symbols, nodes);
      const isForeign = (address: number) => this.#linked.at(address)?.name === ".plt";
      const matches = (address: number) =>
        isForeign(address) || (candidates.length > 0 ? candidates.includes(address) : this.#isUnmoved(address));
      const isMerged = (address: number) => this.#isMerged(address, sections[symbols.section(symbol)]!);
      const targetAt = (address: number) =>
        known >= 0 && this.#touches(known, address) ? known : this.#nodeOfName(symbols.name(symbol), address);
      /**
       * A weak name that the link does not define. A library can have it all the same: then the linker made an entry of `.plt`, and
       * `address` lies there. Otherwise a branch leads to the instruction behind it, and an address says nothing.
       */
      const isAbsent = (address: number | undefined) =>
        candidates.length === 0 && symbols.isWeak(symbol) && (address === undefined || !isForeign(address));
      const add = (kind: Kind, value: number) => {
        const address = value - addend;
        if (this.#isInTable(address) || this.#isInTable(value)) return fail(insideOfTable);
        let target = -1;
        if (matches(address)) target = targetAt(address);
        else if (isMerged(value)) target = this.nodeAt(value);
        else return fail(`stands for ${hex(address)}, expected ${candidates.map(hex)}`);
        if (target >= 0) list.push({ offset, kind, target, addend: value - this.#graph.address[target]! });
        else if (!this.#isUnmoved(address)) fail(`no section at ${hex(address)}`);
        else if (kind === Kind.Relative32) list.push({ offset, kind: Kind.ToUnmoved32, target: source });
        else if (kind === Kind.Page21) list.push({ offset, kind: Kind.ToUnmovedPage21, target: source });
        else if (kind !== Kind.Absolute64 && kind !== Kind.Absolute32 && kind !== Kind.Offset12)
          fail(`no branch and no short distance leads to ${hex(address)}, which can be written`);
        else this.settled.note(place, "it leads to what never moves");
      };
      if (isPage(type) || holdsLowBits(type)) {
        const key = keyOf({ symbol, addend });
        const value = isPage(type) ? pageIn(wordAt(offset), place) : lowBitsIn(wordAt(offset));
        if (value === undefined) {
          fail(`${hex(wordAt(offset))} is another instruction`);
          continue;
        }
        const fits = (address: number) => (isPage(type) ? address - (address % 4096) : address % 4096) === value;
        const own = [...new Set(candidates)].map(candidate => candidate + addend).filter(fits);
        const others = (isPage(type) ? lows : pages).get(key);
        const joined = [...(others ?? [])].map(other => other + value).filter(address => isMerged(address) || matches(address - addend));
        const possible = new Set(own.length > 0 ? own : joined);
        const both = [...possible].filter(address => joined.includes(address));
        const [address] = both.length === 1 ? both : possible;
        if (isAbsent(address === undefined ? undefined : address - addend)) {
          this.settled.note(place, "the name is not there");
          continue;
        }
        if (address === undefined || (possible.size > 1 && both.length !== 1))
          fail(`${hex(value)} fits ${possible.size} of ${candidates.map(hex)}, the other halves are ${[...(others ?? [])].map(hex)}`);
        else add(isPage(type) ? Kind.Page21 : Kind.Offset12, address);
        continue;
      }
      if (isForThreadLocal(type)) {
        const page = type === Arm64.ThreadTablePage21 ? pageIn(wordAt(offset), place) : undefined;
        if (page !== undefined) list.push({ offset, kind: Kind.ToUnmovedPage21, target: source });
        else if (pageIn(wordAt(offset), place) !== undefined) fail("a thread local whose place the dynamic linker says");
        else this.settled.note(place, "a distance in the memory of a thread");
        continue;
      }
      switch (type) {
        case Arm64.None: {
          if (symbol === 0) break;
          let target = known;
          if (target < 0 && new Set(candidates).size === 1) target = this.nodeAt(candidates[0]!);
          if (target >= 0)
            list.push({ offset, kind: Kind.Mark, target, mark: { name: symbols.name(symbol), number: addend } });
          else fail(`a mark needs one section, the name is at [${[...new Set(candidates)].map(hex)}]`);
          break;
        }
        case Arm64.Absolute64:
        case Arm64.Absolute32: {
          const is64 = type === Arm64.Absolute64;
          const value = is64 ? Number(bytes.readBigInt64LE(base + offset)) : bytes.readUInt32LE(base + offset);
          if (value === addend && candidates.length === 0) this.settled.note(place, "the name is not there");
          else add(is64 ? Kind.Absolute64 : Kind.Absolute32, value);
          break;
        }
        case Arm64.Relative32:
        case Arm64.Plt32: {
          const value = place + bytes.readInt32LE(base + offset);
          if (isAbsent(value - addend)) this.settled.note(place, "the name is not there");
          else add(Kind.Relative32, value);
          break;
        }
        case Arm64.Call26:
        case Arm64.Jump26:
        case Arm64.Branch19:
        case Arm64.Branch14:
        case Arm64.Address21:
        case Arm64.Literal19: {
          const value = targetIn(wordAt(offset), place);
          const kind = {
            [Arm64.Call26]: Kind.Branch26,
            [Arm64.Jump26]: Kind.Branch26,
            [Arm64.Branch19]: Kind.Branch19,
            [Arm64.Branch14]: Kind.Branch14,
            [Arm64.Address21]: Kind.Adr21,
            [Arm64.Literal19]: Kind.Literal19,
          }[type];
          if (value === undefined) fail(`${hex(wordAt(offset))} is another instruction`);
          else if (!isAbsent(value - addend)) add(kind, value);
          else if (value !== place + 4 && value !== place) fail(`a weak name that is not there leads to ${hex(value)}`);
          else this.settled.note(place, "the name is not there");
          break;
        }
        case Arm64.TablePage21:
        case Arm64.TableLoad12: {
          const page = pageIn(wordAt(offset), place);
          const key = keyOf({ symbol, addend });
          const others = (wanted: number) => entries.filter(entry => entry.type === wanted && keyOf(entry) === key);
          if (type === Arm64.TableLoad12) {
            if (others(Arm64.TablePage21).length === 0) fail("no instruction here has the page of its entry of the table");
            else this.settled.note(place, "the other half of an entry of the table of addresses");
            break;
          }
          const loads = others(Arm64.TableLoad12);
          const lows = loads.map(load => lowBitsIn(wordAt(load.offset)));
          if (lows.includes(undefined)) {
            fail("another instruction stands where its entry of the table is loaded");
            break;
          }
          const places = new Set(lows.map(low => (page ?? 0) + low!));
          const [entry] = places;
          if (page === undefined || entry === undefined || places.size > 1 || !this.#isInTable(entry)) {
            fail(`the entry of the table is not known, ${[...places].map(hex)}`);
            break;
          }
          const table = this.#table!;
          let held = Number(table.bytes!.readBigUInt64LE(entry - table.address));
          const filled = held === 0 ? this.#linked.filledByLoader.get(entry) : undefined;
          if (filled !== undefined && !spellingsOf(symbols.name(symbol)).includes(filled.name))
            fail(`the dynamic linker writes the address of ${filled.name} into the table`);
          if (held === 0 && filled === undefined && !symbols.isWeak(symbol)) fail("nothing fills its entry of the table");
          if (candidates.length > 0) held ||= filled?.value ?? 0;
          let target = -1;
          if (matches(held)) {
            target = targetAt(held);
            if (target < 0 && !this.#isUnmoved(held)) fail(`no section at ${hex(held)}, which the table holds`);
          } else if (held !== 0 || candidates.length > 0)
            fail(`the table holds ${hex(held)}, expected ${candidates.map(hex)}`);
          list.push({ offset, kind: Kind.ToUnmovedPage21, target: target >= 0 ? target : source });
          if (target >= 0) this.#noteReader(entry, target, fail);
          break;
        }
        default:
          fail("this type is not known");
      }
    }
  }

  /**
   * Whoever loads an entry of the table of addresses has a reference to what the entry leads to. A cut goes by that alone when it
   * leaves out what an entry leads to (`ReadsNoLeftOutData` in `cut-rules.ts`), so all readers of an entry have to mean the same
   * section, and the entry itself too: an address can be the end of one and the start of the next.
   */
  #noteReader(entry: number, target: number, fail: (reason: string) => void): void {
    const known = this.#targetOfEntry.get(entry);
    if (known !== undefined && known !== target)
      fail(`the entry ${hex(entry)} is ${this.#describe(known)} for another reader, and ${this.#describe(target)} here`);
    this.#targetOfEntry.set(entry, target);
  }

  #isInTable(address: number): boolean {
    const table = this.#table;
    return table !== undefined && address >= table.address && address < table.address + table.size;
  }

  /**
   * Whether the linker made the section at `address` out of equal pieces of several objects. Only a reference to a
   * section that allows this, one with the flag SHF_MERGE, may lead elsewhere than its name says.
   */
  #isMerged(address: number, referenced: SectionHeader): boolean {
    if ((referenced.flags & 0x10) === 0) return false;
    const node = this.nodeAt(address);
    return node >= 0 && this.#graph.object[node] === "<internal>" && /^\.rodata/.test(this.#graph.section[node]!);
  }

  #mayMove(address: number): boolean {
    const section = this.#linked.at(address);
    return section !== undefined && (section.flags & 1) === 0;
  }

  /** Whether `address` lies between the first and the last section that can be written. Those keep their addresses. */
  #isUnmoved(address: number): boolean {
    const writable = this.#linked.sections.filter(section => (section.flags & 1) !== 0);
    return (
      writable.some(({ address: start }) => start <= address) &&
      writable.some(({ address: start, size }) => address <= start + size)
    );
  }

  /**
   * The section at the address of a name from another object. Only a name at the end of its own section could stand for the next one
   * that way, so those whose section does not have the name are counted.
   */
  #nodeOfName(name: string, address: number): number {
    const node = this.nodeAt(address);
    this.foundByAddress.count++;
    if (node >= 0 && !spellingsOf(name).some(spelling => this.#graph.names[node]!.includes(spelling)))
      this.foundByAddress.others.set(name, node);
    return node;
  }

  describeOthers(): string {
    const { count, others } = this.foundByAddress;
    const some = [...others].slice(0, maxListedFailures).map(([name, node]) => `${name} in ${this.#describe(node)}`);
    return `${count} targets found by the address of their name, ${others.size} names not in the section there${some.map(line => "\n  " + line).join("")}`;
  }

  #touches(node: number, address: number): boolean {
    return address >= this.#graph.address[node]! && address <= this.#graph.address[node]! + this.#graph.size[node]!;
  }

  #targetOf(symbol: number, symbols: ObjectSymbols, nodes: Int32Array): number {
    return nodes[symbols.section(symbol)] ?? -1;
  }

  #addressesOf(symbol: number, symbols: ObjectSymbols, nodes: Int32Array): number[] {
    const node = this.#targetOf(symbol, symbols, nodes);
    const own = node < 0 ? [] : [this.#graph.address[node]! + symbols.value(symbol)];
    return symbols.isLocal(symbol) ? own : [...this.#linked.addressesOf(symbols.name(symbol)), ...own];
  }

  #describe(node: number): string {
    return `${this.#graph.object[node]!.replace(/^.*\//, "")}:(${this.#graph.section[node]}) at ${hex(this.#graph.address[node]!)}`;
  }

  /** Every section has to be found in its object, and nothing but padding may stand between two that move. */
  checkSections(): void {
    const { address, size, alignment, output, object, count } = this.#graph;
    for (let node = 0; node < count; node++) {
      if (object[node] !== "<internal>" && this.#isRead[node] === 0)
        this.failures.add(`${this.#describe(node)} is not in its object`);
      if (node === 0 || output[node] !== output[node - 1] || !this.#mayMove(address[node]!)) continue;
      const end = address[node - 1]! + size[node - 1]!;
      if (address[node]! - end >= alignment[node]!)
        this.failures.add(`${hex(address[node]! - end)} unknown bytes before ${this.#describe(node)}`);
    }
  }

  /**
   * Every branch of arm64 that leaves its section, and every page that an instruction names, needs a reference at its place: without
   * one a cut leaves the old distance there, and nobody would see that it leads elsewhere. To be called when all objects are read.
   */
  checkCodeOfArm64(): void {
    const { address, size, output, count } = this.#graph;
    for (let node = 0; node < count; node++) {
      const start = address[node]!;
      const section = codeSections.has(output[node]!) ? this.#linked.at(start) : undefined;
      if (section?.bytes === undefined) continue;
      const known = new Map(
        this.references[node]!.filter(({ kind }) => kind !== Kind.Mark).map(({ offset, kind }) => [offset, kind] as const),
      );
      const base = start - section.address;
      const code = section.bytes.subarray(base, base + size[node]!);
      for (const [offset, what] of waysWithoutReference(code, start, known))
        this.failures.add(`${this.#describe(node)} + ${hex(offset)} has ${what}, and no object says so`);
    }
  }

  /**
   * Whether `target` is in the same output section as `node`, and that section stays whole and in its order. `.init` and `.fini` are one
   * function each, in pieces of several objects, which branch into each other.
   */
  #isInSameWhole(node: number, target: number): boolean {
    const { output } = this.#graph;
    const other = output[node] === ".text" ? -1 : this.nodeAt(target);
    return other >= 0 && output[other] === output[node];
  }

  /**
   * As `checkCodeOfArm64`, for x64, whose instructions have no fixed length: `disassembler` reads the finished file. The names that
   * BoringSSL writes behind its assembly are read as jumps too, so a place inside of such a text does not count.
   */
  checkCodeOfX64(executable: string, disassembler: string): void {
    const { address, size, output, count } = this.#graph;
    const code = Array.from({ length: count }, (_, node) => node).filter(node => codeSections.has(output[node]!));
    const pieces = 16;
    for (let piece = 0; piece < pieces; piece++) {
      const nodes = code.slice(Math.floor((code.length * piece) / pieces), Math.floor((code.length * (piece + 1)) / pieces));
      if (nodes.length === 0) continue;
      const last = nodes.at(-1)!;
      const range = [`--start-address=${address[nodes[0]!]}`, `--stop-address=${address[last]! + size[last]! + 1}`];
      const listing = spawnSync(disassembler, ["-d", "--no-show-raw-insn", "--no-leading-headers", ...range, executable], {
        encoding: "latin1",
        maxBuffer: 1 << 29,
      });
      if (listing.status !== 0) throw new BuildError(`${disassembler} failed`, { cause: listing.error ?? listing.stderr });
      const known = new Set(
        nodes.flatMap(node =>
          this.references[node]!.flatMap(({ offset, kind }) => (kind === Kind.Mark ? [] : [address[node]! + offset])),
        ),
      );
      for (const { address: place, end, target } of distancesIn(listing.stdout)) {
        const node = this.nodeAt(place);
        if (node < 0 || (target >= address[node]! && target < address[node]! + size[node]!)) continue;
        let isKnown = false;
        for (let at = place + 1; at < end && !isKnown; at++) isKnown = known.has(at);
        if (!isKnown && !this.#isInText(place) && !this.#isInSameWhole(node, target))
          this.failures.add(`${this.#describe(node)}, ${hex(place)} leads to ${hex(target)}, and no object says so`);
      }
    }
  }

  #isInText(address: number): boolean {
    const section = this.#linked.at(address);
    if (section?.bytes === undefined) return false;
    const at = address - section.address;
    const start = Math.max(section.bytes.lastIndexOf(0xc3, at), section.bytes.lastIndexOf(0, at)) + 1;
    const end = section.bytes.indexOf(0, at);
    return section.bytes.toString("latin1", start, end).includes("CRYPTOGAMS by <");
  }

  /** The two tables that the linker writes by itself: calls into libraries, and addresses that code reads. */
  readLinkerSections(): void {
    const calls = this.#linked.named(".plt");
    if (calls?.bytes !== undefined && this.#graph.isArm64) {
      const node = this.nodeAt(calls.address);
      for (let offset = 0; offset < calls.size; offset += 4) {
        const word = calls.bytes.readUInt32LE(offset);
        const page = pageIn(word, calls.address + offset);
        if (page === undefined) continue;
        const entry = page + (lowBitsIn(calls.bytes.readUInt32LE(offset + 4)) ?? 0);
        if (this.#linked.at(entry)?.name !== ".got.plt")
          this.failures.add(`.plt + ${hex(offset)} is no jump through .got.plt`);
        this.references[node]!.push({ offset, kind: Kind.ToUnmovedPage21, target: node });
      }
    } else if (calls?.bytes !== undefined) {
      const node = this.nodeAt(calls.address);
      const list = this.references[node]!;
      for (let entry = 0; entry < calls.size; entry += 16) {
        for (const offset of entry === 0 ? [2, 8] : [entry + 2]) {
          const address = calls.address + offset + 4 + calls.bytes.readInt32LE(offset);
          if (calls.bytes[offset - 2] !== 0xff || this.#linked.at(address)?.name !== ".got.plt")
            this.failures.add(`.plt + ${hex(offset)} is no jump through .got.plt`);
          list.push({ offset, kind: Kind.ToUnmoved32, target: node });
        }
      }
    }
    for (const table of [this.#table, this.#linked.named(".got.plt")]) {
      if (table?.bytes === undefined) continue;
      const node = this.nodeAt(table.address);
      for (let offset = 0; offset < table.size; offset += 8) {
        const value = Number(table.bytes.readBigUInt64LE(offset));
        if (!this.#mayMove(value)) continue;
        const known = this.#targetOfEntry.get(table.address + offset);
        const target = known ?? this.nodeAt(value);
        if (known === undefined && table === this.#table)
          this.failures.add(`${table.name} + ${hex(offset)} leads to ${hex(value)}, and no reader of this entry is known`);
        if (known !== undefined && !this.#touches(known, value))
          this.failures.add(`${table.name} + ${hex(offset)} leads to ${hex(value)}, and its readers mean ${this.#describe(known)}`);
        if (target < 0) this.failures.add(`${table.name} + ${hex(offset)}: no section at ${hex(value)}`);
        else this.references[node]!.push({ offset, kind: Kind.Absolute64, target });
      }
    }
  }
}

class ByteWriter {
  #bytes = Buffer.alloc(1 << 20);
  #length = 0;

  byte(value: number): void {
    if (this.#length === this.#bytes.length) this.#bytes = Buffer.concat([this.#bytes, Buffer.alloc(this.#length)]);
    this.#bytes[this.#length++] = value;
  }

  number(value: number): void {
    while (value > 127) {
      this.byte((value % 128) | 128);
      value = Math.floor(value / 128);
    }
    this.byte(value);
  }

  signed(value: number): void {
    this.number(value < 0 ? -2 * value - 1 : 2 * value);
  }

  text(value: string): void {
    this.number(value.length);
    for (const character of Buffer.from(value, "latin1")) this.byte(character);
  }

  finish(): Buffer {
    return this.#bytes.subarray(0, this.#length);
  }
}

/** Read by `Tables::decode` in `src/lokma/cut/tables.rs`. Each kind of number is a stream of its own, which compresses better. */
export function encode(graph: SectionGraph, references: Reference[][]): Buffer {
  const outputs = [...new Set(graph.output)];
  const numberOfOutput = new Map(outputs.map((output, number) => [output, number]));
  const streams = Array.from({ length: 10 }, () => new ByteWriter());
  const [names, output, gap, size, alignment, count, offset, kind, target, addend] = streams as [
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
    ByteWriter,
  ];
  names.number(graph.count);
  names.number(outputs.length);
  for (const name of outputs) names.text(name);
  let end = 0;
  for (let node = 0; node < graph.count; node++) {
    output.number(numberOfOutput.get(graph.output[node]!)!);
    gap.signed(graph.address[node]! - end);
    end = graph.address[node]! + graph.size[node]!;
    size.number(graph.size[node]!);
    alignment.number(Math.log2(graph.alignment[node]!));
    const list = references[node]!.sort((a, b) => a.offset - b.offset);
    count.number(list.length);
    let before = 0;
    for (const reference of list) {
      offset.number(reference.offset - before);
      before = reference.offset;
      kind.byte(reference.kind);
      target.signed(reference.target - node);
      if (reference.kind === Kind.Page21) addend.signed(reference.addend ?? 0);
    }
  }
  const parts = streams.map(stream => stream.finish());
  const lengths = new ByteWriter();
  lengths.number(parts.length);
  for (const part of parts) lengths.number(part.length);
  return Buffer.concat([lengths.finish(), ...parts]);
}

function openMembers(object: string, archives: ArchiveCache): ElfFile[] {
  const inArchive = splitArchivePath(object);
  const members: Pick<ArchiveMember, "archive" | "offset">[] =
    inArchive === undefined
      ? [{ archive: object, offset: 0 }]
      : (archives.members(inArchive.archive).get(inArchive.member) ?? []);
  return members.flatMap(member => openElf(member.archive, "r", member.offset) ?? []);
}

/** Read by `Rules::decode` in `src/lokma/cut/rules.rs`. */
export function encodeRules(rules: Rules): Buffer {
  const out = new ByteWriter();
  const list = (numbers: Iterable<number>, near = 0) => {
    const sorted = [...numbers].sort((a, b) => a - b);
    out.number(sorted.length);
    let before = near;
    for (const number of sorted) {
      out.signed(number - before);
      before = number;
    }
  };
  const byNode = (lists: Map<number, Set<number>>, isNear: boolean) => {
    const filled = [...lists].filter(([, numbers]) => numbers.size > 0).sort(([a], [b]) => a - b);
    out.number(filled.length);
    let before = 0;
    for (const [node, numbers] of filled) {
      out.number(node - before);
      before = node;
      list(numbers, isNear ? node : 0);
    }
  };
  out.number(rules.nodeCount);
  out.number(rules.words.length);
  for (const word of rules.words) out.text(word);
  for (const flags of rules.flags) out.byte(flags);
  byNode(rules.edges, true);
  byNode(rules.learns, false);
  out.number(rules.conditions.length);
  for (const { holder, words, target } of rules.conditions) {
    out.number(holder);
    out.signed(target - holder);
    list(words);
  }
  out.number(rules.guards.size);
  for (const [node, words] of rules.guards) {
    const word = rules.wordsToKeep.get(node);
    out.number(node);
    out.number(word === undefined ? 0 : word + 1);
    list(words);
  }
  out.number(rules.names.size);
  for (const [node, name] of rules.names) {
    out.number(node);
    out.text(name);
  }
  for (const stub of [rules.stubs.call, rules.stubs.throw, rules.stubs.nothing, rules.stubs.data]) out.number(stub);
  out.number(rules.features.size);
  for (const [name, nodes] of rules.features) {
    out.text(name);
    list(nodes);
  }
  out.byte(rules.hasBytecode ? 1 : 0);
  out.number(rules.builtins.length);
  for (const { builtin, node, table, row, pieces } of rules.builtins) {
    out.byte(builtin.kind === "module" ? 1 : 0);
    out.text(builtin.name);
    out.number(node);
    out.number(table);
    out.number(row);
    out.text(builtin.open);
    out.text(builtin.close);
    out.number(pieces.length);
    builtin.pieces.forEach((piece, index) => {
      const { node: own, members, hidden } = pieces[index]!;
      out.number(own);
      out.text(piece.text);
      out.number(members.length);
      if (members.length > 0) {
        out.text(piece.separator!);
        out.text(piece.end!);
      }
      piece.members?.forEach((member, number) => {
        out.number(members[number]!);
        out.text(member.text);
      });
      out.number(hidden.length);
      hidden.forEach((declaring, number) => {
        out.text(piece.hides![number] ?? "");
        list(declaring);
      });
    });
  }
  return out.finish();
}

/** The tables and the rules as they stand in the runtime, with a trailer that says how long they are. */
export function pack(parts: readonly [tables: Buffer, rules: Buffer]): Buffer {
  const lengths = Buffer.alloc(8);
  lengths.writeBigUInt64LE(BigInt(parts[0].length));
  const tables = Buffer.concat([lengths, ...parts]);
  const packed = zstdCompressSync(tables, { params: { [constants.ZSTD_c_compressionLevel]: compressionLevel } });
  const trailer = Buffer.alloc(trailerBytes);
  trailer.writeBigUInt64LE(BigInt(tables.length), 0);
  trailer.writeBigUInt64LE(BigInt(packed.length), 8);
  trailer.writeUInt32LE(tablesVersion, 16);
  trailer.write(magic, trailerBytes - magic.length, "latin1");
  return Buffer.concat([packed, trailer]);
}

/** What a linked executable has for a cut: its nodes, what each of them refers to, and its bytes. */
interface ReadLink {
  graph: SectionGraph;
  linked: LinkedBytes;
  references: Reference[][];
  failures: Failures;
}

const lists = ["lk_builtin_modules", "lk_builtin_functions", "lk_natives", "lk_native_modules"];

function readElf(
  { executable, log }: Pick<Link, "executable" | "log">,
  graph: SectionGraph,
  disassembler: string,
): ReadLink | undefined {
  const elf = openElf(executable, "r");
  if (elf === undefined) return undefined;
  const linked = new Linked(elf, executable);
  closeSync(elf.fd);
  if (lists.every(list => linked.addressesOf(list).length === 0)) return undefined;
  const builder = new TableBuilder(graph, linked, foldedSections(log));
  const archives = new ArchiveCache();
  for (const object of new Set(graph.object)) {
    if (object === "<internal>") continue;
    for (const member of openMembers(object, archives)) {
      try {
        builder.readObject(object, member);
      } finally {
        closeSync(member.fd);
      }
    }
  }
  console.log(`places that need no reference: ${builder.settled}`);
  console.log(builder.describeOthers());
  builder.readLinkerSections();
  builder.checkSections();
  if (graph.isArm64) builder.checkCodeOfArm64();
  else builder.checkCodeOfX64(executable, disassembler);
  return { graph, linked, references: builder.references, failures: builder.failures };
}

function readMachO({ executable, map }: Pick<Link, "executable" | "map">, graph: SectionGraph): ReadLink | undefined {
  if (!graph.isArm64 || !graph.names.some(names => names.some(name => lists.includes(plainName(name))))) return undefined;
  const linked = new MachOImage(executable);
  return { linked, ...readMachOTables(linked, map, graph) };
}

/**
 * Writes the tables of a linked executable beside it, and gives what is in them. The linker printed `log`, with
 * `--print-icf-sections`.
 */
export function writeCutTables(
  link: Pick<Link, "executable" | "log" | "map">,
  graph: SectionGraph,
  { linker, demangler }: { linker: Pick<Linker, "output">; demangler: string | undefined },
): { rules: Rules; references: Reference[][] } | undefined {
  if (graph.format !== "macho" && graph.format !== "elf") return undefined;
  if (demangler === undefined) throw new BuildError("the tables for a cut need llvm-cxxfilt");
  const disassembler = demangler.replace(/llvm-cxxfilt(?=[^/]*$)/, "llvm-objdump");
  const read = graph.format === "macho" ? readMachO(link, graph) : readElf(link, graph, disassembler);
  if (read === undefined) return undefined;
  read.failures.throwIfAny();
  const { linked, references } = read;
  graph = read.graph;
  const { executable } = link;
  const names = new Demangler(demangler);
  const rules = buildRules({
    graph,
    linked,
    references,
    executable,
    texts: join(dirname(linker.output), "codegen", "lokma_builtin_texts.c"),
    asked: resolve(import.meta.dirname, "../../../src/quickjs/glue/asked.tsv"),
    guards: resolve(import.meta.dirname, "../../../src/lokma/cut/conditions.txt"),
    demangle: list => names.demangle(list),
    disassembler,
  });
  const parts = [encode(graph, references), encodeRules(rules)] as const;
  const packed = pack(parts);
  writeFileSync(tablesOf(executable), packed);
  const count = references.reduce((sum, list) => sum + list.length, 0);
  console.log(
    `rules for a cut: ${rules.nodeCount - graph.count} further nodes, ${rules.words.length} words, ${rules.conditions.length} conditions, ${rules.guards.size} guarded functions, ${parts[1].length} bytes`,
  );
  console.log(`tables for a cut: ${graph.count} sections, ${count} references, ${packed.length} bytes`);
  return { rules, references };
}
