import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { freePort } from "./lib.ts";

const port = freePort();
const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(folder, "bunfig.toml"), 'preload = ["./first.cjs"]\n');
writeFileSync(
  join(folder, "first.cjs"),
  `const main = require("node:module").createRequire(Bun.main)(Bun.main);
Object.assign(main.default ?? main, { port: ${port}, fetch: () => new Response("up") });\n`,
);
const server = Bun.spawn(process.argv.slice(2), { cwd: folder, stdout: "ignore", stderr: "ignore" });
let told = "nobody answers";
for (let left = 100; left && told === "nobody answers"; left--) {
  await Bun.sleep(30);
  told = await fetch(`http://127.0.0.1:${port}/`).then(
    response => response.text(),
    () => told,
  );
}
server.kill();
rmSync(folder, { recursive: true });
console.log(told);
