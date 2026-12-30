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
common="-std=gnu17 -D_GNU_SOURCE -DLOKMA_WASM -funsigned-char ${UNIT_FLAGS:-}"
libraries="-lm -lpthread"
suffix=
case $(uname -s) in
  MINGW* | MSYS*)
    libraries=-Wl,-stack:16777216
    suffix=.exe
    common="$common -D_CRT_SECURE_NO_WARNINGS -D_CRT_NONSTDC_NO_WARNINGS"
    ;;
esac
sources=$here/../..
fast="-O0 -g1 -fsanitize=address"
asan="-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
stress="-O1 -g1 -fsanitize=address -DFORCE_GC_AT_MALLOC"
tsan="-O1 -g1 -fsanitize=thread"
translated="-DLOKMA_JIT -DT2_CALLS_BEFORE=1"
fast_jit="$fast $translated"
asan_jit="$asan $translated"
asan_jit2="$asan_jit -DT2_RUNS_BEFORE=2 -DJ2_IS_ON=1 -DJ2_RUNS_BEFORE=2 -DB2_VERIFIES -DJ2_SHOWS -DJ2_ASKS -DT2_ASKS_HELD -fno-omit-frame-pointer"
compiles_twice=
case $(uname -sm) in
  "Linux x86_64" | "Linux aarch64") compiles_twice=usually ;;
  "Darwin arm64")
    compiles_twice=asked
    asan_jit2="$asan_jit2 -DJ2_HAS_WRITER"
    ;;
esac
tsan_jit="$tsan $translated"
key=$(cat "$here"/../engine/*.c "$here"/../engine/*.h | cksum | cut -d' ' -f1)
library=$cache/$key
out=$(mktemp -d "${LOKMA_UNITS:-${TMPDIR:-/tmp}}/units.XXXXXX")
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
within free bun "$here/not-made-yet.ts"
within free bun "$here/writers.ts" "$out/codegen"
within free bun "$here/names.ts"
within free bun "$here/positions.ts"

prepare() {
  mode=${1%_jit*}
  eval "flags=\$$mode"
  mkdir -p "$library"
  for part in libregexp libunicode dtoa; do
    [ -f "$library/$mode-$part.o" ] && continue
    clang $flags $common -w -c "$here/../engine/$part.c" -o "$out/$mode-$part.o"
    cp "$out/$mode-$part.o" "$library/.$mode-$part.$$"
    mv "$library/.$mode-$part.$$" "$library/$mode-$part.o"
  done
}

unit() {
  name=$1
  mode=$2
  eval "flags=\$$mode"
  [ "${mode%_jit*}" != tsan ] || export LIMIT_SYMBOLS=1
  case $mode in
    fast*) lane=free ;;
    *) lane=glue-${mode%_jit*} ;;
  esac
  include=
  [ -d "$here/$name" ] && include="-I$here/.. -I$here/$name -I$out/$name"
  [ -f "$here/$name/flags-$(uname -s)" ] && include="$include $(cat "$here/$name/flags-$(uname -s)")"
  [ -f "$here/$name/flags" ] && include="$include $(cat "$here/$name/flags")"
  time=60
  [ ! -f "$here/$name/seconds" ] || time=$(cat "$here/$name/seconds")
  time=${LIMIT_SECONDS:-$time}
  [ "$mode" != asan_jit2 ] || { time=280 && export LIMIT_MEMORY=3G; }
  if within "$lane" clang $flags $common -I"$out/codegen" -Wall -Wno-unused-function -Wno-sign-compare -Wno-missing-braces $include "$here/$name.c" \
    "$library/${mode%_jit*}-libregexp.o" "$library/${mode%_jit*}-libunicode.o" "$library/${mode%_jit*}-dtoa.o" $libraries -o "$out/$name-$mode$suffix" > "$out/$name-$mode.out" 2>&1 \
    && LIMIT_SECONDS=$time within run timeout $time "$out/$name-$mode$suffix" >> "$out/$name-$mode.out" 2>&1; then
    rm -f "$out/$name-$mode$suffix"
    echo "ok    $name ($mode): $(tail -1 "$out/$name-$mode.out")"
  else
    code=$?
    case $code in
      1) said= ;;
      124) said=": stopped by the clock" ;;
      137) said=": killed from outside, most often by a guard of the memory" ;;
      *) said=": it ended with $code" ;;
    esac
    echo "FAIL  $name ($mode)$said"
    head -80 "$out/$name-$mode.out"
    [ "$(wc -l < "$out/$name-$mode.out")" -le 80 ] || { echo "..." && tail -40 "$out/$name-$mode.out"; }
    : > "$out/failed"
  fi
  : > "$out/$name-$mode.done"
}

if [ "${JIT2:-}" = only ] && [ -z "$compiles_twice" ]; then
  echo "FAIL  JIT2=only: the second compiler has no writer for this system"
  exit 1
fi
modes=${quick:+fast}
modes=${modes:-asan stress}
translating=
case $(uname -sm) in
  "Linux x86_64" | "Linux aarch64" | "Darwin arm64" | MINGW*" x86_64" | MSYS*" x86_64")
    if clang -dM -E -x c /dev/null | awk '$2 == "__clang_major__" { major = $3 } $2 == "__apple_build_version__" { apple = 1 } END { exit major != 23 || apple }'; then
      translating=${quick:+fast_jit}
      second=0
      case $compiles_twice in
        usually) second=${JIT2:-1} ;;
        asked) second=${JIT2:-0} ;;
      esac
      [ "$second" = 0 ] && second= || second=" asan_jit2"
      translating=${translating:-asan_jit$second}
      modes="$modes $translating"
      [ "${JIT2:-}" != only ] || { translating=asan_jit2 && modes=asan_jit2; }
    else
      echo "skip  the JIT: its machine code is made by clang 23, and only clang 23 calls it right"
    fi
    ;;
esac
shares="$asan -DLOKMA_SHARES_NAMES -DJS_SHARES_NAMES=true"
if [ -z "$quick" ]; then
  [ -z "$translating" ] || shares="$shares $translated"
  modes="$modes shares"
fi
if [ -n "$translating" ] && [ -z "$quick" ]; then
  if [ "${JIT2:-}" = only ]; then
    :
  elif command -v opt > /dev/null && command -v zig > /dev/null; then
    : > "$out/stencils"
    (bun "$here/../jit/stencils.ts" --check && bun "$here/stencils.ts" && rm "$out/stencils") &
  else
    echo "skip  the machine code of the JIT is not compared with its operations: opt or zig is not here"
  fi
fi
if [ -n "$translating" ] && [ -z "$quick" ] && [ "$(uname -sm)" = "Linux x86_64" ]; then
  within free bun "$here/rings.ts" "$out/rings" --codegen "$out/codegen" || : > "$out/failed"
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
  case $name in
    jit | checker) only=$translating ;;
    plans_checker) only=$(echo "$modes" | sed 's/stress//') ;;
  esac
  if [ "$name" = code_image ]; then
    case $(uname -s) in
      Linux | Darwin)
        if [ -z "$quick" ]; then
          prepare "tsan${translating:+_jit}"
          only="$modes tsan${translating:+_jit}"
        fi
        ;;
      *)
        echo "skip  code_image: it asks for the pages and signals of POSIX"
        only=
        ;;
    esac
  fi
  if [ "$name" = jit_threads ]; then
    only=$translating
    case $(uname -s) in
      Linux | Darwin)
        if [ -n "$translating" ] && [ -z "$quick" ] && [ "${JIT2:-}" != only ]; then
          prepare tsan_jit
          only="$translating tsan_jit"
        fi
        ;;
    esac
  fi
  for mode in $only; do unit "$name" "$mode" & done
  wait
  for mode in $only; do
    [ -f "$out/$name-$mode.done" ] || { echo "FAIL  $name ($mode): it ended without a result" && : > "$out/failed"; }
  done
done
[ ! -f "$out/stencils" ] || { echo "FAIL  the machine code of the JIT is not compared with its operations, or is not what they give" && : > "$out/failed"; }
[ ! -f "$out/failed" ]
