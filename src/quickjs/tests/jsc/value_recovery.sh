set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
jsc=$src/jsc
binary=$(mktemp "$TMPDIR/value-recovery.XXXXXX")
trap 'rm -f "$binary"' EXIT
set --
if [ -f "$jsc/jit/CallFrameShuffler.c" ]; then
    set -- -DTEST_FRAME_RECOVERY "$jsc/jit/CallFrameShuffler.c" "$jsc/jit/RegisterSet.c" "$jsc/wtf/Arena.c"
fi
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -Wall -Wextra -Werror $flags -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I"$jsc/borders" -I"$jsc/bytecode" -I"$jsc/jit" "$src/tests/jsc/value_recovery.c" "$@" -o "$binary"
    "$LOKMA/tools/limited" run "$binary"
done
