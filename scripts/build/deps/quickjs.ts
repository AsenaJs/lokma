import { readdirSync } from "node:fs";
import { join, resolve } from "node:path";
import type { Config } from "../config.ts";
import type { Dependency } from "../source.ts";
import { boringssl } from "./boringssl.ts";
import { lolhtml } from "./lolhtml.ts";
import { tinycc } from "./tinycc.ts";

const directory = "src/quickjs";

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

export const quickjs: Dependency = {
  name: "quickjs",
  enabled: cfg => cfg.engine === "quickjs",

  source: () => ({ kind: "in-tree", path: directory }),

  build: cfg => ({
    kind: "direct",
    sources: ["lokma.c", ...["dtoa.c", "libregexp.c", "libunicode.c"].map(name => join("engine", name))],
    includes: ["."],
    headers: { "units.h": includesOfUnits(cfg) },
    defines: {
      _GNU_SOURCE: true,
      REPORTED_NODEJS_VERSION: cfg.nodejsVersion,
      REPORTED_NODEJS_ABI_VERSION: Number(cfg.nodejsAbiVersion),
      REPORTED_NODEJS_V8_VERSION: cfg.nodejsV8Version,
      ...versionsOfDependencies(cfg),
      ...(cfg.debug ? { BUN_DEBUG: 1 } : {}),
      ...(cfg.windows ? { WIN32_LEAN_AND_MEAN: true, _WIN32_WINNT: 0x0601 } : {}),
    },
    cflags: ["-funsigned-char", "-w"],
  }),

  provides: () => ({ libs: [], includes: [], defines: ["LOKMA_QUICKJS=1"] }),
};
