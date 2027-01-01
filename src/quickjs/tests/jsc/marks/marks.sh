#!/bin/sh
set -eu
: "${LOKMA:?source tools/env.sh first}"
here=$(cd "$(dirname "$0")" && pwd)
sources=$here/../../..
out=${MARKS_OUT:-${OUT:+$OUT/marks}}
out=${out:-${TMPDIR:-$LOKMA/.cache/tmp}/marks}
mkdir -p "$out/parser"
rm -f "$out/check" "$out/check-asan"
cp "$sources/engine/quickjs.c" "$out/quickjs.c"
awk '/^static JSValue js_create_function\(/ { print "static void Marks_beside(JSContext *ctx, JSFunctionDef *fd);" } { print } /^    if \(resolve_variables\(ctx, fd\)\)/ { inside = 1 } inside && /goto fail;/ { inside = 0; print "    Marks_beside(ctx, fd);" }' "$sources/engine/parser/code.c" > "$out/parser/code.c"
grep -q 'Marks_beside(ctx, fd);' "$out/parser/code.c"
"$LOKMA/tools/limited" free clang -w -DLOKMA_REGISTERS -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -o "$out/check-asan" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DCHECK_ENGINE="\"$out/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/check.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p1=$!
"$LOKMA/tools/limited" free clang -w -DLOKMA_REGISTERS -O2 -o "$out/check" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DCHECK_ENGINE="\"$out/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/check.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p2=$!
status=0
wait "$p1" || status=1
wait "$p2" || status=1
[ "$status" = 0 ]
"$LOKMA/tools/limited" run "$out/check-asan" cases "$here/cases.txt"
python3 - "$out/long-case.txt" <<'PY'
import pathlib, sys
n = 1500
src = "function f(a) { " + "a(); " * n + "}"
want = "enter1 " + " ".join(["call0"] * n)
pathlib.Path(sys.argv[1]).write_text(f"{src} => {want}\n")
PY
"$LOKMA/tools/limited" run "$out/check-asan" cases "$out/long-case.txt"
cat > "$out/valid.js" <<'EOF'
function f(a, b) {
  for (let i = 0; i < a; i++) {
    if (i) continue;
    a(b ? i : 0);
  }
  switch (a) {
    case 1: a(1); break;
    default: a(2);
  }
  try {
    return `${a()}`;
  } catch (e) {
    return e;
  } finally {
    a();
  }
}
function g(h) {
  return;
  h(1);
}
EOF
printf '%s\n' "$out/valid.js" > "$out/valid.list"
"$LOKMA/tools/limited" run "$out/check-asan" nest < "$out/valid.list"
printf 'var = ;\n' > "$out/invalid.js"
printf '%s\n' "$out/invalid.js" > "$out/invalid.list"
if "$LOKMA/tools/limited" run "$out/check-asan" nest < "$out/invalid.list" > /dev/null 2>&1; then
  echo "error: nest accepted an unparseable file" >&2
  exit 1
fi
if [ $# -gt 0 ]; then
  if [ "$1" = "--allow-refused" ]; then
    shift
    "$LOKMA/tools/limited" run "$out/check" nest --allow-refused < "$1"
  else
    "$LOKMA/tools/limited" run "$out/check" nest < "$1"
  fi
fi
