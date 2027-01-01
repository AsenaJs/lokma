set -eu
src=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d "$TMPDIR/marks-check.XXXXXXXX")
ulimit -c 0
build_fixture() {
    "$LOKMA/tools/limited" free clang -std=c23 -D_GNU_SOURCE -DASSERT_ENABLED=1 -O1 -g1 -Wall -Wextra -Werror \
        -fsanitize=address,undefined -fno-sanitize-recover=all -I"$src/jsc/borders" -I"$src/jsc/heap" -I"$src/jsc/bytecode" \
        "$@" "$src"/jsc/heap/[A-Z]*.c "$src"/jsc/runtime/HelperThreadPool.c "$src"/jsc/wtf/{Arena,Lock,BitVector,Vector,ConcurrentPtrHashSet}.c -lm -pthread -o "$out/test"
}
build_fixture "$src/tests/jsc/marks_check.c"
"$LOKMA/tools/limited" run "$out/test" "$out/marks"
grep -Fx $'TestCell\t24\t*\tnamed\t1' "$out/marks"
grep -Fx $'TestCell\t32\tTestCell\tnobody\t2' "$out/marks"
grep -Fx $'TestCell\t40\tTestCell\tsomebody\t1' "$out/marks"
grep -Fx $'TestCell\t48>0\tTestCell\tnobody\t1' "$out/marks"
grep -Fx $'TestCell\t8192\tTestCell\tnobody\t1' "$out/marks"
grep -Fx $'TestCell\t8200\t*\tnamed\t1' "$out/marks"
verdict=$("$LOKMA/tools/limited" run bun "$src/tests/jsc/edges.js")
test "$verdict" = "right: 63 kinds of edges"
