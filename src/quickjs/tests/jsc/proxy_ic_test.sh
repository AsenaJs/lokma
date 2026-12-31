#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
limited=${LIMITED:-${LOKMA:?source tools/env.sh first}/tools/limited}
case "$limited" in
    /*) ;;
    */*) limited=$PWD/$limited ;;
esac
export LIMITED=$limited
out=$(mktemp -d "${TMPDIR:?source tools/env.sh first}/proxy-ic.XXXXXX")
trap 'rm -rf "$out"' EXIT
build=${1:-${JSC_BUILD:-}}
if [ -z "$build" ]; then
    build=$out/build
    python3 "$top/tools/jsc/build.py" "$build" --kind=test --jobs="${JOBS:-2}"
fi
python3 - "$here" "$build" "$out" "$limited" <<'PY'
import json, os, re, subprocess, sys
from pathlib import Path

here, build, out = map(lambda p: Path(p).resolve(), sys.argv[1:4])
limited = sys.argv[4]
info = json.loads((build / "link.json").read_text())
wrap = ["JIT_finalizeOnMainThread", "llint_loop_osr", "getByValWithThis", "putByValWithThis", "opInByVal"]
binary = out / "proxy_ic_test"
subprocess.run([limited, "free", "clang", *info["flags"], "-O1", "-fuse-ld=lld", *["-Wl,--wrap=" + name for name in wrap],
                "-o", binary, here / "proxy_ic_test.c", *info["objects"], build / "standins.o",
                "-lm", "-lpthread"], cwd=here.parents[1], check=True)
env = os.environ.copy()
for key in ("BASELINE", "TIERUP", "DFG", "FTL", "EVERY", "THREADS", "REGEXP_CODE", "B3LEVEL", "DUMP", "DUMPFTL", "DUMPAIR", "DFGNOTES", "SAY"):
    env.pop(key, None)

def check(mode, driver, **settings):
    counts = out / (mode + ".counts")
    result = subprocess.run([limited, "run", driver, "@" + str(here / "proxy_ic_test.js")],
                            env={**env, **settings, "SAY": str(counts)},
                            capture_output=True, text=True)
    sys.stderr.write(result.stderr)
    if result.returncode or result.stdout.strip() != "ok":
        sys.exit(f"FAIL {mode} exit {result.returncode}, output {result.stdout!r}")
    if "BASELINE" in settings and not re.search(r"BASELINE compiled [1-9]", counts.read_text()):
        sys.exit(f"FAIL {mode} no Baseline compilation")
    if "EVERY" in settings and not re.search(r", [1-9][0-9]* collections in front", result.stderr):
        sys.exit(f"FAIL {mode} no GC")
    print("ok", mode, counts.read_text().strip())

check("interpreter", build / "first")
check("baseline", binary, BASELINE="0")
check("dfg", binary, BASELINE="1", DFG="1")
check("ftl", binary, BASELINE="1", DFG="1", FTL="1")
check("gc", binary, BASELINE="0", EVERY="7")
PY
