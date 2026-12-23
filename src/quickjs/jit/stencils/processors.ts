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
