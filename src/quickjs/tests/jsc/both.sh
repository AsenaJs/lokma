#!/bin/sh
set -u
usage='usage: tests/jsc/both.sh [comments|forms|headers|files|units]... [--only <part of a name>] [--share 1/2]

Without words all five. JOBS=4 is how many run beside each other, the longest first. --share 1/2 and --share 2/2 are the two halves, for two machines. OUT= holds the output of each, <name>.log.

comments  no code comment in jsc/ and tests/jsc/ (comments.py)
forms     the engine of today, with and without the compilers and plans, and with the marks of the parser;
          no more places outside of the doors than places.tsv allows
headers   each border alone, and the numbers of the layouts, x64 and arm64
files     each file of jsc/ with the flags that a build gives it, x64 and arm64; which dumps a program would miss
units     every unit of a part (units.tsv), at the end a list of what failed'
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
: "${LOKMA:?source tools/env.sh first}"
borders=$top/jsc/borders
export BORDERS="$borders" LOKMA_BORDERS="$borders" LOKMA top borders here
only=
share=1/1
what=
while [ $# -gt 0 ]; do
  case $1 in
    comments | forms | headers | files | units) what="$what $1" ;;
    --only) only=$2; shift ;;
    --share) share=$2; shift ;;
    *) echo "$usage" >&2; exit 2 ;;
  esac
  shift
done
what=${what:-comments forms headers files units}
OUT=${OUT:-$TMPDIR/jsc-both}
export OUT
rm -rf "$OUT/done"
mkdir -p "$OUT/done"
limited=$LOKMA/tools/limited
export limited

cat > "$OUT/one.sh" <<'END'
name=$1
seconds=$2
command=$3
begin=$(date +%s)
if (cd "$top" && eval "$command") > "$OUT/$name.log" 2>&1; then said=ok; else said=FAIL; fi
echo "$said $name $(($(date +%s) - begin)) s" > "$OUT/done/$name"
[ "$said" = ok ] && printf 'ok    %s, %s s\n' "$name" "$(($(date +%s) - begin))" || printf 'FAIL  %s: %s\n' "$name" "$(grep -m1 -iE 'error|FAIL|stand-in|cannot|No such' "$OUT/$name.log" | cut -c1-200)"
END

list=$OUT/list
: > "$list"
add() {
  case $1 in
    *"$only"*) printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$list" ;;
  esac
}

engine="nice \"\$limited\" free clang -std=gnu17 -D_GNU_SOURCE -funsigned-char -w -fsyntax-only -I. engine/quickjs.c"
arm="--target=aarch64-unknown-linux-gnu -ffreestanding"
for part in $what; do
  case $part in
    comments) add comments 5 'python3 -I tests/jsc/comments.py' ;;
    forms)
      add form-today 60 "$engine -DLOKMA_WASM"
      add form-compilers 60 "$engine -DLOKMA_WASM -DLOKMA_JIT -DT2_IS_ON=1 -DJ2_IS_ON=1 -DLOKMA_PLANS -DP_IS_ON=1"
      add form-marks 60 "$engine -DLOKMA_WASM -DLOKMA_REGISTERS"
      ! grep -q LOKMA_JSVALUE64 "$top/engine/quickjs.h" || add form-values64 60 "$engine -I\"\$borders\" -DLOKMA_REGISTERS -DLOKMA_JSVALUE64"
      add form-places 60 'sh tests/jsc/places.sh'
      ;;
    headers)
      for header in "$borders"/*.h; do
        name=$(basename "$header" .h)
        add "header-$name" 20 "for more in '' '$arm'; do printf '#include \"$name.h\"\\n' | \"\$limited\" free clang \$more -std=c23 -I\"\$borders\" -Wall -Wextra -Werror -fsyntax-only -x c - || exit 1; done"
      done
      for check in layout_check check_block1; do
        add "header-$check" 20 "for more in '' '$arm'; do \"\$limited\" free clang \$more -std=c23 -I\"\$borders\" -fsyntax-only \"\$borders/$check.c\" || exit 1; done"
      done
      add header-probe_abstract_heaps 20 '"$limited" free clang -std=c23 -I"$borders" "$borders/probe_abstract_heaps.c" -o "$OUT/probe" && "$limited" run "$OUT/probe"'
      add header-together 20 "for more in '' '$arm'; do for each in \"\$borders\"/*.h; do printf '#include \"%s\"\\n' \"\$(basename \"\$each\")\"; done | \"\$limited\" free clang \$more -std=c23 -I\"\$borders\" -Wall -Wextra -Werror -fsyntax-only -x c - || exit 1; done"
      ;;
    files)
      for processor in x64 arm64; do add "files-$processor" 300 "sh tests/jsc/files.sh $processor"; done
      ;;
    units)
      while IFS='	' read -r name seconds command; do
        [ "$name" = unit ] || [ -z "$name" ] || add "$name" "$seconds" "$command"
      done < "$here/units.tsv"
      ;;
  esac
done
sort -t '	' -k 2,2nr "$list" | awk -v at="${share%/*}" -v of="${share#*/}" 'NR % of == at % of' | tr '\t\n' '\0\0' | xargs -0 -r -n 3 -P "${JOBS:-4}" sh "$OUT/one.sh"
echo
failed=$(cat "$OUT/done"/* 2> /dev/null | grep -c '^FAIL') || true
echo "$(cat "$OUT/done"/* 2> /dev/null | grep -c '^ok') ok, $failed failed"
cat "$OUT/done"/* 2> /dev/null | sed -n 's/^FAIL \(.*\)/  \1/p' | while read -r name rest; do echo "  $name  $OUT/$name.log"; done
[ "$failed" = 0 ]
