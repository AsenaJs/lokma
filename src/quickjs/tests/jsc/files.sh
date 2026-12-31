#!/bin/sh
set -u
export LC_ALL=C
processor=$1
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${OUT:-$TMPDIR/jsc-both}/objects-$processor
mkdir -p "$out"
cd "$top" || exit 1
target=
if [ "$processor" = arm64 ] && [ "$(uname -m)" != aarch64 ]; then
  headers=$(zig env | sed -n 's/.*lib_dir[^"]*"\([^"]*\)".*/\1/p')/libc/include
  [ -d "$headers/aarch64-linux-gnu" ] || { echo "the headers of arm64 are not here" >&2; exit 1; }
  target="--target=aarch64-unknown-linux-gnu -nostdlibinc -isystem $headers/aarch64-linux-gnu -isystem $headers/generic-glibc -isystem $headers/aarch64-linux-any -isystem $headers/any-linux-any"
fi
"$LOKMA/tools/limited" run bun tools/jsc-files.ts "$processor" tests > "$out/tests.tsv" || exit 1
"$LOKMA/tools/limited" run bun tools/jsc-files.ts "$processor" program > "$out/program.tsv" || exit 1
for each in tests program; do sort -o "$out/$each.tsv" "$out/$each.tsv"; done
rm -f "$out"/*.o "$out/failed"
export out target processor
cut -f1,3 "$out/tests.tsv" | tr '\t' ' ' | xargs -r -P 4 -L 1 sh -c '
  path=$1
  shift
  object=$out/$(echo "$path" | tr / _).o
  nice "$LOKMA/tools/limited" free clang $target -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -funsigned-char -mno-implicit-float -Ijsc/borders -I. -Iengine -Ijsc/runtime -Ijsc/heap -Ijsc/bytecode -Ijsc/interpreter -Ijsc/llint "$@" -c "$path" -o "$object" || echo "$path" >> "$out/failed"' one
objects() { cut -f1 "$1" | while read -r path; do object=$out/$(echo "$path" | tr / _).o; [ ! -f "$object" ] || echo "$object"; done; }
if [ -s "$out/failed" ]; then
  sed 's/^/error: does not compile: /' "$out/failed"
fi
echo "$processor: $(wc -l < "$out/tests.tsv") files, $(wc -l < "$out/program.tsv") of them for a program, $(objects "$out/program.tsv" | xargs llvm-size -t | awk 'END { print $1 + $2 }') bytes"
objects "$out/program.tsv" | xargs llvm-nm --defined-only -g 2> /dev/null | awk 'NF == 3 && $2 ~ /[TDRBC]/ { print $3 }' | sort > "$out/here"
uniq -d < "$out/here" > "$out/twice"
objects "$out/program.tsv" | xargs llvm-nm -u 2> /dev/null | awk '$1 == "U" { print $2 }' | sort -u > "$out/asked"
comm -23 "$out/tests.tsv" "$out/program.tsv" | cut -f1 > "$out/only.tsv"
objects "$out/only.tsv" | xargs -r llvm-nm --defined-only -g 2> /dev/null | awk 'NF == 3 && $2 == "T" { print $3 }' | sort -u > "$out/dumps"
comm -12 "$out/asked" "$out/dumps" > "$out/missed"
[ ! -s "$out/twice" ] || { echo "error: with two bodies:"; cat "$out/twice"; }
[ ! -s "$out/missed" ] || { echo "error: a program asks for a function that only builds for tests have:"; cat "$out/missed"; }
echo "asked for and written by nobody yet: $(sort -u "$out/here" | comm -23 "$out/asked" - | grep -cE '^[A-Z][A-Za-z0-9]*_|^js_|^operation')"
[ ! -s "$out/failed" ] && [ ! -s "$out/twice" ] && [ ! -s "$out/missed" ]
