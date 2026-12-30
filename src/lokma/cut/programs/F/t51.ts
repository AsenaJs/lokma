import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(folder, "a.ts"), "export const a: number = 1; console.log(a);");
const name = process.argv.length > 90 ? "x" : "build";
const made = await (Bun as any)[name]({ entrypoints: [join(folder, "a.ts")], minify: true });
console.log(made.success, made.outputs.length, made.outputs[0].size > 0, (await made.outputs[0].text()).includes("console.log"));
rmSync(folder, { recursive: true });
