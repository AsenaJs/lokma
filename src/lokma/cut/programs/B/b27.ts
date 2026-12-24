import fs from "node:fs";
const { resolveSync } = Bun;
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.ts", "");
console.log(resolveSync("./a", folder).endsWith("/a.ts"), (await Bun.resolve("./a", folder)).endsWith("/a.ts"));
fs.rmSync(folder, { recursive: true });
