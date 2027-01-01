#!/bin/sh
set -eu
. "$LOKMA/tools/env.sh"
here=$(cd "$(dirname "$0")" && pwd)
tree=${1:-$here/../..}
out=${2:-$(mktemp -d "$TMPDIR/bindings.XXXXXX")}
mkdir -p "$out"
flags="-std=gnu17 -D_GNU_SOURCE -funsigned-char -DLOKMA_WASM -w -O0 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all ${BINDINGS_FLAGS:-}"
"$LOKMA/tools/limited" free nice clang $flags -I"$tree" "$here/bindings_test.c" "$tree/engine/libregexp.c" "$tree/engine/libunicode.c" "$tree/engine/dtoa.c" -o "$out/bindings_test" -lm -lpthread
ASAN_OPTIONS=symbolize=${BINDINGS_SYMBOLS:-0} "$LOKMA/tools/limited" run "$out/bindings_test"
