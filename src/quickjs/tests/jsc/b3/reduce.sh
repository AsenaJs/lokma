set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
out=$(mktemp -d "$TMPDIR/b3-reduce.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
unit=reduce
if [ "${1:-}" = reduce_rest ]; then
    unit=reduce_rest
    shift
fi
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" "$here/$unit.c" "$b3/B3FixSSA.c" "$b3/B3BreakCriticalEdges.c" "$here/B3Random.c" "$here/B3Interpreter.c" "$here/standin_fmod.c" "$here/../B3Reader.c" \
    "$root/jsc/runtime/OptionsDefaults.c" "$b3/B3ReduceStrength.c" "$b3/B3ReduceInteger.c" "$b3/B3ReduceSupport.c" \
    "$b3/B3ReduceConvert.c" "$b3/B3ReduceCompare.c" "$b3/B3ReduceMemory.c" "$b3/B3BulkMemoryValue.c" \
    "$b3/B3BasicBlock.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ConstValue.c" \
    "$b3/B3Effects.c" "$b3/B3InsertionSet.c" "$b3/B3ValueKey.c" "$b3/B3Validate.c" "$b3/B3Dump.c" \
    "$b3/B3PhaseScope.c" "$b3/B3EliminateDeadCode.c" "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/HashMap.c" "$wtf/BitVector.c" \
    "$wtf/graph/KeyMap.c" "$wtf/graph/Dominators.c" "$wtf/graph/GraphOrdering.c" -lm -o "$out/test"
if [ "$unit" = reduce_rest ]; then
    for mode in hand random others; do
        "$LOKMA/tools/limited" run "$out/test" "$mode"
    done
elif [ "$#" -gt 0 ]; then
    "$LOKMA/tools/limited" run "$out/test" "$@"
else
    for mode in blocks ranges division shapes random; do
        "$LOKMA/tools/limited" run "$out/test" "$mode"
    done
fi
