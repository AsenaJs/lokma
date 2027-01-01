/// What a green run went through, against the list of what there must be (port-5, 8.9): coverage.ts [--loads=…] [--name=<of the table>] [--judge]. An empty cell keeps a gate shut.
/// For each kind of node: in how many compiles that became whole it stood, and how often that code came to it, in DFG (m3f's settings, then m3b's) and in FTL (m2f's, then m4e's); which programs. Needs the runner's driver.
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ask, hasDriver, hub, openEngine, sameAnswer, show, withSettings, work } from "./engine";
import { load } from "./loads";
import { modes } from "./modes";

const option = (name: string) => process.argv.find(each => each.startsWith(`--${name}=`))?.slice(name.length + 3);
/// The first word of each row of a list of macros.
export const namesIn = (file: string) => [...new Set([...readFileSync(join(import.meta.dir, "../../jsc/borders", file), "utf8").matchAll(/^\s*DFG_NODE\((\w+)\s*,/gm)].map(each => each[1]))];

if (import.meta.main) {
  const engine = openEngine(option("engine") ?? process.env.ENGINE!), scratch = join(work, "runs/coverage"), results = join(work, "results");
  if (!hasDriver(engine)) throw new Error("this engine has no driver: build.sh");
  mkdirSync(scratch, { recursive: true });
  const programs = load((option("loads") ?? "baseline,stress,nodes,others").split(","), { from: 1, count: 0, times: 12 }), counted = programs.map(each => withSettings("count", each.text));
  type Cell = { compiles: number; runs: number; programs: Set<string> };
  const cells: Record<string, Map<string, Cell>> = { DFG: new Map(), FTL: new Map() }, wanted = (await ask(engine.path, programs.map(each => each.text), join(scratch, option("name") ?? "nodes", "m0"), {}, 10)).answers;
  let bad = 0;
  for (const id of (option("modes") ?? "m3f,m2f,m4e").split(",")) {
    const run = await ask(engine.path, counted, join(scratch, option("name") ?? "nodes", id), modes.find(each => each.id === id)!.env, 6);
    run.answers.forEach((answer, i) => {
      if (wanted[i].how !== "ran" || sameAnswer(wanted[i], answer)) return;
      bad++;
      if (process.argv.includes("--judge")) console.log(`   ${answer.how === "ran" ? "WRONG" : answer.how} ${id} ${programs[i].name}  ${show(wanted[i], 60)} -> ${show(answer, 100)}  ${programs[i].text.replaceAll(/\s+/g, " ").slice(0, 200)}`);
    });
    for (const line of run.say.split("\n")) {
      const [word, program, tier, node, compiles, runs] = line.split(" ");
      if (word !== "NODE") continue;
      const cell = cells[tier].get(node) ?? cells[tier].set(node, { compiles: 0, runs: 0, programs: new Set() }).get(node)!;
      cell.compiles += +compiles;
      cell.runs += +runs;
      if (+runs && cell.programs.size < 3) cell.programs.add(programs[+program - 1].name);
    }
  }
  const nodes = namesIn("dfg_nodes.def"), state = (tier: string, name: string) => { const cell = cells[tier].get(name); return !cell ? "none" : cell.runs ? "ran" : "compiled"; };
  writeFileSync(join(results, `${option("name") ?? "nodes"}.tsv`), ["node\tDFG\tFTL\truns in DFG\truns in FTL\tprograms", ...nodes.map(name => [name, state("DFG", name), state("FTL", name), cells.DFG.get(name)?.runs ?? 0, cells.FTL.get(name)?.runs ?? 0, [...new Set([...(cells.DFG.get(name)?.programs ?? []), ...(cells.FTL.get(name)?.programs ?? [])])].slice(0, 3).join(" ")].join("\t"))].join("\n") + "\n");
  const count = (tier: string, how: string) => nodes.filter(name => state(tier, name) === how).length;
  console.log(`${programs.length} programs, ${bad} answers wrong in three modes. ${nodes.length} kinds of nodes: DFG ${count("DFG", "ran")} ran, ${count("DFG", "compiled")} only compiled; FTL ${count("FTL", "ran")} ran, ${count("FTL", "compiled")} only compiled; in neither ${nodes.filter(name => state("DFG", name) === "none" && state("FTL", name) === "none").length}`);
}
