#!/bin/sh
set -eu
usage='usage: tests/jsc/both.sh [comments|forms|headers|files|units]... [--only <part of a name>] [--share 1/2]

Without words all five. JOBS=4 is how many run beside each other, the longest first. --share 1/2 and --share 2/2 are the two halves, for two machines. OUT= holds the output of each, <name>.log.

comments  no code comment in jsc/ and tests/jsc/ (comments.py)
forms     the engine of today, with and without the compilers and plans, and with the marks of the parser;
          no more places outside of the doors than places.tsv allows
headers   each border alone, and the numbers of the layouts, x64 and arm64
files     each file of jsc/ with the flags that a build gives it, x64 and arm64; which dumps a program would miss
units     every unit of a part (units.tsv), at the end a list of what failed'
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
borders=$top/jsc/borders
export BORDERS="$borders" LOKMA_BORDERS="$borders" LOKMA top borders here
only=
share=1/1
what=
while [ $# -gt 0 ]; do
  case $1 in
    comments | forms | headers | files | units) what="$what $1" ;;
    --only) only=$2; shift ;;
    --share) share=$2; shift ;;
    *) echo "$usage" >&2; exit 2 ;;
  esac
  shift
done
what=${what:-comments forms headers files units}
OUT=${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/jsc-both.XXXXXXXX")}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
export OUT
limited=$LOKMA/tools/limited
export limited
work=$(mktemp -d "$OUT/runner.XXXXXXXX")
export work
trap 'rm -f "$work/list" "$work/header.sh" "$work/probe"; rmdir "$work"' EXIT
list=$work/list
: > "$list"
add() {
  case $1 in
    *"$only"*) printf '%s\t%s\t%s\tcheck\n' "$1" "$2" "$3" >> "$list" ;;
  esac
}

engine="nice \"\$limited\" free clang -std=gnu17 -D_GNU_SOURCE -funsigned-char -w -fsyntax-only -I. engine/quickjs.c"

for part in $what; do
  case $part in
    comments) add comments 5 'python3 -I tests/jsc/comments.py' ;;
    forms)
      add form-today 60 "$engine -DLOKMA_WASM"
      add form-compilers 60 "$engine -DLOKMA_WASM -DLOKMA_JIT -DT2_IS_ON=1 -DJ2_IS_ON=1 -DLOKMA_PLANS -DP_IS_ON=1"
      add form-marks 60 "$engine -DLOKMA_WASM -DLOKMA_REGISTERS"
      ! grep -q LOKMA_JSVALUE64 "$top/engine/quickjs.h" || add form-values64 60 "$engine -I\"\$borders\" -DLOKMA_REGISTERS -DLOKMA_JSVALUE64"
      add form-places 60 'sh tests/jsc/places.sh'
      ;;
    headers)
      cat > "$work/header.sh" <<'END'
set -eu
env_zig=$(zig env)
lib=$(printf '%s\n' "$env_zig" | sed -n 's/.*lib_dir[^"]*"\([^"]*\)".*/\1/p')
ziglib=$lib/libc/include
[ -n "$lib" ] && [ -d "$ziglib/generic-glibc" ] || { echo "error: missing Zig libc headers" >&2; exit 1; }
for arch in x86_64 aarch64; do
  case $arch in x86_64) cpu=x86 ;; aarch64) cpu=aarch64 ;; esac
  "$limited" free clang --target="$arch-unknown-linux-gnu" -nostdlibinc \
    -isystem "$ziglib/$cpu-linux-gnu" -isystem "$ziglib/generic-glibc" \
    -isystem "$ziglib/$cpu-linux-any" -isystem "$ziglib/any-linux-any" \
    -std=c23 -I"$borders" -Wall -Wextra -Werror -fsyntax-only "$@"
done
END
      for header in "$borders"/*.h; do
        name=$(basename "$header" .h)
        add "header-$name" 20 "sh \"\$work/header.sh\" -include \"$name.h\" -x c /dev/null"
      done
      for check in layout_check check_block1; do
        add "header-$check" 20 "sh \"\$work/header.sh\" \"\$borders/$check.c\""
      done
      add header-probe_abstract_heaps 20 '"$limited" free clang -std=c23 -I"$borders" "$borders/probe_abstract_heaps.c" -o "$work/probe" && "$limited" run "$work/probe"'
      add header-together 20 'set --; for each in "$borders"/*.h; do set -- "$@" -include "$each"; done; sh "$work/header.sh" "$@" -x c /dev/null'
      ;;
    files)
      for processor in x64 arm64; do add "files-$processor" 300 "sh tests/jsc/files.sh $processor"; done
      ;;
    units)
      python3 -I - "$here" "$only" >> "$list" <<'END'
from pathlib import Path
import runpy, sys

here, only = Path(sys.argv[1]), sys.argv[2]
unit_script = runpy.run_path(str(here / "gate.py"))["unit_script"]
required = "marks bindings promise_fields code_doors library_fields operator_values host_doors map_fields".split()
scripts = set()
units = {}
try:
    header, *rows = (here / "units.tsv").read_text().splitlines()
    if header != "unit\tseconds\tcommand":
        raise ValueError("invalid header")
    for row in rows:
        name, seconds, command = row.split("\t")
        if not name or name in units or not seconds.isdecimal():
            raise ValueError(f"invalid or duplicate name {name!r}")
        script = unit_script(command)
        expected = {"marks": "marks/marks", "bindings": "bindings_test"}.get(name, name) + ".sh"
        if script in scripts or (name in required and script != expected):
            raise ValueError(f"wrong or duplicate script for {name}: {script}")
        scripts.add(script)
        units[name] = row
    for name in required:
        if name not in units:
            raise ValueError(f"missing mandatory unit {name}")
except ValueError as error:
    sys.exit(f"error: invalid unit manifest: {error}")
for name, row in units.items():
    if only in name:
        print(row + "\tunit")
END
      ;;
  esac
done
python3 -I - "$list" "$share" "${JOBS-4}" <<'END'
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os, re, runpy, shlex, subprocess, sys, tempfile, time

listing, share, workers = sys.argv[1:]
if not re.fullmatch(r"[1-9]\d*/[1-9]\d*", share) or not re.fullmatch(r"[1-9]\d*", workers):
    sys.exit("error: expected positive JOBS and --share index/count")
index, count = map(int, share.split("/"))
if index > count:
    sys.exit("error: share index exceeds count")
top, out = Path(os.environ["top"]), Path(os.environ["OUT"]).resolve()
jobs = {}
for line in Path(listing).read_text().splitlines():
    name, seconds, command, kind = line.split("\t")
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.-]*", name) or name in jobs or not seconds.isdecimal() or not command:
        sys.exit(f"error: invalid or duplicate job {name}")
    jobs[name] = (int(seconds), command, kind)
selected = sorted(jobs, key=lambda name: -jobs[name][0])[index-1::count]
if not selected:
    sys.exit("error: no jobs selected")
gate = runpy.run_path(str(Path(os.environ["here"]) / "gate.py"))
missing = []
for name in selected:
    _, command, kind = jobs[name]
    if kind == "unit":
        scripts = [word for word in shlex.split(command) if word.endswith(".sh")]
        if not scripts:
            sys.exit(f"error: no script for {name}")
        for script in scripts:
            path = top / script.removeprefix("$top/")
            try:
                gate["require"](path)
            except ValueError as error:
                missing.append(f"error: prerequisite for {name}: {error}")
if missing:
    sys.exit("\n".join(missing))

unit_env = gate["test_environment"](out)
for key in ("BINDINGS_FLAGS", "BINDINGS_SYMBOLS", "CODEGEN", "LOKMA_JSVALUE64", "MAP_FLAGS", "OPTIMIZE", "STRESS_SLICES"):
    unit_env.pop(key, None)


def run(name):
    start = time.monotonic()
    log = out / f"{name}.log"
    env = None
    if jobs[name][2] == "unit":
        directory = tempfile.mkdtemp(prefix=name + ".", dir=out)
        env = dict(unit_env, OUT=directory, TMPDIR=directory)
    with log.open("wb") as output:
        result = subprocess.run(["sh", "-c", jobs[name][1]], cwd=top, env=env, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT)
    print(f"FAIL  {name}: {log}" if result.returncode else f"ok    {name}, {time.monotonic()-start:.0f} s", flush=True)
    return result.returncode

with ThreadPoolExecutor(max_workers=int(workers)) as pool:
    results = list(pool.map(run, selected))
failed = sum(code != 0 for code in results)
print(f"{len(results)-failed} ok, {failed} failed")
sys.exit(bool(failed or len(results) != len(selected)))
END
