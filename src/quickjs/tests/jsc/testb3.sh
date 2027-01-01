#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
own=$(cd "$here/../.." && pwd)
source=${SOURCE:-$own}
mode=${MODE:-plain}
case $mode in
  asan) flags="-O1 -fsanitize=address,undefined -fno-sanitize=function,alignment -fno-sanitize-recover=undefined" ;;
  plain) flags="-O1" ;;
esac
export ASAN_OPTIONS=detect_stack_use_after_return=0:detect_leaks=0:handle_segv=0:allow_user_segv_handler=1
out=${OUT:-}
[ -n "$out" ] || { out=$(mktemp -d); trap 'rm -r "$out"' EXIT; }
out=$out/$mode
for arch in ${ARCHS:-x64 arm64}; do
  mkdir -p "$out/$arch"
  t=$source/tests/jsc
  {
    echo "builddir = $out/$arch"
    echo "flags = -std=gnu23 -g1 $flags -Wall -Wextra -Wno-comma -Wno-unused-parameter -Wno-unused-function -Wno-parentheses -Wno-missing-field-initializers -D_GNU_SOURCE -DASSERT_ENABLED=1 -I$source/jsc/borders -I$source/jsc/assembler -I$source/jsc/jit -I$source/jsc/heap -I$source/jsc/b3 -I$source/jsc/b3/air -I$t -I$t/llint -I$t/b3"
    echo "rule cc"
    echo "  command = ${CC:-clang} \$flags \$more -MMD -MF \$out.d -c \$in -o \$out"
    echo "  depfile = \$out.d"
    echo "  deps = gcc"
    echo "rule weak"
    echo "  command = objcopy --weaken \$in \$out"
    echo "rule link"
    echo "  command = ${CC:-clang} $flags \$in -lpthread -lm -o \$out"
    first="-DLOKMA_JIT_TESTS" assembler="X86Assembler MacroAssemblerX86_64"
    [ "$arch" = x64 ] || { first="-DLOKMA_JIT_TESTS -include $t/arm64_on_host.h" assembler="ARM64Assembler MacroAssemblerARM64"; }
    objects=""
    one() {
      object=$out/$arch/$(basename "$1" .c).o
      echo "build $object: cc $1"
      echo "  more = ${2:-}"
      objects="$objects $object"
    }
    for file in "$source"/jsc/b3/*.c "$source"/jsc/b3/air/*.c "$t"/{AirReader,B3Reader}.c "$t"/b3/{gate_missing,gate_operations,standin_fmod}.c "$source"/jsc/jit/{RegisterSet,AssemblyHelpers}.c \
        "$source"/jsc/assembler/{AbstractMacroAssembler,LinkBuffer,MacroAssemblerEmit}.c $(printf "$source/jsc/assembler/%s.c " $assembler); do [ ! -e "$file" ] || one "$file" "$first"; done
    for file in "$source"/jsc/jit/ExecutableAllocator.c "$source"/jsc/wtf/{Arena,Vector,Lock,BitVector,HashMap}.c "$source"/jsc/wtf/graph/*.c $(ls "$source"/jsc/heap/*.c | grep -v HeapLimit); do one "$file"; done
    if [ -e "$t/b3/standin_2S72.c" ]; then
      one "$t/b3/standin_2S72.c" "$first"
      objects=${objects% *}
      echo "build $out/$arch/standin.weak.o: weak $out/$arch/standin_2S72.o"
      objects="$out/$arch/standin.weak.o $objects"
    fi
    one "$here/testb3.c" "$first -iquote $here -fwrapv"
    for file in "$here"/b3/testb3_*.c; do one "$file" "-fwrapv -fno-sanitize=all -Wno-unused-value -ffp-contract=off"; done
    echo "build $out/$arch/testb3: link $objects"
  } > "$out/$arch/build.ninja"
  ninja -f "$out/$arch/build.ninja" --quiet -j "${JOBS:-3}" "$out/$arch/testb3"
done
[ -z "${BUILD_ONLY:-}" ] || exit 0
status=0
for arch in ${ARCHS:-x64 arm64}; do
  echo "== $arch"
  "$out/$arch/testb3" "$@" || status=1
done
exit $status
