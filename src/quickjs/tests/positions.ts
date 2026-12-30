/**
 * Checks that every instruction says where its frame is before anybody can ask.
 *
 * `cur_pc` of a frame says which instruction runs. A stack, a CallSite, `import.meta`, the profiler and whoever else asks who is running read it (`js_walk_to`). In a second listing
 * several functions share a frame, so a place that is too old names a function that has ended: its object is gone, or it comes from another module. So an instruction writes `cur_pc`
 * first and then does what can run something of a script or ask.
 *
 * Here the text of each instruction is read, in the interpreter (`JS_CallInternal`) and in the helpers of the JIT (`HELPER` in `jit/t2_run.h`). What is called before the place is written
 * has to stand in `tests/positions.tsv`, with the reason why nobody asks from there. The operations of the JIT hand their place to a function (`pc` or `ic`), which has to write it, or to
 * hand it on to one that does, and what is called in front of that has to stand in the table too. So do functions that get no place.
 *
 * Whoever adds an instruction and is stopped here nearly always wants `sf->cur_pc = pc;`, not a new row. A debug build finds the same while it runs: a function that ends leaves `js_nowhere`
 * behind, and `js_walk_to()` stops there.
 *
 * `bun src/quickjs/tests/positions.ts` checks, `--found` prints what is called before the place is written.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";

const quickjs = join(import.meta.dir, "..");
const read = (file: string) => readFileSync(join(quickjs, file), "utf8").replace(/__attribute__\(\(\w+\)\) /g, "");
const problems: string[] = [];

const table = new Map<string, string>();
for (const line of read("tests/positions.tsv").split("\n").slice(1)) {
  if (!line) continue;
  const [name, why, ...more] = line.split("\t");
  if (!why || more.length) problems.push(`positions.tsv: not a row: ${line}`);
  else if (table.has(name)) problems.push(`positions.tsv: twice: ${name}`);
  else table.set(name, why);
}

/** Calls by the names of functions. Macros in capitals, words of C and what only reads bytes are none. */
function callsIn(text: string) {
  const none = /^(?:if|while|for|switch|return|sizeof|assert|likely|unlikely|offsetof|countof|container_of|typeof|get_[iu]\d+|put_[iu]\d+|vc|abort|alloca|[A-Z][A-Z0-9_]*|JS_(?:VALUE|TAG|MK|REF)\w*|T2_\w+)$/;
  return [...text.matchAll(/(?<![\w.])(\w+)\(/g)].filter(call => !none.test(call[1])).map(call => ({ name: call[1], at: call.index }));
}

const found = new Map<string, string[]>();
function mustNotAsk(name: string, where: string) {
  const places = found.get(name) ?? [];
  if (!places.length) found.set(name, places);
  if (!places.includes(where)) places.push(where);
}

const engine = read("engine/quickjs.c");
const begin = engine.indexOf("\nstatic JSValue JS_CallInternal(JSContext *caller_ctx");
const interpreter = engine.slice(begin, engine.indexOf("\n exception:", begin));
let names: string[] = [];
let instructions = 0;
for (const block of interpreter.split(/(?=\n +CASE\(OP_)/).slice(1)) {
  names.push(...[...block.matchAll(/CASE\((OP_\w+)\)/g)].map(it => it[1]));
  const text = block.replace(/^\s*CASE\(OP_\w+\):/, "");
  if (!text.trim()) continue;
  instructions++;
  const written = text.search(/sf->cur_pc = pc\b/);
  for (const { name, at } of callsIn(text)) if (written < 0 || at < written) mustNotAsk(name, names.join(", "));
  names = [];
}

const run = read("jit/t2_run.h");
let helpers = 0;
for (const [, name, text] of run.matchAll(/\nHELPER\((\w+)\)\n\{\n(.*?)\n\}(?=\n)/gs)) {
  helpers++;
  const written = text.search(/\bAFTER\(|sf->cur_pc = /);
  for (const call of callsIn(text)) if (written < 0 || call.at < written) mustNotAsk(call.name, `helper ${name}`);
}

const bodies = new Map<string, string>();
for (const file of readdirSync(join(quickjs, "jit")).filter(name => /^t2_(?!stencils_|far).*\.h$/.test(name)))
  for (const [, name, text] of read(`jit/${file}`).matchAll(/\nstatic [^;\n]*?\b(\w+)\([^;{}]*\)\n\{\n(.*?)\n\}(?=\n)/gs)) bodies.set(name, text);
for (const [, name, text] of run.matchAll(/\nstatic [^;\n]*?\b(\w+)\([^;{}\n]*\) \{ (.*) \}/g)) bodies.set(name, text);

/** Where a function that gets the place of an operation has written it: behind `->cur_pc = `, or behind a call that hands it on to one that writes it. -1 if it never does. */
function writtenAt(name: string, seen: string[] = []): number {
  const text = bodies.get(name);
  if (text === undefined || seen.includes(name)) return -1;
  const itself = text.indexOf("->cur_pc = ");
  const handed = [...text.matchAll(/\b(\w+)\((?=([^;{}]*))/g)].find(([, inner, rest]) => /\b(?:pc|ic)\b/.test(rest) && writtenAt(inner, [...seen, name]) >= 0)?.index ?? -1;
  return itself < 0 ? handed : handed < 0 ? itself : Math.min(itself, handed);
}
/** What is called in front of that place, on any way, may not ask. The functions that the place is handed on to are read as well. */
const looked = new Set<string>();
function lookInto(name: string) {
  const text = bodies.get(name);
  if (text === undefined || looked.has(name)) return;
  looked.add(name);
  const written = writtenAt(name);
  for (const call of callsIn(text)) if (call.at < written) mustNotAsk(call.name, `in ${name}`);
  for (const [, inner, rest] of text.matchAll(/\b(\w+)\((?=([^;{}]*))/g)) if (/\b(?:pc|ic)\b/.test(rest) && writtenAt(inner) >= 0) lookInto(inner);
}
let operations = 0;
for (const [, name, parameters] of read("jit/t2_far.h").matchAll(/^extern .*?\bT2_FAR_(\w+)\((.*)\);$/gm)) {
  operations++;
  if (/\bconst uint8_t \*pc\b|\bT2IC \*ic\b/.test(parameters) && writtenAt(name) >= 0) lookInto(name);
  else mustNotAsk(name, "operation");
}

for (const [name, places] of [...found].sort(([a], [b]) => (a < b ? -1 : 1))) {
  if (process.argv.includes("--found")) console.log(`${name}\t${table.get(name) ?? "-"}\n  ${places.join("; ")}`);
  if (!table.has(name)) problems.push(`${name}() is called before the frame says where it is, and is not in tests/positions.tsv: ${places.join("; ")}`);
}
for (const name of table.keys()) if (!found.has(name)) problems.push(`positions.tsv: nobody calls ${name}() like this any more`);
if (instructions < 200 || helpers < 40 || operations < 20) problems.push(`only ${instructions} instructions, ${helpers} helpers and ${operations} operations are found: the text looks different now`);

if (problems.length) {
  console.error(problems.join("\n"));
  process.exit(1);
}
console.log(`positions: ${instructions} instructions, ${helpers} helpers and ${operations} operations say where they are before anybody can ask, ${table.size} functions never ask`);
