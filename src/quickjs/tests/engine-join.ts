import { strict as assert } from "node:assert";
import { copyFileSync, existsSync, linkSync, mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync } from "node:fs";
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
  const header = join(root, "header.patch");
  writeFileSync(header, "--- /dev/null\n+++ b/shared/api.h\n@@ -0,0 +1 @@\n+int first;\n");
  succeeds("patch", header);
  assert.equal(get("shared/api.h"), "int first;\n");
  const replay = join(root, "replay");
  mkdirSync(join(replay, "shared"), { recursive: true });
  succeeds("join", join(replay, "quickjs.c"));
  writeFileSync(join(replay, "cut.tsv"), manifest);
  assert.match(run("check", replay).stderr.toString(), /missing nested header/);
  writeFileSync(join(replay, "shared/api.h"), "int first;\n");
  succeeds("check", replay);
  put("shared/api.h", '#include "b.c"\n');
  writeFileSync(join(replay, "shared/api.h"), get("shared/api.h"));
  assert.match(run("check").stderr.toString(), /included twice/);
  assert.match(run("check", replay).stderr.toString(), /included twice/);
  put("shared/api.h", '#include "../helper.h"\n');
  put("helper.h", '#include "shared/b.c"\n');
  writeFileSync(join(replay, "shared/api.h"), get("shared/api.h"));
  writeFileSync(join(replay, "helper.h"), get("helper.h"));
  assert.match(run("check").stderr.toString(), /included twice/);
  assert.match(run("check", replay).stderr.toString(), /included twice/);
  put("helper.h", "int helper;\n");
  writeFileSync(join(replay, "helper.h"), get("helper.h"));
  mkdirSync(join(replay, "shared/detail"));
  put("shared/api.h", '#include "detail/types.h"\n');
  writeFileSync(join(replay, "shared/api.h"), get("shared/api.h"));
  writeFileSync(header, "--- /dev/null\n+++ b/shared/detail/types.h\n@@ -0,0 +1 @@\n+int type;\n");
  succeeds("patch", header);
  assert.equal(get("shared/detail/types.h"), "int type;\n");
  writeFileSync(join(replay, "shared/detail/types.h"), "int different;\n");
  assert.match(run("check", replay).stderr.toString(), /differs from the patched header/);
  writeFileSync(join(replay, "shared/detail/types.h"), get("shared/detail/types.h"));
  succeeds("check", replay);
  writeFileSync(header, "--- a/shared/detail/types.h\n+++ b/shared/detail/types.h\n@@ -1 +1 @@\n-int type;\n+int changed;\n");
  succeeds("patch", header);
  assert.equal(get("shared/detail/types.h"), "int changed;\n");
  writeFileSync(header, '--- a/quickjs.c\n+++ b/quickjs.c\n@@ -1 +1 @@\n-int a;\n+int changed;\n--- a/shared/detail/types.h\n+++ b/shared/detail/types.h\n@@ -1 +1 @@\n-int changed;\n+#include "../b.c"\n');
  assert.match(run("patch", header).stderr.toString(), /included twice/);
  assert.equal(get("shared/detail/types.h"), "int changed;\n");
  assert.equal(get("core/a.c"), "int a;\nint aa;\n");
  assert.equal(get("cut.tsv"), manifest);
  writeFileSync(header, "--- a/shared/detail/types.h\n+++ /dev/null\n@@ -1 +0,0 @@\n-int changed;\n");
  succeeds("patch", header);
  assert.equal(existsSync(join(engine, "shared/detail/types.h")), false);
  rmSync(join(replay, "shared/detail/types.h"));
  if (process.platform !== "win32") {
    symlinkSync(replay, join(engine, "shared/alias"));
    writeFileSync(header, "--- /dev/null\n+++ b/shared/alias/detail/extra.h\n@@ -0,0 +1 @@\n+int extra;\n");
    assert.match(run("patch", header).stderr.toString(), /invalid header path/);
    assert.equal(existsSync(join(replay, "detail/extra.h")), false);
    rmSync(join(engine, "shared/alias"));
  }
  put("shared/api.h", "int first;\n");
  writeFileSync(join(replay, "shared/api.h"), get("shared/api.h"));
  writeFileSync(header, "--- a/shared/api.h\n+++ b/shared/api.h\n@@ -1 +1 @@\n-int first;\n+int second;\n");
  succeeds("patch", header);
  assert.equal(get("shared/api.h"), "int second;\n");
  assert.match(run("check", replay).stderr.toString(), /differs from the patched header/);
  writeFileSync(header, "--- /dev/null\n+++ b/shared/detail.c/types.h\n@@ -0,0 +1 @@\n+int extra;\n");
  assert.match(run("patch", header).stderr.toString(), /unsupported.*detail\.c/);
  assert.equal(existsSync(join(engine, "shared/detail.c")), false);
  writeFileSync(header, "--- /dev/null\n+++ b/shared/extra.c\n@@ -0,0 +1 @@\n+int extra;\n");
  assert.match(run("patch", header).stderr.toString(), /unsupported.*shared[\\/]extra\.c/);
  assert.equal(get("shared/api.h"), "int second;\n");
  writeFileSync(header, "--- a/shared/api.h\n+++ /dev/null\n@@ -1 +0,0 @@\n-int second;\n");
  succeeds("patch", header);
  assert.throws(() => get("shared/api.h"), /ENOENT/);
  assert.match(run("check", replay).stderr.toString(), /missing nested header/);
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
  const bom = "\uFEFF#include <dir//file.h> /*\n#endif\n*/\n";
  put("core/a.c", bom);
  succeeds("check");
  put("core/a.c", "int a;\nint x;\nint aa;\n");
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
  for (const whitespace of ["\f", "\v"]) {
    put("quickjs.c", driver + "// example \\" + whitespace + "\n%:include \"core/a.c\"\n");
    succeeds("check");
  }
  for (const prefix of ["%:", "\f#", "\v#"]) {
    put("quickjs.c", driver + prefix + 'include "core/a.c"\n');
    assert.match(run("check").stderr.toString(), /included twice/);
  }
  put("quickjs.c", driver + '#include "core/A.c"\n');
  const ignoresCase = existsSync(join(engine, "core/A.c"));
  if (ignoresCase) assert.match(run("check").stderr.toString(), /included twice/);
  else {
    succeeds("check");
    linkSync(join(engine, "core/a.c"), join(engine, "core/A.C"));
    put("quickjs.c", driver + '#include "core/A.C"\n');
    assert.match(run("check").stderr.toString(), /included twice/);
    rmSync(join(engine, "core/A.C"));
    symlinkSync("a.c", join(engine, "core/A.C"));
    assert.match(run("check").stderr.toString(), /included twice/);
    rmSync(join(engine, "core/A.C"));
  }
  put("quickjs.c", driver);
  const angle = duplicateTail.replace('"core/new.c"', `<core${"/".repeat(2)}new.c>`);
  const aliases = ["%:", "\f#", "\v#"].map(prefix => duplicateTail.replace("#include", prefix + "include"));
  if (ignoresCase && process.platform !== "win32") symlinkSync("missing", join(engine, "core/A-link"));
  if (ignoresCase) aliases.push(duplicateTail.replace("core/new.c", "core/New.c"));
  if (existsSync(join(engine, "Core"))) aliases.push(duplicateTail.replace("core/new.c", "Core/new.c"));
  for (const patch of [duplicate, duplicateTail, spliced, angle, angle.replace("#include", "%:include"), ...aliases]) {
    writeFileSync(change, patch + addPiece);
    assert.match(run("patch", change).stderr.toString(), /included twice/);
    assert.equal(get("core/a.c"), original);
    assert.equal(get("quickjs.c"), driver);
  }
  if (!ignoresCase) {
    symlinkSync("new.c", join(engine, "core/New.C"));
    writeFileSync(change, duplicateTail.replace("core/new.c", "core/New.C") + addPiece);
    assert.match(run("patch", change).stderr.toString(), /included twice/);
    assert.equal(existsSync(join(engine, "core/new.c")), false);
    assert.equal(get("quickjs.c"), driver);
    rmSync(join(engine, "core/New.C"));
    symlinkSync("core", join(engine, "alias"));
    symlinkSync("../alias/new.c", join(engine, "core/New.C"));
    assert.match(run("patch", change).stderr.toString(), /included twice/);
    assert.equal(existsSync(join(engine, "core/new.c")), false);
    rmSync(join(engine, "core/New.C"));
    rmSync(join(engine, "alias"));
    if (!existsSync(join(engine, "Core"))) {
      mkdirSync(join(engine, "Fresh"));
      symlinkSync("../fresh/new.c", join(engine, "Fresh/New.C"));
      writeFileSync(change, duplicateTail.replace("core/new.c", "Fresh/New.C") + addPiece.replace("core/new.c", "fresh/new.c"));
      assert.match(run("patch", change).stderr.toString(), /unresolved include alias/);
      assert.equal(existsSync(join(engine, "fresh")), false);
      rmSync(join(engine, "Fresh"), { recursive: true });
    }
    const twoPieces = addPiece.replace("+2,3", "+2,4").replace(" shared/b.c", "+extra/b.c\tcore\t3\n shared/b.c");
    writeFileSync(change, duplicateTail.replace("core/new.c", "core/New.C") + twoPieces);
    symlinkSync("../extra/../core/new.c", join(engine, "core/New.C"));
    assert.match(run("patch", change).stderr.toString(), /unresolved include alias/);
    assert.equal(existsSync(join(engine, "core/new.c")), false);
    rmSync(join(engine, "core/New.C"));
    writeFileSync(change, duplicateTail.replace("core/new.c", "core/New.C") + addPiece);
    mkdirSync(join(root, "other/sub"), { recursive: true });
    writeFileSync(join(root, "other/new.c"), "int other;\n");
    symlinkSync(join(root, "other/sub"), join(engine, "core/sub"));
    symlinkSync("sub/../new.c", join(engine, "core/New.C"));
    succeeds("patch", change);
    rmSync(join(engine, "core/New.C"));
    rmSync(join(engine, "core/sub"));
    put("core/a.c", original);
    rmSync(join(engine, "core/new.c"));
    put("cut.tsv", manifest.replace("\t3\n", "\t4\n"));
    put("quickjs.c", driver);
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
  put("shared/b.c", '%:include "../local.h"\n');
  succeeds("join", "digraph.c");
  assert.ok(readFileSync(join(root, "digraph.c"), "utf8").includes('%:include "local.h"\n'));
  succeeds("split", "digraph.c");
  assert.equal(get("shared/b.c"), '%:include "../local.h"\n');
  const examples = `/*\n%:include "local.h"\n*/\n#define X \\\n%:include "local.h"\n// x \\\n#include "../local.h"\n`;
  put("shared/b.c", examples + '#inc\\\nlude "../real.h"\n');
  succeeds("check");
  succeeds("join", "examples.c");
  assert.ok(readFileSync(join(root, "examples.c"), "utf8").includes(examples + '#inc\\\nlude "real.h"\n'));
  put("shared/b.c", '#include "..\\\n/local.h"\n');
  succeeds("join", "prefix.c");
  assert.ok(readFileSync(join(root, "prefix.c"), "utf8").includes('#include "\\\nlocal.h"\n'));
  put("shared/b.c", '#include "../\\\nlocal.h"\n');
  succeeds("check");
  const gapInclude = "#include /*\n#endif\n*/ <stdio.h>\n";
  const stringize = "#define STR(include) #include <x /* >\n#endif\n*/\n";
  const slashHeader = "#include <dir//file.h> /*\n#endif\n*/\n";
  for (const source of [gapInclude, stringize, "\f" + slashHeader, "\v" + slashHeader]) {
    put("shared/b.c", source);
    succeeds("join", "directives.c");
    succeeds("split", "directives.c");
    assert.equal(get("shared/b.c"), source);
    put("shared/b.c", source + "#endif\n");
    assert.match(run("check").stderr.toString(), /unmatched conditional/);
  }
  put("shared/b.c", "\f/* leading */ # /* gap */ include /*\n#endif\n*/ <core//a.c>\n");
  assert.match(run("check").stderr.toString(), /included twice/);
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
