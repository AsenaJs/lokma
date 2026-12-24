import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
const [command, ...rest] = process.argv.slice(2).map(word => (word.includes("/") || word.endsWith(".js") ? resolve(word) : word));
const folder = mkdtempSync(join(tmpdir(), "linked-"));
try {
  writeFileSync(join(folder, "a.json"), '{"a":1}');
  symlinkSync("a.json", join(folder, "b.json"));
  const child = spawnSync(command, rest, { cwd: folder, input: "", encoding: "utf8", timeout: 8000 });
  process.stdout.write(child.stdout + child.stderr);
  console.log("exit", child.status, child.signal);
} finally {
  rmSync(folder, { recursive: true });
}
