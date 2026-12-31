/// Checks `loops.tsv`, every loop of the built-in functions in the pieces of `engine/quickjs.c`, against the source. A script says how long most of them are, so
/// each has to let the host stop it (`JS_SetInterruptHandler`), or there is a reason why it cannot be long. The third column counts the loops in
/// which nothing asks, and the last one says why that is right for them. The fourth says how the function asks:
///
/// - `rounds`: `js_poll_round()` in the loop, which asks after every 64 rounds.
/// - `work`: `js_poll_work()` counts what one pass over memory that is there costs, before it or in it.
/// - `letters`: `js_poll_letter()` in a loop that does next to nothing with a letter, or `js_parse_goes_on()` in the parser, asks after every 65536.
/// - `each`: `js_poll_interrupts()` at every step.
/// - `iterator`: the steps are those of an iterator. A function of the script counts as a call, the iterators of the engine ask or count.
/// - `calls`: every round calls a function that asks: one of the script, the machine of regular expressions, a search.
/// - `text`: it makes a text, which counts when it is made (`js_alloc_long_string`).
/// - `once`: one pass over what this one call was given or made: arguments, names, records that it frees.
/// - `short`: a script cannot make it long.
///
/// A pass that is no loop in these functions needs no row. It is counted when it is done, by `js_count_steps()` or `js_count_quietly()`, and the next
/// place that asks does it sooner: at every block of memory of 4096 bytes and more, at the C string, the hash and the comparison of a text, and at the
/// search with an expression. So a script that makes such calls again and again is stopped between two of them.
///
/// `bun prepare.ts --found` prints the loops. `../deadline.c` runs the functions against a deadline.
import { join } from "node:path";
import { engineText } from "../../tools/engine-join.ts";

const kinds = ["rounds", "work", "each", "iterator", "calls", "text", "once", "short", "letters"];
const outside = "js_bigint_from_string js_bigint_to_string1 js_bigint_mul js_bigint_divrem js_bigint_pow js_skip_spaces js_atof js_text_beyond_bigint JS_ToQuotedString build_for_in_iterator JS_CopyDataProperties JS_GetOwnPropertyNamesInternal js_allocate_fast_array".split(" ");
const names = [...(await Bun.file(join(import.meta.dir, "programs.js")).text()).matchAll(/^ {4}"([^"]+)":/gm)].map(match => match[1]);
const lines = engineText().split("\n");
const start = lines.findIndex(line => line.includes("/* Object class */"));
const found = new Map<string, { count: number; silent: number; body: string }>();
const isLoop = (text: string) =>
  /^\s*(for\s*\(|list_for_each(_prev)?(_safe)?\(|while\s*\(|do\s*\{|.*else for \()/.test(text) && !/countof|i < argc|i < 2;|NATIVE_ERROR|JS_CLASS_UINT8C|i < [0-9]+;/.test(text);
const asks = /js_poll_|js_count_work\(|js_parse_goes_on\(|js_string_indexof\(|JS_IteratorNext1?\(/;
const depth = (text: string) => text.length - text.trimStart().length;

/// Whether something asks between the head of a loop and the line that is as far to the left as the head.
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
const calls: Record<string, RegExp> = { rounds: /js_poll_round\(/, work: /js_poll_work\(|js_string_indexof\(|js_sort_counted\(/, each: /js_poll_interrupts\(/, letters: /js_poll_letter\(|js_parse_goes_on\(/, iterator: /JS_IteratorNext1?\(/ };
const wrong: string[] = names.filter((name, at) => names.indexOf(name) !== at).map(name => `programs.js has two programs with the name ${name}, only the last one runs`);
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
  if (Number(silent) && !/short|once|text|calls/.test(how) && !why?.includes("; ")) wrong.push(`${name}: why nothing asks in ${silent} of its loops stands behind a semicolon`);
  if (!why) wrong.push(`${name}: how long the loop is stands in the last column`);
}
for (const [name, { count }] of found) if (!rows.some(row => row[0] === name)) wrong.push(`${name} has ${count} loops and no row in loops.tsv: who says how long they are, and how are they stopped?`);
if (wrong.length) {
  console.log(wrong.join("\n"));
  process.exit(1);
}
console.log(`loops: ${rows.length} built-in functions with ${rows.reduce((sum, row) => sum + Number(row[1]), 0)} loops, each is in loops.tsv`);
