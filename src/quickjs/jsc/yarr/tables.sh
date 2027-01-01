#!/bin/sh
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/YarrTables.c}
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
${CC:-clang} -O2 -D_GNU_SOURCE -w -o "$work/generate" "$here/generateYarrTables.c" -lm
"$work/generate" > "$work/YarrTables.c"
cp "$work/YarrTables.c" "$out"
