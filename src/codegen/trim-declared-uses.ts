/// Writes what `src/codegen/builtins/host/features-*.builtins.ts` declare as `BuiltinEntry[]` of `scripts/build/trim/types.ts`, for
/// `builtinFeatureUses()` of `bun:internal-for-testing`. The files are written for the generator of WebKit, which this tree does
/// not have: they run here against a stand-in for `bun-builtins-table` that keeps the paths and the features only.
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import type { BuiltinEntry, BuiltinKind } from "../../scripts/build/trim/types.ts";
import { readOptions, writeOutputs } from "./generator.ts";

const { output } = readOptions({ output: "path" });

const host = join(import.meta.dir, "builtins", "host");
const transpiler = new Bun.Transpiler({ loader: "ts" });

type Use = string | { feature: string };
type Line = { path: string; uses: { feature: string; isConditional: boolean }[] };

function anything(): any {
  const stub: any = new Proxy(function () {}, {
    get: (_, key) =>
      key === Symbol.toPrimitive ? () => "" : key === Symbol.iterator ? [][Symbol.iterator].bind([]) : stub,
    apply: () => stub,
  });
  return stub;
}

const lineOf = (path: string, uses: readonly Use[], isConditional: boolean): Line => ({
  path,
  uses: uses.map(use =>
    typeof use === "string" ? { feature: use, isConditional } : { feature: use.feature, isConditional: true },
  ),
});

const table = new Proxy(
  {
    declarations: (...lines: unknown[]) => lines.flat(Infinity),
    extend: (path: string, spec: { usesFeature?: Use[] }) => lineOf(path, spec.usesFeature ?? [], false),
    fn: (path: string, overloads: { usesFeature?: Use[] }[]) =>
      overloads.map((overload, index) => lineOf(path, overload.usesFeature ?? [], index > 0)),
  } as Record<string | symbol, unknown>,
  { get: (known, key) => known[key] ?? anything() },
);

function evaluate(file: string, names: Record<string, unknown>): Record<string, unknown> {
  const source = readFileSync(join(host, file), "utf8").replace(/^import [\s\S]*?from "[^"]+";$/gm, "");
  const code = transpiler
    .transformSync(source)
    .replace(/^export default /m, "exported.default = ")
    .replace(/^export const (\w+)/gm, "const $1 = exported.$1");
  const exported: Record<string, unknown> = {};
  new Function("exported", ...Object.keys(names), code)(exported, ...Object.values(names));
  return exported;
}

const names = {
  b: table,
  pathOfNativeBinding: (kind: string, file: string, symbol: string) => `native:${kind}:${file}:${symbol}`,
  TLSOptions: { names: [] },
};
const shared = { ...names, ...evaluate("external-values.ts", names) };

const uses = new Map<string, Map<string, boolean>>();
for (const file of ["bun", "node", "process", "web"]) {
  for (const line of evaluate(`features-${file}.builtins.ts`, shared).default as Line[]) {
    if (typeof line.path !== "string" || line.uses.some(use => typeof use.feature !== "string")) {
      throw new Error(
        `features-${file}.builtins.ts declares a line that the stand-in for bun-builtins-table does not know`,
      );
    }
    let features = uses.get(line.path);
    if (features === undefined) uses.set(line.path, (features = new Map()));
    for (const { feature, isConditional } of line.uses) {
      features.set(feature, (features.get(feature) ?? true) && isConditional);
    }
  }
}

/** A binding that only the modules for Bun's own tests name uses their feature, whether a line lists it or not. */
function addBindingsOfModulesForTests() {
  const modules = join(import.meta.dir, "..", "js");
  const kinds: Record<string, string> = { cpp: "Cpp", newCppFunction: "NewCppFunction", bindgen: "Bindgen" };
  const nativeCall = /\$(cpp|newCppFunction|bindgen)\(\s*"([^"\n]+)"\s*,\s*"([^"\n]+)"/g;
  const namedByOthers = new Set<string>();
  const namedByTests = new Set<string>();
  for (const file of readdirSync(modules, { recursive: true, encoding: "utf8" })) {
    if (!file.endsWith(".ts")) continue;
    const isForTests = file === "internal-for-testing.ts" || file === "internal/test/binding.ts";
    for (const [, macro, nativeFile, symbol] of readFileSync(join(modules, file), "utf8").matchAll(nativeCall)) {
      if (nativeFile!.endsWith("_test.bind.ts")) continue;
      (isForTests ? namedByTests : namedByOthers).add(`native:${kinds[macro!]}:${nativeFile}:${symbol}`);
    }
  }
  for (const path of [...namedByTests].sort()) {
    if (!namedByOthers.has(path) && !uses.has(path)) uses.set(path, new Map([["InternalForTesting", false]]));
  }
}

addBindingsOfModulesForTests();

/**
 * Tells modules, native bindings and prototype objects apart, as the tests do. The path alone does not say what else an
 * entry is: a constructor, a namespace or an accessor is a `Function` here.
 */
function kindOf(path: string): BuiltinKind {
  if (path.startsWith("native:")) return "NativeBinding";
  if (path.startsWith("internal/")) return "InternalModule";
  if (/^(node|bun):[^.]*$/.test(path) || path === "undici" || path === "node-fetch") return "Module";
  if (path.startsWith("%")) return "Prototype";
  return "Function";
}

const entries: BuiltinEntry[] = Array.from(uses, ([path, features], id) => ({
  id,
  path,
  kind: kindOf(path),
  uses: Array.from(
    features,
    ([feature, isConditional]) => ({ feature, isConditional }) as BuiltinEntry["uses"][number],
  ),
  nativeSymbols: [],
  hasHiddenRoot: /^(%|native:|node:|bun:)/.test(path),
}));

writeOutputs(new Map([[output, JSON.stringify(entries)]]));
