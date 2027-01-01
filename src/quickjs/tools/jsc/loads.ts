/// Where programs come from. Each has a name that stays the same from one run to the next, so that a table can say what was lost.
import { existsSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { hub, keyOf, type Program } from "./engine";
import { line, program } from "./random";


/// A list that is gone is told, not passed over. Kind, tab, program; one that begins with '@' is a file beside the list.
export function listOf(file: string): Program[] {
  if (!existsSync(file)) {
    console.log(`the list ${file.replace(hub + "/", "")} is gone`);
    return [];
  }
  return readFileSync(file, "utf8").split("\n").filter(row => row.includes("\t")).flatMap(row => {
    const [kind, text] = [row.slice(0, row.indexOf("\t")), row.slice(row.indexOf("\t") + 1).split("\t")[0]];
    if (text[0] !== "@") return [{ kind, name: `${kind}:${keyOf(text)}`, text }];
    const beside = [join(dirname(file), text.slice(1)), join(dirname(file), "programs", text.slice(1))].find(existsSync);
    return beside ? [{ kind, name: `${kind}:${text}`, text: readFileSync(beside, "utf8") }] : [];
  });
}

export function randomPrograms(from: number, count: number, times: number, size = 30): Program[] {
  return Array.from({ length: count }, (_, i) => ({ kind: "random", name: `random:${from + i}x${times}/${size}`, text: line(program(from + i, { size }), times) }));
}

export type Wanted = { from: number; count: number; times: number };
export const loads: Record<string, (wanted: Wanted) => Program[]> = {
  core: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/core.txt")),
  baseline: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/baseline.txt")),
  stress: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/stress.txt")),
  nodes: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/nodes.txt")),
  throws: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/throws.txt")),
  /// The smallest program of each fault that was repaired; "audit" writes it, our copy goes with the bundle.
  repaired: () => listOf(join(import.meta.dir, "../../tests/jsc/programs/repaired.txt")),
  /// The lists of the parts that write nodes.
  others: () => ["hot", "loops", "found", "graph", "generator", "library"].flatMap(name => listOf(join(import.meta.dir, "../../tests/jsc/programs", name + ".txt"))),
  random: wanted => randomPrograms(wanted.from, wanted.count, wanted.times),
};
export function load(names: string[], wanted: Wanted): Program[] {
  const all = names.flatMap(name => {
    if (existsSync(name)) return listOf(name);
    if (!loads[name]) throw new Error(`no load ${name}: ${Object.keys(loads).join(", ")}, or a file with kind and tab in front of each program`);
    return loads[name](wanted);
  });
  const seen = new Set<string>();
  return all.filter(each => !seen.has(each.name) && seen.add(each.name));
}

/// Every nth test of some folders of test262, as rows for `engine test262` (test262.py of the driver). `from` chooses which of the n, so ten evenings see ten different ones.
export function test262(folders: string[], every: number, from: number): Program[] {
  const core = join(import.meta.dir, "../../tests/jsc/core"), conf = join(hub, ".cache/quickjs-ng/test262.conf");
  const rows = Bun.spawnSync(["python3", "-I", join(core, "test262.py"), "rows", join(hub, ".cache/test262"), process.env.TEST262_CONF ?? conf, ...folders]);
  if (rows.exitCode) throw new Error(rows.stderr.toString().slice(-600));
  return rows.stdout.toString().split("\n").filter(Boolean).filter((_, i) => i % every === from % every).map(text => ({ kind: "test262", name: `test262:${text.split("/test262/test/")[1]}`, text }));
}
