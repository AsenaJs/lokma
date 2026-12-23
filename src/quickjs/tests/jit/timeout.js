/** Endless loops have to end where somebody asks for it: a timeout of node:vm, a worker that is stopped. */
import vm from "node:vm";
for (const code of ["while (true);", "let n = 0; for (;;) n++;", "(function () { let n = 1; do n++; while (n); })()", "(function f() { f2() ; function f2() { while (true) {} } })()", "const o = { get x() { while (1); } }; for (let i = 0; i < 100; i++) o.x"]) {
  const began = performance.now();
  try { vm.runInNewContext(code, {}, { timeout: 60 }); console.log("ended"); } catch (e) { console.log(e.code, performance.now() - began < 500); }
}
const worker = new Worker(URL.createObjectURL(new Blob(["postMessage('up'); let n = 0; for (;;) n++;"])));
await new Promise(done => (worker.onmessage = done));
worker.terminate();
console.log("worker stopped");
