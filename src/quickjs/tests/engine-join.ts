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
  const addPiece = "--- a/cut.tsv\n+++ b/cut.tsv\n@@ -2,2 +2,3 @@\n core/a.c\tcore\t1\n+core/new.c\tcore\t2\n shared/b.c\tshared\t4\n";
  writeFileSync(change, addPiece.replace(" shared/b.c\tshared\t4", "-shared/b.c\tshared\t4\n+shared/b.c\tshared\t3"));
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  assert.equal(get("quickjs.c"), driver);
  put("occupied", "not a folder");
  writeFileSync(change, addPiece.replace("core/new.c", "occupied/new.c"));
  const original = get("core/a.c");
  assert.match(run("patch", change).stderr.toString(), /invalid piece directory/);
  writeFileSync(change, addPiece.replace("+2,3", "+2,4").replace(" shared/b.c", "+core/New.c\tcore\t3\n shared/b.c"));
  assert.match(run("patch", change).stderr.toString(), /duplicate piece/);
  writeFileSync(change, "--- a/cut.tsv\n+++ b/cut.tsv\n@@ -3 +3,2 @@\n shared/b.c\tshared\t4\n+shared/new.c\tshared\t5\n");
  assert.match(run("patch", change).stderr.toString(), /continued line/);
  assert.equal(get("core/a.c"), original);
  assert.equal(get("quickjs.c"), driver);
  const duplicate = '--- a/quickjs.c\n+++ b/quickjs.c\n@@ -1 +1 @@\n-  # include "quickjs.h"\n+#include "core/new.c"\n';
  const duplicateTail = '--- a/quickjs.c\n+++ b/quickjs.c\n@@ -6 +6,2 @@\n #undef malloc\n+#include "core/new.c"\n';
  const spliced = duplicateTail.replace("+6,2", "+6,3").replace("#include", "#inc\\\n+lude");
  const angle = duplicateTail.replace('"core/new.c"', `<core${"/".repeat(2)}new.c>`);
  for (const patch of [duplicate, duplicateTail, spliced, angle]) {
    writeFileSync(change, patch + addPiece);
    assert.match(run("patch", change).stderr.toString(), /included twice/);
    assert.equal(get("core/a.c"), original);
    assert.equal(get("quickjs.c"), driver);
  }
  const example = spaced.match(/[/]\*.*?\*[/]/)![0].replace("JIT", '\n#include "core/new.c"\n') + "\n";
  const literal = 'const char *s = "\u2028#endif\u2029#include <core/new.c>";\n';
  put("quickjs.c", driver + example + literal);
  writeFileSync(change, addPiece);
  succeeds("patch", change);
  succeeds("check");
  assert.equal(get("core/a.c"), '  # include "../quickjs.h"\n');
  assert.equal(get("core/new.c"), '\t#\tinclude"../local.h"\n#include "/absolute.h"\n');
  succeeds("join", "joined.c");
  assert.equal(readFileSync(join(root, "joined.c"), "utf8"), spaced + example + literal);
  put("quickjs.c", get("quickjs.c").slice(0, -example.length - literal.length));
  const guarded = "#if'A' == 65\nint feature;\n#endif\n" + literal;
  put("shared/b.c", guarded);
  succeeds("check");
  writeFileSync(change, "--- a/cut.tsv\n+++ b/cut.tsv\n@@ -4 +4,2 @@\n shared/b.c\tshared\t4\n+shared/more.c\tshared\t5\n");
  assert.match(run("patch", change).stderr.toString(), /unterminated conditional/);
  assert.equal(get("shared/b.c"), guarded);
  const repeated = "int a;\n\nint b;\n\nint a;\n";
  put("shared/b.c", repeated);
  const shifted = "--- a/cut.tsv\n+++ b/cut.tsv\n@@ -4 +4,2 @@\n-shared/b.c\tshared\t4\n+shared/b.c\tshared\t6\n+shared/more.c\tshared\t8\n";
  writeFileSync(change, shifted);
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  const unrelated = '--- a/quickjs.c\n+++ b/quickjs.c\n@@ -1 +1 @@\n-  # include "quickjs.h"\n+int changed;\n';
  writeFileSync(change, unrelated + shifted);
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  assert.equal(get("shared/b.c"), repeated);
  const adjacent = "int a;\nint b;\n";
  put("shared/b.c", adjacent);
  const appended = "--- a/quickjs.c\n+++ b/quickjs.c\n@@ -4,2 +4,4 @@\n int a;\n int b;\n+\n+int a;\n";
  const partial = "--- a/cut.tsv\n+++ b/cut.tsv\n@@ -4 +4,2 @@\n-shared/b.c\tshared\t4\n+shared/b.c\tshared\t5\n+shared/more.c\tshared\t7\n";
  writeFileSync(change, appended + partial);
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  assert.equal(get("shared/b.c"), adjacent);
  const moved = "int first(void) {\n    return 1;\n}";
  const kept = "int second(void) { return 2; }";
  const prefix = "int prefix;";
  const three = `${moved}\n\n${prefix}\n\n${kept}\n`;
  put("shared/b.c", three);
  const lostPrefix = `--- a/quickjs.c
+++ b/quickjs.c
@@ -4,7 +4,7 @@
+${prefix}
+
+${kept}
+
 int first(void) {
     return 1;
 }
-
-${prefix}
-
-${kept}
`;
  writeFileSync(change, lostPrefix + shifted);
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  assert.equal(get("shared/b.c"), three);
  put("shared/b.c", `${moved}\n\n${kept}\n`);
  succeeds("check");
  const preceding = get("core/new.c");
  put("core/new.c", "int prior;\n" + kept + "\n");
  const steal = `--- a/quickjs.c
+++ b/quickjs.c
@@ -6,3 +6 @@
 }
-
-${kept}
--- a/cut.tsv
+++ b/cut.tsv
@@ -4 +4,2 @@
-shared/b.c\tshared\t4
+shared/b.c\tshared\t3
+shared/first.c\tshared\t4
`;
  writeFileSync(change, steal);
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  assert.equal(get("core/new.c"), "int prior;\n" + kept + "\n");
  put("core/new.c", preceding);
  const extract = `--- a/quickjs.c
+++ b/quickjs.c
@@ -4,5 +4,5 @@
+${kept}
+
 int first(void) {
     return 1;
 }
-
-${kept}
--- a/cut.tsv
+++ b/cut.tsv
@@ -4 +4,2 @@
 shared/b.c\tshared\t4
+shared/first.c\tshared\t6
`;
  writeFileSync(change, extract.replace(`+${kept}`, "+int other;"));
  assert.match(run("patch", change).stderr.toString(), /does not match/);
  const simultaneous = extract.replace("@@ -4,5 +4,5 @@", '@@ -3,6 +3,6 @@\n-#include "/absolute.h"\n+#include "/replacement.h"');
  writeFileSync(change, simultaneous);
  succeeds("patch", change);
  assert.equal(get("core/new.c"), preceding.replace("/absolute.h", "/replacement.h"));
  succeeds("check");
  assert.equal(get("shared/b.c"), `${kept}\n\n`);
  assert.equal(get("shared/first.c"), `${moved}\n`);
} finally {
  rmSync(root, { recursive: true });
}
