/// Calls every function of `wide.cpp` and prints what it gives, line by line. `prepare.ts` runs it on Node, `../v8.c` on
/// the engine.
function wide(addon, printLine) {
  const show = (value, depth = 0) => {
    if (typeof value === "string") return JSON.stringify(value);
    if (typeof value === "bigint") return `${value}n`;
    if (Object.is(value, -0)) return "-0";
    if (typeof value === "function") return `function ${value.name}/${value.length}`;
    if (typeof value === "symbol" || Object(value) !== value) return String(value);
    if (depth > 3) return "...";
    if (value instanceof Error) return `${value.name}(${value.message}${"cause" in value ? `, cause ${value.cause}` : ""})`;
    if (value === globalThis) return "globalThis";
    if (value instanceof Date) return `Date(${value.getTime()})`;
    if (value instanceof RegExp) return String(value);
    if (value instanceof Promise) return "Promise";
    if (value instanceof Number || value instanceof Boolean || value instanceof String) return `Object(${show(value.valueOf())})`;
    if (typeof value[Symbol.toPrimitive] === "function") return "Object(symbol)";
    if (value instanceof Map || value instanceof Set) return `${value.constructor.name}(${value.size})`;
    if (value instanceof ArrayBuffer) return `ArrayBuffer(${value.byteLength})`;
    if (value instanceof DataView) return `DataView(${value.byteOffset}, ${value.byteLength})`;
    if (ArrayBuffer.isView(value)) return `${value.constructor.name}[${value.join()}]`;
    if (Array.isArray(value)) return `[${value.map(item => show(item, depth + 1)).join(", ")}]`;
    const prototype = Object.getPrototypeOf(value);
    const name = prototype === null ? "null " : prototype === Object.prototype ? "" : "derived ";
    return `${name}{${Object.keys(value).map(key => `${key}: ${show(value[key], depth + 1)}`).join(", ")}}`;
  };
  const line = (name, body) => {
    let text;
    try {
      text = show(body());
    } catch (error) {
      text = `threw ${error.name}`;
    }
    printLine(`${name}: ${text}`);
  };
  const thrower = error => () => {
    throw error;
  };

  function* generator() {}
  async function* asyncGenerator() {}
  const kinds = {
    undefined, null: null, true: true, zero: 0, minusZero: -0, fraction: 1.5, minus: -1, large: 2 ** 32, nan: NaN, bigint: 5n,
    string: "a", symbol: Symbol("s"), object: {}, function: () => 1, class: class {}, async: async () => 1, generator, asyncGenerator,
    generatorObject: generator(), arguments: (function () { return arguments; })(), array: [], date: new Date(0), regexp: /a/,
    error: new TypeError("x"), promise: Promise.resolve(), map: new Map(), set: new Set(), weakMap: new WeakMap(), weakSet: new WeakSet(),
    weakRef: new WeakRef({}), mapIterator: new Map().keys(), setIterator: new Set().values(), proxy: new Proxy({}, {}),
    functionProxy: new Proxy(() => 1, {}), number: Object(1), boolean: Object(false), text: Object("a"), boxedSymbol: Object(Symbol.iterator),
    boxedBigint: Object(1n), buffer: new ArrayBuffer(1), shared: new SharedArrayBuffer(1), view: new DataView(new ArrayBuffer(1)),
  };
  for (const [name, value] of Object.entries(kinds)) line(`kinds of ${name}`, () => addon.kinds(value));
  for (const type of [Uint8Array, Uint8ClampedArray, Int8Array, Uint16Array, Int16Array, Uint32Array, Int32Array, Float32Array, Float64Array, BigInt64Array, BigUint64Array]) {
    line(`kinds of ${type.name}`, () => addon.kinds(new type(1)));
  }

  const converted = [undefined, null, true, 0, -0, 1.9, -1.9, NaN, Infinity, -Infinity, 2 ** 31, 2 ** 53, 1e300, "", "7", "07", " 12 ", "abc", [], [3], {}, /x/];
  for (const value of converted) line(`conversions of ${show(value)}`, () => addon.conversions(value));
  line("conversions of a symbol", () => addon.conversions(Symbol("s")).toBoolean);
  line("conversions that throw", () => addon.conversions({ valueOf: thrower(new RangeError("valueOf")) }));
  for (const [a, b] of [[1, "1"], [null, undefined], [NaN, NaN], [0, -0], ["a", "a"], [1n, 1]]) line(`compare ${show(a)} ${show(b)}`, () => addon.compare(a, b));
  line("compare that throws", () => addon.compare(1, { valueOf: thrower(new Error("compared")) }));
  for (const value of [0n, 5n, -5n, 2n ** 63n, -(2n ** 63n), 2n ** 64n - 1n, 2n ** 200n, -(2n ** 200n) + 3n]) line(`bigints ${value}`, () => addon.bigints(value));

  const texts = ["", "ascii", "a longer text that is ascii only", "\u00e9\u00ff", "\u015f\u0131\ud83d\ude00", "a\ud800b", 12, null];
  for (const value of texts) line(`strings ${show(value)}`, () => addon.strings(value));
  line("external strings", () => { const [one, two, ...is] = addon.externalStrings(); return [one.length, one.slice(0, 10), two, ...is]; });

  line("row", () => addon.row(Object.prototype));
  line("row without a prototype", () => addon.row(null));
  line("objects", () => addon.objects({ a: 1, 0: "zero", 2: "two", [Symbol("s")]: 1, get b() { return 2; } }));
  line("frozen by an addon", () => { const input = { a: 1 }; addon.objects(input); return Object.isFrozen(input); });
  line("objects of a class", () => addon.objects(new (class Named { a = 1; })()));
  line("objects without own a", () => addon.objects(Object.create({ a: 1 }, { hidden: { value: 1 } })));
  line("objects that refuse", () => addon.objects(new Proxy({ a: 1 }, { has: thrower(new Error("has trap")) })));
  line("privates", () => addon.privates({}));
  line("privates of a frozen object", () => { const frozen = Object.freeze({}); return [addon.privates(frozen), Reflect.ownKeys(frozen).length, addon.privates(frozen)[0]]; });
  line("symbols", () => { const all = addon.symbols(); return [...all.slice(0, 5).map(String), ...all.slice(5), all[1] === Symbol.for("known"), all[2] === Symbol.iterator]; });

  const caught = (name, body, again) => line(`try ${name}`, () => { const { exception, ...rest } = addon.tryCall(body, again); return [exception, rest.message, rest]; });
  caught("nothing", () => 5);
  caught("an error", thrower(new TypeError("thrown")));
  caught("a string", thrower("text"));
  caught("undefined", thrower(undefined));
  caught("zero", thrower(0));
  caught("an object", thrower({ code: 1 }));
  caught("an error again", thrower(new TypeError("on")), true);
  line("try inside of a callback", () => addon.tryCall(() => { try { addon.tryCall(thrower(new Error("inner")), true); } catch (error) { return `script caught ${error.message}`; } }).returned);
  line("try native", () => addon.tryNative());
  line("errors", () => addon.errors());

  line("buffers", () => addon.buffers(new Uint8Array([7, 8])));
  line("buffer class", () => { const { copy, blank, external, text } = addon.buffers(new Uint8Array(1)); return [copy, blank, external, text].map(it => it.constructor === copy.constructor && it.toString("latin1")); });
  line("encodings", () => addon.encodings("6869"));
  line("fields of system errors", () => addon.encodings("").errors.map(error => ({ ...error })));
  line("array buffers", () => addon.arrayBuffers(new Uint8Array([1, 2, 3, 4]), new Float64Array(3)));
  line("collections", () => addon.collections());
  const handled = [];
  line("promises", () => addon.promises(value => { handled.push(value); return value; }));
  line("scripts", () => addon.scripts("1 + 2"));
  line("scripts with a syntax error", () => addon.scripts("1 +").message);
  line("scripts that throw", () => addon.scripts("throw new RangeError('from a script')"));
  line("origin of a function", () => addon.origin(addon.scripts("(function made() { return 7; })")));
  line("objects that new makes", () => addon.made("w\u015f"));
  line("values", () => addon.values({ a: [1, { b: undefined }], c: "\u015f" }));
  line("function with data", () => addon.values(1)[12]());
  line("trap of a made proxy", () => addon.values(1)[13].named);
  line("sources", () => [new RegExp(""), new RegExp("a/b\n"), Object.defineProperty(/a/, "source", { value: "zz" })].map(it => addon.source(it)));
  line("stores of detached buffers", () => {
    const input = new ArrayBuffer(4, { maxByteLength: 8 });
    new Uint8Array(input).set([1, 2, 3, 4]);
    const results = addon.detachWithStores(input);
    const again = results.pop();
    return [...results, input.byteLength, input.detached, new Uint8Array(again), again.resizable, again.maxByteLength];
  });
  line("isolates", () => addon.isolates());
  line("callbacks", () => addon.callbacks({ tag: "t", method(...values) { return [this.tag, ...values].join(); } }));
  line("no words", () => addon.noWords());
  line("too many words", () => { const [made, caught, error] = addon.tooManyWords(); return [made, caught, error.name]; });
  line("words while thrown", () => { try { addon.wordsWhileThrown(); } catch (error) { return [error.message, addon.recorded()]; } });
  for (const value of [0n, -5n, -(2n ** 200n) + 3n]) line(`word count of ${value}`, () => addon.wordCount(value));
  line("flags", () => [/a/, /a/gimsuyd, /a/v, Object.defineProperty(/a/gi, "flags", { value: "zz" })].map(it => addon.flags(it)));
  line("collections without a constructor", () => {
    const { constructor: map } = Map.prototype, { constructor: set } = Set.prototype;
    delete Map.prototype.constructor;
    delete Set.prototype.constructor;
    try {
      const made = addon.collections();
      return [Object.getPrototypeOf(made[0]) === Map.prototype, Object.getPrototypeOf(made[1]) === Set.prototype];
    } finally {
      Object.defineProperty(Map.prototype, "constructor", { value: map, writable: true, configurable: true });
      Object.defineProperty(Set.prototype, "constructor", { value: set, writable: true, configurable: true });
    }
  });
  line("parts of a proxy", () => addon.proxyParts(new Proxy({ a: 1 }, { has: undefined })));
  line("parts of a revoked proxy", () => { const { proxy, revoke } = Proxy.revocable({}, {}); revoke(); return addon.proxyParts(proxy); });
  line("attributes through a proxy", () => {
    const asked = [];
    const looping = new Proxy({ here: 1 }, {
      getPrototypeOf() { asked.push("getPrototypeOf"); if (asked.length > 10) throw new Error("loops"); return looping; },
      getOwnPropertyDescriptor(target, key) { asked.push(key); return Reflect.getOwnPropertyDescriptor(target, key); },
    });
    return [addon.attributes(looping, "here"), addon.attributes(looping, "missing"), addon.attributes(Object.create(looping), "missing"), asked];
  });
  const keyed = { a: 1, 0: 2, [Symbol("s")]: 3 };
  for (const filter of [0, 8, 16, 24]) line(`keys with filter ${filter}`, () => [addon.keys(keyed, filter, false), addon.keys(keyed, filter, true)]);
  class Told extends Error { toString() { return "own"; } }
  const thrown = {
    "an own toString": new Told("told"),
    "a getter message": Object.defineProperty(new RangeError(), "message", { get: () => "got" }),
    "no message": new TypeError(),
    "no name": Object.assign(new Error("only"), { name: "" }),
    "an undefined name": Object.assign(new Error("m"), { name: undefined }),
    "a number name": Object.assign(new Error("m"), { name: 5, message: 6 }),
    "a proxy name": Object.setPrototypeOf(new Error("m"), new Proxy(Error.prototype, { get() { return "trapped"; } })),
    "a symbol": Symbol("what"),
    "a symbol without description": Symbol(),
    "a number": 5,
  };
  for (const [name, error] of Object.entries(thrown)) line(`message of ${name}`, () => addon.messageOf(thrower(error)));
  for (const name of ["catcherWhileThrown", "thrownInACatcher", "storeWhileThrown"]) {
    line(name, () => { try { addon[name](); } catch (error) { return [error.message, addon.recorded()]; } return ["nothing thrown", addon.recorded()]; });
  }
  for (const value of [undefined, null, 0, 1.5, "text"]) {
    line(`catcher while ${value} is thrown`, () => { try { addon.catcherWhileThrown(value); } catch (error) { return [error, addon.recorded()]; } });
  }
  line("message of joined strings", () => {
    const joined = "m".repeat(9000) + "n".repeat(9000);
    return ["Named", ""].map(name => addon.messageOf(thrower(Object.assign(new Error(), { name, message: joined }))).length);
  });
  line("too large a buffer", () => { const [made, caught, released, error] = addon.tooLargeBuffer(); return [made, caught, released, error && error.code]; });
  for (const value of ["\u00e9", "a\u00e9", "a\ud83d\ude00", "\u00e9\u00e9", "\ud800b"]) {
    for (let room = 0; room < 6; room += 1) line(`utf8 of ${show(value)} into ${room}`, () => addon.decode(value, 1, room));
  }
  line("buffer encoding of a text", () => addon.decode("a\u00e9", 6, 2));
  for (const value of ["abc", "\u015fb"]) {
    for (const room of [0, 1, 3, 4, 5, 7]) line(`ucs2 of ${show(value)} into ${room}`, () => addon.decode(value, 3, room));
  }
  for (const encoding of [0, 4]) line(`bytes in encoding ${encoding}`, () => addon.decode("\u00e9\ud83d\ude00", encoding, 2));
  line("hex of odd length", () => addon.decode("41424", 5, 4));
  for (const value of ["YWJ", "YWJjZA"]) line(`base64 ${value}`, () => addon.decode(value, 2, 8));
  line("bytes of a view", () => [addon.decode(new Uint8Array(3), 6), addon.decode(new Uint8Array(3), 4)]);
  const faulty = { method() { throw new RangeError("from a method"); }, fine() { return this === faulty; }, number: 1 };
  for (const named of [true, false]) {
    for (const name of ["method", "fine", "none", "number"]) line(`call ${name} by ${named ? "characters" : "string"}`, () => addon.callByName(faulty, name, named));
  }

  return () => line("handlers of promises", () => handled);
}

if (typeof module === "object") module.exports = wide;
