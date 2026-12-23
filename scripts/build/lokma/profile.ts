#!/usr/bin/env bun
/**
 * A release with a recorded profile, in one command: an instrumented build, the load of `load.ts`, a build with what
 * was counted.
 *
 *   bun scripts/build/lokma/profile.ts [--wrap="<command>"] [--record-only] [options of scripts/build.ts]
 *
 * `--wrap` stands in front of every run of the instrumented runtime, for a memory limit. The instrumented build has a
 * folder of its own, `<build-dir>-record`, and the profile is left in it, under a name that changes with its content.
 * `LLVM_PROFDATA` names the `llvm-profdata` of the compiler where the one in `PATH` is another.
 */
import { createHash } from "node:crypto";
import { mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync } from "node:fs";
import { basename, join, resolve } from "node:path";

/** The share of each phase of the load in everything that is counted. */
const shares = { serve: 50, node: 10, engine: 25, tools: 15 };

const root = resolve(import.meta.dir, "../../..");
const profdata = process.env.LLVM_PROFDATA ?? "llvm-profdata";

let wrap: string[] = [];
let recordOnly = false;
let buildDir: string | undefined;
let trimmable: string | undefined;
const rest: string[] = [];
for (const word of process.argv.slice(2)) {
  if (word.startsWith("--wrap=")) wrap = word.slice(7).split(" ").filter(Boolean);
  else if (word === "--record-only") recordOnly = true;
  else if (word.startsWith("--build-dir=")) buildDir = resolve(word.slice(12));
  else if (word.startsWith("--trimmable=")) trimmable = word;
  else rest.push(word);
}
const recordDir = buildDir ? `${buildDir}-record` : join(root, "build", "release-record");
const recorded = join(recordDir, "profile");

function run(words: string[], env: Record<string, string> = {}, quiet = false): string {
  const child = Bun.spawnSync(words, {
    cwd: root,
    env: { ...process.env, ...env },
    stdout: quiet ? "pipe" : "inherit",
    stderr: "inherit",
  });
  if (!child.success) {
    console.error(`profile: ${words.join(" ")} ended with ${child.exitCode ?? child.signalCode}`);
    process.exit(1);
  }
  return quiet ? child.stdout!.toString() : "";
}

const build = (words: string[]) =>
  run([process.execPath, "scripts/build.ts", "--profile=release", "--engine=quickjs", ...rest, ...words]);

build([`--build-dir=${recordDir}`, "--trimmable=off", `--pgo-generate=${join(recorded, "during-build")}`]);

/** Deletes what earlier recordings left in the folder, except what `keep` names. */
function clean(keep: (name: string) => boolean) {
  for (const name of readdirSync(recorded)) if (!keep(name)) rmSync(join(recorded, name), { recursive: true });
}

mkdirSync(recorded, { recursive: true });
clean(name => /^lokma-\w+\.profdata$/.test(name));
const phases = Object.keys(shares) as (keyof typeof shares)[];
for (const phase of phases) {
  const began = performance.now();
  run([...wrap, join(recordDir, "bun"), join(import.meta.dir, "load.ts"), phase], {
    BUN_DEBUG_QUIET_LOGS: "1",
    LLVM_PROFILE_FILE: join(recorded, `${phase}-%c%m.profraw`),
  });
  console.log(`profile: recorded ${phase} in ${((performance.now() - began) / 1000).toFixed(0)} s`);
}

const totals = phases.map(phase => {
  const raw = readdirSync(recorded)
    .filter(name => name.startsWith(`${phase}-`) && name.endsWith(".profraw"))
    .map(name => join(recorded, name));
  const merged = join(recorded, `${phase}.profdata`);
  run([profdata, "merge", "-o", merged, ...raw]);
  const total = Number(
    /^Total count: (\d+)$/m.exec(run([profdata, "show", "--counts", "--topn=0", merged], {}, true))?.[1],
  );
  for (const file of raw) rmSync(file);
  if (!total) {
    console.error(`profile: nothing was counted in the phase ${phase}`);
    process.exit(1);
  }
  return { phase, merged, total, share: shares[phase] };
});

const largest = Math.max(...totals.map(one => one.total / one.share));
const all = join(recorded, "all.profdata");
run([
  profdata,
  "merge",
  "-o",
  all,
  ...totals.map(one => `--weighted-input=${Math.round((10 * largest * one.share) / one.total)},${one.merged}`),
]);
for (const one of totals) rmSync(one.merged);
const hash = createHash("sha256").update(readFileSync(all)).digest("hex").slice(0, 12);
const profile = join(recorded, `lokma-${hash}.profdata`);
renameSync(all, profile);
console.log(`profile: ${profile}, ${(statSync(profile).size / 1e6).toFixed(1)} MB`);

if (!recordOnly) {
  build([...(buildDir ? [`--build-dir=${buildDir}`] : []), ...(trimmable ? [trimmable] : []), `--pgo-use=${profile}`]);
  clean(name => name === basename(profile));
}
