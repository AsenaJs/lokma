set -euo pipefail
src=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d "$TMPDIR/jsvalue.XXXXXXXX")
includes=(-I"$src/engine" -I"$src/jsc/borders")
for dir in "$src"/jsc/*/; do
    includes+=(-I"$dir")
done
for mode in core legacy; do
    extra=()
    if [[ $mode == core ]]; then
        extra=(-DLOKMA_CORE "$src/jsc/runtime/ClassTable.c" "$src/jsc/runtime/Structure.c")
    fi
    "$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_CHECKS_KINDS -O2 \
        -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function -ffunction-sections -fdata-sections \
        -Wl,--gc-sections,-z,start-stop-gc -fsanitize=address,undefined -fno-sanitize-recover=all \
        "${includes[@]}" "${extra[@]}" "$src/jsc/runtime/JSCJSValue.c" "$src/tests/jsc/runtime/JSCJSValue.c" -o "$out/$mode"
    "$LOKMA/tools/limited" run "$out/$mode"
    echo "ok    JSCJSValue $mode"
done
