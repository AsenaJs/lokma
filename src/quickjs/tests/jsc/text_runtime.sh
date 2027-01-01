set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/text_runtime.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
for mode in native wasm; do
    flags=
    if [ "$mode" = wasm ]; then flags=-DLOKMA_WASM; fi
    limited free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS -DLOKMA_CORE=1 $flags \
        -Ijsc/borders -I. -Iengine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode -Ijsc/heap -Ijsc/jit -Ijsc/assembler -Ijsc/llint \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Wl,--wrap=StringImpl_tryCreateUninitialized -Wl,--wrap=StringImpl_tryCreateTerminated -Wl,--wrap=StringImpl_create8 \
        tests/jsc/text_runtime.c jsc/runtime/AtomStringTable.c jsc/runtime/JSString.c jsc/runtime/JSStringJoiner.c \
        jsc/runtime/SmallStrings.c jsc/runtime/StringImpl.c jsc/runtime/Symbol.c jsc/runtime/VMAccessors.c \
        jsc/runtime/HelperThreadPool.c jsc/runtime/OptionsDefaults.c jsc/heap/*.c \
        jsc/wtf/Arena.c jsc/wtf/BitVector.c jsc/wtf/ConcurrentPtrHashSet.c jsc/wtf/Lock.c jsc/wtf/Vector.c \
        -lm -pthread -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    text_runtime $mode"
done
