import { AsyncLocalStorage } from "node:async_hooks"; const a = new AsyncLocalStorage(); a.run(5, () => { const n = process.argv[2]; console.log(n in a ? a[n]() : "none"); });
