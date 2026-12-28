import fs from "node:fs";
import { createRequire } from "node:module";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.js", "");
try {
  console.log(createRequire(folder + "/b.js").resolve("./a").endsWith("/a.js"));
} catch (error) {
  console.log(error.message);
}
fs.rmSync(folder, { recursive: true });
