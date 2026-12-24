import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.ts", "export const a: number = 1;");
console.log((await import(folder + "/a.ts")).a);
fs.rmSync(folder, { recursive: true });
