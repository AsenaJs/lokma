set -eu
ulimit -c 0
src=$(cd "$(dirname "$0")/../.." && pwd)
binary=$(mktemp "$TMPDIR/scratch-gpr.XXXXXX")
trap 'rm -f "$binary"' EXIT
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -Wall -Wextra -Werror $flags -I "$src/jsc/borders" -I "$src/jsc/jit" \
        "$src/jsc/jit/SelectScratchGPR.c" "$src/tests/jsc/select_scratch_gpr.c" -o "$binary"
    "$LOKMA/tools/limited" run "$binary"
done
