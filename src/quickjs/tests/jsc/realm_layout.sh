set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/realm_layout.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
sed -n '/^typedef enum JSErrorEnum {/,/^} JSErrorEnum;/p' engine/core/head.c > "$out/native_errors.inc"
sed -n 's/^    JSValue \([a-zA-Z_][a-zA-Z_0-9]*\);$/CHECK_VALUE(\1)/p' jsc/runtime/JSGlobalObject.h > "$out/realm_values.inc"
test -s "$out/realm_values.inc"
for mode in native wasm; do
    flags=
    if [ "$mode" = wasm ]; then flags=-DLOKMA_WASM; fi
    limited free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS $flags -Wall -Werror \
        -I"$out" -Ijsc/borders -I. -Iengine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode -Ijsc/heap -Ijsc/jit -Ijsc/assembler \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
        tests/jsc/realm_layout.c jsc/runtime/JSGlobalObject.c jsc/wtf/Arena.c -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    realm_layout $mode"
done
