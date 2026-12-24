import { spawn } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const child = spawn(command, rest, { stdio: ["ignore", "pipe", "pipe", "ipc"], serialization: "advanced" });
let shown = "";
for (const stream of [child.stdout, child.stderr]) stream.on("data", data => (shown += data));
child.on("message", message => console.log("parent got", message));
child.on("error", error => error.code === "EPIPE" || console.log(error.code));
child.send({ hello: new Map([[1, /x/g]]), at: new Date(0), bytes: Buffer.from("ab") });
const timer = setTimeout(() => child.connected && child.disconnect(), 700);
child.on("close", (code, signal) => {
  clearTimeout(timer);
  process.stdout.write(shown);
  console.log("exit", code, signal);
});
