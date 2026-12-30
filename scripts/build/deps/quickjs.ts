import { readdirSync } from "node:fs";
import { join, resolve } from "node:path";
import type { Config } from "../config.ts";
import { defineFlag, depBuildDir, groupCompileFlags, type Dependency } from "../source.ts";
import { boringssl } from "./boringssl.ts";
import { lolhtml } from "./lolhtml.ts";
import { bytecodeSteps } from "./quickjs-bytecode.ts";
import { packs, packStarter, packSteps } from "./quickjs-pack.ts";
import { tinycc } from "./tinycc.ts";

const directory = "src/quickjs";

export function flagsOfGeneratedC(cfg: Config): string[] {
  const includes = [".", cfg.codegenDir, depBuildDir(cfg, "quickjs")];
  const defines = Object.entries(definesOf(cfg)).map(([name, value]) => defineFlag(name, value));
  return groupCompileFlags(cfg, resolve(cfg.cwd, directory), { includes, cflags: ["-funsigned-char", ...defines] }).c;
}

export function unitsOfEngine(cfg: Config): string[] {
  return ["lokma.c", "regexp.c"].map(name => resolve(cfg.cwd, directory, name));
}

function includesOfUnits(cfg: Config): string {
  return readdirSync(resolve(cfg.cwd, directory, "glue"))
    .filter(name => name.endsWith(".c"))
    .sort()
    .map(name => `#include "glue/${name}"\n`)
    .join("");
}

/** For `process.versions`. */
function versionsOfDependencies(cfg: Config): Record<string, string> {
  const versions: Record<string, string> = {};
  for (const dependency of [boringssl, lolhtml, tinycc]) {
    const source = dependency.source(cfg);
    if (source.kind === "github-archive") versions[`BUN_VERSION_${dependency.versionMacro}`] = source.commit;
  }
  return versions;
}

/**
 * Where the JIT is part of a build: where the engine's tests, test262 and random programs give the same with every function translated as
 * without it (`src/quickjs/tests/jit/engine.sh`). Elsewhere the interpreter runs everything.
 */
function hasJit(cfg: Config): boolean {
  return (cfg.linux && cfg.abi !== "android" && (cfg.x64 || cfg.arm64)) || (cfg.windows && cfg.x64) || (cfg.darwin && cfg.arm64);
}

/** Where only `LOKMA_JIT=1` turns the JIT on: where it has run in virtual machines, but on no real one yet. */
export function jitIsOnBySwitch(cfg: Pick<Config, "darwin">): boolean {
  return cfg.darwin;
}

function definesOf(cfg: Config): Record<string, string | number | true> {
  return {
    _GNU_SOURCE: true,
    LOKMA_WASM: true,
    ...versionsOfDependencies(cfg),
    ...(cfg.debug ? { BUN_DEBUG: 1 } : {}),
    ...(cfg.ffi ? {} : { BUN_DISABLE_FFI: 1 }),
    ...(hasJit(cfg) ? { LOKMA_JIT: true, T2_IS_ON: jitIsOnBySwitch(cfg) ? 0 : 1 } : {}),
    ...(cfg.windows ? { WIN32_LEAN_AND_MEAN: true, _WIN32_WINNT: 0x0601 } : {}),
  };
}

/**
 * This branch is built for one run of the test suite: plans of rehearsed calls are on, and the checker (`src/quickjs/plans/checked.h`) ends a process that has forgotten a question.
 * Every block is one of the system's allocator, so that the checker knows whose memory it sees, and no function stands inside of another one, so that it knows who reads.
 * `trace-pc` leaves no table in the object, which the trimming of the link would not know.
 */
const checked = {
  defines: { LOKMA_PLANS: true, LOKMA_CHECKED: true, P_IS_ON: 1, JS_ARENA_LARGE_BLOCKS_ONLY: 1 } as const,
  cflags: ["-fno-inline", "-fsanitize-coverage=func,trace-pc,trace-loads,trace-stores"],
};

export const quickjs: Dependency = {
  name: "quickjs",
  enabled: cfg => cfg.engine === "quickjs",

  source: () => ({ kind: "in-tree", path: directory }),

  build: cfg => ({
    kind: "direct",
    sources: [
      { path: "lokma.c", implicitInputs: [join(cfg.codegenDir, "ErrorCode.generated.h")] },
      "regexp.c",
      { path: "pack_starter.c", implicitInputs: packs(cfg) ? [packStarter(cfg)] : [] },
      ...["dtoa.c", "libregexp.c", "libunicode.c"].map(name => join("engine", name)),
    ],
    includes: [".", cfg.codegenDir],
    headers: { "units.h": includesOfUnits(cfg) },
    defines: { ...definesOf(cfg), ...checked.defines, ...(packs(cfg) ? { LOKMA_PACK_STARTER: packStarter(cfg) } : {}) },
    cflags: ["-funsigned-char", "-w", "-mno-implicit-float", ...checked.cflags],
    steps: [...bytecodeSteps(cfg), ...packSteps(cfg)],
  }),

  provides: () => ({ libs: [], includes: ["compat"], defines: ["LOKMA_QUICKJS=1"] }),
};
