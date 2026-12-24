/**
 * Checks `glue/not-made-yet.tsv`, the functions of `glue/` that look for a property whose value is not made yet, against the source.
 *
 * `JS_PROP_AUTOINIT` does not say whose the value is. The engine and the host leave their own properties so, and machine code leaves a
 * method that a constructor binds to its object. Whoever takes "not made yet" for "ours" gives a wrong answer for an object of a script.
 * That has happened twice, so each function that names the kind stands in the table with what it does:
 *
 * - `makes`: asks for the value, whoever's it is.
 * - `number`: looks at the number of the kind, or at what it holds, before it believes anything.
 * - `leaves`: leaves a property of the host so.
 *
 * To know whether a property is the engine's or the host's there is `js_is_made_by_host()`, which needs no row.
 *
 * `bun src/quickjs/tests/not-made-yet.ts` checks, `--found` prints what the source has.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";

const glue = join(import.meta.dir, "../glue");
const problems: string[] = [];
const table = new Map<string, string>();
for (const line of readFileSync(join(glue, "not-made-yet.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [file, name, what] = line.split("\t");
  if (!["makes", "number", "leaves"].includes(what)) problems.push(`not-made-yet.tsv: not a row: ${line}`);
  else if (table.has(`${file}\t${name}`)) problems.push(`not-made-yet.tsv: twice: ${file} ${name}`);
  else table.set(`${file}\t${name}`, what);
}

const found = new Map<string, number>();
for (const file of readdirSync(glue).filter(name => /\.[ch]$/.test(name)).sort()) {
  let name = "";
  readFileSync(join(glue, file), "utf8").split("\n").forEach((line, index) => {
    const head = /^(?!#|\/\/|typedef|return)[A-Za-z_].*?(\w+)\(/.exec(line);
    if (head) name = head[1];
    if (/\bJS_PROP_AUTOINIT\b/.test(line.replace(/\/\/.*/, "")) && !found.has(`${file}\t${name}`)) found.set(`${file}\t${name}`, index + 1);
  });
}
if (process.argv.includes("--found")) for (const [row, line] of found) console.log(`${row}\t${table.get(row) ?? "?"}\t${line}`);

for (const [row, line] of found)
  if (!table.has(row))
    problems.push(
      `src/quickjs/glue/${row.replace("\t", `:${line}: `)}() looks for JS_PROP_AUTOINIT and does not stand in glue/not-made-yet.tsv. An object of a script can have such a property: js_is_made_by_host() tells`,
    );
for (const row of table.keys()) if (!found.has(row)) problems.push(`not-made-yet.tsv: ${row.replace("\t", " ")} does not look for it any more`);
for (const problem of problems) console.error(problem);
if (problems.length) process.exit(1);
console.log(`not made yet: ${found.size} functions of glue/ look for it, all are in glue/not-made-yet.tsv`);
