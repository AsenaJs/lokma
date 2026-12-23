/**
 * The build flags that are Lokma's own: those of a release that is built with a recorded profile.
 * `scripts/build/lokma/profile.ts` records one and builds with it.
 */
import type { Config } from "./config.ts";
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

export function addLokmaRustFlags(cfg: Config, args: string[], rustflags: string[]): void {
  if (cfg.smol) args.push("--config", 'profile.release.opt-level="s"');
  if (cfg.windows) return;
  if (cfg.pgoGenerate)
    rustflags.push("-Zno-profiler-runtime", "-Cllvm-args=-runtime-counter-relocation", "-Cllvm-args=-disable-vp");
  if (cfg.pgoUse) rustflags.push(`-Cllvm-args=${hotOption}`, "-Cllvm-args=-disable-vp");
}
