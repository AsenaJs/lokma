#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
export ASAN_OPTIONS=detect_stack_use_after_return=0:allocator_may_return_null=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}
export UBSAN_OPTIONS=print_stacktrace=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}
export LIMIT_SYMBOLS=1

if [ -n "${CLOOP_BUILD:-}" ]; then
  out=$CLOOP_BUILD
  cleanup=0
else
  out=$(mktemp -d "${TMPDIR:-/tmp}/cloop-vm.XXXXXX")
  cleanup=1
  trap 'rm -rf "$out"' EXIT
fi

cd "$top"
python3 tools/jsc/build.py "$out" --cloop --kind=full --jobs=2

python3 - "$out" "$here/cloop_vm.c" "$LOKMA/tools/limited" <<'PY'
import json, subprocess, sys
from pathlib import Path

out = Path(sys.argv[1])
test_src = Path(sys.argv[2])
limited = sys.argv[3]
info = json.loads((out / "link.json").read_text())
flags = info["flags"]
sanitizers = info["sanitizers"]
objects = [o for o in info["objects"] if not Path(o).name.startswith("main-")]

test_obj = out / "cloop_vm.o"
subprocess.run([limited, "free", "nice", "clang", *flags, "-O1", "-c", str(test_src), "-o", str(test_obj)], check=True)
subprocess.run([limited, "free", "nice", "clang", "-fuse-ld=lld", *sanitizers, "-o", str(out / "cloop_vm"), str(test_obj), *objects, str(out / "standins.o"), "-lm", "-lpthread"], check=True)
PY

"$LOKMA/tools/limited" run "$out/cloop_vm"
if [ -n "${CLOOP_LLINT:-}" ]; then
  python3 "$here/cloop_parity.py" "$out" "$CLOOP_LLINT"
fi
