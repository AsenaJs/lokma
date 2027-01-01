#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
limited=${limited:-$LOKMA/tools/limited}
if [ "${1:-}" = --focused ]; then
    out=${OUT:?set OUT}/lifetimes
    mkdir -p "$out"
    jsc=$top/jsc
    "$limited" free clang -std=gnu17 -DLOKMA_JSVALUE64 -D_GNU_SOURCE -Wall -Wextra -Werror \
        -I"$top" -I"$top/engine" -I"$jsc" -I"$jsc/borders" -I"$jsc/runtime" -I"$jsc/bytecode" \
        -I"$jsc/heap" -I"$jsc/jit" -I"$jsc/wtf" -I"$jsc/dfg" -O1 -g1 -ffunction-sections \
        -fdata-sections -fsanitize=address,undefined -fno-sanitize-recover=all -fuse-ld=lld \
        -Wl,--gc-sections "$here/lifetimes_destroy.c" "$jsc/runtime/JSLexicalEnvironment.c" -o "$out/destroy"
    exec "$limited" run "$out/destroy"
fi
out=${1:-${OUT:-${TMPDIR:?source tools/env.sh first}/jsc-lifetimes}/lifetimes}
mkdir -p "$out"
out=$(cd "$out" && pwd)
engine=${LIFETIMES_BUILD:-$out/engine}
mkdir -p "$engine"
engine=$(cd "$engine" && pwd)
python3 "$top/tools/jsc/build.py" "$engine" --kind=test --jobs=2
if grep -qxE 'FunctionRareData_destroy|ScopedArgumentsTable_destroy' "$engine/missing.txt"; then
  echo "FAIL  lifetime destructors are still missing from link" >&2
  exit 1
fi
python3 - "$top" "$engine" "$here/lifetimes_test.c" "$out" "$limited" <<'END'
import json, os, re, subprocess, sys
from pathlib import Path

top, engine, src, out, limited = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve(), Path(sys.argv[4]).resolve(), sys.argv[5]
link = json.loads((engine / "link.json").read_text())
main_objs = [o for o in link["objects"] if Path(o).name.startswith("main-")]
if len(main_objs) != 1:
    sys.exit(f"FAIL  expected 1 main object in link.json, got {len(main_objs)}")
def build(source, objects, *extra):
    binary = out / source.stem
    obj = binary.with_suffix(".o")
    clang = [limited, "free", "nice", "clang"]
    subprocess.run([*clang, *link["flags"], "-O1", "-c", source, "-o", obj], cwd=top, check=True)
    subprocess.run([*clang, "-fuse-ld=lld", *link["sanitizers"], "-Wl,--wrap=JIT_finalizeOnMainThread",
                    "-Wl,--wrap=llint_loop_osr", *extra, "-o", binary, obj, *objects, engine / "standins.o",
                    "-lm", "-lpthread"], cwd=top, check=True)
    return binary

binary = build(src, [o for o in link["objects"] if o != main_objs[0]])
driver = build(src.with_name("lifetimes_osr.c"), link["objects"], "-Wl,--wrap=DFG_prepareOSREntry")

env = os.environ.copy()
for key in ("BASELINE", "TIERUP", "DFG", "FTL", "EVERY", "REGEXP_CODE", "THREADS", "SAY", "DFGNOTES", "DUMP", "DUMPFTL", "DUMPAIR", "B3LEVEL"):
    env.pop(key, None)
env["ASAN_OPTIONS"] = env.get("ASAN_OPTIONS", "") + ":detect_leaks=1:halt_on_error=1"

def check(mode, expected, args, **settings):
    counts = out / (mode + ".counts")
    counts.write_text("")
    notes = out / (mode + ".notes")
    if "DFG" in settings:
        notes.write_text("")
        settings["DFGNOTES"] = str(notes)
    result = subprocess.run([limited, "run", *args], env={**env, **settings, "SAY": str(counts)}, text=True, capture_output=True)
    sys.stderr.write(result.stderr)
    if result.returncode or result.stdout.strip() != expected:
        sys.exit(f"FAIL {mode} exit {result.returncode}, output {result.stdout!r}")
    if "EVERY" in settings and not re.search(r", [1-9][0-9]* collections in front", result.stderr):
        sys.exit(f"FAIL {mode} did not collect")
    if mode.endswith(("_tierup", "_baseline_gc7")) and not re.search(r"loops [1-9]", counts.read_text()):
        sys.exit(f"FAIL {mode} no Baseline loop entry")
    if ("BASELINE" in settings or "TIERUP" in settings) and not re.search(r"BASELINE compiled [1-9]", counts.read_text()):
        sys.exit(f"FAIL {mode} did not compile")
    if "DFG" in settings:
        rows = [line.split("\t") for line in notes.read_text().splitlines()]
        def owners(event):
            return {row[1] for row in rows if row[0] == event}
        accepted = set(re.findall(r"^DFG loop OSR accepted (0x[0-9a-f]+)$", result.stderr, re.M))
        loops = owners("successful") & accepted
        if len(loops) != 1:
            sys.exit(f"FAIL {mode} expected one optimized loop owner")
        if "FTL" in settings and not loops & owners("FTL loop successful") & owners("FTL entered"):
            sys.exit(f"FAIL {mode} no FTL loop compilation and entry for the DFG loop owner")
    print(f"ok {mode} {expected}", counts.read_text().strip())

check("c", "lifetimes ok", [binary])
mixed = [driver, "whole", "@" + str(src.with_suffix(".js"))]
check("interp", "6460", mixed)
check("interp_gc7", "6460", mixed, EVERY="7")
for prefix, filename, expected in [("ctor_", "lifetimes_ctor.js", "20000"), ("scoped_", "lifetimes_scoped.js", "500000")]:
    js = [driver, "whole", "@" + str(src.with_name(filename))]
    check(prefix + "interp", expected, js)
    check(prefix + "interp_gc7", expected, js, EVERY="7")
    check(prefix + "baseline_gc7", expected, js, BASELINE="100", EVERY="7")
    check(prefix + "tierup", expected, js, TIERUP="1")
    check(prefix + "dfg", expected, js, BASELINE="1", DFG="1")
    check(prefix + "ftl", expected, js, BASELINE="1", DFG="1", FTL="1")
END
