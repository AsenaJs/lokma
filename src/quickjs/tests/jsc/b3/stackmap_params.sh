set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
air=${AIR_SOURCES:-$b3/air}
jit=${JIT_SOURCES:-$root/jsc/jit}
out=$(mktemp -d "$TMPDIR/b3-stackmap.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
set --
if [ -f "$air/AirCode.c" ]; then
    set -- -DCHECK_FALLTHROUGH "$air/AirCode.c"
fi
if [ -f "$jit/RegisterSet.c" ]; then
    set -- "$@" -DCHECK_REGISTERS "$jit/RegisterSet.c"
fi
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" -I"$b3/air" -I"$root/jsc/jit" "$here/stackmap_params.c" "$b3/B3StackmapGenerationParams.c" \
    "$b3/B3Procedure.c" "$b3/B3Value.c" "$b3/B3Effects.c" "$wtf/Arena.c" "$wtf/Vector.c" "$@" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
