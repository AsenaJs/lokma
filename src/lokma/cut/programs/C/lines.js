import { spawnSync } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const child = spawnSync(command, rest, { input: "ab\ncd\n", encoding: "utf8", timeout: 8000 });
process.stdout.write(child.stdout);
process.stdout.write(child.stderr);
console.log("exit", child.status, child.signal);
