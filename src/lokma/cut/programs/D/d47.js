const util = require("node:util");
class A { constructor() { this.a = 1; } }
console.log(util.inspect({ a: new A(), b: [undefined, null], s: "a'b\n" }), util.types.isRegExp({}), util.format("%s %d %j %o", "a", 1, {}, []), util.isDeepStrictEqual({}, {}));
console.log(Bun.inspect(new Map([["a-b", 1]])), Bun.deepEquals([1], [1]));
console.error(new Error("x-y").message);
