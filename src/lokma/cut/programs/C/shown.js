import { spawnSync } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const child = spawnSync(command, rest, { input: "", encoding: "utf8", timeout: 8000 });
process.stdout.write(child.stdout);
const first = /^(error:|[A-Za-z]*Error:|lokma:|\(node:)/;
for (const line of child.stderr.split("\n")) if (first.test(line)) console.log(line.replace(/^\(node:\d+\)/, "(node)"));
console.log("exit", child.status, child.signal);
