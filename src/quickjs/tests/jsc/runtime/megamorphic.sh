set -eu
ulimit -c 0
src=$(cd "$(dirname "$0")/../../.." && pwd)
binary=$(mktemp "$TMPDIR/megamorphic.XXXXXX")
trap 'rm -f "$binary"' EXIT
"$LOKMA/tools/limited" free clang -std=gnu23 -DLOKMA_CORE=1 -D_GNU_SOURCE -DLOKMA_JSC_ASSERTS=1 \
    -Wall -Wextra -Wno-missing-field-initializers -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$src/jsc/borders" -I "$src/jsc/runtime" "$src/jsc/runtime/MegamorphicCache.c" \
    "$src/tests/jsc/runtime/megamorphic.c" -o "$binary"
for seed in ${1:-1 2 3 4}; do
    "$LOKMA/tools/limited" run "$binary" "$seed" "${2:-600000}"
done
