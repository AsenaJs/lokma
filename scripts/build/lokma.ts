/**
 * The build flags that are Lokma's own: those of a release that is built with a recorded profile.
 * `scripts/build/lokma/profile.ts` records one and builds with it.
 */
import { spawnSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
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

/** The name in the crate root of a mangled Rust symbol that begins at `at`. */
function crateAt(symbol: string, at: number): string | undefined {
  const root = /^C(?:s[0-9a-zA-Z]*_)?(\d+)_?/.exec(symbol.slice(at));
  if (!root) return undefined;
  const start = at + root[0].length;
  return symbol.slice(start, start + Number(root[1]));
}

/** The position that the digits of a reference in a mangled symbol stand for: none is 0, `0` is 1. */
function base62(text: string): number {
  const digits = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
  return text === "" ? 0 : [...text].reduce((sum, digit) => sum * 62 + digits.indexOf(digit), 0) + 1;
}

/**
 * The crate that defines the function `name` of a profile, and the one that compiles it. They differ for a generic
 * function: its symbol ends with the crate that compiles it, as a crate root or as a reference `B<base 62>_` to one.
 */
function cratesOf(name: string): string[] {
  const at = name.indexOf("_R");
  if (at < 0) return [];
  const symbol = name.slice(at + 2);
  const roots = [...symbol.matchAll(/C(?=(?:s[0-9a-zA-Z]*_)?\d)/g)].map(root => crateAt(symbol, root.index));
  const last = roots.at(-1);
  const reference = /B([0-9a-zA-Z]*)_$/.exec(symbol)?.[1];
  const compiledBy = [
    /^(\w+)\.[0-9a-f]+-cgu\./.exec(name)?.[1],
    last && symbol.endsWith(last) ? last : undefined,
    reference === undefined ? undefined : crateAt(symbol, base62(reference)),
  ];
  return [roots[0], ...compiledBy].filter(crate => crate !== undefined);
}

/** The packages in `lockfile`, and the crates of std, that define or compile a function that the profile counts as hot. */
function hotPackages(profile: string, lockfile: string): string[] {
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
  for (const [, name] of show(["--all-functions", `--value-cutoff=${threshold}`]).matchAll(/^  ([^ ].*):$/gm)) {
    for (const crate of cratesOf(name)) crates.add(crate);
  }
  const packages = new Map<string, string>();
  for (const [, name] of readFileSync(lockfile, "utf8").matchAll(/^name = "(.+)"$/gm)) {
    packages.set(name.replaceAll("-", "_"), name);
  }
  return [...crates]
    .filter(name => !name.startsWith("__"))
    .map(name => packages.get(name) ?? name)
    .sort();
}

/**
 * With `--build-type=MinSizeRel` Rust has `opt-level` s. rustc has no option that makes cold functions alone smaller,
 * so with a profile only the crates that define or compile a hot function keep s and every other one gets z.
 */
export function addLokmaRustFlags(cfg: Config, args: string[], rustflags: string[]): void {
  if (cfg.smol && cfg.pgoUse) {
    args.push("--config", 'profile.release.opt-level="z"');
    for (const name of hotPackages(cfg.pgoUse, resolve(cfg.cwd, "Cargo.lock"))) {
      args.push("--config", `profile.release.package."${name}".opt-level="s"`);
    }
  } else if (cfg.smol) {
    args.push("--config", 'profile.release.opt-level="s"');
  }
  if (cfg.windows) return;
  if (cfg.pgoGenerate)
    rustflags.push("-Zno-profiler-runtime", "-Cllvm-args=-runtime-counter-relocation", "-Cllvm-args=-disable-vp");
  if (cfg.pgoUse) rustflags.push(`-Cllvm-args=${hotOption}`, "-Cllvm-args=-disable-vp");
}
