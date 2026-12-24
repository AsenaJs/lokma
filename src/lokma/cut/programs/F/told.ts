import { spawnSync } from "node:child_process";
const [command, ...rest] = process.argv.slice(2);
const child = spawnSync(command, rest, { input: "", encoding: "utf8", timeout: 8000 });
const isFrame = /^(\s+at |\d+ \||\s*\^|Bun v|note: |$)/;
process.stdout.write(child.stdout);
for (const line of child.stderr.split("\n"))
  if (!isFrame.test(line) && !line.startsWith("limited:"))
    console.log(line.replace(/^\(node:\d+\)/, "(node)").replace(/\(Use `[^` ]+ /, "(Use `it "));
console.log("exit", child.status, child.signal);
