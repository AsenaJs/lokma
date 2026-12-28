import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { run } from "./lib.ts";

const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(folder, "a.json"), '{ "a": [1, 2] }\n');
writeFileSync(join(folder, "tsconfig.json"), "{ /* one */ \"a\": 1, }\n");
process.on("exit", () => rmSync(folder, { recursive: true }));
await run({ AT: folder });
