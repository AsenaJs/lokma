/** Elements of a list that is a captured variable, read by a number of the function and asked whether they are `null`, and the constants, which have pieces of their own. Prints what is wrong, or that nothing is. The same read with the list as an argument, which no such piece takes, says what is right. */
const wrong = [];
const show = value => typeof value === "function" ? "function" : typeof value === "object" && value ? `object ${value.id}` : `${typeof value} ${Object.is(value, -0) ? "-0" : String(value)}`;
const attempt = work => { try { return show(work()); } catch (error) { return `${error.name}: ${error.message}`; } };
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const turns = 60;

const plain = (list, k) => list[k];
const readers = list => ({
  read: k => list[k],
  is: k => { if (list[k] === null) return true; return false; },
  isnt: k => { if (list[k] !== null) return true; return false; },
  turned: k => { if (!(null === list[k])) return true; return false; },
  chosen: k => list[k] === null ? 1 : 2,
  value: k => list[k] === null,
  loose: k => { if (list[k] == null) return true; return false; },
});
const kinds = {
  list: [null, 1, "a", undefined, { id: 4 }, null, 2.5, -0], empty: [], hole: [1, , null], frozen: Object.freeze([null, 1]), text: "abc", bytes: new Uint8Array([1, 0]), floats: new Float64Array([NaN, -0]), large: new BigInt64Array([2n ** 62n, 0n]),
  object: { 0: null, 1: 7, x: null, id: "o" }, arguments: (function () { return arguments; })(null, 3), number: 5, none: undefined, null: null, boxed: Object("xy"),
  getter: Object.defineProperty([1, 2], 0, { get() { return null; } }), throwing: new Proxy([], { get(_, name) { throw new RangeError(String(name)); } }),
  under: Object.setPrototypeOf([, 3], [null, 9, null]),
};
const keys = [0, 1, 2, 3, 4, 5, 6, 7, 8, -1, 1.5, -0, "1", "x", "length", NaN, 2 ** 31, 2 ** 32, null, undefined, true, 1n, { toString: () => "1" }, [0]];
for (const [kind, list] of Object.entries(kinds)) {
  const by = readers(list);
  for (let turn = 0; turn < 12; turn++) for (let k = 0; k < keys.length; k++) {
    const key = keys[k], right = attempt(() => plain(list, key)), at = `${kind}[${typeof key === "object" ? "object" : String(key)}]`;
    check(at, attempt(() => by.read(key)), right);
    const is = right.includes("Error: ") ? null : right === "object null";
    for (const [name, no, yes] of [["is", false, true], ["isnt", true, false], ["turned", true, false], ["chosen", 2, 1], ["value", false, true]]) check(`${at}, ${name}`, attempt(() => by[name](key)), is === null ? right : show(is ? yes : no));
    check(`${at}, loose`, attempt(() => by.loose(key)), is === null ? right : show(is || right === "undefined undefined"));
  }
}

for (let turn = 0; turn < turns; turn++) {
  const early = k => list[k], asks = k => { if (list[k] === null) return "null"; return "other"; };
  let seen = [];
  for (const f of [early, asks]) try { f(0); seen.push("no error"); } catch (error) { seen.push(error.name); }
  let list = [null, turn];
  check("a list before its birth", [...seen, early(1), asks(0), asks(1)].join(), `ReferenceError,ReferenceError,${turn},null,other`);
  list = [turn, null]; check("another list", [early(0), asks(0), asks(1)].join(), `${turn},other,null`);
  list = "z"; check("a text in its place", [early(0), asks(0)].join(), "z,other");
}
for (let turn = 0; turn < turns; turn++) {
  const list = [{ id: turn }, { id: -turn }, null], take = k => { const value = list[k]; list[k] = null; return value; };
  const first = take(0), second = take(1), more = []; for (let i = 0; i < 30; i++) more.push({ id: "other" });
  check("a value that lives longer than its place", `${first.id},${second.id},${take(2)},${list.join()}`, `${turn},${-turn},null,,,`);
  const last = () => { let kept = { id: 0 }, sum = ""; for (let k = 0; k < 3; k++) { kept = again[k]; sum += kept === null ? "n" : kept.id; } return sum; }, again = [{ id: 1 }, { id: 2 }, null];
  check("into a variable that holds something", last(), "12n");
}
for (let turn = 0; turn < turns; turn++) {
  const list = [1, null, 3, 4, null], shrinks = () => { let seen = ""; for (let k = 0; k < list.length; k++) { if (list[k] === null) { seen += "n"; list[k] = 7; list.length = 4; } else seen += list[k]; } return seen; };
  check("a list that shrinks in its loop", `${shrinks()} ${shrinks()}`, "1n34 1734");
  let other = [null, 1]; const asks = k => { if (other[k] === null) return "null"; return "other"; };
  check("a key that runs a script", `${asks({ toString() { other = [8, null]; return "0"; } })} ${asks(0)} ${asks(1)}`, "null other null");
  const own = k => { const more = () => k++; more(); if (list[k] === null) return "null"; return list[k]; };
  check("a key that is captured too", `${own(-1)},${own(1)}`, "1,3");
  const inside = (a, k) => a + (list[k] === null ? 10 : 20) + (list[k] ?? 5) * a;
  check("inside of an expression", `${inside(1, 0)},${inside(2, 9)},${inside("x", 2)}`, "22,32,x20NaN");
}

const none = () => undefined, empty = () => null, yes = () => true, no = () => false, nothing = () => {};
const store = (odd) => { let a = undefined, b = null, c = true, d = false; if (odd) { a = null; b = undefined; c = false; d = true; } const o = { a: undefined, b: null, c: true, d: false }; return [a, b, c, d, o.a, o.b, o.c, o.d, undefined, null, true, false].map(show).join(); };
const given = (...all) => all.map(show).join(), over = odd => { let v = { id: 1 }; if (odd) v = undefined; else v = null; return v; };
for (let turn = 0; turn < turns; turn++) {
  check("constants that are returned", [none(), empty(), yes(), no(), nothing()].map(show).join(), "undefined undefined,object null,boolean true,boolean false,undefined undefined");
  check("constants that are stored", store(turn & 1), `${turn & 1 ? "object null,undefined undefined,boolean false,boolean true" : "undefined undefined,object null,boolean true,boolean false"},undefined undefined,object null,boolean true,boolean false,undefined undefined,object null,boolean true,boolean false`);
  check("constants that are handed over", given(undefined, null, true, false, 0), "undefined undefined,object null,boolean true,boolean false,number 0");
  check("constants over an object", show(over(turn & 1)), turn & 1 ? "undefined undefined" : "object null");
}
console.log(wrong.length ? wrong.slice(0, 20).join("\n") : "every element is right");
