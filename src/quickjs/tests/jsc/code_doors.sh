#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=$here/../../engine
. "$LOKMA/tools/env.sh"
out=$(mktemp -d "${TMPDIR:-/tmp}/code_doors.XXXXXX")
trap 'rm -rf "$out"' EXIT
codegen=${CODEGEN:-$LOKMA/.cache/last-tests-codegen}
common="-w -std=gnu17 -D_GNU_SOURCE -DLOKMA_WASM -funsigned-char -O1 -g1 -I$codegen"
one() {
  if nice "$LOKMA/tools/limited" free clang $common $2 "$here/code_doors.c" "$engine/libregexp.c" "$engine/libunicode.c" "$engine/dtoa.c" -lm -lpthread -o "$out/$1" > "$out/$1.out" 2>&1 &&
    nice "$LOKMA/tools/limited" run "$out/$1" >> "$out/$1.out" 2>&1; then
    echo "ok    $1: $(tail -1 "$out/$1.out")"
  else
    echo "FAIL  $1"
    head -${LINES_SHOWN:-30} "$out/$1.out"
    return 1
  fi
}
one usual "-fsanitize=address,undefined -fno-sanitize-recover=undefined" &
usual=$!
status=0
if [ -z "${QUICK:-}" ]; then
  one stress "-fsanitize=address,undefined -fno-sanitize-recover=undefined -DFORCE_GC_AT_MALLOC" &
  stress=$!
  wait "$stress" || status=1
fi
wait "$usual" || status=1
exit "$status"
