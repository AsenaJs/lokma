import { join, relative, resolve } from "node:path";
import type { EngineSources } from "../aot.ts";
import type { Config } from "../config.ts";
import type { Dependency } from "../source.ts";
import { prebuiltDirPrefix, prebuiltEngineSources, webkitReleaseTag, webkitSha256Sums } from "./webkit.ts";

const directoryOf = (cfg: Config): string =>
  resolve(cfg.cacheDir, `${prebuiltDirPrefix(cfg.webkitVersion)}-aot-sources`);

export function aotEngineSources(cfg: Config): EngineSources {
  return prebuiltEngineSources(join(directoryOf(cfg), "Source", "JavaScriptCore", "aot"));
}

export const aotSources: Dependency = {
  name: "aot-sources",
  enabled: cfg => cfg.engine === "quickjs",

  source: cfg => ({
    kind: "prebuilt",
    url: `https://github.com/oven-sh/WebKit/releases/download/${webkitReleaseTag(cfg.webkitVersion)}/bun-webkit-aot-sources.tar.gz`,
    identity: cfg.webkitVersion,
    sha256sums: webkitSha256Sums,
    destDir: directoryOf(cfg),
  }),

  build: () => ({ kind: "none" }),

  provides: cfg => ({
    libs: [],
    includes: [],
    files: aotEngineSources(cfg).schemaInputs.map(file => relative(directoryOf(cfg), file)),
  }),
};
