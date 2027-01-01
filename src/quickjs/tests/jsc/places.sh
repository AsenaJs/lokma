#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${OUT:-${TMPDIR:-/tmp}/jsc-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
cd "$top"
include=$(clang -print-resource-dir)/include
export CPATH="$include"
report=$(mktemp "$out/places.XXXXXXXX")
trap 'rm -f "$report"' EXIT
status=0
"$LOKMA/tools/limited" free python3 tools/doors-left.py --engine-wasm --count > "$report" || status=$?
[ "$status" -le 1 ] || { echo "error: access scan failed ($status)" >&2; exit "$status"; }
python3 - "$report" "$here/places.tsv" "${1:-}" "$status" <<'END'
import os, re, sys

lines = open(sys.argv[1]).read().splitlines()
summary = lines and re.fullmatch(r"(\d+) places are left in (\d+) files, \d+ fields of classes go through js_fields\(\)", lines[-1])
if not summary:
    sys.exit("error: incomplete access scan")
now = {}
for line in lines[:-1]:
    row = re.fullmatch(r" *([1-9]\d*) ((?:engine|glue|wasm)/\S+\.[ch]|core\.c)", line)
    if not row or row[2] in now:
        sys.exit(f"error: invalid access count: {line}")
    now[row[2]] = int(row[1])
if (sum(now.values()), len(now)) != tuple(map(int, summary.groups())) or int(sys.argv[4]) != int(bool(now)):
    sys.exit("error: inconsistent access scan")
if sys.argv[3] == "--write":
    open(sys.argv[2], "w").write("file\tplaces\n" + "".join(f"{name}\t{count}\n" for name, count in sorted(now.items())))
allowed = dict(line.rstrip("\n").split("\t") for line in open(sys.argv[2]).readlines()[1:])
more = [f"error: {name} has {count} places that are not behind a door, {allowed.get(name, 0)} are allowed" for name, count in sorted(now.items()) if count > int(allowed.get(name, 0))]
print("\n".join(more) or f"{sum(now.values())} places are left in the engine and WebAssembly, none more than allowed")
os.replace(sys.argv[1], os.path.join(os.path.dirname(sys.argv[1]), "places.txt"))
sys.exit(bool(more))
END
