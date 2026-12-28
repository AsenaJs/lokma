import fs from "node:fs";
const name = [..."cnySevloser"].reverse().join("");
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.ts", "");
console.log(Bun[name]("./a", folder).endsWith("/a.ts"));
fs.rmSync(folder, { recursive: true });
