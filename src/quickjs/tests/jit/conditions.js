/** Conditions of several parts, `in`, `instanceof`, `for…of`: whatever the machine code joins into one jump. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, ...rest) => { let last; for (let i = 0; i < 60; i++) last = work(...rest); return last; };
const outcome = work => { try { return work(); } catch (error) { return error.name; } };
const churn = () => { const all = []; for (let i = 0; i < 40; i++) all.push({ id: -1, i }); return all.length; };

const values = [0, 1, -1, "", "a", "a" + String(values_count()), null, undefined, NaN, -0, 1.5, 0n, 1n, true, false, {}, [], () => 1, Symbol("s")];
function values_count() { return 19; }
const is = value => value === true;
const truth = value => { if (value) return true; return false; };
const pairs = {
  or: [(a, b) => { if (a || b) return 1; return 2; }, (a, b) => (is(truth(a)) ? 1 : is(truth(b)) ? 1 : 2)],
  and: [(a, b) => { if (a && b) return 1; return 2; }, (a, b) => (is(truth(a)) ? (is(truth(b)) ? 1 : 2) : 2)],
  "not or": [(a, b) => { if (!(a || b)) return 1; return 2; }, (a, b) => (is(truth(a)) ? 2 : is(truth(b)) ? 2 : 1)],
  "not and": [(a, b) => { if (!(a && b)) return 1; return 2; }, (a, b) => (is(truth(a)) ? (is(truth(b)) ? 2 : 1) : 1)],
  "not, or another kind": [(a, b) => { if (!a || typeof a !== "object") return 1; return b ? 2 : 3; }, (a, b) => (is(truth(a)) ? (typeof a === "object" ? (is(truth(b)) ? 2 : 3) : 1) : 1)],
  "both kinds, turned": [(a, b) => { if ((a && !b) || (!a && b)) return 1; return 2; }, (a, b) => (is(truth(a)) === is(truth(b)) ? 2 : 1)],
  "in a value": [(a, b) => { const c = !(a || !b); return c ? 1 : 2; }, (a, b) => (is(truth(a)) ? 2 : is(truth(b)) ? 1 : 2)],
  "the value itself": [(a, b) => a || b, (a, b) => (is(truth(a)) ? a : b)],
  "the value itself, and": [(a, b) => a && b, (a, b) => (is(truth(a)) ? b : a)],
  "a result that is kept and asked": [(a, b) => { let c; if ((c = a) && b) return c; return b; }, (a, b) => (is(truth(a)) ? (is(truth(b)) ? a : b) : b)],
  "a question, then a value": [(a, b) => a === 1 || b, (a, b) => (a === 1 ? true : b)],
  "a question, then a value, and": [(a, b) => a !== "a" && b, (a, b) => (a !== "a" ? b : false)],
  "turned, then a value": [(a, b) => !a || b, (a, b) => (is(truth(a)) ? b : true)],
  "a chain of questions": [(a, b) => a === 1 || typeof a === "string" || a === b || b == null, (a, b) => (a === 1 ? true : typeof a === "string" ? true : a === b ? true : b == null)],
  "chains in a chain": [(a, b) => (a === b && a !== 1) || (typeof b === "object" && !a) || b === "a", (a, b) => ((a === b ? a !== 1 : false) ? true : (typeof b === "object" ? !a : false) ? true : b === "a")],
  "kinds, then a question": [(a, b) => a instanceof Array || (b instanceof Object && a !== b), (a, b) => (a instanceof Array ? true : b instanceof Object ? a !== b : false)],
  "a chain that is kept and asked": [(a, b) => { const one = a === 1 || b === 1, other = one && a !== b; return one ? (other ? 1 : 2) : other; }, (a, b) => ((a === 1 ? true : b === 1) ? (a !== b ? 1 : 2) : false)],
  "with ??": [(a, b) => { if ((a ?? b) || !b) return 1; return 2; }, (a, b) => (is(truth(a === null || a === undefined ? b : a)) ? 1 : is(truth(b)) ? 2 : 1)],
};
for (const name in pairs)
  for (const a of values) for (const b of values) check(`${name} ${String(a)} ${String(b)}`, often(pairs[name][0], a, b), pairs[name][1](a, b));

check("a constant turned around", often(() => [!0, !1, !!1, !null, !undefined, !!undefined, !-1, !""].join()), "true,false,true,true,true,false,false,true");
check("a big one", often(() => [!0n, !1n].join()), "true,false");
check("a loop with or", often(n => { let turns = 0; while (n > 3 || (n && turns < 2)) { n--; turns++; } return n + "," + turns; }, 9), "3,6");
check("a loop asked at its end", often(n => { let turns = 0; do { turns++; n--; } while ((n && turns < 5) || n > 6); return turns; }, 12), 6);
check("a loop that goes on", often(() => { let sum = 0; for (let i = 0; i < 9; i++) { if (!(i & 1) || i === 5) continue; sum += i; } return sum; }), 11);
check("a value that is written and dropped", often(list => { let last; for (const x of list) { let y = x; last = y; } return last.id; }, [{ id: 1 }, { id: 2 }]), 2);
check("written before its birth", often(() => outcome(() => { late = 1; let late; return late; })), "ReferenceError");

const asks = (key, object) => { if (key in object) return "yes"; return "no"; };
const lacks = (key, object) => { while (!(key in object)) return "no"; return "yes"; };
const symbol = Symbol("key"), child = Object.create({ above: 1, [symbol]: 1 });
child.own = undefined;
for (const [key, expected] of [["own", "yes"], ["above", "yes"], ["none", "no"], [symbol, "yes"], [0, "no"], ["toString", "yes"]]) {
  check(`in ${String(key)}`, often(asks, key, child), expected);
  check(`not in ${String(key)}`, often(lacks, key, child), expected);
}
check("in, a number", often(asks, 1, [1, 2]) + often(asks, 2, [1, 2]) + often(asks, "1", [1, 2]), "yesnoyes");
check("in something else", often(() => outcome(() => asks("a", 5))), "TypeError");
check("in with a trap", often(() => asks("a", new Proxy({}, { has: () => churn() === 40 }))) + often(() => asks("a", new Proxy({}, { has: () => false }))), "yesno");
check("in with a trap that throws", often(() => outcome(() => asks("a", new Proxy({}, { has() { throw new RangeError(); } })))), "RangeError");
check("in with values that die", often(i => (("k" + i) in { k1: churn() } ? 1 : 2), 1), 1);
const grows = {};
check("in, before", often(asks, "later", grows), "no");
grows.later = 1;
check("in, after", often(asks, "later", grows), "yes");
Object.prototype.everywhere = 1;
check("in, a prototype that got it", often(asks, "everywhere", grows), "yes");
delete Object.prototype.everywhere;
check("in, a prototype that lost it", often(asks, "everywhere", grows), "no");

class A {} class B extends A {}
const kind = (value, type) => { if (value instanceof type) return "yes"; return "no"; };
const other = (value, type) => { if (!(value instanceof type)) return "yes"; return "no"; };
check("instanceof", [new A(), new B(), {}, null, 5, "a"].map(value => often(kind, value, A) + often(other, value, A)).join(), "yesno,yesno,noyes,noyes,noyes,noyes");
check("instanceof something else", often(() => outcome(() => kind({}, {}))), "TypeError");
check("instanceof, a test of its own", often(() => kind(5, { [Symbol.hasInstance]: value => churn() && value === 5 })), "yes");
check("instanceof, a test that throws", often(() => outcome(() => kind(5, { [Symbol.hasInstance]() { throw new RangeError(); } }))), "RangeError");
check("instanceof, a proxy", often(kind, new Proxy(new B(), {}), A), "yes");
check("instanceof, values that die", often(() => (new B() instanceof class extends A {} ? 1 : 2)), 2);

const each = list => { let seen = ""; for (const x of list) { if (x === 3) continue; if (x === 6) break; seen += x; } return seen; };
check("for of", often(each, [1, 2, 3, 4]) + "," + often(each, []) + "," + often(each, [5, 6, 7]), "124,,5");
check("for of a set", often(() => each(new Set([1, 3, 4, 6, 1]))), "14");
check("for of a generator", often(() => each((function* () { yield 1; yield 3; yield 4; })())), "14");
check("for of a list that grows", often(() => { const list = [1]; for (const x of list) if (x < 5) list.push(x + 1); return list.join(""); }), "12345");
check("for of a list that shrinks", often(() => { const list = [1, 2, 3, 4], seen = []; for (const x of list) { seen.push(x); list.pop(); } return seen.join(""); }), "12");
check("for of with holes", often(() => { let n = 0; for (const x of [, 1, ,]) if (x === undefined) n++; return n; }), 2);
let closed = 0;
const closes = { [Symbol.iterator]: () => ({ next: () => ({ done: false, value: 6 }), return() { closed++; return {}; } }) };
check("for of that ends early", often(each, closes) + closed, "60");
check("for of that throws", often(() => outcome(() => each({ [Symbol.iterator]: () => ({ next() { throw new RangeError(); } }) }))), "RangeError");
check("for of nothing", often(() => outcome(() => each(5))), "TypeError");

const bits = {
  "a bit": [a => { if (a & 4) return 1; return 2; }, a => ((a & 4) === 0 ? 2 : 1)],
  "no bit": [a => { if (!(a & 4)) return 1; return 2; }, a => ((a & 4) === 0 ? 1 : 2)],
  "bits of two": [(a, b) => { if (a & 4 && b & 3) return 1; return 2; }, (a, b) => ((a & 4) === 0 ? 2 : (b & 3) === 0 ? 2 : 1)],
  "a bit of one of two": [(a, b) => { if (a & 4 || !(b & 3)) return 1; return 2; }, (a, b) => ((a & 4) === 0 ? ((b & 3) === 0 ? 1 : 2) : 1)],
  "no bit, then a value": [(a, b) => !(a & 4) || b, (a, b) => ((a & 4) === 0 ? true : b)],
  "a bit itself": [(a, b) => a & 4 || b, (a, b) => ((a & 4) === 0 ? b : 4)],
  "the highest bit": [a => (a & -2147483648 ? 1 : 2), a => ((a & -2147483648) === 0 ? 2 : 1)],
};
const numbers = [...values, 4, 7, 8, -4, 4.9, 2 ** 32 + 4, 2 ** 31, "4", "0x7", [4], new Date(4), { valueOf: () => 4 }, { valueOf: () => "x" }, { valueOf: () => 4n }];
for (const name in bits)
  for (const a of numbers) for (const b of [0, 4, 5, "3", null, 1n]) check(`${name} ${String(a)} ${String(b)}`, outcome(() => often(bits[name][0], a, b)), outcome(() => bits[name][1](a, b)));
check("a bit of an object that dies", often(() => ({ valueOf: churn } & 8 ? 1 : 2)), 1);
check("a bit of a text that dies", often(i => (("1" + i) & 8 ? 1 : 2), 0), 1);
check("a bit, while others wait", often((a, b) => [a, { id: b }.id, b & 4 ? "yes" : "no", a].join(), 1, 6), "1,6,yes,1");
check("a bit that throws, while others wait", often(() => outcome(() => [{}, "a" + churn(), { valueOf() { throw new RangeError(); } } & 4 ? 1 : 2])), "RangeError");
check("a loop that ends with a bit", often(n => { let turns = 0; do { turns++; n--; } while (n & 3); return turns; }, 7), 3);
const asksBit = Function("return a => { if (a & 4) return 1; return 2; }")(), stacks = new Set();
for (let i = 0; i < 60; i++) try { asksBit(1n); } catch (error) { stacks.add(error.stack); }
check("a bit that throws, its place in the interpreter and in machine code", stacks.size + typeof [...stacks][0], "1string");
const whole = {
  "one of three": [x => x === 4 || x === 5 || x === 6, x => [4, 5, 6].includes(x)],
  "none of three": [x => x !== 4 && x !== 5 && x !== 6, x => ![4, 5, 6].includes(x)],
  "one of three, asked": [x => { if (x === 4 || x === 5 || x === 6) return true; return false; }, x => [4, 5, 6].includes(x)],
  "none of three, asked": [x => { if (x !== 4 && x !== 5 && x !== 6) return true; return false; }, x => ![4, 5, 6].includes(x)],
  "nothing or one": [x => x === 0 || x === 1, x => [0, 1].includes(x)],
  "of a list": [x => [x][0] === 5 || [x][0] === 6 || !([x][0] !== 0), x => [0, 5, 6].includes(x)],
  "of a text that dies": [x => `${typeof x}${[x].length}` === 5 || typeof x === 5, () => false],
};
const doubles = new Float64Array([5, 0, -0, 1, 7, 5.5]);
for (const name in whole)
  for (const x of [...numbers, ...doubles, Math.sqrt(36), 5, 6, Infinity, "5", 5n, 2n ** 70n, [5], new Number(5), "k".repeat(40) + "5"]) check(`${name} ${typeof x} ${String(x)}`, often(whole[name][0], x), whole[name][1](x));
const many = Function("x", "y", `const all = []; ${Array.from({ length: 50 }, (_, i) => `all.push(x === ${i} || y, x !== ${i} && y);`).join(" ")} return all.join();`);
const manyOf = (x, y) => Array.from({ length: 50 }, (_, i) => (x === i ? [true, false] : [y, y])).join();
for (const x of [0, 7, 49, 50, "7"]) check(`more ends than there is room for, ${typeof x} ${x}`, often(many, x, 5), manyOf(x, 5));
console.log(wrong.length ? wrong.join("\n") : "every condition is right");
