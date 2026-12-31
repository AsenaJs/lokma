#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${OUT:-$TMPDIR/jsc-both}
cd "$top"
include=$(clang -print-resource-dir)/include
export CPATH="$include"
"$LOKMA/tools/limited" free python3 tools/doors-left.py --quick --count > "$out/places.txt" || true
grep -qE '^ *[0-9]+|[0-9]+$' "$out/places.txt" || { echo "error: no list of places"; tail -5 "$out/places.txt"; exit 1; }
python3 - "$out/places.txt" "$here/places.tsv" "${1:-}" <<'END'
import re, sys

now = {}
for line in open(sys.argv[1]):
    found = re.search(r"((?:engine|glue|wasm)/\S+\.[ch]|core\.c)", line)
    number = re.search(r"(?<![\w./])(\d+)(?![\w./])", line)
    if found and number:
        now[found[1]] = int(number[1])
if sys.argv[3] == "--write":
    open(sys.argv[2], "w").write("file\tplaces\n" + "".join(f"{name}\t{count}\n" for name, count in sorted(now.items())))
allowed = dict(line.rstrip("\n").split("\t") for line in open(sys.argv[2]).readlines()[1:])
more = [f"error: {name} has {count} places that are not behind a door, {allowed.get(name, 0)} are allowed" for name, count in sorted(now.items()) if count > int(allowed.get(name, 0))]
print("\n".join(more) or f"{sum(now.values())} places are left in the engine, none more than allowed")
sys.exit(bool(more))
END
