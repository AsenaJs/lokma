/**
 * The nodes and references of a cut (`cut-tables.ts`) for a linked Mach-O executable of arm64.
 *
 * A node is what `ld64.lld` places as a whole: a piece of a section of an object, from one name to the next, one of the
 * strings that it merges, or a section that it writes itself. The map of the link says where a piece went. The bytes of the
 * piece have to stand there, and every relocation of the object is computed and compared with what the linker wrote. Every
 * pointer that the dynamic linker moves has to be one of these references, and nothing but padding may stand between nodes.
 */
import { closeSync, existsSync, openSync, readFileSync } from "node:fs";
import type { SectionGraph } from "../trim/graph.ts";
import { ArchiveCache, splitArchivePath } from "../trim/archive.ts";
import { fixedName, readAt, stringAt } from "../trim/binary-reader.ts";
import { LC_SEGMENT_64, MH_MAGIC_64 } from "../trim/macho-objects.ts";
import { lowBitsIn, pageIn, targetIn, waysWithoutReference } from "./cut-arm64.ts";
import { Failures, Kind, type Reference } from "./cut-tables.ts";
import type { ImageSection, MachOImage } from "./macho-image.ts";

const symbolTable = 2;
const hasSubsections = 0x2000;
const Type = { Zeros: 1, Strings: 2, Words4: 3, Words8: 4, Words16: 14, ThreadZeros: 0x12, LargeZeros: 0xc } as const;
const zeroFill: number[] = [Type.Zeros, Type.ThreadZeros, Type.LargeZeros];
const wordBytes = new Map<number, number>([
  [Type.Words4, 4],
  [Type.Words8, 8],
  [Type.Words16, 16],
]);
const Relocation = {
  Pointer: 0,
  Subtractor: 1,
  Branch: 2,
  Page: 3,
  Offset: 4,
  TablePage: 5,
  TableOffset: 6,
  ThreadPage: 8,
  ThreadOffset: 9,
  Addend: 10,
} as const;
/** The strip step removes them, and nothing refers to them. */
const removedSections = /^__TEXT,__(eh_frame|unwind_info|gcc_except_tab)$/;
/** Sections of an object that the linker reads and does not copy. */
const unplacedSections = /^__(eh_frame|compact_unwind|gcc_except_tab|llvm_addrsig|cg_profile)$/;
const marksSection = "__lokma_marks";
const markBytes = 24;
const literals = "__TEXT,__literals";
const stubs = "__TEXT,__stubs";
const stubBytes = 12;
/** The sections that the linker fills with addresses of symbols, for code that reads them there. */
const tablesOfAddresses = ["__DATA_CONST,__got", "__DATA,__got", "__DATA,__thread_ptrs"];
const initOffsets = "__TEXT,__init_offsets";
/** The trimmable link reserves its bytes, and writes them when it is done. */
const trimTable = "__TEXT,__bun_trim";
const pageBytes = 4096;
/** Names that an assembler or a compiler makes up. */
const madeUpName = /^(ltmp\d+|[lL].*)$/;

interface ObjectSection {
  name: string;
  segment: string;
  address: number;
  size: number;
  alignment: number;
  type: number;
  bytes: Buffer | undefined;
  relocations: Buffer;
}

interface ObjectSymbol {
  name: string;
  /** Counted from one. Zero: another object or a library defines it. */
  section: number;
  value: number;
  isExternal: boolean;
}

/** What the linker places as a whole. */
interface Piece {
  section: number;
  start: number;
  end: number;
  names: { name: string; value: number }[];
  /** Where the linker put it, or nothing if another copy or no copy is in the executable. */
  address: number | undefined;
}

interface ObjectFile {
  path: string;
  number: number;
  sections: ObjectSection[];
  symbols: ObjectSymbol[];
  /** Of each section, in the order of their addresses. */
  pieces: Piece[][];
}

interface Node {
  address: number;
  size: number;
  alignment: number;
  output: string;
  object: string;
  names: string[];
  aliases: [object: string, name: string][];
  isRoot: boolean;
  isExported: boolean;
  references: Reference[];
}

/** Where a relocation leads, and the node that its name says. */
interface Aim {
  address: number | undefined;
  /** One of these it has to be, where the linker merges by content and the same bytes stand in several places. */
  candidates?: number[];
  /** The start of the piece that the name belongs to. */
  start?: number;
  import?: string;
}

/** Whether a relocation can be for a load of an address out of a table of the linker. */
const isTable = (type: number) =>
  [Relocation.TablePage, Relocation.TableOffset, Relocation.ThreadPage, Relocation.ThreadOffset].some(one => one === type);
const lowestBit = (value: number) => (value === 0 ? 1 << 30 : Number(BigInt(value) & -BigInt(value)));
const hex = (address: number) => "0x" + address.toString(16);
/** A name as the compiler had it, without the underscore of Mach-O. */
export const plainName = (name: string) => name.replace(/^_/, "");
const pageOf = (address: number) => address - (address % pageBytes);

/** `.text` and `.rodata` for what is code and what is constant, as the rules and `src/lokma/cut` call them on every system. */
function outputNameOf(section: ImageSection): string {
  if (section.name === "__TEXT,__text") return ".text";
  if (tablesOfAddresses.includes(section.name)) return ".got";
  if (/^(__TEXT,__(const|cstring|literals)|__DATA_CONST,__const)$/.test(section.name)) return ".rodata";
  return section.name;
}

interface MapEntry {
  address: number;
  size: number;
  file: number;
  name: string;
}

function readMap(path: string): { files: Map<number, string>; entries: MapEntry[] } {
  const files = new Map<number, string>();
  const entries: MapEntry[] = [];
  let part = "";
  for (const line of readFileSync(path, "latin1").split("\n")) {
    if (line.startsWith("# ")) {
      part = /^# ([A-Z][A-Za-z ]*):$/.exec(line)?.[1] ?? part;
      continue;
    }
    if (part === "Object files") {
      const match = /^\[\s*(\d+)\] (.*)$/.exec(line);
      if (match !== null) files.set(Number(match[1]), match[2]!);
    } else if (part === "Symbols") {
      const match = /^0x([0-9A-Fa-f]+)\s+0x([0-9A-Fa-f]+)\s+\[\s*(\d+)\] (.*)$/.exec(line);
      if (match !== null)
        entries.push({
          address: parseInt(match[1]!, 16),
          size: parseInt(match[2]!, 16),
          file: Number(match[3]),
          name: match[4]!,
        });
    }
  }
  return { files, entries };
}

function readObject(path: string, number: number, archives: ArchiveCache): ObjectFile | undefined {
  const inArchive = existsSync(path) ? undefined : splitArchivePath(path);
  const members = inArchive && existsSync(inArchive.archive) ? archives.members(inArchive.archive).get(inArchive.member) : undefined;
  const file = inArchive === undefined ? path : inArchive.archive;
  if (!existsSync(file) || (inArchive !== undefined && members?.length !== 1)) return undefined;
  const offset = members?.[0]!.offset ?? 0;
  const fd = openSync(file, "r");
  try {
    const read = (at: number, size: number) => readAt(fd, offset + at, size);
    const header = read(0, 32);
    if (header.readUInt32LE(0) !== MH_MAGIC_64) return undefined;
    const commands = read(32, header.readUInt32LE(20));
    const sections: ObjectSection[] = [];
    const symbols: ObjectSymbol[] = [];
    const alternate = new Set<number>();
    for (let at = 0; at < commands.length; at += commands.readUInt32LE(at + 4)) {
      const kind = commands.readUInt32LE(at);
      if (kind === LC_SEGMENT_64)
        for (let index = 0; index < commands.readUInt32LE(at + 64); index++) {
          const section = at + 72 + index * 80;
          const type = commands.readUInt32LE(section + 64) & 0xff;
          const size = Number(commands.readBigUInt64LE(section + 40));
          sections.push({
            name: fixedName(commands, section),
            segment: fixedName(commands, section + 16),
            address: Number(commands.readBigUInt64LE(section + 32)),
            size,
            alignment: 2 ** commands.readUInt32LE(section + 52),
            type,
            bytes: zeroFill.includes(type) ? undefined : read(commands.readUInt32LE(section + 48), size),
            relocations: read(commands.readUInt32LE(section + 56), commands.readUInt32LE(section + 60) * 8),
          });
        }
      else if (kind === symbolTable) {
        const entries = read(commands.readUInt32LE(at + 8), commands.readUInt32LE(at + 12) * 16);
        const strings = read(commands.readUInt32LE(at + 16), commands.readUInt32LE(at + 20));
        for (let entry = 0; entry < entries.length; entry += 16) {
          const type = entries[entry + 4]!;
          const isDefined = (type & 0xe0) === 0 && (type & 0x0e) === 0x0e;
          if ((entries.readUInt16LE(entry + 6) & 0x200) !== 0) alternate.add(symbols.length);
          symbols.push({
            name: stringAt(strings, entries.readUInt32LE(entry)),
            section: isDefined ? entries[entry + 5]! : 0,
            value: Number(entries.readBigUInt64LE(entry + 8)),
            isExternal: (type & 1) !== 0,
          });
        }
      }
    }
    const isSplit = (header.readUInt32LE(24) & hasSubsections) !== 0;
    const pieces = sections.map(({ address, size }, index): Piece[] => {
      const own = symbols
        .map((symbol, position) => ({ ...symbol, isAlternate: alternate.has(position) }))
        .filter(({ section }) => section === index + 1)
        .sort((a, b) => a.value - b.value);
      const starts = new Set([address]);
      if (isSplit) for (const { value, isAlternate } of own) if (!isAlternate && value < address + size) starts.add(value);
      const sorted = [...starts].sort((a, b) => a - b);
      const result = sorted.map(
        (start, at): Piece => ({
          section: index + 1,
          start,
          end: sorted[at + 1] ?? address + size,
          names: [],
          address: undefined,
        }),
      );
      let at = 0;
      for (const { name, value } of own) {
        while (at + 1 < result.length && result[at + 1]!.start <= value) at++;
        result[at]?.names.push({ name, value });
      }
      return result.filter(({ start, end }) => end > start);
    });
    return { path, number, sections, symbols, pieces };
  } finally {
    closeSync(fd);
  }
}

interface RelocationEntry {
  /** From the start of the section. */
  at: number;
  type: number;
  bytes: number;
  isExternal: boolean;
  number: number;
  addend: number;
}

/** The relocations of a section, with what a relocation ADDEND says in the one behind it, and SUBTRACTOR in front of its partner. */
function* relocationsOf({ relocations }: ObjectSection): Generator<RelocationEntry> {
  let addend = 0;
  for (let entry = 0; entry < relocations.length; entry += 8) {
    const word = relocations.readUInt32LE(entry + 4);
    const type = word >>> 28;
    if (type === Relocation.Addend) {
      addend = (word << 8) >> 8;
      continue;
    }
    yield {
      at: relocations.readInt32LE(entry),
      type,
      bytes: 1 << ((word >>> 25) & 3),
      isExternal: ((word >>> 27) & 1) !== 0,
      number: word & 0xffffff,
      addend,
    };
    addend = 0;
  }
}

class MachOTables {
  readonly nodes: Node[] = [];
  readonly failures = new Failures();
  readonly #image: MachOImage;
  readonly #objects: ObjectFile[] = [];
  readonly #entries = new Map<number, Map<string, number[]>>();
  /** Where the linker put the one definition of an external name. */
  readonly #globals = new Map<string, number>();
  /** The start of the node that an external name belongs to. */
  readonly #startOfGlobal = new Map<string, number>();
  readonly #strings = new Map<string, number>();
  readonly #alignmentOfString = new Map<string, number>();
  readonly #words = new Map<string, number[]>();
  readonly #nodeByStart = new Map<number, Node>();
  readonly #coveredPointers = new Set<number>();
  /** Places that an object leaves to the linker and that need no reference: no cut changes what stands there, or the fixups say it. */
  readonly #settled = new Set<number>();
  #marksOfAbsentCode = 0;
  /** For every entry of a table of addresses that code loads, the node that the code means. */
  readonly #targetOfEntry = new Map<number, number>();

  constructor(image: MachOImage, mapPath: string) {
    this.#image = image;
    const { files, entries } = readMap(mapPath);
    for (const { address, size, file, name } of entries) {
      const names = this.#entries.get(file);
      if (names === undefined) this.#entries.set(file, new Map([[name, [address]]]));
      else if (!names.has(name)) names.set(name, [address]);
      else names.get(name)!.push(address);
      const section = size > 0 ? image.at(address) : undefined;
      if (section?.bytes === undefined || (section.type & 0xff) !== Type.Strings) continue;
      const text = image.bytesAt(address, size - 1)!.toString("latin1");
      this.#strings.set(text, address);
      this.#addNode(address, size, 1, section, files.get(file) ?? "?");
    }
    const archives = new ArchiveCache();
    for (const [number, path] of files) {
      if (number === 0 || /\.(tbd|dylib)$/.test(path)) continue;
      const object = readObject(path, number, archives);
      if (object !== undefined) this.#objects.push(object);
      else if (this.#entries.has(number)) this.failures.add(`${path} cannot be read`);
    }
    this.#addSectionsOfLinker();
    this.#placePieces();
    this.#alignStrings();
    this.nodes.sort((a, b) => a.address - b.address);
    for (const object of this.#objects) this.#readReferences(object);
    this.#readSectionsOfLinker();
    this.#checkPointers();
    this.#checkFields();
    this.#checkCode();
    this.#checkMarks();
    this.#checkAlignment();
    this.#checkSections();
  }

  #addNode(address: number, size: number, alignment: number, section: ImageSection, object: string): Node {
    const node: Node = {
      address,
      size,
      alignment,
      output: outputNameOf(section),
      object,
      names: [],
      aliases: [],
      isRoot: false,
      isExported: false,
      references: [],
    };
    this.nodes.push(node);
    this.#nodeByStart.set(address, node);
    return node;
  }

  /** The number of the node that has the byte at `address`. */
  nodeAt(address: number): number {
    let low = 0;
    let high = this.nodes.length - 1;
    while (low < high) {
      const middle = (low + high + 1) >> 1;
      if (this.nodes[middle]!.address <= address) low = middle;
      else high = middle - 1;
    }
    const node = this.nodes[low];
    return node !== undefined && address >= node.address && address < node.address + node.size ? low : -1;
  }

  /** The sections that no object has: each is one node, whose parts keep their places in it. */
  #addSectionsOfLinker(): void {
    for (const section of this.#image.sections) {
      if (section.size === 0) continue;
      const isWhole =
        section.name === literals ||
        section.name === stubs ||
        section.name === initOffsets ||
        tablesOfAddresses.includes(section.name);
      if (!isWhole) continue;
      const node = this.#addNode(section.address, section.size, section.alignment, section, "<internal>");
      node.names.push(section.name);
      node.isRoot = true;
      if (section.name !== literals) continue;
      for (const width of wordBytes.values())
        for (let at = 0; at + width <= section.size; at += width) {
          const value = section.bytes!.toString("latin1", at, at + width);
          const places = this.#words.get(value);
          if (places === undefined) this.#words.set(value, [section.address + at]);
          else places.push(section.address + at);
        }
    }
  }

  #placePieces(): void {
    for (const object of this.#objects) {
      const entries = this.#entries.get(object.number);
      object.sections.forEach((section, index) => {
        if (section.segment === "__DWARF" || section.segment === "__LD" || unplacedSections.test(section.name)) return;
        if (section.type === Type.Strings || wordBytes.has(section.type)) return;
        const fields = [...relocationsOf(section)];
        let next = 0;
        fields.sort((a, b) => a.at - b.at);
        for (const piece of object.pieces[index]!) {
          while (next < fields.length && fields[next]!.at < piece.start - section.address) next++;
          let last = next;
          while (last < fields.length && fields[last]!.at < piece.end - section.address) last++;
          const candidates = new Set(
            piece.names.flatMap(({ name, value }) =>
              (entries?.get(name) ?? []).map(address => address - (value - piece.start)),
            ),
          );
          const found = [...candidates].filter(address => this.#hasBytes(section, piece, address, fields.slice(next, last)));
          if (candidates.size > 0 && found.length === 0) {
            const { path } = object;
            this.failures.add(
              `${path}: ${piece.names[0]!.name} is not at ${[...candidates].map(hex).join(", ")}: other bytes stand there`,
            );
          }
          piece.address = found[0];
          if (piece.address !== undefined) this.#addPiece(object, section, piece, piece.address);
        }
      });
    }
  }

  #addPiece(object: ObjectFile, section: ObjectSection, piece: Piece, address: number): void {
    const size = piece.end - piece.start;
    let node = this.#nodeByStart.get(address);
    if (node !== undefined && node.size !== size)
      this.failures.add(`two pieces of different sizes stand at ${hex(address)}, ${piece.names[0]!.name} is one of them`);
    const alignment = Math.min(section.alignment, lowestBit(address));
    const isFirst = node === undefined;
    node ??= this.#addNode(address, size, alignment, this.#image.at(address)!, object.path);
    node.alignment = Math.max(node.alignment, alignment);
    for (const { name, value } of piece.names) {
      const isExternal = object.symbols.some(symbol => symbol.isExternal && symbol.name === name && symbol.section !== 0);
      if (isExternal) {
        this.#globals.set(name, address + (value - piece.start));
        this.#startOfGlobal.set(name, address);
      }
      if (isFirst) node.names.push(name);
      else node.aliases.push([object.path, plainName(name)]);
    }
  }

  /** Whether the bytes of a piece stand at `address`, apart from the fields of its relocations. */
  #hasBytes(section: ObjectSection, piece: Piece, address: number, fields: RelocationEntry[]): boolean {
    const output = this.#image.at(address);
    if (output === undefined || address + (piece.end - piece.start) > output.address + output.size) return false;
    if (section.bytes === undefined || output.bytes === undefined) return section.bytes === output.bytes;
    if (output.name === trimTable) return true;
    const start = piece.start - section.address;
    const place = address - output.address;
    let at = start;
    const isSame = (end: number) =>
      end <= at || section.bytes!.compare(output.bytes!, place + at - start, place + end - start, at, end) === 0;
    for (const field of fields) {
      if (!isSame(field.at)) return false;
      at = Math.max(at, field.at + field.bytes);
    }
    return isSame(piece.end - section.address);
  }

  /** The largest alignment that an object asks for a string, as the linker takes it. */
  #alignStrings(): void {
    for (const { sections } of this.#objects)
      for (const { type, bytes, alignment } of sections) {
        if (type !== Type.Strings || bytes === undefined) continue;
        for (let at = 0; at < bytes.length; ) {
          const end = bytes.indexOf(0, at);
          if (end < 0) break;
          const text = bytes.toString("latin1", at, end);
          const wanted = Math.min(alignment, lowestBit(at));
          if (wanted > (this.#alignmentOfString.get(text) ?? 0)) this.#alignmentOfString.set(text, wanted);
          at = end + 1;
        }
      }
    for (const [text, address] of this.#strings) {
      const wanted = this.#alignmentOfString.get(text) ?? 16;
      this.#nodeByStart.get(address)!.alignment = Math.min(wanted, lowestBit(address));
    }
  }

  /** Where the byte at `address` of an object is in the executable. */
  #placeOf(object: ObjectFile, number: number, address: number): Aim {
    const section = object.sections[number - 1]!;
    const width = wordBytes.get(section.type);
    const inside = address - section.address;
    if (section.type === Type.Strings) {
      if (inside < 0 || inside >= section.size) return { address: undefined };
      const start = inside === 0 ? 0 : section.bytes!.lastIndexOf(0, inside - 1) + 1;
      const found = this.#strings.get(section.bytes!.toString("latin1", start, section.bytes!.indexOf(0, inside)));
      return found === undefined ? { address: undefined } : { address: found + inside - start, start: found };
    }
    if (width !== undefined) {
      const start = inside - (inside % width);
      const found = this.#words.get(section.bytes!.toString("latin1", start, start + width)) ?? [];
      return { address: undefined, candidates: found.map(address => address + inside - start) };
    }
    const list = object.pieces[number - 1]!;
    const piece = list.findLast(({ start }) => start <= address) ?? list[0];
    if (piece?.address === undefined) return { address: undefined };
    return { address: piece.address + address - piece.start, start: piece.address };
  }

  #aimOf(object: ObjectFile, { isExternal, number, addend }: RelocationEntry, inBytes: number): Aim {
    if (!isExternal) return this.#placeOf(object, number, inBytes);
    const { name, section, value, isExternal: isGlobal } = object.symbols[number]!;
    const distance = addend + inBytes;
    const global = isGlobal ? this.#globals.get(name) : undefined;
    if (global !== undefined) return { address: global + distance, start: this.#startOfGlobal.get(name)! };
    if (section === 0) {
      if (name === "___dso_handle" || name === "__mh_execute_header") return { address: this.#image.base + distance };
      return { address: undefined, import: name };
    }
    const aim = this.#placeOf(object, section, value);
    if (aim.address !== undefined) aim.address += distance;
    if (aim.candidates !== undefined) aim.candidates = aim.candidates.map(address => address + distance);
    return aim;
  }

  #nameOf(object: ObjectFile, { isExternal, number }: RelocationEntry): string {
    return isExternal ? object.symbols[number]!.name : `section ${object.sections[number - 1]?.name}`;
  }

  #readReferences(object: ObjectFile): void {
    object.sections.forEach((section, index) => {
      if (section.segment === "__DWARF" && section.name === marksSection) return this.#readMarks(object, section);
      const entries = [...relocationsOf(section)];
      if (entries.length === 0) return;
      const paired: { entry: RelocationEntry; minus: RelocationEntry | undefined }[] = [];
      let minus: RelocationEntry | undefined;
      for (const entry of entries) {
        if (entry.type === Relocation.Subtractor) minus = entry;
        else {
          paired.push({ entry, minus });
          minus = undefined;
        }
      }
      paired.sort((a, b) => a.entry.at - b.entry.at);
      let next = 0;
      for (const piece of object.pieces[index]!) {
        const own: typeof paired = [];
        for (; next < paired.length && paired[next]!.entry.at < piece.end - section.address; next++)
          own.push(paired[next]!);
        if (piece.address === undefined || own.length === 0) continue;
        const node = this.nodes[this.nodeAt(piece.address)]!;
        if (node.references.length > 0) continue;
        this.#readPiece(object, section, piece, node, own);
      }
    });
  }

  #readPiece(
    object: ObjectFile,
    section: ObjectSection,
    piece: Piece,
    node: Node,
    entries: { entry: RelocationEntry; minus: RelocationEntry | undefined }[],
  ): void {
    const image = this.#image;
    const source = this.nodeAt(node.address);
    const start = piece.start - section.address;
    const bytes = image.bytesAt(node.address, node.size)!;
    const keyOf = ({ isExternal, number, addend }: RelocationEntry) => `${isExternal} ${number} ${addend}`;
    /** The instruction with the low bits for each symbol whose page is loaded, by the type of relocation. */
    const partners = new Map<string, number>();
    for (const { entry } of entries)
      if ([Relocation.Offset, Relocation.TableOffset, Relocation.ThreadOffset].some(type => type === entry.type))
        partners.set(`${entry.type} ${keyOf(entry)}`, bytes.readUInt32LE(entry.at - start));
    /** The node of the table of addresses that code reads for a symbol. */
    const tableOfPage = new Map<string, number>();
    for (const { entry } of entries) {
      if (entry.type !== Relocation.TablePage && entry.type !== Relocation.ThreadPage) continue;
      const partner = partners.get(`${entry.type + 1} ${keyOf(entry)}`);
      const page = pageIn(bytes.readUInt32LE(entry.at - start), node.address + entry.at - start);
      const low = partner === undefined ? undefined : lowBitsIn(partner);
      if (page !== undefined && low !== undefined) tableOfPage.set(keyOf(entry), this.nodeAt(page + low));
    }
    for (const { entry, minus } of entries) {
      const offset = entry.at - start;
      const place = node.address + offset;
      const fail = (reason: string) =>
        this.failures.add(
          `${object.path}: ${node.names[0]} + ${hex(offset)}, type ${entry.type}, ${this.#nameOf(object, entry)} ${entry.addend}: ${reason}`,
        );
      const add = (kind: Kind, address: number, aim: Aim) => {
        if (address === image.base && (kind === Kind.Page21 || kind === Kind.Offset12)) {
          if (kind === Kind.Page21) node.references.push({ offset, kind: Kind.ToUnmovedPage21, target: source });
          else this.#settled.add(place);
          return;
        }
        const target = this.nodeAt(aim.start ?? address);
        if (target < 0) return fail(`no node at ${hex(aim.start ?? address)}`);
        if (!this.#touches(target, address))
          return fail(`it leads to ${hex(address)}, outside of ${this.nodes[target]!.names[0]}, which it names`);
        const isInTable = this.nodes[target]!.output === ".got";
        if (isInTable && !isTable(entry.type)) return fail("it leads into the table of addresses itself");
        const reference: Reference = { offset, kind, target };
        if (kind === Kind.Page21) reference.addend = address - this.nodes[target]!.address;
        node.references.push(reference);
      };
      if (!entry.isExternal || minus?.isExternal === false) {
        fail("it names no symbol, and its address alone does not say which part is meant");
        continue;
      }
      if (entry.type === Relocation.Pointer) {
        const inBytes =
          entry.bytes === 8
            ? Number(section.bytes!.readBigInt64LE(entry.at))
            : entry.bytes === 4
              ? section.bytes!.readInt32LE(entry.at)
              : NaN;
        const aim = this.#aimOf(object, entry, inBytes);
        if (minus !== undefined) {
          const from = this.#aimOf(object, minus, 0);
          if (aim.address === undefined || from.address === undefined) {
            fail("the difference of two places, one of which is not in the executable");
            continue;
          }
          const actual = entry.bytes === 8 ? Number(bytes.readBigInt64LE(offset)) : bytes.readInt32LE(offset);
          if (actual !== aim.address - from.address) {
            fail(`the difference is ${actual}, expected ${aim.address - from.address}`);
            continue;
          }
          const targetNode = aim.start === undefined ? this.nodeAt(aim.address) : this.nodeAt(aim.start);
          const fromNode = from.start === undefined ? this.nodeAt(from.address) : this.nodeAt(from.start);
          if (targetNode === fromNode) {
            this.#settled.add(place);
            if (targetNode !== source) node.references.push({ offset, kind: Kind.Mark, target: targetNode });
          } else if (fromNode === source && entry.bytes === 4) add(Kind.Relative32, place + actual, aim);
          else fail("a distance that does not start in its own piece");
          continue;
        }
        if (entry.bytes !== 8) {
          fail(`an address in ${entry.bytes} bytes`);
          continue;
        }
        if (section.name === "__thread_vars" && offset % 24 === 16) {
          const actual = Number(bytes.readBigInt64LE(offset));
          if (aim.address === undefined || actual !== aim.address - this.#startOfThreadLocals())
            fail(`the thread local lies at ${actual}, expected ${this.#describe(aim)}`);
          else this.#settled.add(place);
          continue;
        }
        this.#coveredPointers.add(place);
        const imported = image.imports.get(place);
        if (imported !== undefined) {
          this.#settled.add(place);
          if (imported !== this.#nameOf(object, entry)) fail(`the dynamic linker writes the address of ${imported}`);
          else if (aim.address !== undefined && aim.import === undefined) add(Kind.Mark, aim.address, aim);
          continue;
        }
        const actual = image.pointers.get(place);
        const address = this.#oneOf(aim, found => found === actual);
        if (actual === undefined || address === undefined)
          fail(`the pointer is ${actual === undefined ? "none" : hex(actual)}, expected ${this.#describe(aim)}`);
        else add(Kind.Absolute64, address, aim);
        continue;
      }
      const word = bytes.readUInt32LE(offset);
      const aim = this.#aimOf(object, entry, 0);
      if (entry.type === Relocation.Branch) {
        const actual = targetIn(word, place);
        if (actual === undefined) fail("this is no branch");
        else if (actual === aim.address) add(Kind.Branch26, actual, aim);
        else if (image.at(actual)?.name === stubs) {
          this.#checkEntry(this.#entryOfStub(actual), aim, this.#nameOf(object, entry), fail);
          add(Kind.Branch26, actual, { address: actual });
          if (aim.address !== undefined) {
            add(Kind.Mark, aim.address, aim);
            this.#noteReader(this.#entryOfStub(actual), node.references.at(-1)!.target, fail);
          }
        } else fail(`it branches to ${hex(actual)}, expected ${this.#describe(aim)}`);
        continue;
      }
      const isPage = [Relocation.Page, Relocation.TablePage, Relocation.ThreadPage].some(type => type === entry.type);
      if (!isPage && !isTable(entry.type) && entry.type !== Relocation.Offset) {
        fail("this type is not known");
        continue;
      }
      const partner = isPage ? partners.get(`${entry.type + 1} ${keyOf(entry)}`) : word;
      const low = partner === undefined ? undefined : lowBitsIn(partner);
      const page = isPage ? pageIn(word, place) : undefined;
      if (isPage ? page === undefined : low === undefined) {
        fail("this instruction has no such address");
        continue;
      }
      const isAddition = partner !== undefined && (partner & 0x7fc00000) >>> 0 === 0x11000000;
      if (isTable(entry.type) && !isAddition) {
        if (!isPage) {
          const table = tableOfPage.get(keyOf(entry));
          if (table === undefined) fail("no page of a table goes with it");
          else node.references.push({ offset, kind: Kind.Offset12, target: table });
          continue;
        }
        if (low === undefined) {
          fail("nothing says which entry of the table this page is for");
          continue;
        }
        this.#checkEntry(page! + low, aim, this.#nameOf(object, entry), fail);
        add(Kind.Page21, page! + low, { address: page! + low });
        if (aim.address !== undefined) {
          add(Kind.Mark, aim.address, aim);
          this.#noteReader(page! + low, node.references.at(-1)!.target, fail);
        }
        continue;
      }
      const address = this.#oneOf(
        aim,
        found =>
          (page === undefined || pageOf(found) === page) && (low === undefined || found % pageBytes === low),
      );
      if (address === undefined)
        fail(`it leads to page ${page === undefined ? "?" : hex(page)} and ${low}, expected ${this.#describe(aim)}`);
      else if (isPage && low === undefined && aim.candidates !== undefined && aim.candidates.length > 1)
        fail("nothing says which of several equal constants this page is for");
      else add(isPage ? Kind.Page21 : Kind.Offset12, address, aim);
    }
  }

  /** Where the first values of the thread locals begin: a descriptor has the distance from there. */
  #startOfThreadLocals(): number {
    const types = [0x11, Type.ThreadZeros];
    return Math.min(...this.#image.sections.filter(({ type }) => types.includes(type & 0xff)).map(({ address }) => address));
  }

  #oneOf({ address, candidates }: Aim, fits: (address: number) => boolean): number | undefined {
    return (address === undefined ? (candidates ?? []) : [address]).find(fits);
  }

  #describe({ address, candidates, import: name }: Aim): string {
    return name ?? (address === undefined ? `one of ${(candidates ?? []).slice(0, 8).map(hex)}` : hex(address));
  }

  #touches(node: number, address: number): boolean {
    const { address: start, size } = this.nodes[node]!;
    return address >= start && address <= start + size;
  }

  /** The entry of the table of addresses that a stub jumps through. */
  #entryOfStub(address: number): number {
    const code = this.#image.bytesAt(address, stubBytes)!;
    const page = pageIn(code.readUInt32LE(0), address);
    const low = lowBitsIn(code.readUInt32LE(4));
    return page === undefined || low === undefined ? NaN : page + low;
  }

  /** Whether an entry of the table of addresses is that of a name. */
  #checkEntry(entry: number, aim: Aim, name: string, fail: (reason: string) => void): void {
    const imported = this.#image.imports.get(entry);
    if (!tablesOfAddresses.includes(this.#image.at(entry)?.name ?? "")) fail(`${hex(entry)} is in no table of addresses`);
    else if (imported !== undefined ? imported !== name : this.#image.pointers.get(entry) !== aim.address)
      fail(`the table has ${imported ?? hex(this.#image.pointers.get(entry) ?? 0)}, expected ${this.#describe(aim)}`);
  }

  /**
   * Whoever loads an entry of a table of addresses has a mark to what the entry leads to. A cut may leave out what the
   * entry alone refers to (`ReadsNoLeftOutData` in `cut-rules.ts`), so both have to mean the same node.
   */
  #noteReader(entry: number, target: number, fail: (reason: string) => void): void {
    const known = this.#targetOfEntry.get(entry);
    if (known !== undefined && known !== target) fail(`others that load ${hex(entry)} mean ${this.nodes[known]!.names[0]}`);
    this.#targetOfEntry.set(entry, target);
  }

  /** The records of `src/lokma/marks`: three words with a place in a function, the name it is marked with, and a number. */
  #readMarks(object: ObjectFile, section: ObjectSection): void {
    const fields = new Map([...relocationsOf(section)].map(entry => [entry.at, entry]));
    for (let at = 0; at + markBytes <= section.size; at += markBytes) {
      const [place, name] = [fields.get(at), fields.get(at + 8)];
      if (place === undefined || name === undefined) {
        this.failures.add(`${object.path}: a mark without a place or a name`);
        continue;
      }
      const from = this.#aimOf(object, place, Number(section.bytes!.readBigInt64LE(at)));
      if (from.address === undefined) {
        this.#marksOfAbsentCode++;
        continue;
      }
      const inBytes = Number(section.bytes!.readBigInt64LE(at + 8));
      const aim = this.#aimOf(object, name, inBytes);
      const source = this.nodeAt(from.start ?? from.address);
      const target = aim.address === undefined ? source : this.nodeAt(aim.address);
      const named = name.isExternal
        ? object.symbols[name.number]!.name
        : object.symbols.find(symbol => symbol.section === name.number && symbol.value === inBytes)?.name;
      if (named === undefined || source < 0 || target < 0) {
        this.failures.add(`${object.path}: a mark at ${hex(from.address)} is not understood`);
        continue;
      }
      const mark = { name: plainName(named), number: Number(section.bytes!.readBigInt64LE(at + 16)) };
      this.nodes[source]!.references.push({ offset: 0, kind: Kind.Mark, target, mark });
    }
  }

  #readSectionsOfLinker(): void {
    const image = this.#image;
    for (const section of image.sections) {
      const index = this.nodeAt(section.address);
      const node = this.nodes[index];
      if (section.size === 0 || section.bytes === undefined || node?.object !== "<internal>") continue;
      if (section.name === stubs)
        for (let offset = 0; offset < section.size; offset += stubBytes) {
          const entry = this.#entryOfStub(section.address + offset);
          if (!tablesOfAddresses.includes(image.at(entry)?.name ?? ""))
            this.failures.add(`the stub at ${hex(section.address + offset)} does not jump through a table of addresses`);
          const table = this.nodeAt(entry);
          node.references.push(
            { offset, kind: Kind.Page21, target: table, addend: entry - (this.nodes[table]?.address ?? 0) },
            { offset: offset + 4, kind: Kind.Offset12, target: table },
          );
        }
      if (section.name === initOffsets)
        for (let offset = 0; offset < section.size; offset += 4) {
          const target = this.nodeAt(image.base + section.bytes.readUInt32LE(offset));
          if (target < 0) this.failures.add(`${initOffsets} + ${hex(offset)} leads to no node`);
          else node.references.push({ offset, kind: Kind.Absolute32, target });
        }
      if (tablesOfAddresses.includes(section.name))
        for (let offset = 0; offset < section.size; offset += 8) {
          const place = section.address + offset;
          this.#coveredPointers.add(place);
          const address = image.pointers.get(place);
          if (address === undefined) continue;
          const target = this.nodeAt(address);
          const read = this.#targetOfEntry.get(place);
          if (read === undefined) this.failures.add(`${section.name} + ${hex(offset)}: nobody is known to load it`);
          else if (target < 0) this.failures.add(`${section.name} + ${hex(offset)}: no node at ${hex(address)}`);
          else if (read !== target)
            this.failures.add(
              `${section.name} + ${hex(offset)} leads to ${this.nodes[target]!.names[0]}, and code that loads it means ${this.nodes[read]!.names[0]}`,
            );
          else node.references.push({ offset, kind: Kind.Absolute64, target });
        }
    }
  }

  /** Whatever the dynamic linker writes has to be a reference that was read. */
  #checkPointers(): void {
    for (const place of [...this.#image.pointers.keys(), ...this.#image.imports.keys()])
      if (!this.#coveredPointers.has(place)) {
        const node = this.nodes[this.nodeAt(place)];
        this.failures.add(`nobody knows the pointer at ${hex(place)}, in ${node?.names[0] ?? this.#image.at(place)?.name}`);
      }
  }

  /**
   * Every place that an object leaves to the linker has a reference. `#hasBytes` has compared all other bytes, so a relocation
   * that nobody read would have shown there, and one that was read and lost shows here.
   */
  #checkFields(): void {
    for (const object of this.#objects)
      object.sections.forEach((section, index) => {
        const placed = object.pieces[index]!.filter(({ address }) => address !== undefined);
        if (placed.length === 0) return;
        const fields = [...relocationsOf(section)].map(({ at }) => at + section.address).sort((a, b) => a - b);
        let next = 0;
        for (const { start, end, address } of placed) {
          while (next < fields.length && fields[next]! < start) next++;
          if (next === fields.length || fields[next]! >= end) continue;
          const node = this.nodes[this.nodeAt(address!)]!;
          const known = new Set(node.references.flatMap(({ kind, offset }) => (kind === Kind.Mark ? [] : [offset])));
          for (; next < fields.length && fields[next]! < end; next++)
            if (!known.has(fields[next]! - start) && !this.#settled.has(address! + fields[next]! - start))
              this.failures.add(`${object.path}: ${node.names[0]} + ${hex(fields[next]! - start)} is left to the linker, and no reference says so`);
        }
      });
  }

  /** The same for code, without the objects. */
  #checkCode(): void {
    for (const node of this.nodes) {
      if (node.output !== ".text") continue;
      const known = new Map<number, number>();
      for (const { offset, kind } of node.references) if (kind !== Kind.Mark) known.set(offset, kind);
      const bytes = this.#image.bytesAt(node.address, node.size)!;
      for (const [offset, what] of waysWithoutReference(bytes, node.address, known))
        this.failures.add(`${node.names[0]} + ${hex(offset)} at ${hex(node.address + offset)}: ${what} without a reference`);
    }
  }

  /** Every record of a mark is in the tables, or stands in a function that is not in the executable. */
  #checkMarks(): void {
    const records = this.#objects
      .flatMap(({ sections }) => sections)
      .filter(({ segment, name }) => segment === "__DWARF" && name === marksSection)
      .reduce((sum, { size }) => sum + size / markBytes, 0);
    const read = this.nodes.reduce((sum, { references }) => sum + references.filter(({ mark }) => mark).length, 0);
    if (read + this.#marksOfAbsentCode !== records)
      this.failures.add(`${records} marks in the objects, ${read} read and ${this.#marksOfAbsentCode} in code that is not there`);
  }

  /** Every piece keeps the alignment that its object gives it, as the linker takes it. */
  #checkAlignment(): void {
    for (const { path, sections, pieces } of this.#objects)
      for (const { section, start, address, names } of pieces.flat()) {
        if (address === undefined) continue;
        const { alignment, address: first } = sections[section - 1]!;
        const wanted = Math.min(alignment, lowestBit(start - first));
        const node = this.nodes[this.nodeAt(address)]!;
        if (node.alignment < wanted)
          this.failures.add(`${path}: ${names[0]?.name} has an alignment of ${node.alignment}, and ${wanted} is asked for`);
      }
  }

  /** Nothing but padding may stand between two nodes of a section, and none may reach into the next. */
  #checkSections(): void {
    for (const section of this.#image.sections) {
      if (section.bytes === undefined || removedSections.test(section.name)) continue;
      let end = section.address;
      const checkGap = (next: number) => {
        const gap = section.bytes!.subarray(end - section.address, next - section.address);
        const isPadding = gap.every((byte, at) => byte === 0 || [0x1f, 0x20, 0x03, 0xd5][at % 4] === byte);
        if (!isPadding) this.failures.add(`${gap.length} unknown bytes at ${hex(end)} in ${section.name}`);
      };
      for (let at = this.#firstNodeFrom(section.address); at < this.nodes.length; at++) {
        const node = this.nodes[at]!;
        if (node.address >= section.address + section.size) break;
        if (node.address % node.alignment !== 0)
          this.failures.add(`${node.names[0]} at ${hex(node.address)} has no alignment of ${node.alignment}`);
        if (node.address < end) this.failures.add(`${node.names[0]} at ${hex(node.address)} lies in the node before it`);
        else if (node.address > end) checkGap(node.address);
        end = Math.max(end, node.address + node.size);
      }
      if (end < section.address + section.size) checkGap(section.address + section.size);
    }
  }

  #firstNodeFrom(address: number): number {
    let low = 0;
    let high = this.nodes.length;
    while (low < high) {
      const middle = (low + high) >> 1;
      if (this.nodes[middle]!.address < address) low = middle + 1;
      else high = middle;
    }
    return low;
  }
}

/**
 * The graph and the references for a cut. `graph` is that of the trimmable link: it says what the program starts with, and
 * what native add-ons ask for by name.
 */
export function readMachOTables(
  image: MachOImage,
  mapPath: string,
  graph: SectionGraph,
): { graph: SectionGraph; references: Reference[][]; failures: Failures } {
  const tables = new MachOTables(image, mapPath);
  const { nodes, failures } = tables;
  for (let old = 0; old < graph.count; old++) {
    const node = nodes[tables.nodeAt(graph.address[old]!)];
    if (node === undefined) continue;
    const isString = (image.at(node.address)!.type & 0xff) === Type.Strings;
    if (graph.isRoot[old] && !isString) node.isRoot = true;
    if (graph.isExported[old]) node.isExported = true;
  }
  const nameOf = ({ names }: Node) => {
    const real = names.filter(name => !madeUpName.test(name));
    return (real.length > 0 ? real : names).map(plainName);
  };
  const names = nodes.map(nameOf);
  const none = new Uint32Array(nodes.length + 1);
  const result: SectionGraph = {
    format: "macho",
    isArm64: true,
    count: nodes.length,
    placedCount: nodes.length,
    address: Float64Array.from(nodes, node => node.address),
    size: Float64Array.from(nodes, node => node.size),
    alignment: Uint32Array.from(nodes, node => node.alignment),
    output: nodes.map(node => node.output),
    object: nodes.map(node => node.object),
    section: names.map(list => list[0] ?? ""),
    successorStart: none,
    successors: new Uint32Array(0),
    isRoot: Uint8Array.from(nodes, node => Number(node.isRoot)),
    isExported: Uint8Array.from(nodes, node => Number(node.isExported)),
    isLiveWithoutReference: new Uint8Array(nodes.length),
    names,
    aliases: new Map(nodes.flatMap(({ aliases }, node) => (aliases.length > 0 ? [[node, aliases]] : []))),
    externalNames: graph.externalNames,
    stringHash: new Map(),
  };
  return { graph: result, references: nodes.map(node => node.references), failures };
}
