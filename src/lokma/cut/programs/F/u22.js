import { spawn } from "node:child_process";
const [file, ...rest] = JSON.parse(process.env.RUN);
const child = spawn(file, rest, { stdio: ["ignore", "ignore", "ignore", "ipc"], serialization: process.env.IS && "advanced" });
child.on("message", told => console.log(told));
child.on("exit", code => {
  console.log(code);
  process.exit(0);
});
