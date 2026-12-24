import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const texts = {
  linker: '[install]\nlinker = "isolated"\npublicHoistPattern = ["a*"]\nhoistPattern = "b"\n',
  define: '[define]\n"process.env.ANY" = "1"\n',
  target: '[serve.static]\ncssTarget = "chrome100"\n',
};
const command = process.argv.slice(2).map(word => (word.includes("/") || word.endsWith(".ts") ? resolve(word) : word));
for (const [name, text] of Object.entries(texts)) {
  const cwd = mkdtempSync(join(tmpdir(), "cut-set-"));
  writeFileSync(join(cwd, "bunfig.toml"), text);
  const { stdout, stderr, exitCode } = Bun.spawnSync(command, { cwd, env: process.env });
  rmSync(cwd, { recursive: true });
  console.log(name, String(stdout) + String(stderr) + "exit", exitCode);
}
