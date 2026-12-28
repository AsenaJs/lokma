import { spawn } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const env = { ...process.env, NODE_CHANNEL_FD: "3" };
const child = spawn(command, rest, { stdio: ["ignore", "pipe", "pipe", "pipe"], env });
let shown = "";
let got = "";
for (const stream of [child.stdout, child.stderr]) stream.on("data", data => (shown += data));
child.stdio[3].on("data", data => (got += data));
child.stdio[3].write('{"hello":1}\n');
const timer = setTimeout(() => child.kill(), 5000);
child.on("close", (code, signal) => {
  clearTimeout(timer);
  console.log("parent got", got.trim());
  process.stdout.write(shown);
  console.log("exit", code, signal);
});
