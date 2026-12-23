/** What the relocations of a processor become in the tables that `t2_native.h` reads. */
import type { RelocationKind } from "./objects.ts";

/** `what` is one of `T2_IS_A` and the names after it in `t2_native.h`, `kind` one of the kinds in the `t2_code_*.h` of the processor. */
export interface Hole {
  at: number;
  what: number;
  kind: number;
  addend: number;
}

/** `isNumber` is true for the operands that are a number of 32 bits, everything else is an address that is only known as a distance. */
export interface Value {
  at: number;
  kind: RelocationKind;
  what: number;
  addend: number;
  isNumber: boolean;
}

export interface Processor {
  /** May change instructions in `code`. The values come in the order of their places. */
  holes(code: Buffer, values: Value[]): Hole[];
  /** The bytes of the jump that ends the code, 0 if this hole does not belong to one. */
  sizeOfLastJump(code: Buffer, hole: Hole): number;
}

const JMP = 0xe9;

/** `T2_HOLE_NUMBER` and `T2_HOLE_DISTANCE`. */
export const x64: Processor = {
  holes: (code, values) =>
    values.map(({ at, kind, what, addend, isNumber }) => {
      if (kind !== (isNumber ? "number" : "distance")) throw new Error(`a ${kind} at ${at} would tie the code to its address`);
      code.writeInt32LE(0, at);
      return { at, what, kind: isNumber ? 0 : 1, addend };
    }),
  sizeOfLastJump: (code, { at }) => (at === code.length - 4 && code[at - 1] === JMP ? 5 : 0),
};

const ADRP = [0x9f000000, 0x90000000];
const ADD = [0xffc00000, 0x91000000];
const B = [0xfc000000, 0x14000000];
const MOVZ = 0xd2800000;
const MOVK_16 = 0xf2a00000;
const is = (word: number, [mask, bits]: number[]) => (word & mask) >>> 0 === bits;

/**
 * `T2_HOLE_LOWER` and those after it. Clang only knows addresses here, so a number comes as `adrp` and `add`, too. Such a pair becomes `movz`
 * and `movk`, which is right only if both work on one register and stand together.
 */
export const arm64: Processor = {
  holes(code, values) {
    const kinds = { page: 2, offset: 3, branch: 4 };
    return values.map(({ at, kind, what, addend, isNumber }, i) => {
      if (kind === "number" || kind === "distance") throw new Error(`a ${kind} at ${at} does not exist on arm64`);
      const word = code.readUInt32LE(at);
      if ((kind === "page" && !is(word, ADRP)) || (kind === "offset" && !is(word, ADD)))
        throw new Error(`unknown instruction ${word.toString(16)} at ${at}`);
      if (!isNumber) return { at, what, kind: kinds[kind], addend };
      const other = kind === "page" ? values[i + 1] : values[i - 1];
      const isPair = other?.kind === (kind === "page" ? "offset" : "page") && other.what === what && other.addend === addend;
      const register = word & 31;
      if (kind === "branch" || !isPair || other.at !== at + (kind === "page" ? 4 : -4)) throw new Error(`half a number at ${at}`);
      const isOneRegister = (code.readUInt32LE(other.at) & 31) === register && (kind === "page" || ((word >>> 5) & 31) === register);
      if (!isOneRegister) throw new Error(`a number in two registers at ${at}`);
      code.writeUInt32LE(((kind === "page" ? MOVZ : MOVK_16) | register) >>> 0, at);
      return { at, what, kind: kind === "page" ? 0 : 1, addend };
    });
  },
  sizeOfLastJump: (code, { at }) => (at === code.length - 4 && is(code.readUInt32LE(at), B) ? 4 : 0),
};
