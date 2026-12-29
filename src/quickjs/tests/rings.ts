/**
 * The rings of the engine's graph of calls that nobody asks the stack in. See "Recursion in the engine" in `../README.md`.
 *
 *   bun rings.ts <directory for the IR> [--codegen <directory>] [--list] [--dump] [--edges <function>]
 *
 * The C of the engine, the JIT, WebAssembly and every unit is compiled to LLVM IR. A call through a pointer may reach what
 * is stored in the same field of the same struct (or passed on to it). A call is guarded when a question on the stack lies
 * on every way to it. What is left after the guarded calls and the calls of `rings.tsv` are taken out has to be free of
 * rings; a ring that is left is printed and the check fails. A row whose reason is a flag or a question that the tool
 * cannot follow names it in a fourth column: `function.field` for a field that the function reads and branches on,
 * `function()` for one that asks the stack. A row whose need is gone fails the check. A row with `-` for the callee takes
 * out no call: it names a question that only this tool holds, because no test reaches it.
 */
import { existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const argv = process.argv.slice(2);
const option = (name: string) => {
  const at = argv.indexOf(name);
  return at < 0 ? undefined : argv.splice(at, 2)[1];
};
const flag = (name: string) => {
  const at = argv.indexOf(name);
  if (at >= 0) argv.splice(at, 1);
  return at >= 0;
};
const codegen = option("--codegen");
const edgesOf = option("--edges");
const list = flag("--list");
const dump = flag("--dump");
const out = argv[0] ?? join(process.env.TMPDIR ?? "/tmp", "rings");
const engine = join(import.meta.dir, "..");

const asks = new Set(["js_check_stack_overflow", "js_check_native_recursion", "lre_check_stack_overflow", "next_token", "json_next_token", "js_parse_expect", "get_proxy_method", "lk_quadratic_work_is_too_deep", "async_func_resume"]);

function compile() {
  mkdirSync(out, { recursive: true });
  const units = readdirSync(join(engine, "glue")).filter(name => name.endsWith(".c")).sort();
  writeFileSync(join(out, "units.h"), units.map(name => `#include "glue/${name}"\n`).join(""));
  const sources = ["lokma.c", "regexp.c", "engine/libregexp.c", "engine/libunicode.c", "engine/dtoa.c"];
  return sources.map(source => {
    const ir = join(out, source.replace(/.*\//, "").replace(/\.c$/, ".ll"));
    const command = ["clang", "-S", "-emit-llvm", "-O0", "-fno-discard-value-names", "-std=gnu17", "-D_GNU_SOURCE", "-DLOKMA_WASM", "-funsigned-char", "-w"];
    if (source === "lokma.c") command.push("-DLOKMA_JIT", `-I${engine}`, `-I${out}`, ...(codegen ? [`-I${codegen}`] : []));
    const { exitCode, stderr } = Bun.spawnSync([...command, join(engine, source), "-o", ir], { stderr: "pipe" });
    if (exitCode) throw new Error(stderr.toString());
    return ir;
  });
}

type Call = { callee?: string; pointer?: string; isTail?: boolean; shape: string; args: string[]; result?: string; block: number; at: number };
type Fn = { name: string; shape: string; params: string[]; calls: Call[]; successors: number[][]; asked: [number, number][]; branchesOn: Set<string> };

const functions = new Map<string, Fn>();
const structs = new Map<string, string>();
const flows = new Map<string, Set<string>>();
const holds = new Map<string, Uint32Array>();
const numbered: string[] = [];
const numbers = new Map<string, number>();

function node(set: Map<string, Set<string>>, key: string) {
  let found = set.get(key);
  if (!found) set.set(key, (found = new Set()));
  return found;
}
function hold(key: string, name: string) {
  let bits = holds.get(key);
  if (!bits) holds.set(key, (bits = new Uint32Array((functions.size + 31) >>> 5)));
  const n = numbers.get(name)!;
  bits[n >>> 5]! |= 1 << (n & 31);
}
function held(key: string) {
  const names: string[] = [];
  holds.get(key)?.forEach((word, i) => {
    for (; word; word &= word - 1) names.push(numbered[i * 32 + 31 - Math.clz32(word & -word)]!);
  });
  return names;
}
const flow = (from: string, to: string) => {
  if (from) node(flows, from).add(to);
};

function split(text: string) {
  const parts: string[] = [];
  let depth = 0;
  let start = 0;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (c === '"') i = text.indexOf('"', i + 1);
    else if ("([{<".includes(c!)) depth++;
    else if (")]}>".includes(c!)) depth--;
    else if (c === "," && !depth) {
      parts.push(text.slice(start, i).trim());
      start = i + 1;
    }
  }
  parts.push(text.slice(start).trim());
  return parts.filter(Boolean);
}

function closing(text: string, open: number) {
  let depth = 0;
  for (let i = open; i < text.length; i++) {
    if (text[i] === '"') i = text.indexOf('"', i + 1);
    else if (text[i] === "(") depth++;
    else if (text[i] === ")" && !--depth) return i;
  }
  return text.length;
}

const padding = /^\[\d+ x i8\]$/;
const fieldsOf = (body: string) => split(body.replace(/^<?\{/, "").replace(/\}>?$/, ""));
const shaped = new Map<string, string[]>();

function elementOf(type: string, index: string): { type: string; key?: string } {
  if (type.startsWith("[")) return { type: type.slice(type.indexOf(" x ") + 3, -1) };
  const body = type.startsWith("%") ? structs.get(type) : type;
  if (!body) return { type: "" };
  const fields = fieldsOf(body);
  return { type: fields[+index] ?? "", key: `F:${type}:${index}` };
}

function keyOfElement(source: string, indices: string[], base: () => string) {
  let type = source;
  let key: string | undefined;
  for (const index of indices.slice(1)) {
    const next = elementOf(type, index);
    type = next.type;
    key = next.key ?? key;
  }
  if (type === "%union.JSCFunctionType" || source === "%union.JSCFunctionType") return "CFUNC";
  return key ?? base();
}

function functionsIn(text: string, module: (name: string) => string) {
  return [...text.matchAll(/@([\w.$]+)/g)].map(m => module(m[1]!)).filter(name => functions.has(name));
}

function initializer(name: string, text: string, module: (name: string) => string) {
  const typed = (type: string, value: string, key: string) => {
    if (value.startsWith("@")) {
      const target = module(value.slice(1));
      if (functions.has(target)) hold(key, target);
      return;
    }
    if (value.startsWith("{") || value.startsWith("<{")) {
      const inner = split(value.replace(/^<?\{/, "").replace(/\}>?$/, "")).map(typeAndValue);
      const fields = inner.filter(([t]) => !padding.test(t));
      const names = type.startsWith("%struct.") ? [type] : (shaped.get(fields.map(([t]) => t).join()) ?? []);
      inner.forEach(([t, v], i) => typed(t, v, type.startsWith("%struct.") ? `F:${type}:${i}` : key));
      if (!type.startsWith("%struct.")) {
        for (const name of names) {
          const positions = fieldsOf(structs.get(name)!).map((t, i) => [t, i] as const).filter(([t]) => !padding.test(t));
          fields.forEach(([t, v], i) => typed(t, v, `F:${name}:${positions[i]![1]}`));
        }
      }
    } else if (value.startsWith("[")) {
      for (const part of split(value.slice(1, -1))) {
        const [t, v] = typeAndValue(part);
        typed(t, v, key);
      }
    } else for (const target of functionsIn(value, module)) hold(key, target);
  };
  const [type, value] = typeAndValue(text);
  if (text.includes("%union.JSCFunctionType")) for (const target of functionsIn(text, module)) hold("CFUNC", target);
  typed(type, value.replace(/, (section|comdat|align|!).*$/, ""), `G:${name}`);
}

function typeAndValue(text: string): [string, string] {
  let end = 0;
  if ("[{<".includes(text[0]!)) {
    let depth = 0;
    for (; end < text.length; end++) {
      if ("[{<".includes(text[end]!)) depth++;
      else if ("]}>".includes(text[end]!) && !--depth) break;
    }
    end++;
  } else {
    end = text.indexOf(" ");
    if (end < 0) end = text.length;
  }
  return [text.slice(0, end), text.slice(end).trim()];
}

const shapeOf = (list: string[]) => list.map(p => p.split(" ")[0]).join(" ");

function read(files: string[]) {
  const modules = files.map(file => {
    const text = readFileSync(file, "utf8").split("\n");
    const prefix = file.replace(/.*\//, "").replace(/\.ll$/, "");
    const internal = new Set<string>();
    for (const line of text) {
      const m = /^(?:define (?:internal|private)[^@]*|)@([\w.$]+)(?: = (?:internal|private)|\()/.exec(line);
      if (m && (line.startsWith("@") || line.startsWith("define"))) internal.add(m[1]!);
    }
    const module = (name: string) => (internal.has(name) && prefix !== "lokma" ? `${prefix}:${name}` : name);
    for (const line of text) {
      const type = /^(%[\w.$]+) = type (.*)$/.exec(line);
      if (type) structs.set(type[1]!, type[2]!);
      const define = /^define [^@]*@([\w.$]+)\(/.exec(line);
      if (!define) continue;
      const open = line.indexOf("(", line.indexOf(`@${define[1]}`));
      const params = split(line.slice(open + 1, closing(line, open)));
      functions.set(module(define[1]!), { name: module(define[1]!), shape: shapeOf(params), params: params.map(p => p.split(" ").at(-1)!), calls: [], successors: [], asked: [], branchesOn: new Set() });
    }
    return { text, module };
  });
  for (const name of functions.keys()) numbers.set(name, numbered.push(name) - 1);
  for (const [name, body] of structs) {
    if (!name.startsWith("%struct.") || body === "opaque") continue;
    const shape = fieldsOf(body).filter(t => !padding.test(t)).join();
    (shaped.get(shape) ?? shaped.set(shape, []).get(shape)!).push(name);
  }
  for (const { text, module } of modules) {
    for (const line of text) {
      const global = /^@([\w.$]+) = .*?\b(?:global|constant) (.*)$/.exec(line);
      if (global) initializer(module(global[1]!), global[2]!, module);
    }
    for (let i = 0; i < text.length; i++) {
      const define = /^define [^@]*@([\w.$]+)\(/.exec(text[i]!);
      if (!define) continue;
      const fn = functions.get(module(define[1]!))!;
      const start = i + 1;
      while (text[i] !== "}") i++;
      flags(fn, text.slice(start, i));
      body(fn, text.slice(start, i), module);
    }
  }
}

function flags(fn: Fn, lines: string[]) {
  const from = new Map<string, string>();
  for (const line of lines) {
    const field = /^\s+(%([\w]+?)\d*) = getelementptr /.exec(line);
    if (field) from.set(field[1]!, field[2]!);
    else {
      const used = [...line.matchAll(/%[\w.$-]+/g)].map(m => m[0]);
      const result = /^\s+(%[\w.$-]+) = /.exec(line)?.[1];
      const flag = used.slice(result ? 1 : 0).map(name => from.get(name)).find(Boolean);
      if (!flag) continue;
      if (result) from.set(result, flag);
      else if (/^\s+(br i1|switch) /.test(line)) fn.branchesOn.add(flag);
    }
  }
}

function body(fn: Fn, lines: string[], module: (name: string) => string) {
  const local = (name: string) => `R:${fn.name}:${name}`;
  const value = (operand: string) => {
    if (operand.startsWith("%")) return local(operand);
    if (operand.startsWith("@")) {
      const name = module(operand.slice(1));
      if (!functions.has(name)) return "";
      hold(`C:${name}`, name);
      return `C:${name}`;
    }
    return "";
  };
  const address = new Map<string, string>();
  const source = new Map<string, string>();
  const slot = (operand: string): string => {
    if (operand.startsWith("@")) return `G:${module(operand.slice(1))}`;
    if (operand.startsWith("getelementptr")) {
      const parts = split(operand.slice(operand.indexOf("(") + 1, -1));
      return keyOfElement(parts[0]!, parts.slice(2).map(p => p.split(" ").at(-1)!), () => slot(parts[1]!.replace(/^ptr /, "")));
    }
    return address.get(operand) ?? `*${source.get(operand) ?? `${fn.name}:${operand}`}`;
  };
  const labels = new Map<string, number>([["entry", 0]]);
  const targets: string[][] = [[]];
  let block = 0;
  let open = "";
  const blockOf: number[] = [];
  lines.forEach((line, i) => {
    const label = /^([\w.$-]+|"[^"]*"):/.exec(line);
    if (label && label[1] !== "entry") {
      block = targets.length;
      targets.push([]);
      labels.set(label[1]!, block);
    }
    blockOf[i] = block;
    if (/^\s+(br|switch|indirectbr|callbr|invoke) /.test(line) || open) {
      for (const m of line.matchAll(/label %([\w.$-]+|"[^"]*")/g)) targets[block]!.push(m[1]!);
      if (line.endsWith("[")) open = "[";
      else if (/^\s+\]/.test(line)) open = "";
    }
  });
  fn.successors = targets.map(t => t.map(name => labels.get(name)!).filter(n => n !== undefined));

  lines.forEach((line, i) => {
    let m: RegExpExecArray | null;
    if ((m = /^\s+(%[\w.$-]+) = alloca (\S+?),?( |$)/.exec(line))) address.set(m[1]!, m[2] === "%union.JSCFunctionType" ? "CFUNC" : `A:${fn.name}:${m[1]}`);
    else if ((m = /^\s+(%[\w.$-]+) = getelementptr (?:inbounds |nuw |nusw |inrange\([^)]*\) )*(.*)$/.exec(line))) {
      const parts = split(m[2]!);
      const base = parts[1]!.replace(/^ptr /, "");
      address.set(m[1]!, keyOfElement(parts[0]!, parts.slice(2).filter(p => !p.startsWith("!")).map(p => p.split(" ").at(-1)!), () => slot(base)));
    }
  });
  for (const line of lines) {
    let m: RegExpExecArray | null;
    if ((m = /^\s+(%[\w.$-]+) = load (?:atomic |volatile )*ptr, ptr (getelementptr [^)]*\)|[%@][\w.$-]+)/.exec(line))) source.set(m[1]!, slot(m[2]!));
    else if ((m = /^\s+(%[\w.$-]+) = (?:tail )?call ptr [^@%]*?(?:\([^)]*\) )?(@[\w.$-]+)\(/.exec(line))) source.set(m[1]!, `RET:${module(m[2]!.slice(1))}`);
  }
  if (fn.name === "JS_CallInternal") {
    for (const label of ["restart", "enter", "exception"]) {
      const at = labels.get(label);
      if (at === undefined) throw new Error(`JS_CallInternal has no label \`${label}\`, which this check knows it by`);
      fn.asked.push([at, -1]);
    }
  }
  lines.forEach((line, i) => {
    let m: RegExpExecArray | null;
    if ((m = /^\s+(%[\w.$-]+) = load (?:atomic |volatile )*ptr, ptr (getelementptr [^)]*\)|[%@][\w.$-]+)/.exec(line))) flow(slot(m[2]!), local(m[1]!));
    else if ((m = /^\s+store (?:atomic |volatile )*ptr ([%@][\w.$-]+|null), ptr (getelementptr [^)]*\)|[%@][\w.$-]+)/.exec(line))) flow(value(m[1]!), slot(m[2]!));
    else if ((m = /^\s+(%[\w.$-]+) = phi ptr (.*)$/.exec(line))) {
      for (const incoming of m[2]!.matchAll(/\[ ([%@][\w.$-]+), /g)) flow(value(incoming[1]!), local(m[1]!));
    } else if ((m = /^\s+(%[\w.$-]+) = select .*?, ptr ([%@][\w.$-]+|null), ptr ([%@][\w.$-]+|null)/.exec(line))) {
      flow(value(m[2]!), local(m[1]!));
      flow(value(m[3]!), local(m[1]!));
    } else if ((m = /^\s+ret ptr ([%@][\w.$-]+)/.exec(line))) flow(value(m[1]!), `RET:${fn.name}`);
    if ((m = /^\s+(?:(%[\w.$-]+) = )?(?:tail |musttail |notail )?call [^@%]*?(?:\([^)]*\) )?([%@][\w.$-]+)\(/.exec(line))) {
      const open = line.indexOf("(", line.indexOf(m[2]!, m.index));
      const passed = split(line.slice(open + 1, closing(line, open)));
      const args = passed.map(a => (a.startsWith("ptr ") ? a.split(" ").at(-1)! : ""));
      const call: Call = { args, shape: shapeOf(passed), result: m[1], block: blockOf[i]!, at: i };
      if (m[2]!.startsWith("@")) call.callee = module(m[2]!.slice(1));
      else call.pointer = local(m[2]!);
      if (call.callee && asks.has(call.callee)) fn.asked.push([call.block, i]);
      if (call.callee?.startsWith("llvm.")) return;
      call.isTail = /\bmusttail call\b/.test(line);
      fn.calls.push(call);
      args.forEach((a, n) => {
        const from = a ? value(a) : "";
        if (!from) return;
        const target = call.callee ? functions.get(call.callee) : undefined;
        if (target) flow(from, target.params[n] ? `R:${target.name}:${target.params[n]}` : "ANY");
        else if (call.callee && from.startsWith("C:")) fn.calls.push({ callee: from.slice(2), shape: "", args: [], block: call.block, at: i });
      });
      if (call.result && call.callee) flow(`RET:${call.callee}`, local(call.result));
    }
  });
}

function solve() {
  const work = [...holds.keys()];
  const linked = new Set<string>();
  const callers = new Map<string, [Fn, Call][]>();
  for (const fn of functions.values()) {
    for (const call of fn.calls) if (call.pointer) (callers.get(call.pointer) ?? callers.set(call.pointer, []).get(call.pointer)!).push([fn, call]);
  }
  const add = (from: string, to: string) => {
    node(flows, from).add(to);
    if (holds.has(from)) work.push(from);
  };
  while (work.length) {
    const key = work.pop()!;
    const have = holds.get(key);
    if (!have) continue;
    for (const to of flows.get(key) ?? []) {
      let into = holds.get(to);
      if (!into) holds.set(to, (into = new Uint32Array(have.length)));
      let grew = 0;
      for (let i = 0; i < have.length; i++) {
        const next = (into[i]! | have[i]!) >>> 0;
        grew |= next ^ into[i]!;
        into[i] = next;
      }
      if (grew) work.push(to);
    }
    const waiting = callers.get(key);
    if (!waiting) continue;
    const names = held(key);
    for (const [fn, call] of waiting) {
      for (const name of names) {
        const target = functions.get(name)!;
        if (target.shape !== call.shape || linked.has(`${fn.name} ${call.at} ${name}`)) continue;
        linked.add(`${fn.name} ${call.at} ${name}`);
        call.args.forEach((a, n) => {
          if (!a || !target.params[n]) return;
          const from = a.startsWith("%") ? `R:${fn.name}:${a}` : functions.has(a.slice(1)) ? `C:${a.slice(1)}` : "";
          if (!from) return;
          if (from.startsWith("C:")) hold(from, from.slice(2));
          add(from, `R:${name}:${target.params[n]}`);
        });
        if (call.result) add(`RET:${name}`, `R:${fn.name}:${call.result}`);
      }
    }
  }
}

function dominators(fn: Fn) {
  const order: number[] = [];
  const seen = new Set([0]);
  const stack: [number, number][] = [[0, 0]];
  while (stack.length) {
    const top = stack.at(-1)!;
    const next = fn.successors[top[0]]![top[1]++];
    if (next === undefined) order.push(stack.pop()![0]);
    else if (!seen.has(next)) {
      seen.add(next);
      stack.push([next, 0]);
    }
  }
  order.reverse();
  const number = new Map(order.map((b, i) => [b, i]));
  const predecessors = order.map(() => [] as number[]);
  order.forEach((b, i) => {
    for (const s of fn.successors[b]!) predecessors[number.get(s)!]!.push(i);
  });
  const above: (number | undefined)[] = [0];
  for (let changed = true; changed; ) {
    changed = false;
    for (let i = 1; i < order.length; i++) {
      let found: number | undefined;
      for (const p of predecessors[i]!) {
        if (above[p] === undefined) continue;
        if (found === undefined) found = p;
        else {
          let a = p;
          let b: number = found;
          while (a !== b) {
            while (a > b) a = above[a]!;
            while (b > a) b = above[b]!;
          }
          found = a;
        }
      }
      if (above[i] !== found) {
        above[i] = found;
        changed = true;
      }
    }
  }
  return (guard: number, block: number) => {
    const g = number.get(guard);
    let b = number.get(block);
    if (g === undefined || b === undefined) return false;
    while (b > g) b = above[b]!;
    return b === g;
  };
}

function graph() {
  const edges = new Map<string, Set<string>>();
  const growing = new Set<string>();
  const unresolved: string[] = [];
  for (const fn of functions.values()) {
    const to = node(edges, fn.name);
    const dominates = fn.asked.length ? dominators(fn) : undefined;
    for (const call of fn.calls) {
      if (dominates && fn.asked.some(([b, at]) => (b === call.block ? at < call.at : dominates(b, call.block)))) continue;
      const targets = call.callee
        ? functions.has(call.callee) ? [call.callee] : []
        : held(call.pointer!).filter(name => functions.get(name)!.shape === call.shape);
      if (!call.callee && !targets.length) unresolved.push(fn.name);
      for (const name of targets) {
        to.add(name);
        if (!call.isTail) growing.add(`${fn.name} ${name}`);
      }
    }
  }
  return { edges, growing, unresolved };
}

/** A ring in which every call is a tail call takes no stack; one other call in it is enough. */
function rings(edges: Map<string, Set<string>>, growing: Set<string>) {
  const index = new Map<string, number>();
  const low = new Map<string, number>();
  const on = new Set<string>();
  const stack: string[] = [];
  const found: string[][] = [];
  for (const root of edges.keys()) {
    if (index.has(root)) continue;
    const work: [string, Iterator<string>][] = [];
    const enter = (v: string) => {
      index.set(v, index.size);
      low.set(v, index.get(v)!);
      stack.push(v);
      on.add(v);
      work.push([v, edges.get(v)![Symbol.iterator]()]);
    };
    enter(root);
    while (work.length) {
      const [v, next] = work.at(-1)!;
      const step = next.next();
      if (!step.done) {
        if (!index.has(step.value)) enter(step.value);
        else if (on.has(step.value)) low.set(v, Math.min(low.get(v)!, index.get(step.value)!));
        continue;
      }
      work.pop();
      const parent = work.at(-1)?.[0];
      if (parent) low.set(parent, Math.min(low.get(parent)!, low.get(v)!));
      if (low.get(v) !== index.get(v)) continue;
      const members = stack.splice(stack.lastIndexOf(v));
      for (const m of members) on.delete(m);
      const grows = members.some(a => members.some(b => edges.get(a)!.has(b) && growing.has(`${a} ${b}`)));
      if (grows) found.push(members.sort());
    }
  }
  return found.sort((a, b) => b.length - a.length);
}

function around(edges: Map<string, Set<string>>, members: string[]) {
  const inside = new Set(members);
  let best: string[] | undefined;
  for (const start of members.slice(0, 40)) {
    const from = new Map<string, string>();
    const queue = [start];
    for (let i = 0; i < queue.length && !from.has(start); i++) {
      for (const next of edges.get(queue[i]!)!) {
        if (!inside.has(next) || from.has(next)) continue;
        from.set(next, queue[i]!);
        queue.push(next);
      }
    }
    const path = [start];
    for (let at = from.get(start)!; at !== start; at = from.get(at)!) path.unshift(at);
    path.unshift(start);
    if (!best || path.length < best.length) best = path;
  }
  return best!;
}

read(compile());
solve();
const { edges, growing, unresolved } = graph();

if (edgesOf) {
  console.log([...(edges.get(edgesOf) ?? [])].sort().join(" "));
  console.log("<-", [...edges].filter(([, to]) => to.has(edgesOf)).map(([from]) => from).sort().join(" "));
  process.exit(0);
}

const answered = join(import.meta.dir, "rings.tsv");
const stale: string[] = [];
const unmet: string[] = [];
if (existsSync(answered)) {
  for (const line of readFileSync(answered, "utf8").split("\n")) {
    if (!line || line.startsWith("#")) continue;
    const [from, to, , needs] = line.split("\t");
    for (const need of needs?.split(" ") ?? []) {
      const asking = need.endsWith("()");
      const [name, field] = asking ? [need.slice(0, -2)] : need.split(".");
      const fn = functions.get(name!);
      if (!fn || (asking ? !fn.asked.length : !fn.branchesOn.has(field!))) unmet.push(`${from} -> ${to} rests on ${need}`);
    }
    if (to !== "-" && !edges.get(from!)?.delete(to!)) stale.push(`${from} -> ${to}`);
  }
}
if (dump) writeFileSync(join(out, "edges.tsv"), [...edges].flatMap(([from, to]) => [...to].map(t => `${from}\t${t}\n`)).join(""));
const open = rings(edges, growing);
if (list) for (const members of open) console.log(members.length, members.join(" "));
for (const members of open.slice(0, list ? open.length : 20)) {
  console.log(`ring of ${members.length}: ${around(edges, members).join(" -> ")}`);
}
if (list) console.log("calls through a pointer that nothing was seen to fill:", [...new Set(unresolved)].sort().join(" "));
if (stale.length) console.log(`rings.tsv names calls that are not there (any more): ${stale.join(", ")}`);
if (unmet.length) console.log(`rings.tsv rests on what is not there: ${unmet.join(", ")}`);
console.log(`rings: ${functions.size} functions, ${open.length} rings without a question and without an answer`);
process.exit(open.length || stale.length || unmet.length ? 1 : 0);
