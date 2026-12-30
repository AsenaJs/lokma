import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, join, resolve } from "node:path";

const cwd = mkdtempSync(join(tmpdir(), "cut-set-"));
mkdirSync(join(cwd, "src"));
writeFileSync(join(cwd, "src", "a.json"), '{ "v": 7 }');
writeFileSync(join(cwd, "tsconfig.json"), '{ "compilerOptions": { "paths": { "@/*": ["./src/*"] } } }');
writeFileSync(join(cwd, "package.json"), '{ "name": "x", "imports": { "#a.json": "./src/a.json" } }');
const command = process.argv.slice(2).map(word => {
  if (!word.endsWith(".js")) return word.includes("/") ? resolve(word) : word;
  copyFileSync(word, join(cwd, basename(word)));
  return join(cwd, basename(word));
});
for (const name of ["@/a", "#a"]) {
  const { stdout, stderr, exitCode } = Bun.spawnSync([...command, name], { cwd, env: process.env });
  console.log(name, String(stdout) + String(stderr) + "exit", exitCode);
}
rmSync(cwd, { recursive: true });
