set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
jsc=$src/jsc
binary=$(mktemp "$TMPDIR/jit_operations_arithmetic.XXXXXX")
trap 'rm -f "$binary"' EXIT
for flags in "-O2" "-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
        -fno-omit-frame-pointer -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function \
        $flags -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I"$src/engine" -I"$jsc/borders" -I"$jsc/runtime" -I"$jsc/jit" -I"$jsc/heap" -I"$jsc/wtf" \
        -I"$jsc/bytecode" -I"$jsc/doors" \
        "$jsc/jit/JITOperationsArithmetic.c" "$jsc/runtime/JSBigInt.c" "$jsc/bytecode/Profiles.c" \
        "$src/tests/jsc/jit_operations_arithmetic.c" -lm -o "$binary"
    "$LOKMA/tools/limited" run "$binary"
done
