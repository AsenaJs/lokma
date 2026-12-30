import { existsSync, readFileSync } from "node:fs";
Bun.openInEditor(process.argv[1], { editor: "code" });
const seen = process.env.SEEN;
for (let i = 0; i < 200 && !existsSync(seen); i++) await Bun.sleep(10);
await Bun.sleep(50);
console.log(existsSync(seen) ? readFileSync(seen, "utf8").trim() : "nobody came");
