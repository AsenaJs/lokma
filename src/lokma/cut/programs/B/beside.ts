import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const cwd = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(cwd, "bunfig.toml"), "[console]\ndepth = 1\n");
const command = process.argv.slice(2).map(word => (word.includes("/") || word.endsWith(".ts") ? resolve(word) : word));
const { stdout, stderr, exitCode } = Bun.spawnSync(command, { cwd, env: process.env });
rmSync(cwd, { recursive: true });
console.log(String(stdout) + String(stderr) + "exit", exitCode);
