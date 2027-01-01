set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
jsc=$root/jsc
b3=$jsc/b3
wtf=$jsc/wtf
lower=${LOWERING_SOURCES:-$b3}
assembler=${ASSEMBLER_SOURCES:-$jsc/assembler}
graph=${GRAPH_SOURCES:-$wtf/graph}
out=$(mktemp -d "$TMPDIR/b3-macros.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
set --
if [ -n "${GRAPH_SOURCES:-}" ] || [ -f "$graph/Dominators.c" ]; then
    set -- -DLOKMA_JIT_TESTS "$graph/Dominators.c" "$graph/GraphOrdering.c" "$b3/B3Validate.c" "$b3/B3Dump.c"
fi
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -O1 -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$jsc/borders" -I"$jsc/heap" -I"$b3" -I"$jsc/assembler" -I"$jsc/jit" -I"$assembler" -I"$lower" \
    "$here/lower_macros.c" "$here/B3Interpreter.c" "$lower/B3Lowering.c" "$b3/B3BasicBlock.c" "$b3/B3BreakCriticalEdges.c" "$b3/B3ConstValue.c" \
    "$b3/B3Effects.c" "$b3/B3LowerMacros.c" "$b3/B3LowerMacrosGenerators.c" "$b3/B3LowerMacrosAfterOptimizations.c" "$b3/B3BulkMemoryValue.c" \
    "$b3/B3InsertionSet.c" "$b3/B3PhaseScope.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ValueKey.c" "$jsc/runtime/OptionsDefaults.c" \
    "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/BitVector.c" "$wtf/HashMap.c" "$wtf/graph/KeyMap.c" "$assembler/AbstractMacroAssembler.c" \
    "$assembler/MacroAssemblerX86_64.c" "$assembler/X86Assembler.c" "${LINK_BUFFER:-$jsc/assembler/LinkBuffer.c}" \
    "${STACKMAP_PARAMS:-$b3/B3StackmapGenerationParams.c}" "${REGISTER_SET:-$jsc/jit/RegisterSet.c}" "$jsc/heap/MarkedBlock.c" \
    "${MEMORY_OPERATIONS:-$jsc/jit/JITOperationsCalls.c}" "$@" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
