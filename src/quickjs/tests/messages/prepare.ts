/**
 * `cases.tsv` has programs that throw, and what the stock Bun says about each. The test runs them on the engine alone.
 *
 *     bun prepare.ts <output directory>    makes what `../messages.c` includes
 *     bun prepare.ts --stock               asks this Bun again and writes `cases.tsv`
 */
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import "./run.js";

const file = join(import.meta.dir, "cases.tsv");
const cases = readFileSync(file, "utf8")
  .trimEnd()
  .split("\n")
  .map(line => line.split("\t") as [string, string]);
const text = (value: string) => JSON.stringify(value).replaceAll("??", "?\\?");

if (process.argv[2] === "--stock") {
  const asked = cases.map(([source]) => `${source}\t${(globalThis as any).messageOf(source)}\n`);
  writeFileSync(file, asked.join(""));
  process.exit();
}

const output = process.argv[2]!;
mkdirSync(output, { recursive: true });
writeFileSync(join(output, "cases.h"), cases.map(([source, said]) => `{ ${text(source)}, ${text(said)} },\n`).join(""));
writeFileSync(join(output, "run.h"), text(readFileSync(join(import.meta.dir, "run.js"), "utf8")));
