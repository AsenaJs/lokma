import { readdirSync } from "node:fs";
import { resolve } from "node:path";
import type { Config } from "../config.ts";

/** What `writeCutTables` runs and reads of the source tree. A change to one of them relinks. */
export function cutLinkInputs(cwd: string): string[] {
  const scripts = resolve(cwd, "scripts", "build", "lokma");
  return [
    ...readdirSync(scripts)
      .filter(name => name.endsWith(".ts"))
      .sort()
      .map(name => resolve(scripts, name)),
    resolve(cwd, "src", "quickjs", "glue", "asked.tsv"),
    resolve(cwd, "src", "lokma", "cut", "conditions.txt"),
  ];
}

/** Where the link of an executable writes its tables. */
export const tablesOf = (executable: string) => executable + ".cut";

/** The file that the link of `executable` writes beside it, where `cfg` asks for one: an output of the link, and an input of the strip. */
export function cutTablesOf(cfg: CutConfig, executable: string): string[] {
  const hasCut = cfg.linux || (cfg.darwin && cfg.arm64 && cfg.engine === "quickjs");
  return cfg.trimmable && hasCut ? [tablesOf(executable)] : [];
}

type CutConfig = Pick<Config, "trimmable" | "linux" | "darwin" | "arm64" | "engine">;

/**
 * What the command of the strip rule ends with, where the link before it wrote tables. A file for macOS has them in front of
 * its signature, so `macho-postlink` puts them there.
 */
export function addCutTables(cfg: CutConfig): string {
  if (cfg.darwin) return cutTablesOf(cfg, "$in").map(tables => ` --tables=${tables}`).join("");
  return cutTablesOf(cfg, "$in")
    .map(tables => ` && cat ${tables} >> $out`)
    .join("");
}
