/**
 * The stock `bun` says what is right: it runs `interface.js`, `vectors.js` and `random.js`, and what they print is kept in `expected.txt`,
 * `expected-vectors.txt` and `random.tsv` (a number for each module). `../wasm.c` runs the same files and compares.
 *
 *     bun src/quickjs/tests/wasm/judge.ts           writes both files
 *     bun src/quickjs/tests/wasm/judge.ts --check   says whether they are up to date
 */
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const at = (name: string) => join(import.meta.dir, name);
const MODULES = 300;

/** The number under which `wasm.c` knows what a module has printed. */
export function hash(text: string): number {
  let value = 2166136261;
  for (const byte of new TextEncoder().encode(text)) value = Math.imul(value ^ byte, 16777619);
  return value >>> 0;
}

const lines: string[] = [];
const globals = globalThis as any;
globals.print = (...args: unknown[]) => void lines.push(args.map(String).join(" "));

const settled = new Promise<void>(resolve => (globals.finished = resolve));
(0, eval)(readFileSync(at("interface.js"), "utf8"));
await settled;
const expected = lines.splice(0).join("\n") + "\n";

(0, eval)(readFileSync(at("vectors.js"), "utf8"));
const vectors = lines.splice(0).join("\n") + "\n";

Object.assign(globals, { first: 1, count: MODULES, mode: "run" });
(0, eval)(`{${readFileSync(at("random.js"), "utf8")}}`);
const modules = lines.map(line => `${line.slice(0, line.indexOf("\n"))}\t${hash(line)}\n`).join("");

const files = { "expected.txt": expected, "expected-vectors.txt": vectors, "random.tsv": modules };
for (const [name, content] of Object.entries(files)) {
  if (!process.argv.includes("--check")) writeFileSync(at(name), content);
  else if (readFileSync(at(name), "utf8") !== content) {
    console.error(`${name} is not what this bun gives (${Bun.version})`);
    process.exitCode = 1;
  }
}
