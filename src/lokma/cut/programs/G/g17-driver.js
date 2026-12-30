import { spawnSync } from "node:child_process";
const [program, ...words] = process.argv.slice(2);
const { stdout, stderr, status } = spawnSync(program, words, { env: { ...process.env, G17: import.meta.dir + "/" }, encoding: "utf8" });
console.log(status, stdout, stderr.includes("left out") ? stderr : "");
