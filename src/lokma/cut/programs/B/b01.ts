import fs from "node:fs";
const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.ts", "export const a: number = 1;");
show(await Bun.build({ entrypoints: [folder + "/a.ts"] }));
fs.rmSync(folder, { recursive: true });
