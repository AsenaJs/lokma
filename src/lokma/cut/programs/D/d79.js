import { Worker, isMainThread } from "node:worker_threads";
if (isMainThread) new Worker(new URL(import.meta.url), { execArgv: JSON.parse(process.argv[2]) }).on("exit", c => console.log(c));
else { setTimeout(() => process.exit(3), 5); }
