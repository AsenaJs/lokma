/**
 * Checks `glue/not-made-yet.tsv` against the source: the functions of `glue/` and `core.c` that have to do with a property whose value is
 * not made yet.
 *
 * `JS_PROP_AUTOINIT` does not say whose the value is. The engine and the host leave their own properties so, and machine code leaves a
 * method that a constructor binds to its object. Whoever takes "not made yet" for "ours" gives a wrong answer for an object of a script,
 * and whoever reads the slot without a look at the kind hands out the method, or a wild pointer. So each function that names the kind stands
 * in the table, and each that takes a slot and names none:
 *
 * - `makes`: asks for the value, whoever's it is.
 * - `number`: looks at the number of the kind, or at what it holds, before it believes anything.
 * - `leaves`: leaves a property of the host so.
 * - `trusts`: takes a slot without a look at the kind. The last column says why it may.
 *
 * The fourth column is how often it names the kind, or takes a slot: once more is an error too. To know whether a property is the engine's or
 * the host's there is `js_is_made_by_host()`, which needs no row. What this script does not see is a function that names other kinds only
 * and takes the rest for a value.
 *
 * `bun src/quickjs/tests/not-made-yet.ts` checks, `--found` prints what the source has.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";

const quickjs = join(import.meta.dir, "..");
const problems: string[] = [];
const table = new Map<string, { what: string; times: number }>();
for (const line of readFileSync(join(quickjs, "glue/not-made-yet.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [file, name, what, times, why] = line.split("\t");
  if (!["makes", "number", "leaves", "trusts"].includes(what) || !(Number(times) > 0) || (what === "trusts") !== !!why)
    problems.push(`not-made-yet.tsv: not a row: ${line}`);
  else if (table.has(`${file} ${name}`)) problems.push(`not-made-yet.tsv: twice: ${file} ${name}`);
  else table.set(`${file} ${name}`, { what, times: Number(times) });
}

const found = new Map<string, { trusts: boolean; times: number; line: number }>();
const files = readdirSync(join(quickjs, "glue"))
  .filter(name => /\.[ch]$/.test(name))
  .sort()
  .map(name => `glue/${name}`);
for (const file of [...files, "core.c"]) {
  let name = "";
  let start = 0;
  let body: string[] = [];
  const end = () => {
    const text = body.join("\n").replace(/\/\/.*/g, "");
    const named = text.match(/\bJS_PROP_AUTOINIT\b/g)?.length ?? 0;
    const slots = /\bu\.(value|getset|var_ref|init)\b|&\w+->prop\[|\*property\b|return property/.test(text)
      ? (text.match(/\bfind_own_property\(|->prop\[/g)?.length ?? 0)
      : 0;
    const looks = /\bJS_PROP_TMASK\b|\bJS_PROP_AUTOINIT\b|\bjs_is_made_by_host\b/.test(text);
    if (name && (named || (slots && !looks)))
      found.set(`${file.replace("glue/", "")} ${name}`, { trusts: !named, times: named || slots, line: start });
  };
  readFileSync(join(quickjs, file), "utf8")
    .split("\n")
    .forEach((line, index) => {
      const head = /^(?!#|\/\/|typedef|return)[A-Za-z_].*?(\w+)\(/.exec(line);
      if (head) {
        end();
        name = head[1];
        body = [];
        start = index + 1;
      }
      body.push(line);
    });
  end();
}
if (process.argv.includes("--found"))
  for (const [row, { trusts, times, line }] of found) console.log(`${row}\t${table.get(row)?.what ?? (trusts ? "trusts?" : "?")}\t${times}\t${line}`);

const help = "An object of a script can have a property that is not made yet: js_is_made_by_host() tells whose it is, JS_PROP_TMASK whether it is a value";
for (const [row, { trusts, times, line }] of found) {
  const known = table.get(row);
  const does = trusts ? "takes a slot without a look at its kind" : "looks for JS_PROP_AUTOINIT";
  const at = `src/quickjs/${row.replace(" ", `:${line}: `)}()`;
  if (!known || (known.what === "trusts") !== trusts) problems.push(`${at} ${does} and does not stand so in glue/not-made-yet.tsv. ${help}`);
  else if (known.times !== times) problems.push(`${at} ${does} ${times} times and not ${known.times}, as glue/not-made-yet.tsv says. ${help}`);
}
for (const row of table.keys()) if (!found.has(row)) problems.push(`not-made-yet.tsv: ${row} does nothing of the kind any more`);
for (const problem of problems) console.error(problem);
if (problems.length) process.exit(1);
console.log(`not made yet: ${found.size} functions have to do with it, all are in glue/not-made-yet.tsv`);
