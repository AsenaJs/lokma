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
    def test_llint_protocol(self):
        for file in ("protocol.c", "instructions.c", "arm64_run.c", "registers.sh", "run.sh"):
            self.assertEqual(list(SELECT([f"src/quickjs/tests/jsc/llint/{file}"])), ["llint/protocol"])
        for file in ("LLIntStubs.c", "LowLevelInterpreter.c", "LowLevelInterpreter.h", "LLIntWidths.h"):
            self.assertIn("llint/protocol", SELECT([f"src/quickjs/jsc/llint/{file}"]))

    def test_megamorphic_selection(self):
        for path in ("jsc/runtime/MegamorphicCache.c", "jsc/runtime/MegamorphicCache.h",
                     "jsc/borders/inline_cache.h", "tests/jsc/runtime/megamorphic.c",
                     "tests/jsc/runtime/megamorphic.sh"):
            with self.subTest(path=path):
                self.assertIn("runtime/megamorphic", SELECT(["src/quickjs/" + path]))

    def test_selection(self):
        paths = ["src/quickjs/jsc/jit/RegisterSet.c", "src/quickjs/tests/jsc/register_set.c"]
        expected = {"register_set", "b3/stackmap_params"}
        if (HERE / "b3/check_special.sh").exists():
            expected.add("b3/check_special")
            drivers = ["src/quickjs/tests/jsc/b3/check_special.c", "src/quickjs/tests/jsc/b3/check_special_arm64.c"]
            for paths_to_check in ([drivers[0]], [drivers[1]], drivers):
                self.assertEqual(list(SELECT(paths_to_check)), ["b3/check_special"])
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

            def run(path="src/quickjs/jsc/unmapped.c"):
                out = tempfile.mkdtemp(dir=root)
                return subprocess.run(
                    [sys.executable, "-I", tests / "gate.py", path],
                    cwd=root, env=dict(os.environ, OUT=out, NO_VALIDATION="0"), text=True, capture_output=True,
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
            if (tests / "b3/check_special.sh").exists():
                driver = tests / "b3/check_special_arm64.c"
                saved = driver.read_bytes()
                driver.unlink()
                result = run("src/quickjs/tests/jsc/b3/check_special_arm64.c")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("missing or empty input src/quickjs/tests/jsc/b3/check_special_arm64.c", result.stderr)
                driver.write_bytes(saved)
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

            phases = tests / "b3/phases.sh"
            output = "".join(f"{phase} 1 procedures, 1 the same as bun's, 0 changed\n"
                             for phase in ("eliminateDeadCode", "pureCSE", "eliminateCommonSubexpressions",
                                           "hoistLoopInvariantValues"))
            script = 'test -z "${NO_VALIDATION+x}" || exit 37\ncat <<EOF\n' + output + "EOF\n"
            phases.write_text(script)
            driver = "src/quickjs/tests/jsc/b3/replay.c"
            result = run(driver)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            for bad in ("pureCSETypo 1 procedures, 1", "pureCSE 0 procedures, 0", "pureCSE 1 procedures, 0"):
                phases.write_text(script.replace("pureCSE 1 procedures, 1", bad))
                result = run(driver)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("missing matching B3 comparisons: pureCSE", result.stdout)

            (tests / "host_fields.c").write_text("int main(void) { return 0; }")
            (tests / "host_fields.sh").write_text("exit 19")
            (tests / "both.sh").write_text("exit 0")
            units = tests / "units.tsv"
            header = "unit\tseconds\tcommand\n"
            row = 'bindings\t60\tsh "$top/tests/jsc/bindings_test.sh" . "$OUT/bindings"\n'
            if units.exists():
                header += "".join(line for line in units.read_text().splitlines(keepends=True)[1:]
                                  if "bindings_test.sh" not in line and "host_fields.sh" not in line)
            units.write_text(header + row)
            registry = runpy.run_path(tests / "gate.py")["registry"]
            self.assertIsNone(registry(set())["bindings_test"][1])
            lifetimes = 'lifetimes\t120\tsh "$top/tests/jsc/lifetimes_test.sh"\n'
            standalone = "".join(line for line in header.splitlines(keepends=True) if "lifetimes_test.sh" not in line)
            units.write_text(standalone + row)
            suites = registry(set())
            self.assertEqual(suites["lifetimes_test"][1][-1], "--focused")
            units.write_text(standalone + row + lifetimes)
            self.assertIsNone(registry(set())["lifetimes_test"][1])
            units.write_text(header + row)
            host = "src/quickjs/glue/module.c"
            result = run(host)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("FAIL  host_fields", result.stdout)
            (tests / "options_defaults.c").write_bytes((HERE / "options_defaults.c").read_bytes())
            units.write_text(header + row + "host_fields\t90\tsh tests/jsc/host_fields.sh\n")
            result = run(host)
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
            self.assertIn("delegated to both.sh: host_fields", result.stdout)
            self.assertNotIn("coverage gap", result.stdout)
            (tests / "host_fields.sh").unlink()
            with self.assertRaisesRegex(ValueError, "host_fields.sh"):
                registry(set())
            (tests / "host_fields.sh").write_text("exit 19")
            for prefix in ("echo", "false && sh", "sh other.sh"):
                units.write_text(header + row.replace("\tsh ", f"\t{prefix} "))
                with self.assertRaisesRegex(ValueError, "invalid unit command"):
                    registry(set())
            units.write_text(header + row + row)
            with self.assertRaisesRegex(ValueError, "duplicate unit"):
                registry(set())
            units.write_text(header + row)
            sources = tests / "dfg_register_bank.sources"
            original = sources.read_text()
            for alias in ("dfg/./", "dfg//"):
                sources.write_text(original.replace("dfg/", alias))
                with self.assertRaisesRegex(ValueError, "invalid source"):
                    registry(set())
            sources.write_text(original + original)
            with self.assertRaisesRegex(ValueError, "duplicate source"):
                registry(set())
            sources.write_text(original)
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
