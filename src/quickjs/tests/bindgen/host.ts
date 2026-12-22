/// <reference lib="esnext" />
/**
 * The part of Bun that `test/internal/bindgen.test.ts` uses, for an engine without Bun. `../bindgen.c` gives `native`.
 */
import { notApplicable } from "./not-applicable.ts";

declare const native: {
  bindgen: Record<string, unknown>;
  gc(): void;
  print(text: string): void;
  isProxy(value: unknown): boolean;
  shallowSize(value: unknown): number;
  extraMemory(): number;
  instances(): Record<string, number>;
  Blob: any;
  /** Which of how many processes this one is: each runs its share of the cases. */
  shard: number;
  shards: number;
};

const inspectCustom = Symbol.for("nodejs.util.inspect.custom");

function show(value: unknown): string {
  if (typeof value === "string") return JSON.stringify(value);
  if (typeof value === "bigint") return `${value}n`;
  if (value instanceof Error) return `${value.name}: ${value.message}`;
  if (value instanceof Matcher) return value.text;
  if (Array.isArray(value)) return `[${value.map(show).join(", ")}]`;
  if (value !== null && typeof value === "object" && [Object.prototype, null].includes(Object.getPrototypeOf(value)))
    return `{ ${Reflect.ownKeys(value)
      .map(key => `${String(key)}: ${show((value as any)[key])}`)
      .join(", ")} }`;
  if (typeof value === "function") return `[Function ${value.name}]`;
  return Object.is(value, -0)
    ? "-0"
    : typeof value === "object" && value
      ? Object.prototype.toString.call(value)
      : String(value);
}

class Matcher {
  constructor(
    readonly text: string,
    readonly matches: (value: any) => boolean,
  ) {}
}

/** What an error of the engine itself says: on the left in JavaScriptCore, on the right in quickjs. */
const engineMessages: Record<string, string> = {
  "Conversion from 'BigInt' to 'number' is not allowed": "cannot convert BigInt to number",
  "Conversion from 'BigInt' to 'number' is not allowed.": "cannot convert BigInt to number",
  "Cannot convert a symbol to a number": "cannot convert symbol to number",
  "Cannot convert a symbol to a string": "cannot convert symbol to string",
  "Cannot call a class constructor": "class constructors must be invoked with 'new'",
  "Attempted to assign to readonly property.": "no setter for property",
};
const inThisEngine = (message: string) => engineMessages[message] ?? message;

function equals(actual: any, expected: any, mode: "strict" | "loose" | "subset"): boolean {
  if (expected instanceof Matcher) return expected.matches(actual);
  if (Object.is(actual, expected)) return true;
  if (typeof actual !== "object" || typeof expected !== "object" || !actual || !expected) return false;
  if (native.isProxy(actual) || native.isProxy(expected)) return false;
  if (mode === "strict" && Object.getPrototypeOf(actual) !== Object.getPrototypeOf(expected)) return false;
  if (Object.prototype.toString.call(actual) !== Object.prototype.toString.call(expected)) return false;
  if (expected instanceof Date) return Object.is(actual.getTime(), expected.getTime());
  if (expected instanceof Error)
    return actual.name === expected.name && actual.message === inThisEngine(expected.message);
  if (Array.isArray(expected) && actual.length !== expected.length) return false;
  const present = (object: any) =>
    Reflect.ownKeys(object).filter(
      key =>
        Object.getOwnPropertyDescriptor(object, key)!.enumerable && (mode !== "loose" || object[key] !== undefined),
    );
  const keys = present(expected);
  if (mode !== "subset" && present(actual).length !== keys.length) return false;
  return keys.every(
    key => (mode === "subset" ? key in actual : Object.hasOwn(actual, key)) && equals(actual[key], expected[key], mode),
  );
}

function isThrown(error: any, expected: any): boolean {
  if (expected === undefined) return true;
  if (typeof expected === "string") return String(error?.message ?? error).includes(inThisEngine(expected));
  if (typeof expected === "function") return error instanceof expected;
  if (expected instanceof Matcher) return expected.matches(error);
  return error.message === inThisEngine(expected.message) && error.name === expected.name;
}

let assertions = 0;

function expect(actual: any) {
  const make = (negated: boolean) => {
    const check = (name: string, ok: boolean, expected?: unknown) => {
      assertions++;
      if (ok === negated)
        throw new Error(
          `expect(${show(actual)})${negated ? ".not" : ""}.${name}(${expected === undefined ? "" : show(expected)})`,
        );
    };
    return {
      toBe: (expected: unknown) => check("toBe", Object.is(actual, expected), expected),
      toEqual: (expected: unknown) => check("toEqual", equals(actual, expected, "loose"), expected),
      toStrictEqual: (expected: unknown) => check("toStrictEqual", equals(actual, expected, "strict"), expected),
      toMatchObject: (expected: unknown) => check("toMatchObject", equals(actual, expected, "subset"), expected),
      toBeInstanceOf: (type: any) => check("toBeInstanceOf", actual instanceof type, type),
      toBeUndefined: () => check("toBeUndefined", actual === undefined),
      toBeNull: () => check("toBeNull", actual === null),
      toBeNaN: () => check("toBeNaN", Number.isNaN(actual)),
      toBeNumber: () => check("toBeNumber", typeof actual === "number"),
      toBeLessThan: (other: number) => check("toBeLessThan", actual < other, other),
      toBeLessThanOrEqual: (other: number) => check("toBeLessThanOrEqual", actual <= other, other),
      toBeGreaterThan: (other: number) => check("toBeGreaterThan", actual > other, other),
      toBeGreaterThanOrEqual: (other: number) => check("toBeGreaterThanOrEqual", actual >= other, other),
      toHaveLength: (length: number) => check("toHaveLength", actual.length === length, length),
      toStartWith: (text: string) => check("toStartWith", actual.startsWith(text), text),
      toMatch: (pattern: RegExp) => check("toMatch", pattern.test(actual), pattern),
      toContain: (item: unknown) => check("toContain", actual.includes(item), item),
      toThrow(expected?: unknown) {
        let error: unknown;
        let isThrower = false;
        try {
          actual();
        } catch (thrown) {
          error = thrown;
          isThrower = true;
        }
        assertions++;
        if ((isThrower && isThrown(error, expected)) === negated)
          throw new Error(
            `expect(${String(actual).slice(0, 200)})${negated ? ".not" : ""}.toThrow(${show(expected)}), ${isThrower ? `threw ${show(error)} ${show((error as any)?.code)}` : "threw nothing"}`,
          );
      },
    };
  };
  const rejected = async () => {
    try {
      await actual;
    } catch (error) {
      return error;
    }
    throw new Error("the promise was fulfilled");
  };
  return {
    ...make(false),
    not: make(true),
    rejects: {
      toThrow: async (expected: unknown) => {
        const error = await rejected();
        expect(() => {
          throw error;
        }).toThrow(expected);
      },
      toEqual: async (expected: unknown) => expect(await rejected()).toEqual(expected),
    },
  };
}
Object.assign(expect, {
  objectContaining: (members: Record<string, unknown>) => {
    const wanted =
      typeof members.message === "string" ? { ...members, message: inThisEngine(members.message) } : members;
    return new Matcher(`an object with ${show(members)}`, value =>
      Reflect.ownKeys(wanted).every(key => value != null && equals(value[key], (wanted as any)[key], "loose")),
    );
  },
  stringContaining: (text: string) =>
    new Matcher(`a string with ${show(text)}`, value => typeof value === "string" && value.includes(text)),
  stringMatching: (pattern: RegExp) =>
    new Matcher(`a string like ${pattern}`, value => typeof value === "string" && pattern.test(value)),
  any: (type: any) =>
    new Matcher(`any ${type.name}`, value =>
      type === Number
        ? typeof value === "number"
        : type === Function
          ? typeof value === "function"
          : value instanceof type,
    ),
  unreachable() {
    throw new Error("unreachable");
  },
});

type Body = (...args: any[]) => unknown;
const path: string[] = [];
const cases: { name: string; run: Body }[] = [];
const left = new Map<string, string>();
const used = new Set<string>();

/** Whether the case or the group with that name has nothing to run here. */
function isLeftOut(name: string): boolean {
  const reason = notApplicable[name];
  if (reason === undefined) return false;
  used.add(name);
  left.set(name, reason);
  return true;
}

const title = (name: string, row: unknown[]) => {
  let next = 0;
  return name.replace(/%[sjp]/g, kind => (kind === "%s" ? String(row[next++]) : show(row[next++])));
};
const withEach = <T extends (name: string, body: Body) => void>(define: T) =>
  Object.assign(define, {
    each: (rows: readonly unknown[]) => (name: string, body: Body) => {
      for (const row of rows) {
        const args = Array.isArray(row) ? row : [row];
        define(title(name, args), () => body(...args));
      }
    },
  });
const it = withEach((name: string, body: Body) => {
  const full = [...path, name].join(" > ");
  if (!isLeftOut(full)) cases.push({ name: full, run: body });
});
const describe = withEach((name: string, body: Body) => {
  path.push(name);
  if (!isLeftOut(path.join(" > "))) body();
  path.pop();
});
/** A case that Bun runs in every build tests Bun itself, not `src/jsc/bindgen_test.bind.ts`. */
const ofEveryBuild = (name: string) =>
  void left.set([...path, name].join(" > "), "it is not about bindgen_test.bind.ts");

class Buffer extends Uint8Array {
  static alloc(length: number, fill: string | number = 0) {
    const pattern = typeof fill === "string" ? utf8(fill) : [fill];
    const made = new Buffer(length);
    for (let i = 0; i < length; i++) made[i] = pattern[i % pattern.length]!;
    return made;
  }
  static from(source: any, encoding?: string): any {
    if (typeof source !== "string") return new Buffer(source);
    if (encoding !== "utf16le") return new Buffer(utf8(source));
    const units = Array.from({ length: source.length }, (_, i) => source.charCodeAt(i));
    return new Buffer(units.flatMap(unit => [unit & 255, unit >> 8]));
  }
  toString(encoding?: string) {
    if (encoding === "latin1") return Array.from(this, byte => String.fromCharCode(byte)).join("");
    if (encoding === "utf16le")
      return Array.from({ length: this.length / 2 }, (_, i) =>
        String.fromCharCode(this[2 * i]! | (this[2 * i + 1]! << 8)),
      ).join("");
    return decodeURIComponent(Array.from(this, byte => `%${byte.toString(16).padStart(2, "0")}`).join(""));
  }
}

function utf8(text: string): number[] {
  const bytes: number[] = [];
  for (const character of text.toWellFormed()) {
    const point = character.codePointAt(0)!;
    if (point < 0x80) bytes.push(point);
    else if (point < 0x800) bytes.push(0xc0 | (point >> 6), 0x80 | (point & 63));
    else if (point < 0x10000) bytes.push(0xe0 | (point >> 12), 0x80 | ((point >> 6) & 63), 0x80 | (point & 63));
    else bytes.push(0xf0 | (point >> 18), 0x80 | ((point >> 12) & 63), 0x80 | ((point >> 6) & 63), 0x80 | (point & 63));
  }
  return bytes;
}

/** A Blob takes its bytes as one list. */
const blobBytes = (parts: readonly any[]) =>
  Uint8Array.from(parts.flatMap(part => (typeof part === "string" ? utf8(part) : [...part])));
class Blob extends native.Blob {
  constructor(parts: readonly any[]) {
    super(blobBytes(parts));
  }
}
class File extends Blob {}
class Glob {}
class S3Client {
  file() {
    return native.Blob.file();
  }
}
class Response {
  get [Symbol.toStringTag]() {
    return "Response";
  }
}
class URL {
  constructor(readonly href: string) {}
  toString() {
    return this.href;
  }
}
class Headers {}

const host = {
  bindgen: native.bindgen,
  describe: Object.assign((name: string) => ofEveryBuild(name), {
    skipIf: (skips: boolean) => (skips ? null : describe),
  }),
  it: Object.assign((name: string) => ofEveryBuild(name), { skipIf: (skips: boolean) => (skips ? null : it) }),
  expect,
  runWithError(body: () => unknown) {
    try {
      body();
    } catch (error) {
      return error;
    }
  },
  estimateShallowMemoryUsageOf: native.shallowSize,
  heapStats: () => ({ extraMemorySize: native.extraMemory(), objectTypeCounts: native.instances() }),
  inspect: Object.assign((value: any) => (value?.[inspectCustom] ? value[inspectCustom]() : show(value)), {
    custom: inspectCustom,
  }),
};
Object.assign(globalThis, {
  host,
  Buffer,
  Blob,
  File,
  Response,
  URL,
  Headers,
  Bun: { gc: native.gc, file: () => native.Blob.file(), Glob, S3Client },
  TextEncoder: class {
    encode = (text: string) => Uint8Array.from(utf8(text));
  },
  structuredClone: (buffer: ArrayBuffer) => buffer.transfer(),
});

(async () => {
  await import("../../../../test/internal/bindgen.test.ts");
  await import("./own.ts");
  let failed = 0;
  let ran = 0;
  for (const [index, { name, run }] of cases.entries()) {
    if (index % native.shards !== native.shard) continue;
    ran++;
    try {
      await run();
    } catch (error: any) {
      failed++;
      native.print(`FAIL ${name}: ${error?.name}: ${error?.message}\n${error?.stack ?? ""}`);
    }
  }
  for (const name of Object.keys(notApplicable)) {
    if (used.has(name)) continue;
    failed++;
    native.print(`FAIL ${name} is in not-applicable.ts, and there is no such case`);
  }
  native.print(`     ${ran} of ${cases.length} cases, ${assertions} assertions, ${left.size} left out`);
  (globalThis as any).finished = { cases: cases.length, ran, failed };
})();
