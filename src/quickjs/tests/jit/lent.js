/** Captured variables whose value is only looked at, and everything that can take the value away meanwhile. Prints what is wrong, or that nothing is. They are declared with `var`, because a `let` could be unborn and is never lent. jit.c runs it in the engine alone, under a sanitizer. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const churn = () => { const all = []; for (let i = 0; i < 50; i++) all.push({ id: -1, a: i, b: i }); return all; };
const turns = 60;
var held = null, key = null, number = 0;
const drop = () => { held = null; churn(); };
/** Makes a new value for the variable at each turn, and looks at it once. */
const rounds = (name, make, look, expected) => { for (let i = 0; i < turns; i++) { make(i); check(name, look(i), expected(i)); } };
const same = i => i, yes = () => true;

rounds("a getter called length", i => { held = { get length() { drop(); return this.id; }, id: i }; }, () => held.length, same);
rounds("a getter", i => { held = { get name() { drop(); return this.id; }, id: i }; }, () => held.name, same);
rounds("a getter above", i => { held = Object.create({ get name() { drop(); return this.id; } }); held.id = i; }, () => held.name, same);
rounds("a getter below", i => { held = { a: { get b() { drop(); return this.id; }, id: i } }; }, () => held.a.b, same);
rounds("a getter whose name is a number", i => { held = { get 5() { drop(); return this.id; }, id: i }; }, () => held[5], same);
const byKey = k => held[k];
rounds("a getter in brackets", i => { held = { get name() { drop(); return this.id; }, id: i }; }, () => byKey("name"), same);
const taking = name => ({ toString() { drop(); return name; } });
rounds("a key that takes the object away", i => { held = { id: i, more: "m" + i }; }, () => byKey(taking("id")), same);
rounds("a key that takes away a list", i => { held = [i, "e" + i, {}]; }, () => byKey(taking("1")), i => "e" + i);
rounds("a key that takes away what in asks", i => { held = { id: i }; }, () => ({ toString() { drop(); return "id"; } }) in held, yes);
rounds("an element", i => { held = [i]; }, () => held[0], same);
rounds("a proxy", i => { held = new Proxy({ id: i }, { get(target) { drop(); return target.id; } }); }, () => held.name, same);
rounds("in with a trap", i => { held = new Proxy({ id: i }, { has(target) { drop(); return target.id === i; } }); }, () => "a" in held, yes);
rounds("in with a trap, a jump", i => { held = new Proxy({ id: i }, { has(target) { drop(); return target.id === i; } }); }, () => { if ("a" in held) return true; return false; }, yes);
rounds("instanceof", i => { held = { [Symbol.hasInstance](value) { drop(); return value.id === this.id; }, id: i }; }, i => ({ id: i }) instanceof held, yes);
rounds("a method", i => { held = { id: i, me() { drop(); return this.id; } }; }, () => held.me(), same);
rounds("a call", i => { held = () => { drop(); return i; }; }, () => held(), same);

const flags = Object.getOwnPropertyDescriptor(RegExp.prototype, "flags").get;
const flagged = () => { held = Object.defineProperties({}, { hasIndices: { get() { drop(); return false; } }, global: { value: true }, ignoreCase: { value: true }, marks: { get: flags }, length: { get: flags } }); };
rounds("a getter of the engine", flagged, () => held.marks, () => "gi");
rounds("a getter of the engine called length", flagged, () => held.length, () => "gi");

const makeKey = i => { key = { toString() { key = null; churn(); return "k" + i; } }; };
rounds("a key", makeKey, i => ({ ["k" + i]: i })[key], same);
rounds("a key of in", makeKey, i => key in { ["k" + i]: i }, yes);
rounds("a key that is a text", i => { key = "k" + i; }, i => ({ ["k" + i]: i })[key], same);
rounds("a key that is a text, in", i => { key = "k" + i; }, i => key in { ["k" + i]: i }, yes);
const makeNumber = i => { key = { valueOf() { key = null; churn(); return i; } }; };
rounds("less", makeNumber, i => key < i + 1, yes);
rounds("more or equal", makeNumber, i => i >= key, yes);
rounds("equal", makeNumber, i => key == i, yes);
rounds("a sum", makeNumber, i => key + 1, i => i + 1);
rounds("not equal", makeNumber, i => { if (key != i) return false; return true; }, yes);

rounds("written in between", i => { key = "k" + i; }, i => key in (key = "other", { ["k" + i]: i }), yes);
rounds("written by a call in between", i => { held = { id: i }; }, i => { const me = held; return held === (drop(), me); }, yes);
rounds("written by a getter in between", i => { held = { id: i }; }, i => { const me = held; return held === { get next() { drop(); return me; } }.next; }, yes);
var other = { get next() { const me = held; drop(); return me; }, get 5() { return this.next; } };
rounds("written by a getter that was there before", i => { held = { id: i }; }, () => held === other.next, yes);
rounds("written by a getter that was there before, whose name is a number", i => { held = { id: i }; }, () => held === other[5], yes);
Object.defineProperty(globalThis, "throughGlobal", { configurable: true, get() { const me = held; drop(); return me; } });
rounds("written by a global getter in between", i => { held = { id: i }; }, () => held === throughGlobal, yes);
rounds("written by itself", i => { held = { id: i }; }, i => { const me = held; return held === (held = me, me); }, yes);
rounds("counted up in between", i => { number = i; }, i => number + (number++, number) - number, i => i);
rounds("compared with itself", i => { held = { id: i }; }, () => held === held && !(held !== held), yes);
rounds("asked for its kind", i => { held = i & 1 ? { id: i } : "text" + i; }, i => typeof held === (i & 1 ? "object" : "string"), yes);
rounds("asked for its truth", i => { held = i & 1 ? {} : ""; }, i => (held ? 1 : 0), i => i & 1);
rounds("asked for nothing", i => { held = i & 1 ? null : {}; }, i => (held == null ? 1 : 0), i => i & 1);
rounds("thrown before it is used", i => { held = { id: i }; }, i => { try { return held === nothingHere; } catch (error) { churn(); return held.id; } }, same);
rounds("thrown by what is lent", i => { held = undefined; }, () => { try { return held.id; } catch (error) { return error.name; } }, () => "TypeError");
rounds("before its birth", () => {}, () => { try { const look = () => late in {}; const seen = look(); let late = "a"; return seen; } catch (error) { return error.name; } }, () => "ReferenceError");

{
  const wait = async i => { var mine = { id: i }; const look = async () => mine === (await (mine = null, churn(), Promise.resolve(1)), mine); const seen = await look(); return seen; };
  function* parts(i) { var mine = { id: i }; const look = function* () { return mine === (yield i, mine); }; return yield* look(); }
  for (let i = 0; i < turns; i++) { const steps = parts(i); check("a generator", steps.next().value, i); check("a generator that goes on", steps.next().value, true); }
  const all = Array.from({ length: turns }, (_, i) => wait(i));
  Promise.all(all).then(seen => {
    check("await", seen.every(value => value === false), true);
    console.log(wrong.length ? wrong.join("\n") : "nobody takes what is lent");
  });
}
