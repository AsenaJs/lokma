#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
quickjs=${QUICKJS:-$here/../..}
. "$LOKMA/tools/env.sh"
out=$(mktemp -d "${TMPDIR:-/tmp}/host_fields.XXXXXX")
trap 'rm -rf "$out"' EXIT
if [ -z "${CODEGEN:-}" ]; then
  CODEGEN=$out/codegen
  "$LOKMA/tools/limited" run bun "$quickjs/../codegen/generate-node-errors.ts" --codegen-path="$CODEGEN" --types-path="$CODEGEN" > "$out/codegen.out"
fi
common="-std=gnu17 -D_GNU_SOURCE -funsigned-char -w -DLOKMA_WASM -I$CODEGEN -I$quickjs/tests ${FLAGS:--O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined}"
for part in libregexp libunicode dtoa; do
  nice "$LOKMA/tools/limited" free clang $common -c "$quickjs/engine/$part.c" -o "$out/$part.o"
done
one() {
  if nice "$LOKMA/tools/limited" free clang $common -DPART=$2 $3 "$quickjs/tests/jsc/host_fields.c" "$out/libregexp.o" "$out/libunicode.o" "$out/dtoa.o" -lm -lpthread -o "$out/$1" > "$out/$1.out" 2>&1 &&
    LIMIT_SYMBOLS=1 LIMIT_MEMORY=3G LIMIT_SECONDS=120 nice "$LOKMA/tools/limited" run "$out/$1" > "$out/$1.out" 2>&1; then
    echo "ok    $1: $(tail -1 "$out/$1.out")"
  else
    echo "FAIL  $1: $(grep -a -m4 'FAIL\|lived\|ERROR: \|runtime error\|error:' "$out/$1.out" | cut -c1-220)"
    : > "$out/failed"
  fi
}
for part in ${PARTS:-1 2 3 4}; do
  one part$part $part "" &
  [ -n "${QUICK:-}" ] || one stress$part $part -DFORCE_GC_AT_MALLOC &
  wait
done
[ ! -f "$out/failed" ]
