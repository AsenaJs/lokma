/**
 * What the tables for a cut read from machine code of arm64: the address in an instruction, the arms of a jump table and
 * the calls through a table of methods. The names and numbers of the relocations are those of ELF.
 */

/** The relocations of ELF for arm64 that an object of the runtime has. */
export const Arm64 = {
  None: 0,
  Absolute64: 257,
  Absolute32: 258,
  Relative32: 261,
  Literal19: 273,
  Address21: 274,
  Page21: 275,
  Page21NoCheck: 276,
  Add12: 277,
  Load8: 278,
  Branch14: 279,
  Branch19: 280,
  Jump26: 282,
  Call26: 283,
  Load16: 284,
  Load32: 285,
  Load64: 286,
  Load128: 299,
  TablePage21: 311,
  TableLoad12: 312,
  Plt32: 314,
  ThreadTablePage21: 541,
  ThreadTableLoad12: 542,
} as const;

/** The first and the last relocation for the address of a thread local, which has no section. */
export const isForThreadLocal = (type: number) => type >= 512 && type <= 573;

const lowBits: ReadonlySet<number> = new Set([
  Arm64.Add12,
  Arm64.Load8,
  Arm64.Load16,
  Arm64.Load32,
  Arm64.Load64,
  Arm64.Load128,
]);

/** Whether the instruction holds the last twelve bits of an address, and another one the page. */
export const holdsLowBits = (type: number) => lowBits.has(type);

const signed = (value: number, bits: number) => (value << (32 - bits)) >> (32 - bits);

/** `ADRP`: the page that the instruction at `place` names. Undefined: it is another instruction. */
export function pageIn(word: number, place: number): number | undefined {
  if ((word & 0x9f000000) >>> 0 !== 0x90000000) return undefined;
  return place - (place % 4096) + signed((((word >>> 5) & 0x7ffff) << 2) | ((word >>> 29) & 3), 21) * 4096;
}

/** The last twelve bits of an address in `ADD` or in a load or store. Undefined: it is another instruction. */
export function lowBitsIn(word: number): number | undefined {
  const value = (word >>> 10) & 0xfff;
  if ((word & 0x7fc00000) >>> 0 === 0x11000000) return value;
  if ((word & 0x3b000000) >>> 0 !== 0x39000000) return undefined;
  const isVector = (word & 0x04000000) !== 0;
  const scale = isVector && (word & 0x00800000) !== 0 && word >>> 30 === 0 ? 4 : word >>> 30;
  return value * 2 ** scale;
}

/** Where the branch, the `ADR` or the load at `place` leads to. Undefined: it is none of them. */
export function targetIn(word: number, place: number): number | undefined {
  if ((word & 0x7c000000) >>> 0 === 0x14000000) return place + signed(word & 0x3ffffff, 26) * 4;
  const isConditional = (word & 0xff000000) >>> 0 === 0x54000000 || (word & 0x7e000000) >>> 0 === 0x34000000;
  const isLiteral = (word & 0x3b000000) >>> 0 === 0x18000000;
  if (isConditional || isLiteral) return place + signed((word >>> 5) & 0x7ffff, 19) * 4;
  if ((word & 0x7e000000) >>> 0 === 0x36000000) return place + signed((word >>> 5) & 0x3fff, 14) * 4;
  if ((word & 0x9f000000) >>> 0 === 0x10000000)
    return place + signed((((word >>> 5) & 0x7ffff) << 2) | ((word >>> 29) & 3), 21);
  return undefined;
}

/** ADR. */
const isNearAddress = (word: number) => (word & 0x9f000000) >>> 0 === 0x10000000;
/** A branch, a call, a return, or anything else behind which another way can lead. */
const endsStraightCode = (word: number) => (word & 0x1c000000) >>> 0 === 0x14000000;
/**
 * The general registers that an instruction writes. Where others have the one that they write, a store has one that it only
 * reads, and so has a load of a vector. One too many hides a missing reference, one too few makes a right one look missing:
 * an atomic instruction has one too many.
 */
export function registersWrittenIn(word: number): number[] {
  const [first, base, second, status] = [word & 31, (word >>> 5) & 31, (word >>> 10) & 31, (word >>> 16) & 31];
  const has = (bit: number) => ((word >>> bit) & 1) === 1;
  if (!has(27) || has(25)) return [first];
  const [isLoad, isVector] = [has(22), has(26)];
  switch ((word >>> 27) & 7) {
    case 0b001:
      if (isVector) return has(23) ? [base] : [];
      return isLoad ? [first, second, status] : [status];
    case 0b101:
      return [...(isLoad && !isVector ? [first, second] : []), ...(has(23) ? [base] : [])];
    case 0b111: {
      const isUnscaled = !has(24) && !has(21);
      const isAtomic = !has(24) && has(21) && !(has(11) && !has(10));
      const isPrefetch = !isAtomic && word >>> 30 === 3 && ((word >>> 22) & 3) === 2;
      const isStore = ((word >>> 22) & 3) === 0 && !isAtomic;
      const written = isStore || isVector || isPrefetch ? [] : [first];
      return isUnscaled && has(10) ? [...written, base] : written;
    }
    default:
      return isVector ? [] : [first];
  }
}

/**
 * The places in a piece of code at `start` that lead out of it, and at which `known` has no kind of a reference: such a
 * place would lead beside its target as soon as one of the two moves. That is every branch and every load from a near
 * address with a target outside, every ADRP, and every instruction that takes the page of one as its base, in the straight
 * code behind it. ADR is left out: it stays in its piece, and text between code can look like one.
 */
export function* waysWithoutReference(
  code: Buffer,
  start: number,
  known: ReadonlyMap<number, number>,
): Generator<[offset: number, what: string]> {
  /** The registers that have a page with a reference at the moment. */
  const pages = new Set<number>();
  for (let offset = 0; offset + 4 <= code.length; offset += 4) {
    const word = code.readUInt32LE(offset);
    const isPage = pageIn(word, start + offset) !== undefined;
    const target = isPage || isNearAddress(word) ? undefined : targetIn(word, start + offset);
    if (isPage && !known.has(offset)) yield [offset, "a page"];
    if (target !== undefined && (target < start || target >= start + code.length) && !known.has(offset))
      yield [offset, `a way to 0x${target.toString(16)}`];
    if (lowBitsIn(word) !== undefined && pages.has((word >>> 5) & 31) && !known.has(offset))
      yield [offset, "the place in a page"];
    if (endsStraightCode(word)) pages.clear();
    else for (const register of registersWrittenIn(word)) pages.delete(register);
    if (isPage && known.get(offset) === kindOfPage) pages.add(word & 31);
  }
}

/** `Kind.Page21` in `cut-tables.ts`. */
const kindOfPage = 6;

/**
 * As `methodsCalledIn` in `cut-text.ts`: the places in a table of virtual methods that the code may call, which are the
 * distances of all its loads of eight bytes if it calls a register at all.
 */
export function methodsCalledInArm64(code: Uint8Array): Set<number> {
  const found = new Set<number>();
  const view = new DataView(code.buffer, code.byteOffset, code.byteLength);
  let callsRegister = false;
  for (let at = 0; at + 4 <= code.length; at += 4) {
    const word = view.getUint32(at, true);
    const isCall = [0xd61f0000, 0xd63f0000].includes((word & 0xfffffc1f) >>> 0);
    callsRegister ||= isCall;
    if ((word & 0xffc00000) >>> 0 === 0xf9400000) found.add(((word >>> 10) & 0xfff) * 8);
    if ((word & 0xffe00000) >>> 0 === 0xf8400000) found.add(signed((word >>> 12) & 0x1ff, 9));
    if ((word & 0xfe400000) >>> 0 === 0xa8400000) {
      const first = signed((word >>> 15) & 0x7f, 7) * 8;
      found.add(first).add(first + 8);
    }
  }
  return callsRegister ? found : new Set();
}

export interface Instruction {
  address: number;
  mnemonic: string;
  operands: string[];
}

function read(listing: string): Instruction[] {
  return listing.split("\n").flatMap(line => {
    const match = /^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$/.exec(line);
    if (match === null) return [];
    const text = match[3]!.split(/\s*(?:<|\/\/|;)/)[0]!.trim();
    const operands = text === "" ? [] : text.split(/,\s*(?![^\[]*\])/);
    return [{ address: parseInt(match[1]!, 16), mnemonic: match[2]!, operands }];
  });
}

/** `8` for `w8` and `x8`. */
const registerOf = (operand: string | undefined) => /^[wx](\d+)$/.exec(operand ?? "")?.[1];

const branch = /^(?:b|b\.[a-z]+|cbn?z|tbn?z)$/;
const isEnd = ({ mnemonic }: Instruction) => /^(?:b|br|ret|retaa|retab|brk|udf)$/.test(mnemonic);
const numberIn = (operand: string | undefined) => {
  const found = /^#?(-?0x[0-9a-f]+|-?\d+)$/.exec(operand ?? "")?.[1];
  return found === undefined ? undefined : found.startsWith("-") ? -Number(found.slice(1)) : Number(found);
};

/** Where a direct jump leads to. */
const directTarget = ({ mnemonic, operands }: Instruction) =>
  branch.test(mnemonic) ? numberIn(operands.at(-1)) : undefined;

const writesNothing = /^(?:cmp|cmn|tst|ccmp|ccmn|nop|bti|paciasp|pacibsp|prfm|b\.[a-z]+|cbn?z|tbn?z|b|st[a-z]*)$/;
const writesFirst =
  /^(?:mov[znk]?|adds?|subs?|and|orr|eor|orn|bic|neg|mvn|lsl|lsr|asr|ror|[us]bfx|[us]bfiz|bfi|bfxil|[us]xt[bhw]|csel|csinc|csinv|csneg|cset|csetm|cinc|adrp?|ldu?r[a-z]*|mul|madd|msub|clz|rbit|rev|fmov|movi)$/;
const writesFirstTwo = /^ldn?p(?:sw)?$/;

/** The numbers of the registers that an instruction writes. Undefined: it is not known. */
function written({ mnemonic, operands }: Instruction): string[] | undefined {
  const base = operands.flatMap(operand => {
    const isWrittenBack = operand.endsWith("]!") || (operand.startsWith("[") && operand !== operands.at(-1));
    return isWrittenBack ? (registerOf(/^\[(\w+)/.exec(operand)?.[1]) ?? []) : [];
  });
  if (writesNothing.test(mnemonic)) return base;
  const count = writesFirst.test(mnemonic) ? 1 : writesFirstTwo.test(mnemonic) ? 2 : undefined;
  if (count === undefined) return undefined;
  return [...base, ...operands.slice(0, count).flatMap(name => registerOf(name) ?? [])];
}

interface Jump {
  at: number;
  table: number;
  base: number;
  /** One or two bytes count instructions, four count bytes and have a sign. */
  entryBytes: 1 | 2 | 4;
  /** The number of the register with the index. */
  index: string;
  /** Where the index is still that of the table. */
  indexAt: number;
}

/** For the load of an entry, what stands in it and how its instructions look. */
const tableForms: Record<string, { entryBytes: Jump["entryBytes"]; pattern: RegExp; scale: string | undefined }> = {
  ldrb: { entryBytes: 1, pattern: /^\[x(\d+), x(\d+)\]$/, scale: "lsl #2" },
  ldrh: { entryBytes: 2, pattern: /^\[x(\d+), x(\d+), lsl #1\]$/, scale: "lsl #2" },
  ldrsw: { entryBytes: 4, pattern: /^\[x(\d+), x(\d+), lsl #2\]$/, scale: undefined },
};

/**
 * A jump through a table of distances, which are counted in instructions from a place in the code:
 *
 *     adrp x9, table; add x9, x9, #low; adr x10, base; ldrb w11, [x9, x8]; add x10, x10, x11, lsl #2; br x10
 *
 * Or in bytes, with `ldrsw x11, [x9, x8, lsl #2]; add x10, x10, x11`, in a function whose length the compiler does not know.
 */
function readJump(instructions: Instruction[], at: number): Jump | undefined {
  let position = at;
  const definition = (register: string | undefined): Instruction | undefined => {
    if (register === undefined) return undefined;
    for (let back = position - 1; back >= 0; back--) {
      const instruction = instructions[back]!;
      const targets = written(instruction);
      if (targets === undefined || branch.test(instruction.mnemonic)) return undefined;
      if (!targets.includes(register)) continue;
      position = back;
      return instruction;
    }
    return undefined;
  };
  const target = registerOf(instructions[at]!.operands[0]);
  const sum = definition(target);
  if (sum?.mnemonic !== "add" || registerOf(sum.operands[0]) !== target) return undefined;
  const behindSum = position;
  const load = definition(registerOf(sum.operands[2]));
  const form = tableForms[load?.mnemonic ?? ""];
  if (form === undefined || sum.operands[3] !== form.scale) return undefined;
  const { entryBytes, pattern } = form;
  const [, tableRegister, index] = pattern.exec(load?.operands[1] ?? "") ?? [];
  if (index === undefined) return undefined;
  const indexAt = position;
  const low = definition(tableRegister);
  const lowBits = numberIn(low?.operands[2]);
  if (low?.mnemonic !== "add" || registerOf(low.operands[1]) !== tableRegister || lowBits === undefined) return undefined;
  const page = definition(tableRegister);
  const pageAddress = numberIn(page?.operands[1]);
  if (page?.mnemonic !== "adrp" || pageAddress === undefined) return undefined;
  position = behindSum;
  const start = definition(registerOf(sum.operands[1]));
  const base = numberIn(start?.operands[1]);
  if (start?.mnemonic !== "adr" || base === undefined) return undefined;
  return { at, table: pageAddress + lowBits, base, entryBytes, index, indexAt };
}

/**
 * Whether the index of the jump is what was loaded, or what the function was given, and nothing that was computed from it, and
 * the largest one that the code lets through, if it asks. As `isIndexUnchanged` in `cut-text.ts` follows it for x64.
 */
function followIndex(
  instructions: Instruction[],
  jump: Jump,
  targets: Set<number>,
  entries: Set<number>,
): { largest: number | undefined } | undefined {
  let register = jump.index;
  let largest: number | undefined;
  for (let at = jump.indexAt - 1; at >= 0; at--) {
    const next = instructions[at + 1]!.address;
    if (targets.has(next)) {
      if (entries.has(next) || !isEnd(instructions[at]!)) return undefined;
      const jumps = instructions.flatMap((instruction, from) => (directTarget(instruction) === next ? [from] : []));
      if (jumps.length !== 1 || jumps[0]! > at) return undefined;
      at = jumps[0]!;
    }
    const instruction = instructions[at]!;
    const { mnemonic, operands } = instruction;
    const writes = written(instruction);
    if (writes === undefined) return undefined;
    const isAsked = mnemonic === "cmp" && registerOf(operands[0]) === register;
    if (isAsked && instructions[at + 1]?.mnemonic === "b.hi") largest ??= numberIn(operands[1]);
    if (!writes.includes(register)) continue;
    if (/^ldu?r[bh]?$/.test(mnemonic)) {
      const isMember = /^\[x\d+(?:, #-?0x[0-9a-f]+)?\]$/.test(operands[1] ?? "") && operands.length === 2;
      return isMember ? { largest } : undefined;
    }
    const isCopy =
      mnemonic === "mov" || mnemonic === "uxtb" || (mnemonic === "and" && numberIn(operands[2]) === 0xff);
    const source = isCopy ? registerOf(operands[1]) : undefined;
    if (source === undefined) return undefined;
    register = source;
  }
  return !targets.has(instructions[0]!.address) && Number(register) < 8 ? { largest } : undefined;
}

/**
 * As `armsIn` in `cut-text.ts`, for arm64. `entryAt` reads one, two or four bytes of the executable as a number, and gives undefined
 * behind the end of the section that has the table: a function without a question for the largest tag has one entry for
 * each, and what follows them can only add tags to an arm.
 */
export function armsInArm64(
  listing: string,
  start: number,
  end: number,
  entryAt: (address: number, bytes: Jump["entryBytes"]) => number | undefined,
): ((address: number) => number[] | undefined) | undefined {
  const instructions = read(listing);
  const jumps = instructions.flatMap(({ mnemonic }, at) => (mnemonic === "br" ? [at] : []));
  if (jumps.length !== 1) return undefined;
  const jump = readJump(instructions, jumps[0]!);
  if (jump === undefined) return undefined;
  const entries: number[] = [];
  const readEntries = (count: number) => {
    for (let index = 0; index < count; index++) {
      const entry = entryAt(jump.table + index * jump.entryBytes, jump.entryBytes);
      const target = entry === undefined ? end : jump.base + (jump.entryBytes === 4 ? entry | 0 : entry * 4);
      if (target >= end) break;
      entries.push(target);
    }
  };
  const direct = new Set(instructions.flatMap(instruction => directTarget(instruction) ?? []));
  const asked = followIndex(instructions, jump, direct, new Set());
  if (asked === undefined) return undefined;
  readEntries(asked.largest === undefined ? Infinity : asked.largest + 1);
  if (entries.length === 0 || entries.some(entry => entry < start)) return undefined;
  if (asked.largest !== undefined && entries.length <= asked.largest) return undefined;
  if (followIndex(instructions, jump, new Set([...direct, ...entries]), new Set(entries)) === undefined) return undefined;
  const indexAt = new Map(instructions.map(({ address }, index) => [address, index]));
  const reachedFrom = (first: number) => {
    const reached = new Set<number>();
    const open = [first];
    while (open.length > 0) {
      const address = open.pop()!;
      const index = indexAt.get(address);
      if (index === undefined || reached.has(address)) continue;
      reached.add(address);
      const instruction = instructions[index]!;
      const target = directTarget(instruction);
      if (target !== undefined) open.push(target);
      const next = instructions[index + 1];
      if (next !== undefined && !isEnd(instruction)) open.push(next.address);
    }
    return reached;
  };
  const common = reachedFrom(start);
  const arms = entries.map(reachedFrom);
  return address => {
    const instruction = address - (address % 4);
    if (common.has(instruction)) return undefined;
    const tags = arms.flatMap((arm, tag) => (arm.has(instruction) ? [tag] : []));
    return tags.length > 0 ? tags : undefined;
  };
}
