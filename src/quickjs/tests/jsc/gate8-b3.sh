#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
source=$(cd "$here/../.." && pwd)
if [ "${1:-}" = testb3 ]; then
  [ "$#" = 1 ] || { echo "testb3 takes no additional arguments" >&2; exit 2; }
  if [ -z "${OUT:-}" ]; then OUT=$(mktemp -d); trap 'rm -r "$OUT"' EXIT; fi
  unset LIST FIRST KEEP SHOW FAST
  export LC_ALL=C
  rows=$OUT/testb3/plain
  SOURCE="$source" OUT="$OUT/testb3" MODE=plain ARCHS="x64 arm64" BUILD_ONLY=1 JOBS=${JOBS:-2} bash "$here/testb3.sh"
  for arch in x64 arm64; do
    dir=$rows/$arch
    echo "testb3 $arch"
    LIST=1 "$dir/testb3" > "$dir/names"
    awk 'NF && !seen[$0]++ { print $0 "\t1\t1\t1\t1\t1"; next } { exit 1 } END { if (NR < 2060) exit 1 }' "$dir/names" > "$dir/expected"
    STATUS=1 MODES=31 "$dir/testb3" > "$dir/rows.tsv"
    cmp "$dir/expected" "$dir/rows.tsv"
  done
  cmp "$rows/x64/names" "$rows/arm64/names"
  exit 0
fi
if [ "${1:-}" = air ]; then
  [ "$#" = 1 ] || { echo "air takes no additional arguments" >&2; exit 2; }
  exec bash "$here/air/gate8.sh"
fi
if [ $# = 0 ] && [ -z "${MODE:-}" ]; then
  if [ -z "${OUT:-}" ]; then OUT=$(mktemp -d); trap 'rm -r "$OUT"' EXIT; fi
  export OUT
  holds=1
  check() { if ! "$@"; then holds=0; echo "RED: $*"; fi; }
  MODE=plain ARCHS=x64 check bash "$0" air
  MODE=asan ARCHS="x64 arm64" check bash "$0" air
  check bash "$0" testb3
  MODE=asan BUILD_ONLY=1 bash "$0"
  MODE=plain ARCHS=x64 BUILD_ONLY=1 bash "$0"
  export COUNT=${COUNT:-50}
  FROM=1000 COUNT=$((COUNT * 14)) MODE=plain ARCHS=x64 check bash "$0" lowered random reduce rest lowering
  MODE=asan check bash "$0" lowered random reduce rest lowering
  if [ -r "${LOKMA_B3_DUMP:-}" ]; then
    MODE=plain ARCHS=x64 check bash "$0" dump
    for program in replay lowering_replay; do
      "$OUT/plain/x64/$program" "$LOKMA_B3_DUMP" | tee "$OUT/$program.txt"
    done
    check test "$(grep -c "the same as bun's" "$OUT/replay.txt")" -ge 8
    check awk "/the same as bun/ && \$2 != \$4 { bad = 1 } END { exit bad }" "$OUT/replay.txt"
    check awk '/with its opcodes/ && $2 != $10 { bad = 1 } END { exit bad }' "$OUT/lowering_replay.txt"
  else
    holds=0
    echo "RED: LOKMA_B3_DUMP names no dump of the stock bun"
  fi
  if [ -n "${PLANTS:-}" ]; then
    MODE=plain ARCHS=arm64 BUILD_ONLY=1 bash "$0"
    COUNT=${PLANT_COUNT:-200} check python3 "$here/gate8_plants.py" "$OUT/plain"
  fi
  [ $holds = 1 ] && echo "GATE 8, B3 AND AIR: HOLDS" || { echo "GATE 8, B3 AND AIR: DOES NOT HOLD"; exit 1; }
  exit 0
fi
mode=${MODE:-asan}
case $mode in
  asan) flags="-O1 -fsanitize=address,undefined -fno-sanitize=function,alignment -fno-sanitize-recover=undefined" ;;
  plain) flags="-O1" ;;
esac
export ASAN_OPTIONS=detect_stack_use_after_return=0:detect_leaks=0:handle_segv=0:allow_user_segv_handler=1
out=${OUT:-}
[ -n "$out" ] || { out=$(mktemp -d); trap 'rm -r "$out"' EXIT; }
out=$out/$mode
mkdir -p "$out"
for arch in ${ARCHS:-x64 arm64}; do
  mkdir -p "$out/$arch"
  targets=""
  [ "$mode$arch" != plainx64 ] || targets="$out/$arch/replay $out/$arch/lowering_replay"
  {
    echo "builddir = $out/$arch"
    echo "flags = -std=gnu23 -g1 $flags -Wall -Wextra -Wno-comma -Wno-unused-parameter -Wno-unused-function -Wno-parentheses -Wno-missing-field-initializers -D_GNU_SOURCE -DASSERT_ENABLED=1 -I$source/jsc/borders -I$source/jsc/assembler -I$source/jsc/jit -I$source/jsc/heap -I$source/jsc/b3 -I$source/jsc/b3/air -I$here -I$here/llint"
    echo "rule cc"
    echo "  command = \${CC:-clang} \$flags \$more -MMD -MF \$out.d -c \$in -o \$out" | sed 's/\${CC:-clang}/'"${CC:-clang}"/
    echo "  depfile = \$out.d"
    echo "  deps = gcc"
    echo "rule link"
    echo "  command = ${CC:-clang} $flags \$in -lpthread -lm -o \$out"
    first="" own="jsc/assembler/X86Assembler.c jsc/assembler/MacroAssemblerX86_64.c"
    [ "$arch" = x64 ] || { first="-include $here/arm64_on_host.h" own="jsc/assembler/ARM64Assembler.c jsc/assembler/MacroAssemblerARM64.c"; }
    objects=""
    one() {
      object=$out/$arch/$(basename "$1" .c).o
      echo "build $object: cc $source/$1"
      echo "  more = ${2:-}"
      [ -n "${3:-}" ] || objects="$objects $object"
    }
    cd "$source"
    for file in jsc/b3/*.c jsc/b3/air/*.c tests/jsc/AirReader.c tests/jsc/B3Reader.c; do one "$file" "-DLOKMA_JIT_TESTS $first"; done
    for file in tests/jsc/b3/gate_operations.c tests/jsc/b3/B3Random.c tests/jsc/b3/gate_{reduce,reduce_rest,lowering}.c tests/jsc/b3/standin_fmod.c; do [ ! -e "$file" ] || one "$file" "-DLOKMA_JIT_TESTS $first"; done
    for file in jsc/jit/RegisterSet.c jsc/jit/AssemblyHelpers.c jsc/assembler/AbstractMacroAssembler.c jsc/assembler/LinkBuffer.c jsc/assembler/MacroAssemblerEmit.c $own; do one "$file" "$first"; done
    for file in jsc/jit/ExecutableAllocator.c jsc/wtf/{Arena,Vector,Lock,BitVector,HashMap}.c jsc/wtf/graph/*.c $(ls jsc/heap/*.c | grep -v HeapLimit); do one "$file"; done
    one tests/jsc/b3/gate8_b3.c "-DLOKMA_JIT_TESTS -fno-sanitize=null,nonnull-attribute $first" own
    echo "build $out/$arch/gate8_b3: link $objects $out/$arch/gate8_b3.o"
    if [ "$mode$arch" = plainx64 ]; then
      one tests/jsc/b3/replay.c "-DLOKMA_JIT_TESTS" own
      one tests/jsc/b3/gate_vm.c "" own
      one tests/jsc/b3/B3Interpreter.c "-DLOKMA_JIT_TESTS" own
      one tests/jsc/b3/lowering_replay.c "-DLOKMA_JIT_TESTS -DCPUFeatures_supported=lowering_features -DRegisterSet_macroClobberedGPRs=lowering_clobbered -DB3JumpTable_generate=lowering_table -DB3LowerMacros_truncateDoubleToInt32=lowering_truncate" own
      plainObjects="${objects//$out\/$arch\/gate_lowering.o/} $out/$arch/gate_vm.o $out/$arch/B3Interpreter.o"
      echo "build $out/$arch/replay: link $out/$arch/replay.o $plainObjects"
      echo "build $out/$arch/lowering_replay: link $out/$arch/lowering_replay.o $plainObjects"
    fi
  } > "$out/$arch/build.ninja"
  ninja -f "$out/$arch/build.ninja" --quiet -j "${JOBS:-3}" "$out/$arch/gate8_b3" $targets
done
[ -z "${BUILD_ONLY:-}" ] || exit 0
for arch in ${ARCHS:-x64 arm64}; do
  echo "== $arch"
  "$out/$arch/gate8_b3" "$@"
done
