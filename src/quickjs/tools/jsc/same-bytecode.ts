/// Our bytecode beside the text of the stock bun, function by function. same-bytecode.ts <file with functions, or a .js file of a package> [how many]
/// Each function is a program of its own, called once without arguments: the stock bun prints a function only when it is called, and what is missing around it is a global for both.
import { existsSync, readFileSync, writeFileSync } from "fs";
import { words, write } from "./reduce";
type Row = { op: string; rest: string; at: number };
type Code = { title: string; depth: number; rows: Row[]; variables: number; registers: number; handlers: string[] };
const work = process.env.W!, core = process.env.CORE!;

/// Every `function` with a body in a text, also those inside of others. A text that a regular expression confuses gives a function that does not parse, and is not counted.
export function functionsOf(text: string): string[] {
  const all = words(text), found = new Set<string>();
  all.forEach((word, i) => {
    if (word.text !== "function") return;
    let k = i + 1;
    if (all[k]?.text === "*") k++;
    if (all[k]?.kind === "name") k++;
    if (all[k]?.text !== "(" || all[k].mate < 0) return;
    k = all[k].mate + 1;
    if (all[k]?.text !== "{" || all[k].mate < 0) return;
    const from = all[i - 1]?.text === "async" ? i - 1 : i;
    found.add(write(all.slice(from, all[k].mate + 1)));
  });
  return [...found];
}

/// What may differ, each with its reason. A line is compared behind all of them.
export const allowed: [string, (line: string) => string][] = [
  ["numbers of profiles count what each engine profiles", line => line.replace(/, \w*[pP]rofile(Index)?:\d+/g, "")],
  ["the place of a constant in its list", line => line.replace(/\(const\d+\)/g, "").replace(/, StructureID: \d+/g, "")],
  ["the place of a name in its list", line => line.replace(/\b(var|identifier|property):\d+(?=,|$)/g, "$1:n")],
  ["a number of ours, or the cell of the stock bun, for the constants of linking and for the functions of the library", line => line.replace(/(specialPointer|callee):(Int32: \d+|Cell: .*?|Object: .*?|String.*?)(?=, (targetLabel|argc|argv):|$)/g, "$1:constant")],
  ["whether the text of a message is an atom", line => line.replace(/message:String( \(atomic\))?/, "message:String")],
  ["a table or a name as a cell", line => line.replace(/:(Cell: |RegExp: \/).*?(?=, \w+:|$)/g, ":cell")],
  ["what linking writes, and addresses", line => line.replace(/, (resolveType|localScopeDepth|offset|symbolTableOrScopeDepth):\w+/g, "").replace(/getPutInfo:\d+<([^>]*)>/g, (_, words) => "getPutInfo:<" + words.replace(/\|?(GlobalProperty|GlobalVar|GlobalLexicalVar|ClosureVar|Dynamic|UnresolvedProperty|GlobalPropertyWithVarInjectionChecks)/g, "") + ">").replace(/0x[0-9a-f]+/g, "")],
];
/// 1.N1's dumper prints strict for sloppy and the other way round; every tier reads the operand rightly.
const turned = (line: string) => line.replace(/ecmaMode:(Not)?StrictMode/g, (_, not) => `ecmaMode:${not ? "" : "Not"}StrictMode`);
/// Steps in which a function is compared: the first at which both texts are the same says what differs.
export const steps: [string, (rows: Row[]) => Row[]][] = [
  ["the same", rows => rows],
  ["operand types of arithmetic", rows => rows.map(row => ({ ...row, rest: row.rest.replace(/OperandTypes\(\d+, \d+\)|operandType:\S+/g, "") }))],
  ["numbers of registers", rows => { const names = new Map<string, string>(); return steps[1][1](rows).map(row => ({ ...row, rest: row.rest.replace(/\bloc(\d+)\b|argv:\d+|stackOffset:\d+/g, all => { if (/^(argv|stack)/.test(all)) return "frame"; if (!names.has(all)) names.set(all, "t" + names.size); return names.get(all)!; }) })); }],
  ["distances of jumps", rows => steps[2][1](rows).map(row => ({ ...row, rest: row.rest.replace(/targetLabel:#?-?\d+(\(->\d+\))?/g, "") }))],
  ["copies between registers", rows => steps[3][1](rows.filter(row => row.op !== "mov").map(row => ({ ...row, rest: row.rest.replace(/\b(loc|arg)\d+\b/g, "r") })))],
  ["operands that say how", rows => rows.filter(row => row.op !== "mov").map(row => ({ ...row, rest: "" }))],
];
const plain = (line: string) => allowed.reduce((now, [, rule]) => rule(now), line);

function read(text: string, isOurs: boolean): Map<number, Code[]> {
  const programs = new Map<number, Code[]>();
  let now: Code[] | undefined, code: Code | undefined, isHandlers = false;
  for (const line of text.split("\n")) {
    const head = isOurs ? /^@@ (-?\d+) (\d+) (\d+) (.*?)#: (.*)$/.exec(line) : /^(\S*?)#\w+:\[0x\w+->0x\w+, (\w+), .*?\]: (.*)$/.exec(line);
    if (head) {
      const title = isOurs ? head[4] : head[1], numbers = head[isOurs ? 5 : 3], mark = /^mark_(\d+)$/.exec(title);
      code = undefined;
      isHandlers = false;
      if (mark) {
        now = [];
        programs.set(+mark[1], now);
      } else if (now && !/^<|^\[|^\/|Eval|Module|Program/.test(isOurs ? title : title + head[2]) && (!isOurs || head[1] !== "0")) {
        code = { title, depth: isOurs ? +head[1] + 100 * +head[3] : 1, rows: [], handlers: [], variables: +(/(\d+) variable/.exec(numbers)?.[1] ?? -1), registers: +(/(\d+) callee register/.exec(numbers)?.[1] ?? -1) };
        now.push(code);
      }
      continue;
    }
    if (!code) continue;
    const row = /^\[\s*(\d+)\] (\S+)\s*(.*)$/.exec(line);
    if (row) code.rows.push({ at: +row[1], op: row[2], rest: plain(isOurs ? turned(row[3].trim()) : row[3].trim()) });
    else if (/^Exception Handlers/.test(line)) isHandlers = true;
    else if (!line.trim()) isHandlers = false;
    else if (isHandlers) code.handlers.push(line.trim());
  }
  return programs;
}

const [file, most] = process.argv.slice(2);
/// The text of the stock bun is kept under the name of the list and made again only when the list changes.
const tag = (file ?? "").split("/").pop()!.replace(/\W/g, "_");
/// What stands in one text only and has a reason. The register that a name's scope lies in is `this` of the call in JavaScriptCore; quickjs-ng has no proxy in front of the global object, so a strict
/// function would see the global object there, and ours writes undefined over it. A jump is compared by the place in the list where it leads, so that such an instruction moves nothing.
export function level(code: Code): Code {
  const isScope = (row: Row, i: number) => {
    const to = row.op === "mov" && /^dst:(loc\d+), src:Undefined$/.exec(row.rest)?.[1];
    if (!to) return false;
    for (let k = i; k--; ) if (code.rows[k].rest.startsWith(`dst:${to},`)) return code.rows[k].op === "resolve_scope" && code.rows[k + 1].op === "get_from_scope";
    return false;
  };
  const targets = new Set(code.rows.map(row => { const by = /targetLabel:(-?\d+)/.exec(row.rest); return by ? row.at + +by[1] : -1; }));
  /// The stock bun ends the text with a return where the program does not end with one, also if no way leads there.
  const isNeverReached = (row: Row, i: number) => row.op === "ret" && /Undefined/.test(row.rest) && i > 0 && /^(ret|throw|\**jmp)$/.test(code.rows[i - 1].op) && !targets.has(row.at);
  const rows = code.rows.filter((row, i) => !isScope(row, i) && !isNeverReached(row, i)), place = (at: number) => { const i = rows.findIndex(row => row.at >= at); return i < 0 ? rows.length : i; };
  return { ...code, rows: rows.map(row => ({ ...row, op: row.op.replace(/^\*+/, ""), rest: row.rest.replace(/targetLabel:(-?\d+)(\(->\d+\))?/g, (_, by) => `targetLabel:#${place(row.at + +by)}`) })) };
}
/// The first place where two functions part: which instruction, and both lines. Undefined: the same.
export function parting(ours: Code, stock: Code): { at: number; ours: string; stock: string } | undefined {
  const step = steps.findIndex(([, rule]) => { const [a, b] = [rule(ours.rows), rule(stock.rows)]; return a.length === b.length && a.every((row, i) => row.op === b[i].op && row.rest === b[i].rest); });
  if (step > 0) return { at: -2, ours: steps[step][0], stock: "" };
  if (step < 0) { const [a, b] = [steps[5][1](ours.rows), steps[5][1](stock.rows)], i = a.findIndex((row, i) => row.op !== b[i]?.op); return { at: i, ours: (a[i]?.op ?? "end") + " ", stock: (b[i < 0 ? a.length : i]?.op ?? "end") + " " }; }
  const line = (row?: Row) => (row ? `${row.op} ${row.rest}` : "the end");
  for (let i = 0; i < Math.max(ours.rows.length, stock.rows.length); i++) if (line(ours.rows[i]) !== line(stock.rows[i])) return { at: i, ours: line(ours.rows[i]), stock: line(stock.rows[i]) };
  if (ours.variables !== stock.variables) return { at: -1, ours: `${ours.variables} variables`, stock: `${stock.variables} variables` };
  if (ours.registers !== stock.registers) return { at: -1, ours: `${ours.registers} registers`, stock: `${stock.registers} registers` };
  if (ours.handlers.join() !== stock.handlers.join()) return { at: -1, ours: "handlers " + ours.handlers.join("; "), stock: "handlers " + stock.handlers.join("; ") };
}
if (import.meta.main) {
  const text = readFileSync(file, "utf8"), wanted = (/\.[cm]?js$/.test(file) ? functionsOf(text) : text.split("\n").filter(Boolean)).slice(0, +(most ?? 1e9));
  const parses = (each: string) => { try { new Function(`(${each})`); return true; } catch { return false; } };
  const flat = wanted.map(each => each.replaceAll("\n", " ")).filter(parses);
  writeFileSync(`${work}/same.js`, `const list=require("fs").readFileSync("${work}/same.list","utf8").split("\\n").filter(Boolean);for(const each of list){try{(0,eval)(each)}catch(e){}}`);
  const own = (each: string) => /^(?:async )?function\s*\*?\s*([\w$]+)/.exec(each)?.[1];
  const programs = flat.map((each, i) => `(function mark_${i}(){})();${own(each) ? `${each}var F_=${own(each)}` : `var F_=(${each})`};try{var R_=F_();if(R_&&R_.next)R_.next()}catch(e){}`);
  const listed = programs.join("\n") + "\n", kept = `${work}/stock.${tag}`;
  const isKept = existsSync(`${kept}.list`) && readFileSync(`${kept}.list`, "utf8") === listed && existsSync(kept);
  writeFileSync(`${work}/same.list`, listed);
  writeFileSync(`${work}/same.whole`, programs.map(each => each.replace(/;try\{var R_=.*$/, ";")).join("\n"));
  writeFileSync(`${work}/same.one`, "@same.whole\n");
  const env = { ...process.env, LIMIT_SECONDS: "40" } as Record<string, string>;
  if (!isKept) {
  const stock = Bun.spawnSync(["limited", "run", "bun", `${work}/same.js`], { env: { ...env, BUN_JSC_dumpGeneratedBytecodes: "1", BUN_JSC_useJIT: "0" }, maxBuffer: 1 << 30 });
  writeFileSync(kept, Buffer.concat([stock.stdout, stock.stderr]));
  writeFileSync(`${kept}.list`, listed);
  }
  const oursFile = `${work}/ours.${tag}`;
  writeFileSync(oursFile, "");
  const run = Bun.spawnSync(["limited", "run", core, "batch", "whole", `${work}/same.one`], { env: { ...env, DUMP: oursFile, SECONDS_EACH: "30" }, maxBuffer: 1 << 30 });
  const ours = read(readFileSync(oursFile, "utf8"), true), theirs = read(readFileSync(kept, "utf8"), false), rows: string[] = [], count = new Map<string, number>();
  let compared = 0, same = 0;
  flat.forEach((each, i) => {
    const own = ours.get(i)?.find(code => code.depth === 1), other = theirs.get(i)?.[0], a = own && level(own), b = other && level(other);
    if (!a || !b) return void count.set(a ? "not called in the bun" : "not generated by us", (count.get(a ? "not called in the bun" : "not generated by us") ?? 0) + 1);
    compared++;
    const found = parting(a, b);
    if (!found) return void same++;
    const kind = found.at === -2 ? "only " + found.ours : `${found.ours.split(" ")[0]} / ${found.stock.split(" ")[0]}`;
    count.set(kind, (count.get(kind) ?? 0) + 1);
    rows.push(`${i}\t${kind}\t${found.at}\t${found.ours}\t${found.stock}\t${each}`);
  });
  writeFileSync(`${work}/bad.${tag}`, rows.join("\n") + "\n");
  console.log(`${wanted.length} functions, ${flat.length} parse, ${compared} compared, ${same} the same`, run.stdout.toString().split("\n")[0].slice(0, 100));
  for (const [kind, n] of [...count].sort((a, b) => b[1] - a[1]).slice(0, 25)) console.log(String(n).padStart(6), kind);
}
export { read, plain, type Code, type Row };
