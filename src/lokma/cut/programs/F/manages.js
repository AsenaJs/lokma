import { spawn } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const seen = [];
const child = spawn(command, rest, {
  stdio: ["ignore", "inherit", "inherit", "ipc"],
  env: { ...process.env, NODE_UNIQUE_ID: "1" },
  serialization: "advanced",
});
child.on("message", message => seen.push(message));
child.on("error", error => error.code === "EPIPE" || seen.push(error.code));
child.send({ told: 1 });
const timer = setTimeout(() => child.kill(), 4000);
child.on("close", (code, signal) => {
  clearTimeout(timer);
  console.log("exit", code, signal, seen);
  process.exit(0);
});
