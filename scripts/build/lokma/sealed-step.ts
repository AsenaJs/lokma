/**
 * The step of the build that runs `sealed-programs.ts` on the linked executable, as one more validation of a trimmable
 * link of quickjs-ng on a host that can run it.
 */
import { resolve } from "node:path";
import type { Config } from "../config.ts";
import type { Graph } from "../graph.ts";
import { quote } from "../shell.ts";

export function sealedProgramsStamp(cfg: Config, exeName: string): string | undefined {
  return cfg.engine === "quickjs" && cfg.trimmable && cfg.canRunOnHost && !cfg.darwin
    ? resolve(cfg.buildDir, `${exeName}.sealed-programs-run`)
    : undefined;
}

export function emitSealedPrograms(n: Graph, cfg: Config, exeName: string, built: string): string[] {
  const stamp = sealedProgramsStamp(cfg, exeName);
  if (stamp === undefined) return [];
  const script = resolve(import.meta.dirname, "sealed-programs.ts");
  const q = (p: string) => quote(p, cfg.windows);
  n.rule("sealed_programs", {
    command: `${cfg.jsRuntime} ${q(script)} ${q(built)}`,
    description: `check ${exeName} builds sealed programs that run`,
    stamp: true,
    stream: { name: "check", label: exeName, elapsed: true },
  });
  n.build({ outputs: [stamp], rule: "sealed_programs", inputs: [built], implicitInputs: [script] });
  return [stamp];
}
