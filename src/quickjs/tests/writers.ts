/**
 * Checks `tests/writers.tsv`, everybody in the C code who writes what a remembered answer may rest on, against the source.
 *
 * The JIT remembers answers of functions that only look (`jit/t2_looks.h`) and compares nothing before it gives one again. So whoever
 * writes a value of an object or changes its layout has to tell. `js_write_value()`, `js_shape_prepare_update()` and `add_property()` do
 * that by themselves. Who forgets it makes answers wrong, and nothing else shows it.
 *
 * A place in one of the pieces of the engine (`engine/cut.tsv`) counts as one of `engine/quickjs.c`, so a function that moves from piece to piece keeps its row.
 *
 * The fields in question stand behind `JS_TOLD` in `engine/core/head.c`. Here the compiler gets `const` for that word, and so it names every
 * place that writes one, or that gives its address away, also in the operations of the JIT. Who reaches into the values of an object by
 * bytes is found by the text.
 * Each function that is found has a row, with how many places it has and why that is right:
 *
 * - `tells`: a call that tells stands before each place. This script checks that there is one, whoever adds the row checks that every way
 *   to the place leads past it.
 * - `length`: the place is the length of a list, or `lastIndex` of a pattern. Lists and patterns are never watched (`t2_watch`).
 * - `new`: no script has seen the object yet, so no answer rests on it.
 * - `reads`: the address is only read from.
 * - `because`: anything else, with the reason behind it.
 *
 * A place that is not in the table is an error, and so is a row with another number. The way out of it is hardly ever a new row: write
 * with `js_write_value()`.
 *
 * `bun src/quickjs/tests/writers.ts <folder of the generated headers>` checks, `--found` prints the places.
 */
import { spawnSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { join, normalize } from "node:path";
import { pieces } from "../tools/engine-join.ts";

const quickjs = join(import.meta.dir, "..");
const [headers] = process.argv.slice(2).filter(word => !word.startsWith("--"));
if (!headers) throw new Error("writers.ts needs the folder of the generated headers");
const problems: string[] = [];

type Row = { places: number; reasons: string[] };
const reasons = ["tells", "length", "new", "reads", "because"];
const table = new Map<string, Row>();
for (const line of readFileSync(join(quickjs, "tests/writers.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [what, file, name, places, why] = line.split("\t");
  const [words, sentence] = (why ?? "").split(": ");
  const row = { places: Number(places), reasons: words.split(", ") };
  const key = `${what}\t${file}\t${name}`;
  if (!row.places || !row.reasons.every(reason => reasons.includes(reason)) || (row.reasons.includes("because") && !sentence))
    problems.push(`writers.tsv: not a row: ${line}`);
  else if (table.has(key)) problems.push(`writers.tsv: twice: ${key.replaceAll("\t", " ")}`);
  else table.set(key, row);
}

const units = readdirSync(join(quickjs, "glue"))
  .filter(name => name.endsWith(".c"))
  .sort();
const program = [`#include "core.c"`, ...units.map(name => `#include "glue/${name}"`)].join("\n");
const flags = [
  ..."-fsyntax-only -x c -std=gnu17 -D_GNU_SOURCE -DLOKMA_WASM -funsigned-char -DLOKMA_JIT -DT2_MAKE_STENCILS -DJS_TOLD=const -ferror-limit=0 -Wno-everything".split(" "),
  ..."-Werror=incompatible-pointer-types-discards-qualifiers -Werror=cast-qual -fno-color-diagnostics".split(" "),
  `-I${headers}`,
];
const compiler = spawnSync("clang", [...flags, "-"], { cwd: quickjs, input: program, encoding: "utf8", maxBuffer: 1 << 28 });
if (compiler.error) throw compiler.error;

const lines = new Map<string, string[]>();
function linesOf(file: string) {
  if (!lines.has(file)) lines.set(file, readFileSync(join(quickjs, file), "utf8").split("\n"));
  return lines.get(file)!;
}

/** The function around a line, or the operation in the files of the JIT, and the line where it starts. */
function around(file: string, line: number) {
  const text = linesOf(file);
  for (let at = line - 1; at >= 0; at--) {
    if (!/^[A-Za-z_].*\(/.test(text[at]) || text[at].trimEnd().endsWith(";")) continue;
    const name = /^(?:T2_\w+|HELPER)\((\w+)/.exec(text[at])?.[1] ?? [...text[at].matchAll(/(\w+)\(/g)].map(m => m[1]).find(it => it !== "__attribute__" && it !== "always_inline");
    return { name: name ?? "?", from: at };
  }
  return { name: "?", from: 0 };
}

type Place = { file: string; line: number };
const ofEngine = pieces().map(({ file }) => `engine/${file}`);
const found = new Map<string, Place[]>();
function find(what: string, file: string, line: number) {
  const key = `${what}\t${ofEngine.includes(file) ? "engine/quickjs.c" : file}\t${around(file, line).name}`;
  const places = found.get(key) ?? [];
  if (!places.length) found.set(key, places);
  if (!places.some(place => place.line === line)) places.push({ file, line });
}

const layout = /data member '(?:shape|proto|flags|atom)'|'(?:struct )?(?:JSShape|JSObject) \*const|'const (?:JSAtom|unsigned int)/;
for (const [, path, line, message] of compiler.stderr.matchAll(/^(\S+?):(\d+):\d+: (?:fatal )?error: (.*)$/gm)) {
  const file = normalize(path).replaceAll("\\", "/");
  if (/data member 'value'|'const (?:struct )?JSValue/.test(message)) {
    find("value", file, Number(line));
  } else if (layout.test(message)) find("layout", file, Number(line));
  else if (!/discards qualifiers|drops const qualifier/.test(message)) problems.push(`src/quickjs/${file}:${line}: ${message}`);
}
if (!found.size) problems.push(`the compiler has found no writer: ${compiler.stderr.slice(0, 400)}`);

const bytes = /\((?:const )?\w+ \*(?:const \*)?\)\(?[^;]*->prop\b|\bmem(?:cpy|move|set)\([^;]*->prop\b/;
const distance = /\(char \*\)\w+ - \(char \*\)\w+->prop\b/g;
const sources = [
  "engine/quickjs.c",
  ...ofEngine,
  "core.c",
  ...["glue", "jit"].flatMap(folder => readdirSync(join(quickjs, folder)).map(name => `${folder}/${name}`)),
].filter(file => /\.[ch]$/.test(file) && !file.includes("stencils_"));
for (const file of sources) linesOf(file).forEach((text, at) => bytes.test(text.replace(distance, "")) && find("bytes", file, at + 1));

const telling = /\b(?:js_tell_change|js_shape_prepare_update|add_property)\(/;
const length = /->prop\[0\]\.u\.value|\bplen->u\.value/;
for (const [key, places] of [...found].sort()) {
  const row = table.get(key);
  const [what, , name] = key.split("\t");
  const all = places.map(({ file, line }) => `src/quickjs/${file}:${line}: ${linesOf(file)[line - 1].trim()}`);
  if (process.argv.includes("--found")) console.log(`${key}\t${places.length}\t${row?.reasons.join(", ") ?? "-"}\n  ${all.join("\n  ")}`);
  if (!row) {
    problems.push(`${name}() writes past js_write_value() and is not in tests/writers.tsv (${what}):\n  ${all.join("\n  ")}`);
    continue;
  }
  if (row.places !== places.length)
    problems.push(`${name}() has ${places.length} places (${what}), tests/writers.tsv says ${row.places}:\n  ${all.join("\n  ")}`);
  if (row.reasons.some(reason => reason !== "tells" && reason !== "length")) continue;
  places.forEach(({ file, line }, at) => {
    const text = linesOf(file);
    const { from } = around(file, line);
    const tells = row.reasons.includes("tells") && text.slice(from + 1, line).some(it => telling.test(it));
    if (!tells && !(row.reasons.includes("length") && length.test(text[line - 1])))
      problems.push(`tests/writers.tsv says that ${name}() ${row.reasons.join(" or ")}, this place does not: ${all[at]}`);
  });
}
for (const key of table.keys()) if (!found.has(key)) problems.push(`writers.tsv: nobody is found for ${key.replaceAll("\t", " ")}`);

if (process.argv.includes("--found")) process.exit(0);
for (const problem of problems) console.error(problem);
if (problems.length) process.exit(1);
const count = [...found.values()].reduce((sum, places) => sum + places.length, 0);
console.log(`writers: ${count} places in ${found.size} functions write past js_write_value(), each is in tests/writers.tsv with its reason`);
