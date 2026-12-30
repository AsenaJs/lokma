/**
 * A linked Mach-O executable as `cut-macho.ts` and the rules for a cut read it: its sections with their bytes, in which
 * every pointer is the address that it stands for, and what the dynamic linker writes into it.
 */
import { closeSync, openSync } from "node:fs";
import { BuildError } from "../error.ts";
import { fixedName, readAt, stringAt } from "../trim/binary-reader.ts";
import { LC_SEGMENT_64 } from "../trim/macho-objects.ts";

const chainedFixups = 0x80000034;
const noChain = 0xffff;
const formatOfAddresses = 2;
const formatOfOffsets = 6;
const zeroFill = [0x1, 0xc, 0x12];
const executable = 4;
const writable = 1;
const loaded = 2;

export interface ImageSection {
  segment: string;
  /** `__TEXT,__text`. */
  name: string;
  address: number;
  size: number;
  /** The bits that ELF has for these: 1 can be written, 2 is loaded, 4 is code. */
  flags: number;
  alignment: number;
  /** `flags` of the section in the file: its type and attributes. */
  type: number;
  /** Nothing for a section of zeros that the file does not have. */
  bytes: Buffer | undefined;
}

interface Segment {
  name: string;
  address: number;
  size: number;
  bytes: Buffer;
}

export class MachOImage {
  readonly sections: ImageSection[] = [];
  /** The address that a pointer in the image has, by the address of the pointer. */
  readonly pointers = new Map<number, number>();
  /** The name that the dynamic linker looks up for a pointer, by the address of the pointer. */
  readonly imports = new Map<number, string>();
  readonly base: number;
  readonly #segments: Segment[] = [];

  constructor(path: string) {
    const fd = openSync(path, "r");
    try {
      const commands = readAt(fd, 32, readAt(fd, 0, 32).readUInt32LE(20));
      let fixups: Buffer | undefined;
      for (let at = 0; at < commands.length; at += commands.readUInt32LE(at + 4)) {
        const kind = commands.readUInt32LE(at);
        if (kind === chainedFixups) fixups = readAt(fd, commands.readUInt32LE(at + 8), commands.readUInt32LE(at + 12));
        if (kind === LC_SEGMENT_64) this.#readSegment(fd, commands, at);
      }
      this.base = this.#segments.find(({ name }) => name === "__TEXT")?.address ?? 0;
      if (fixups === undefined) throw new BuildError("the executable has no chained fixups", { file: path });
      this.#readFixups(fixups, path);
    } finally {
      closeSync(fd);
    }
  }

  #readSegment(fd: number, commands: Buffer, at: number): void {
    const address = Number(commands.readBigUInt64LE(at + 24));
    const inFile = Number(commands.readBigUInt64LE(at + 48));
    const segment = {
      name: fixedName(commands, at + 8),
      address,
      size: Number(commands.readBigUInt64LE(at + 32)),
      bytes: readAt(fd, Number(commands.readBigUInt64LE(at + 40)), inFile),
    };
    this.#segments.push(segment);
    const canBeWritten = (commands.readUInt32LE(at + 60) & 2) !== 0 && segment.name !== "__DATA_CONST";
    for (let index = 0; index < commands.readUInt32LE(at + 64); index++) {
      const section = at + 72 + index * 80;
      const start = Number(commands.readBigUInt64LE(section + 32));
      const size = Number(commands.readBigUInt64LE(section + 40));
      const type = commands.readUInt32LE(section + 64);
      const name = fixedName(commands, section);
      this.sections.push({
        segment: segment.name,
        name: segment.name + "," + name,
        address: start,
        size,
        alignment: 2 ** commands.readUInt32LE(section + 52),
        type,
        flags: loaded | (canBeWritten ? writable : 0) | (/^__(text|stubs)$/.test(name) ? executable : 0),
        bytes: zeroFill.includes(type & 0xff) ? undefined : segment.bytes.subarray(start - address, start - address + size),
      });
    }
  }

  /** Follows every chain, and writes in place of each entry the address that it stands for, or zero for an import. */
  #readFixups(fixups: Buffer, path: string): void {
    const refuse = (reason: string): never => {
      throw new BuildError(`the chained fixups of the executable are not understood: ${reason}`, { file: path });
    };
    const starts = fixups.readUInt32LE(4);
    const imports = fixups.readUInt32LE(8);
    const symbols = fixups.readUInt32LE(12);
    if (fixups.readUInt32LE(20) !== 1) refuse(`imports of the format ${fixups.readUInt32LE(20)}`);
    if (fixups.readUInt32LE(24) !== 0) refuse("packed names");
    const nameOf = (ordinal: number) =>
      stringAt(fixups, symbols + (fixups.readUInt32LE(imports + ordinal * 4) >>> 9));
    const count = fixups.readUInt32LE(starts);
    for (let index = 0; index < count; index++) {
      const offset = fixups.readUInt32LE(starts + 4 + index * 4);
      if (offset === 0) continue;
      const at = starts + offset;
      const format = fixups.readUInt16LE(at + 6);
      if (format !== formatOfAddresses && format !== formatOfOffsets) refuse(`pointers of the format ${format}`);
      const sizeOfPage = fixups.readUInt16LE(at + 4);
      const segment = this.#segments[index]!;
      for (let page = 0; page < fixups.readUInt16LE(at + 20); page++) {
        const first = fixups.readUInt16LE(at + 22 + page * 2);
        if (first === noChain) continue;
        if (first >= sizeOfPage) refuse("a page with several chains");
        for (let place = page * sizeOfPage + first; ;) {
          const low = segment.bytes.readUInt32LE(place);
          const high = segment.bytes.readUInt32LE(place + 4);
          let address = 0;
          if (high >>> 31 === 1) {
            if ((low >>> 24) !== 0 || (high & 0x7ffff) !== 0) refuse("an import with an addend");
            this.imports.set(segment.address + place, nameOf(low & 0xffffff));
          } else {
            if ((high >>> 4 & 0xff) !== 0) refuse("a pointer with a tag");
            address = low + (high & 15) * 0x100000000 + (format === formatOfOffsets ? this.base : 0);
            this.pointers.set(segment.address + place, address);
          }
          segment.bytes.writeBigUInt64LE(BigInt(address), place);
          const next = (high >>> 19) & 0xfff;
          if (next === 0) break;
          place += next * 4;
        }
      }
    }
  }

  named(name: string): ImageSection | undefined {
    return this.sections.find(section => section.name === name);
  }

  at(address: number): ImageSection | undefined {
    return this.sections.find(section => address >= section.address && address < section.address + section.size);
  }

  /** The bytes from `address` on, as many as there are up to `length`. */
  bytesAt(address: number, length: number): Buffer | undefined {
    const section = this.at(address);
    return section?.bytes?.subarray(address - section.address, address - section.address + length);
  }
}
