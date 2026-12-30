/**
 * Checks `loops.tsv`, every loop of the built-in functions in `engine/quickjs.c`, against the source. A script says how long most of them are, so
 * each has to let the host stop it (`JS_SetInterruptHandler`), or there is a reason why it cannot be long. The third column counts the loops in
 * which nothing asks, and the last one says why that is right for them. The fourth says how the function asks:
 *
 * - `rounds`: `js_poll_round()` in the loop, which asks after every 64 rounds.
 * - `work`: `js_poll_work()` counts what one pass over memory that is there costs, before it or in it.
 * - `each`: `js_poll_interrupts()` at every step.
 * - `iterator`: the steps are those of an iterator. A function of the script counts as a call, the iterators of the engine ask or count.
 * - `calls`: every round calls a function that asks: one of the script, the machine of regular expressions, a search.
 * - `text`: it makes a text, which counts when it is made (`js_alloc_long_string`).
 * - `once`: one pass over what this one call was given or made: arguments, names, records that it frees.
 * - `short`: a script cannot make it long.
 * - `open`: one pass over a long value that nobody counts. One call ends soon, but a script that makes such calls again and again is stopped
 *   seconds late or never.
 *
 * These are open too and have no row, as their pass is no loop in these functions: `new ArrayBuffer`, `slice` and `resize` of one, `slice` of a
 * `SharedArrayBuffer`, a typed array made from another, `with` of a typed array, `parseFloat`, `parseInt` and `Number` of a long text, `Symbol`
 * and `String.raw` of one, `JSON.parse` of one long text, number or gap, `JSON.rawJSON`, `eval` of a long comment, `test` of an expression over a
 * long text that has no match, `==`, `<`, `startsWith` and `endsWith` of long texts, `[...array]`, and a call with a list, `Math.max(...array)`.
 *
 * `bun prepare.ts --found` prints the loops. `../deadline.c` runs the functions against a deadline.
 */
import { join } from "node:path";

const kinds = ["rounds", "work", "each", "iterator", "calls", "text", "once", "short", "open"];
const outside = "js_bigint_from_string js_bigint_to_string1 js_bigint_mul js_bigint_divrem js_bigint_pow build_for_in_iterator JS_CopyDataProperties JS_GetOwnPropertyNamesInternal js_allocate_fast_array".split(" ");
const lines = (await Bun.file(join(import.meta.dir, "../../engine/quickjs.c")).text()).split("\n");
const start = lines.findIndex(line => line.includes("/* Object class */"));
const found = new Map<string, { count: number; silent: number; body: string }>();
const isLoop = (text: string) =>
  /^\s*(for\s*\(|while\s*\(|do\s*\{|.*else for \()/.test(text) && !/countof|i < argc|i < 2;|list_for_each|NATIVE_ERROR|JS_CLASS_UINT8C|i < [0-9]+;/.test(text);
const asks = /js_poll_|js_count_work\(|js_string_indexof\(|JS_IteratorNext1?\(/;
const depth = (text: string) => text.length - text.trimStart().length;

/** Whether something asks between the head of a loop and the line that is as far to the left as the head. */
function isSilent(body: string[], head: number) {
  for (let i = head + 1; i < body.length; i++) {
    if (body[i].trim() && depth(body[i]) <= depth(body[head])) return true;
    if (asks.test(body[i])) return false;
  }
  return true;
}
let name = "";
let begin = 0;
for (let i = 0; i < lines.length; i++) {
  const line = lines[i];
  if (/^[a-zA-Z_]/.test(line) && line.includes("(") && !/;\s*$/.test(line) && !/^(typedef|struct)/.test(line)) {
    name = [...line.matchAll(/(\w+)\(/g)].map(match => match[1]).find(word => word !== "__attribute__") ?? "";
    begin = i;
  }
  if (line !== "}" || !name) continue;
  if (begin >= start || outside.includes(name)) {
    const body = lines.slice(begin, i + 1);
    const loops = body.flatMap((text, at) => (isLoop(text) ? [at] : []));
    if (loops.length) found.set(name, { count: loops.length, silent: loops.filter(at => isSilent(body, at)).length, body: body.join("\n") });
  }
  name = "";
}
if (process.argv.includes("--found")) {
  for (const [name, { count, silent }] of found) console.log(`${name}\t${count}\t${silent}`);
  process.exit(0);
}
const calls: Record<string, RegExp> = { rounds: /js_poll_round\(/, work: /js_poll_work\(|js_string_indexof\(|js_sort_counted\(/, each: /js_poll_interrupts\(/, iterator: /JS_IteratorNext1?\(/ };
const wrong: string[] = [];
const rows = (await Bun.file(join(import.meta.dir, "loops.tsv")).text()).trim().split("\n").slice(1).map(row => row.split("\t"));
for (const [name, count, silent, how, why] of rows) {
  const loop = found.get(name);
  if (!loop) wrong.push(`${name} has no loop any more, or is gone`);
  else if (loop.count !== Number(count)) wrong.push(`${name} has ${loop.count} loops, loops.tsv says ${count}`);
  else if (loop.silent !== Number(silent)) wrong.push(`${name} has ${loop.silent} loops in which nothing asks, loops.tsv says ${silent}`);
  for (const kind of how.split(" ")) {
    if (!kinds.includes(kind)) wrong.push(`${name}: there is no kind ${kind}`);
    else if (loop && calls[kind] && !calls[kind].test(loop.body)) wrong.push(`${name} does not ask as loops.tsv says: ${kind}`);
  }
  if (Number(silent) && !/short|once|text|calls|open/.test(how) && !why?.includes("; ")) wrong.push(`${name}: why nothing asks in ${silent} of its loops stands behind a semicolon`);
  if (!why) wrong.push(`${name}: how long the loop is stands in the last column`);
}
for (const [name, { count }] of found) if (!rows.some(row => row[0] === name)) wrong.push(`${name} has ${count} loops and no row in loops.tsv: who says how long they are, and how are they stopped?`);
if (wrong.length) {
  console.log(wrong.join("\n"));
  process.exit(1);
}
console.log(`loops: ${rows.length} built-in functions with ${rows.reduce((sum, row) => sum + Number(row[1]), 0)} loops, each is in loops.tsv, ${rows.filter(row => row[3].includes("open")).length} are open`);
