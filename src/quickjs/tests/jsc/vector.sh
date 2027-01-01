#!/bin/sh
set -eu
ulimit -c 0
src=$(cd "$(dirname "$0")/../.." && pwd)
binary=$(mktemp "$TMPDIR/vector.XXXXXX")
trap 'rm -f "$binary"' EXIT
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=c23 -Wall -Wextra -Werror $flags -I "$src/jsc/borders" \
        "$src/jsc/wtf/Vector.c" "$src/tests/jsc/vector.c" -o "$binary"
    "$LOKMA/tools/limited" run "$binary"
done
