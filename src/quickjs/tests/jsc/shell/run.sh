#!/bin/sh
set -eu
shell=$(cd "$(dirname "$0")" && pwd)
: "${LOKMA:?source tools/env.sh first}"
export ASAN_OPTIONS=detect_stack_use_after_return=0:allocator_may_return_null=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}
export LIMIT_SYMBOLS=1
export UBSAN_OPTIONS=print_stacktrace=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}
[ $# -gt 0 ] || { echo "usage: run.sh <unit.c> [filter, -O0, --fuzz=, --agent=, --option=value]; MODES=\"asan stress tsan plain arm64\"" >&2; exit 2; }
case $1 in
  *.c) unit=$1 ;;
  *) unit=$1.c ;;
esac
shift
folder=$(cd "$(dirname "$unit")" && pwd)
name=$(basename "$unit" .c)
unit=$folder/$name.c
[ -f "$unit" ] || { echo "FAIL  $unit is not there" >&2; exit 2; }
case $folder in
  */tests/jsc | */tests/jsc/*) top=${folder%%/tests/jsc*} ;;
  *) top=$folder ;;
esac
borders=${BORDERS:-$top/jsc/borders}
[ -e "$borders/testing.h" ] || borders=$(cd "$(dirname "$0")/../../.." && pwd)/jsc/borders
nl='
'
caller=$(pwd)
case $TMPDIR in
  /*) ;;
  *) TMPDIR=$caller/$TMPDIR ;;
esac
sources=
if [ -f "$folder/$name.sources" ]; then
  cd "$top"
  while IFS= read -r source || [ -n "$source" ]; do
    [ -n "$source" ] || continue
    [ -f "$source" ] || { echo "FAIL  $name.sources names $source, which is not there" >&2; exit 2; }
    sources="${sources}${sources:+$nl}$source"
  done < "$folder/$name.sources"
fi
extra=
[ ! -f "$folder/$name.flags" ] || extra=$(cat "$folder/$name.flags")
engine=
old_ifs=$IFS
IFS=$nl
set -f
! grep -q 'Test_newVM\|DollarVM' "$unit" $sources || engine=1
set +f
IFS=$old_ifs
modes=${MODES:-asan${engine:+ stress}}
common="-D_GNU_SOURCE -DLOKMA_JIT_TESTS -funsigned-char -Wall -Wno-unused-function"
asan="-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined"
stress="-O1 -g1 -fsanitize=address -DFORCE_GC_AT_MALLOC"
tsan="-O1 -g1 -fsanitize=thread"
plain="-O2 -g1"
out=$(mktemp -d "$TMPDIR/unit-$name.XXXXXX")
trap 'rm -rf "$out"' EXIT

engine_objects() {
  key=$(cd "$top/engine" && find . -type f -name '*.[ch]' | LC_ALL=C sort | xargs cat | cksum | cut -d' ' -f1) || return 1
  store=${OUT:-$LOKMA/.cache/glue}/jsc-$key-$1
  mkdir -p "$store" || return 1
  for part in quickjs libregexp libunicode dtoa; do
    [ -f "$store/$part.o" ] && continue
    nice limited glue-asan clang -std=gnu17 $flags -D_GNU_SOURCE -funsigned-char -w -c "$top/engine/$part.c" -o "$out/$1-$part.o" || return 1
    cp "$out/$1-$part.o" "$store/.$part.$$" && mv "$store/.$part.$$" "$store/$part.o" || return 1
  done
  objects="$store/quickjs.o${nl}$store/libregexp.o${nl}$store/libunicode.o${nl}$store/dtoa.o"
}

build() {
  mode_name=$1
  objects=
  within=
  if [ -n "$engine" ]; then
    engine_objects "$mode_name" || return 1
    nice limited glue-asan clang -std=gnu17 $flags $common -I"$top/engine" -c "$shell/vm.c" -o "$out/$mode_name-vm.o" || return 1
    objects="${objects}${nl}$out/$mode_name-vm.o"
    within="-I$top/engine${nl}-I$shell"
  fi
  old_ifs=$IFS
  IFS=$nl
  set -f
  set -- -I"$borders" -I"$top" $within "$unit" $sources "$shell/shell.c" "$shell/standins.c" $objects
  set +f
  IFS=$old_ifs
  nice limited glue-asan clang -std=gnu23 $flags $common $extra "$@" -lm -lpthread -o "$out/$name-$mode_name" || return 1
}

for_arm64() {
  headers=$(zig env | sed -n 's/.*lib_dir[^"]*"\([^"]*\)".*/\1/p')/libc/include
  [ -d "$headers/aarch64-linux-gnu" ] || { echo "the headers of arm64 are not here" >&2; return 1; }
  within=
  if [ -n "$engine" ]; then
    within="-I$top/engine${nl}-I$shell"
    nice limited glue-asan clang --target=aarch64-unknown-linux-gnu -nostdlibinc -isystem "$headers/aarch64-linux-gnu" -isystem "$headers/generic-glibc" \
      -isystem "$headers/aarch64-linux-any" -isystem "$headers/any-linux-any" -std=gnu17 -O1 $common -I"$top/engine" -c "$shell/vm.c" -o "$out/arm64-vm.o" || return 1
  fi
  old_ifs=$IFS
  IFS=$nl
  set -f
  set -- "$unit" $sources "$shell/shell.c" "$shell/standins.c"
  set +f
  IFS=$old_ifs
  for source in "$@"; do
    old_ifs=$IFS
    IFS=$nl
    set -f
    set -- -I"$borders" -I"$top" $within
    set +f
    IFS=$old_ifs
    nice limited glue-asan clang --target=aarch64-unknown-linux-gnu -nostdlibinc -isystem "$headers/aarch64-linux-gnu" -isystem "$headers/generic-glibc" \
      -isystem "$headers/aarch64-linux-any" -isystem "$headers/any-linux-any" -std=gnu23 -O1 $common "$@" $extra -c "$source" -o "$out/arm64.o" || return 1
  done
}

listing=
for arg in "$@"; do
  [ "$arg" != --list ] || listing=1
done

failed=0
for mode in $modes; do
  case $mode in
    arm64)
      if for_arm64 > "$out/said" 2>&1; then
        echo "ok    $name (arm64): compiled, not run"
      else
        echo "FAIL  $name (arm64)"
        head -60 "$out/said"
        failed=1
      fi
      continue
      ;;
    asan | stress | tsan | plain) eval "flags=\$$mode" ;;
    *) echo "FAIL  no mode $mode" >&2; exit 2 ;;
  esac
  if ! (set -e; build "$mode") > "$out/said" 2>&1; then
    echo "FAIL  $name ($mode): it does not compile"
    head -60 "$out/said"
    failed=1
    continue
  fi
  code=0
  (cd "$caller" && exec nice limited run "$out/$name-$mode" "$@") > "$out/said" 2>&1 || code=$?
  if [ "$code" = 0 ]; then
    if [ -n "$listing" ]; then
      cat "$out/said"
    else
      echo "ok    $name ($mode): $(tail -1 "$out/said")"
      [ -z "${SHOW:-}" ] || cat "$out/said"
    fi
  else
    case $code in
      70) why=": a stand-in was called" ;;
      124) why=": stopped by the clock" ;;
      137) why=": killed from outside, most often by a guard of the memory" ;;
      *) why=": it ended with $code" ;;
    esac
    echo "FAIL  $name ($mode)$why"
    grep -v '^{' "$out/said" | head -80 || true
    failed=1
  fi
done
exit $failed
