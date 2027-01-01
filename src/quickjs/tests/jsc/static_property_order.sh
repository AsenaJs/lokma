set -euo pipefail
src=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d "$TMPDIR/static-property-order.XXXXXXXX")
includes=(-I"$src/engine" -I"$src/jsc/borders")
for dir in "$src"/jsc/*/; do
    includes+=(-I"$dir")
done
"$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -DLOKMA_CORE -DLOKMA_JSVALUE64 -Wall -Wextra -Werror \
    -Wno-unused-parameter -Wno-unused-function -ffunction-sections -fdata-sections -Wl,--gc-sections,-z,start-stop-gc \
    -fsanitize=address,undefined -fno-sanitize-recover=all "${includes[@]}" \
    "$src/tests/jsc/static_property_order.c" "$src/jsc/wtf/Lock.c" -pthread -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
