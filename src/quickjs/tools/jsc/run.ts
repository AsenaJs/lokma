/// The runner of the gates. run.ts [--engine=<binary>] [--modes=m0,m7|quick|long] [--loads=core,baseline,stress,random] [--random=<count>] [--from=<seed>] [--times=<turns>] [--judges=bun,lokma] [--suite=language/expressions,built-ins/Array --every=11] [--name=<name of the results>] [--part=<i>/<n>] [--without=<option>,…] [--of=<mode>]
/// Every program in every mode, against the interpreter of the same binary; the interpreter against the judges. Ends with 1 when a mode says something else, when something was lost since the last run, or when a mode has no proof.
import { copyFileSync, existsSync, mkdirSync, readFileSync, renameSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ask, hub, keyOf, openEngine, sameAnswer, show, work, type Answer, type Engine, type Program } from "./engine";
import { askJudge, judges } from "./judges";
import { load, test262 } from "./loads";
import { modes, seenIn, switches, whyNot, withoutOne, type Mode, type Seen } from "./modes";

export type Status = "right" | "WRONG" | "door" | "crash" | "slow" | "lost" | "unstable" | "skipped";
export type Row = { program: Program; status: Status; want?: Answer; got?: Answer };
export type Table = { mode: Mode; rows: Row[]; seen: Seen; ms: number; code: number; unproved?: string };

const texts = (programs: Program[]) => programs.map(each => each.text);
const plain = (answer: Answer): Answer => (answer.how === "ran" && answer.text.startsWith("throws ") ? { how: "ran", text: answer.text.replace(/^throws ([\w$]+)\b.*$/s, "throws $1") } : answer);

/// The answers of m0 and those of a mode beside each other. A program that has no answer in m0 is no judge of anything.
export function compare(programs: Program[], wanted: Answer[], got: Answer[]): Row[] {
  return programs.map((program, i) => {
    const want = wanted[i], is = got[i];
    if (want.how !== "ran") return { program, status: "skipped", want, got: is };
    if (sameAnswer(want, is)) return { program, status: "right", want, got: is };
    return { program, status: is.how === "ran" ? "WRONG" : is.how, want, got: is };
  });
}

export async function runMode(engine: Engine, mode: Mode, programs: Program[], wanted: Answer[], folder: string, interpreter: Mode, verb: "batch" | "test262" = "batch"): Promise<Table> {
  if (mode.only) [programs, wanted] = [programs.filter(mode.only), wanted.filter((_, i) => mode.only!(programs[i]))];
  const run = await ask(engine.path, texts(programs), join(folder, mode.id), mode.env, mode.seconds, verb);
  const rows = compare(programs, wanted, run.answers), wrong = rows.filter(row => row.status === "WRONG");
  if (wrong.length) {
    const again = await ask(engine.path, wrong.map(row => row.program.text), join(folder, "again"), interpreter.env, interpreter.seconds, verb);
    wrong.forEach((row, i) => { if (!sameAnswer(row.want, again.answers[i])) row.status = "unstable"; });
  }
  const seen = seenIn(run);
  return { mode, rows, seen, ms: run.ms, code: run.code, unproved: mode.proof(seen) };
}

/// The table of a mode on the disk, with the one before it: names that were right there and are not now.
export function keep(folder: string, table: Table): Row[] {
  const file = join(folder, `${table.mode.id}.tsv`), before = new Map<string, string>();
  if (existsSync(file)) {
    for (const line of readFileSync(file, "utf8").split("\n")) {
      const [key, status] = line.split("\t");
      if (key) before.set(key, status);
    }
    copyFileSync(file, `${file}.before`);
  }
  const key = (row: Row) => `${row.program.kind}:${keyOf(row.program.text)}`;
  const lost = table.rows.filter(row => before.get(key(row)) === "right" && row.status !== "right"), now = new Set(table.rows.map(key));
  const kept = [...before].filter(([name]) => !now.has(name)).map(([name, status]) => `${name}\t${status}\t\t\t`);
  const rows = table.rows.map(row => [key(row), row.status, row.status === "right" ? "" : show(row.want), row.status === "right" ? "" : show(row.got, 300), row.program.text.slice(0, 400).replaceAll(/[\t\r\n]/g, " ")].join("\t"));
  writeFileSync(`${file}.new`, [...rows, ...kept].join("\n") + "\n");
  renameSync(`${file}.new`, file);
  return lost;
}

/// Why compiles stopped, with the run before: a compile that now ends in an assertion leaves every answer right, because its function stays one tier lower.
export function newStops(folder: string, table: Table): string[] {
  const file = join(folder, `${table.mode.id}.stopped.tsv`), before = existsSync(file) ? new Set(readFileSync(file, "utf8").split("\n").map(line => line.split("\t")[1])) : undefined;
  const all = [...table.seen.stopped, ...table.seen.aborted, ...[...table.seen.missing].map(([name, n]) => [`Baseline has no ${name}`, n] as const)].sort((a, b) => b[1] - a[1]);
  if (all.length || before) writeFileSync(file, all.map(([why, n]) => `${n}\t${why}`).join("\n") + "\n");
  return before ? all.filter(([why]) => !before.has(why)).map(([why, n]) => `${n} ${why}`) : [];
}

const option = (name: string) => process.argv.find(each => each.startsWith(`--${name}=`))?.slice(name.length + 3);
export function chosenModes(text: string, base = "m7"): Mode[] {
  const names = text.split(",");
  return modes.filter(mode => names.includes(mode.id) || names.includes(mode.when) || (names.includes("long") && mode.when !== "by hand")).concat(
    names.filter(name => name === "m11").flatMap(() => switches.map(name => withoutOne(modes.find(mode => mode.id === base)!, name))),
    (option("without") ?? "").split(",").filter(Boolean).map(name => withoutOne(modes.find(mode => mode.id === base)!, name)),
  );
}
export const defaultEngine = () => option("engine") ?? process.env.ENGINE ?? join(work, "trees/n23now/core/first");

if (import.meta.main) {
  const engine = openEngine(defaultEngine(), option("tree"));
  const chosen = chosenModes(option("modes") ?? "quick", option("of"));
  const suite = option("suite"), verb = suite ? "test262" : "batch";
  let programs = suite ? test262(suite.split(","), +(option("every") ?? 11), +(option("from") ?? 1)) : load((option("loads") ?? "repaired,core,baseline,stress,random").split(","), { from: +(option("from") ?? 1), count: +(option("random") ?? 60), times: +(option("times") ?? 12) });
  const [part, parts] = (option("part") ?? "1/1").split("/").map(Number);
  if (parts > 1) programs = programs.filter(each => Number(Bun.hash(each.name) % BigInt(parts)) === part - 1);
  const folder = join(work, "results", option("name") ?? "last"), scratch = join(work, "runs", option("name") ?? "last"), lines: string[] = [];
  mkdirSync(folder, { recursive: true });
  const say = (line: string) => { console.log(line); lines.push(line); };
  say(`${programs.length} programs, engine ${engine.path.replace(hub + "/", "")}`);
  const m0 = modes[0], first = await ask(engine.path, texts(programs), join(scratch, "m0"), m0.env, m0.seconds, verb);
  let isBad = !!first.code;
  if (first.code) say(`m0       THE BATCH ENDED WITH ${first.code}: ${first.errors.slice(0, 200)}`);
  const names = (option("judges") ?? (suite ? "" : "bun")).split(",").filter(Boolean);
  if (suite) say(`m0       ${first.answers.filter(each => each.text === "ok").length} of ${programs.length} tests are right in the interpreter, only those are asked again`);
  if (suite) first.answers.forEach(each => { if (each.text !== "ok") each.how = "lost"; });
  for (const name of names) {
    if (!judges[name]) throw new Error(`no judge ${name}`);
    const said = await askJudge(name, texts(programs), join(scratch, name)), known = said.map(each => each ?? ({ how: "lost", text: "no answer" } as Answer));
    const rows: Row[] = programs.map((program, i) => ({ program, want: known[i], got: first.answers[i], status: known[i].how !== "ran" ? "skipped" : sameAnswer(plain(known[i]), plain(first.answers[i])) ? "right" : first.answers[i].how === "ran" ? "WRONG" : first.answers[i].how }));
    isBad = report({ mode: { ...m0, id: `m0-${name}`, jsc: `the interpreter against ${name}` }, rows, seen: seenIn(first), ms: first.ms, code: first.code }, false) || isBad;
  }
  for (const mode of chosen) {
    if (mode.id === "m0") continue;
    const reason = whyNot(mode, engine);
    if (reason) {
      say(`${mode.id.padEnd(8)} not run: ${reason}`);
      continue;
    }
    isBad = report(await runMode(engine, mode, programs, first.answers, scratch, m0, verb), true) || isBad;
  }
  writeFileSync(join(folder, "summary.txt"), lines.join("\n") + "\n");
  process.exit(isBad ? 1 : 0);

  function report(table: Table, isStrict: boolean): boolean {
    const lost = keep(folder, table), count = (status: Status) => table.rows.filter(row => row.status === status).length, bad = table.rows.filter(row => !["right", "skipped"].includes(row.status));
    const seen = table.seen, counts = (["right", "WRONG", "crash", "slow", "door", "lost", "unstable", "skipped"] as Status[]).map(status => [status, count(status)] as const).filter(([, n]) => n).map(([status, n]) => `${n} ${status}`);
    const proof = [seen.baseline && `${seen.baseline} texts in Baseline`, seen.refused && `${seen.refused} refused`, seen.loops && `${seen.loops} loops entered`, seen.dfg && `${seen.dfg} in DFG`, seen.ftl && `${seen.ftl} in FTL, ${seen.entered} of them entered ${seen.entries} times`, seen.jettisoned && `${seen.jettisoned} thrown away or fired`, seen.exits.size && `exits ${[...seen.exits].map(([kind, n]) => `${kind} ${n}`).join(" ")}`, seen.collections && `${seen.collections} collections`].filter(Boolean);
    say(`${table.mode.id.padEnd(8)} ${counts.join(", ")} | ${proof.join(", ") || "no code"} | ${(table.ms / 1000).toFixed(1)} s${table.unproved ? ` | NO PROOF: ${table.unproved}` : ""}${table.code ? ` | THE BATCH ENDED WITH ${table.code}` : ""}`);
    for (const row of lost.slice(0, 12)) say(`   LOST  ${row.program.name}  ${show(row.want, 60)}  ->  ${show(row.got, 100)}`);
    for (const why of newStops(folder, table).slice(0, 6)) say(`   NEW STOP  ${why.slice(0, 160)}`);
    for (const [why, n] of [...seen.aborted].slice(0, 6)) say(`   ABORTED   ${n} compiles: ${why.slice(0, 160)}`);
    const others = bad.filter(row => !lost.includes(row));
    if (isStrict || option("show")) for (const row of others.slice(0, +(option("show") ?? 5))) say(`   ${row.status}  ${row.program.name}  ${show(row.want, 60)}  ->  ${show(row.got, 100)}`);
    return !!lost.length || !!table.code || !!table.unproved || seen.aborted.size > 0 || (isStrict && bad.length > 0);
  }
}
