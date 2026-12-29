import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const program = process.argv[2]!;
const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
const child = Bun.spawn(program.endsWith(".ts") ? [process.execPath, "--no-install", program] : [program], {
  env: { ...process.env, BUN_JSC_useSamplingProfiler: "1", BUN_JSC_samplingProfilerPath: folder },
  stdout: "pipe",
  stderr: "ignore",
});
const shown = await child.stdout.text();
console.log(shown.split("\n")[0], await child.exited, child.signalCode);
rmSync(folder, { recursive: true });
