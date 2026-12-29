const kind = Symbol.for("test:kind");
const is = (value, type) => {
  if (!value || typeof value !== "object") return false;
  if (value instanceof type) return true;
  if (!Object.prototype.hasOwnProperty.call(type, kind)) throw new Error("no kind");
  let cls = Object.getPrototypeOf(value)?.constructor;
  while (cls) {
    if (kind in cls && cls[kind] === type[kind]) return true;
    cls = Object.getPrototypeOf(cls);
  }
  return false;
};
class Column { static [kind] = "Column"; constructor(name) { this.name = name; } }
class Text extends Column { static [kind] = "Text"; }
class Table { static [kind] = "Table"; }
class Sql { static [kind] = "Sql"; }

const defaults = { depth: 3, quote: '"', nested: { on: true } };
const option = (options, name) => (options && name in options ? options[name] : defaults[name]);
const isPlain = value => {
  if (value === null || typeof value !== "object") return false;
  const proto = Object.getPrototypeOf(value);
  return proto === null || proto === Object.prototype || Object.getPrototypeOf(proto) === null;
};
const isThenable = value => value !== null && (typeof value === "object" || typeof value === "function") && typeof value.then === "function";
let mode = "strict";
const allows = (value, type) => (mode === "strict" ? value instanceof type : value != null);
const mostSpecific = (value, a, b) => (value instanceof b ? b : value instanceof a ? a : undefined);

const values = [new Column("a"), new Text("b"), new Table(), new Sql(), {}, [], null, undefined, 1, "text", () => 1, Object.create(null), new Map(), Promise.resolve(1), { then() {} }];
let count = 0;
for (let round = 0; round < 3; round++) {
  mode = round === 1 ? "loose" : "strict";
  for (const value of values) {
    for (const type of [Column, Text, Table, Sql]) {
      count += is(value, type) + allows(value, type);
      count += mostSpecific(value, Column, type) === type;
    }
    count += isPlain(value) + isThenable(value) + (option(value && typeof value === "object" ? value : null, "depth") === 3);
  }
  Sql.prototype.name = "changed " + round;
}
console.log(count);
