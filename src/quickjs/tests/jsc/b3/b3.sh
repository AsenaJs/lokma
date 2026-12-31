#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
borders=${BORDERS:-$root/jsc/borders}
wtf=${WTF:-$root/jsc/wtf}
out=$LOKMA/.cache/tmp/b3-tests${TAG:-}
mkdir -p "$out"
test=$1
shift
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -g -O1 -Wall -Wextra ${SANITIZE--fsanitize=address,undefined -fno-sanitize-recover=undefined} -I"$borders" -include "$root/jsc/dfg/DFGGate.h" \
  "$here/$test.c" "$here/standin_2G0.c" "$root/tests/jsc/B3Reader.c" $(ls "$root"/jsc/b3/*.c | grep -vE 'Special|GenerationParams|ValueRep') "$wtf"/*.c -lm -o "$out/$test"
LIMIT_MEMORY=${LIMIT_MEMORY:-3G} exec "$LOKMA/tools/limited" run "$out/$test" "$@"
