const load = createRequire(import.meta.url);
import { createRequire } from "node:module";
class Held extends Error {
  get message() {
    return load(["node", "tls"].join(":"));
  }
}
console.log(typeof Bun.inspect(new Held()));
