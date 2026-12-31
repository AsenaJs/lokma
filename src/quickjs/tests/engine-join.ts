import { strict as assert } from "node:assert";
import { copyFileSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const root = mkdtempSync(join(tmpdir(), "engine-join-test-"));
const engine = join(root, "engine");
const tool = join(root, "tools/engine-join.ts");
const put = (name: string, text: string) => writeFileSync(join(engine, name), text);
const get = (name: string) => readFileSync(join(engine, name), "utf8");
const manifest = "file\thalf\tfirst_line\ncore/a.c\tcore\t1\nshared/b.c\tshared\t3\n";
const driver = '#include "core/a.c"\n#include "shared/b.c"\n\n#undef malloc\n';

function run(...args: string[]) {
  return Bun.spawnSync([process.execPath, tool, ...args], { cwd: root });
}
function succeeds(...args: string[]) {
  const done = run(...args);
  assert.equal(done.exitCode, 0, done.stderr.toString());
}

try {
  for (const path of ["tools", "engine/core", "engine/shared"]) mkdirSync(join(root, path), { recursive: true });
  copyFileSync(join(import.meta.dir, "../tools/engine-join.ts"), tool);
  put("quickjs.c", driver);
  put("cut.tsv", manifest);
  put("core/a.c", "int a;\nint aa;\n");
  put("shared/b.c", "int b;\n");
  succeeds("check");
  put("cut.tsv", manifest.replaceAll("\n", "\r\n"));
  succeeds("check");
  put("cut.tsv", manifest);
  mkdirSync(join(engine, "core/sub"), { recursive: true });
  put("core/sub/extra.c", "int extra;\n");
  assert.match(run("check").stderr.toString(), /core\/sub\/extra\.c is not in cut\.tsv/);
  rmSync(join(engine, "core/sub"), { recursive: true });
  put("quickjs.c", driver + '# include "./core/../core/a.c"\n');
  assert.match(run("check").stderr.toString(), /included twice/);
  put("quickjs.c", driver + "#include <core/a.c>\n");
  assert.match(run("check").stderr.toString(), /included twice/);
  put("quickjs.c", driver + `#include /* dup */ "core/a.c"\n`);
  assert.match(run("check").stderr.toString(), /included twice/);
  put("quickjs.c", driver + '#include \\\n"core/a.c"\n');
  assert.match(run("check").stderr.toString(), /included twice/);
  put("quickjs.c", driver.replace('#include "shared/b.c"\n', ""));
  put("cut.tsv", manifest.split("shared/b.c")[0]);
  assert.match(run("check").stderr.toString(), /not in cut.tsv/);
  put("quickjs.c", driver);
  put("cut.tsv", manifest.replace("\t3\n", "\t2\n"));
  assert.match(run("check").stderr.toString(), /first line/);
  put("cut.tsv", manifest.replaceAll("\n", "\r\n"));
  const change = join(root, "change.patch");
  writeFileSync(change, "--- a/quickjs.c\n+++ b/quickjs.c\n@@ -1,2 +1,3 @@\n int a;\n+int x;\n int aa;\n");
  succeeds("patch", change);
  assert.equal(get("cut.tsv"), manifest.replace("\t3\n", "\t4\n"));
  succeeds("join", "whole.c");
  succeeds("split", "whole.c");
  succeeds("check");
  assert.equal(get("core/a.c"), "int a;\nint x;\nint aa;\n");
  assert.equal(get("shared/b.c"), "int b;\n");
  writeFileSync(change, "--- a/quickjs.c\n+++ b/quickjs.c\n@@ -3,2 +3,1 @@\n-int aa;\n-int b;\n+int ab;\n");
  assert.match(run("patch", change).stderr.toString(), /goes over the border/);
  assert.equal(get("core/a.c"), "int a;\nint x;\nint aa;\n");
  succeeds("check");
  writeFileSync(change, "--- a/quickjs.c\n+++ b/quickjs.c\n@@ -5 +5 @@\n-#undef malloc\n+#undef  malloc\n");
  assert.match(run("patch", change).stderr.toString(), /tail marker/);
  assert.equal(get("quickjs.c"), driver);
  writeFileSync(change, '--- a/quickjs.c\n+++ b/quickjs.c\n@@ -1 +1 @@\n-int a;\n+#include "table.inc"\n--- /dev/null\n+++ b/table.inc\n@@ -0,0 +1 @@\n+int a;\n');
  assert.match(run("patch", change).stderr.toString(), /unsupported.*table\.inc/);
  assert.equal(get("core/a.c"), "int a;\nint x;\nint aa;\n");
  const spaced = `  # include "quickjs.h"\n\t#\tinclude"local.h"\n#include "/absolute.h"\n#include /* JIT */ \\\n"../jit/t2.h"\n#undef malloc\n`;
  writeFileSync(join(root, "spaced.c"), spaced);
  succeeds("split", "spaced.c");
  assert.equal(get("core/a.c"), '  # include "../quickjs.h"\n\t#\tinclude"../local.h"\n#include "/absolute.h"\n');
  assert.equal(get("shared/b.c"), `#include /* JIT */ \\\n"../../jit/t2.h"\n`);
  succeeds("join", "joined.c");
  assert.equal(readFileSync(join(root, "joined.c"), "utf8"), spaced);
  succeeds("check");
} finally {
  rmSync(root, { recursive: true });
}
