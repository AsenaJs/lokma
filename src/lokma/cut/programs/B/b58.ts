import { Worker } from "node:worker_threads";
const text = "require('node:worker_threads').parentPort.postMessage(typeof require('node:fs').readFileSync)";
const worker = new Worker(text, { eval: true });
worker.on("message", message => console.log(message));
worker.on("exit", code => console.log(code));
