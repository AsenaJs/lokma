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
 * The other way round: a function that machine code calls and that can say "exception" has written the place on every way out that may say so, at the latest there (`t2_not_born()`).
 * Behind an exception the stack is read and the frame unwound, and only the interpreter writes its place for that by itself. A function whose ways out cannot be told apart here stands
 * in the table with `()` and the number of these ways behind its name. Of the second compiler each function that makes an exit after an exception is read (`j2_exit_thrown`): its code notes the place in front of it, or
 * all functions in C that it can have called are read like those of the JIT.
 *
 * Whoever adds an instruction and is stopped here nearly always wants `sf->cur_pc = pc;`, not a new row. A debug build finds the same while it runs: a function that ends leaves `js_nowhere`
 * behind, and `js_walk_to()` stops there.
 *
 * `bun src/quickjs/tests/positions.ts` checks, `--found` prints what is called before the place is written.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { engineText } from "../tools/engine-join.ts";

const quickjs = join(import.meta.dir, "..");
const withoutAttributes = (text: string) => text.replace(/__attribute__\(\(\w+\)\) /g, "");
const read = (file: string) => withoutAttributes(readFileSync(join(quickjs, file), "utf8"));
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

const engine = withoutAttributes(engineText());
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

const run = read("jit/t2_run.h").replace(/\n(HELPER\(\w+\)) \{ (.*) \}(?=\n)/g, "\n$1\n{\n    $2\n}");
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
  const itself = name === "t2_not_born" ? -1 : text.indexOf("->cur_pc = ");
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

for (const file of readdirSync(join(quickjs, "jit2")).filter(name => name.endsWith(".h")))
  for (const [, name, text] of read(`jit2/${file}`).matchAll(/\nstatic [^;\n]*?\b(\w+)\([^;{}]*\)\n\{\n(.*?)\n\}(?=\n)/gs)) bodies.set(name, text);
for (const [, name, text] of run.matchAll(/\nHELPER\((\w+)\)\n\{\n(.*?)\n\}(?=\n)/gs)) bodies.set(`t2h_${name}`, text);

const writes = /\bAFTER\(|->cur_pc = |\bt2_not_born\(/g;
const unwritten = new Map<string, string[]>();
/** The calls in `text` that hand the place on to a function that is read here as well. */
const handedOn = (text: string) => [...text.matchAll(/\b(\w+)\((?=([^;]*))/g)].filter(([, inner, rest]) => bodies.has(inner) && /\b(?:pc|ic)\b/.test(rest));
/** Whether who comes to `to` has surely been at `from`: no block that holds `from` has ended, no other `case` has begun, and no `if` without braces stands in front of it. */
function isBehind(text: string, from: number, to: number) {
  if (/^\s*(?:if|else|for|while)\b(?! \((?:unlikely\()?$)/.test(text.slice(Math.max(...[...";{}"].map(sign => text.lastIndexOf(sign, from - 1))) + 1, from))) return false;
  let depth = 0;
  for (let i = from; i < to; i++) {
    if (text[i] === "{") depth++;
    else if (text[i] === "}" && --depth < 0) return false;
    else if (!depth && text.startsWith("case ", i)) return false;
  }
  return true;
}
/**
 * Whether a function has written the place wherever it ends, so that who has called it can fail in another way behind it. One that writes only where it fails itself, as
 * `t2_far_literal()` does, tells where its own failure was and nothing of a later one.
 */
const always = new Map<string, boolean>();
function writesAlways(name: string): boolean {
  if (!always.has(name)) {
    always.set(name, false);
    const text = bodies.get(name)!, at = [...text.matchAll(/\bAFTER\(|->cur_pc = /g)].map(it => it.index);
    for (const call of handedOn(text)) if (writesAlways(call[1])) at.push(call.index);
    const ends = [...text.matchAll(/\breturn\b[^;]*;/g)].map(it => it.index + it[0].length);
    always.set(name, (ends.length ? ends : [text.length]).every(end => at.some(from => from < end && isBehind(text, from, end - 1))));
  }
  return always.get(name)!;
}
/** Whether a function has written the place on each way out that may say "exception". What it says otherwise is kept in `unwritten`. */
function saysWhere(name: string): boolean {
  if (!unwritten.has(name)) {
    const text = bodies.get(name)!, ways: string[] = [];
    unwritten.set(name, ways);
    const at = [...text.matchAll(writes)].map(it => it.index);
    for (const call of handedOn(text)) if (writesAlways(call[1])) at.push(call.index);
    for (const way of text.matchAll(/\breturn ([^;]*);/g)) {
      if (/^(?:(?:0|2|false|true|JS_UNDEFINED|JS_FALSE|JS_TRUE)$|js_dup\()/.test(way[1]) || way[1].search(writes) >= 0) continue;
      const inner = handedOn(way[1]);
      if ((inner.length && inner.every(call => saysWhere(call[1]))) || at.some(from => from < way.index && isBehind(text, from, way.index))) continue;
      ways.push(way[1].replace(/\s+/g, " "));
    }
  }
  const count = unwritten.get(name)!.length;
  return !count || table.has(`${name}() ${count}`);
}
let called = 0;
function hasToSayWhere(name: string, where: string) {
  called++;
  if (!bodies.has(name)) problems.push(`${name}(), ${where}: its text is not found`);
  else if (!saysWhere(name)) problems.push(`${name}(), ${where}, can say "exception" and has not written where the frame is on ${unwritten.get(name)!.length} ways out: return ${unwritten.get(name)!.join("; return ")}`);
}
for (const [, result, name] of read("jit/t2_far.h").matchAll(/^extern (.*?)\bT2_FAR_(\w+)\(/gm)) if (result.trim() !== "void" && bodies.has(name)) hasToSayWhere(name, "an operation");
for (const name of bodies.keys()) if (name.startsWith("t2h_")) hasToSayWhere(name, "a helper");

const notes = /\bj2_note_(?:position|place)\(|offsetof\(JSStackFrame, cur_pc\)/;
const compiler = read("jit2/operations.h");
let exits = 0;
for (const [name, text] of bodies) {
  const isBefore = (end: number) => end < 0 || (text.search(notes) >= 0 && text.search(notes) < end);
  if (name !== "j2_ask_thrown" && !isBefore(text.indexOf("j2_ask_thrown("))) problems.push(`${name}() calls j2_ask_thrown() and has not noted the place`);
  const end = text.indexOf("j2_exit_thrown(");
  if (end < 0 || /^j2_(?:exit|ask)_thrown$/.test(name)) continue;
  exits++;
  if (isBefore(end)) continue;
  const inner = [...text.matchAll(/b2_address\(b, (.*?)\),/g)].flatMap(it => it[1].match(/\b(?:j2_|t2_far_)\w+\b(?!\(|->)/g) ?? []);
  for (const one of inner) hasToSayWhere(one, `from ${name}`);
  if (!inner.length && name !== "j2_give_answer") problems.push(`${name}() makes an exit after an exception and has not noted the place`);
}
for (const [, name] of compiler.matchAll(/\bj2_(?:read_all|give_answer)\(j, (j2_\w+)/g)) hasToSayWhere(name, "which gives an answer to compiled code");
for (const [name, why] of table) if (name.includes("()")) for (const [, inner] of why.matchAll(/`(\w+)\(\)`/g)) hasToSayWhere(inner, `which the reason of ${name} in positions.tsv leans on`);
for (const name of table.keys()) if (/\(\) \d+$/.test(name) && `${name.split("(")[0]}() ${unwritten.get(name.split("(")[0])?.length}` !== name) problems.push(`positions.tsv: ${name} needs no reason any more`);
if (called < 80 || exits < 8) problems.push(`only ${called} functions that can throw and ${exits} places with an exit after an exception are found: the text looks different now`);

for (const [name, places] of [...found].sort(([a], [b]) => (a < b ? -1 : 1))) {
  if (process.argv.includes("--found")) console.log(`${name}\t${table.get(name) ?? "-"}\n  ${places.join("; ")}`);
  if (!table.has(name)) problems.push(`${name}() is called before the frame says where it is, and is not in tests/positions.tsv: ${places.join("; ")}`);
}
for (const name of table.keys()) if (!name.includes("()") && !found.has(name)) problems.push(`positions.tsv: nobody calls ${name}() like this any more`);
if (instructions < 200 || helpers < 40 || operations < 20) problems.push(`only ${instructions} instructions, ${helpers} helpers and ${operations} operations are found: the text looks different now`);

if (problems.length) {
  console.error(problems.join("\n"));
  process.exit(1);
}
console.log(`positions: ${instructions} instructions, ${helpers} helpers and ${operations} operations say where they are before anybody can ask, ${[...table.keys()].filter(name => !name.includes("()")).length} functions never ask, ${called} that can throw have said it by then`);
