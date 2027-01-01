/// From a program that fails in a mode to the smallest one, then to the one compiled function, then to what has to be switched off, then to the nodes.
/// shrink.ts --mode=<mode> --program=<text> | --name=<beginning of a name in the results> [--loads=…] [--engine=<binary>] [--seconds=<for this call, 45>]. A call that ran out of time is gone on with by the same words.
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ask, cleanEnvironment, hasDriver, keyOf, openEngine, sameAnswer, show, start, withSettings, work, type Answer, type Engine } from "./engine";
import { load } from "./loads";
import { modes, switches, whyNot, type Mode } from "./modes";
import { reduce } from "./reduce";

export const folder = join(work, "shrink");
/// How a program fails: the same program in the interpreter has an answer, and the mode has another one. A crash stays a crash, a wrong answer a wrong answer.
export function failure(want: Answer, got: Answer): string | undefined {
  if (want.how !== "ran" || sameAnswer(want, got)) return undefined;
  if (got.how === "crash") return `crash ${/(signal|exit) \d+/.exec(got.text)?.[0]} ${/(AddressSanitizer: [\w-]+|Assertion|assert|runtime error)/.exec(got.text)?.[0] ?? ""}`.trim();
  return got.how === "ran" ? `wrong ${/^throws [\w$]+/.exec(got.text)?.[0] ?? ""}`.trim() : `${got.how} ${got.how === "door" ? got.text : ""}`.trim();
}
const noise = /^throws (SyntaxError|ReferenceError)/;
export const judge = (engine: Engine, mode: Mode, how: string, isNoiseAllowed: boolean, seconds = 2, scratch = folder) => async (programs: string[]): Promise<boolean[]> => {
  const wanted = (await ask(engine.path, programs, join(scratch, "m0"), {}, 1)).answers;
  const good = programs.map((_, i) => i).filter(i => wanted[i].how === "ran" && (isNoiseAllowed || !noise.test(wanted[i].text)));
  const got = good.length ? (await ask(engine.path, good.map(i => programs[i]), join(scratch, "mode"), mode.env, seconds)).answers : [], result = programs.map(() => false);
  good.forEach((i, k) => { result[i] = failure(wanted[i], got[k]) === how; });
  return result;
};

/// The same program with many settings at once, by the runner's driver: which of them still fail.
const withEach = (engine: Engine, mode: Mode, program: string, how: string) => async (settings: string[]): Promise<boolean[]> => {
  const want = (await ask(engine.path, [program], join(folder, "m0"), {}, 5)).answers[0];
  return (await ask(engine.path, settings.map(each => withSettings(each, program)), join(folder, "mode"), mode.env, 5)).answers.map(got => failure(want, got) === how);
};
/// Which sizes of functions there are is known from 1 to 4,000 bytes: first which one alone is enough, then which one may not be left out.
async function functionsOf(fails: (settings: string[]) => Promise<boolean[]>, name: string): Promise<string> {
  const sizes = Array.from({ length: 400 }, (_, i) => i + 1), alone = await fails(sizes.map(size => `set:${name}=${size}:${size}`)), enough = sizes.filter((_, i) => alone[i]);
  if (enough.length) return `one function is enough, that with ${enough.slice(0, 5).join(" or ")} bytes of bytecode`;
  const without = await fails(sizes.map(size => `set:${name}=!${size}:${size}`)), needed = sizes.filter((_, i) => !without[i]);
  return needed.length ? `more than one function, never without those with ${needed.slice(0, 8).join(", ")} bytes` : "it hangs on no function of up to 400 bytes";
}
export const phases = ["BackwardsPropagation", "PredictionInjection", "TypeCheckHoisting", "StrengthReduction", "CFA", "ConstantFolding", "CFGSimplification", "LocalCSE", "VarargsForwarding", "InvalidationPointInjection", "TierUpCheckInjection", "FastStoreBarrierInsertion", "StoreBarrierClustering", "CleanUp", "DCE", "LoopPreHeaderCreation", "LoopUnrolling", "PutStackSinking", "ArgumentsElimination", "ConstantHoisting", "GlobalCSE", "ObjectAllocationSinking", "ValueRepReduction", "LICM", "IntegerRangeOptimization", "IntegerCheckCombining", "GlobalStoreBarrierInsertion", "MovHintRemoval"];

export async function shrink(engine: Engine, mode: Mode, program: string, milliseconds: number, say: (line: string) => void): Promise<{ program: string; whole: boolean; how?: string }> {
  const until = Date.now() + milliseconds, scratch = join(folder, keyOf(program + mode.id)), state = join(scratch, "smallest");
  mkdirSync(scratch, { recursive: true });
  const [want, got] = [(await ask(engine.path, [program], join(scratch, "m0"), {}, 10)).answers[0], (await ask(engine.path, [program], join(scratch, "mode"), mode.env, mode.seconds)).answers[0]];
  const how = failure(want, got);
  if (!how) return say(`does not fail: ${show(got)}`), { program, whole: true };
  say(`${how}: ${show(want, 80)}  ->  ${show(got, 120)}`);
  const begin = existsSync(state) ? readFileSync(state, "utf8") : program;
  const fails = judge(engine, mode, how, noise.test(want.text), how === "slow" ? 3 : 2, scratch);
  const small = await reduce(begin, fails, until, text => writeFileSync(state, text));
  return { program: small.text, whole: small.whole, how };
}

/// What a phase made of the graph: the lines of the dump in front of it and behind it that differ, without the numbers that only count.
async function nodesOf(engine: Engine, mode: Mode, program: string, phase: string): Promise<string[]> {
  const run = await start([engine.path, "whole", program], cleanEnvironment({ ...mode.env, DUMP: "1", LIMIT_SECONDS: "20" }));
  const pieces = (run.errors + run.out).split(/^(?=.*(?:Phase \d+, |Beginning DFG phase ))/m).filter(piece => /^.*Phase \d+, /.test(piece)), found: string[] = [];
  const body = (piece: string) => piece.split("\n").slice(1).map(line => line.trim()).filter(line => /D@\d+/.test(line)).map(line => line.replace(/^\d+:?\s+(?=\d|D@)/, ""));
  pieces.forEach((piece, i) => {
    if (!i || !new RegExp(`Phase \\d+, ${phase}\\b`).test(piece)) return;
    const [before, behind] = [body(pieces[i - 1]), body(piece)];
    found.push(...before.filter(line => !behind.includes(line)).map(line => `- ${line.slice(0, 180)}`), ...behind.filter(line => !before.includes(line)).map(line => `+ ${line.slice(0, 180)}`));
  });
  return found;
}

if (import.meta.main) {
  const option = (name: string) => process.argv.find(each => each.startsWith(`--${name}=`))?.slice(name.length + 3);
  const engine = openEngine(option("engine") ?? process.env.ENGINE ?? join(work, "trees/n23now/core/first"), option("tree"));
  const mode = modes.find(each => each.id === (option("mode") ?? "m7"))!, reason = whyNot(mode, engine);
  if (reason) throw new Error(`${mode.id}: ${reason}`);
  const name = option("name"), random = name && /^random:(\d+)x(\d+)/.exec(name);
  const program = option("program") ?? load((option("loads") ?? "core,baseline,stress,random").split(","), { from: random ? +random[1] : 1, count: 1, times: random ? +random[2] : 12 }).find(each => each.name.startsWith(name!))?.text;
  if (!program) throw new Error("no such program");
  const began = Date.now(), small = await shrink(engine, mode, program, 1000 * +(option("seconds") ?? 45), console.log);
  if (!small.how) process.exit(0);
  console.log(`${small.whole ? "smallest" : "NOT DONE YET, the same call goes on"}, ${program.length} -> ${small.program.length} bytes, ${((Date.now() - began) / 1000).toFixed(1)} s\n   ${small.program}`);
  if (!small.whole) process.exit(2);
  const answers = await Promise.all([ask(engine.path, [small.program], join(folder, "last0"), {}, 5)]);
  const got = (await ask(engine.path, [small.program], join(folder, "last1"), mode.env, 10)).answers[0];
  console.log(`   ${show(answers[0].answers[0])}  ->  ${show(got, 200)}`);
  if (!hasDriver(engine)) console.log("   function and phase: not asked, this engine has no driver (build.sh)");
  else {
    const fails = withEach(engine, mode, small.program, small.how);
    for (const [option, tier] of [["bytecodeRangeToFTLCompile", "FTL"], ["bytecodeRangeToDFGCompile", "DFG"], ["bytecodeRangeToJITCompile", "BASELINE"]]) if (tier in mode.env) console.log(`   ${tier}: ${await functionsOf(fails, option)}`);
    if ("DFG" in mode.env) {
      const still = await fails(phases.map(name => `off:${name}`)), guilty = phases.filter((_, i) => !still[i]);
      console.log(`   phases: it goes away without ${guilty.join(", ") || "none of them: parser, fixup or generator"}`);
      for (const name of guilty.slice(0, 3)) for (const line of (await nodesOf(engine, mode, small.program, name)).slice(0, 3)) console.log(`      ${name}  ${line}`);
    }
  }
  const off = switches.filter(name => engine.tree && engine.readsOption(name)), guilty: string[] = [];
  for (const name of off) if (!(await judge(engine, { ...mode, env: { ...mode.env, [`LOKMA_${name}`]: "0" } }, small.how, true)([small.program]))[0]) guilty.push(name);
  console.log(`   switched off one by one: ${off.length}; the fault goes away without ${guilty.join(", ") || "none of them"}`);
  if (small.how.startsWith("crash")) {
    const run = await start([engine.path, "whole", small.program], cleanEnvironment({ ...mode.env, WHERE: "1", LIMIT_SECONDS: "20", ASAN_OPTIONS: "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0:handle_abort=1:handle_sigill=1:handle_sigtrap=1:allow_user_segv_handler=1" }));
    const places = [...run.errors.matchAll(/first\+(0x[0-9a-f]+)/g)].slice(0, 12).map(each => each[1]);
    const named = await start(["llvm-symbolizer", "-f", "-s", "-e", engine.path, ...places], cleanEnvironment({ LIMIT_SYMBOLS: "1" }));
    console.log(named.out.trim().split("\n\n").map(each => "   " + each.replaceAll("\n", "  ")).join("\n") || run.errors.slice(0, 400));
  }
}
