import { mkdtempSync, rmSync, watch, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
const folder = mkdtempSync(`${tmpdir()}/cut-set-`);
const watcher = watch(folder, { ignore: "*.log" } as any, (_, name) => {
  console.log(name);
  watcher.close();
  rmSync(folder, { recursive: true });
});
writeFileSync(`${folder}/a.log`, "");
writeFileSync(`${folder}/a.txt`, "");
