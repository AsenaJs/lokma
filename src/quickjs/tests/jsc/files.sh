#!/bin/sh
set -eu
export LC_ALL=C
processor=$1
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${OUT:-$TMPDIR/jsc-both}/objects-$processor
mkdir -p "$out/tests" || exit 1
cd "$top" || exit 1
target=
if [ "$processor" = arm64 ] && [ "$(uname -m)" != aarch64 ]; then
  headers=$(zig env | sed -n 's/.*lib_dir[^"]*"\([^"]*\)".*/\1/p')/libc/include
  [ -d "$headers/aarch64-linux-gnu" ] || { echo "the headers of arm64 are not here" >&2; exit 1; }
  target="--target=aarch64-unknown-linux-gnu -nostdlibinc -D__GLIBC_MINOR__=36 -isystem $headers/aarch64-linux-gnu -isystem $headers/generic-glibc -isystem $headers/aarch64-linux-any -isystem $headers/any-linux-any"
fi
"$LOKMA/tools/limited" run bun tools/jsc-files.ts "$processor" tests > "$out/tests.tsv" || exit 1
"$LOKMA/tools/limited" run bun tools/jsc-files.ts "$processor" program > "$out/program.tsv" || exit 1
for each in tests program; do sort -o "$out/$each.tsv" "$out/$each.tsv"; done
rm -f "$out"/*.o "$out/tests"/*.o "$out/failed" || exit 1
includes=$("$LOKMA/tools/limited" run bun -e 'import { includes } from "./tools/jsc-files.ts"; console.log(includes.map(path => "-I" + path).join(" "))') || exit 1
export out target processor includes
cut -f1,3 "$out/tests.tsv" > "$out/commands"
xargs -r -P 4 -L 1 sh -c '
  path=$1
  shift
  object=$(echo "$path" | tr / _).o
  set -- $target -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -funsigned-char -mno-implicit-float $includes "$@" -c "$path"
  nice "$LOKMA/tools/limited" free clang "$@" -o "$out/$object" || echo "$path" >> "$out/failed"
  nice "$LOKMA/tools/limited" free clang "$@" -DLOKMA_JIT_TESTS -o "$out/tests/$object" || echo "tests: $path" >> "$out/failed"' one < "$out/commands" || exit 1
if [ -s "$out/failed" ]; then
  sed 's/^/error: does not compile: /' "$out/failed"
  exit 1
fi
comm -23 "$out/tests.tsv" "$out/program.tsv" > "$out/only-rows.tsv"
cut -f1 "$out/only-rows.tsv" > "$out/only.tsv"
objects() { awk -v dir="$2" '{ gsub("/", "_", $1); print dir "/" $1 ".o" }' "$1"; }
objects "$out/program.tsv" "$out" > "$out/program.objects"
objects "$out/tests.tsv" "$out/tests" > "$out/tests.objects"
objects "$out/only.tsv" "$out" > "$out/only.objects"
xargs llvm-size -t < "$out/program.objects" > "$out/size"
files=$(wc -l < "$out/tests.tsv")
program=$(wc -l < "$out/program.tsv")
bytes=$(awk 'END { print $1 + $2 }' "$out/size")
echo "$processor: $files files, $program of them for a program, $bytes bytes"
for each in program tests only; do
  xargs -r llvm-nm -g < "$out/$each.objects" > "$out/$each.nm"
done
definitions() {
  awk 'NF == 3 && $2 ~ /[TDRBC]/ { print $3 }' "$1" > "$2/here"
  sort -o "$2/here" "$2/here"
  uniq -d < "$2/here" > "$2/twice"
}
definitions "$out/program.nm" "$out"
definitions "$out/tests.nm" "$out/tests"
awk '$1 == "U" { print $2 }' "$out/program.nm" > "$out/asked"
sort -u -o "$out/asked" "$out/asked"
awk 'NF == 3 && $2 == "T" { print $3 }' "$out/tests.nm" > "$out/tests/functions"
sort -u -o "$out/tests/functions" "$out/tests/functions"
comm -23 "$out/tests/functions" "$out/here" > "$out/tests/dumps"
awk 'NF == 3 && $2 == "T" { print $3 }' "$out/only.nm" > "$out/only.functions"
sort -u "$out/only.functions" "$out/tests/dumps" > "$out/dumps"
comm -12 "$out/asked" "$out/dumps" > "$out/missed"
[ ! -s "$out/twice" ] || { echo "error: with two bodies:"; cat "$out/twice"; }
[ ! -s "$out/tests/twice" ] || { echo "error: with two bodies in tests:"; cat "$out/tests/twice"; }
[ ! -s "$out/missed" ] || { echo "error: a program asks for a function that only builds for tests have:"; cat "$out/missed"; }
comm -23 "$out/asked" "$out/here" > "$out/unresolved"
awk '/^[A-Z][A-Za-z0-9]*_|^js_|^operation/ { count++ } END { print "asked for and written by nobody yet: " count + 0 }' "$out/unresolved"
[ ! -s "$out/failed" ] && [ ! -s "$out/twice" ] && [ ! -s "$out/tests/twice" ] && [ ! -s "$out/missed" ]
