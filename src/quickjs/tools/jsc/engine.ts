/// One engine and one list of programs: the lines of `engine batch whole <list>` as answers. Everything that is started goes through `limited`.
import { mkdirSync, readFileSync, realpathSync, writeFileSync } from "node:fs";
import { basename, dirname, join, resolve } from "node:path";

export const hub = process.env.LOKMA ?? resolve(import.meta.dir, "../../../../..");
export const work = process.env.P4_WORK ?? join(hub, ".cache/tmp/p4");

export type Program = { name: string; text: string; kind: string };
export type How = "ran" | "door" | "slow" | "crash" | "lost";
export type Answer = { how: How; text: string };
export type Run = { answers: Answer[]; say: string; errors: string; counted: string; code: number; ms: number };

export const sameAnswer = (a: Answer | undefined, b: Answer | undefined) => !!a && !!b && a.how === b.how && a.text === b.text;
export const show = (a: Answer | undefined, size = 160) => (a ? (a.how === "ran" ? a.text : `${a.how}: ${a.text}`) : "nothing").slice(0, size);
export const keyOf = (text: string) => Bun.hash(text).toString(36);

/// A crash without the numbers that differ from one run to the next.
const steady = (text: string) => text.replace(/==\d+==/g, "").replace(/\(pc 0x.*$/s, "").replace(/0x[0-9a-f]{6,}/g, "0x…").trim();

/// A program with settings of its own, for an engine that has the runner's driver (ProofDriver.c).
export const withSettings = (settings: string, text: string) => `\x01${settings}\x01${text}`;
export const hasDriver = (engine: Engine) => engine.can.has("LOKMA_FUZZ");

/// What a list may not hold in one line lies in a file beside it.
function writeList(folder: string, programs: string[]) {
  mkdirSync(join(folder, "files"), { recursive: true });
  const lines = programs.map((whole, i) => {
    const settings = /^\x01[^\x01\n]*\x01/.exec(whole)?.[0] ?? "", text = whole.slice(settings.length);
    if (!/[\r\n\0]/.test(text) && text[0] !== "@" && text !== "") return whole;
    writeFileSync(join(folder, "files", `${i}.js`), text);
    return `${settings}@files/${i}.js`;
  });
  writeFileSync(join(folder, "list"), lines.join("\n") + "\n");
}

const own = /^(WAIT|BASELINE|TIERUP|DFG|FTL|THREADS|VALIDATE|DUMP|EVERY|SAY|DFGNOTES|B3LEVEL|CACHES|DEADLINE|WHERE|PROFILING|STOP|LOKMA_.*)$/;
/// P4_ENV="LOKMA_useOSREntryToDFG=0 …": added to every mode but m0, to go on behind a fault that somebody repairs meanwhile.
const everywhere = Object.fromEntries((process.env.P4_ENV ?? "").split(" ").filter(Boolean).map(each => [each.slice(0, each.indexOf("=")), each.slice(each.indexOf("=") + 1)]));
export function cleanEnvironment(more: Record<string, string>): Record<string, string> {
  const env: Record<string, string> = {};
  for (const [name, value] of Object.entries(process.env)) if (value !== undefined && !own.test(name)) env[name] = value;
  return { ...env, ASAN_OPTIONS: "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", UBSAN_OPTIONS: "symbolize=0", ...more };
}

/// A machine of GitHub has no `limited`; anywhere else nothing starts without it.
const limits = (env: Record<string, string>) => (process.env.GITHUB_ACTIONS === "true" ? ["timeout", "-k", "5", env.LIMIT_SECONDS ?? "60"] : ["limited", "run"]);
export async function start(command: string[], env: Record<string, string>, stdin?: string) {
  const began = performance.now();
  const child = Bun.spawn([...limits(env), ...command], { env, stdin: stdin === undefined ? "ignore" : new Blob([stdin]), stdout: "pipe", stderr: "pipe" });
  const [out, errors] = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text()]);
  return { out, errors, code: await child.exited, ms: performance.now() - began };
}

/// The answers in the order of the programs. A program that the engine never came to is `lost`: the process that they all begin with has ended.
export async function ask(engine: string, programs: string[], folder: string, more: Record<string, string>, seconds = 10, verb: "batch" | "test262" = "batch"): Promise<Run> {
  mkdirSync(folder, { recursive: true });
  const whole: Run = { answers: [], say: "", errors: "", counted: "", code: 0, ms: 0 };
  const size = 3000;
  for (let first = 0; first < programs.length; first += size) {
    const part = programs.slice(first, first + size);
    writeList(folder, part);
    const say = join(folder, "say"), notes = join(folder, "notes");
    writeFileSync(say, "");
    writeFileSync(notes, "");
    const limit = Math.min(1800, 60 + Math.ceil(part.length * seconds / 2));
    const env = cleanEnvironment({ ...(Object.keys(more).length ? everywhere : {}), SAY: say, SECONDS_EACH: String(seconds), LIMIT_SECONDS: String(limit), ...(verb === "test262" ? { SUITE: join(hub, ".cache/test262") } : {}), ...more, ...("DFG" in more ? { DFGNOTES: notes } : {}) });
    const run = await start([engine, verb, "whole", join(folder, "list")], env);
    const answers: Answer[] = part.map(() => ({ how: "lost", text: `no answer, the batch ended with ${run.code}` }));
    for (const line of run.out.split("\n")) {
      const [number, how, ...text] = line.split("\t");
      if (number === "0") whole.counted += text.join("\t") + "\n";
      else if (/^\d+$/.test(number) && answers[+number - 1]) answers[+number - 1] = { how: how as How, text: how === "ran" ? text.join("\t") : steady(text.join("\t")) };
    }
    whole.answers.push(...answers);
    whole.say += readFileSync(say, "utf8") + readFileSync(notes, "utf8");
    whole.errors += run.errors;
    whole.code ||= run.code;
    whole.ms += run.ms;
  }
  return whole;
}

/// What a binary can do is read from it and from the tree that it was linked in, not believed.
export type Engine = { path: string; tree?: string; can: Set<string>; readsOption(name: string): boolean };
export function openEngine(path: string, tree?: string): Engine {
  path = realpathSync(path);
  if (!tree && basename(dirname(path)) === "core") tree = dirname(dirname(path));
  const bytes = readFileSync(path), can = new Set<string>();
  for (const name of ["EVERY", "BASELINE", "TIERUP", "SAY", "LOKMA_", "LOKMA_FUZZ"]) if (bytes.includes(`\0${name}\0`)) can.add(name);
  if (bytes.includes("\0DFGNOTES\0")) for (const name of ["DFG", "THREADS", "VALIDATE"]) can.add(name);
  if (bytes.includes("\0FTL never entered\0")) for (const name of ["FTL", "B3LEVEL"]) can.add(name);
  const known = new Map<string, boolean>();
  const readsOption = (name: string) => {
    if (!tree) return true;
    if (!known.has(name)) {
      const found = Bun.spawnSync(["grep", "-rlE", `Options\\.${name}\\b`, join(tree, "src/quickjs/jsc"), "--include=*.c", "--include=*.h", "--include=*.def"]).stdout.toString();
      known.set(name, found.split("\n").some(file => file && !/\/borders\/|\/Options\.c$/.test(file)));
    }
    return known.get(name)!;
  };
  return { path, tree, can, readsOption };
}
