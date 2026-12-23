/** The order in which promises, `await`, ticks and reports come, with everything replaced that a script can replace, and programs that are
 *  stopped with jobs in their queue. The expected text is what the stock Bun prints. */
import { runInContext, createContext } from "node:vm";
import { createRequire } from "node:module";
const require = createRequire(import.meta.url);
const log = [];
const say = x => log.push(x);
process.on("unhandledRejection", (e, p) => { say("unhandled " + (e && e.message || e)); });
async function a(n) { say("a" + n); await null; say("a" + n + "'"); await Promise.resolve(n); say("a" + n + "''"); return Promise.resolve(n); }
const later = []; const p = new Promise(r => later.push(r));
p.then(() => say("p1")).then(() => say("p1b")); p.then(() => say("p2")); p.catch(() => say("never")); p.finally(() => say("p fin"));
(async () => { say("w0"); say("w " + await p); try { await Promise.reject(new Error("x")); } catch (e) { say("caught " + e.message); } })();
a(1).then(v => say("a1=" + v)); a(2).then(v => say("a2=" + v));
later[0]("P");
const q = Promise.withResolvers(); q.promise.then(() => say("bad"), e => say("rej " + e)); q.promise.catch(e => say("rej2 " + e)); q.reject("no");
class Sub extends Promise { static get [Symbol.species]() { say("species"); return Promise; } then(...x) { say("then"); return super.then(...x); } }
(async () => { say("sub " + await Sub.resolve(3)); })();
(async () => { say("thenable " + await { then(r) { say("t"); r(4); } }); })();
queueMicrotask(() => say("micro")); process.nextTick(() => say("tick"));
Promise.all([a(5), 1, p]).then(v => say("all " + v)); Promise.race([p, a(6)]).then(v => say("race " + v)); Promise.any([Promise.reject(1), p]).then(v => say("any " + v)); Promise.allSettled([p, Promise.reject(2)]).then(v => say("settled " + JSON.stringify(v)));
{ let h = () => {}; const z = Promise.withResolvers(); z.promise.then(() => say("z1"), h); z.promise.then(() => say("z2")); h = null; z.resolve(1); }
Promise.reject(new Error("lost")); (async () => { throw new Error("lost2"); })(); Promise.reject(new Error("d")).then(() => 1);
(async function* () { yield 1; yield Promise.resolve(2); })().next().then(v => say("gen " + v.value));
(async () => { for await (const x of [1, Promise.resolve(2)]) say("fa " + x); })();
const restored = Promise.withResolvers();
setTimeout(() => { const own = Promise.prototype.constructor; Promise.prototype.constructor = function Foo() {}; (async () => { say("ctor " + await Promise.resolve(1)); Promise.prototype.constructor = own; })();
  setTimeout(() => { const t = Promise.prototype.then; Promise.prototype.then = function (...x) { say("patched"); return t.apply(this, x); }; (async () => { say("pt " + await (async () => Promise.resolve(7))()); Promise.prototype.then = t; restored.resolve(); })(); }, 1); }, 1);
await restored.promise;
await (() => { const l = []; const P = Promise.reject(new Error("n1")); P.then(() => 1, null); P.then(null); 
  (async () => { const inner = Promise.reject(new Error("n2")); return inner; })();
  return (async () => { l.push(await (async () => { return new Promise(r => setTimeout(r, 1, "deep")); })()); l.push(await new Promise(r => r(Promise.resolve("in"))));
    try { await (async () => Promise.reject(new Error("n3")))(); } catch (e) { l.push(e.message, e.stack.split("\n").length); } 
    class S extends Promise {} ; l.push(await (async () => new S(r => r(1)))()); const o = Promise.resolve(5); o.constructor = 5; l.push(await (async () => o)().catch(e => e.message)); try { l.push(await o); } catch (e) { l.push(e.message); }
    const sp = Object.getOwnPropertyDescriptor(Promise, Symbol.species); Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { l.push("sp"); return Promise; } }); await (async () => Promise.resolve(1))(); Promise.resolve(1).then(() => 1); Object.defineProperty(Promise, Symbol.species, sp);
    const fz = Object.freeze(Promise.resolve(8)); l.push(await fz); const px = new Proxy(Promise.resolve(9), {}); try { l.push(await px); } catch (e) { l.push(e.constructor.name); }
    const vm = require("node:vm"); l.push(await vm.runInNewContext("Promise.resolve(10)"), await vm.runInNewContext("(async () => Promise.resolve(11))()"));
    say(l.join("|")); })(); })();
const context = createContext({}, { microtaskMode: "afterEvaluate" });
try { runInContext("(async () => { for (;;) await 0 })()", context, { timeout: 30 }); } catch (e) { say(e.code); }
runInContext("globalThis.seen = []; const steps = async n => { for (let i = 0; i < n; i++) seen.push(await i) }; steps(3); Promise.resolve('p').then(v => seen.push(v))", context);
say(runInContext("seen.join()", context));
const endless = URL.createObjectURL(new Blob(["const turn = async () => { for (;;) { await 0; await turn.self; } }; turn.self = Promise.resolve({}); for (let i = 0; i < 50; i++) turn(); new Promise(() => {}).then(() => {}); postMessage('runs');"]));
for (let i = 0; i < 5; i++) { const worker = new Worker(endless); await new Promise(done => (worker.onmessage = done)); worker.terminate(); await new Promise(done => worker.addEventListener("close", done)); }
say("workers stopped");
const expected = ["w0", "a1", "a2", "a5", "a6", "tick", "a1'", "a2'", "p1", "p2", "p fin", "w P", "rej no", "rej2 no", "then", "species", "t", "micro", "a5'", "a6'", "z1", "z2", "a1''", "a2''", "p1b", "caught x", "thenable 4", "a5''", "a6''", "race P", "any P", "settled [{\"status\":\"fulfilled\",\"value\":\"P\"},{\"status\":\"rejected\",\"reason\":2}]", "gen 1", "fa 1", "sub 3", "fa 2", "a1=1", "a2=2", "all 5,1,P", "unhandled lost", "unhandled lost2", "unhandled d", "ctor 1", "patched", "pt 7", "unhandled n1", "unhandled n1", "unhandled n2", "deep|in|n3|3|1||this|.constructor is not an Object or undefined||this|.constructor is not an Object or undefined|sp|sp|8|TypeError|10|11", "ERR_SCRIPT_EXECUTION_TIMEOUT", "0,p,1,2", "workers stopped"];
const at = expected.findIndex((line, i) => line !== log[i]);
console.log(at < 0 && log.length === expected.length ? "the order of Bun" : `line ${at}: expected ${expected[at]}, seen ${log[at]}, ${log.length} lines`);
