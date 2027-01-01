set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
graph=${GRAPH_SOURCES:-$wtf/graph}
out=$(mktemp -d "$TMPDIR/b3-integer.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
set --
if [ -n "${GRAPH_SOURCES:-}" ] || [ -f "$graph/Dominators.c" ]; then
    set -- -DCHECK_DOMINANCE "$graph/Dominators.c" "$graph/GraphOrdering.c" "$b3/B3ValueKey.c" "$b3/B3Validate.c" "$b3/B3Dump.c"
fi
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" "$here/reduce_integer.c" "$here/B3Interpreter.c" "$b3/B3ReduceInteger.c" "$b3/B3ReduceSupport.c" \
    "$b3/B3BasicBlock.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ConstValue.c" \
    "$b3/B3Effects.c" "$b3/B3InsertionSet.c" "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/HashMap.c" "$wtf/BitVector.c" \
    "$wtf/graph/KeyMap.c" "$@" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
