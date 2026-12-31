/// Our graph of the DFG beside that of the stock bun, function by function, phase by phase, from the parser on: the first phase behind which they part, and the nodes that one of them has alone.
/// same-graph.ts --program=<text> | --loads=<…> [--names=<regular expression>] [--uses] [--count=40] [--show=6] [--engine=…]. --uses compares the kinds of use as well.
/// The store barriers's dfg_against_bun.py is the other half: it gives the stock's graph to one phase of ours. This one shows what a phase got from those in front of it.
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { cleanEnvironment, openEngine, start, work } from "./engine";
import { load } from "./loads";

export type Block = { nodes: string[]; };
export type State = { phase: string; blocks: Block[] };
export type Compile = { name: string; size: number; states: State[] };

const aliases: Record<string, string> = { controlflowanalysis: "cfa", localcommonsubexpressionelimination: "localcse", globalcommonsubexpressionelimination: "globalcse", structurecheckhoisting: "typecheckhoisting", deadcodeelimination: "dce" };
export const phaseName = (name: string) => { const plain = name.toLowerCase().replace(/[\s-]|phase$/g, ""); return aliases[plain] ?? plain; };
const nodeLine = /D@(\d+):<\s*!?\d+:[^>]*>\s+(\w+)\(([^\t]*)/;
function readBlocks(lines: string[], hasUses: boolean): Block[] {
  const blocks: Block[] = [];
  for (const line of lines) {
    if (/Block #\d+ \(/.test(line)) blocks.push({ nodes: [] });
    const m = nodeLine.exec(line);
    if (!m || !blocks.length) continue;
    const uses = hasUses ? [...m[3].matchAll(/((?:Check:)?(?:Known)?\w+):(?:Kill:)?D@\d+/g)].map(each => each[1]).filter(each => each !== "Kill") : [];
    blocks.at(-1)!.nodes.push(uses.length ? `${m[2]}(${uses.join(", ")})` : m[2]);
  }
  return blocks;
}
/// The stock prints each graph in front of a phase, so what a phase made stands in front of the next one.
export function readStock(text: string, hasUses: boolean): Compile[] {
  const all: Compile[] = [];
  let lines: string[] = [], phase = "";
  const close = () => { if (phase && all.length) all.at(-1)!.states.push({ phase, blocks: readBlocks(lines, hasUses) }); lines = []; };
  for (const line of text.split("\n")) {
    const begins = /^([ \d]*): Beginning DFG phase (.*)\.$/.exec(line);
    if (begins) {
      close();
      if (!begins[1].trim()) all.push({ name: "", size: 0, states: [] });
      phase = phaseName(begins[2]);
      continue;
    }
    const header = /DFG for (\S*?)#[^:]*:\[[^\]]*?, (\d+)[^\]]*\]/.exec(line);
    if (header && all.length && !all.at(-1)!.name) [all.at(-1)!.name, all.at(-1)!.size] = [header[1] || "(none)", +header[2]];
    lines.push(line);
  }
  close();
  return all.map(each => ({ ...each, states: each.states.slice(1).map((state, i) => ({ phase: each.states[i].phase, blocks: state.blocks })) }));
}
export function readOurs(text: string, notes: string, hasUses: boolean): Compile[] {
  const all: Compile[] = [], sizes = notes.split("\n").filter(Boolean).map(row => +row.split("\t")[2]);
  for (const piece of text.split(/^(?=DFG for Phase \d+, )/m)) {
    const m = /^DFG for Phase (\d+), ([^,:\n]+)/.exec(piece);
    if (!m) continue;
    if (!all.length || +m[1] <= 1 || +m[1] <= (all.at(-1) as Compile & { last: number }).last) all.push({ name: "", size: sizes[all.length] ?? 0, states: [], last: 0 } as Compile & { last: number });
    (all.at(-1) as Compile & { last: number }).last = +m[1];
    all.at(-1)!.states.push({ phase: phaseName(m[2]), blocks: readBlocks(piece.split("\n"), hasUses) });
  }
  return all;
}
export const countNodes = (state: State) => {
  const count = new Map<string, number>();
  for (const block of state.blocks) for (const node of block.nodes) count.set(node, (count.get(node) ?? 0) + 1);
  return count;
};
export function difference(ours: State, stock: State): string[] {
  const [a, b] = [countNodes(ours), countNodes(stock)], out: string[] = [];
  if (ours.blocks.length !== stock.blocks.length) out.push(`${ours.blocks.length} blocks, not ${stock.blocks.length}`);
  for (const name of new Set([...a.keys(), ...b.keys()])) { const n = (a.get(name) ?? 0) - (b.get(name) ?? 0); if (n) out.push(`${n > 0 ? "+" : ""}${n} ${name}`); }
  if (!out.length) for (let i = 0; i < ours.blocks.length; i++) if (ours.blocks[i].nodes.join() !== stock.blocks[i].nodes.join()) { out.push(`another order in block ${i}`); break; }
  return out;
}
/// The same phases in the same order, by their names; the first one behind which the graphs differ.
export function firstDifference(ours: Compile, stock: Compile): { phase: string; what: string[]; same: number } | undefined {
  let at = 0, same = 0;
  for (const state of ours.states) {
    const found = stock.states.findIndex((other, i) => i >= at && other.phase === state.phase);
    if (found < 0) continue;
    at = found + 1;
    const what = difference(state, stock.states[found]);
    if (what.length) return { phase: state.phase, what, same };
    same++;
  }
}

if (import.meta.main) {
  const option = (name: string) => process.argv.find(each => each.startsWith(`--${name}=`))?.slice(name.length + 3), hasUses = process.argv.includes("--uses");
  const engine = openEngine(option("engine") ?? process.env.ENGINE!), wanted = option("names") && new RegExp(option("names")!), limit = +(option("count") ?? 40);
  const programs = option("program") ? [{ name: "program", kind: "", text: option("program")! }] : load((option("loads") ?? "stress").split(","), { from: 1, count: 10, times: 12 }).filter(each => !wanted || wanted.test(each.name) || wanted.test(each.text)).slice(0, limit);
  const scratch = join(work, "runs/same-graph");
  mkdirSync(join(work, "results"), { recursive: true });
  mkdirSync(scratch, { recursive: true });
  const parts = new Map<string, { count: number; shortest: string }>(), rows: string[] = [];
  let same = 0, compared = 0, unpaired = 0, unfinished = 0;
  for (const program of programs) {
    const file = join(scratch, "program.js"), notes = join(scratch, "notes");
    writeFileSync(file, `(0,eval)(${JSON.stringify(program.text)})`);
    writeFileSync(notes, "");
    const eager = Object.fromEntries(Object.entries({ useConcurrentJIT: 0, useFTLJIT: 0, thresholdForJITAfterWarmUp: 10, thresholdForJITSoon: 10, thresholdForOptimizeAfterWarmUp: 20, thresholdForOptimizeSoon: 20, thresholdForOptimizeAfterLongWarmUp: 20, dumpDFGGraphAtEachPhase: 1, usePollingTraps: 1 }).map(([name, value]) => [`BUN_JSC_${name}`, String(value)]));
    const stockRun = start([process.execPath, file], cleanEnvironment({ ...eager, LIMIT_SECONDS: "20" })).then(run => run.errors + run.out);
    const mineRun = start([engine.path, "whole", program.text], cleanEnvironment({ BASELINE: "10", DFG: "20", DUMP: "1", DFGNOTES: notes, LIMIT_SECONDS: "20" }));
    const mine = await mineRun, stock = readStock(await stockRun, hasUses);
    const ours = readOurs(mine.errors + mine.out, await Bun.file(notes).text(), hasUses), left = [...stock];
    for (const each of ours) {
      const at = left.findIndex(other => other.size === each.size && other.name !== "(none)");
      if (at < 0) { unpaired++; continue; }
      const [other] = left.splice(at, 1), found = firstDifference(each, other);
      compared++;
      if (each.states.length < 20) unfinished++;
      if (!found) { same++; continue; }
      const key = `${found.phase}: ${found.what.slice(0, 3).join(", ")}`, row = `${program.name}\t${other.name}\t${other.size}\t${found.same}\t${found.phase}\t${found.what.join(", ")}\t${program.text.slice(0, 300).replaceAll(/\s+/g, " ")}`;
      rows.push(row);
      const known = parts.get(key);
      if (!known) parts.set(key, { count: 1, shortest: `${other.name} in ${program.text.slice(0, 200)}` });
      else known.count++;
    }
  }
  writeFileSync(join(work, "results/same-graph.tsv"), "program\tfunction\tbytes\tphases the same\tfirst phase that differs\twhat ours has more (+) or less (-)\ttext\n" + rows.join("\n") + "\n");
  console.log(`${programs.length} programs, ${compared} functions compared, ${same} the same behind every phase that ours came to (${unfinished} of all did not come to the end), ${unpaired} of ours without a partner of the same size`);
  for (const [key, each] of [...parts].sort((a, b) => b[1].count - a[1].count).slice(0, +(option("show") ?? 10))) console.log(`   ${each.count} ${key.slice(0, 200)}\n        ${each.shortest.slice(0, 180)}`);
}
