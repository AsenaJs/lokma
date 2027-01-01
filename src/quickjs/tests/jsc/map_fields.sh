#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=${ENGINE:-$here/../../engine}
. "$LOKMA/tools/env.sh"
out=$(mktemp -d "${TMPDIR:-/tmp}/map_fields.XXXXXX")
trap 'rm -rf "$out"' EXIT
common="-std=gnu17 -D_GNU_SOURCE -funsigned-char -w ${MAP_FLAGS:-} ${OPTIMIZE:--O1} -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
sed "s|\"../../engine/quickjs.c\"|\"$engine/quickjs.c\"|" "$here/map_fields.c" > "$out/test.c"
one() {
  if nice "$LOKMA/tools/limited" free clang $common $2 "$out/test.c" "$engine/libregexp.c" "$engine/libunicode.c" "$engine/dtoa.c" -lm -lpthread -o "$out/$1" &&
    nice "$LOKMA/tools/limited" run "$out/$1" > "$out/$1.out" 2>&1; then
    echo "ok    $1: $(tail -1 "$out/$1.out")"
  else
    echo "FAIL  $1"
    if [ -f "$out/$1.out" ]; then head -${LINES_SHOWN:-30} "$out/$1.out"; fi
    return 1
  fi
}
one usual "" &
usual=$!
stress=
if [ -z "${QUICK:-}" ]; then
  one stress -DFORCE_GC_AT_MALLOC &
  stress=$!
fi
status=0
wait "$usual" || status=1
if [ -n "${stress:-}" ]; then
  wait "$stress" || status=1
fi
exit "$status"
