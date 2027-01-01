#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
binary=$(mktemp "$TMPDIR/native_calls.XXXXXX")
trap 'rm -f "$binary"' EXIT
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS \
        -funsigned-char -I. -isystem engine -Ijsc/borders -Ijsc -Ijsc/runtime -Ijsc/heap -Ijsc/interpreter \
        -Ijsc/bytecode -Ijsc/llint -Ijsc/jit -Ijsc/dfg -Ijsc/assembler -Ijsc/wtf -Wall -Wextra -Werror \
        $flags -ffunction-sections -fdata-sections -fuse-ld=lld -Wl,--gc-sections tests/jsc/native_calls.c \
        jsc/runtime/VMAccessors.c jsc/runtime/JSFunction.c -o "$binary"
    "$LOKMA/tools/limited" run "$binary"
done
