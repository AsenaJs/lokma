/** Variables that are written for the first time, on every way that can lead there. Prints what is wrong, or that nothing is. leaks.js counts what is left behind. jit.c runs it in the engine alone. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, ...rest) => { let last; for (let i = 0; i < 60; i++) last = work(...rest); return last; };
const make = id => ({ id, next: { id: id + 1 }, get own() { return { id }; }, get bad() { throw new RangeError(String(id)); }, list: [id] });

check("a result", often(o => { const n = o.next; return n.id; }, make(1)), 2);
check("a result of a getter", often(o => { const n = o.own; return n.id; }, make(1)), 1);
check("a result of a result", often(o => { let n = o; n = n.next; return n.id; }, make(1)), 2);
check("the same name on both sides", often(o => { var n; n = n || o; n = n.next; return n.id; }, make(3)), 4);
check("a parameter", often(o => { o = o.next; return o.id; }, make(1)), 2);
check("a constant", often(() => { let a = 5, b = "x", c = null, d; a = { a }; b = { b }; c = [c]; d = a; return a.a + b.b + c.length + d.a; }), "5x15");
check("in a loop", often(o => { let sum = 0; for (let i = 0; i < 5; i++) { let n = o.own; const m = n; sum += m.id; } return sum; }, make(2)), 10);
check("in a loop, only sometimes", often(o => { let last, sum = 0; for (let i = 0; i < 6; i++) { let n; if (i & 1) n = o.own; if (n) last = n; sum += last ? last.id : 100; } return sum; }, make(2)), 110);
check("one of two ways", often(o => [0, 1].map(way => { let n; if (way) n = o.next; else n = o; const m = n; n = m.id; return n; }).join(), make(1)), "1,2");
check("after a jump over it", often(o => [0, 1, 2].map(way => { let n; switch (way) { case 0: n = o.own; case 1: n = o.next; break; default: n = way; } return typeof n === "object" ? n.id : n; }).join(), make(1)), "2,2,2");
check("written by a sum first", often(o => { var n; n += "x"; n = o.own; return n.id; }, make(1)), 1);
check("counted first", often(o => { var n; n++; const was = n; n = o.own; return n.id + String(was); }, make(1)), "1NaN");
check("written before something is thrown", often(o => { var n; try { n = o.own; o.bad; } catch { n = o.next; } return n.id; }, make(1)), 2);
check("written in finally after a throw", often(o => { var n; try { try { n = o.own; o.bad; } finally { n = o.next; } } catch {} return n.id; }, make(1)), 2);
check("a label", often(o => { let n; out: { if (o.id) break out; n = 1; } n = o.own; return n.id; }, make(4)), 4);
check("an exception in the result", often(o => { let n = 7; try { let m = o.bad; n = m; } catch (error) { n = error.message; } return n; }, make(8)), "8");
check("an exception, then the same variable", often(o => { let n; try { n = o.own; n = o.bad; } catch { n = n.id; } return n; }, make(8)), 8);
check("finally", often(o => { let n, m; try { m = o.next; return m.id; } finally { n = o.own; m = n; } }, make(1)), 2);
check("finally, twice around", often(o => { let r = ""; for (let i = 0; i < 3; i++) { let n; try { if (i === 1) continue; n = o.own; r += n.id; } finally { let m = n; r += m ? "f" : "u"; } } return r; }, make(1)), "1fu1f");
check("var in a loop", often(o => { for (var i = 0; i < 4; i++) { var n = o.own; } return n.id + i; }, make(1)), 5);
check("a captured one", often(o => { let n; const set = () => { n = o.own; }; set(); n = o.next; set(); return n.id; }, make(1)), 1);
check("parts of an object", often(({ next: { id }, list: [first] }) => { const both = { id, first }; return both.id + both.first; }, make(1)), 3);
check("numbers", often((a, b) => { const c = a + b, d = c * 2, e = d - 1, f = e / 2, g = c === 3, h = a < b; return [c, d, e, f, g, h].join(); }, 1, 2), "3,6,5,2.5,true,true");
check("texts", often((a, b) => { const c = a + b, d = c.length, e = c; return e + d; }, "ab", "cd"), "abcd4");
check("beside an import", often(o => [1, 0].map(way => { var n; const got = way ? (n = o.own, 1) : import("node:os"); n = o.next; if (!way) got.catch(() => {}); return n.id; }).join(), make(1)), "2,2");
const above = { __proto__: {}, both(o) { return [1, 0].map(way => { var n; const got = way ? (n = o.own, 1) : super.x = 2; n = o.next; return n.id + got; }).join(); } };
check("beside a write to super", often(o => above.both(o), make(1)), "3,4");
check("not born beside an import", often(() => [1, 0].map(way => { try { const got = way ? 1 : (n, import("node:os")); return n; } catch (error) { return error.name; } let n = 1; }).join()), "ReferenceError,ReferenceError");
check("many variables", often(new Function("o", `${Array.from({ length: 80 }, (_, i) => `let v${i} = o.own;`).join("")} v79 = v0; v0 = o.next; v79 = v63; v63 = v64; v64 = null; return v0.id + v63.id + v79.id;`), make(1)), 4);
check("a loop that is translated while it runs", (() => { let last, n = 0; for (let i = 0; i < 3000; i++) { let a = make(i); let b = a.next; last = b; n += b.id - i; } return n + last.id; })(), 6000);

function* steps(o) { let a = o.own; const got = yield a.id; let b = got; a = b; const more = yield a.id; let c = more ?? a; b = c; return b.id; }
check("a generator", often(() => { const it = steps(make(1)); return [it.next().value, it.next({ id: 5 }).value, it.next().value].join(); }), "1,5,5");
check("a generator that is left", often(() => { const it = steps(make(1)); it.next(); it.return(1); return it.next().done; }), true);
const waits = async o => { let a = o.own; const b = await a; a = await o.next; let c; try { c = await Promise.reject(a); } catch (error) { c = error; } return a.id + b.id + c.id; };
(async () => {
  for (let i = 0; i < 60; i++) check("await", await waits(make(1)), 5);
  console.log(wrong.length ? wrong.join("\n") : "every variable holds its value");
})();
