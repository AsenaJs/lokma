set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/vm_layout.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
set --
if [ "$(uname -m)" = x86_64 ]; then
    set -- -ffixed-r12 -ffixed-r13 -ffixed-r14 -ffixed-r15
fi
for mode in native wasm; do
    flags=
    if [ "$mode" = wasm ]; then flags=-DLOKMA_WASM; fi
    limited free gcc -std=gnu2x -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS "$@" $flags \
        -Ijsc/borders -I. -Iengine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode -Ijsc/heap -Ijsc/jit -Ijsc/assembler -Ijsc/llint \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all tests/jsc/vm_layout.c jsc/runtime/VMAccessors.c -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    vm_layout $mode"
done
