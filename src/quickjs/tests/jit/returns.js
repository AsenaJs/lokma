/** `return` inside of `try` and of loops over iterators: what it leaves on the stack, what still catches, and what `finally` and `return()` do to the value. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone, where a sanitizer sees what is left behind. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, ...rest) => { let last; for (let i = 0; i < 60; i++) last = work(...rest); return last; };
const make = id => ({ id, get own() { return { id }; }, get bad() { throw new RangeError(String(id)); }, call() { return { id }; }, list: [{ id }, { id: id + 1 }] });
const log = [];
const logged = work => { log.length = 0; const value = work(); return [value, ...log].join(); };
const closes = (id, back = () => ({})) => ({ [Symbol.iterator]: () => ({ next: () => ({ done: false, value: { id } }), return() { log.push("closed"); return back(); } }) });

check("a parameter", often(o => { try { return o; } catch { return 0; } }, 7), 7);
check("a constant", often(() => { try { return 5; } catch { return 0; } }), 5);
check("a text", often(() => { try { return "text"; } catch { return 0; } }), "text");
check("nothing", often(() => { try { return; } catch { return 0; } }), undefined);
check("a property", often(o => { try { return o.own; } catch { return 0; } }, make(1)).id, 1);
check("a call", often(o => { try { return o.call(); } catch { return 0; } }, make(1)).id, 1);
check("a new object", often(o => { try { return { a: o, b: [o] }; } catch { return 0; } }, make(1)).b[0].id, 1);
check("one of two ways", often(o => [0, 1].map(way => { try { return way ? o.own : o.list[1]; } catch { return 0; } }).map(v => v.id).join(), make(1)), "2,1");
check("a captured one", often(o => { let kept = o.own; const f = () => { try { return kept; } catch { return 0; } }; const first = f(); kept = null; return first.id; }, make(3)), 3);
check("a captured one that finally writes", often(o => { let kept = o.own; const f = () => { try { return kept; } finally { kept = null; } }; return f().id + String(f()); }, make(3)), "3null");
check("a comparison", often((a, b) => { try { return a < b; } catch { return 0; } }, 1, 2), true);

check("the value throws", often(o => { try { return o.bad; } catch (error) { return error.message; } }, make(4)), "4");
check("the value throws below others", often(o => { try { return [o.own, o.bad]; } catch (error) { return error.message; } }, make(4)), "4");
check("a name before its time", often(() => { try { return early; } catch (error) { return error.name; } let early = 1; }), "ReferenceError");
check("the value throws in catch", often(o => { try { try { return o.bad; } catch { return o.bad; } } catch (error) { return "out" + error.message; } }, make(4)), "out4");
check("in, instanceof, length, an element", often(o => [0, 1, 2, 3].map(i => { try { switch (i) { case 0: return "id" in o.none; case 1: return o instanceof o; case 2: return o.none.length; default: return o.none[0]; } } catch (error) { return error.name; } }).join(), make(1)), "TypeError,TypeError,TypeError,TypeError");
check("a throw in finally after a return", often(o => { try { try { return o.own; } finally { throw new Error("later"); } } catch (error) { return error.message; } }, make(1)), "later");
check("the same with two handlers above", often(o => { try { try { try { return o.own; } finally { null.x; } } finally { log.length = 0; } } catch (error) { return error.name; } }, make(1)), "TypeError");

check("finally writes the variable", often(o => { let n = o.own; try { return n; } finally { n = null; } }, make(5)).id, 5);
check("finally writes the parameter", often(n => { try { return n; } finally { n = null; } }, 5), 5);
check("finally returns", often(o => { try { return o.own; } finally { return "finally"; } }, make(5)), "finally");
check("finally leaves the loop", often(o => { for (;;) { try { return o.own; } finally { break; } } return "behind"; }, make(5)), "behind");
check("finally goes on", often(o => { let n = 0; for (const i of [1, 2, 3]) { try { if (i < 3) return o.own; } finally { n += i; if (i < 3) continue; } } return n; }, make(5)), 6);
check("three of them", often(o => logged(() => { try { try { try { return o.own.id; } finally { log.push(1); } } finally { log.push(2); } } finally { log.push(3); } }), make(5)), "5,1,2,3");
check("return in finally of a return in finally", often(() => { try { return 1; } finally { try { return 2; } finally { log.length = 0; } } }), 2);
check("catch returns, finally runs", often(o => logged(() => { try { o.bad; } catch (error) { return error.message; } finally { log.push("f"); } }), make(6)), "6,f");

check("out of a list", often(o => { for (const v of o.list) return v; }, make(8)).id, 8);
check("out of a list, a constant", often(o => { for (const v of o.list) if (v.id === 9) return "found"; return 0; }, make(8)), "found");
check("out of two lists", often(o => { for (const v of o.list) for (const w of o.list) if (w.id > v.id) return [v, w]; }, make(8)).map(v => v.id).join(), "8,9");
check("out of an iterator", often(() => logged(() => { for (const v of closes(2)) return v.id; })), "2,closed");
check("out of two iterators", often(() => logged(() => { for (const v of closes(2)) for (const w of closes(3)) return v.id + w.id; })), "5,closed,closed");
check("return() throws", often(() => logged(() => { try { for (const v of closes(2, () => { throw new Error("no"); })) return v; } catch (error) { return error.message; } })), "no,closed");
check("return() throws inside of another loop", often(() => logged(() => { try { for (const v of closes(1)) for (const w of closes(2, () => { throw new Error("no"); })) return w; } catch (error) { return error.message; } })), "no,closed,closed");
check("return() gives no object", often(() => logged(() => { try { for (const v of closes(2, () => 1)) return v; } catch (error) { return error.name; } })), "TypeError,closed");
check("the value throws in a loop", often(o => logged(() => { try { for (const v of closes(2)) return o.bad; } catch (error) { return error.message; } }), make(3)), "3,closed");
check("try in a loop", often(() => logged(() => { for (const v of closes(2)) { try { return v.id; } finally { log.push("f"); } } })), "2,f,closed");
check("a loop in try", often(() => logged(() => { try { for (const v of closes(2)) return v.id; } finally { log.push("f"); } })), "2,closed,f");
check("a loop over names in try", often(o => { try { for (const k in o) { if (k === "own") return k + o[k].id; } } catch { return 0; } }, make(2)), "own2");
check("a switch in try", often(o => { try { switch (o.own.id) { case 2: return o.own; default: return 0; } } catch { return 0; } }, make(2)).id, 2);
check("all of them at once", often(o => logged(() => { for (const v of closes(1)) { try { for (const k in o) switch (k) { case "id": for (const w of o.list) return [v.id, w.id].join("-"); } } finally { log.push("f"); } } }), make(2)), "1-2,f,closed");
check("a pattern", often(() => logged(() => { const [a] = closes(4); try { return a.id; } catch { return 0; } })), "4,closed");

class Base { constructor(v) { try { return v; } catch { return {}; } } }
class Heir extends Base { constructor(v, own) { super(v); try { if (own) return own; } finally { this.seen = 1; } } }
check("a constructor", often(o => new Base(o).id, make(2)), 2);
check("a constructor that returns no object", often(() => new Base(1) instanceof Base), true);
check("a derived one", often(o => [new Heir(1).seen, new Heir(1, o).id].join(), make(2)), "1,2");
check("a method that sees super", often(o => { const sub = { __proto__: { v: o }, get() { try { return super.v; } catch { return 0; } } }; return sub.get().id; }, make(2)), 2);
check("more values than are kept by name", often(new Function("o", `const f = (...r) => r; try { return f(${Array.from({ length: 24 }, (_, i) => i & 1 ? "o" : i).join()}, (() => { try { return o.own; } finally { o.id; } })()); } catch { return 0; }`), make(2)).length, 25);
check("a loop that is translated while it runs", (() => { const o = make(1); for (let i = 0; ; i++) { try { if (i === 3000) return o.own.id + i; } finally { o.id = i; } } })(), 3001);

function* stops(o) { try { return [o.own, { a: yield 1 }, o.own]; } finally { log.push("f"); yield 2; } }
check("a generator that is ended between two values", often(o => logged(() => { const it = stops(o); return [it.next().value, it.return(9).value, it.next().value, it.next().done].join("-"); }), make(1)), "1-2-9-true,f");
function* inner() { try { yield 1; } finally { log.push("i"); } }
function* outer(o) { for (const v of inner()) { try { return [v, yield* inner()]; } finally { log.push("o"); } } }
check("a generator in a generator", often(o => logged(() => { const it = outer(o); it.next(); return it.return(7).value; }), make(1)), "7,i,o,i");

const asyncs = {
  async plain(o) { try { return o.own; } catch { return 0; } },
  async waits(o) { try { return await o.own; } catch { return 0; } },
  async rejected(o) { try { return await Promise.reject(o.own); } catch (error) { return error; } },
  async notCaught(o) { try { return Promise.reject(o.own); } catch { return 0; } },
  async writes(o) { let n = o.own; try { return n; } finally { n = await null; } },
  async overIterator(o) { for await (const v of [o.own, o.own]) { try { return v; } finally { await null; } } },
  async closed(o) { const it = { [Symbol.asyncIterator]: () => ({ next: async () => ({ done: false, value: o.own }), return: async () => { o.closed = true; return {}; } }) }; o.closed = false; for await (const v of it) return o.closed ? 0 : v; },
};
async function* parts(o) { try { return o.own; } finally { yield 1; } }
(async () => {
  for (let i = 0; i < 60; i++) {
    const o = make(i);
    for (const name in asyncs) check(name, (await asyncs[name](o).catch(error => error)).id, i);
    check("an async iterator is closed", o.closed, true);
    const it = parts(o);
    check("an async generator", [(await it.next()).value, (await it.next()).value.id].join(), "1," + i);
  }
  console.log(wrong.length ? wrong.join("\n") : "every return brings its value");
})();
