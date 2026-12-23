/**
 * Checks `glue/asked.tsv`, the names that native code asks JavaScript for, against the source.
 *
 * A relocation shows which function calls which, but not which row of a table or which built-in
 * module a name stands for. Whoever cuts a program to what it uses reads those names from the table:
 *
 * - `always`: every program keeps the rows of the name (`w:x` any property, `p:process.x`, `g:x`).
 * - `named`: native code asks for it only on the way from something that the program names.
 * - `loads`: a built-in module or function that native code loads by this name. It stays while the
 *   code that says the name stays.
 * - `mentions`: the text says the name of a built-in module and loads nothing.
 * - `given`: a function (`file:function`) that loads by a name that it gets from JavaScript or from
 *   a table, which whoever cuts reads by itself.
 *
 * A name that this script finds and the table does not have is an error.
 *
 * `bun src/quickjs/tests/asked.ts` checks, `--found` prints what the source asks for.
 */
import { readdirSync, readFileSync } from "node:fs";
import { join, relative } from "node:path";

const quickjs = join(import.meta.dir, "..");
const src = join(quickjs, "..");
const kinds = ["always", "named", "loads", "mentions", "given"];

const table = new Map<string, string>();
const problems: string[] = [];
for (const line of readFileSync(join(quickjs, "glue/asked.tsv"), "utf8").split("\n").slice(1)) {
  if (!line) continue;
  const [kind, name] = line.split("\t");
  if (!kinds.includes(kind) || !name) problems.push(`asked.tsv: not a row: ${line}`);
  else if (table.has(name)) problems.push(`asked.tsv: twice: ${name}`);
  else table.set(name, kind);
}

const found = new Map<string, string>();
function ask(name: string, wanted: string[], where: string) {
  if (!found.has(name)) found.set(name, where);
  const kind = table.get(name);
  if (!kind || !wanted.includes(kind))
    problems.push(`${where}: asks for ${name}, which asked.tsv does not list as ${wanted.join(" or ")}`);
}
const row = ["always", "named"];

/** The C text without comments, with every string literal left as it is. */
function code(text: string) {
  return text.replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\/|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')/g, (all, literal) =>
    literal ?? all.replace(/[^\n]/g, " "),
  );
}

const cFiles = [
  ...readdirSync(join(quickjs, "glue"))
    .filter(name => /\.[ch]$/.test(name))
    .map(name => join(quickjs, "glue", name)),
  join(quickjs, "core.c"),
  join(quickjs, "lokma.c"),
].map(path => ({ path: relative(src, path), text: code(readFileSync(path, "utf8")) }));
const engine = ["quickjs.c"].map(name => ({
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

const holders = new Map([
  ["process", "p:process."],
  ["bun", "p:Bun."],
  ["bun_object", "p:Bun."],
  ["ctx->global_obj", "g:"],
  ["global", "g:"],
  ["global_obj", "g:"],
]);
for (const file of cFiles) {
  for (const read of file.text.matchAll(/\bJS_(?:Get|Has)PropertyStr\(\s*\w+,\s*([\w>-]+),\s*"(\w+)"/g)) {
    const holder = holders.get(read[1]);
    if (holder) ask(holder + read[2], row, at(file, read.index));
  }
}

for (const entry of readdirSync(src, { recursive: true, encoding: "utf8" })) {
  if (!entry.endsWith(".rs") || entry.startsWith("aot/") || entry.startsWith("sema/")) continue;
  const file = { path: entry, text: readFileSync(join(src, entry), "utf8") };
  for (const read of file.text.matchAll(
    /\b(process|bun_object|global(?:_this)?)(?:\.to_js(?:_value)?\(\))?\s*\.\s*(?:get|get_own|get_stringish|get_truthy|get_function)\(\s*[\w.()&]+,\s*b?"(\w+)"/g,
  ))
    ask((holders.get(read[1]) ?? "g:") + read[2], row, at(file, read.index));
}

const modules = new Set<string>();
const functions = new Set<string>();
for (const entry of readdirSync(join(src, "js"), { recursive: true, encoding: "utf8" })) {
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

const loaders = new Map<string, number>([
  ["lk_builtin_module_id", 0],
  ["lk_builtin_function", 1],
]);
for (let grew = true; grew; ) {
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
        const literal = /^((?:"[^"]*"\s*)+)$/.exec(inner);
        const variable = /^(\w+)(?:\[[^\]]*\])?$/.exec(inner)?.[1];
        const initial =
          variable &&
          (new RegExp(`\\b${variable}(?:\\[\\w*\\])*\\s*=\\s*(\\{[^;]*\\}|"[^"]*")\\s*;`).exec(f.body)?.[1] ??
            new RegExp(`^static[^\\n;=]*\\b${variable}(?:\\[\\w*\\])*\\s*=\\s*(\\{[^;]*\\}|"[^"]*")\\s*;`, "m").exec(
              f.file.text,
            )?.[1]);
        const names = literal ? [literal[1]] : initial ? [...initial.matchAll(/"[^"]*"/g)].map(m => m[0]) : [];
        for (const name of names.map(n => n.replaceAll(/"\s*"/g, "").slice(1, -1))) {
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
