import { spawnSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const [program, ...words] = process.argv.slice(2);
const folder = mkdtempSync(join(tmpdir(), "g21-"));
const file = join(folder, "parts.cjs");
writeFileSync(
  file,
  `exports.one = 1;
Object.defineProperty(exports, "two", { enumerable: true, get: () => typeof require(["node", "http2"].join(":")).connect });`,
);
const { stdout, stderr, status } = spawnSync(program, [...words, file], { encoding: "utf8" });
rmSync(folder, { recursive: true });
console.log(status, stdout, stderr);
