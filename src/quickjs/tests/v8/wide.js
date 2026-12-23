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
  line("promises", () => addon.promises(value => value));
  line("scripts", () => addon.scripts("1 + 2"));
  line("scripts with a syntax error", () => addon.scripts("1 +").message);
  line("scripts that throw", () => addon.scripts("throw new RangeError('from a script')"));
  line("values", () => addon.values({ a: [1, { b: undefined }], c: "\u015f" }));
  line("function with data", () => addon.values(1)[12]());
  line("isolates", () => addon.isolates());
  line("callbacks", () => addon.callbacks({ tag: "t", method(...values) { return [this.tag, ...values].join(); } }));
  line("callbacks that throw", () => addon.scripts("5"));
}

if (typeof module === "object") module.exports = wide;
