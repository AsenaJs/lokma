#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
borders=${BORDERS:-$root/jsc/borders}
out=$LOKMA/.cache/tmp/b3-phases${TAG:-}
mkdir -p "$out"
test=$1
shift
export root borders out
export SANITIZE="${SANITIZE--fsanitize=address,undefined -fno-sanitize-recover=undefined}"
cd "$root"
files=$(echo "tests/jsc/b3/$test.c" ${EXTRA:-} tests/jsc/B3Reader.c tests/jsc/air/standins.c jsc/b3/*.c jsc/b3/air/*.c jsc/wtf/*.c jsc/wtf/graph/*.c)
echo "$files" | tr ' ' '\n' | "$LOKMA/tools/limited" free xargs -P 3 -n 1 sh -c '
  o=$out/$(echo "$1" | tr / _).o
  if [ -e "$o" ] && [ "$o" -nt "$1" ] && [ -z "$(find jsc/b3 tests/jsc "$borders" -maxdepth 2 -name "*.h" -newer "$o" -print -quit)" ]; then exit 0; fi
  case $1 in tests/jsc/B3Reader.c) SANITIZE=-O2 ;; esac
  nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -g ${OPTIMIZE:--O1} -Wall -Wextra $SANITIZE -I"$borders" -Ijsc/b3 -Ijsc/b3/air -c "$1" -o "$o" || exit 255' sh
"$LOKMA/tools/limited" free nice clang $SANITIZE $(for file in $files; do echo "$out/$(echo "$file" | tr / _).o"; done) -lm -o "$out/$test.bin" ${LINK:-}
[ -z "${ONLY_BUILD:-}" ] || exit 0
LIMIT_MEMORY=${LIMIT_MEMORY:-3G} exec "$LOKMA/tools/limited" run "$out/$test.bin" "$@"
