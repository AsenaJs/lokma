import type { Dependency } from "../source.ts";

const SIMDUTF_COMMIT = "358e33c97848dda568c5b113e1be6acb8d63dfb9";
const SIMDUTF_SHA256 = "48da782f8a8e1d387ddce02a39f88b47aaa1bead5fc5072e1274bcb9e76854a1";

const leftOut = { SIMDUTF_FEATURE_DETECT_ENCODING: 0, SIMDUTF_FEATURE_UTF32: 0 };

export const simdutf: Dependency = {
  name: "simdutf",
  enabled: cfg => cfg.engine === "quickjs",

  source: () => ({
    kind: "github-archive",
    repo: "simdutf/simdutf",
    commit: SIMDUTF_COMMIT,
    sha256: SIMDUTF_SHA256,
  }),

  build: () => ({
    kind: "direct",
    lang: "cxx",
    sources: ["src/simdutf.cpp"],
    includes: ["include", "src"],
    defines: leftOut,
  }),

  provides: () => ({
    libs: [],
    includes: ["include"],
    defines: Object.entries(leftOut).map(([name, value]) => `${name}=${value}`),
  }),
};
