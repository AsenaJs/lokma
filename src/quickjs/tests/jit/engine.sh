#!/bin/sh
set -eu
[ $# -ge 1 ] || {
  echo "usage: engine.sh <checkout of quickjs-ng with test262> [programs]   runs the engine's own tests, test262 and random programs (default 40000), without the JIT and with every function translated at its first call. They have to give the same" >&2
  exit 2
}
here=$(cd "$(dirname "$0")" && pwd)
upstream=$(cd "$1" && pwd)
programs=${2:-40000}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
within() {
  if command -v limited > /dev/null; then limited free "$@"; else "$@"; fi
}

threads=$(getconf _NPROCESSORS_ONLN 2> /dev/null || echo 4)
[ "$threads" -le 12 ] || threads=12
libraries="-lm -lpthread"
system=
case $(uname -s) in
  MINGW* | MSYS*)
    libraries=-Wl,-stack:16777216
    system="-DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601"
    ;;
esac

mkdir -p "$out/engine"
cp "$upstream"/*.[ch] "$out/engine/"
cp -r "$upstream/gen" "$out/engine/gen"
cp "$here"/../../engine/*.[ch] "$out/engine/"
for folder in "$here"/../../engine/*/; do
    cp -R "${folder%/}" "$out/engine/"
done
cp -r "$here/../../jit" "$out/jit"
cp -r "$here/../../jit2" "$out/jit2"
build() {
  name=$1
  shift
  within clang -O2 -w -std=gnu17 -D_GNU_SOURCE -funsigned-char -mno-implicit-float -DQUICKJS_NG_BUILD -DLOKMA_JIT $system \
    "-DJS_KEEPS_SHAPES=true" "-DJS_YOUNG_STEP=4096" -I"$out/engine" -o "$out/$name" "$@" \
    "$out/engine/quickjs.c" "$out/engine/quickjs-libc.c" "$out/engine/libregexp.c" "$out/engine/libunicode.c" "$out/engine/dtoa.c" $libraries
}
build test262.exe "$out/engine/run-test262.c" &
build shell.exe "$out/engine/qjs.c" "$out/engine/gen/repl.c" "$out/engine/gen/standalone.c" &
wait
for program in test262 shell; do
  [ -x "$out/$program.exe" ] || {
    echo "FAIL  $program was not built"
    exit 1
  }
done

status=0
compare() {
  if cmp -s "$out/$1.0" "$out/$1.${2:-1}"; then
    echo "ok    $1${2:+, with the second compiler}: $(tail -1 "$out/$1.${2:-1}")"
  else
    echo "FAIL  $1, without the JIT and with it${2:+ and the second compiler}:"
    diff "$out/$1.0" "$out/$1.${2:-1}" | head -20
    status=1
  fi
}

suite() {
  name=$1
  shift
  for jit in 0 1 2; do
    [ "$jit" -lt 2 ] && second=0 || second=2
    (cd "$upstream" && LOKMA_JIT=$((jit > 0)) LOKMA_INLINE=2 LOKMA_JIT2=$second within "$out/test262.exe" "$@") > "$out/$name.log" 2> "$out/$name.end" || :
    cat "$out/$name.log" "$out/$name.end" | grep -a '^test.*js:' | sort > "$out/$name.$jit" || :
    cat "$out/$name.log" "$out/$name.end" | grep -a -o 'Result: [0-9]*/[0-9]* errors' | tail -1 >> "$out/$name.$jit"
    grep -q '^Result' "$out/$name.$jit" || {
      tail -5 "$out/$name.log" "$out/$name.end"
      status=1
    }
  done
  compare "$name"
  compare "$name" 2
}

cat > "$out/before.js" << 'END'
globalThis.process = { argv: ["", "", ...scriptArgs.slice(-2)], env: {} };
END
random() {
  first=0
  : > "$out/random.$1"
  while [ "$first" -lt "$programs" ]; do
    lane=0
    while [ "$lane" -lt "$threads" ] && [ "$first" -lt "$programs" ]; do
      LOKMA_JIT=$2 within "$out/shell.exe" -I "$out/before.js" "$here/random.js" "$first" 250 > "$out/part.$lane" 2>&1 &
      first=$((first + 250))
      lane=$((lane + 1))
    done
    wait
    i=0
    while [ "$i" -lt "$lane" ]; do
      cat "$out/part.$i" >> "$out/random.$1"
      i=$((i + 1))
    done
  done
  echo "$(grep -c '^[0-9]* [0-9]' "$out/random.$1") programs" >> "$out/random.$1"
}

LOKMA_JIT=1 LOKMA_JIT_LOG="$out/translated" within "$out/shell.exe" -e 'let f = n => n + 1; f(1); f(2);'
[ -s "$out/translated" ] || {
  echo "FAIL  no function was translated, everything below would be the same and say nothing"
  exit 1
}
case $(uname -s) in
  Linux | Darwin)
    LOKMA_JIT=1 LOKMA_INLINE=2 LOKMA_JIT2=2 LOKMA_JIT2_LOG="$out/compiled" within "$out/shell.exe" -e 'const l = [1, 2, 3]; let s = 0; function f() { for (let i = 0; i < 3; i++) s += l[i]; } for (let i = 0; i < 99; i++) f();'
    grep -a -q '^code' "$out/compiled" || {
      echo "FAIL  the second compiler has compiled nothing, with it everything would be the same and say nothing"
      exit 1
    }
    ;;
esac
echo "ok    functions are translated: $(wc -l < "$out/translated" | tr -d ' ')"
suite own -c tests.conf
random 0 0
for calls in 1 2 7; do
  random 1 "$calls"
  echo "      LOKMA_JIT=$calls"
  compare random
done
suite test262 -m -c test262.conf -t "$threads" -a
exit $status
