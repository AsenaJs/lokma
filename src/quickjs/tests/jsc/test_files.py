import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch


class UnitManifest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        root = Path(work.name)
        self.out = root / "out"
        here = root / "tests/jsc"
        here.mkdir(parents=True)
        source = Path(__file__).resolve().parent
        self.runner = here / "both.sh"
        shutil.copy(source / "both.sh", self.runner)
        shutil.copy(source / "gate.py", here)
        self.manifest = here / "units.tsv"
        self.header, *self.rows = (source / "units.tsv").read_text().splitlines()
        self.required = "marks bindings promise_fields code_doors library_fields operator_values host_doors map_fields".split()

    def invoke(self, rows, *args):
        self.manifest.write_text("\n".join([self.header, *rows]) + "\n")
        return subprocess.run(["sh", self.runner, "units", *args], env=dict(os.environ, OUT=str(self.out)), capture_output=True, text=True)

    def test_each_required_row_before_selection(self):
        for name in self.required:
            rows = [row for row in self.rows if row.split("\t")[0] != name]
            other = "marks" if name != "marks" else "bindings"
            for args in ((), ("--only", other), ("--share", "1/2")):
                with self.subTest(name=name, args=args):
                    result = self.invoke(rows, *args)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("missing mandatory unit " + name, result.stderr)
                    self.assertFalse(list(self.out.glob("*.log")))

    def test_duplicate_unit_before_selection(self):
        promise = next(row.split("\t")[2] for row in self.rows if row.startswith("promise_fields\t"))
        for command in (promise, promise.replace("sh ", "bash ", 1), "sh tests/jsc/wrong.sh"):
            rows = [f"host_doors\t60\t{command}" if row.startswith("host_doors\t") else row for row in self.rows]
            for args in ((), ("--only", "bindings"), ("--share", "1/2")):
                with self.subTest(command=command, args=args):
                    result = self.invoke(rows, *args)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("host_doors", result.stderr)
                    self.assertFalse(list(self.out.glob("*.log")))

    def test_private_probe(self):
        self.out.mkdir()
        probe = self.out / "probe"
        probe.write_text("untouched")
        borders = self.runner.parents[2] / "jsc/borders"
        borders.mkdir(parents=True)
        (borders / "probe_abstract_heaps.c").write_text("int main(void) { return 0; }")
        result = subprocess.run(["sh", self.runner, "headers", "--only", "probe_abstract_heaps"],
                                env=dict(os.environ, OUT=str(self.out)), capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(probe.read_text(), "untouched")
        self.assertFalse(list(self.out.glob("runner.*")))

    def test_private_bindings(self):
        (self.runner.parent / "bindings_test.sh").write_text('mkdir "$2"\n')
        for _ in range(2):
            result = self.invoke(self.rows, "--only", "bindings")
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(len(list(self.out.glob("bindings.*/bindings"))), 2)

    def test_empty_selected_script(self):
        (self.runner.parent / "host_doors.sh").touch()
        result = self.invoke(self.rows, "--only", "host_doors")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("host_doors.sh", result.stderr)
        self.assertFalse(list(self.out.glob("*.log")))

    def test_unit_overrides(self):
        keys = "ENGINE QUICK QUICKJS PARTS FLAGS MARKS_OUT STRESS_SLICES BINDINGS_FLAGS BINDINGS_SYMBOLS CODEGEN MAP_FLAGS OPTIMIZE LOKMA_JSVALUE64".split()
        checks = ['test "$TMPDIR" = "$OUT"'] + [f'test -z "${{{key}+x}}"' for key in keys]
        (self.runner.parent / "host_doors.sh").write_text(" && ".join(checks) + "\n")
        with patch.dict(os.environ, dict.fromkeys(keys, "foreign")):
            result = self.invoke(self.rows, "--only", "host_doors")
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_complete_and_filtered_manifest(self):
        rows = []
        for name in self.required + ["extra"]:
            script = {"marks": "marks/marks", "bindings": "bindings_test"}.get(name, name) + ".sh"
            path = self.runner.parent / script
            path.parent.mkdir(exist_ok=True)
            path.write_text('printf "%s\\n" "$0"\n')
            rows.append(f"{name}\t10\tsh tests/jsc/{script}")
        for args, expected in [(("--only", "bindings"), ["bindings"]), (("--only", "extra"), ["extra"]), (("--share", "1/2"), self.required[::2] + ["extra"]), ((), self.required + ["extra"])]:
            with self.subTest(args=args):
                self.out = self.out / "run"
                result = self.invoke(rows, *args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertCountEqual([p.stem for p in self.out.glob("*.log")], expected)


class Files(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.out = self.root / "out"
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.jsc = self.root / "jsc"
        self.jsc.mkdir()
        self.script = self.root / "tests/jsc/files.sh"
        self.script.parent.mkdir(parents=True)
        here = Path(__file__).resolve().parent
        shutil.copy(here / "files.sh", self.script)
        (self.root / "tools").mkdir()
        shutil.copy(here.parents[1] / "tools/jsc-files.ts", self.root / "tools")
        self.source = self.jsc / "Example.c"
        self.source.write_text("#include <stdint.h>\nint64_t example(void) { return 42; }\n")

    def tool(self, name, body):
        path = self.bin / name
        path.write_text("#!/bin/sh\n" + body + "\n")
        path.chmod(0o755)

    def check(self, target="x64", error=None):
        env = dict(os.environ, OUT=str(self.out), PATH=f"{self.bin}:{os.environ['PATH']}")
        pattern = f"objects-{target}.*"
        existing = set(self.out.glob(pattern))
        run = subprocess.run(["sh", self.script, target], env=env, capture_output=True, text=True)
        log = run.stdout + run.stderr
        if error:
            self.assertNotEqual(run.returncode, 0, log)
            self.assertIn(error, log)
        else:
            self.assertEqual(run.returncode, 0, log)
            self.assertIn(f"{target}: 1 files, 1 of them for a program", log)
        directory, = set(self.out.glob(pattern)) - existing
        return directory

    def test_concurrent_output(self):
        env = dict(os.environ, OUT=str(self.out))
        with subprocess.Popen(["sh", self.script, "x64"], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as first:
            with subprocess.Popen(["sh", self.script, "x64"], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as second:
                for process in (first, second):
                    log, _ = process.communicate()
                    self.assertEqual(process.returncode, 0, log)
        runs = list(self.out.glob("objects-x64.*"))
        self.assertEqual(len(runs), 2)
        for run in runs:
            self.assertEqual((run / "here").read_text(), "example\n")

    def test_empty_core(self):
        tier = self.jsc / "dfg"
        tier.mkdir()
        self.source.rename(tier / "Example.c")
        self.check(error="empty core manifest")

    def test_disabled_tier(self):
        self.source.write_text("extern int operation(void); int example(void) { return operation(); }\n")
        tier = self.jsc / "dfg"
        tier.mkdir()
        (tier / "Example.c").write_text("int operation(void) { return 1; }\n")
        out = self.check(error="only disabled tiers")
        self.assertEqual((out / "disabled").read_text(), "operation\n")
        self.source.write_text("int example(void) { return 1; }\n")
        run = subprocess.run(["sh", self.script, "x64"], env=dict(os.environ, OUT=str(self.out)), capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr + run.stdout)

    def test_weak_test_only_definitions(self):
        self.source.write_text("extern int dump(void); extern int data; int example(void) { return dump() + data; }\n")
        weak = "__attribute__((weak)) int dump(void) { return 1; } __attribute__((weak)) int data = 1;\n"
        (self.jsc / "ExampleDump.c").write_text(weak)
        out = self.check(error="only builds for tests")
        self.assertEqual((out / "missed").read_text(), "data\ndump\n")
        self.source.write_text(weak)
        (self.jsc / "ExampleDump.c").rename(self.jsc / "Other.c")
        run = subprocess.run(["sh", self.script, "x64"], env=dict(os.environ, OUT=str(self.out)), capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_fresh_relative_places_output(self):
        script = Path(__file__).resolve().with_name("places.sh")
        result = subprocess.run(["sh", script], cwd=self.root, env=dict(os.environ, OUT="new/out"), capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertTrue((self.root / "new/out/places.txt").is_file())

    def test_targets(self):
        clang = shutil.which("clang")
        self.tool("clang", f'echo "$@" > "$OUT/flags"\nexec "{clang}" "$@"')
        for host, native in (("x86_64", "x64"), ("aarch64", "arm64")):
            self.tool("uname", f'if [ "$1" = -m ]; then echo {host}; else exec /usr/bin/uname "$@"; fi')
            for target, arch, machine in (("x64", "x86_64", 62), ("arm64", "aarch64", 183)):
                if native == target and host != os.uname().machine:
                    continue
                with self.subTest(host=host, target=target):
                    out = self.check(target)
                    flags = (self.out / "flags").read_text()
                    self.assertIn("-DLOKMA_JSVALUE64", flags)
                    for kind in ("program", "tests"):
                        self.assertIn("-DLOKMA_JSVALUE64", (out / f"{kind}.tsv").read_text())
                    self.assertIn("-mno-implicit-float", flags)
                    self.assertIn("-mno-implicit-float", (out / "program.tsv").read_text())
                    if native == target and os.uname().sysname == "Linux":
                        self.assertNotIn("--target=", flags)
                    else:
                        self.assertIn(f"--target={arch}-unknown-linux-gnu", flags)
                    obj = (out / "jsc_Example.c.o").read_bytes()
                    self.assertEqual(obj[:4], b"\x7fELF")
                    self.assertEqual(int.from_bytes(obj[18:20], "little"), machine)
                    self.assertEqual((out / "here").read_text(), "example\n")

    def test_table_generator_is_a_separate_program(self):
        yarr = self.jsc / "yarr"
        yarr.mkdir()
        (yarr / "generateYarrTables.c").write_text("int main(void) { return 0; }\n")
        out = self.check()
        for kind in ("program", "tests"):
            self.assertNotIn("generateYarrTables.c", (out / f"{kind}.tsv").read_text())

    def test_required_manifests(self):
        self.source.rename(self.jsc / "ExampleDump.c")
        self.check(error="empty or invalid program manifest")
        (self.jsc / "ExampleDump.c").unlink()
        self.check(error="empty or invalid tests manifest")

    def test_missing_program_entry(self):
        manifest = self.root / "tools/jsc-files.ts"
        manifest.write_text('console.log(process.argv[3] === "tests" ? "jsc/Example.c\\t-\\t-Os" : "jsc/Missing.c\\t-\\t-Os");\n')
        self.check(error="program entries absent from tests")

    def test_missing_headers(self):
        self.tool("zig", 'echo "lib_dir = \\"$OUT/absent\\""')
        foreign = "arm64" if os.uname().machine == "x86_64" else "x64"
        self.check(foreign, f"missing {foreign} headers")

    def test_compile_error(self):
        self.source.write_text("int broken = ;\n")
        self.check(error="does not compile: jsc/Example.c")

    def test_missing_object(self):
        self.check()
        self.tool("clang", "exit 0")
        self.check(error="llvm-nm failed for program")

    def test_symbol_reader(self):
        nm = shutil.which("llvm-nm")
        self.tool("llvm-nm", "exit 127")
        self.check(error="llvm-nm failed for program")
        self.tool("llvm-nm", f'"{nm}" "$@"\nexit 1')
        self.check(error="llvm-nm failed for program")
        (self.jsc / "Other.c").write_text("int other;\n")
        self.tool("llvm-nm", f'exec "{nm}" -g --format=sysv jsc_Example.c.o')
        self.check(error="incomplete llvm-nm inspection of program")

    def test_truncated_symbol_rows(self):
        (self.jsc / "Other.c").write_text("int example(void) { return 23; }\n")
        nm = shutil.which("llvm-nm")
        self.tool("llvm-nm", f"\"{nm}\" \"$@\" | awk '/^Symbols from / {{ seen++ }} seen < 2 || !/\\|/'")
        self.check(error="incomplete llvm-nm inspection of program")

    def test_test_only_reference(self):
        self.source.write_text("extern int dump(void); int example(void) { return dump(); }\n")
        (self.jsc / "ExampleDump.c").write_text("int dump(void) { return 42; }\n")
        out = self.check(error="only builds for tests")
        self.assertEqual((out / "missed").read_text(), "dump\n")
        nm = shutil.which("llvm-nm")
        self.tool("llvm-nm", f'case "$*" in *Dump.c.o*) exit 1 ;; esac\nexec "{nm}" "$@"')
        self.check(error="llvm-nm failed for tests")

    def test_test_enabled_form(self):
        self.source.write_text("#ifdef LOKMA_JIT_TESTS\n#error broken\n#endif\n")
        self.check(error="does not compile: jsc/Example.c (tests)")
        self.source.write_text("#ifdef LOKMA_JIT_TESTS\nint dump(void) { return 1; }\n#else\nextern int dump(void); int example(void) { return dump(); }\n#endif\n")
        self.check(error="only builds for tests")

    def test_matching_cpu_on_non_linux(self):
        self.tool("uname", 'case "$1" in -m) echo arm64 ;; -s) echo Darwin ;; *) exec /usr/bin/uname "$@" ;; esac')
        self.tool("zig", 'echo "lib_dir = \\"$OUT/absent\\""')
        self.check("arm64", "missing arm64 headers")

    def test_spaces_in_symbol(self):
        self.source.write_text('int example(void) __asm__("example function");\nint example(void) { return 42; }\n')
        out = self.check()
        self.assertEqual((out / "here").read_text(), "example function\n")

    def test_duplicate(self):
        (self.jsc / "Other.c").write_text("int example(void) { return 1; }\n")
        out = self.check(error="with two bodies")
        self.assertEqual((out / "twice").read_text(), "example\n")


if __name__ == "__main__":
    unittest.main()
