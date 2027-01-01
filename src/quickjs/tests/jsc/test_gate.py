import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
GATE = HERE / "gate.py"
SELECT = runpy.run_path(GATE)["select"]


def copy_fixture(source, root):
    def exclude_output(directory, names):
        return [root.name] if Path(directory) == root.parent else []

    for part in ("jsc", "tests/jsc"):
        shutil.copytree(source / part, root / "src/quickjs" / part, ignore=exclude_output)


class GateTests(unittest.TestCase):
    def test_selection(self):
        paths = ["src/quickjs/jsc/jit/RegisterSet.c", "src/quickjs/tests/jsc/register_set.c"]
        expected = {"register_set", "b3/stackmap_params"}
        if (HERE / "b3/check_special.sh").exists():
            expected.add("b3/check_special")
            for source in ("B3CheckSpecial", "air/AirCCallSpecial"):
                self.assertIn("b3/check_special", SELECT([f"src/quickjs/jsc/b3/{source}.c"]))
        self.assertEqual(set(SELECT(paths)), expected)
        self.assertIn("testdfggraph", SELECT(["src/quickjs/jsc/dfg/DFGGraph.c"]))
        self.assertEqual(set(SELECT(["src/quickjs/tests/jsc/gate.py"])), {"options_defaults", "gate"})
        self.assertIn("testdfgchecks", SELECT(["src/quickjs/jsc/dfg/DFGDoesGCCheck.h"]))
        for source in ("EliminateDeadCode", "PureCSE", "EliminateCommonSubexpressions", "HoistLoopInvariantValues"):
            self.assertIn("b3/replay", SELECT([f"src/quickjs/jsc/b3/B3{source}.c"]))
            phase = source[0].lower() + source[1:]
            self.assertIn(f"before {phase}:", (HERE / "b3/round_trip.txt").read_text())
        for invalid in ([], ["/invalid"], ["other"], ["src/quickjs/jsc/../outside"]):
            with self.assertRaises(ValueError):
                SELECT(invalid)

    def test_fixture(self):
        with tempfile.TemporaryDirectory(dir=os.environ["OUT"]) as folder:
            root = Path(folder)
            top = root / "src/quickjs"
            tests = top / "tests/jsc"
            copy_fixture(HERE.parents[1], root)
            for source in (tests, top / "jsc"):
                with tempfile.TemporaryDirectory(dir=source) as nested:
                    copy_fixture(top, Path(nested))
                    self.assertFalse(list(Path(nested).rglob(Path(nested).name)))

            def run():
                out = tempfile.mkdtemp(dir=root)
                return subprocess.run(
                    [sys.executable, "-I", tests / "gate.py", "src/quickjs/jsc/unmapped.c"],
                    cwd=root, env=dict(os.environ, OUT=out), text=True, capture_output=True,
                )

            passed = run()
            self.assertEqual(passed.returncode, 0, passed.stderr + passed.stdout)
            self.assertIn("coverage gap", passed.stdout)
            self.assertTrue(passed.stdout.endswith("ok  options_defaults\n1 ok, 0 failed\n"))
            (tests / "options_defaults.c").write_text("int main(void) { return 31; }\n")
            failed = run()
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("FAIL  options_defaults", failed.stdout)
            self.assertTrue(failed.stdout.endswith("0 ok, 1 failed\n"))

            for file, contents in (("new.sh", "exit 0"), ("new.c", "int (main)(void) { return 1; }"),
                                   ("new.sources", "jsc/dfg/DFGGraph.c")):
                candidate = tests / file
                candidate.write_text(contents)
                result = run()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("unregistered test", result.stderr)
                candidate.unlink()
            for name in ("marks.ts", "marks_plants.py"):
                helper = tests / name
                saved = helper.read_bytes()
                helper.write_bytes(b"")
                result = run()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(name, result.stderr)
                helper.write_bytes(saved)

            replay = tests / "b3/round_trip.txt"
            original = replay.read_text()
            replay.write_text(original.replace("after hoistLoopInvariantValues,", "after typo,"))
            result = run()
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("invalid B3 replay", result.stderr)
            replay.write_text(original)

            (tests / "both.sh").write_text("exit 0")
            units = tests / "units.tsv"
            header = "unit\tseconds\tcommand\n"
            row = 'bindings\t60\tsh "$top/tests/jsc/bindings_test.sh" . "$OUT/bindings"\n'
            if units.exists():
                header += "".join(line for line in units.read_text().splitlines(keepends=True)[1:]
                                  if "bindings_test.sh" not in line)
            units.write_text(header + row)
            registry = runpy.run_path(tests / "gate.py")["registry"]
            self.assertNotIn("bindings_test", registry(set()))
            units.write_text(header + row + row)
            with self.assertRaisesRegex(ValueError, "duplicate unit"):
                registry(set())
            units.write_text(header + row)
            (tests / "testdfggraph.sources").write_text("jsc/missing.c\n")
            result = run()
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("jsc/missing.c", result.stderr)
            (tests / "register_set.sh").unlink()
            result = run()
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("register_set.sh", result.stderr)


if __name__ == "__main__":
    unittest.main()
