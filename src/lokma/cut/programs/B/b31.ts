import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/index.tsx", "");
const router = new Bun.FileSystemRouter({ dir: folder, style: "nextjs" });
router.reload();
console.log(router.match("/?a=1").name, router.match("/?a=1").query);
fs.rmSync(folder, { recursive: true });
