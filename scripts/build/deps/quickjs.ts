import { readdirSync } from "node:fs";
import { join, resolve } from "node:path";
import type { Config } from "../config.ts";
import { groupCompileFlags, type Dependency } from "../source.ts";

const directory = "src/quickjs";

export function flagsOfGeneratedC(cfg: Config): string[] {
  const includes = [".", cfg.codegenDir];
  return groupCompileFlags(cfg, resolve(cfg.cwd, directory), { includes, cflags: ["-funsigned-char"] }).c;
}

function includesOfUnits(cfg: Config): string {
  return readdirSync(resolve(cfg.cwd, directory, "glue"))
    .filter(name => name.endsWith(".c"))
    .sort()
    .map(name => `#include "glue/${name}"\n`)
    .join("");
}

export const quickjs: Dependency = {
  name: "quickjs",
  enabled: cfg => cfg.engine === "quickjs",

  source: () => ({ kind: "in-tree", path: directory }),

  build: cfg => ({
    kind: "direct",
    sources: [
      { path: "lokma.c", implicitInputs: [join(cfg.codegenDir, "ErrorCode.generated.h")] },
      "regexp.c",
      ...["dtoa.c", "libregexp.c", "libunicode.c"].map(name => join("engine", name)),
    ],
    includes: [".", cfg.codegenDir],
    headers: { "units.h": includesOfUnits(cfg) },
    defines: {
      _GNU_SOURCE: true,
      ...(cfg.windows ? { WIN32_LEAN_AND_MEAN: true, _WIN32_WINNT: 0x0601 } : {}),
    },
    cflags: ["-funsigned-char", "-w"],
  }),

  provides: () => ({ libs: [], includes: [], defines: ["LOKMA_QUICKJS=1"] }),
};
