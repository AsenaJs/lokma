import fs from "node:fs";
const take = (name: string) => (Bun as any)[name];
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.html", '<script src="./a.ts"></script><p>one</p>');
fs.writeFileSync(folder + "/a.ts", "export const a: number = 1; console.log(a)");
const build = take([..."dliub"].reverse().join(""));
const page = await build({ entrypoints: [folder + "/a.html"] });
console.log(page.success, page.outputs.length);
for (const more of [{ reactCompiler: true }, { compile: { outfile: folder + "/b" } }, { check: true }]) {
  try {
    await build({ entrypoints: [folder + "/a.ts"], ...more });
  } catch {}
  console.log("goes on");
}
fs.rmSync(folder, { recursive: true });
