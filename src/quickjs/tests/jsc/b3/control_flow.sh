set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
out=$(mktemp -d "$TMPDIR/b3-control.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" "$here/control_flow.c" "$here/B3Interpreter.c" "$here/B3Random.c" "$here/../B3Reader.c" \
    "$b3/B3FixSSA.c" "$b3/B3EnsureLoopPreHeaders.c" "$b3/B3FoldPathConstants.c" "$b3/B3DuplicateTails.c" \
    "$b3/B3BreakCriticalEdges.c" "$b3/B3EliminateDeadCode.c" "$b3/B3PhaseScope.c" "$b3/B3ValueKey.c" "$b3/B3Validate.c" "$b3/B3Dump.c" \
    "$b3/B3BasicBlock.c" "$b3/B3Procedure.c" "$b3/B3UseCounts.c" "$b3/B3Value.c" "$b3/B3ConstValue.c" "$b3/B3Effects.c" "$b3/B3InsertionSet.c" \
    "$root/jsc/runtime/OptionsDefaults.c" "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/HashMap.c" "$wtf/BitVector.c" "$wtf"/graph/*.c -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test" "$@"
