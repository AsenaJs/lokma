#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
quickjs=$(cd "$here/../../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
limited=${LIMITED:-$LOKMA/tools/limited}
build=${1:-}
own=
out=
cleanup() {
  [ -z "$out" ] || rm -rf "$out"
  [ -z "$own" ] || rm -rf "$own"
}
trap cleanup EXIT
if [ -z "$build" ]; then
  own=$(mktemp -d "${TMPDIR:-/tmp}/sparse-map-build.XXXXXX")
  own=$(cd "$own" && pwd)
  build=$own
  python3 "$quickjs/tools/jsc/build.py" "$build" --kind="${KIND:-test}" --jobs="${JOBS:-3}"
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/sparse-map-test.XXXXXX")
out=$(cd "$out" && pwd)
python3 - "$quickjs" "$build" "$out" "$limited" <<'EOF'
import json, subprocess, sys
from pathlib import Path

quickjs, build, out = (Path(p).resolve() for p in sys.argv[1:4])
limited = str(Path(sys.argv[4]).resolve()) if "/" in sys.argv[4] else sys.argv[4]
info = json.loads((build / "link.json").read_text())
src = quickjs / "tests/jsc/core/sparse_array_value_map_test.c"
obj = out / "sparse_array_value_map_test.o"
exe = out / "sparse_array_value_map_test"
subprocess.run([limited, "free", "clang", *info["flags"], "-O1", "-c", str(src), "-o", str(obj)], cwd=quickjs, check=True)
objs = [o for o in info["objects"] if not Path(o).name.startswith("main-")] + [str(obj), str(build / "standins.o")]
subprocess.run([limited, "free", "clang", "-fuse-ld=lld", *info["sanitizers"], "-Wl,--wrap=JIT_finalizeOnMainThread", "-Wl,--wrap=llint_loop_osr", "-o", str(exe), *objs, "-lm", "-lpthread"], cwd=quickjs, check=True)
EOF
export LIMIT_SYMBOLS=1
export ASAN_OPTIONS="detect_leaks=1:detect_stack_use_after_return=0${ASAN_OPTIONS:+:$ASAN_OPTIONS}"
export UBSAN_OPTIONS="print_stacktrace=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}"
for every in ${EVERY_LIST:-7 1}; do
  EVERY=$every "$limited" run "$out/sparse_array_value_map_test"
done
