/**
 * Checks `tests/names.tsv`, everybody in the C code who reaches into `atom_array`, against the source.
 *
 * In a runtime that shares the built-in names (`JS_NewRuntimeWithSharedNames()`) an entry of `atom_array` can point at a text that all
 * runtimes of the process read, in pages that nobody can write. Who makes a value of such an entry, or counts it, stops the process. So
 * a value is made with `js_atom_string()`, and each function that reaches into the array has a row, with how many places it has and why
 * that is right:
 *
 * - `reads`: only the text, the length or the kind of the name is read, nothing keeps the string.
 * - `own`: the entry is asked through `js_atom_string()`, or the name is no built-in one (an atom made by the runtime).
 * - `made`: the name is one of `js_names_made_at_birth`, so the runtime has its own.
 * - `key`: the address is compared and never followed into a count or a write.
 * - `table`: the function makes, keeps or frees the table and knows which entries are shared.
 *
 * A function that is not in the table is an error, and so is a row with another number of places. `jit2` and `plans` are read when a tree has
 * them.
 *
 * `bun src/quickjs/tests/names.ts` checks, `--found` prints what it finds.
 */
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { pieces } from "../tools/engine-join.ts";

const quickjs = join(import.meta.dir, "..");
const ofEngine = pieces().map(({ file }) => `engine/${file}`);
const doors = readdirSync(join(quickjs, "engine"))
  .filter(name => /^doors.*\.h$/.test(name))
  .sort()
  .map(name => `engine/${name}`);
const files = [
  "engine/quickjs.c",
  ...ofEngine,
  ...doors,
  "core.c",
  ...["jit", "jit2", "plans", "wasm", "glue"].filter(folder => existsSync(join(quickjs, folder))).flatMap(folder =>
    readdirSync(join(quickjs, folder))
      .filter(name => /\.(c|h)$/.test(name) && !name.startsWith("t2_stencils"))
      .sort()
      .map(name => `${folder}/${name}`),
  ),
];

const found = new Map<string, number>();
for (const file of files) {
  let name = "";
  let inComment = false;
  for (const line of readFileSync(join(quickjs, file), "utf8").split("\n")) {
    const text = line.trim();
    if (inComment || text.startsWith("/*")) {
      inComment = !text.includes("*/");
      continue;
    }
    if (text.startsWith("//")) continue;
    const head = /^[A-Za-z_][\w \t*()]*?\b(\w+)\s*\([^;]*$/.exec(line.replace(/__attribute__\(\([^)]*\)\) /g, ""));
    if (head && !/^(if|for|while|switch|return)$/.test(head[1]!)) name = head[1]!;
    const helper = /^HELPER\((\w+)\)/.exec(line);
    if (helper) name = helper[1]!;
    const places = line.match(/\batom_array\s*\[|->atom_array\b|\.atom_array\b/g)?.length ?? 0;
    const key = `${ofEngine.includes(file) ? "engine/quickjs.c" : file}\t${name}`;
    if (places) found.set(key, (found.get(key) ?? 0) + places);
  }
}

if (process.argv.includes("--found")) {
  for (const [key, places] of found) console.log(`${key}\t${places}`);
  process.exit();
}

const reasons = new Set(["reads", "own", "made", "key", "table"]);
const problems: string[] = [];
const rows = new Map<string, number>();
for (const line of readFileSync(join(quickjs, "tests/names.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [file, name, places, why] = line.split("\t");
  const key = `${file}\t${name}`;
  if (!Number(places) || !why?.split(", ").every(word => reasons.has(word))) problems.push(`names.tsv: not a row: ${line}`);
  else if (rows.has(key)) problems.push(`names.tsv: twice: ${key.replace("\t", " ")}`);
  else rows.set(key, Number(places));
}
for (const [key, places] of found)
  if (rows.get(key) !== places) problems.push(`${key.replace("\t", " ")}: ${places} places, names.tsv says ${rows.get(key) ?? "nothing"}`);
for (const key of rows.keys()) if (!found.has(key)) problems.push(`names.tsv: nothing there: ${key.replace("\t", " ")}`);

if (problems.length) {
  console.error(problems.join("\n"));
  process.exit(1);
}
console.log(`names: ${[...found.values()].reduce((a, b) => a + b, 0)} places in ${found.size} functions reach into atom_array, each is in tests/names.tsv`);
