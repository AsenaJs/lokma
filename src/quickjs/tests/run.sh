#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
hub=${LOKMA:-$(dirname "$(dirname "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)")")}
if [ -x "$hub/tools/limited" ]; then
  cache=$hub/.cache/glue
else
  cache=${XDG_CACHE_HOME:-$HOME/.cache}/lokma/glue
fi
quick=
if [ "${1:-}" = --quick ]; then
  quick=1
  shift
fi
[ $# -gt 0 ] || set -- $(cd "$here" && ls *.c | sed 's/\.c$//')
common="-std=gnu17 -D_GNU_SOURCE -funsigned-char"
fast="-O0 -g1 -fsanitize=address"
asan="-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
stress="-O1 -g1 -fsanitize=address -DFORCE_GC_AT_MALLOC"
key=$(cat "$here"/../engine/*.c "$here"/../engine/*.h | cksum | cut -d' ' -f1)
library=$cache/$key
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

within() {
  slot=$1
  shift
  if [ -x "$hub/tools/limited" ]; then
    "$hub/tools/limited" "$slot" "$@"
  else
    "$@"
  fi
}

prepare() {
  mode=$1
  eval "flags=\$$mode"
  mkdir -p "$library"
  for part in libregexp libunicode dtoa; do
    [ -f "$library/$mode-$part.o" ] && continue
    clang $flags $common -w -c "$here/../engine/$part.c" -o "$out/$mode-$part.o"
    mv "$out/$mode-$part.o" "$library/$mode-$part.o"
  done
}

unit() {
  name=$1
  mode=$2
  eval "flags=\$$mode"
  lane=glue-$mode
  [ "$mode" = fast ] && lane=free
  if within "$lane" clang $flags $common -Wall -Wno-unused-function -Wno-sign-compare -Wno-missing-braces "$here/$name.c" \
    "$library/$mode-libregexp.o" "$library/$mode-libunicode.o" "$library/$mode-dtoa.o" -lm -lpthread -o "$out/$name-$mode" > "$out/$name-$mode.out" 2>&1 \
    && within free timeout 60 "$out/$name-$mode" >> "$out/$name-$mode.out" 2>&1; then
    echo "ok    $name ($mode): $(tail -1 "$out/$name-$mode.out")"
  else
    echo "FAIL  $name ($mode)"
    head -80 "$out/$name-$mode.out"
    : > "$out/failed"
  fi
}

modes=${quick:+fast}
modes=${modes:-asan stress}
for mode in $modes; do prepare "$mode"; done
for name in "$@"; do
  for mode in $modes; do unit "$name" "$mode" & done
  wait
done
[ ! -f "$out/failed" ]
