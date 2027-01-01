set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
jsc=$root/jsc
b3=$jsc/b3
wtf=$jsc/wtf
assembler=${ASSEMBLER_SOURCES:-$jsc/assembler}
graph=$wtf/graph
out=$(mktemp -d "$TMPDIR/b3-macros.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -O1 -g -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$jsc/borders" -I"$b3" -I"$jsc/assembler" -I"$jsc/jit" -I"$assembler" \
    "$here/lower_macros.c" "$here/B3Interpreter.c" "$b3/B3Lowering.c" "$b3/B3BasicBlock.c" "$b3/B3BreakCriticalEdges.c" "$b3/B3ConstValue.c" \
    "$b3/B3Effects.c" "$b3/B3LowerMacros.c" "$b3/B3LowerMacrosGenerators.c" "$b3/B3LowerMacrosAfterOptimizations.c" "$b3/B3BulkMemoryValue.c" \
    "$b3/B3InsertionSet.c" "$b3/B3PhaseScope.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ValueKey.c" "$jsc/runtime/OptionsDefaults.c" \
    "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/BitVector.c" "$wtf/HashMap.c" "$wtf/graph/KeyMap.c" "$assembler/AbstractMacroAssembler.c" \
    "$assembler/MacroAssemblerX86_64.c" "$assembler/X86Assembler.c" "${LINK_BUFFER:-$jsc/assembler/LinkBuffer.c}" \
    "${STACKMAP_PARAMS:-$b3/B3StackmapGenerationParams.c}" "${REGISTER_SET:-$jsc/jit/RegisterSet.c}" \
    "$jsc/jit/JITOperationsMemory.c" -DLOKMA_JIT_TESTS "$graph/Dominators.c" "$graph/GraphOrdering.c" "$b3/B3Validate.c" "$b3/B3Dump.c" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
