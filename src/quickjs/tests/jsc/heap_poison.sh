set -euo pipefail
unset PLANT MARKS POISON
src=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d "$TMPDIR/heap-poison.XXXXXXXX")
ulimit -c 0
build_fixture() {
    "$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -DASSERT_ENABLED=1 -O1 -g1 -Wall -Wextra -Werror \
        -fsanitize=address,undefined -fno-sanitize-recover=all -I"$src/jsc/borders" -I"$src/jsc/heap" -I"$src/jsc/bytecode" \
        "$@" "$src"/jsc/heap/[A-Z]*.c "$src"/jsc/runtime/HelperThreadPool.c "$src"/jsc/wtf/{Arena,Lock,BitVector,Vector,ConcurrentPtrHashSet}.c -lm -pthread -o "$out/test"
}
build_fixture -DHEAP_POISON "$src/tests/jsc/heap_poison.c"
for seed in 0 1 2 3; do
    POISON=$seed MARKS="$out/marks-$seed" "$LOKMA/tools/limited" run "$out/test" > "$out/order-$seed"
done
POISON=3 "$LOKMA/tools/limited" run "$out/test" | cmp "$out/order-3" -
grep -Fx $'TestCell\t24\t*\tnamed\t1' "$out/marks-1"
ASAN_OPTIONS=allow_user_poisoning=0 POISON=0 "$LOKMA/tools/limited" run "$out/test" > /dev/null
if ASAN_OPTIONS=allow_user_poisoning=0:symbolize=0 POISON=1 "$LOKMA/tools/limited" run "$out/test" > "$out/disabled" 2>&1; then
    exit 1
fi
grep -F 'POISON: AddressSanitizer user poisoning is disabled' "$out/disabled"
if ASAN_OPTIONS=symbolize=0 POISON=1 PLANT=1 "$LOKMA/tools/limited" run "$out/test" > "$out/planted" 2>&1; then
    exit 1
fi
grep -F 'of a dead TestCell' "$out/planted"
grep -F 'ERROR: AddressSanitizer: use-after-poison' "$out/planted"
