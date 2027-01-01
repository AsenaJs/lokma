/// The modes of port-5, 8.4: JavaScriptCore's settings with our numbers. A mode runs only if the binary can do it, and counts only if its proof was seen: "compiled nothing" is no pass.
import type { Engine, Program, Run } from "./engine";

export type Seen = { baseline: number; refused: number; loops: number; collections: number; jettisoned: number; dfg: number; ftl: number; entered: number; entries: number; exits: Map<string, number>; missing: Map<string, number>; stopped: Map<string, number>; aborted: Map<string, number> };
export type Mode = {
  id: string;
  jsc: string;
  env: Record<string, string>;
  /// What the binary has to know (engine.ts, openEngine).
  needs: string[];
  proof: (seen: Seen) => string | undefined;
  when: "quick" | "heap" | "long" | "by hand";
  /// Seconds for one program.
  seconds?: number;
  /// Not every program is for every mode: a collection at every birth of a hot random program takes minutes for a hundred of them, so those have a mode of their own.
  only?: (program: Program) => boolean;
};

const compiled = (s: Seen) => (s.baseline ? undefined : "Baseline compiled nothing");
const collected = (s: Seen) => (s.collections ? undefined : "nothing was collected");
const optimized = (s: Seen) => compiled(s) ?? (s.dfg ? undefined : "DFG compiled nothing whole");
const topmost = (s: Seen) => compiled(s) ?? (s.ftl ? (s.entered ? undefined : "no code of the FTL was entered") : "FTL compiled nothing whole");
const thrownAway = (s: Seen) => (s.jettisoned ? undefined : "no code was thrown away");
const both = (...asked: ((s: Seen) => string | undefined)[]) => (s: Seen) => asked.map(ask => ask(s)).find(Boolean);

const isRandom = (program: Program) => program.kind === "random", isDeep = (program: Program) => /^deep/.test(program.kind) || /\b[fr]\((r,)?\[?\d{5,}\]?\)/.test(program.text);
const isWritten = (program: Program) => !isRandom(program) && !isDeep(program);
const validators = { VALIDATE: "1", LOKMA_validateDFGClobberize: "1", LOKMA_validateDFGMayExit: "1", LOKMA_validateDoesGC: "1" };
/// JavaScriptCore's "eager": 10 points to Baseline, 20 to DFG and to FTL.
const eager = { BASELINE: "10", DFG: "20" };
const B = ["BASELINE", "SAY"], D = [...B, "DFG"], F = [...D, "FTL"];

export const modes: Mode[] = [
  { id: "m0", jsc: "lockdown, no-jit", env: {}, needs: [], proof: () => undefined, when: "quick" },
  { id: "m0c", jsc: "m0, a collection at every 7th birth", env: { EVERY: "7" }, needs: ["EVERY"], proof: collected, when: "heap", seconds: 20, only: isWritten },
  { id: "m0cc", jsc: "m0, a collection at every birth", env: { EVERY: "1" }, needs: ["EVERY"], proof: collected, when: "long", seconds: 40, only: isWritten },
  { id: "m0r", jsc: "m0c for random programs, at every 37th birth", env: { EVERY: "37" }, needs: ["EVERY"], proof: collected, when: "heap", only: isRandom },
  { id: "m0d", jsc: "m0c for deep stacks, at every 997th birth", env: { EVERY: "997" }, needs: ["EVERY"], proof: collected, when: "heap", only: isDeep },
  { id: "m0rr", jsc: "m0c for random programs", env: { EVERY: "1" }, needs: ["EVERY"], proof: collected, when: "long", seconds: 40, only: isRandom },
  { id: "m1b", jsc: "no-cjit, Baseline alone at 100 points", env: { BASELINE: "100" }, needs: B, proof: compiled, when: "long" },
  { id: "m1", jsc: "no-cjit-validate-phases", env: { BASELINE: "100", DFG: "1000", ...validators }, needs: D, proof: optimized, when: "long" },
  { id: "m2", jsc: "ftl-no-cjit-validate", env: { BASELINE: "100", DFG: "1000", FTL: "1000", VALIDATE: "1", LOKMA_validateBoundsCheckElimination: "1" }, needs: F, proof: topmost, when: "quick" },
  { id: "m3", jsc: "dfg-eager", env: { ...eager, LOKMA_forceOSRExitToLLInt: "1" }, needs: D, proof: optimized, when: "quick" },
  { id: "m3b", jsc: "dfg-eager, exits into Baseline", env: { ...eager }, needs: D, proof: optimized, when: "quick" },
  { id: "m3f", jsc: "DFG at the first turn", env: { BASELINE: "0", DFG: "1", VALIDATE: "1" }, needs: D, proof: optimized, when: "quick" },
  { id: "m2n", jsc: "ftl-no-cjit-b3o0", env: { ...eager, FTL: "20", VALIDATE: "1", B3LEVEL: "0" }, needs: F, proof: topmost, when: "quick" },
  { id: "m2o", jsc: "ftl-no-cjit-b3o1", env: { ...eager, FTL: "20", VALIDATE: "1", B3LEVEL: "1" }, needs: F, proof: topmost, when: "quick" },
  { id: "m2f", jsc: "FTL at the first turns", env: { BASELINE: "0", DFG: "1", FTL: "1", VALIDATE: "1" }, needs: F, proof: topmost, when: "quick" },
  { id: "m4e", jsc: "ftl-eager for exits", env: { ...eager, FTL: "20" }, needs: F, proof: topmost, when: "by hand" },
  { id: "m12", jsc: "ftl-eager with threads that wait at random", env: { ...eager, FTL: "20", THREADS: "1", WAIT: "1", LOKMA_FUZZ: "seed=1;PlanReady:p=0.5" }, needs: [...F, "THREADS", "LOKMA_FUZZ"], proof: topmost, when: "long" },
  { id: "mp", jsc: "useRandomizingFuzzerAgent, DFG", env: { ...eager, LOKMA_FUZZ: "seed=1;profiles=0.5" }, needs: [...D, "LOKMA_FUZZ"], proof: optimized, when: "long" },
  { id: "mpf", jsc: "useRandomizingFuzzerAgent, FTL", env: { ...eager, FTL: "20", VALIDATE: "1", LOKMA_FUZZ: "seed=1;profiles=0.5" }, needs: [...F, "LOKMA_FUZZ"], proof: topmost, when: "long" },
  { id: "mjd", jsc: "code thrown away while it runs, DFG", env: { BASELINE: "1", DFG: "2", LOKMA_FUZZ: "seed=1;jettison=0.05;fire=0.05" }, needs: [...D, "LOKMA_FUZZ"], proof: both(optimized, thrownAway), when: "quick" },
  { id: "mj", jsc: "the same, FTL at the first turns", env: { BASELINE: "1", DFG: "2", FTL: "3", VALIDATE: "1", LOKMA_FUZZ: "seed=2;jettison=0.05;fire=0.05" }, needs: [...F, "LOKMA_FUZZ"], proof: both(topmost, thrownAway), when: "quick" },
  { id: "mjc", jsc: "the same with a collection at every 13th birth", env: { BASELINE: "1", DFG: "2", FTL: "3", EVERY: "13", LOKMA_FUZZ: "seed=3;jettison=0.1;fire=0.1" }, needs: [...F, "LOKMA_FUZZ", "EVERY"], proof: both(topmost, collected, thrownAway), when: "long", seconds: 20, only: isWritten },
  { id: "mjt", jsc: "the same with threads that wait", env: { BASELINE: "1", DFG: "2", FTL: "3", THREADS: "1", WAIT: "1", LOKMA_FUZZ: "seed=4;jettison=0.05;fire=0.05;PlanReady:p=0.3" }, needs: [...F, "THREADS", "LOKMA_FUZZ"], proof: both(topmost, thrownAway), when: "long" },
  { id: "m4c", jsc: "ftl-eager, a collection at every 13th birth", env: { ...eager, FTL: "20", EVERY: "13" }, needs: [...F, "EVERY"], proof: both(topmost, collected), when: "long", seconds: 20, only: isWritten },
  { id: "m4", jsc: "ftl-eager-no-cjit", env: { ...eager, FTL: "20", VALIDATE: "1", LOKMA_FUZZ: "ExecutableAllocation:p=0.1;seed=1" }, needs: [...F, "LOKMA_FUZZ"], proof: topmost, when: "quick" },
  { id: "m5", jsc: "default", env: { TIERUP: "1" }, needs: ["TIERUP", "SAY"], proof: () => undefined, when: "quick" },
  { id: "m6b", jsc: "Baseline eager with threads", env: { TIERUP: "1", LOKMA_thresholdForJITAfterWarmUp: "10", LOKMA_thresholdForJITSoon: "10" }, needs: ["TIERUP", "SAY"], proof: compiled, when: "quick" },
  { id: "m6", jsc: "ftl-eager", env: { ...eager, FTL: "20", THREADS: "1", WAIT: "1" }, needs: [...F, "THREADS"], proof: topmost, when: "long" },
  { id: "m6d", jsc: "dfg-eager with threads", env: { ...eager, THREADS: "1" }, needs: [...D, "THREADS"], proof: optimized, when: "long" },
  { id: "m7", jsc: "no-llint", env: { BASELINE: "0" }, needs: B, proof: compiled, when: "quick" },
  { id: "m7c", jsc: "m7, a collection at every 13th birth", env: { BASELINE: "0", EVERY: "13" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "quick", seconds: 20, only: isWritten },
  { id: "m7cc", jsc: "m7, a collection at every birth", env: { BASELINE: "0", EVERY: "1" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "long", seconds: 40, only: isWritten },
  { id: "m7r", jsc: "m7c for random programs, at every 37th birth", env: { BASELINE: "0", EVERY: "37" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "quick", only: isRandom },
  { id: "m7d", jsc: "m7c for deep stacks, at every 997th birth", env: { BASELINE: "0", EVERY: "997" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "quick", only: isDeep },
  { id: "m7rr", jsc: "m7c for random programs", env: { BASELINE: "0", EVERY: "1" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "long", seconds: 40, only: isRandom },
  { id: "m7i", jsc: "m7, every cache fails", env: { BASELINE: "0", LOKMA_forceICFailure: "1" }, needs: B, proof: compiled, when: "long" },
  { id: "m8", jsc: "collect-continuously", env: { BASELINE: "0", LOKMA_collectContinuously: "1" }, needs: B, proof: both(compiled, collected), when: "long", seconds: 20 },
  { id: "m8d", jsc: "dfg-eager, a collection at every birth", env: { ...eager, EVERY: "1" }, needs: [...D, "EVERY"], proof: both(optimized, collected), when: "long", seconds: 20 },
  { id: "m8e", jsc: "DFG at the first turns, a collection at every birth", env: { BASELINE: "1", DFG: "5", EVERY: "1" }, needs: [...D, "EVERY"], proof: both(optimized, collected), when: "long", seconds: 20, only: isWritten },
  { id: "m9", jsc: "eager-jettison", env: { BASELINE: "0", EVERY: "61", LOKMA_forceCodeBlockToJettisonDueToOldAge: "1" }, needs: [...B, "EVERY"], proof: both(compiled, collected), when: "long", seconds: 20 },
  { id: "m9d", jsc: "eager-jettison with DFG", env: { ...eager, EVERY: "61", LOKMA_forceCodeBlockToJettisonDueToOldAge: "1" }, needs: [...D, "EVERY"], proof: both(optimized, collected), when: "quick", seconds: 20, only: isWritten },
  { id: "m10", jsc: "small-pool", env: { BASELINE: "0", LOKMA_jitMemoryReservationSize: "65536" }, needs: B, proof: compiled, when: "long" },
];

/// m11: one thing off, by itself, to find who is to blame.
export const switches = [
  "useAccessInlining", "usePolymorphicCallInlining", "usePolymorphicAccessInlining", "usePutStackSinking", "useMovHintRemoval", "useObjectAllocationSinking", "useArrayAllocationSinking", "useValueRepElimination",
  "createPreHeaders", "useLoopUnrolling", "usePartialLoopUnrolling", "useArityFixupInlining", "usePolyvariantDevirtualization", "useOSREntryToDFG", "useOSREntryToFTL", "useLLIntICs", "useBaselineJITCodeSharing",
  "useTailCalls", "optimizeRecursiveTailCalls",
];
export const withoutOne = (base: Mode, name: string): Mode => ({ ...base, id: `m11-${name}`, jsc: `${base.id} without ${name}`, env: { ...base.env, [`LOKMA_${name}`]: "0" }, when: "by hand" });

/// Undefined: it runs. Else why not.
export function whyNot(mode: Mode, engine: Engine): string | undefined {
  const missing = mode.needs.filter(name => !engine.can.has(name));
  if (missing.length) return `the binary does not know ${missing.join(", ")}`;
  const options = Object.keys(mode.env).filter(name => /^LOKMA_[a-z]/.test(name)).map(name => name.slice(6));
  if (options.length && !engine.can.has("LOKMA_")) return "the binary reads no options";
  const unread = options.filter(name => !engine.readsOption(name));
  if (unread.length) return `nobody reads ${unread.join(", ")}`;
}

/// A compiler that ended in an assertion of its own, a fault although every answer stays right. The other stops only say what nobody has written yet.
export const isAbort = /^(assert|abort|assertion of the generator|DFG:|Validate:|B3) /;

export function seenIn(run: Run): Seen {
  const seen: Seen = { baseline: 0, refused: 0, loops: 0, collections: 0, jettisoned: 0, dfg: 0, ftl: 0, entered: 0, entries: 0, exits: new Map(), missing: new Map(), stopped: new Map(), aborted: new Map() };
  const add = (map: Map<string, number>, name: string, n = 1) => map.set(name, (map.get(name) ?? 0) + n);
  for (const line of run.say.split("\n")) {
    const words = line.split(" "), row = line.split("\t");
    if (words[0] === "BASELINE") {
      const at = (name: string) => (words.includes(name) ? +words[words.indexOf(name) + 1] : 0);
      seen.baseline += at("compiled");
      seen.refused += at("refused");
      seen.loops += at("loops");
    } else if (words[0] === "JETTISONED") seen.jettisoned += +words[2] + +words[3];
    else if (words[0] === "MISSING") add(seen.missing, words[1], +words[2]);
    else if (row.length >= 5) {
      if (row[0] === "successful") seen.dfg++;
      else if (/^FTL (loop )?successful$/.test(row[0])) seen.ftl++;
      else if (row[0] === "FTL entered") { seen.entered++; seen.entries += +row[2]; }
      else if (row[0] === "FTL exit") add(seen.exits, row[1], +row[2]);
      if (row[4]) add(isAbort.test(row[4]) ? seen.aborted : seen.stopped, row[4]);
    }
  }
  for (const [, realm, programs] of run.counted.matchAll(/births and (\d+) collections of the realm, \d+ births and (\d+) collections/g)) seen.collections += +realm + +programs;
  return seen;
}
