import ast
import os
import re
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent


class DriverTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def compare(self, first, second, status=0, program="value\t1 +\t2\n", compiled=1, strict=False):
        source = self.root / "input"
        source.write_text(program)
        out = self.root / "results"
        responses = iter((first, second))

        def run(args, **kwargs):
            if "SAY" in kwargs["env"]:
                Path(kwargs["env"]["SAY"]).write_text(f"BASELINE compiled {compiled} refused 0 bytes 1 loops 0\n")
            return subprocess.CompletedProcess(args, status, next(responses), "")

        args = ["tiers.py", "first", str(out), *(["--strict"] if strict else []), str(source)]
        with patch.dict(os.environ, {}, clear=True), patch.object(sys, "argv", args), patch.object(subprocess, "run", run):
            with self.assertRaises(SystemExit) as result:
                runpy.run_path(str(HERE / "tiers.py"))
        return result.exception.code

    def test_tiers(self):
        ok = "1\tran\t3\n"
        self.assertEqual(self.compare(ok, ok), 0)

    def test_tabs(self):
        self.assertEqual(self.compare("1\tran\t3\n", "1\tran\t3\n"), 0)
        self.assertEqual((self.root / "results/list").read_text(), "1 +\t2\n")

    def test_failures(self):
        ok = "1\tran\t3\n"
        for row in ("", "1\tcrash\texit 1\n", "1\tslow\tno end\n", "1\tdoor\tmissing\n", ok + ok,
                    "2\tran\t3\n", "bad\n"):
            with self.subTest(row=row):
                self.assertNotEqual(self.compare(row, row), 0)
        self.assertNotEqual(self.compare(ok, ok, status=1), 0)
        self.assertFalse((self.root / "results/interpreter.raw").exists())
        self.assertNotEqual(self.compare(ok, ok, compiled=0), 0)
        self.assertNotEqual(self.compare(ok, "1\tthrew\t3\n"), 0)
        self.assertNotEqual(self.compare(ok, "1\tran\t4\n"), 0)
        self.assertNotEqual(self.compare(ok, ok, program=""), 0)
        partial = ok + "2\tdoor\tmissing\n"
        self.assertNotEqual(self.compare(partial, partial, program="value\t3\nvalue\t4\n", strict=True), 0)

    def test_batch(self):
        binary = self.root / "batch"
        source = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) exit(1); } while (0)
#include "batch_io.h"
int main(int argc, char **argv)
{
    size_t length;
    char *data = readFile(argv[1], &length);
    CHECK(data && !data[length]);
    Child c = { .number = 1, .answer = tmpfile(), .errors = tmpfile() };
    CHECK(c.answer && c.errors);
    c.pid = fork();
    CHECK(c.pid >= 0);
    if (!c.pid) {
        fputc(argc - 2, c.answer);
        CHECK(fwrite(data, 1, length, c.answer) == length);
        CHECK(!fflush(c.answer));
        _Exit(0);
    }
    int status;
    CHECK(waitpid(c.pid, &status, 0) == c.pid);
    judge(&c, status);
    free(data);
    return 0;
}
'''
        subprocess.run(["limited", "free", "clang", "-std=gnu23", "-fsanitize=address,undefined",
                        "-I", HERE, "-x", "c", "-", "-o", binary], input=source.encode(), cwd=self.root, check=True)
        path = self.root / "data"
        for prefix in (b"", b"a" * 70000):
            path.write_bytes(prefix + b"\xff\x00\t\r\n\\n")
            result = subprocess.run(["limited", "run", binary, path], capture_output=True, check=True)
            self.assertEqual(result.stdout, b"1\tran\t" + prefix + b"\xff\\0\\t\\r\\n\\\\n\n")
        path.write_bytes(b"1")
        self.assertEqual(subprocess.check_output(["limited", "run", binary, path, "throw"]), b"1\tthrew\t1\n")
        self.assertEqual(subprocess.check_output(["limited", "run", binary, path, "defer", "row"]), b"1\tnot run\t1\n")
        path.write_bytes(b"")
        self.assertEqual(subprocess.check_output(["limited", "run", binary, path]), b"1\tran\t\n")

    def test_file_programs(self):
        (self.root / "case.js").write_text("1 +\n2")
        rows = "1\tran\t3\n2\tran\t3\n"
        inputs = "value\t3\nvalue\t@case.js\n"
        self.assertEqual(self.compare(rows, rows, program=inputs, strict=True), 0)
        self.assertEqual((self.root / "results/list").read_text(), "3\n@../case.js\n")
        for bad in ("bad", "value\t", "\t3", "value\t@missing.js"):
            self.assertNotEqual(self.compare(rows, rows, program=inputs + bad, strict=True), 0)

    def test_output_directory(self):
        build = HERE.parents[2] / "tools/jsc/build.py"
        root = self.root / "quickjs"
        script = root / "tools/jsc/build.py"
        script.parent.mkdir(parents=True)
        script.write_bytes(build.read_bytes())
        (root / "engine").mkdir()
        header = root / "engine/input.h"
        header.write_text("original")
        alias = self.root / "alias"
        alias.symlink_to(root)
        out = self.root / "out"
        out.mkdir()
        (out / "engine").symlink_to(root / "engine")
        for dest in (root, alias, out):
            result = subprocess.run([sys.executable, "-I", script, dest], capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("separate from engine sources", result.stderr)
            self.assertFalse(header.is_symlink())
            self.assertEqual(header.read_text(), "original")

    def test_magic(self):
        build = HERE.parents[2] / "tools/jsc/build.py"
        tree = ast.parse(build.read_text())
        names = ("functions", "blank", "omit_unused_magic")
        tree.body = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name in names]
        scope = dict(re=re)
        exec(compile(tree, str(build), "exec"), scope)
        objects = self.root / "objects.c"
        unit = self.root / "unit.c"
        source = "typedef int JSValue;\nstatic JSValue js_call_c_function_data_magic(int a,\n int b)\n{\n    return a + b;\n}\nint after;\n"
        unit.write_text('#include "objects.c"\n#ifdef CALL\n#define APPLY js_call_c_function_data_magic\nint caller(void) { return APPLY(1, 2); }\n#endif\n')
        for flags in ([], ["-DCALL"]):
            objects.write_text(source)
            processed = subprocess.check_output(["limited", "free", "clang", *flags, "-E", "-P", unit], text=True)
            scope["omit_unused_magic"](objects, processed)
            self.assertEqual(objects.read_text(), source if flags else "typedef int JSValue;\n" + "\n" * 5 + "int after;\n")
            subprocess.run(["limited", "free", "clang", *flags, "-fsyntax-only", unit], check=True)

    def test_compiler_tiers(self):
        build = HERE.parents[2] / "tools/jsc/build.py"
        tree = ast.parse(build.read_text())
        tree.body = [node for node in tree.body if isinstance(node, ast.Assign)
                     and isinstance(node.targets[0], ast.Name)
                     and node.targets[0].id in ("FOLDERS", "SANITIZERS", "FLAGS", "common")]
        for kind in ("test", "fast", "full", "tsan"):
            with self.subTest(kind=kind):
                scope = dict(kind=kind, out=self.root, target=[])
                exec(compile(tree, str(build), "exec"), scope)
                for flags in (scope["FLAGS"], scope["common"]):
                    for name in ("LOKMA_JIT", "LOKMA_DFG", "LOKMA_FTL", "LOKMA_JIT_TESTS"):
                        self.assertIn("-D" + name, flags)

    def test_compiler_failure(self):
        build = HERE.parents[2] / "tools/jsc/build.py"
        tree = ast.parse(build.read_text())
        tree.body = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name in ("errors", "renew")]
        manifest = self.root / "engine.tsv"
        original = b"what\tfile\tname\twhy\nstops\tcore/objects.c\tmissing\tunsupported\n"
        manifest.write_bytes(original)
        scope = dict(re=re, sys=sys, FLAGS=[], out=self.root, quickjs=self.root,
                     rows=manifest, files=[], text={}, write=lambda: None)
        exec(compile(tree, str(build), "exec"), scope)
        for status, stderr in ((1, "clang unavailable"), (-9, ""), (137, "")):
            scope["run"] = lambda *args: subprocess.CompletedProcess(args, status, "", stderr)
            with self.assertRaises(SystemExit):
                scope["renew"]()
            self.assertEqual(manifest.read_bytes(), original)

        def fail_final(*args, **kwargs):
            if kwargs.get("check"):
                raise subprocess.CalledProcessError(1, args)
            return subprocess.CompletedProcess(args, 0, "", "")

        scope["run"] = fail_final
        with self.assertRaises(subprocess.CalledProcessError):
            scope["renew"]()
        self.assertEqual(manifest.read_bytes(), original)

    def test_table(self):
        rows = self.root / "rows"
        rows.write_text(".\t-\t\t/suite/test/language/a.js\n.\t-\t\t/suite/test/built-ins/RegExp/prototype/test/b.js\nml\tSyntaxError\t\t/suite/test/language/c.js\n")
        said = self.root / "said"
        said.write_text("1\tran\tok\n2\tdoor\toperation\n3\tnot run\tnegative phase deferred\n")
        errors = self.root / "errors"
        errors.write_text("")
        doors = self.root / "doors"
        doors.write_text("name\tfile\tstatus\towner\noperation\ta\tb\t1.N4\n")
        result = subprocess.check_output([sys.executable, "-I", HERE / "test262.py", "table",
                                          rows, said, errors, doors, self.root / "programs"], text=True)
        self.assertIn("ALL\t3\t1\t0\t1\t0\t0\t1", result)
        self.assertIn("operation\t1.N4\tbuilt-ins/RegExp/prototype/test/b.js", result)
        rows.write_text(rows.read_text().replace("/suite/test/", "/repo/test/test262/test/"))
        result = subprocess.check_output([sys.executable, "-I", HERE / "test262.py", "table",
                                          rows, said, errors, doors, self.root / "programs"], text=True)
        self.assertIn("operation\t1.N4\tbuilt-ins/RegExp/prototype/test/b.js", result)

    def test_raw(self):
        suite = self.root / "suite"
        harness = suite / "harness"
        harness.mkdir(parents=True)
        (harness / "assert.js").write_text("globalThis.loaded = true")
        (harness / "sta.js").write_text("globalThis.ready = true")
        test = suite / "test/raw.js"
        test.parent.mkdir()
        test.write_text("if (globalThis.loaded || globalThis.ready) throw Error('unexpected harness')")
        rows = self.root / "rows"
        rows.write_text(f"r\t-\t\t{test}\n")
        result = subprocess.check_output(["limited", "run", "bun", HERE / "test262_bun.ts", rows, suite])
        self.assertEqual(result, b"raw.js\tok\n")
        (harness / "bad.js").write_text("throw new TypeError()")
        test.write_text("if ($262.createRealm(null).global === globalThis) throw Error()")
        rows.write_text(f".\t-\t\t{test}\n")
        result = subprocess.check_output(["limited", "run", "bun", HERE / "test262_bun.ts", rows, suite])
        self.assertEqual(result, b"raw.js\tok\n")
        test.write_text("print('ok')")
        rows.write_text(f"a\t-\t\t{test}\nm\t-\t\t{test}\n.\tTypeError\tbad.js\t{test}\n")
        result = subprocess.check_output(["limited", "run", "bun", HERE / "test262_bun.ts", rows, suite], text=True)
        self.assertEqual(result.splitlines(), ["raw.js\tasync failure: ok", "raw.js\tnot run: module", "raw.js\tharness failed"])
        test.write_text("throw new SyntaxError()")
        rows.write_text(f"p\tSyntaxError\t\t{test}\nt\tSyntaxError\t\t{test}\n")
        result = subprocess.check_output(["limited", "run", "bun", HERE / "test262_bun.ts", rows, suite], text=True)
        self.assertEqual(result.splitlines(), ["raw.js\tno SyntaxError", "raw.js\tok"])


if __name__ == "__main__":
    unittest.main()
