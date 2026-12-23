/** The object files of clang, as far as `stencils.ts` needs them. Every format gives the same sections, symbols and relocations. */

export interface Section {
  name: string;
  bytes: Buffer;
}

export interface ObjectSymbol {
  name: string;
  /** Not there if another file defines the symbol. */
  section?: number;
  value: number;
}

/**
 * - `number`: 32 bits, the value itself.
 * - `distance`: 32 bits, from the hole to the value.
 * - `page`, `offset`: arm64, `adrp` and the 12 bits that `add` puts on top.
 * - `branch`: arm64, a jump or a call.
 */
export type RelocationKind = "number" | "distance" | "page" | "offset" | "branch";

export interface Relocation {
  at: number;
  kind: RelocationKind;
  symbol: ObjectSymbol;
  addend: number;
  /** A distance counts from the end of the instruction, this many bytes behind the hole. The addend has it already. */
  behind: number;
}

export abstract class ObjectFile {
  sections: Section[] = [];
  symbols: ObjectSymbol[] = [];

  /** With offsets from the start of the section. */
  abstract relocations(section: number): Relocation[];

  /** The size of one constant in a section that has nothing else, 0 for every other section. */
  abstract sizeOfConstants(section: number): number;

  functionAt(section: number, offset: number): string | undefined {
    if (!/text/.test(this.sections[section].name)) return undefined;
    const symbol = this.symbols.find(
      symbol => symbol.section === section && symbol.value === offset && /^[A-Za-z_]\w*$/.test(symbol.name),
    );
    if (!symbol) throw new Error(`no function at ${offset} in ${this.sections[section].name}`);
    return symbol.name;
  }

  /** A function or a table: from its symbol to the next one, or to the end of the section. */
  part(name: string): { bytes: Buffer; relocations: Relocation[] } {
    const symbol = this.symbols.find(symbol => symbol.name === name && symbol.section !== undefined);
    if (!symbol) throw new Error(`no symbol ${name}`);
    const { bytes } = this.sections[symbol.section!];
    const start = symbol.value;
    const behind = this.symbols.filter(other => other.section === symbol.section && other.value > start);
    const end = Math.min(bytes.length, ...behind.map(other => other.value));
    return {
      bytes: bytes.subarray(start, end),
      relocations: this.relocations(symbol.section!)
        .filter(({ at }) => at >= start && at < end)
        .map(relocation => ({ ...relocation, at: relocation.at - start })),
    };
  }
}

export function textAt(data: Buffer, start: number): string {
  return data.toString("latin1", start, data.indexOf(0, start));
}

const u64 = (data: Buffer, offset: number) => Number(data.readBigUInt64LE(offset));

const SHT_SYMTAB = 2;
const SHT_RELA = 4;
const SHT_NOBITS = 8;
const SHT_SYMTAB_SHNDX = 18;
const SHN_UNDEF = 0;
const SHN_XINDEX = 0xffff;

const ELF_KINDS: Record<number, Record<number, RelocationKind>> = {
  62: { 2: "distance", 4: "distance", 10: "number", 11: "number" },
  183: { 275: "page", 277: "offset", 282: "branch", 283: "branch" },
};

/** ELF, 64 bits. */
export class ElfFile extends ObjectFile {
  readonly #headers: { type: number; info: number; link: number }[] = [];
  readonly #machine: number;

  constructor(readonly data: Buffer) {
    super();
    const headers = u64(data, 0x28);
    const count = data.readUInt16LE(0x3c);
    const names = data.readUInt16LE(0x3e);
    this.#machine = data.readUInt16LE(0x12);
    if (count === 0 || names === SHN_XINDEX) throw new Error("the object has too many sections");
    const startOf = (section: number) => u64(data, headers + 64 * section + 24);
    for (let i = 0; i < count; i++) {
      const o = headers + 64 * i;
      const type = data.readUInt32LE(o + 4);
      this.#headers.push({ type, link: data.readUInt32LE(o + 40), info: data.readUInt32LE(o + 44) });
      this.sections.push({
        name: textAt(data, startOf(names) + data.readUInt32LE(o)),
        bytes: data.subarray(startOf(i), type === SHT_NOBITS ? startOf(i) : startOf(i) + u64(data, o + 32)),
      });
    }
    const table = this.#headers.findIndex(header => header.type === SHT_SYMTAB);
    if (table < 0) throw new Error("the object has no symbols");
    const more = this.#headers.findIndex(header => header.type === SHT_SYMTAB_SHNDX);
    const { bytes } = this.sections[table];
    for (let o = 0; o < bytes.length; o += 24) {
      const index = bytes.readUInt16LE(o + 6);
      this.symbols.push({
        name: textAt(data, startOf(this.#headers[table].link) + bytes.readUInt32LE(o)),
        section:
          index === SHN_UNDEF ? undefined : index === SHN_XINDEX ? this.sections[more].bytes.readUInt32LE(o / 6) : index,
        value: u64(bytes, o + 8),
      });
    }
  }

  relocations(section: number): Relocation[] {
    const table = this.#headers.findIndex(header => header.type === SHT_RELA && header.info === section);
    const bytes = table < 0 ? Buffer.alloc(0) : this.sections[table].bytes;
    return Array.from({ length: bytes.length / 24 }, (_, i) => {
      const type = bytes.readUInt32LE(24 * i + 8);
      const kind = ELF_KINDS[this.#machine]?.[type];
      if (!kind) throw new Error(`relocation ${type} in ${this.sections[section].name}`);
      return {
        at: u64(bytes, 24 * i),
        kind,
        symbol: this.symbols[bytes.readUInt32LE(24 * i + 12)],
        addend: Number(bytes.readBigInt64LE(24 * i + 16)),
        behind: kind === "distance" ? 4 : 0,
      };
    });
  }

  sizeOfConstants(section: number): number {
    return Number(/^\.rodata\.cst(\d+)$/.exec(this.sections[section].name)?.[1] ?? 0);
  }
}

const LC_SYMTAB = 0x2;
const LC_SEGMENT_64 = 0x19;
const N_SECT = 0x0e;
const ARM64_RELOC_ADDEND = 10;
const MACH_KINDS: Record<number, RelocationKind> = { 2: "branch", 3: "page", 4: "offset" };

/** Mach-O for arm64. Symbols have an underscore in front, which is taken away. `ltmp0` and so on are marks of the assembler. */
export class MachFile extends ObjectFile {
  readonly #relocations: { offset: number; count: number }[] = [];

  constructor(readonly data: Buffer) {
    super();
    const addresses: number[] = [];
    let table = 0;
    for (let o = 32, i = data.readUInt32LE(16); i > 0; i--, o += data.readUInt32LE(o + 4)) {
      const command = data.readUInt32LE(o);
      if (command === LC_SYMTAB) table = o;
      if (command !== LC_SEGMENT_64) continue;
      for (let s = o + 72, n = data.readUInt32LE(o + 64); n > 0; n--, s += 80) {
        const start = data.readUInt32LE(s + 48);
        this.sections.push({
          name: data.toString("latin1", s, s + 16).replace(/\0.*$/s, ""),
          bytes: data.subarray(start, start === 0 ? 0 : start + u64(data, s + 40)),
        });
        addresses.push(u64(data, s + 32));
        this.#relocations.push({ offset: data.readUInt32LE(s + 56), count: data.readUInt32LE(s + 60) });
      }
    }
    if (!table) throw new Error("the object has no symbols");
    const strings = data.readUInt32LE(table + 16);
    for (let o = data.readUInt32LE(table + 8), n = data.readUInt32LE(table + 12); n > 0; n--, o += 16) {
      const section = (data[o + 4] & N_SECT) === N_SECT ? data[o + 5] - 1 : undefined;
      this.symbols.push({
        name: textAt(data, strings + data.readUInt32LE(o)).replace(/^_|^ltmp\d+$/, ""),
        section,
        value: section === undefined ? 0 : u64(data, o + 8) - addresses[section],
      });
    }
  }

  relocations(section: number): Relocation[] {
    const { offset, count } = this.#relocations[section];
    const found: Relocation[] = [];
    let addend = 0;
    for (let o = offset; o < offset + 8 * count; o += 8) {
      const word = this.data.readUInt32LE(o + 4);
      const type = word >>> 28;
      const number = word & 0xffffff;
      if (type === ARM64_RELOC_ADDEND) {
        addend = (number << 8) >> 8;
        continue;
      }
      const kind = MACH_KINDS[type];
      const isOfSymbol = (word >>> 27) & 1;
      if (!kind || !isOfSymbol) throw new Error(`relocation ${type} in ${this.sections[section].name}`);
      found.push({ at: this.data.readUInt32LE(o), kind, symbol: this.symbols[number], addend, behind: 0 });
      addend = 0;
    }
    return found;
  }

  sizeOfConstants(section: number): number {
    return Number(/^__literal(\d+)$/.exec(this.sections[section].name)?.[1] ?? 0);
  }
}

const IMAGE_REL_AMD64_ADDR32 = 2;
const IMAGE_REL_AMD64_REL32 = 4;
const IMAGE_REL_AMD64_REL32_5 = 9;
const TOO_MANY_RELOCATIONS = 0xffff;

/** COFF for x64. What is added to an address stands in the hole itself. */
export class CoffFile extends ObjectFile {
  readonly #relocations: { offset: number; count: number }[] = [];

  constructor(readonly data: Buffer) {
    super();
    const table = data.readUInt32LE(8);
    const count = data.readUInt32LE(12);
    const strings = table + 18 * count;
    for (let i = 0, o = 20 + data.readUInt16LE(16); i < data.readUInt16LE(2); i++, o += 40) {
      const name = data.toString("latin1", o, o + 8).replace(/\0.*$/s, "");
      const start = data.readUInt32LE(o + 20);
      this.sections.push({
        name: name.startsWith("/") ? textAt(data, strings + Number(name.slice(1))) : name,
        bytes: data.subarray(start, start === 0 ? 0 : start + data.readUInt32LE(o + 16)),
      });
      this.#relocations.push({ offset: data.readUInt32LE(o + 24), count: data.readUInt16LE(o + 32) });
    }
    for (let i = 0; i < count; i++) {
      const o = table + 18 * i;
      const section = data.readInt16LE(o + 12);
      const isLong = data.readUInt32LE(o) === 0;
      this.symbols.push({
        name: isLong ? textAt(data, strings + data.readUInt32LE(o + 4)) : data.toString("latin1", o, o + 8).replace(/\0.*$/s, ""),
        section: section > 0 ? section - 1 : undefined,
        value: data.readUInt32LE(o + 8),
      });
      for (let more = data[o + 17]; more > 0; more--, i++) this.symbols.push({ name: "", value: 0 });
    }
  }

  relocations(section: number): Relocation[] {
    const { offset, count } = this.#relocations[section];
    const { name, bytes } = this.sections[section];
    if (count === TOO_MANY_RELOCATIONS) throw new Error(`too many relocations in ${name}`);
    return Array.from({ length: count }, (_, i) => {
      const at = this.data.readUInt32LE(offset + 10 * i);
      const symbol = this.symbols[this.data.readUInt32LE(offset + 10 * i + 4)];
      const type = this.data.readUInt16LE(offset + 10 * i + 8);
      const isDistance = type >= IMAGE_REL_AMD64_REL32 && type <= IMAGE_REL_AMD64_REL32_5;
      if (!isDistance && type !== IMAGE_REL_AMD64_ADDR32) throw new Error(`relocation ${type} in ${name}`);
      const behind = isDistance ? 4 + type - IMAGE_REL_AMD64_REL32 : 0;
      return { at, kind: isDistance ? "distance" : "number", symbol, addend: bytes.readInt32LE(at) - behind, behind };
    });
  }

  /** Constants of 4, 8 and 16 bytes lie side by side, each at a multiple of its size, so 16 bytes always have a whole one. */
  sizeOfConstants(section: number): number {
    return this.sections[section].name === ".rdata" ? 16 : 0;
  }
}
