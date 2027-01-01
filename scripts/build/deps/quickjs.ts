import { readdirSync } from "node:fs";
import { join, resolve } from "node:path";
import { includes, jscFiles, type JscFile } from "../../../src/quickjs/tools/jsc-files.ts";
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

/** Where only `LOKMA_JIT` turns the JIT on: on no system any more. A new one stays here until the JIT is proved on it. */
export function jitIsOnBySwitch(_: Pick<Config, "darwin">): boolean {
  return false;
}

/** Where hot functions are compiled a second time, as a whole, unless `LOKMA_JIT2=0` forbids it (`src/quickjs/jit2`): on Linux and macOS. */
function hasSecondCompiler(cfg: Config): boolean {
  return (cfg.linux && cfg.abi !== "android" && (cfg.x64 || cfg.arm64)) || (cfg.darwin && cfg.arm64);
}

/**
 * Where a function that is called again and again with the same things in it answers from a plan of what it did before, unless `LOKMA_REHEARSE=0`
 * forbids it (`src/quickjs/plans`). It needs neither of the two compilers. Elsewhere nobody has run it yet, so nothing of it is in the program.
 */
function hasPlans(cfg: Config): boolean {
  return (cfg.linux && cfg.abi !== "android" && (cfg.x64 || cfg.arm64)) || (cfg.darwin && cfg.arm64);
}

/** The files of the port with the tiers that this build has. Those of a tier that is off are not compiled. */
function filesOfPort(cfg: Config): JscFile[] {
  if (cfg.core !== "jsc") return [];
  if (!cfg.x64 && !cfg.arm64) throw new Error("core=jsc is written for x64 and arm64");
  return jscFiles(resolve(cfg.cwd, directory), cfg.x64 ? "x64" : "arm64", false).filter(({ tier }) => tier === "");
}

function definesOf(cfg: Config): Record<string, string | number | true> {
  return {
    _GNU_SOURCE: true,
    LOKMA_WASM: true,
    ...versionsOfDependencies(cfg),
    ...(cfg.debug ? { BUN_DEBUG: 1 } : {}),
    ...(cfg.ffi ? {} : { BUN_DISABLE_FFI: 1 }),
    ...(cfg.core === "jsc" ? { LOKMA_CORE: 1, LOKMA_JSVALUE64: true } : {}),
    ...(cfg.core === "today" && hasJit(cfg) ? { LOKMA_JIT: true, T2_IS_ON: jitIsOnBySwitch(cfg) ? 0 : 1, J2_IS_ON: hasSecondCompiler(cfg) ? 1 : 0 } : {}),
    ...(cfg.core === "today" && hasPlans(cfg) ? { LOKMA_PLANS: true, P_IS_ON: 1 } : {}),
    ...(cfg.windows ? { WIN32_LEAN_AND_MEAN: true, _WIN32_WINNT: 0x0601 } : {}),
  };
}

export const quickjs: Dependency = {
  name: "quickjs",
  enabled: cfg => cfg.engine === "quickjs",

  source: () => ({ kind: "in-tree", path: directory }),

  build: cfg => ({
    kind: "direct",
    sources: [
      {
        path: "lokma.c",
        implicitInputs: [
          join(cfg.codegenDir, "ErrorCode.generated.h"),
          ...(cfg.core === "jsc" ? [resolve(cfg.cwd, directory, "jsc/engine.c")] : []),
        ],
      },
      "regexp.c",
      { path: "pack_starter.c", implicitInputs: packs(cfg) ? [packStarter(cfg)] : [] },
      ...["dtoa.c", "libregexp.c", "libunicode.c"].map(name => join("engine", name)),
    ],
    includes: [".", cfg.codegenDir, ...(cfg.core === "jsc" ? ["jsc/borders"] : [])],
    headers: { "units.h": includesOfUnits(cfg) },
    defines: { ...definesOf(cfg), ...(packs(cfg) ? { LOKMA_PACK_STARTER: packStarter(cfg) } : {}) },
    cflags: ["-funsigned-char", "-w", "-mno-implicit-float"],
    groups: cfg.core === "jsc" ? [{ name: "jsc-core", sources: filesOfPort(cfg).map(({ path, cflags }) => ({ path, cflags })), includes, cflags: ["-std=gnu23", "-funsigned-char", "-w", "-D_GNU_SOURCE", "-DLOKMA_CORE=1"] }] : [],
    steps: [...bytecodeSteps(cfg), ...packSteps(cfg)],
  }),

  provides: () => ({ libs: [], includes: ["compat"], defines: ["LOKMA_QUICKJS=1"] }),
};
