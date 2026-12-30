import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
mkdirSync(join(folder, "a"));
writeFileSync(join(folder, "a", "[id].ts"), "");
const router = new Bun.FileSystemRouter({ dir: folder, style: "nextjs" });
console.log(router.match(new Request("http://x/a/7?b=1"))?.params, router.match("/a/8")?.name);
rmSync(folder, { recursive: true });
