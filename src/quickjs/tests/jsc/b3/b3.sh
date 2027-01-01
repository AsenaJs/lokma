#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
borders=${BORDERS:-$root/jsc/borders}
wtf=${WTF:-$root/jsc/wtf}
out=${OUT:-$LOKMA/.cache/tmp}/b3-tests${TAG:-}
mkdir -p "$out"
b3=$root/jsc/b3
test=$1
shift
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -g -O1 -Wall -Wextra ${SANITIZE--fsanitize=address,undefined -fno-sanitize-recover=undefined} -I"$borders" \
  "$here/$test.c" "$b3/B3BulkMemoryValue.c" "$here/B3Interpreter.c" "$here/standin_2G0.c" "$root/tests/jsc/B3Reader.c" \
  "$b3/B3BasicBlock.c" "$b3/B3ConstValue.c" "$b3/B3Dump.c" "$b3/B3EliminateDeadCode.c" "$b3/B3Effects.c" "$b3/B3InsertionSet.c" "$b3/B3PhaseScope.c" \
  "$b3/B3ReduceConvert.c" "$b3/B3ReduceCompare.c" "$b3/B3ReduceMemory.c" "$here/standin_fmod.c" \
  "$b3/B3Procedure.c" "$b3/B3ReduceSupport.c" "$b3/B3UseCounts.c" "$b3/B3Validate.c" "$b3/B3Value.c" "$b3/B3ValueKey.c" \
  "$wtf/Arena.c" "$wtf/BitVector.c" "$wtf/HashMap.c" "$wtf/Vector.c" "$wtf/graph/KeyMap.c" -lm -o "$out/$test"
LIMIT_MEMORY=${LIMIT_MEMORY:-3G} exec "$LOKMA/tools/limited" run "$out/$test" "$@"
