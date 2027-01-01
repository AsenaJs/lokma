#!/bin/sh
set -eu
src=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d "$TMPDIR/bound_and_coroutine.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
"$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
    -funsigned-char -O1 -g1 -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$src/jsc/borders" -I"$src" -isystem "$src/engine" -I"$src/jsc/runtime" -I"$src/jsc/heap" \
    -I"$src/jsc/bytecode" -I"$src/jsc/interpreter" -I"$src/jsc/llint" -I"$src/jsc" \
    -I"$src/jsc/jit" -I"$src/jsc/assembler" -I"$src/jsc/dfg" -I"$src/jsc/wtf/graph" \
    -I"$src/jsc/ftl" -I"$src/jsc/b3" -I"$src/jsc/b3/air" \
    "$src/jsc/runtime/JSBoundFunction.c" "$src/jsc/runtime/JSGenerator.c" "$src/jsc/runtime/JSCoroutine.c" \
    "$src/tests/jsc/runtime/bound_and_coroutine.c" -lm -o "$out/test"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$LOKMA/tools/limited" run "$out/test"
