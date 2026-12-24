import { chmodSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
const path = join(folder, "browser");
const answers = {
  "Target.createTarget": { targetId: "t" },
  "Target.attachToTarget": { sessionId: "s" },
  "Page.navigate": { frameId: "f" },
  "Page.captureScreenshot": { data: btoa("hello") },
};
writeFileSync(
  path,
  `#!${process.execPath}
const fs = require("node:fs");
const answers = ${JSON.stringify(answers)};
const send = value => fs.writeSync(4, JSON.stringify(value) + "\\0");
const bytes = Buffer.alloc(65536);
let text = "";
for (let size; (size = fs.readSync(3, bytes)) > 0; ) {
  text += bytes.toString("utf8", 0, size);
  for (let end; (end = text.indexOf("\\0")) >= 0; text = text.slice(end + 1)) {
    const { id, method, sessionId } = JSON.parse(text.slice(0, end));
    send({ id, sessionId, result: answers[method] ?? {} });
    if (method === "Page.navigate") send({ method: "Page.loadEventFired", params: {}, sessionId });
  }
}
`,
);
chmodSync(path, 0o755);
const { stdout, stderr, exitCode } = Bun.spawnSync(process.argv.slice(2), { env: { ...process.env, AT: path } });
rmSync(folder, { recursive: true });
console.log(String(stdout) + String(stderr) + "exit", exitCode);
