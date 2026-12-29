import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const folder = mkdtempSync(join(tmpdir(), "g20-"));
const file = join(folder, "parts.cjs");
writeFileSync(
  file,
  `exports.one = 1;
Object.defineProperty(exports, "two", { enumerable: true, get: () => typeof require(["node", "http2"].join(":")).connect });`,
);
const run = Bun.spawnSync([process.argv[2], file], { stdout: "inherit", stderr: "inherit" });
rmSync(folder, { recursive: true });
process.exit(run.exitCode ?? 1);
