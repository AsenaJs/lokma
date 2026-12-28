import { appendFileSync, mkdtempSync, rmSync, unwatchFile, watchFile, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
const folder = mkdtempSync(`${tmpdir()}/cut-set-`);
const file = `${folder}/a`;
writeFileSync(file, "");
watchFile(file, { interval: 20 }, now => {
  console.log(now.size);
  unwatchFile(file);
  rmSync(folder, { recursive: true });
});
setTimeout(() => appendFileSync(file, "abc"), 200);
