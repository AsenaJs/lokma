#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
yarr=$src/jsc/yarr
wtf=("$src"/jsc/wtf/{Arena,Vector,HashMap,BitVector,Lock}.c)
flags=(-std=gnu11 -D_GNU_SOURCE -I"$src/jsc/borders" -lm -lpthread)
limited run sh "$yarr/tables.sh" "$work/YarrTables.c"
cmp "$work/YarrTables.c" "$yarr/YarrTables.c"
limited nice clang -O2 "$here/tables.c" "$yarr"/Yarr{CharacterClass,Tables}.c "${wtf[@]}" "${flags[@]}" -o "$work/tables"
limited run "$work/tables"
limited nice clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all "$here/stress.c" "$yarr"/Yarr{Parser,Pattern,CharacterClass,Tables}.c "${wtf[@]}" "${flags[@]}" -o "$work/stress"
ASAN_OPTIONS=detect_stack_use_after_return=0 LIMIT_MEMORY=4G limited run "$work/stress" 20000
limited nice clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -DSLACK=400 "$here/matchstress.c" "$yarr"/Yarr{Parser,Pattern,CharacterClass,Tables,Interpreter,InterpreterLatin1,InterpreterUTF16}.c "${wtf[@]}" "${flags[@]}" -o "$work/matchstress"
ASAN_OPTIONS=detect_stack_use_after_return=0 LIMIT_MEMORY=4G LIMIT_SECONDS=60 limited run "$work/matchstress"
