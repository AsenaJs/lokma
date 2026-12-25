"use strict";
/** `map` and `reduce` with a function that is written into the call, at places that run often: the loop then stands in the listing of the caller and the function inside of it. Whatever could notice that says the same here as in the interpreter and in the stock Bun. */
const out = [];
const say = (...a) => out.push(a.map(String).join(" "));
const TIMES = 60;
const often = (name, f) => { const seen = new Set(); for (let i = 0; i < TIMES; i++) { let r; try { r = f(i % 3); } catch (e) { r = `${e.name}: ${e.message}`; } seen.add(typeof r === "string" ? r : JSON.stringify(r)); } say(name, [...seen].join(" / ")); };
const add = (a, b) => a + b;
let outside = 5;

often("values", k => [1, 2, 3].map(x => x * 2 + k));
often("position and list", () => [5, 6].map((x, i, all) => x + i + all.length));
often("no argument", () => [1, 2].map(() => "n"));
often("more arguments than there are", () => [1].map((a, b, c, d, e) => [typeof d, typeof e].join()));
often("sum", k => [1, 2, 3].reduce((a, x) => a + x, k));
often("sum of texts", () => ["a", "b", "c"].reduce((a, x, i, all) => a + x + i + all.length, ""));
often("into an object", () => ["a", "b"].reduce((o, x) => { o[x] = x + x; return o; }, {}));
often("into a list", () => [3, 4].reduce((l, x) => { l.push(x); return l; }, []));
often("reduce with few arguments", () => [1, 2].reduce(() => 7, 0) + [1, 2].reduce(a => a + 1, 0));
often("nothing in it", () => [[].map(x => x.y.z), [].reduce((a, x) => x.y.z, "first")]);
often("a call in a callback that never runs", () => [[].map(x => add(x, 1)), [].reduce((a, x) => add(a, x), 2)]);
often("a call inside", k => [1, 2].map(x => add(x, k)));
often("returned at once", function (k) { return [1, 2].map(x => x + k); });

often("captured variables and arguments", function (k) { let a = k + 1, b = { v: 2 }; const c = "c"; return [1, 2].map(x => x + a + b.v + c + k + outside); });
often("a captured variable that changes", () => { let n = 0; const l = [1, 2, 3].map(x => { const was = n; return was + x; }); n = 4; return [l, [1].map(x => x + n)]; });
often("the callback writes one", () => { let n = 0; [1, 2, 3].map(x => { n += x; }); return n; });
often("another function has it too", () => { let n = 1; const up = () => ++n; return [1, 2, 3].map(x => { up(); return x * n; }); });
often("before it has a value", () => { const f = () => [1].map(x => x + late); let r; try { r = f(); } catch (e) { r = e.name; } let late = 1; return r + f(); });
often("this", function () { return function () { return [1, 2].map(x => x + this.v); }.call({ v: 7 }); });
often("no this", () => [1].map(function () { return this === undefined; }));
often("var without a value in each turn", () => [1, 2, 3].map(x => { var seen; const was = seen; seen = x; return String(was); }));
often("own let in each turn", () => [1, 2].map(x => { let s = ""; for (let i = 0; i < x; i++) { const t = i; s += t; } return s; }));
often("arguments written", () => [1, 2].map((x, i) => { x += 10; i = x; return x + i; }));
often("a loop in a loop", () => [[1, 2], [3]].map(l => l.map(x => x + 1)));
often("a loop in a loop, with what is around it", k => [[1, 2], [3]].map((l, i) => l.reduce((a, x) => a + x + i + k, 0)));

often("it throws", k => { let got = "none"; try { [1, 2, 3].map(x => { if (x === 2) throw new RangeError("at " + x + k); return x; }); } catch (e) { got = e.message; } return got; });
often("it throws in reduce", () => { try { return [1, 2].reduce((a, x) => a.b.c, {}); } catch (e) { return e.name; } });
often("finally", () => { const l = []; try { [1].map(x => { l.push(x); null.x; }); } catch { l.push("c"); } finally { l.push("f"); } return l; });
often("leaves by return from around it", k => { for (const l of [[1, 2]]) { const m = l.map(x => x + k); if (m.length) return m; } });

often("grows", () => { const l = [1, 2]; const r = l.map(x => { if (l.length < 6) l.push(x + 10); return x; }); return [r, l]; });
often("shrinks", () => { const l = [1, 2, 3, 4]; const r = l.map(x => { l.length = 2; return x; }); return [r.length, 2 in r, r]; });
often("is emptied", () => { const l = [1, 2, 3]; return l.reduce((a, x) => { l.length = 0; return a + x; }, 0); });
often("a hole", () => { const l = [1, , 3]; const r = l.map(x => x * 2); return [1 in r, r.length, l.reduce((a, x) => a + x, 0)]; });
often("a hole that the prototype fills", () => { Array.prototype[1] = "p"; try { return [1, , 3].map(x => x + "!"); } finally { delete Array.prototype[1]; } });
often("an element goes away", () => { const l = [1, 2, 3]; const r = l.map((x, i) => { delete l[i + 1]; return x; }); return [r.length, 1 in r, 2 in r]; });
often("a getter for an element", () => { const l = [1, 2, 3]; return l.map((x, i) => { if (!i) Object.defineProperty(l, 2, { get: () => "got", configurable: true }); return x; }); });
often("another prototype on the way", () => { const l = [1, 2]; return l.map(x => { Object.setPrototypeOf(l, null); return x; }); });
often("frozen on the way", () => { const l = [1, 2]; return l.map(x => { Object.freeze(l); return x; }); });
often("a last value that nobody can see", () => { const l = [{ v: 1 }, { v: 2 }]; return l.map(o => { l[0] = null; return o.v; }); });

often("another map", () => { const l = [1, 2]; l.map = f => "own " + f(3); return l.map(x => x + 1); });
often("replaced for all", () => { const was = Array.prototype.map; const l = [1, 2]; let r; Array.prototype.map = function (f) { return ["theirs", f(5)]; }; try { r = l.map(x => x + 1); } finally { Array.prototype.map = was; } return [r, l.map(x => x + 1)]; });
often("replaced on the way", () => { const was = Array.prototype.map; try { return [1, 2].map(x => { Array.prototype.map = null; return x; }); } finally { Array.prototype.map = was; } });
often("an object that has a map", () => ({ map: f => f(1) + "!" }).map(x => x + 1));
often("no map at all", () => { try { return ({}).map(x => x); } catch (e) { return e.name; } });
often("nothing", () => { try { return undefined?.map(x => x) ?? "none"; } catch (e) { return e.name; } });
often("a typed list", () => Array.from(new Uint8Array([1, 2]).map(x => x * 200)));
often("a list of another class", () => { class L extends Array { } const r = L.from([1, 2]).map(x => x + 1); return [r instanceof L, r.length, r[1]]; });
often("a species of its own", () => { const l = [1, 2]; let asked = 0; l.constructor = { get [Symbol.species]() { asked++; return function (n) { this.length = n; this.own = true; }; } }; const r = l.map(x => x * 3); return [asked, r.own, r[0], r[1], r.length]; });
often("a species that throws", () => { const l = [1]; l.constructor = { get [Symbol.species]() { throw new Error("species"); } }; return l.map(x => x); });
const closing = how => { let made; const shut = () => { how(made); }; const l = [1, 2, 3]; l.constructor = { [Symbol.species]: function (n) { return made = new Array(n); } }; try { l.map(x => { if (x === 2) shut(); return x; }); return `went on ${made}`; } catch (e) { return `${e.name} ${made.length} ${0 in made} ${1 in made}`; } };
often("the answer takes nothing more on the way", () => closing(Object.preventExtensions));
often("the answer is frozen on the way", () => closing(Object.freeze));
often("the answer is written on the way", () => closing(made => { made[1] = "early"; made[2] = "too"; }));
often("the answer gets shorter on the way", () => closing(made => { made.length = 0; }));
often("the answer gets a hole on the way", () => closing(made => { delete made[0]; }));
often("into an object that is new each time", () => [{ v: 1 }, { v: 2 }, { v: 3 }].reduce((o, x) => ({ before: o, x }), {}).before.x.v);
often("a list behind a proxy", () => new Proxy([1, 2], {}).map(x => x + 1));
often("changing kinds at one place", k => [[1, 2], { map: f => f("o") }, new Uint8Array([7])][k].map(x => x + 1).toString());

function names() { return new Error("e").stack.split("\n").slice(1, 5).map(l => l.trim().replace(/ \(.*| at .*\)/, "").replace(/^at /, "").replace(/@.*/, "")); }
function outer() { let got; [1].map(function inner() { got = names(); }); return got; }
often("the names of who runs", () => outer().slice(0, 4).join(" < "));
const fail = x => { throw new Error("at " + x); }, who = e => e.stack.split("\n").filter(l => /\b(fail|inner|round)\b/.test(l)).slice(0, 3).map(l => /\b(fail|inner|round)\b/.exec(l)[0]).join(" < ");
often("the name of a callback that something fails in", function round() { try { return [1].map(function inner(x) { const r = fail(x); return r; }); } catch (e) { return who(e); } });
often("the same in reduce", function round() { try { return [1, 2].reduce(function inner(a, x) { const r = fail(x); return r; }, 0); } catch (e) { return who(e); } });
often("a variable of the function around it before its value", k => { let first = 1; try { return [1].map(x => x + first + late); } catch (e) { return `${e.name} ${/late|first/.exec(e.message)}`; } let late = 2; });
often("an arrow without a name", () => { let depth = 0; [1].map(x => { depth = new Error("e").stack.split("\n").length; }); return depth > 2; });
const kept = [];
often("a constructor around one that throws", () => { class A { constructor() { [1].map(x => { null.x; }); } } try { new A(); } catch (e) { kept.push(e); return e.name; } });
often("a constructor around reduce that throws", () => { class A { constructor() { this.v = [1, 2].reduce((a, x) => a[x].y, {}); } } try { new A(); } catch (e) { kept.push(e); return e.name; } });
often("the errors are still whole", () => kept.slice(-2).every(e => e.stack.split("\n").length > 1));
often("too deep", () => { const f = n => [n].map(x => f(x + 1))[0]; try { f(0); return "no end"; } catch (e) { return e.name; } });
often("the function around it again", k => { const f = n => n ? [n, n].map(x => f(x - 1)).join("") : "."; return f(k + 1); });

async function later(l) { const a = l.map(x => x + 1); await null; const b = a.map(x => x + a.length); await 1; return b.reduce((s, x) => s + x, "s"); }
function* steps(l) { yield l.map(x => x + 1); yield l.reduce((s, x) => s + x, 0); }
often("in a generator", () => [...steps([1, 2])]);
const waits = []; for (let i = 0; i < TIMES; i++) waits.push(later([i % 3, 1]));

const registry = []; { const big = []; for (let i = 0; i < 300; i++) big.push({ i }); often("many", () => big.map(o => ({ n: o.i })).reduce((s, o) => s + o.n, 0)); registry.push(big.length); }
Promise.all(waits).then(all => { say("in an async function", [...new Set(all)].join(" / ")); console.log(out.join("\n")); });
