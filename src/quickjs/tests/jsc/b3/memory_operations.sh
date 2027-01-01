set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
out=$(mktemp -d "$TMPDIR/b3-memory.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" "$here/memory_operations.c" "$here/B3Interpreter.c" "$root/jsc/jit/JITOperationsMemory.c" \
    "$b3/B3BasicBlock.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ConstValue.c" \
    "$b3/B3Effects.c" "$b3/B3InsertionSet.c" "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/HashMap.c" "$wtf/BitVector.c" \
    "$wtf/graph/KeyMap.c" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
