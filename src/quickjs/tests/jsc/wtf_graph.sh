#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../..
: "${LOKMA:?source tools/env.sh first}"
borders=${BORDERS:-$(cd "$(dirname "$0")/../.." && pwd)/jsc/borders}
wtf=${WTF_SOURCES:-$src/jsc/wtf}
graph=${GRAPH_SOURCES:-$src/jsc/wtf/graph}
[ -f "$wtf/Arena.c" ] || wtf=$(cd "$(dirname "$0")/../.." && pwd)/jsc/wtf
out=$TMPDIR/jsc-wtf-graph.$$
mkdir -p "$out"
trap 'rm -f "$out"/address "$out"/other "$out"/plain "$out"/address.log "$out"/other.log; rmdir "$out"' EXIT
one() {
  kind=$1
  shift
  "$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -Wall -Wextra -Werror "$@" -I "$borders" -I "$here" \
    "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/BitVector.c" "$wtf/HashMap.c" "$graph"/*.c \
    "$here/wtf_graph.c" "$here/wtf_graph_liveness.c" "$here/wtf_graph_rest.c" -o "$out/$kind" &&
    "$LOKMA/tools/limited" run "$out/$kind"
}
sanitizers="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all"
one address $sanitizers > "$out/address.log" 2>&1 &
first=$!
one other $sanitizers -DLOKMA_MAX_NODES_FOR_SEMI_NCA=0 -DLOKMA_LIVENESS_DENSE_MATRIX_BIT_BUDGET=0 > "$out/other.log" 2>&1 &
second=$!
failed=0
wait "$first" || failed=1
wait "$second" || failed=1
echo "== Semi-NCA, dense liveness"
cat "$out/address.log"
echo "== Lengauer and Tarjan, sparse liveness"
cat "$out/other.log"
[ "$failed" = 0 ] || exit 1
[ "${1:-}" = quick ] && exit 0
echo "== numbers"
one plain -O2 > "$out/address.log"
"$LOKMA/tools/limited" run "$out/plain" measure
