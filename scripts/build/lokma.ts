/**
 * The build flags that are Lokma's own: those of a release that is built with a recorded profile.
 * `scripts/build/lokma/profile.ts` records one and builds with it.
 */
import { spawnSync } from "node:child_process";
import type { Config } from "./config.ts";
import { BuildError } from "./error.ts";
import type { Flag } from "./flags.ts";

/**
 * In millionths of everything that the recording counted: the code that makes up this share is compiled for speed where
 * the call is hot, the rest is compiled for size. A higher number makes more code hot.
 */
export const hotCutoff = 700_000;

const hotOption = `-profile-summary-cutoff-hot=${hotCutoff}`;

export function addLokmaFlags(compile: Flag[], link: Flag[]): void {
  compile.push(
    {
      flag: ["-mllvm", "-runtime-counter-relocation", "-mllvm", "-disable-vp"],
      when: c => c.unix && !!c.pgoGenerate,
      desc: "Profile: counters that reach the file while the program runs (it ends without exit handlers), so no value profiles",
    },
    {
      flag: ["-mllvm", hotOption, "-mllvm", "-pgo-cold-func-opt=minsize", "-mllvm", "-disable-vp"],
      when: c => c.unix && !!c.pgoUse,
      desc: "Profile: what counts as hot, and functions that never ran are compiled for size",
    },
  );
  link.push(
    {
      flag: "-Wl,-mllvm,-runtime-counter-relocation,-mllvm,-disable-vp",
      when: c => c.unix && !!c.pgoGenerate,
      desc: "Profile: the same for what is compiled at the link",
    },
    {
      flag: `-Wl,-mllvm,${hotOption},-mllvm,-disable-vp`,
      when: c => c.unix && !!c.pgoUse,
      desc: "Profile: the same for what is compiled at the link",
    },
    {
      flag: "-Wl,-z,nokeep-text-section-prefix",
      when: c => c.linux && !!c.pgoUse && c.trimmable,
      desc: "Profile: one section of code where the executable can be cut, its rules and its runtime know `.text` alone",
    },
  );
}

/** The crates with a function that the profile counts as hot. */
function hotCrates(profile: string): string[] {
  const show = (words: string[]): string => {
    const command = process.env.LLVM_PROFDATA ?? "llvm-profdata";
    const child = spawnSync(command, ["show", ...words, profile], { encoding: "utf8", maxBuffer: 1 << 28 });
    if (child.status !== 0) {
      throw new BuildError(`${command} cannot read the profile ${profile}`, { cause: child.error ?? child.stderr });
    }
    return child.stdout;
  };
  const summary = show(["--detailed-summary", `--detailed-summary-cutoffs=${hotCutoff}`]);
  const threshold = /with count >= (\d+) account for/.exec(summary)?.[1];
  if (!threshold) throw new BuildError(`no count makes code hot in the profile ${profile}`);
  const crates = new Set<string>();
  for (const [line] of show(["--all-functions", `--value-cutoff=${threshold}`]).matchAll(/^  [^ ].*:$/gm)) {
    const at = line.indexOf("_R");
    const root = at < 0 ? null : /C(?:s[0-9a-zA-Z]*_)?(\d+)_?/.exec(line.slice(at));
    if (!root) continue;
    const start = at + root.index + root[0].length;
    crates.add(line.slice(start, start + Number(root[1])));
  }
  return [...crates].filter(name => !name.startsWith("__")).sort();
}

/**
 * With `--build-type=MinSizeRel` Rust has `opt-level` s. rustc has no option that makes cold functions alone smaller,
 * so with a profile only the crates with a hot function keep s and every other one gets z.
 */
export function addLokmaRustFlags(cfg: Config, args: string[], rustflags: string[]): void {
  if (cfg.smol && cfg.pgoUse) {
    args.push("--config", 'profile.release.opt-level="z"');
    for (const name of hotCrates(cfg.pgoUse)) args.push("--config", `profile.release.package."${name}".opt-level="s"`);
  } else if (cfg.smol) {
    args.push("--config", 'profile.release.opt-level="s"');
  }
  if (cfg.windows) return;
  if (cfg.pgoGenerate)
    rustflags.push("-Zno-profiler-runtime", "-Cllvm-args=-runtime-counter-relocation", "-Cllvm-args=-disable-vp");
  if (cfg.pgoUse) rustflags.push(`-Cllvm-args=${hotOption}`, "-Cllvm-args=-disable-vp");
}
