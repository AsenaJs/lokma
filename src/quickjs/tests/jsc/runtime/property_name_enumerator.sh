#!/bin/sh
set -eu
src=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d "$TMPDIR/property-name-enumerator.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
"$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
    -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function -O1 -g1 \
    -ffunction-sections -fdata-sections -Wl,--gc-sections,-z,start-stop-gc \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$src" -I"$src/engine" -I"$src/jsc/borders" -I"$src/jsc/runtime" -I"$src/jsc/heap" \
    -I"$src/jsc/bytecode" -I"$src/jsc/interpreter" -I"$src/jsc/llint" -I"$src/jsc" \
    -I"$src/jsc/jit" -I"$src/jsc/assembler" -I"$src/jsc/wtf" \
    "$src/jsc/runtime/JSPropertyNameEnumerator.c" \
    "$src/jsc/runtime/Structure.c" \
    "$src/jsc/runtime/PropertyTable.c" \
    "$src/jsc/runtime/JSObjectProperties.c" \
    "$src/jsc/runtime/JSObjectIndexedProperties.c" \
    "$src/jsc/runtime/PropertySlot.c" \
    "$src/jsc/bytecode/Watchpoint.c" \
    "$src/jsc/wtf/Lock.c" \
    "$src/tests/jsc/runtime/property_name_enumerator.c" \
    -pthread -lm -o "$out/test"
ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_stack_use_after_return=0" \
    "$LOKMA/tools/limited" run "$out/test"
echo "ok    property_name_enumerator"
