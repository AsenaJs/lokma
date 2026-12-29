import { chmodSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const files = {
  "a.json": '{"a":1}', "a.jsonc": '{"a":[1,],}', "a.json5": "{a:'x'}", "a.toml": 'a = "x"\n[b]\nc = 1.5', "a.yaml": "a: [1, x]\nb: {c: true}", "a.yml": "- 1",
  "a.xml": "<a><b>1</b></a>", "a.txt": "text\n", "b.txt": "\uFEFFmark", "tsconfig.json": "{/*c*/}", "BIG.JSON": '{"a":2}', "empty.toml": "", "empty.yaml": "", "c.conf": "x = 1", "d.conf": "x = 1", "e.conf": "x = 1", "f.conf": "x = 1", "g.conf": "x = 1", "t.json": '{"a":1}', "y.txt": "a: 1",
  "bad.toml": "[oops", "bad.yaml": "a: [", "bad.json5": "{", "shut.json": "{}", "shut.yaml": "a: 1", "shut.txt": "x",
  "empty.xml": "", "blank.xml": " \n ", "tab.xml": "\t", "long.xml": " ".repeat(33), "blank.yaml": " \n ", "tab.yaml": "\t", "long.yaml": " ".repeat(33), "marked.yaml": "\uFEFF" + " ".repeat(32),
  "blank.json5": " \n ", "tab.json5": "\t", "tab.toml": "\t", "empty.jsonc": "", "tab.jsonc": "\t", "long.jsonc": " ".repeat(33), "open.jsonc": "// c",
};
const folder = mkdtempSync(join(tmpdir(), "g22-"));
for (const [name, text] of Object.entries(files)) writeFileSync(join(folder, name), text);
for (const name of ["shut.json", "shut.yaml", "shut.txt"]) chmodSync(join(folder, name), 0);
const names = [...Object.keys(files).filter(name => !name.endsWith(".conf") && name !== "t.json" && name !== "y.txt"), "none.json", "none.toml", "none.js"].join();
const types = ["c.conf text", "d.conf file", "e.conf bytes", "t.json text", "f.conf toml", "y.txt yaml", "g.conf?raw", "a.toml?raw", "a.toml?url"].join();
const child = Bun.spawnSync([...process.argv.slice(2), names, types], { cwd: folder });
rmSync(folder, { recursive: true });
console.log(child.exitCode, child.stdout.toString(), child.stderr.toString());
