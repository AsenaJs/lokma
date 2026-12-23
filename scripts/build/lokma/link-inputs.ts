import { readdirSync } from "node:fs";
import { resolve } from "node:path";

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
