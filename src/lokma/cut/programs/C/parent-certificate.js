import { spawn } from "node:child_process";
import { X509Certificate } from "node:crypto";
import { certificate } from "./certificate.js";
const [command, ...rest] = process.argv.slice(2);
const child = spawn(command, rest, { stdio: ["ignore", "pipe", "pipe", "ipc"], serialization: "advanced" });
let shown = "";
for (const stream of [child.stdout, child.stderr]) stream.on("data", data => (shown += data));
const timer = setTimeout(() => child.kill(), 4000);
child.on("error", () => {});
child.send({ it: new X509Certificate(certificate()) }, () => {});
child.on("close", (code, signal) => {
  clearTimeout(timer);
  process.stdout.write(shown);
  console.log("exit", code, signal);
  process.exit();
});
