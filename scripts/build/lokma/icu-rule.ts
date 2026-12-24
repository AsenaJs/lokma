/** The steps that put ICU's data into the build with quickjs-ng. `icu-package.ts` says what it makes of them. */
import { resolve } from "node:path";
import { shJoin } from "../codegen.ts";
import { cc } from "../compile.ts";
import type { Config } from "../config.ts";
import type { Graph } from "../graph.ts";

/** Returns the object that holds the data. */
export function icuPackageObject(n: Graph, cfg: Config, flags: string[]): string {
  const script = resolve(cfg.cwd, "scripts", "build", "lokma", "icu-package.ts");
  const assembly = resolve(cfg.codegenDir, "icu_items.S");
  const items = resolve(cfg.codegenDir, "icu_items.bin");
  n.build({
    outputs: [assembly, items],
    rule: "codegen_bun",
    inputs: [script],
    implicitInputs: [cfg.bun],
    vars: { cwd: cfg.cwd, desc: "icu_items.bin", args: shJoin(cfg, [script, cfg.codegenDir, ...(cfg.darwin ? ["macho"] : [])]) },
  });
  return cc(n, cfg, assembly, { flags, implicitInputs: [items] });
}
