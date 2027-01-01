#!/bin/sh
set -eu
export LC_ALL=C
processor=${1:-}
case "$processor" in
  x64) arch=x86_64; family=x86 ;;
  arm64) arch=aarch64; family=aarch64 ;;
  *) echo "usage: files.sh x64|arm64" >&2; exit 2 ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${OUT:-$TMPDIR/jsc-both}/objects-$processor
mkdir -p "$out"
out=$(cd "$out" && pwd)
cd "$top"
headers=
host=$(uname -m)
case "$host" in arm64) host=aarch64 ;; amd64) host=x86_64 ;; esac
if [ "$(uname -s)" != Linux ] || [ "$arch" != "$host" ]; then
  env_zig=$(zig env)
  lib=$(printf '%s\n' "$env_zig" | sed -n 's/.*lib_dir[^"]*"\([^"]*\)".*/\1/p')
  [ -n "$lib" ] || { echo "error: cannot locate Zig headers" >&2; exit 1; }
  headers=$lib/libc/include
  for dir in "$family-linux-gnu" generic-glibc "$family-linux-any" any-linux-any; do
    [ -d "$headers/$dir" ] || { echo "error: missing $processor headers: $headers/$dir" >&2; exit 1; }
  done
fi
for each in tests program; do
  "$LOKMA/tools/limited" run bun tools/jsc-files.ts "$processor" "$each" > "$out/$each.tsv"
  sort -o "$out/$each.tsv" "$out/$each.tsv"
  awk -F '\t' 'NF != 3 || $1 !~ /^jsc\/[^[:space:]]+\.c$/ || !$2 || !$3 || seen[$1]++ { exit 1 } END { if (!NR) exit 1 }' "$out/$each.tsv" ||
    { echo "error: empty or invalid $each manifest" >&2; exit 1; }
done
comm -13 "$out/tests.tsv" "$out/program.tsv" > "$out/missing"
[ ! -s "$out/missing" ] || { echo "error: program entries absent from tests" >&2; cat "$out/missing" >&2; exit 1; }
mkdir -p "$out/tests"
rm -f "$out"/*.o "$out/tests"/*.o "$out/failed"
export out headers arch family
awk -F '\t' '{ print "program", $1, $3 }' "$out/program.tsv" > "$out/commands"
awk -F '\t' '{ print "tests", $1, $3 }' "$out/tests.tsv" >> "$out/commands"
xargs -r -P 4 -L 1 sh -ec '
  kind=$1
  path=$2
  shift 2
  object=$(echo "$path" | tr / _).o
  if [ "$kind" = tests ]; then
    object=tests/$object
    set -- -DLOKMA_JIT_TESTS "$@"
  fi
  if [ -n "$headers" ]; then
    set -- "--target=$arch-unknown-linux-gnu" -nostdlibinc -D__GLIBC_MINOR__=36 \
      -isystem "$headers/$family-linux-gnu" -isystem "$headers/generic-glibc" \
      -isystem "$headers/$family-linux-any" -isystem "$headers/any-linux-any" "$@"
  fi
  nice "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -funsigned-char -mno-implicit-float -Ijsc/borders -I. -Iengine -Ijsc/runtime -Ijsc/heap -Ijsc/bytecode -Ijsc/interpreter -Ijsc/llint -Ijsc -Ijsc/jit -Ijsc/assembler -Ijsc/dfg -Ijsc/wtf/graph -Ijsc/ftl -Ijsc/b3 -Ijsc/b3/air "$@" -c "$path" -o "$out/$object" || echo "$path ($kind)" >> "$out/failed"' one < "$out/commands"
if [ -s "$out/failed" ]; then
  sed 's/^/error: does not compile: /' "$out/failed" >&2
  exit 1
fi
cd "$out"
awk -F '\t' '$2 == "-"' program.tsv > core.tsv
[ -s core.tsv ] || { echo "error: empty core manifest" >&2; exit 1; }
for each in program tests core; do
  awk '{ gsub("/", "_", $1); print (FILENAME == "tests.tsv" ? "tests/" : "") $1 ".o" }' "$each.tsv" > "$each.objects"
  xargs -r llvm-nm -g --format=sysv < "$each.objects" > "$each.nm" ||
    { echo "error: llvm-nm failed for $each" >&2; exit 1; }
  awk -F '|' '
    FILENAME == ARGV[1] { expected[$0]++; next }
    /^Symbols from .*:$/ { sub(/^Symbols from /, ""); sub(/:$/, ""); file = $0; found[file]++; next }
    /^Name +Value +Class / { headers[file]++; next }
    /^[[:space:]]*$/ { next }
    NF != 7 || !headers[file] || $1 !~ /[^ ]/ || $3 !~ /^ *[[:alpha:]?] *$/ { exit 1 }
    { sub(/ +$/, "", $1); gsub(/ /, "", $3); print $3, $1 }
    END {
      for (f in expected) if (expected[f] != 1 || found[f] != 1 || headers[f] != 1) exit 1
      for (f in found) if (!(f in expected)) exit 1
    }' "$each.objects" "$each.nm" > "$each.symbols" ||
    { echo "error: incomplete llvm-nm inspection of $each" >&2; exit 1; }
  xargs -r llvm-readelf --wide --symbols < "$each.objects" > "$each.elf"
  awk '$1 ~ /^[0-9]+:$/ && $5 != "LOCAL" { for (i = 1; i <= 7; i++) sub(/^[[:space:]]*[^[:space:]]+[[:space:]]+/, ""); print }' "$each.elf" > "$each.expected"
  cut -d ' ' -f 2- "$each.symbols" > "$each.actual"
  for names in "$each.expected" "$each.actual"; do sort -o "$names" "$names"; done
  cmp -s "$each.expected" "$each.actual" ||
    { echo "error: incomplete llvm-nm inspection of $each" >&2; exit 1; }
done
xargs llvm-size -t < program.objects > size
bytes=$(awk '$NF == "(TOTALS)" { sum += $1 + $2; totals++ } END { if (!totals) exit 1; print sum }' size)
echo "$processor: $(wc -l < tests.tsv) files, $(wc -l < program.tsv) of them for a program, $bytes bytes"
awk '$1 ~ /^[TDRBC]$/ { sub(/^[^ ]+ /, ""); print }' program.symbols > here
sort -o here here
uniq -d < here > twice
awk '$1 == "U" { sub(/^[^ ]+ /, ""); print }' program.symbols > asked
sort -u -o asked asked
awk '$1 ~ /^[TDRBC]$/ { sub(/^[^ ]+ /, ""); print }' tests.symbols > tests/here
sort -o tests/here tests/here
uniq -d < tests/here > tests/twice
[ ! -s tests/twice ] || { echo "error: with two bodies in tests:"; cat tests/twice; }
for each in program tests core; do
  awk '$1 ~ /^[TDRBCWV]$/ { sub(/^[^ ]+ /, ""); print }' "$each.symbols" > "$each.available"
  sort -u "$each.available" > "$each.defined"
done
awk '$1 == "U" { sub(/^[^ ]+ /, ""); print }' core.symbols > core.asked
sort -u -o core.asked core.asked
comm -23 program.defined core.defined > tiers
comm -12 core.asked tiers > disabled
[ ! -s disabled ] || { echo "error: core asks for symbols supplied by only disabled tiers:"; cat disabled; }
comm -23 tests.defined program.defined > dumps
comm -12 asked dumps > missed
[ ! -s twice ] || { echo "error: with two bodies:"; cat twice; }
[ ! -s missed ] || { echo "error: a program asks for a function that only builds for tests have:"; cat missed; }
comm -23 asked program.defined > unresolved
awk '/^[A-Z][A-Za-z0-9]*_|^js_|^operation/ { count++ } END { print "asked for and written by nobody yet: " count + 0 }' unresolved
[ ! -s disabled ] && [ ! -s twice ] && [ ! -s tests/twice ] && [ ! -s missed ]
