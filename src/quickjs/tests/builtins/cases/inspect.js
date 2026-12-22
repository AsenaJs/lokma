const isStock = typeof Bun !== "undefined" && Bun.version !== undefined;
const { inspect, format, formatWithOptions, stripVTControlCharacters } = isStock
  ? load("node:util")
  : load("internal:util/inspect");

const show = (value, options) => print(inspect(value, options));

for (const value of [
  1,
  -0,
  1.5,
  NaN,
  5n,
  "it's",
  "a \"b\" 'c'",
  "a\nb\t\x01",
  true,
  null,
  undefined,
  Symbol("s"),
  Symbol(),
])
  show(value);
show([]);
show([1, "two", [3, [4, [5, [6]]]]]);
show([1, , , 4]);
show(Object.assign([1, 2], { extra: true, "-1": 0 }));
show(Array.from({ length: 200 }, (_, i) => i));
show(Array.from({ length: 30 }, (_, i) => "item".repeat((i % 3) + 1)));
show({});
show({ a: 1, "b-c": 2, 3: 4, [Symbol("key")]: { deep: { deeper: { deepest: {} } } } });
show({ a: { b: { c: { d: 1 } } } }, { depth: 0 });
show({ a: { b: { c: { d: 1 } } } }, { depth: null });
show({ long: "x".repeat(60), other: "y".repeat(60), more: [1, 2, 3] });
show({
  get a() {
    return 1;
  },
  set a(_) {},
  get b() {
    return 2;
  },
  set c(_) {},
});
show(
  {
    get a() {
      return { b: 1 };
    },
    get c() {
      throw new Error("inside");
    },
  },
  { getters: true },
);
show(Object.create(null));
show(Object.assign(Object.create(null), { a: 1 }));
show(Object.create({ inherited: 1 }));
show(Object.defineProperty({}, "hidden", { value: 1 }), { showHidden: true });
show([1, 2, 3], { showHidden: true });

class Point {
  constructor() {
    this.x = 1;
  }
}
class Tagged extends Point {
  get [Symbol.toStringTag]() {
    return "tag";
  }
}
show(new Point());
show(new Tagged());
show(Point);
show(Tagged);
show(class {});
show(function named() {});
show(() => {});
show(async function later() {});
show(function* steps() {});
show(Object.assign(function withKeys() {}, { a: 1 }));
class Empty {}
show(new Empty());
show(Object.setPrototypeOf(new Point(), null));

const map = new Map([
  ["a", 1],
  [{ b: 2 }, new Set([1, "2"])],
]);
show(map);
show(map.keys());
show(map.values());
show(map.entries());
show(new Set([1, [2]]).values());
show(new Set([1]).entries());
show(new Map());
show(new Set());
show(new Map([["a", new Map([["b", new Map([["c", 1]])]])]]), { depth: 1 });
show(
  new Map([
    ["b", 2],
    ["a", 1],
  ]),
  { sorted: true },
);
show({ b: 1, a: 2 }, { sorted: true });
show(new WeakMap());
show(new WeakSet());

show(Promise.resolve(4));
show(Promise.reject(3).catch(() => {}) && new Promise(() => {}));
const rejected = Promise.reject(new TypeError("no").message);
rejected.catch(() => {});
show(rejected);
show(new Proxy({ a: 1 }, {}));
show(new Proxy({ a: 1 }, { get: () => 5 }), { showProxy: true });
show(new Proxy(function target() {}, {}), { showProxy: 1 });
const revoked = Proxy.revocable({}, {});
revoked.revoke();
show(revoked.proxy, { showProxy: true });
show(revoked.proxy);

show(new Date(0));
show(new Date(NaN));
show(/a+b/gi);
show(Object.assign(/a/, { extra: 1 }));
show(new Number(3));
show(new String("boxed"));
show(new Boolean(false));
show(Object(5n));
show(Object(Symbol("boxed")));
show(new Uint8Array([1, 2, 3]));
show(new Float64Array(2));
show(new BigInt64Array([1n]));
show(new ArrayBuffer(4));
show(new DataView(new ArrayBuffer(2)));
(function () {
  show(arguments);
})(1, "a");

const circular = { name: "loop" };
circular.self = circular;
circular.list = [circular, { circular }];
show(circular);

const quiet = new Error("message");
quiet.stack = "Error: message\n    at somewhere (file.js:1:2)";
show(quiet);
show(Object.assign(quiet, { code: "E_CODE" }));
const caused = new RangeError("outer", { cause: quiet });
caused.stack = "RangeError: outer\n    at elsewhere (file.js:3:4)";
show(caused);
show({ nested: quiet });
const silent = new Error("silent");
silent.stack = "";
show([silent]);

const custom = Symbol.for("nodejs.util.inspect.custom");
show({ [custom]: (depth, options) => `custom ${depth} ${typeof options.stylize}` });
show({ [custom]: () => ({ instead: 1 }) });
show([{ [custom]: () => "first\nsecond" }]);
show({ a: 1, b: "two", c: [null, undefined, true, 5n, Symbol("s"), new Date(0), /x/], f() {} }, { colors: true });
show("x".repeat(200), { maxStringLength: 10 });
show([1, 2, 3, 4], { maxArrayLength: 2 });
show(new Set([1, 2, 3]), { maxArrayLength: 1 });
show({ a: [1, 2, { b: 3 }] }, { compact: false });
show({ a: [1, 2, { b: 3 }] }, { compact: true });
show({ a: "b", c: ["d", "e"] }, { breakLength: 10 });
show([123456789, -1234.5678, 1e21], { numericSeparator: true });
show({ "a\nb": 1, "": 2, "ü": 3 });
show("\ud800 lone");
show(["é", "日本", "😀"]);
show(globalThis === undefined);

print(format("%s %d %i %f %j %o %O %c%%", "text", "42", 42.9, "1.5", { a: 1 }, [1], { b: 2 }, "css"));
print(format("%s", Symbol("s"), 5n, { a: 1 }));
print(format("%s %s", "one"));
print(format("%s", { toString: () => "own" }));
print(format("%s", new Point()));
print(format("%s", class Kept {}));
print(format("%d %i", 5n, "x"));
print(format("no placeholder", 1, "a", [2]));
print(format(1, 2, "3"));
print(format("%x %"));
print(formatWithOptions({ colors: true }, "%s %O", "a", { b: 1 }));
print(JSON.stringify(stripVTControlCharacters("\u001b[31mred\u001b[39m")));
print(JSON.stringify(inspect.defaultOptions));
print(Object.keys(inspect.colors).length + Object.keys(inspect.styles).join());
