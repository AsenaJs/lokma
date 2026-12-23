/** Which variable a closure sees after a jump, an error or a `return` has left a block of a loop. Prints what is wrong, or that nothing is. */
const wrong = [];
const show = list => list.map(f => { try { return f(); } catch (e) { return e.name; } }).join();
const check = (name, right, work, ...more) => { for (let round = 0; round < 3; round++) { const kept = []; work(f => kept.push(f), ...more); const got = show(kept); if (got !== right) { wrong.push(`${name}: ${got} instead of ${right}`); return; } } };
const drain = (made, how) => { for (const [word, value] of how) try { made[word](value); } catch {} };

check("for with let", "0,1,2", k => { for (let i = 0; i < 3; i++) k(() => i); });
check("continue", "0,1,2", k => { for (let i = 0; i < 3; i++) { k(() => i); if (i < 9) continue; k(0); } });
check("continue without a last expression", "0,1,2", k => { for (let i = 0; i < 3;) { const at = i; i++; k(() => at); if (i < 9) continue; } });
check("continue without a condition", "0,1,2", k => { for (let i = 0; ; i++) { if (i > 2) break; k(() => i); continue; } });
check("continue with only a body", "1,2,3", k => { for (let i = 0; ;) { i++; if (i > 3) return; k(() => i); if (i < 9) continue; } });
check("two variables", "0/9,1/8,2/7", k => { for (let i = 0, j = 9; i < 3; i++, j--) { k(() => `${i}/${j}`); continue; } });
check("a closure of the first expression", "0,0,1,2", k => { for (let i = 0, f = k(() => i); i < 3; i++) { k(() => i); continue; } });
check("closures of the condition and the last expression", "0,1,1,2,2", k => { for (let i = 0; k(() => i), i < 2; k(() => i), i++) continue; });
check("the body writes the counter", "1,3,5", k => { L: for (let i = 0; i < 6; i++) { k(() => i); i++; if (i < 9) continue L; } });
check("a closure writes the counter", "11,1,2", k => { for (let i = 0; i < 3; i++) { k(() => (i === 0 ? (i += 11) : i)); if (i < 9) continue; } });
check("a closure of one turn and its brother", "5,0,5,1", k => { for (let i = 0; i < 2; i++) { let v = 5; k(() => v); k(() => i); if (v) continue; v = 6; } });
check("continue with a label out of an inner loop", "0,1,2", k => { L: for (let i = 0; i < 3; i++) { k(() => i); for (let j = 0; j < 2; j++) if (j === 1) continue L; } });
check("both loops have closures", "0,10,11,1,10,11", k => { L: for (let i = 0; i < 2; i++) { k(() => i); for (let j = 0; j < 2; j++) { k(() => 10 + j); if (j === 1) continue L; } } });
check("out of three loops", "0/0/0,1/0/0", k => { L: for (let a = 0; a < 2; a++) for (const b of [0, 1]) for (let c = 0; c < 2; c++) { k(() => `${a}/${b}/${c}`); continue L; } });
check("out of a block with a variable", "0,11,22", k => { L: for (let i = 0; i < 3; i++) { { const c = i; k(() => c * 10 + i); if (i < 9) continue L; } } });
check("out of a switch", "0,1,2", k => { for (let i = 0; i < 3; i++) { k(() => i); switch (i) { default: continue; } } });
check("a variable of a switch", "0,1,2", k => { for (let i = 0; i < 3; i++) { switch (i) { default: let v = i; k(() => v); continue; } } });
check("out of try and finally", "0,0,1,1,2,2", k => { for (let i = 0; i < 3; i++) { k(() => i); try { continue; } finally { k(() => i); } } });
check("break", "0", k => { L: for (let i = 0; i < 3; i++) { k(() => i); for (;;) break L; } });
check("break out of a block", "0,1,2", k => { for (let i = 0; i < 3; i++) B: { const c = i; k(() => c); break B; } });
check("for of", "a,b,c", k => { for (const v of "abc") { k(() => v); if (v) continue; } });
check("for of that takes apart", "3,7", k => { for (const [a, b] of [[1, 2], [3, 4]]) { k(() => a + b); continue; } });
check("for in", "x,y", k => { for (const v in { x: 1, y: 2 }) { k(() => v); if (v) continue; } });
check("for with var", "3,3,3", k => { for (var i = 0; i < 3; i++) { k(() => i); continue; } });
check("while", "0,1,2", k => { let n = 0; while (n < 3) { const c = n++; k(() => c); if (c < 9) continue; } });
check("do", "0,1,2", k => { let n = 0; do { const c = n++; k(() => c); if (c < 9) continue; } while (n < 3); });

check("an error that is caught", "0,0,1,1,2,2", k => { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); throw 1; } catch { k(() => i); } } });
check("an error of a function", "0,1,2", k => { const f = () => { throw 1; }; for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); f(); } catch {} } });
check("an error in for of", "a,b", k => { for (const v of "ab") { try { let c = v; k(() => c); null.x; } catch {} } });
check("an error out of an inner loop", "0/0,1/0", k => { for (let i = 0; i < 2; i++) { try { for (let j = 0; j < 2; j++) { k(() => `${i}/${j}`); throw 1; } } catch {} } });
check("an error out of nested blocks", "0/0,1/2", k => { for (let i = 0; i < 2; i++) { try { const a = i; { let b = i * 2; k(() => `${a}/${b}`); throw 1; } } catch {} } });
check("nested try", "0/0,1/1", k => { for (let i = 0; i < 2; i++) { try { const a = i; try { const b = i; k(() => `${a}/${b}`); throw 1; } finally { null.x; } } catch {} } });
check("the variable of catch", "0,1,2", k => { for (let i = 0; i < 3; i++) { try { try { throw i; } catch (e) { k(() => e); throw 1; } } catch {} } });
check("continue in a finally that an error enters", "0,1,2", k => { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); throw 1; } finally { continue; } } });
check("continue in a finally that a return enters", "0,1,2", k => { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); return; } finally { if (i < 9) continue; } } });
check("a return in catch, continue in finally", "0,1", k => { for (let i = 0; i < 2; i++) { try { throw i; } catch (e) { const c = e; k(() => c + e / 2 - e / 2); return; } finally { continue; } } });
check("a variable before its time", "ReferenceError,ReferenceError", k => { for (let i = 0; i < 2; i++) { try { k(() => c); throw 1; let c = i; } catch {} } });
check("a function of the block", "0,1,2", k => { for (let i = 0; i < 3; i++) { try { k(f); const c = i; function f() { return c; } throw 1; } catch {} } });
check("a class of the block", "0,1", k => { for (let i = 0; i < 2; i++) { try { class C { static v = i; static read() { return C.v; } } k(() => C.read()); throw 1; } catch {} } });
check("eval in the block", "0,1", k => { for (let i = 0; i < 2; i++) { try { const c = i; k(eval("() => c")); throw 1; } catch {} } });
check("a closure that writes after the error", "10,11,12", k => { for (let i = 0; i < 3; i++) { try { let c = i; k(() => (c += 10)); throw 1; } catch {} } });

check("a generator that sleeps", "0,1,2", k => { function* g() { for (let i = 0; i < 3; i++) { k(() => i); yield; if (i < 9) continue; } } for (const _ of g()); });
check("throw() into a generator", "0,1,2", k => { function* g() { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); yield; } catch {} } } drain(g(), [["next"], ["throw", 1], ["throw", 1], ["throw", 1]]); });
check("return() into a generator that goes on", "0,1,2", k => { function* g() { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); yield; } finally { if (i < 9) continue; } } } drain(g(), [["next"], ["return", 1], ["return", 1], ["return", 1]]); });
check("a closure that writes while the generator sleeps", "100,101", k => { function* g() { for (let i = 0; i < 2; i++) { try { let c = i; k(() => c); yield v => { c += v; }; throw 1; } catch {} } } const made = g(); made.next().value(100); made.next().value(100); });

(async () => {
  const later = async (name, right, work) => { const kept = []; await work(f => kept.push(f)); const got = show(kept); if (got !== right) wrong.push(`${name}: ${got} instead of ${right}`); };
  await later("an async function that sleeps", "0,1,2", async k => { for (let i = 0; i < 3; i++) { k(() => i); await i; if (i < 9) continue; } });
  await later("an await that fails", "0,1,2", async k => { for (let i = 0; i < 3; i++) { try { const c = i; k(() => c); await Promise.reject(1); } catch {} } });
  await later("for await", "0,1,2", async k => { for await (const v of [0, Promise.resolve(1), 2]) { k(() => v); if (v < 9) continue; } });
  await later("for await with an error", "0,1,2", async k => { for await (const v of [0, 1, 2]) { try { const c = v; k(() => c); await null; throw 1; } catch {} } });
  await later("an async generator", "0,1", async k => { async function* g() { for (let i = 0; i < 2; i++) { try { const c = i; k(() => c); yield c; } catch {} } } const made = g(); await made.next(); await made.throw(1); await made.throw(1); });
  console.log(wrong.length ? wrong.join("\n") : "nothing wrong in the loops");
})();
