import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const folder = mkdtempSync(join(tmpdir(), "g23-"));
writeFileSync(join(folder, "a.js"), "exports.a = 4;");
const child = Bun.spawnSync(process.argv.slice(2), { cwd: folder });
rmSync(folder, { recursive: true });
console.log(child.exitCode, child.stdout.toString(), child.stderr.toString());
