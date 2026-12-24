import module from "node:module";
import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
console.log(typeof module.enableCompileCache(folder).status);
module.flushCompileCache();
process.on("exit", () => fs.rmSync(folder, { recursive: true, force: true }));
