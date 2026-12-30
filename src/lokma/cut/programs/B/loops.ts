import { mkdtempSync, rmSync, symlinkSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const program = process.argv[2]!;
for (const target of [".env", "_nowhere"]) {
  const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
  symlinkSync(target, join(folder, ".env"));
  const child = Bun.spawn(program.endsWith(".ts") ? [process.execPath, "--no-install", program] : [program], { cwd: folder, stdout: "pipe", stderr: "ignore" });
  const shown = await child.stdout.text();
  console.log(target === ".env", shown.trim(), await child.exited, child.signalCode);
  rmSync(folder, { recursive: true });
}
