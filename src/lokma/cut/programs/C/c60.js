import { Worker, isMainThread, parentPort } from "node:worker_threads";
const depth = Number(process.env.CUT_DEPTH ?? 0);
if (depth > 2) process.exit(9);
if (isMainThread) {
  process.env.CUT_DEPTH = String(depth + 1);
  const worker = new Worker(new URL(import.meta.url));
  worker.on("message", message => {
    console.log(message);
    worker.terminate();
  });
} else {
  parentPort.postMessage({ a: new Map([[1, 2]]) });
}
