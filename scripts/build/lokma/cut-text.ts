/**
 * What `cut-rules.ts` reads from a text alone: the names that the text of a built-in module uses, and the arms of a jump
 * table in a disassembly. It needs neither a linked executable nor `typescript`.
 */

export const identifiers = /[A-Za-z_$][A-Za-z0-9_$]*/g;

/**
 * What an error says of a function in a table that was left out: what the program calls it and, behind a tab, what `--keep`
 * takes for it (`src/quickjs/glue/cut.c`). `prefix` is what the words of the table start with. `guard` has the words of
 * which the function needs one, and is empty for one that no program can have.
 */
export function nameInError(name: string, prefix: string, guard: string[] | undefined): string {
  const shown = prefix.startsWith("p:") ? prefix.slice(2) + name : name;
  if (prefix === "" || prefix === "b:" || guard?.length === 0 || /[\s,]/.test(name)) return shown;
  const word = prefix + name;
  return `${shown}\t${guard === undefined || guard.includes(word) ? word : `${word},${guard[0]}`}`;
}

/** The class that the generated C function `name` constructs: `bindgen_<file>_construct<class>`. */
export function classOfConstructor(name: string): string | undefined {
  return /^bindgen_\w+?_construct([A-Z][A-Za-z0-9]*)(?![\w$])/.exec(name)?.[1];
}

/**
 * What a declaration of a built-in module takes from another one: `{ id: 35, member: "shared" }` for
 * `var {shared: own}=$require(35);`, without a member for the exports as a whole. Undefined: it takes nothing.
 */
export function takenIn(declaration: string): { id: number; member: string | undefined } | undefined {
  const [, member, id] =
    /^(?:var|let|const)\s*(?:\{\s*([\w$]+)\s*(?::\s*[\w$]+\s*)?\}|[\w$]+)\s*=\s*\(*\$require\((\d+)\)\)*;$/.exec(
      declaration,
    ) ?? [];
  return id === undefined ? undefined : { id: Number(id), member };
}

/**
 * The words that stand where a global can stand: not behind a dot, not the name of a member, not a text. `Function` counts
 * where it is called, which makes code from text. `Function.prototype` and `instanceof Function` need no parser.
 */
export function globalsIn(text: string, words: string[]): Set<string> {
  const found = new Set<string>();
  for (const match of text.matchAll(/\{([^{}=]*)\}\s*=\s*\$natives\b/g))
    for (const word of match[1]!.match(identifiers) ?? []) found.add(word);
  for (const match of text.matchAll(/\$natives\.([A-Za-z_$][\w$]*)/g)) found.add(match[1]!);
  for (const name of takenFromGlobalThis(text)) found.add(name);
  for (const word of words) {
    if (found.has(word) || (word === "Function" && !/(?<![\w$.])Function\s*\(/.test(text))) continue;
    const pattern = new RegExp(`(?<![.\\w$])${word.replaceAll("$", "\\$")}(?!\\s*:)(?![\\w$])`, "g");
    for (const match of text.matchAll(pattern))
      if (
        !isQuoted(text, match.index, match.index + word.length) &&
        !isNameOfMethod(text, match.index, match.index + word.length)
      ) {
        found.add(word);
        break;
      }
  }
  return found;
}

const namesOfTheGlobalObject = new Set(["globalThis", "global", "self", "window"]);

/**
 * The names that a text takes from `globalThis`: read behind a dot, with a constant text in brackets, asked for with `in`,
 * or destructured. `*` stands for every name: the object is indexed with something computed, or is handed on. Asking for
 * its type and comparing it take nothing.
 */
function takenFromGlobalThis(text: string): Set<string> {
  const found = new Set<string>();
  const take = (name: string) => found.add(namesOfTheGlobalObject.has(name) ? "*" : name);
  for (const match of text.matchAll(/(?<![\w$])(?<!(?<!\.\.)\.)globalThis(?![\w$])/g)) {
    const before = text.slice(Math.max(0, match.index - 400), match.index);
    const after = text.slice(match.index + match[0].length, match.index + match[0].length + 200);
    const member =
      /^\s*\??\.\s*([A-Za-z_$][\w$]*)/.exec(after)?.[1] ??
      /^\s*(?:\?\.)?\[\s*(["'])([A-Za-z_$][\w$]*)\1\s*\]/.exec(after)?.[2] ??
      /(["'])([A-Za-z_$][\w$]*)\1\s*\bin\s+$/.exec(before)?.[2];
    if (member !== undefined) {
      take(member);
      continue;
    }
    if (!/^\s*(?:\?\.\s*)?[[(]/.test(after)) {
      if (/(?<![\w$.])typeof\s+$/.test(before) || /[!=]=\s*$/.test(before) || /^\s*[!=]=/.test(after)) continue;
      const list = /(?<![\w$.])(?:var|let|const)\s*\{([\w$\s,:]*)\}\s*=\s*$/.exec(before)?.[1];
      if (list !== undefined) {
        for (const name of list.match(identifiers) ?? []) take(name);
        continue;
      }
    }
    found.add("*");
  }
  return found;
}

/** A name between two quotes, as in a list of the names of classes. */
function isQuoted(text: string, start: number, end: number): boolean {
  return /["'`]/.test(text[start - 1] ?? "") && text[start - 1] === text[end];
}

function isNameOfMethod(text: string, start: number, end: number): boolean {
  if (text[end] !== "(") return false;
  let depth = 0;
  let at = end;
  while (at < text.length) {
    if (text[at] === "(") depth++;
    else if (text[at] === ")") depth--;
    at++;
    if (depth === 0) break;
  }
  return text[at] === "{" && !text.slice(Math.max(0, start - 9), start).endsWith("function ");
}

/** Whether the text has a regular expression between slashes. A text that looks like one counts too. */
export function hasRegularExpression(text: string): boolean {
  const behindOperator = /(?:^|[(,=:[!&|?{};+%~^<>-]|\b(?:return|typeof|case|in|of|do|else|void|delete|throw|new|yield|await))\s*\/(?![*/])/;
  const behindCondition = /\)\s*\/(?![*/\s])[^/\n]*\/[a-z]*\.(?:test|exec)\b/;
  return behindOperator.test(text) || behindCondition.test(text);
}

/**
 * The places in a table of virtual methods that machine code of x64 may call, as distances from its first method: what a
 * `call` or `jmp` through memory adds to a register, and where the code calls a register, also what a `mov` adds. The bytes
 * are not read as instructions, so there can be places among them that no instruction has, but none is missing.
 */
export function methodsCalledIn(code: Uint8Array): Set<number> {
  const found = new Set<number>();
  const view = new DataView(code.buffer, code.byteOffset, code.byteLength);
  const callsRegister = code.some((byte, at) => byte === 0xff && [0xd0, 0xe0].includes((code[at + 1] ?? 0) & 0xf8));
  for (let at = 0; at + 1 < code.length; at++) {
    const mode = code[at + 1]!;
    const operation = (mode >> 3) & 7;
    const isJump = code[at] === 0xff && (operation === 2 || operation === 4);
    if (!isJump && !(callsRegister && code[at] === 0x8b)) continue;
    const place = at + 2 + ((mode & 7) === 4 ? 1 : 0);
    if (mode >> 6 === 0) found.add(0);
    if (mode >> 6 === 1 && place < code.length) found.add(view.getInt8(place));
    if (mode >> 6 === 2 && place + 4 <= code.length) found.add(view.getInt32(place, true));
  }
  return found;
}

const holders = "process|Bun|console";

const givenToName =
  /(?<![\w$.])([A-Za-z_$][\w$]*)=(?:globalThis\.)?(Bun|process)\d*(?=[,;]|(?<=globalThis\.\w+)(?![\w$.]))/g;

/**
 * The other names that a built-in module has for `Bun` or `process`: `target` after `let target=process;`, `process2`, as
 * the bundler calls a parameter `process`, and `processObject`, a parameter of what prints a warning.
 */
export function otherNamesIn(text: string): Map<string, string> {
  const found = new Map<string, string>();
  for (const [, name, holder] of text.matchAll(givenToName)) if (name !== holder) found.set(name!, holder!);
  for (const [name, holder] of text.matchAll(/(?<![\w$.])(Bun|process)(?:\d+|Object)(?![\w$])/g))
    found.set(name, holder!);
  return found;
}

/** Parameters without a default value, and the name of what has them. `if(process){` has the same form. */
const parameters = /(?<![\w$.])(?!(?:if|for|while|switch|catch|with)\()([A-Za-z_$][\w$]*)\(([\w$,]*)\)(?=\{)/g;

/**
 * The functions of a built-in module whose first parameter is called `process` or `Bun`. What they read from it is in their
 * own text, so to call one with the object is not to hand it on.
 */
export const takersIn = (text: string): string[] =>
  [...text.matchAll(parameters)].flatMap(([, name, list]) =>
    /^(?:process|Bun)(?:\d*|Object)(?:,|$)/.test(list!) ? [name!] : [],
  );

/**
 * `Bun.serve` for each way to read a member of `Bun`, `process` or `console`, and `Bun.*` where one is handed on. A function
 * that is called with another name of the object as its `this` belongs to the program, which uses what it reads. `names`
 * are those of `otherNamesIn` for the whole module, `takers` those of `takersIn` for all of them.
 */
export function pathsIn(
  text: string,
  names: ReadonlyMap<string, string> = otherNamesIn(text),
  takers: ReadonlySet<string> = new Set(),
): Set<string> {
  const found = new Set<string>();
  for (const [, holder, member] of text.matchAll(new RegExp(`\\b(${holders})(?:\\?)?\\.([A-Za-z_$][\\w$]*)`, "g")))
    found.add(`${holder}.${member}`);
  for (const [, inner, holder] of text.matchAll(
    new RegExp(`\\{([^{}=]*)\\}\\s*=\\s*(?:\\$natives\\.)?(${holders})\\b`, "g"),
  ))
    for (const word of inner!.match(identifiers) ?? []) found.add(`${holder}.${word}`);
  const code = text
    .replace(parameters, "$1()")
    .replace(givenToName, (all, name) => (names.has(name) ? "" : all))
    .replace(/([A-Za-z_$][\w$]*)\((?:Bun|process)\d*(?=[,)])/g, (all, name) =>
      takers.has(name) || name === "getPrototypeOf" ? `${name}(` : all,
    );
  for (const [, holder] of code.matchAll(/(?<![\w$"'}.])(?<!\}=)(process|Bun)(\[(?!["'])|[,;)])/g))
    found.add(`${holder}.*`);
  for (const [name, holder] of names) {
    const written = name.replaceAll("$", "\\$");
    for (const [, member] of text.matchAll(
      new RegExp(`(?<![\\w$.])${written}(?:\\?)?\\.([A-Za-z_$][\\w$]*)`, "g"),
    ))
      found.add(`${holder}.${member}`);
    for (const [, inner] of text.matchAll(new RegExp(`\\{([^{}=]*)\\}\\s*=\\s*${written}(?![\\w$])`, "g")))
      for (const word of inner!.match(identifiers) ?? []) found.add(`${holder}.${word}`);
    const isHandedOn = new RegExp(
      `(?<![\\w$.])(?<!\\}=)(?<!\\b(?:let|var) )(?<!\\$call\\([\\w$]+,)${written}(?![\\w$]|\\??\\.[A-Za-z_$])`,
    ).test(code);
    if (isHandedOn) found.add(`${holder}.*`);
  }
  if (/(?:(?<!\}\s*)=|\.\.\.|[:(])\s*(?:globalThis\.)?console\b(?!\s*(?:\??\.|[:\w\[-]))/.test(text))
    found.add("console.*");
  return found;
}

interface Instruction {
  address: number;
  text: string;
}

/** `a`, `b`, `c`, `d`, `si`, `di`, `bp`, `sp` or `r8` to `r15`: the register that a name is a part of. */
function registerOf(operand: string): string | undefined {
  const match = /^%(?:[er]?([abcd])[xlh]|[er]?(si|di|bp|sp)l?|(r\d+)[dwb]?)$/.exec(operand);
  return match?.[1] ?? match?.[2] ?? match?.[3];
}

/** A write to it sets the whole register. */
const isWide = (operand: string) => /^%(?:[er](?:[abcd]x|si|di|bp|sp)|r\d+d?)$/.test(operand);

const argumentRegisters = new Set(["di", "si", "d", "c", "r8", "r9"]);

/** Where a direct jump leads to. */
const directTarget = (text: string) => /^j\w+\s+(0x[0-9a-f]+)$/.exec(text)?.[1];

/**
 * The jump that leads to an instruction, when it is the only way there: nothing falls into the instruction, no arm of the
 * table starts at it, and the jump stands before it.
 */
function onlyWayTo(instructions: Instruction[], index: number, entries: number[]): number | undefined {
  const { address } = instructions[index]!;
  if (entries.includes(address) || !/^(jmpq?|retq?|ud2)\b/.test(instructions[index - 1]?.text ?? "")) return undefined;
  const jumps = instructions.flatMap(({ text }, at) => (Number(directTarget(text)) === address ? [at] : []));
  return jumps.length === 1 && jumps[0]! < index ? jumps[0] : undefined;
}

/**
 * Whether the register that a jump through a table is indexed with holds what was loaded, or what the function was given,
 * and nothing that was computed from it. It is followed back through the straight code before the jump, over loads,
 * extensions, copies and comparisons, and over a conditional jump that is the only way to the code before the table: the
 * compiler asks for a frequent tag first. Anything else that writes it, an instruction that is not known, and a place that
 * is reached from elsewhere give false.
 */
function isIndexUnchanged(
  instructions: Instruction[],
  jump: number,
  index: string,
  targets: Set<number>,
  entries: number[],
): boolean {
  let register = registerOf(index);
  if (register === undefined) return false;
  for (let at = jump - 1; at >= 0; at--) {
    if (targets.has(instructions[at + 1]!.address)) {
      const from = onlyWayTo(instructions, at + 1, entries);
      if (from === undefined) return false;
      at = from;
    }
    const [mnemonic = "", ...rest] = instructions[at]!.text.split(/\s+/);
    if (/^(jmpq?|retq?|ud2|int3|hlt)$/.test(mnemonic)) return false;
    if (/^(?:(?:cmp|test|bt)[bwlq]?|push[wq]?|nop[wl]?|j[a-z]+|endbr64|cltq|cwtl|cbtw)$/.test(mnemonic)) continue;
    const operands = rest.join(" ").split(/,\s*(?![^()]*\))/);
    const target = operands.at(-1)!;
    if (/^mov(?:abs)?(?:[sz][bwl])?[bwlq]?$/.test(mnemonic) && operands.length === 2) {
      if (target.startsWith("%es:")) return false;
      if (registerOf(target) !== register) continue;
      if (!isWide(target)) return false;
      const [source] = operands as [string, string];
      const loaded = /^(-?0x[0-9a-f]+)?\((%\w+)\)$/.exec(source);
      if (loaded !== null)
        return Math.abs(Number(loaded[1] ?? 0)) < 0x10000 && !["%rsp", "%rbp", "%rip"].includes(loaded[2]!);
      if (/^%[abcd]h$/.test(source)) return false;
      register = registerOf(source);
      if (register === undefined) return false;
      continue;
    }
    const writesItsLast =
      /^(?:(?:add|adc|sub|sbb|and|or|xor|inc|dec|neg|not|shl|shr|sar|rol|ror|lea|bsf|bsr|tzcnt|lzcnt|popcnt|pop)[bwlq]?|cmov[a-z]+|set[a-z]+)$/.test(
        mnemonic,
      ) ||
      (/^imul[wlq]?$/.test(mnemonic) && operands.length > 1);
    if (!writesItsLast || registerOf(target) === register) return false;
  }
  return !targets.has(instructions[0]!.address) && argumentRegisters.has(register);
}

/**
 * What the code of x64 in a disassembly leads to by a distance: calls, jumps, and addresses relative to the instruction pointer. `end` is
 * where the instruction ends, so its four bytes lie in front of that.
 */
export function distancesIn(listing: string): { address: number; end: number; target: number }[] {
  const found: { address: number; end: number; target: number }[] = [];
  let open: { address: number; target: number } | undefined;
  for (const line of listing.split("\n")) {
    const match = /^\s*([0-9a-f]+):\s+(.*)$/.exec(line);
    if (match === null) continue;
    const address = parseInt(match[1]!, 16);
    if (open !== undefined) found.push({ ...open, end: address });
    const text = match[2]!;
    const target = /^(?:call|j|loop|xbegin)\w*\s+0x([0-9a-f]+)/.exec(text)?.[1] ?? /\(%rip\).*#\s*0x([0-9a-f]+)/.exec(text)?.[1];
    open = target === undefined ? undefined : { address, target: parseInt(target, 16) };
  }
  return found;
}

/**
 * The arms of the one jump table of a function, out of its disassembly: for an address, the tags of the arms that lead to
 * the instruction there. Undefined for an instruction that is reached without the table, and undefined as a whole when the
 * function has not one table or when the index of the table cannot be told to be the tag. `entryAt` reads eight bytes of
 * the executable. The table ends where an entry leads out of the function: what the code compares the tag with may be one tag
 * that is asked for first, and not the largest.
 */
export function armsIn(
  listing: string,
  start: number,
  end: number,
  entryAt: (address: number) => number,
): ((address: number) => number[] | undefined) | undefined {
  const instructions: Instruction[] = [];
  for (const line of listing.split("\n")) {
    const match = /^\s*([0-9a-f]+):\s+(.*)$/.exec(line);
    if (match !== null) instructions.push({ address: parseInt(match[1]!, 16), text: match[2]!.split("<")[0]!.trim() });
  }
  const indexAt = new Map(instructions.map(({ address }, index) => [address, index]));
  const jumps = instructions.flatMap(({ text }, at) => {
    const found = /^jmpq?\s+\*(0x[0-9a-f]+)\(,(%\w+),8\)/.exec(text);
    return found === null ? [] : [{ at, table: Number(found[1]), index: found[2]! }];
  });
  if (jumps.length !== 1) return undefined;
  const [jump] = jumps as [(typeof jumps)[number]];
  const entries: number[] = [];
  for (let at = jump.table; ; at += 8) {
    const target = entryAt(at);
    if (target < start || target >= end) break;
    entries.push(target);
  }
  const targets = new Set([...entries, ...instructions.flatMap(({ text }) => Number(directTarget(text) ?? []))]);
  if (!isIndexUnchanged(instructions, jump.at, jump.index, targets, entries)) return undefined;
  const reachedFrom = (first: number) => {
    const reached = new Set<number>();
    const open = [first];
    while (open.length > 0) {
      const address = open.pop()!;
      const index = indexAt.get(address);
      if (index === undefined || reached.has(address)) continue;
      reached.add(address);
      const { text } = instructions[index]!;
      const jump = directTarget(text);
      if (jump !== undefined) open.push(Number(jump));
      const next = instructions[index + 1];
      if (next !== undefined && !/^(jmpq?|retq?|ud2)\b/.test(text)) open.push(next.address);
    }
    return reached;
  };
  const common = reachedFrom(start);
  const arms = entries.map(reachedFrom);
  const addresses = instructions.map(({ address }) => address);
  return address => {
    let low = 0;
    let high = addresses.length - 1;
    while (low < high) {
      const middle = (low + high + 1) >> 1;
      if (addresses[middle]! <= address) low = middle;
      else high = middle - 1;
    }
    const instruction = addresses[low]!;
    if (common.has(instruction)) return undefined;
    const tags = arms.flatMap((arm, tag) => (arm.has(instruction) ? [tag] : []));
    return tags.length > 0 ? tags : undefined;
  };
}
