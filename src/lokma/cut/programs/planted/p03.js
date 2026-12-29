const load = createRequire(import.meta.url);
import { createRequire } from "node:module";
console.log({
  get system() {
    return load(["node", "tls"].join(":"));
  },
});
console.log("done");
