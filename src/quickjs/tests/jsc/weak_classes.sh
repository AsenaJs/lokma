set -euo pipefail
src=$(cd "$(dirname "$0")/../.." && pwd)
jsc=$src/jsc
out=$(mktemp -d "$TMPDIR/weak-classes.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
includes=(-I"$src/engine" -I"$jsc/borders")
for dir in "$jsc"/*/; do
    includes+=(-I"$dir")
done
sources=(
    "$src/tests/jsc/weak_classes.c"
    "$jsc/runtime/JSWeakMap.c"
    "$jsc/runtime/JSWeakObjectRef.c"
    "$jsc/runtime/JSFinalizationRegistry.c"
    "$jsc/runtime/WeakClassesDoors.c"
    "$jsc/runtime/JSObjectVisit.c"
    "$jsc/runtime/JSCell.c"
    "$jsc/runtime/ClassTable.c"
    "$jsc/runtime/Structure.c"
    "$jsc/runtime/StructureID.c"
    "$jsc/runtime/StructureSpaces.c"
    "$jsc/runtime/PropertyTable.c"
    "$jsc/runtime/VMAccessors.c"
    "$jsc/runtime/HelperThreadPool.c"
    "$jsc/runtime/OptionsDefaults.c"
    "$jsc/heap/"*.c
    "$jsc/wtf/ConcurrentPtrHashSet.c"
    "$jsc/wtf/Lock.c"
    "$jsc/wtf/Arena.c"
)
for sanitizer in address,undefined thread; do
    "$LOKMA/tools/limited" free nice clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
        -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function -pthread -g -O1 -ffunction-sections -fdata-sections -Wl,--gc-sections,-z,start-stop-gc \
        -fsanitize="$sanitizer" -fno-sanitize-recover=all "${includes[@]}" "${sources[@]}" -lm -o "$out/test"
    "$LOKMA/tools/limited" run "$out/test"
done
