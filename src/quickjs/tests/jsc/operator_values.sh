#!/bin/sh
set -eu
export TZ=UTC
here=$(cd "$(dirname "$0")" && pwd)
engine=${ENGINE:-$here/../../engine}
. "$LOKMA/tools/env.sh"
out=$(mktemp -d "${TMPDIR:-/tmp}/operator_values.XXXXXX")
trap 'rm -rf "$out"' EXIT
common="-std=gnu17 -D_GNU_SOURCE -funsigned-char -w -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
if [ -n "${LOKMA_JSVALUE64:-}" ]; then common="$common -DLOKMA_JSVALUE64"; fi
sed "s|\"../../engine/quickjs.c\"|\"$engine/quickjs.c\"|" "$here/operator_values.c" > "$out/test.c"
build() { nice "$LOKMA/tools/limited" free clang $common $2 "$out/test.c" "$engine/libregexp.c" "$engine/libunicode.c" "$engine/dtoa.c" -lm -lpthread -o "$out/$1"; }
part() {
  if nice "$LOKMA/tools/limited" run "$out/$1" "$here/operator_values.js" "$here/operator_values.sums" "$2" "$3" > "$out/$1-$2.out" 2>&1; then
    echo "ok    $1 $2 of $3: $(tail -1 "$out/$1-$2.out")"
  else
    echo "FAIL  $1 $2 of $3"
    head -n "${LINES_SHOWN:-20}" "$out/$1-$2.out"
    return 1
  fi
}
two() {
  name=$1 of=$2
  shift 2
  while [ $# -gt 0 ]; do
    part "$name" "$1" "$of" &
    first=$!
    shift
    if [ $# -gt 0 ]; then
      part "$name" "$1" "$of" &
      second=$!
      shift
      wait "$second" || failed=1
    fi
    wait "$first" || failed=1
  done
}
if [ -z "${QUICK:-}" ]; then
  set -f
  set -- ${STRESS_SLICES:-3 38 45 52}
  [ "$#" -gt 0 ] || exit 2
  for slice do
    case "$slice" in
      [0-9]|[1-6][0-9]) ;;
      *) echo "invalid stress slice: $slice (expected 0 to 69)" >&2; exit 2 ;;
    esac
  done
fi
start=$(date +%s)
build usual "" &
usual=$!
failed=0
if [ -z "${QUICK:-}" ]; then
  build stress -DFORCE_GC_AT_MALLOC &
  wait "$!" || failed=1
fi
wait "$usual" || failed=1
[ "$failed" -eq 0 ]
echo "built in $(($(date +%s) - start)) s"
two usual 8 0 1 2 3 4 5 6 7
if [ -z "${QUICK:-}" ]; then
  two stress 70 "$@"
fi
exit "$failed"
