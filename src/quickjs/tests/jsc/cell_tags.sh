set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/cell_tags.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
for mode in legacy core; do
    flags=
    if [ "$mode" = core ]; then flags=-DLOKMA_CORE=1; fi
    limited free clang -std=gnu23 -DLOKMA_JSVALUE64 -DLOKMA_CHECKS_KINDS $flags -Iengine -Ijsc/borders \
        -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all tests/jsc/cell_tags.c -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    cell_tags $mode"
done
