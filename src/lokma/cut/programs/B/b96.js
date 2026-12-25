const { Worker } = require("node:worker_threads");
const worker = new Worker("console.log(1)", { eval: true, execArgv: ["--no-warnings"] });
worker.on("exit", code => console.log("exit", code));
