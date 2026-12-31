/**
 * Checks `glue/asked.tsv`, the names that native code asks JavaScript for, against the source.
 *
 * A relocation shows which function calls which, but not which row of a table or which built-in
 * module a name stands for. Whoever cuts a program to what it uses reads those names from the table:
 *
 * - `always`: every program keeps the rows of the name (`w:x` any property, `p:process.x`, `g:x`).
 * - `named`: native code asks for it only on the way from something that the program names. For a global and for what is
 *   read from `process` or `Bun`, the third column has the words that lead there, as `scripts/build/lokma/cut-rules.ts`
 *   describes them: with one of them the name stays. `-`: no program that is cut gets there, or the asker does without it.
 * - `loads`: a built-in module or function that native code loads by this name. It stays while the
 *   code that says the name stays.
 * - `mentions`: the text says the name of a built-in module and loads nothing.
 * - `given`: a function (`file:function`) that loads, or reads from `process`, `Bun` or the global
 *   object, by a name that it gets from JavaScript or from a table, which whoever cuts reads by
 *   itself.
 *
 * A name that this script finds and the table does not have is an error.
 *
 * `glue/reads.tsv` answers for every other property that native code reads by a text: file by file, which names, what the
 * object is, and why no cut can have taken the name away from it. Somebody has read each of them. The kinds:
 *
 * - `asked`: the object can be one of ours, and the name is in `glue/asked.tsv`.
 * - `options`: the program writes the object for this call.
 * - `any`: the object is a value of the program, which the name is only tried on.
 * - `ours`: native code or `src/js` has made the object, and the name is a field or something that always stays.
 * - `gone`: no program that is cut has this code.
 *
 * A read that is not in it is an error, and so is a row for something that nobody reads any more.
 *
 * `bun src/quickjs/tests/asked.ts` checks, `--found` prints what the source asks for.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join, relative } from "node:path";
import { pieces } from "../tools/engine-join.ts";

const quickjs = join(import.meta.dir, "..");
const src = join(quickjs, "..");
const withSlashes = (path: string) => path.replaceAll("\\", "/");
const kinds = ["always", "named", "loads", "mentions", "given"];

const table = new Map<string, string>();
const problems: string[] = [];
for (const line of readFileSync(join(quickjs, "glue/asked.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [kind, name, by] = line.split("\t");
  const needsWay = kind === "named" && /^[gip]:/.test(name ?? "");
  const canHaveWay = kind === "named" && /^w:/.test(name ?? "");
  const isWay = /^(-|[a-z]+:\S+( [a-z]+:\S+)*)$/.test(by ?? "");
  if (!kinds.includes(kind) || !name) problems.push(`asked.tsv: not a row: ${line}`);
  else if (needsWay || (canHaveWay && by !== undefined) ? !isWay : by !== undefined)
    problems.push(`asked.tsv: ${name} ${needsWay ? "does not say what leads there" : "has a third column"}`);
  else if (table.has(name)) problems.push(`asked.tsv: twice: ${name}`);
  else table.set(name, kind);
}

/** The modules that native code makes. The words of a program bring them, so a row `named` with `i:` answers for one. */
const natives = new Set<string>();
const found = new Map<string, string>();
function ask(name: string, wanted: string[], where: string) {
  if (!found.has(name)) found.set(name, where);
  const kind = table.get(name);
  if (natives.has(name) && table.has(`i:${name.replace(/^node:/, "")}`)) return;
  if (!kind || !wanted.includes(kind))
    problems.push(`${where}: asks for ${name}, which asked.tsv does not list as ${wanted.join(" or ")}`);
}
const row = ["always", "named"];

/** The C text without comments, with every string literal left as it is. */
function code(text: string) {
  return text.replace(
    /\/\/[^\n]*|\/\*[\s\S]*?\*\/|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')/g,
    (all, literal) => literal ?? all.replace(/[^\n]/g, " "),
  );
}

const cFiles = [
  ...readdirSync(join(quickjs, "glue"))
    .filter(name => /\.[ch]$/.test(name))
    .map(name => join(quickjs, "glue", name)),
  join(quickjs, "core.c"),
  join(quickjs, "lokma.c"),
].map(path => ({ path: withSlashes(relative(src, path)), text: code(readFileSync(path, "utf8")) }));
const engine = ["quickjs.c", ...pieces().map(({ file }) => file)].map(name => ({
  path: `quickjs/engine/${name}`,
  text: code(readFileSync(join(quickjs, "engine", name), "utf8")),
}));

const at = (file: { path: string; text: string }, index: number) =>
  `src/${file.path}:${file.text.slice(0, index).split("\n").length}`;

for (const file of [...cFiles, ...engine]) {
  for (const call of file.text.matchAll(
    /\bJS_(?:Invoke|InvokeFree|GetProperty|HasProperty|GetPropertyInternal)\((?:[^;()]|\((?:[^()]|\([^()]*\))*\))*?JS_ATOM_(\w+)/g,
  ))
    ask(`w:${call[1]}`, row, at(file, call.index));
}

/** The arguments of the call that opens at `open`, or of the parameter list. */
function list(text: string, open: number) {
  const parts: string[] = [];
  let depth = 0;
  let start = open + 1;
  for (let i = open; i < text.length; i++) {
    const c = text[i];
    if (c === '"' || c === "'") {
      for (i++; text[i] !== c; i++) if (text[i] === "\\") i++;
    } else if (c === "(" || c === "[" || c === "{") depth++;
    else if (c === ")" || c === "]" || c === "}") {
      if (--depth === 0) return [...parts, text.slice(start, i).trim()];
    } else if (c === "," && depth === 1) {
      parts.push(text.slice(start, i).trim());
      start = i + 1;
    }
  }
  return parts;
}

type Function = { name: string; parameters: string[]; body: string; from: number; file: (typeof cFiles)[number] };
const bodies: Function[] = [];
for (const file of cFiles) {
  for (const head of file.text.matchAll(/^(?:#define +(\w+)\(|(?!#|typedef)[A-Za-z_][^\n;=(]*?\b(\w+)\()/gm)) {
    const open = head.index + head[0].length - 1;
    const parameters = list(file.text, open).map(p => /(\w+)\s*(?:\[\w*\])?$/.exec(p)?.[1] ?? "");
    let end = open;
    if (head[1]) {
      const rest = /(?:[^\n]*\\\n)*[^\n]*/.exec(file.text.slice(open))![0];
      end = open + rest.length;
    } else {
      const brace = file.text.indexOf("{", open);
      const semicolon = file.text.indexOf(";", open);
      if (brace < 0 || (semicolon >= 0 && semicolon < brace)) continue;
      end = file.text.indexOf("\n}", brace);
    }
    bodies.push({ name: head[1] ?? head[2], parameters, body: file.text.slice(open, end), from: open, file });
  }
}

/**
 * The string literals that `argument` is, or that the variable or array that it names in `f` starts with. None if a part
 * of that array is no literal.
 */
function written(argument: string, f: Function) {
  const literal = /^((?:"[^"]*"\s*)+)$/.exec(argument);
  const variable = /^(\w+)(?:\[[^\]]*\])?$/.exec(argument)?.[1];
  const initial =
    variable &&
    (new RegExp(`\\b${variable}(?:\\[\\w*\\])*\\s*=\\s*(\\{[^;]*\\}|"[^"]*")\\s*;`).exec(f.body)?.[1] ??
      new RegExp(`^static[^\\n;=]*\\b${variable}(?:\\[\\w*\\])*\\s*=\\s*(\\{[^;]*\\}|"[^"]*")\\s*;`, "m").exec(
        f.file.text,
      )?.[1]);
  if (initial && /\w/.test(initial.replace(/"[^"]*"|\[\w+\]\s*=/g, ""))) return [];
  const names = literal ? [literal[1]] : initial ? [...initial.matchAll(/"[^"]*"/g)].map(m => m[0]) : [];
  return names.map(n => n.replaceAll(/"\s*"/g, "").slice(1, -1));
}

/** Every name that `argument`, written in `f`, can be, or `undefined` if the source does not say. */
function namesOf(argument: string, f: Function, seen = new Set<string>()): string[] | undefined {
  const place = f.parameters.indexOf(argument);
  if (place < 0) {
    const names = written(argument, f);
    return names.length ? names : undefined;
  }
  if (seen.has(f.name)) return [];
  seen.add(f.name);
  const names: string[] = [];
  let calls = 0;
  for (const caller of bodies) {
    for (const call of caller.body.matchAll(new RegExp(`\\b${f.name}\\(`, "g"))) {
      calls++;
      const passed = namesOf(list(caller.body, call.index + call[0].length - 1)[place] ?? "", caller, seen);
      if (!passed) return;
      names.push(...passed);
    }
  }
  return calls ? names : undefined;
}

const holders = new Map([
  ["process", "p:process."],
  ["bun", "p:Bun."],
  ["bun_object", "p:Bun."],
  ["ctx->global_obj", "g:"],
  ["global", "g:"],
  ["global_obj", "g:"],
]);
const realms = new Map([
  ["LK_REALM_PROCESS", "p:process."],
  ["LK_REALM_BUN", "p:Bun."],
]);
const globals = new Map([
  ["process", "p:process."],
  ["Bun", "p:Bun."],
]);

/** The key of `holders` for the object that `expression`, written in `f`, is, if it is one of them. */
function holderOf(expression: string, f: Function, seen = new Set<string>()): string | undefined {
  const named = holders.get(expression) ?? (expression.endsWith("->global_obj") ? "g:" : undefined);
  if (named) return named;
  const key = `${f.name}:${expression}`;
  if (seen.has(key)) return;
  seen.add(key);
  if (/^\w+$/.test(expression)) {
    for (const assigned of f.body.matchAll(new RegExp(`\\b${expression}\\s*=(?!=)\\s*([^;]+);`, "g"))) {
      const holder = holderOf(assigned[1], f, seen);
      if (holder) return holder;
    }
    return;
  }
  const call = /^(\w+)\(/.exec(expression);
  if (!call) return;
  const passed = list(expression, call[0].length - 1);
  if (/^(lk_decode|lk_peek|lk_dup|lk_own|js_dup|vc)$/.test(call[1]))
    return holderOf(passed.at(-1)!.replace(/^&/, ""), f, seen);
  if (call[1] === "lk_realm_object") return realms.get(passed[1]);
  if (call[1] === "lk_builtins_natives") return "g:";
  if (/^JS_GetProperty(Str|Internal)?$/.test(call[1])) {
    if (holderOf(passed[1], f, seen) !== "g:") return;
    const atom = new RegExp(`\\b${passed[2]}\\s*=\\s*JS_NewAtom\\(\\w+,\\s*("\\w+")\\)`);
    return globals.get(written(atom.exec(f.body)?.[1] ?? passed[2], f)[0]);
  }
  for (const made of bodies.filter(b => b.name === call[1])) {
    for (const returned of made.body.matchAll(/\breturn\s+([^;]+);/g)) {
      const holder = holderOf(returned[1], made, seen);
      if (holder) return holder;
    }
  }
}

for (const file of cFiles) {
  for (const read of file.text.matchAll(/\bJS_(?:Get|Has)PropertyStr\(/g)) {
    const f = bodies.findLast(b => b.file === file && b.from <= read.index && read.index < b.from + b.body.length);
    if (!f) continue;
    const [, object, name] = list(file.text, read.index + read[0].length - 1);
    const holder = holderOf(object, f);
    if (!holder) continue;
    const names = namesOf(name, f);
    if (!names) ask(`${file.path.replace("quickjs/", "")}:${f.name}`, ["given"], at(file, read.index));
    for (const each of names ?? []) ask(holder + each, row, at(file, read.index));
  }
}

for (const entry of readdirSync(src, { recursive: true, encoding: "utf8" }).map(withSlashes)) {
  if (!entry.endsWith(".rs") || entry.startsWith("aot/") || entry.startsWith("sema/")) continue;
  const file = { path: entry, text: readFileSync(join(src, entry), "utf8").replace(/'[a-z_]+\b(?!')/g, "") };
  for (const read of file.text.matchAll(
    /\b(process|bun_object|global(?:_this)?)(?:\.to_js(?:_value)?\(\))?\s*\.\s*(?:get|get_own|get_stringish|get_truthy|get_function)\(/g,
  )) {
    const name = list(file.text, read.index + read[0].length - 1)[1];
    if (!name) continue;
    const holder = holders.get(read[1]) ?? "g:";
    const names = rustNames(name, file.text, read.index);
    if (!names) {
      const inside = [...file.text.slice(0, read.index).matchAll(/\bfn\s+(\w+)/g)].at(-1)?.[1];
      ask(`${file.path}:${inside}`, ["given"], at(file, read.index));
    }
    for (const each of names ?? []) ask(holder + each, row, at(file, read.index));
  }
}

/**
 * `namesOf` for Rust: a literal, or a parameter of a function or closure that the same file calls with literals.
 */
function rustNames(argument: string, text: string, index: number) {
  const literal = (it: string) => /^b?"([^"\\]+)"$/.exec(it)?.[1];
  if (literal(argument)) return [literal(argument)!];
  const definitions = text
    .slice(0, index)
    .matchAll(/\bfn\s+(\w+)(?:<[^()]*>)?\(|\blet\s+(\w+)\s*=\s*(?:move\s+)?\|([^|]*)\|/g);
  for (const definition of [...definitions].reverse()) {
    const parameters = definition[1]
      ? list(text, definition.index + definition[0].length - 1)
      : definition[3].split(",");
    const names = parameters.map(p => /^\s*(?:mut\s+)?&?(\w+)/.exec(p)?.[1]).filter(p => p !== "self");
    const place = names.indexOf(argument);
    if (place < 0) continue;
    const calls = [...text.matchAll(new RegExp(`(?<!\\bfn\\s+)\\b${definition[1] ?? definition[2]}\\(`, "g"))];
    const passed = calls.map(call => literal(list(text, call.index + call[0].length - 1)[place] ?? ""));
    return passed.length && passed.every(Boolean) ? (passed as string[]) : undefined;
  }
}

/** Calls that get the object as an argument: `member_if_present(global, process, b"stdin")`. */
for (const entry of readdirSync(src, { recursive: true, encoding: "utf8" }).map(withSlashes)) {
  if (!entry.endsWith(".rs") || entry.startsWith("aot/") || entry.startsWith("sema/")) continue;
  const text = readFileSync(join(src, entry), "utf8").replace(/\/\/[^\n]*/g, "");
  for (const read of text.matchAll(/\b\w+\(\s*&?(?:cx\.)?global(?:_this)?(?:\(\))?\s*,\s*&?(process|bun_object)\s*,\s*b?"([^"\\]+)"/g))
    ask(holders.get(read[1])! + read[2], row, at({ path: entry, text }, read.index));
}

const modules = new Set<string>();
const functions = new Set<string>();
for (const entry of readdirSync(join(src, "js"), { recursive: true, encoding: "utf8" }).map(withSlashes)) {
  const module = /^(node|bun|internal|thirdparty)\/(.+)\.[mc]?[tj]s$/.exec(entry);
  if (module) {
    const rest = module[2].replaceAll(".", "/");
    modules.add(module[1] === "thirdparty" ? rest : `${module[1]}:${rest}`);
  } else if (entry.startsWith("builtins/")) {
    for (const made of readFileSync(join(src, "js", entry), "utf8").matchAll(
      /^export (?:async )?function\*? +(\$?\w+)/gm,
    ))
      functions.add(made[1].replace(/^\$/, ""));
  }
}

for (const [, name] of readFileSync(join(src, "jsc/modules/NativeModuleList.h"), "utf8").matchAll(/\bmacro\("([^"]+)"_s/g))
  if (name!.includes(":")) {
    modules.add(name!);
    natives.add(name!);
  }

/** Every property that native code reads by a text, whatever the object is. */
const inRust = [
  /\.\s*(?:get|get_own|get_stringish|get_truthy|get_function|get_optional\w*|get_boolean\w*|get_array|get_object|get_if_property_exists\w*|get_own_truthy|has_property\w*)(?:::<[^>]*>)?\(\s*&?\w+(?:\.\w+(?:\(\))?)*\s*,\s*b?"([A-Za-z_$][\w$]*)"/g,
  /\b\w+\(\s*&?(?:cx\.)?global(?:_this|_object)?(?:\(\))?\s*,\s*&?\w+(?:\.\w+(?:\(\))?)*\s*,\s*b"([A-Za-z_$][\w$]*)"/g,
];
const reads = {
  c: [/\bJS_(?:Get|Has)PropertyStr\((?:[^;"()]|\((?:[^()"]|\([^()"]*\))*\))*?"([^"\\]+)"(?:\s*:\s*"([^"\\]+)")?/g],
  rs: [...inRust, /\bread\(b"([A-Za-z_$][\w$]*)"\)/g],
  others: inRust,
};
const answers = new Map<string, Set<string>>();
for (const line of readFileSync(join(quickjs, "glue/reads.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [file, kind, names, sentence, ...others] = line.split("\t");
  if (!["asked", "options", "any", "ours", "gone"].includes(kind ?? "") || !names || !sentence || others.length)
    problems.push(`reads.tsv: not a row: ${line}`);
  for (const name of names?.split(" ") ?? []) {
    const place = `${file} ${name}`;
    if (answers.has(place)) problems.push(`reads.tsv: twice: ${place}`);
    answers.set(place, new Set());
    const isAsked = ["w:", "g:", "p:process.", "p:Bun."].some(holder => table.has(holder + name));
    if (kind === "asked" && !isAsked) problems.push(`reads.tsv: ${place} is not in asked.tsv`);
  }
}
const rustFiles = readdirSync(src, { recursive: true, encoding: "utf8" })
  .map(withSlashes)
  .filter(entry => entry.endsWith(".rs") && !/^(aot|sema|react_compiler|cli)[/]/.test(entry))
  .map(path => ({ path, text: readFileSync(join(src, path), "utf8").replace(/\/\/[^\n]*/g, "") }));
const unanswered = new Map<string, string[]>();
for (const file of [...cFiles, ...rustFiles])
  for (const pattern of reads[file.path.endsWith(".rs") ? (/^(jsc|runtime)[/]/.test(file.path) ? "rs" : "others") : "c"])
    for (const read of file.text.matchAll(pattern))
      for (const name of [read[1], read[2]]) {
        if (name === undefined) continue;
        const answer = answers.get(`${file.path} ${name}`);
        if (answer) answer.add(name);
        else unanswered.set(file.path, [...(unanswered.get(file.path) ?? []), name]);
        if (!answer) problems.push(`${at(file, read.index)}: reads ${name}, and nobody has answered for it in reads.tsv`);
      }
for (const [place, seen] of answers) if (!seen.size) problems.push(`reads.tsv: nobody reads ${place} any more`);
if (process.argv.includes("--reads")) {
  for (const [path, names] of unanswered) console.log(`${path}\t${[...new Set(names)].join(" ")}`);
  process.exit(0);
}

const loaders = new Map<string, number>([
  ["lk_builtin_module_id", 0],
  ["lk_builtin_function", 1],
]);
for (let grew = true; grew;) {
  grew = false;
  for (const f of bodies) {
    for (const [loader, place] of loaders) {
      for (const call of f.body.matchAll(new RegExp(`\\b${loader}\\(`, "g"))) {
        if (call.index === 0) continue;
        const argument = list(f.body, call.index + call[0].length - 1)[place];
        if (argument === undefined || /^(const )?char\b/.test(argument)) continue;
        const where = at(f.file, f.from + call.index);
        const forwarded = f.parameters.indexOf(argument);
        if (forwarded >= 0) {
          if (!loaders.has(f.name)) {
            loaders.set(f.name, forwarded);
            grew = true;
          }
          continue;
        }
        const inner = /^\w+\(\s*\w+,\s*("[^"]*")\s*\)$/.exec(argument)?.[1] ?? argument;
        const names = written(inner, f);
        for (const name of names) {
          if (modules.has(name) || functions.has(name)) ask(name, ["loads"], where);
        }
        if (!names.length) ask(`${f.file.path.replace("quickjs/", "")}:${f.name}`, ["given"], where);
      }
    }
  }
}

for (const file of cFiles) {
  for (const literal of file.text.matchAll(/"((?:node|bun|internal):[\w/.-]*)"/g)) {
    const name = literal[1];
    if (name.endsWith("/"))
      for (const module of modules) {
        if (module.startsWith(name)) ask(module, ["loads"], at(file, literal.index));
      }
    else if (modules.has(name)) ask(name, ["loads", "mentions"], at(file, literal.index));
  }
}

if (process.argv.includes("--found")) {
  for (const [name, where] of [...found].sort()) console.log(`${table.get(name) ?? "-"}\t${name}\t${where}`);
  console.log([...loaders.keys()].sort().join(" "));
  process.exit(0);
}
for (const problem of [...new Set(problems)]) console.error(problem);
if (problems.length) process.exit(1);
console.log(`asked: ${found.size} names that native code asks for are in glue/asked.tsv (${table.size} rows)`);
