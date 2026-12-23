#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
if [ -n "${LOKMA:-}" ]; then
  cache=$LOKMA/.cache/glue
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
sources=$here/../..
fast="-O0 -g1 -fsanitize=address"
asan="-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
stress="-O1 -g1 -fsanitize=address -DFORCE_GC_AT_MALLOC"
translated="-DLOKMA_JIT -DT2_CALLS_BEFORE=1 -fno-pic -no-pie"
fast_jit="$fast $translated"
asan_jit="$asan $translated"
key=$(cat "$here"/../engine/*.c "$here"/../engine/*.h | cksum | cut -d' ' -f1)
library=$cache/$key
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

within() {
  slot=$1
  shift
  if [ -n "${LOKMA:-}" ] && [ -x "$LOKMA/tools/limited" ]; then
    "$LOKMA/tools/limited" "$slot" "$@"
  else
    "$@"
  fi
}

bun "$sources/codegen/generate-node-errors.ts" --codegen-path="$out/codegen" --types-path="$out/codegen"
within free bun "$here/asked.ts"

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
  case $mode in
    fast*) lane=free ;;
    *) lane=glue-${mode%_jit} ;;
  esac
  include=
  [ -d "$here/$name" ] && include="-I$here/.. -I$here/$name -I$out/$name"
  [ -f "$here/$name/flags" ] && include="$include $(cat "$here/$name/flags")"
  if within "$lane" clang $flags $common -I"$out/codegen" -Wall -Wno-unused-function -Wno-sign-compare -Wno-missing-braces $include "$here/$name.c" \
    "$library/$mode-libregexp.o" "$library/$mode-libunicode.o" "$library/$mode-dtoa.o" -lm -lpthread -o "$out/$name-$mode" > "$out/$name-$mode.out" 2>&1 \
    && within run timeout 60 "$out/$name-$mode" >> "$out/$name-$mode.out" 2>&1; then
    echo "ok    $name ($mode): $(tail -1 "$out/$name-$mode.out")"
  else
    echo "FAIL  $name ($mode)"
    head -80 "$out/$name-$mode.out"
    : > "$out/failed"
  fi
}

modes=${quick:+fast}
modes=${modes:-asan stress}
translating=
if [ "$(uname -sm)" = "Linux x86_64" ]; then
  translating=${quick:+fast_jit}
  translating=${translating:-asan_jit}
  modes="$modes $translating"
fi
if [ -n "$translating" ] && [ -z "$quick" ]; then
  if clang --version | grep -q 'version 23\.'; then
    (bun "$here/../jit/stencils.ts" --check || : > "$out/failed") &
  else
    echo "skip  the machine code of the JIT is compared with its operations by clang 23 only"
  fi
fi
for mode in $modes; do prepare "$mode"; done
for name in "$@"; do
  if [ -f "$here/$name/prepare.ts" ] && ! within free bun "$here/$name/prepare.ts" "$out/$name" > "$out/$name.out" 2>&1; then
    echo "FAIL  $name: prepare.ts"
    head -80 "$out/$name.out"
    : > "$out/failed"
    continue
  fi
  only=$modes
  [ "$name" = jit ] && only=$translating
  for mode in $only; do unit "$name" "$mode" & done
  wait
done
[ ! -f "$out/failed" ]
