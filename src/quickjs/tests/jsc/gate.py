from fnmatch import fnmatchcase
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

HERE = Path(__file__).resolve().parent
TOP = HERE.parents[1]
ROOT = TOP.parents[1]
TEST = "tests/jsc/"


def require(path):
    if not path.is_file() or not path.stat().st_size:
        raise ValueError(f"missing or empty input {path.relative_to(ROOT)}")


def registry(changed):
    suites = {}
    helpers = {
        "marks_plants.py", "marks.ts", "marks.tsv", "operator_values.sums",
        "AirReader.c", "B3Reader.c", "DFGReader.c", "air/standins.c", "b3/B3Interpreter.c",
        "b3/B3Random.c", "b3/standin_2G0.c", "b3/standin_fmod.c", "dfg_effects_standins.c",
        "dfg_standins.c", "options_override.c", "shell/shell.c", "shell/standins.c", "shell/vm.c",
        "wtf_graph_liveness.c", "wtf_graph_rest.c", "edges.js", "operator_values.js",
    }
    for helper in helpers:
        require(HERE / helper)
    covered = helpers | {"gate.py"}

    def add(name, triggers, runner=None, *args):
        runner = runner or name + ".sh"
        if name in suites:
            raise ValueError(f"duplicate suite {name}")
        files = {runner, name + ".c"}
        if name == "yarr/run":
            files = {runner, "yarr/tables.c", "yarr/stress.c", "yarr/matchstress.c"}
        if name in ("bytecode_rewrite", "bytecode_validation", "testdfgchecks"):
            files.add(name + ".flags")
        if runner == "shell/run.sh" and name not in ("testing", "shell/testing_vm"):
            sources = HERE / (name + ".sources")
            require(sources)
            files.add(sources.name)
            lines = sources.read_text().splitlines()
            if len(lines) != len(set(lines)):
                raise ValueError(f"duplicate source in {sources.name}")
            for line in lines:
                if not re.fullmatch(r"(?:jsc|tests/jsc)/[A-Za-z0-9_./-]+[.]c", line) or ".." in Path(line).parts:
                    raise ValueError(f"invalid source in {sources.name}: {line!r}")
                require(TOP / line)
                triggers += " " + line
        for file in files:
            require(HERE / file)
        covered.update(files)
        patterns = triggers.split() + [TEST + name + ".*", TEST + runner]
        suites[name] = (patterns, ["bash", HERE / runner, *args])

    require(HERE / "test_gate.py")
    suites["gate"] = (["tests/jsc/gate.py", "tests/jsc/test_gate.py"],
                      [sys.executable, "-I", HERE / "test_gate.py"])
    covered.add("test_gate.py")
    add("options_defaults", "tests/jsc/GATE.md tests/jsc/gate.py tests/jsc/test_gate.py runtime/OptionsDefaults borders/options* tests/jsc/options_override.c")
    add("baseline_alternative", "bytecode/CodeBlockBaselineAlternative borders/code_block borders/baseline")
    add("register_set", "jit/RegisterSet borders/assembler")
    add("select_scratch_gpr", "jit/SelectScratchGPR borders/assembler")
    add("concurrent_ptr_hash_set", "wtf/ConcurrentPtrHashSet")
    add("vector", "wtf/Vector borders/wtf")
    add("wtf", "wtf/Arena wtf/BitVector wtf/HashMap wtf/Lock wtf/Threading wtf/Signals borders/wtf")
    add("wtf_graph", "wtf/graph/* borders/wtf_graph tests/jsc/wtf_graph*")
    add("marks_check", "heap/* borders/heap tests/jsc/edges.js")
    add("yarr/run", "yarr/* borders/yarr tests/jsc/yarr/*")

    add("heap_poison", "heap/* borders/heap")
    if (TOP / "jsc/heap/ConcurrentMarking.c").exists() or "jsc/heap/ConcurrentMarking.c" in changed:
        add("parallel_marking", "heap/* borders/heap runtime/HelperThreadPool")
    add("value_recovery", "bytecode/ValueRecovery jit/CallFrameShuffler")

    shell = {
        "testdfgchecks": "dfg/DFGDoesGCCheck borders/dfg_graph borders/dfg_abstract",
        "testdfgcse": "dfg/DFGSafeToExecute borders/dfg_graph borders/dfg_phases borders/dfg_abstract",
        "testabstractvalue": "borders/dfg_abstract* tests/jsc/abstract_world.h",
        "testarraymode": "borders/dfg_array_mode tests/jsc/abstract_world.h",
        "testspeculation": "borders/speculation borders/dfg_use",
        "testing": "",
        "shell/testing_vm": "tests/jsc/shell/vm.c tests/jsc/shell/today.h",
        "testaircore": "borders/air b3/air/AirInternal tests/jsc/AirReader.* tests/jsc/air/*",
        "testdfggraph": "borders/dfg_graph borders/dfg_nodes tests/jsc/DFGReader.*",
        "dfg_register_bank": "borders/dfg_codegen",
        "wtf_keymap": "borders/wtf_graph",
        "bytecode_rewrite": "borders/bytecode borders/code_block borders/opcodes",
        "bytecode_validation": "borders/bytecode borders/code_block borders/opcodes",
    }
    for name, triggers in shell.items():
        add(name, triggers + " borders/testing tests/jsc/shell/shell.c tests/jsc/shell/standins.c tests/jsc/shell/private.h",
            "shell/run.sh", HERE / (name + ".c"))

    for source in ("jit/RegisterSet.c", "b3/air/AirCode.c", "wtf/graph/Dominators.c"):
        require(TOP / "jsc" / source)
    specials = ("jsc/b3/B3CheckSpecial.c", "jsc/b3/air/AirCCallSpecial.c")
    if any((TOP / source).exists() or source in changed for source in specials):
        add("b3/check_special", "b3/B3CheckSpecial b3/air/AirCCallSpecial b3/B3StackmapSpecial jit/SelectScratchGPR jit/RegisterSet")
    add("b3/stackmap_params", "b3/B3Stackmap* b3/air/AirCode jit/RegisterSet borders/assembler borders/b3")
    add("b3/stackmap_operands", "b3/B3Stackmap* b3/B3Patchpoint* b3/B3ValueRep borders/b3 borders/air")
    replay = HERE / "b3/round_trip.txt"
    require(replay)
    stages = ("initial", "eliminateDeadCode", "pureCSE", "eliminateCommonSubexpressions",
              "hoistLoopInvariantValues", "validation")
    headers = [line for line in replay.read_text().splitlines() if line.startswith("B3 after ")]
    if headers != [f"B3 after {a}, before {b}:" for a, b in zip(stages, stages[1:])]:
        raise ValueError("invalid B3 replay phase sequence in b3/round_trip.txt")
    phases = "b3/B3PureCSE b3/B3EliminateCommonSubexpressions b3/B3HoistLoopInvariantValues tests/jsc/b3/B3PhaseTable.h"
    add("b3/hand_phases", phases, "b3/phases.sh", "hand_phases")
    add("b3/random_phases", phases, "b3/phases.sh", "random_phases")
    add("b3/replay", phases + " b3/B3EliminateDeadCode tests/jsc/b3/round_trip.txt", "b3/phases.sh", "replay", replay)
    add("b3/associative", "b3/B3OptimizeAssociativeExpressionTrees")
    add("b3/control_flow", "b3/B3FixSSA b3/B3EnsureLoopPreHeaders b3/B3FoldPathConstants b3/B3DuplicateTails")
    add("b3/critical_edges", "b3/B3BreakCriticalEdges")
    add("b3/infer_switches", "b3/B3InferSwitches")
    add("b3/lowering_support", "b3/B3Lowering b3/B3MathExtras")
    add("b3/memory_operations", "b3/B3BulkMemoryValue")
    add("b3/random_generator", "tests/jsc/b3/B3Random.*")
    add("b3/reduce", "b3/B3Reduce*")
    add("b3/reduce_double", "b3/B3ReduceDoubleToFloat")
    add("b3/reduce_integer", "b3/B3ReduceInteger")
    rest = "b3/B3ReduceCompare b3/B3ReduceConvert b3/B3ReduceMemory"
    add("b3/reduce_rest", rest, "b3/reduce.sh", "reduce_rest")
    for name, triggers in (
        ("bulk_memory", "b3/B3BulkMemoryValue"),
        ("core", "borders/b3 b3/B3Internal b3/B3BasicBlock b3/B3Procedure b3/B3Value b3/B3ConstValue b3/B3Effects b3/B3InsertionSet b3/B3ValueKey b3/B3UseCounts b3/B3PhaseScope"),
        ("dead_code", "b3/B3EliminateDeadCode"),
        ("interpreter", "tests/jsc/b3/B3Interpreter.*"),
        ("reduce_direct", rest), ("reduce_support", "b3/B3ReduceSupport"),
        ("rules", "b3/B3Validate"), ("round_trip", "b3/B3Dump tests/jsc/B3Reader.*"),
    ):
        args = [replay] if name == "round_trip" else []
        add("b3/" + name, triggers + " tests/jsc/b3/standin*", "b3/b3.sh", name, *args)

    both = HERE / "both.sh"
    units = HERE / "units.tsv"
    if both.exists() or units.exists():
        require(both)
        require(units)
        covered.update(("both.sh", "files.sh", "places.sh", "comments.py", "test_comments.py", "test_files.py"))
        header, *rows = units.read_text().splitlines()
        if header != "unit\tseconds\tcommand" or not rows:
            raise ValueError("invalid units.tsv")
        seen = set()
        for row in rows:
            unit, seconds, command = row.split("\t")
            if not unit or unit in seen or not seconds.isdecimal():
                raise ValueError(f"invalid or duplicate unit {unit!r}")
            seen.add(unit)
            scripts = [word.removeprefix("$top/") for word in shlex.split(command) if word.endswith(".sh")]
            if not scripts:
                raise ValueError(f"missing script for {unit}")
            for script in scripts:
                if script.startswith(TEST):
                    covered.add(script.removeprefix(TEST))
    for name in ("bindings_test", "code_doors", "host_doors", "library_fields", "map_fields", "operator_values", "promise_fields"):
        if name + ".sh" in covered:
            require(HERE / (name + ".sh"))
            require(HERE / (name + ".c"))
            covered.add(name + ".c")
        else:
            add(name, "")
    for file in HERE.rglob("*"):
        relative = file.relative_to(HERE).as_posix()
        if relative in covered:
            continue
        if file.suffix in (".sh", ".sources", ".flags", ".py", ".js", ".ts", ".c"):
            raise ValueError(f"unregistered test {relative}")
    return suites


def select(paths):
    if Path.cwd() != ROOT or not paths:
        raise ValueError("run from repository root with changed paths")
    changed = set()
    for path in paths:
        if not path or path.startswith("/") or any(p in ("", ".", "..") for p in path.split("/")):
            raise ValueError(f"invalid path {path!r}")
        if path.startswith(("src/quickjs/jsc/", "src/quickjs/tests/jsc/")):
            changed.add(path.removeprefix("src/quickjs/"))
    if not changed:
        raise ValueError("no JSC paths")
    suites = registry(changed)
    selected = set()
    for path in sorted(changed):
        matches = {name for name, (patterns, _) in suites.items() if any(
            fnmatchcase(path, pattern) or fnmatchcase(path.removeprefix("jsc/").rsplit(".", 1)[0], pattern)
            for pattern in patterns)}
        if not matches:
            print(f"coverage gap: {path!r}, running options_defaults")
            matches.add("options_defaults")
        selected.update(matches)
    return {name: suites[name][1] for name in sorted(selected)}


def main(paths):
    selected = select(paths)
    if not os.environ.get("OUT"):
        raise ValueError("set a unique OUT directory")
    out = Path(os.environ["OUT"]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, OUT=str(out), TMPDIR=str(out))
    for key in ("MODES", "BORDERS", "WTF", "WTF_SOURCES", "GRAPH_SOURCES", "AIR_SOURCES", "JIT_SOURCES", "ENGINE", "TAG", "SANITIZE", "ONLY_BUILD", "EXTRA", "LINK", "SHARE", "PHASE", "QUICK"):
        env.pop(key, None)
    failed = 0
    for name, command in selected.items():
        log = out / (name.replace("/", "-") + ".log")
        with log.open("wb") as stream:
            result = subprocess.run(command, env=env, stdout=stream, stderr=subprocess.STDOUT)
        if result.returncode:
            failed += 1
            print(f"FAIL  {name}")
            for line in log.read_text(errors="replace").splitlines()[-60:]:
                print("  |", line)
        else:
            print(f"ok  {name}")
        sys.stdout.flush()
    print(f"{len(selected) - failed} ok, {failed} failed")
    return int(bool(failed))


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError, KeyError) as error:
        sys.exit(f"JSC gate: {error}")
