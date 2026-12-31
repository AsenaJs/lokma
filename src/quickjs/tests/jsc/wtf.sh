#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../..
: "${LOKMA:?source tools/env.sh first}"
borders=${BORDERS:-$(cd "$(dirname "$0")/../.." && pwd)/jsc/borders}
out=$TMPDIR/jsc-wtf.$$
mkdir -p "$out"
trap 'rm -f "$out"/address "$out"/thread "$out"/plain "$out"/address.log "$out"/thread.log; rmdir "$out"' EXIT
printf '#include "%s"\n' "$src"/jsc/wtf/*.c |
  "$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -Wall -Wextra -Werror -I "$borders" -x c -fsyntax-only -
one() {
  kind=$1
  shift
  "$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -Dcalloc=wtfTestCalloc -Wall -Wextra -Werror "$@" -I "$borders" \
    "$src"/jsc/wtf/*.c "$here/wtf.c" -lpthread -o "$out/$kind" &&
    "$LOKMA/tools/limited" run "$out/$kind"
}
one address -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all > "$out/address.log" 2>&1 &
first=$!
TSAN_OPTIONS="${TSAN_OPTIONS:+$TSAN_OPTIONS:}halt_on_error=1:exitcode=66" one thread -O1 -g -fsanitize=thread > "$out/thread.log" 2>&1 &
second=$!
failed=0
wait "$first" || failed=1
wait "$second" || failed=1
for kind in address thread; do
  echo "== $kind"
  cat "$out/$kind.log"
done
[ "$failed" = 0 ] || exit 1
echo "== plain"
one plain -O2
"$LOKMA/tools/limited" run "$out/plain" measure
