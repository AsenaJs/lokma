import os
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

    def compare(self, first, second, status=0, program="value\t1 +\t2\n"):
        source = self.root / "input"
        source.write_text(program)
        out = self.root / "results"
        responses = iter((first, second))

        def run(args, **kwargs):
            if "SAY" in kwargs["env"]:
                Path(kwargs["env"]["SAY"]).write_text("BASELINE compiled 1 refused 0 bytes 1 loops 0\n")
            return subprocess.CompletedProcess(args, status, next(responses), "")

        args = ["tiers.py", "first", str(out), str(source)]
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
        self.assertNotEqual(self.compare(ok, "1\tran\t4\n"), 0)
        self.assertNotEqual(self.compare(ok, ok, program=""), 0)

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
        path.write_bytes(b"")
        self.assertEqual(subprocess.check_output(["limited", "run", binary, path]), b"1\tran\t\n")

    def test_raw(self):
        suite = self.root / "test262"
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


if __name__ == "__main__":
    unittest.main()
