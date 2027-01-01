#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
jsc=$here/../../jsc
engine=$here/../../engine
. "$LOKMA/tools/env.sh"
out=$(mktemp -d "$TMPDIR/class_table.XXXXXX")
trap 'rm -rf "$out"' EXIT
sed -n '/^    JS_CLASS_OBJECT = 1,/,/^    JS_CLASS_INIT_COUNT,/p' "$engine/core/head.c" | sed 's@JS_CLASS_@ENGINE_CLASS_@g' > "$out/ids.inc"
{
    echo '#include "ClassID.h"'
    echo 'enum {'
    cat "$out/ids.inc"
    echo '};'
    sed -n -e '/^#/p' -e 's/^    ENGINE_CLASS_\([A-Z0-9_]*\).*/_Static_assert(JS_CLASS_\1 == ENGINE_CLASS_\1, "\1");/p' "$out/ids.inc"
    echo '_Static_assert(JS_CLASS_INIT_COUNT == ENGINE_CLASS_INIT_COUNT, "count");'
} > "$out/ids.c"
for mode in native wasm; do
    flags=
    if [ "$mode" = wasm ]; then flags=-DLOKMA_WASM; fi
    limited free clang -std=gnu17 -Wall -Werror -DLOKMA_JSVALUE64 $flags -I"$engine" -I"$jsc/runtime" -I"$jsc/borders" -I"$jsc/heap" \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined "$here/class_table.c" "$out/ids.c" -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    class_table $mode"
done
