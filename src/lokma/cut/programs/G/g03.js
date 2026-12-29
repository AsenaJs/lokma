import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";
if (isMainThread) {
  const bytes = new Uint8Array([
    0, 97, 115, 109, 1, 0, 0, 0, 1, 7, 1, 96, 2, 127, 127, 1, 127, 3, 2, 1, 0, 7, 7, 1, 3, 97, 100, 100, 0, 0, 10, 9, 1,
    7, 0, 32, 0, 32, 1, 106, 11,
  ]);
  const module = new WebAssembly.Module(bytes);
  const copy = structuredClone(module);
  console.log(copy !== module, new WebAssembly.Instance(copy).exports.add(5, 6));
  const worker = new Worker(new URL(import.meta.url), { workerData: module });
  worker.on("message", message => console.log(message));
  worker.on("exit", code => console.log("exit", code));
} else {
  parentPort.postMessage(new WebAssembly.Instance(workerData).exports.add(7, 8));
}
