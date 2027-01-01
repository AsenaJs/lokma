set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/random_state.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
for mode in native wasm; do
    flags=
    if [ "$mode" = wasm ]; then flags=-DLOKMA_WASM; fi
    limited free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS $flags -Wall -Werror \
        -Ijsc/borders -I. -Iengine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode -Ijsc/heap -Ijsc/jit -Ijsc/assembler \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all tests/jsc/random_state.c -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    random_state $mode"
done
