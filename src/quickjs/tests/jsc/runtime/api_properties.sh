#!/bin/sh
set -eu
src=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d "$TMPDIR/api-properties.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
        -I"$src/jsc/borders" -I"$src" -I"$src/engine" -I"$src/jsc" -I"$src/jsc/runtime" \
        -I"$src/jsc/heap" -I"$src/jsc/bytecode" -I"$src/jsc/interpreter" -I"$src/jsc/llint" \
        -I"$src/jsc/jit" -I"$src/jsc/dfg" -I"$src/jsc/assembler" -I"$src/jsc/wtf" \
        -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function \
        -ffunction-sections -fdata-sections -Wl,--gc-sections,-z,start-stop-gc $flags \
        "$src/tests/jsc/runtime/api_properties.c" \
        "$src/jsc/runtime/JSCJSValue.c" \
        "$src/jsc/runtime/JSValueProperties.c" \
        "$src/jsc/runtime/JSObjectProperties.c" \
        "$src/jsc/runtime/JSObjectIndexedProperties.c" \
        "$src/jsc/runtime/PropertySlot.c" \
        "$src/jsc/runtime/Structure.c" \
        "$src/jsc/runtime/PropertyTable.c" \
        "$src/jsc/wtf/Lock.c" \
        -pthread -lm -o "$out/test"
    "$LOKMA/tools/limited" run "$out/test"
done
echo "ok    runtime/api_properties"
