/**
 * What `addon.c` answers, written down from the stock bun. `checks(addon)` returns the checks that fail, one per
 * line, and nothing when all hold.
 *
 *     bun checks.js <addon.node>
 */
function checks(addon) {
  const failures = [];
  const show = value => {
    if (typeof value === "bigint") return value + "n";
    if (typeof value === "symbol") return String(value);
    if (typeof value === "number") return Object.is(value, -0) ? "-0" : String(value);
    if (typeof value === "function") return "function " + value.name;
    if (value === undefined) return "undefined";
    if (Array.isArray(value)) return "[" + value.map(show).join(",") + "]";
    return JSON.stringify(value);
  };
  const check = (name, actual, expected) => {
    if (show(actual) !== show(expected)) failures.push(name + ": " + show(actual) + ", not " + show(expected));
  };
  const thrown = run => {
    try {
      run();
    } catch (error) {
      if (error === null || typeof error !== "object") return String(error);
      return error.constructor.name + ": " + error.message + (error.code === undefined ? "" : " " + error.code);
    }
    return "nothing";
  };

  const object = {};
  check("echo", addon.echo(object) === object, true);
  check("arguments", addon.argumentsOf.call(object, 1).slice(0, 4), [1, 1, undefined, undefined]);
  check("this", addon.argumentsOf.call(object)[4] === object, true);
  check("this of a plain call", (0, addon.argumentsOf)()[4] === globalThis, true);
  check("this of a primitive", typeof addon.argumentsOf.call(5)[4], "object");

  const types = [undefined, null, true, 1.5, "s", Symbol(), {}, () => 1, 1n, [], new Proxy(() => 1, {}), new Number(1)];
  check("typeof", types.map(value => addon.typeOf(value)), [0, 1, 2, 3, 4, 5, 6, 7, 9, 6, 7, 6]);

  check("numbers", addon.numbers(3.9), [0, 3, 3, 3, 3.9, 7]);
  check("negative numbers", addon.numbers(-1), [0, -1, 4294967295, -1, -1, 7]);
  check("large numbers", addon.numbers(2 ** 32 + 5), [0, 5, 5, 2 ** 32 + 5, 2 ** 32 + 5, 7]);
  check("infinite numbers", addon.numbers(-Infinity), [0, 0, 0, 0, -Infinity, 7]);
  check("not numbers", addon.numbers("1").slice(0, 2), [6, 0]);

  check("lengths", addon.stringLength("abc"), [3, 3, 3]);
  check("latin1 lengths", addon.stringLength("h\u00e9"), [3, 2, 2]);
  check("wide lengths", addon.stringLength("\u20ac\u{1f600}\ud800"), [10, 4, 4]);
  check("utf8 into", addon.stringInto("h\u00e9", 64, 0), [3, 104, 195, 169, 0, 127, 127, 127, 127, 127]);
  check("utf8 cut", addon.stringInto("h\u00e9", 3, 0), [1, 104, 0, 127, 127, 127, 127, 127, 127, 127]);
  check("wide utf8 cut", addon.stringInto("a\u20acb", 4, 0), [1, 97, 0, 127, 127, 127, 127, 127, 127, 127]);
  check("latin1 into", addon.stringInto("h\u00e9\u20ac", 3, 1), [2, 104, 233, 0, 127, 127, 127, 127, 127, 127]);
  check("utf16 into", addon.stringInto("h\u20acxy", 3, 2), [2, 104, 8364, 0, 32639, 32639, 32639, 32639, 32639, 32639]);
  check("latin1 to utf16", addon.stringInto("abcd", 3, 2), [2, 97, 98, 0, 32639, 32639, 32639, 32639, 32639, 32639]);
  check("no room", addon.stringInto("abc", 0, 0)[0], 0);
  check("room for the end only", addon.stringInto("abc", 1, 0).slice(0, 3), [0, 0, 127]);

  const key = Symbol("key");
  const made = addon.makeObject(key);
  check("made", Object.keys(made), ["7", "key", "h\u00e9"]);
  check("made values", [made.key, made["h\u00e9"], made[7], made[key]], [1, 2, 3, 4]);
  check("made prototype", Object.getPrototypeOf(made) === Object.prototype, true);
  check("property", addon.readProperty({ a: 1 }, "a"), [true, true, 0, 1]);
  check("inherited property", addon.readProperty(Object.create({ a: 1 }), "a"), [true, false, 0, 1]);
  check("property of a number", addon.readProperty({ 5: "five" }, 5).slice(0, 3), [true, false, 4]);
  check("element", addon.readElement([1, 2], 1), [true, 2, true]);
  check("named", addon.namedProperty({ name: "n" }), [true, "n"]);
  check("named of a string", addon.namedProperty("s"), [false, undefined]);
  check("names of null", thrown(() => addon.propertyNames(null)).split(":")[0], "TypeError");
  check("delete", addon.deleteProperty({ a: 1 }, "a"), true);
  check("delete sealed", addon.deleteProperty(Object.seal({ a: 1 }), "a"), false);

  const parent = { inherited: 1 };
  const child = Object.create(parent);
  child[1] = 1;
  child.own = 2;
  child[key] = 3;
  Object.defineProperty(child, "hidden", { value: 4 });
  check("names", addon.propertyNames(child), ["1", "own", "inherited"]);
  const endless = new Proxy({ own: 1 }, { getPrototypeOf: () => endless });
  check("names of an endless chain", thrown(() => addon.propertyNames(endless)).split(":")[0], "RangeError");
  check("all names of an endless chain", thrown(() => addon.allPropertyNames(endless, 0, 1, 1)).split(":")[0], "RangeError");
  check("all own names", addon.allPropertyNames(child, 1, 0, 1), ["1", "own", "hidden", key]);
  check("own strings as numbers", addon.allPropertyNames(child, 1, 16, 0), [1, "own", "hidden"]);
  check("own symbols", addon.allPropertyNames(child, 1, 8, 0), [key]);
  check("enumerable", addon.allPropertyNames(child, 1, 2, 1), ["1", "own", key]);
  check("writable", addon.allPropertyNames(child, 1, 1, 1), ["1", "own", key]);
  check("inherited names", addon.allPropertyNames(child, 0, 2 | 16, 1), ["1", "own", "inherited"]);
  let walks = 0;
  const trap = new Proxy(
    { behind: 1 },
    {
      getPrototypeOf(target) {
        if (++walks > 1) throw new Error("second walk");
        return Reflect.getPrototypeOf(target);
      },
    },
  );
  const walked = thrown(() => addon.allPropertyNames(Object.create(trap), 0, 2, 1));
  check("a walk that throws", [walked.split(":")[0], walks], ["Error", 2]);

  check("call", addon.call((a, b) => a + b, null, 1, 2), [0, false, 3, undefined]);
  const failing = addon.call(() => {
    throw new RangeError("inside");
  }, null);
  check("call that throws", [failing[0], failing[1], String(failing[3])], [10, true, "RangeError: inside"]);
  check("call of no function", thrown(() => addon.call(5, null)), "nothing");
  check("status of no function", addon.call(5, null)[0], 1);
  check(
    "exception through",
    thrown(() =>
      addon.callAndLetThrow(() => {
        throw new Error("through");
      }),
    ),
    "Error: through",
  );

  class Point {
    constructor(x) {
      this.x = x;
    }
  }
  check("construct", addon.construct(Point, 4).x, 4);
  check("instanceof", [addon.instanceOf(new Point(1), Point), addon.instanceOf({}, Point)], [true, false]);
  check("instanceof of a number", thrown(() => addon.instanceOf({}, 5)).split(":")[0], "TypeError");

  check("thrown error", thrown(() => addon.throwError(0)), "Error: plain h\u00e9 CODE_A");
  check("thrown type error", thrown(() => addon.throwError(1)), "TypeError: typed");
  check("thrown range error", thrown(() => addon.throwError(2)), "RangeError: ranged CODE_C");
  check("thrown syntax error", thrown(() => addon.throwError(3)), "SyntaxError: syntax");
  check("thrown value", thrown(() => addon.throwError(4)), "42");

  const made_error = addon.createError(1, "C", "m");
  check("error", [made_error instanceof TypeError, made_error.message, made_error.code], [true, "m", "C"]);
  check("error keys", Object.keys(made_error), ["code"]);
  check("error without code", addon.createError(2, undefined, "").code, undefined);
  check("error stack", typeof addon.createError(0, undefined, "s").stack, "string");
  check("error of a number", addon.createError(0, undefined, 5), 3);
  check("error with a numeric code", addon.createError(3, 5, "m"), 3);

  check("bool", addon.coerce("", 0), [0, false, undefined]);
  check("number", addon.coerce("12", 1), [0, 12, undefined]);
  check("number of a symbol", addon.coerce(Symbol(), 1)[0], 6);
  check("number of a bigint", addon.coerce(1n, 1)[0], 6);
  check("string", addon.coerce(12, 2), [0, "12", undefined]);
  check("string of a symbol", addon.coerce(Symbol(), 2)[0], 3);
  check("object", typeof addon.coerce("s", 3)[1], "object");
  check("object of null", addon.coerce(null, 3)[0], 2);

  check("last error", addon.lastError("x"), [6, 6, "A number was expected"]);
  check("no error", addon.lastError(1), [0, 0, ""]);

  check("function", [addon.echo.name, addon.plain.name, typeof addon.plain.prototype], ["echo", "plain", "object"]);
  const attributes = target =>
    Object.entries(Object.getOwnPropertyDescriptors(target)).map(
      ([key, { writable, enumerable, configurable }]) =>
        key + ":" + (writable ? "w" : "") + (enumerable ? "e" : "") + (configurable ? "c" : ""),
    );
  check("properties of a function", attributes(addon.plain), ["length:c", "name:c", "prototype:wc"]);
  check("properties of a class", attributes(addon.Counter), ["length:c", "name:c", "describe:wc", "start:e", "prototype:wc"]);
  check("properties of a prototype", Object.getOwnPropertyNames(addon.Counter.prototype), ["increment", "value", "constructor"]);
  check("names of accessors", Object.getOwnPropertyDescriptor(addon.Counter.prototype, "value").get.name, "get value");
  check("constructor of a function", addon.plain.prototype.constructor === addon.plain, true);
  check("version", [addon.version, Object.keys(addon).includes("version")], [10, true]);

  const { Counter } = addon;
  const counter = new Counter(5);
  check("class", [counter instanceof Counter, Counter.name, counter.increment(), counter.value], [true, "Counter", 6, 6]);
  counter.value = 10;
  check("setter", counter.increment(), 11);
  check("static", [Counter.describe(), Counter.start], ["a counter", 0]);
  check("own properties of an instance", Object.keys(counter), []);
  check("without new", thrown(() => Counter(1)), "TypeError: not with new");
  check("wrong this", thrown(() => counter.increment.call({})), "Error: not a counter");
  class Twice extends Counter {
    constructor() {
      super(1);
      this.extra = true;
    }
    twice() {
      this.increment();
      return this.increment();
    }
  }
  const twice = new Twice();
  check("subclass", [twice.twice(), twice instanceof Counter, twice.extra], [3, true, true]);

  const wrapped = Object.freeze({});
  check("wrap", [addon.wrapObject(wrapped, 7), addon.wrapObject(wrapped, 8)], [0, 1]);
  check("unwrap", [addon.unwrapObject(wrapped), addon.unwrapObject({})], [7, -1]);
  check("remove wrap", [addon.removeWrap(wrapped), addon.removeWrap(wrapped), addon.unwrapObject(wrapped)], [7, -1, -1]);
  check("wrap a primitive", addon.wrapObject(1, 1), 1);
  let trapped = false;
  const proxy = new Proxy({}, { get: () => (trapped = true), has: () => (trapped = true) });
  check("wrap a proxy", [addon.wrapObject(proxy, 3), addon.unwrapObject(proxy), trapped], [0, 3, false]);
  check("remove wrap of a proxy", addon.removeWrap(proxy), 3);

  const external = addon.newExternal(21);
  check("external", [addon.typeOf(external), addon.readExternal(external), addon.readExternal({})], [8, 21, -1]);

  const strong = addon.makeRef({ n: 1 }, 1);
  check("reference", addon.refValue(strong), { n: 1 });
  check("count up and down", [addon.refRef(strong), addon.refUnref(strong), addon.refUnref(strong)], [2, 1, 0]);
  check("below zero", addon.refUnref(strong), -9);
  const primitive = addon.makeRef("text", 1);
  check("reference to a string", addon.refValue(primitive), "text");
  addon.refUnref(primitive);
  check("string let go", [addon.refValue(primitive), addon.refRef(primitive)], ["gone", 0]);
  const registered = addon.makeRef(Symbol.for("kept"), 0);
  check("reference to a registered symbol", addon.refValue(registered) === Symbol.for("kept"), true);
  addon.deleteRef(primitive);
  addon.deleteRef(registered);

  const tagged = {};
  check("tag", [addon.tag(tagged, 1), addon.tag(tagged, 0)], [0, 1]);
  check("check tag", [addon.checkTag(tagged, 1), addon.checkTag(tagged, 0), addon.checkTag({}, 1)], [true, false, false]);

  const buffer = addon.makeArrayBuffer(8);
  check("array buffer", [...new Uint8Array(buffer)], [1, 2, 3, 4, 5, 6, 7, 8]);
  const view = addon.viewOf(3, buffer, 2, 2);
  check("typed array", [view.constructor.name, view.length, view.byteOffset], ["Int16Array", 2, 2]);
  check("unaligned", thrown(() => addon.viewOf(3, buffer, 1, 1)).split(":")[0], "RangeError");
  check("too long", thrown(() => addon.viewOf(1, buffer, 0, 9)).split(":")[0], "RangeError");
  check("no typed array", thrown(() => addon.viewOf(99, buffer, 0, 1)).split(":")[0], "Error");
  const data = addon.dataView(buffer, 1, 3);
  check("data view", [data.constructor.name, data.getUint8(0), data.byteLength], ["DataView", 2, 3]);
  check("data view out of range", thrown(() => addon.dataView(buffer, 8, 1)).split(":")[0], "RangeError");
  const node = addon.makeBuffer(3);
  check("buffer", [Buffer.isBuffer(node), node.toString()], [true, "xxx"]);
  check("empty buffer", addon.makeBuffer(0).length, 0);
  check("copied buffer", addon.copyBuffer().toString(), "hello");
  const outside = addon.externalBuffer(false);
  check("external buffer", [Buffer.isBuffer(outside), outside.toString()], [true, "external"]);
  const nothing = addon.externalBuffer(true);
  check("external buffer of nothing", [Buffer.isBuffer(nothing), nothing.length], [true, 0]);
  check("external array buffer", new Uint8Array(addon.externalArrayBuffer())[0], 101);
  const letters = moved => Array.from(new Uint8Array(moved), code => String.fromCharCode(code || 46)).join("");
  const move = (...sizes) => letters(sizes.reduce((from, size) => from.transfer(size), addon.externalArrayBuffer()));
  check("transfer", [move(undefined), move(12), move(3), move(0)], ["external", "external....", "ext", ""]);
  check("transfer again", [move(undefined, 20, 5), move(3, 5, 5), move(0, 2)], ["exter", "ext..", ".."]);
  const left = addon.externalArrayBuffer();
  left.transfer(4);
  check("transferred", [left.detached, left.byteLength], [true, 0]);
  check("buffer from", addon.bufferFrom(buffer, 1, 3)[0], 2);
  check("buffer out of range", thrown(() => addon.bufferFrom(buffer, 8, 1)).startsWith("RangeError"), true);
  check("kinds of a view", addon.kinds(view), [true, true, false]);
  check("kinds of a data view", addon.kinds(data), [true, false, false]);
  check("kinds of an array buffer", addon.kinds(buffer), [false, false, false]);
  check("detach", [addon.detach(buffer), buffer.byteLength, view.length], [0, 0, 0]);
  check("detached", addon.kinds(buffer), [false, false, true]);
  check("detach a view", addon.detach(view), 19);
  const none = addon.noBytes();
  check("external array buffer of nothing", [none.byteLength, addon.kinds(none)[2]], [0, true]);

  check("big int", addon.bigInt(5n), [5n, true, 5n, true]);
  check("negative big int", addon.bigInt(-1n), [-1n, true, 18446744073709551615n, false]);
  check("largest signed", addon.bigInt(2n ** 63n - 1n).slice(0, 2), [2n ** 63n - 1n, true]);
  check("over signed", addon.bigInt(2n ** 63n), [-(2n ** 63n), false, 2n ** 63n, true]);
  check("over unsigned", addon.bigInt(2n ** 64n + 3n), [3n, false, 3n, false]);
  check("smallest signed", addon.bigInt(-(2n ** 63n)).slice(0, 2), [-(2n ** 63n), true]);
  check("no big int", addon.bigInt(5), 17);
  check("too many words", thrown(() => addon.tooManyWords()), "RangeError: Out of memory");
  const large = -(2n ** 130n + 2n ** 64n + 7n);
  check("words", addon.bigWords(large, 8), [3, 1, 3, large]);
  check("too few words", addon.bigWords(large, 2), [3, 1, 3, -(2n ** 64n + 7n)]);
  check("words of zero", addon.bigWords(0n, 8), [0, 0, 0, 0n]);
  check("words of a top bit", addon.bigWords(2n ** 63n, 8), [1, 0, 1, 2n ** 63n]);
  check("words of a negative top bit", addon.bigWords(-(2n ** 64n - 1n), 8), [1, 1, 1, -(2n ** 64n - 1n)]);

  check("symbol", [String(addon.symbol("d")), addon.symbol(undefined).description], ["Symbol(d)", undefined]);
  check("numeric symbol", addon.symbol("5").description, "5");
  check("symbol for", addon.symbolFor() === Symbol.for("lokma.h\u00e9"), true);
  check("date", [addon.dateValue(new Date(123)), addon.dateValue({})], [123, -18]);

  check("script", addon.runScript("1 + 1"), [0, 2, undefined]);
  const bad = addon.runScript("throw new Error('in script')");
  check("script that throws", [bad[0], String(bad[2])], [9, "Error: in script"]);
  check("script of a number", addon.runScript(5)[0], 3);

  check("seal", Object.isSealed(addon.seal({ a: 1 }, false)), true);
  check("freeze", Object.isFrozen(addon.seal({ a: 1 }, true)), true);

  check("scopes", addon.scopes(), { kept: 1, second: 12 });
  check("instance data", [addon.instanceData(3), addon.instanceData(4)], [-1, 4]);
  check("external memory", [addon.adjustMemory(1000), addon.adjustMemory(-400)], [1000, 600]);
  check("file name", addon.fileName().startsWith("file:///"), true);
  addon.addHooks();

  return failures.join("\n");
}

if (typeof require === "function" && typeof module === "object" && require.main === module) {
  const failures = checks(require(process.argv[2]));
  console.log(failures || "all checks hold");
}
