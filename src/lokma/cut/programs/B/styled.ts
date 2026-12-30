import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const cwd = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(cwd, "b.toml"), '[serve.static]\ncssTarget = "chrome80"\n');
const child = Bun.spawn(process.argv.slice(2), { cwd, stdout: "inherit", stderr: "inherit" });
const code = await child.exited;
rmSync(cwd, { recursive: true });
process.exit(code);
