/** What `test/internal/bindgen.test.ts` has no case for, or has only for classes of Rust. */
import { bindgen } from "bun:internal-for-testing";
import { describe as describeAlways, expect, it as itAlways } from "bun:test";
import { classes, shapeOf } from "./shape.ts";
import shapes from "./shapes.json";

declare const native: any;
const describe = describeAlways.skipIf(false);
const it = itAlways.skipIf(false);

describe("the classes of the Web APIs look as in Bun", () => {
  it.each(classes)("%s", name => {
    expect(shapeOf(native.classes[name])).toEqual((shapes as Record<string, string[]>)[name]);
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

describe("the prototype of a prototype with immutablePrototype", () => {
  it("cannot be changed", () => {
    const { DerivedTarget, Event, Target } = native.classes;
    const refused = expect.objectContaining({
      name: "TypeError",
      message: "Cannot set prototype of immutable prototype object",
    });
    for (const prototype of [Target.prototype, Object.prototype]) {
      const before = Object.getPrototypeOf(prototype);
      expect(() => Object.setPrototypeOf(prototype, {})).toThrow(refused);
      expect(() => void ((prototype as any).__proto__ = {})).toThrow(refused);
      expect(Reflect.setPrototypeOf(prototype, {})).toBe(false);
      expect(Reflect.setPrototypeOf(prototype, before)).toBe(true);
      expect(Object.getPrototypeOf(prototype)).toBe(before);
      expect(Object.isExtensible(prototype)).toBe(true);
    }
    for (const prototype of [Event.prototype, DerivedTarget.prototype]) {
      const before = Object.getPrototypeOf(prototype);
      expect(Reflect.setPrototypeOf(prototype, {})).toBe(true);
      expect(Reflect.setPrototypeOf(prototype, before)).toBe(true);
    }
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

  it("an element that is refused releases the ones before it", () => {
    for (let i = 0; i < 20; i++)
      expect(() => bindgen.sumArray([1, 2, i, "x"])).toThrow("element of numbers must be a number");
  });

  it("are closed after an element that does not convert, as in JavaScriptCore", () => {
    const prototype = Object.getPrototypeOf([][Symbol.iterator]());
    const after: unknown[] = [];
    prototype.return = function () {
      after.push(this.next().value);
      return {};
    };
    try {
      expect(bindgen.sumArray([1, 2, 3])).toBe(6);
      expect(() => bindgen.sumArray([1, "x", 7])).toThrow("element of numbers must be a number");
      expect(after).toEqual([7]);
      const refusing = [1, 2, 3];
      Object.defineProperty(refusing, 1, {
        get() {
          throw new RangeError("from the getter");
        },
      });
      expect(() => bindgen.sumArray(refusing)).toThrow(new RangeError("from the getter"));
      expect(after).toEqual([7]);
      prototype.return = () => {
        throw new RangeError("from return");
      };
      expect(() => bindgen.sumArray(["x"])).toThrow("element of numbers must be a number");
    } finally {
      delete prototype.return;
    }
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
    const [self, callee, value] = constructibleThisAndCallee.call(receiver, 1);
    expect(self).toBe(receiver);
    expect([callee, value]).toEqual([constructibleThisAndCallee, 1]);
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

describe("the stand-ins of the Rust of the tests", () => {
  const all = bindgen as any;

  it.each(["TestCounter", "TestMutates"])("%s keeps every byte of its label", name => {
    const object = new all[name](0);
    for (const label of ["a".repeat(60), "a".repeat(58) + "é你", "a\0b", ""]) {
      object.label = label;
      expect(object.label).toBe(label);
    }
  });

  it("wrap where Rust does", () => {
    const { TestCounter, TestMutates, TestBoundThis, TestCallable, TestNonFinal, testNamespace } = all;
    const largest = 2147483647;
    const smallest = -2147483648;
    expect(TestCounter.starting(-1).count).toBe(-1);
    expect(new TestCounter(0).add("ab", largest)).toBe(-2);
    expect(new TestCounter(largest).plus(new TestCounter(1))).toBe(smallest);
    expect(new TestMutates(largest).increment(1)).toBe(smallest);
    const bound = Object.setPrototypeOf(function () {}.bind(new TestBoundThis(largest)), TestBoundThis.prototype);
    expect(bound.plus(1)).toBe(smallest);
    expect(new TestCallable(largest)(1)).toBe(smallest);
    expect(TestNonFinal.doubled(largest).value).toBe(-2);
    expect(all.doubled(largest)).toBe(-2);
    expect(testNamespace.increment(largest)).toBe(smallest);
    expect(testNamespace.decrement(smallest)).toBe(largest);
  });

  it("readPromisePtr reads no other address", () => {
    expect(() => all.readPromisePtr(0)).toThrow("not the context of promisePtrContext");
  });

  it("utf16le writes every code unit", () => {
    expect(Array.from(Buffer.from("a\u{1f600}", "utf16le"))).toEqual([0x61, 0, 0x3d, 0xd8, 0x00, 0xde]);
  });
});

describe("what the stand-ins print and add", () => {
  const { overloaded, TestError, TestNote, isNoteFromJSDirect } = bindgen as any;
  it("a number keeps its digits, as in Rust", () => {
    expect(overloaded(1234567)).toBe("number 1234567");
    expect(overloaded(0.1234567891)).toBe("number 0.1234567891");
    expect(overloaded(1e21)).toBe("number 1000000000000000000000");
    expect(overloaded(-0)).toBe("number -0");
    expect(overloaded(1234567.5, NaN)).toBe("two numbers 1234567.5 NaN");
    expect(overloaded([1.25, 3, 1e16, 1.5e-7])).toBe("list [1.25, 3.0, 1e16, 1.5e-7]");
  });

  it("TestError() adds integers, and wraps", () => {
    expect(TestError(1.5, 2).code).toBe(3);
    expect(TestError(2147483647, 1).code).toBe(-2147483648);
    expect(TestError({ valueOf: () => 7 }).code).toBe(7);
  });

  it("an instance that takes no new properties is not one of the class's own structure", () => {
    expect(isNoteFromJSDirect(Object.preventExtensions(new TestNote("text")))).toBe(false);
  });
});

describe("what the classes of node:crypto use", () => {
  const { TestTriangle, makeShape, makeSquare, shapeFromJS } = bindgen as any;
  const { Key } = native.classes;
  const getterOf = (prototype: object, key: string) => Object.getOwnPropertyDescriptor(prototype, key)!.get!;

  it("a constructor returns the struct of the base", () => {
    class Sub extends TestTriangle {}
    for (const Class of [TestTriangle, Sub]) {
      const triangle = new Class(7);
      expect(Object.getPrototypeOf(triangle)).toBe(Class.prototype);
      expect([triangle.sides, triangle.side, triangle.describe()]).toEqual([3, 7, "3 sides"]);
      expect(shapeFromJS(triangle)).toEqual([true, false, false]);
    }
    expect(() => new TestTriangle("7")).toThrow(expect.objectContaining({ code: "ERR_INVALID_ARG_TYPE" }));
  });

  it("inheritsToStringTag", () => {
    expect(Object.hasOwn(TestTriangle.prototype, Symbol.toStringTag)).toBe(false);
    expect(Object.prototype.toString.call(new TestTriangle(1))).toBe("[object TestShape]");
  });

  it("inheritsToStringTag leaves the prototype changeable", () => {
    const base = Object.getPrototypeOf(TestTriangle.prototype);
    try {
      expect(Reflect.setPrototypeOf(TestTriangle.prototype, {})).toBe(true);
    } finally {
      Object.setPrototypeOf(TestTriangle.prototype, base);
    }
    expect(new TestTriangle(1).describe()).toBe("3 sides");
  });

  it("an immutable prototype keeps its own tag", () => {
    expect(Object.hasOwn(native.classes.Target.prototype, Symbol.toStringTag)).toBe(true);
  });

  it('a getter with invalidThis: "throwAsNode"', () => {
    const get = getterOf(TestTriangle.prototype, "side");
    for (const receiver of [makeShape(3), makeSquare(3), {}, undefined, 1, TestTriangle.prototype])
      expect(() => get.call(receiver)).toThrow(
        expect.objectContaining({
          name: "TypeError",
          code: "ERR_INVALID_THIS",
          message: 'Value of "this" must be of type TestTriangle',
        }),
      );
  });

  it('a getter with invalidThis: "accept"', () => {
    const get = getterOf(TestTriangle.prototype, "receiver");
    for (const receiver of [new TestTriangle(1), makeShape(3), {}, undefined, null, 1, "a", globalThis])
      expect(get.call(receiver)).toBe(receiver);
    const child = Object.create(TestTriangle.prototype);
    expect(child.receiver).toBe(child);
  });

  it("call without new makes an instance of the class", () => {
    const key = Key(4);
    expect(Object.getPrototypeOf(key)).toBe(Key.prototype);
    expect([key.bits, new Key(4).bits]).toEqual([8, 4]);
  });

  it("an own accessor can be configurable, and comes before what is added", () => {
    const key = Object.assign(new Key(4), { added: 1 });
    expect(Object.getOwnPropertyDescriptor(key, "bits")!.configurable).toBe(true);
    expect(Object.entries(key)).toEqual([
      ["bits", 4],
      ["added", 1],
    ]);
    expect(delete key.bits).toBe(true);
    expect(Object.keys(key)).toEqual(["added"]);
  });

  it('ignoresAssignment: "lenientSetter" has a setter that does nothing, for any receiver', () => {
    "use strict";
    const key = new Key(4);
    key.usage = 1;
    for (const receiver of [key, {}, new Proxy(key, {})]) expect(Reflect.set(key, "usage", 1, receiver)).toBe(true);
    expect(key.usage).toBe(4);
    expect(typeof Object.getOwnPropertyDescriptor(Key.prototype, "usage")!.set).toBe("function");
  });

  it("ignoresAssignment: true has no setter, and assigning does nothing in strict mode either", () => {
    "use strict";
    const key = new Key(4);
    key.fixed = 1;
    class Sub extends Key {}
    const sub = new Sub(5);
    sub.fixed = 1;
    expect([key.fixed, sub.fixed]).toEqual([4, 5]);
    for (const receiver of [key, {}, new Proxy(key, {})]) expect(Reflect.set(key, "fixed", 1, receiver)).toBe(false);
    expect(Object.keys(key)).toEqual(["bits"]);
    expect(Object.getOwnPropertyDescriptor(Key.prototype, "fixed")!.set).toBeUndefined();
    expect(() => (key.bits = 1)).toThrow(TypeError);
  });

  it("ignoresAssignment: true belongs to the property, not to its getter, and ends when it is defined again", () => {
    "use strict";
    const key = new Key(4);
    const fixed = Object.getOwnPropertyDescriptor(Key.prototype, "fixed")!;
    expect("writable" in fixed).toBe(false);
    const other = Object.defineProperty({} as any, "x", { get: fixed.get });
    expect(() => (other.x = 1)).toThrow(TypeError);
    const copy = Object.create(null, { fixed });
    expect(() => (copy.fixed = 1)).toThrow(TypeError);
    key.fixed = 1;
    Object.defineProperty(Key.prototype, "fixed", fixed);
    expect(() => (key.fixed = 1)).toThrow(TypeError);
    expect(key.fixed).toBe(4);
  });

  it("a webIDL function that rejects gives a pending promise once the context has stopped", async () => {
    const { later, stop } = native;
    await expect(later(-1)).rejects.toThrow(new RangeError("delay must not be negative"));
    await expect(later("1")).rejects.toThrow("delay must be a number");
    stop(true);
    let settled = 0;
    const count = () => settled++;
    try {
      later(-1).then(count, count);
      later("1").then(count, count);
    } finally {
      stop(false);
    }
    for (let i = 0; i < 5; i++) await null;
    expect(settled).toBe(0);
  });
});
