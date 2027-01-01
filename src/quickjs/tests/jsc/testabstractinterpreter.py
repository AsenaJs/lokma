import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

top = Path(__file__).resolve().parents[2]
limited = os.environ.get("LIMITED") or str(Path(os.environ["LOKMA"]) / "tools/limited")
fixtures = """
main structureIDBase Structure_dfgMayWatch DFGGraph_watch DFGGraph_tryWatch DFGGraph_registerStructure
DFGGraph_assertIsRegistered DFGGraph_stringStructure DFGGraph_symbolStructure arrayModesFromStructure
CacheableIdentifier_uid canUseMegamorphicGetById canUseMegamorphicInById canUseMegamorphicPutById
CallLinkStatus_filter DFGGraph_freeze JSString_tryGetAtomConcurrently VM_singleCharacterStrings
VM_typeofString JSGlobalObject_watchpoints DFGGraph_isWatchingGlobalObjectWatchpoint operationMathPow
operationRoundDouble concurrentJSMapHashOfLetters concurrentJSMapHash
""".split()


def run(*args):
    subprocess.run(args, cwd=top, check=True)


def run_mode(mode, kind, out):
    build = Path(os.environ.get("ABSTRACT_BUILD", out / "engine")).resolve()
    if mode != "asan":
        build = build.with_name(f"{build.name}-{mode}")
    print(f"testabstractinterpreter ({mode})", flush=True)
    run(sys.executable, "tools/jsc/build.py", build, f"--kind={kind}", "--jobs=2")
    unavailable = set((build / "missing.txt").read_text().split())
    unexpected = unavailable - {"CodeImage_unlinkedCodeBlockFor", "JSTemplateObjectDescriptor_createTemplateObject",
                                "JSTemplateObjectDescriptor_endOffset"}
    if unexpected:
        sys.exit(f"missing engine definitions: {sorted(unexpected)}")
    info = json.loads((build / "link.json").read_text())
    objects = [obj for obj in info["objects"] if not Path(obj).name.startswith("Fuzz-")]
    if len(objects) + 1 != len(info["objects"]):
        sys.exit("expected exactly one Fuzz object supplied by the unit shell")
    compiler = [limited, "free", "clang", *info["flags"], "-O2" if mode == "plain" else "-O1"]
    unit = out / "testabstractinterpreter.o"
    binary = out / "testabstractinterpreter"
    run(*compiler, *(f"-D{name}=__wrap_{name}" for name in fixtures),
        "-c", "tests/jsc/testabstractinterpreter.c", "-o", unit)
    run(*compiler, "-fuse-ld=lld", "-Wl,--gc-sections", "-Wl,--wrap=JIT_finalizeOnMainThread",
        "-Wl,--wrap=llint_loop_osr", *(f"-Wl,--wrap={name}" for name in fixtures),
        unit, "tests/jsc/shell/shell.c", *objects, build / "standins.o", "-lm", "-lpthread", "-o", binary)
    run(limited, "run", binary, *sys.argv[1:])


kinds = {"asan": "full", "tsan": "tsan", "plain": "fast"}
modes = (os.getenv("MODES") or "asan").split()
if not modes or any(mode not in kinds for mode in modes):
    sys.exit("testabstractinterpreter supports MODES: asan tsan plain")
os.environ["LIMIT_SYMBOLS"] = "1"
os.environ["ASAN_OPTIONS"] = "detect_stack_use_after_return=0:allocator_may_return_null=1:" + os.getenv("ASAN_OPTIONS", "")
os.environ["UBSAN_OPTIONS"] = "print_stacktrace=1:" + os.getenv("UBSAN_OPTIONS", "")
for mode in modes:
    with tempfile.TemporaryDirectory(dir=os.environ["TMPDIR"]) as folder:
        run_mode(mode, kinds[mode], Path(folder))
