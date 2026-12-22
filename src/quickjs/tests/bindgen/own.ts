/** What `test/internal/bindgen.test.ts` has no case for, or has only for classes of Rust. */
import { bindgen } from "bun:internal-for-testing";
import { describe as describeAlways, expect, it as itAlways } from "bun:test";
import { classes, shapeOf } from "./shape.ts";
import shapes from "./shapes.json";

declare const native: any;
const describe = describeAlways.skipIf(false);
const it = itAlways.skipIf(false);
/** The engine has no accessor that ignores an assignment and shows no setter: `ignoresAssignment` has one here. */
const showsSetter = /^prototype (essence|params): set /;

describe("the classes of the Web APIs look as in Bun", () => {
  it.each(classes)("%s", name => {
    const seen = shapeOf(native.classes[name]);
    const isKnown = (line: string) => name === "MIMEType" && showsSetter.test(line);
    expect(seen.filter(line => !isKnown(line))).toEqual((shapes as Record<string, string[]>)[name]);
  });
});

describe("a class of the Web APIs", () => {
  it("requires its arguments, then reads the prototype of new.target", () => {
    const { Event } = native.classes;
    expect(() => new Event()).toThrow(expect.objectContaining({ name: "TypeError", code: "ERR_MISSING_ARGS" }));
    expect(() => new Event("a", 1)).toThrow(
      expect.objectContaining({
        code: "ERR_INVALID_ARG_TYPE",
        message: expect.stringContaining('The "options" argument'),
      }),
    );
  });

  it("a member of a webIDL dictionary is seen on Object.prototype", () => {
    const { Event } = native.classes;
    (Object.prototype as any).bubbles = {
      get [Symbol.toPrimitive]() {
        return expect.unreachable();
      },
    };
    try {
      expect(native.eventBubbles(new Event("a", {}))).toBe(true);
    } finally {
      delete (Object.prototype as any).bubbles;
    }
    expect(native.eventBubbles(new Event("a", {}))).toBe(false);
  });
});

describe("a constant", () => {
  it("is read-only, unless it is writable", () => {
    const { Blob } = native.classes;
    const attributes = { enumerable: true, configurable: false };
    expect(Object.getOwnPropertyDescriptor(Blob, "SMALLEST")).toEqual({ value: 1, writable: false, ...attributes });
    expect(Object.getOwnPropertyDescriptor(Blob, "LARGEST")).toEqual({ value: 9, writable: true, ...attributes });
  });
});

describe("arrays", () => {
  it("are read through an iterator that was replaced", () => {
    const numbers: any = [1, 2, 3];
    numbers[Symbol.iterator] = function* () {
      yield 10;
      yield 20;
    };
    expect(bindgen.sumArray(numbers)).toBe(30);
    const { next } = Object.getPrototypeOf([][Symbol.iterator]());
    const prototype = Object.getPrototypeOf([][Symbol.iterator]());
    let calls = 0;
    prototype.next = function () {
      calls++;
      return next.call(this);
    };
    try {
      expect(bindgen.sumArray([1, 2, 3])).toBe(6);
    } finally {
      prototype.next = next;
    }
    expect(calls).toBe(4);
  });

  it("an element that is refused releases the ones before it, and closes nothing", () => {
    for (let i = 0; i < 20; i++)
      expect(() => bindgen.sumArray([1, 2, i, "x"])).toThrow("element of numbers must be a number");
  });
});

describe('held: "pinned"', () => {
  const pinned = bindgen.pinnedBytesAfterCallback as any;
  it("takes a string, or the bytes of a buffer as they are after the call", () => {
    expect(pinned("h\xe9", () => native.gc())).toEqual([0x68, 0xc3, 0xa9]);
    const written = new Uint8Array([1, 2, 3]);
    expect(pinned(written, () => void written.fill(2))).toEqual([2, 2, 2]);
    expect(() =>
      pinned("text", () => {
        throw new RangeError("from the callback");
      }),
    ).toThrow(new RangeError("from the callback"));
  });
});

describe("passThis", () => {
  it("is new.target in a new call and this otherwise, as in JavaScriptCore", () => {
    const { constructibleThisAndCallee } = bindgen as any;
    const receiver = {};
    expect(constructibleThisAndCallee.call(receiver, 1)).toEqual([receiver, constructibleThisAndCallee, 1]);
    const made = new constructibleThisAndCallee(2);
    expect(made[0]).toBe(constructibleThisAndCallee);
    expect(Reflect.construct(constructibleThisAndCallee, [3], Array)[0]).toBe(Array);
  });
});

describe("arguments that are longer than a fixed buffer", () => {
  const { overloaded, words, describeDefaults, bytesOfBufferOrBlob } = bindgen as any;
  it("come back whole", () => {
    expect(overloaded("abc", 100)).toBe("text times " + "abc".repeat(100));
    expect(overloaded("a".repeat(246), true)).toBe("text upper " + "A".repeat(246));
    expect(overloaded(Array(300).fill(1))).toBe(`list [${Array(300).fill("1.0").join(", ")}]`);
    expect(words("x ".repeat(8193))).toHaveLength(8193);
    expect(describeDefaults({ rest: new Uint8Array(100) })).toContain(`rest: [${Array(100).fill(0).join(", ")}]`);
  });

  it("a slice of the Blob of the tests stays inside it", () => {
    const one = new Blob([new Uint8Array([7])]) as any;
    const sliced = (start: number, end: number) => bytesOfBufferOrBlob(one.slice(start, end));
    expect(sliced(0, 2)).toEqual([7]);
    expect(sliced(-1, 5)).toEqual([7]);
    expect(sliced(1, 0)).toEqual([]);
    expect(sliced(-5, -2)).toEqual([]);
  });
});

describe("a coded error", () => {
  it("is what its constructor threw, if that throws", () => {
    const { Event } = native.classes;
    const original = globalThis.TypeError;
    globalThis.TypeError = function () {
      throw new RangeError("replaced");
    } as any;
    try {
      expect(() => new Event()).toThrow(new RangeError("replaced"));
    } finally {
      globalThis.TypeError = original;
    }
  });
});
