/// Every check of the DFG fails once, by its number, although nothing was wrong: the answer has to stay the same. exits.ts [--mode=m3b] [--loads=…] [--count=1500] [--turn=1] [--always] [--seed=1] [--engine=…]
/// First a run that counts names each check (function, instruction, kind, node). Then each chosen one gets a process of its own. --always: it fails each time from that turn on, so the code is given up and compiled again. A check that the program never came to proves nothing and is counted apart.
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ask, hasDriver, openEngine, sameAnswer, show, withSettings, work } from "./engine";
import { load } from "./loads";
import { modes, whyNot } from "./modes";

const option = (name: string) => process.argv.find(each => each.startsWith(`--${name}=`))?.slice(name.length + 3);
const engine = openEngine(option("engine") ?? process.env.ENGINE!), mode = modes.find(each => each.id === (option("mode") ?? "m3b"))!, reason = whyNot(mode, engine);
if (reason || !hasDriver(engine)) throw new Error(reason ?? "this engine has no driver: build.sh");
type Place = { program: number; number: number; kind: string; node: string; at: string; size: string };
const scratch = join(work, "runs/exits"), results = join(work, "results/exits");
mkdirSync(results, { recursive: true });
const asked = option("tier") ?? ("FTL" in mode.env ? "FTL" : "DFG");
const programs = load((option("loads") ?? "baseline,stress").split(","), { from: +(option("from") ?? 1), count: +(option("random") ?? 0), times: 12 });
const texts = programs.map(each => each.text), wanted = (await ask(engine.path, texts, join(scratch, "m0"), {}, 10)).answers;
const counting = await ask(engine.path, texts.map(text => withSettings("say;set:useOSRExitFuzz=true", text)), join(scratch, "count"), mode.env, 10);
const usable = programs.map((_, i) => wanted[i].how === "ran" && sameAnswer(wanted[i], counting.answers[i]));
const places: Place[] = [];
for (const line of counting.say.split("\n")) {
  const [word, program, number, tier, kind, node, at, size] = line.split(" ");
  if (word === "PLACE" && tier === asked && usable[+program - 1]) places.push({ program: +program - 1, number: +number, kind, node, at, size });
}
let state = +(option("seed") ?? 1);
const random = () => { state = (state * 1103515245 + 12345) & 0x7fffffff; return state / 0x7fffffff; };
const kindOf = (place: Place) => `${place.kind}\t${place.node}`, rounds = new Map<string, Place[]>();
for (const place of places) (rounds.get(kindOf(place)) ?? rounds.set(kindOf(place), []).get(kindOf(place))!).push(place);
for (const list of rounds.values()) list.sort(() => random() - 0.5);
const count = +(option("count") ?? 1500), chosen: Place[] = [];
for (let round = 0; chosen.length < Math.min(count, places.length); round++) for (const list of rounds.values()) if (list[round] && chosen.length < count) chosen.push(list[round]);
const isAlways = process.argv.includes("--always");
const run = await ask(engine.path, chosen.map(place => withSettings(`OSRExitStatic:at=${place.number};set:useOSRExitFuzz=true;set:fireOSRExitFuzzAt${isAlways ? "OrAfter" : ""}=${option("turn") ?? 1}`, texts[place.program])), join(scratch, "exits"), mode.env, 10);
const passed = new Map<number, number>();
for (const line of run.say.split("\n")) {
  const m = /^FUZZ (\d+) .*\bOSRExit=(\d+)/.exec(line);
  if (!m) continue;
  passed.set(+m[1] - 1, +m[2]);
}
const name = `${mode.id}${isAlways ? ".always" : ""}`;
const table = new Map<string, { places: number; tried: number; left: number; bad: number }>(), bad: string[] = [];
for (const [kind, list] of rounds) table.set(kind, { places: list.length, tried: 0, left: 0, bad: 0 });
chosen.forEach((place, i) => {
  const row = table.get(kindOf(place))!, isRight = sameAnswer(wanted[place.program], run.answers[i]), hasLeft = (passed.get(i) ?? 0) >= +(option("turn") ?? 1);
  row.tried++;
  if (hasLeft || !isRight) row.left++;
  if (isRight) return;
  row.bad++;
  bad.push([place.kind, place.node, `check ${place.number}, bc#${place.at} of ${place.size} bytes`, programs[place.program].name, show(wanted[place.program], 80), show(run.answers[i], 160), texts[place.program].replaceAll(/\s+/g, " ")].join("\t"));
});
const sum = (pick: (row: { places: number; tried: number; left: number; bad: number }) => number) => [...table.values()].reduce((all, row) => all + pick(row), 0);
writeFileSync(join(results, `${name}.tsv`), "kind\tnode\tchecks\ttried\tleft there\twrong\n" + [...table].sort((a, b) => b[1].bad - a[1].bad || b[1].places - a[1].places).map(([kind, row]) => [kind, row.places, row.tried, row.left, row.bad].join("\t")).join("\n") + "\n");
writeFileSync(join(results, `${name}.wrong.tsv`), bad.join("\n") + "\n");
console.log(`${name}: ${programs.length} programs, ${usable.filter(Boolean).length} right without an exit; ${places.length} checks of ${table.size} kinds and nodes; ${chosen.length} tried, ${sum(row => row.left)} left there, ${bad.length} WRONG | ${((counting.ms + run.ms) / 1000).toFixed(1)} s${run.code || counting.code ? ` | THE BATCH ENDED WITH ${run.code || counting.code}` : ""}`);
const never = [...table].filter(([, row]) => row.tried && !row.left).map(([kind]) => kind.replace("\t", " "));
if (never.length) console.log(`   never left: ${never.join(", ")}`.slice(0, 600));
const groups = new Map<string, string[]>();
for (const row of bad) { const key = row.split("\t").slice(0, 2).join(" "); groups.set(key, [...(groups.get(key) ?? []), row]); }
for (const [key, list] of [...groups].sort((a, b) => b[1].length - a[1].length).slice(0, 14)) { const shortest = list.sort((a, b) => a.length - b.length)[0].split("\t"); console.log(`   ${list.length} ${key}: ${shortest[2]}  ${shortest[4]} -> ${shortest[5]}  ${shortest[6].slice(0, 160)}`); }
process.exit(bad.length || !places.length ? 1 : 0);
