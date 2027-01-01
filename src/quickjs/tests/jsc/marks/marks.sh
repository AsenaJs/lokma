#!/bin/sh
set -eu
: "${LOKMA:?source tools/env.sh first}"
here=$(cd "$(dirname "$0")" && pwd)
sources=$(cd "$here/../../.." && pwd)
out=${MARKS_OUT:-${OUT:+$OUT/marks}}
out=${out:-${TMPDIR:-$LOKMA/.cache/tmp}/marks}
mkdir -p "$out/parser"
out=$(cd "$out" && pwd)
rm -f "$out/check" "$out/check-asan" "$out/listing-default" "$out/listing-marks"
cp "$sources/engine/quickjs.c" "$out/quickjs.c"
awk '/^static JSValue js_create_function\(/ { print "static void Marks_beside(JSContext *ctx, JSFunctionDef *fd);" } { print } /^    if \(resolve_variables\(ctx, fd\)\)/ { inside = 1 } inside && /goto fail;/ { inside = 0; print "    Marks_beside(ctx, fd);" }' "$sources/engine/parser/code.c" > "$out/parser/code.c"
grep -q 'Marks_beside(ctx, fd);' "$out/parser/code.c"
"$LOKMA/tools/limited" free clang -w -DLOKMA_REGISTERS -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -o "$out/check-asan" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DCHECK_ENGINE="\"$out/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/check.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p1=$!
"$LOKMA/tools/limited" free clang -w -DLOKMA_REGISTERS -O2 -o "$out/check" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DCHECK_ENGINE="\"$out/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/check.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p2=$!
"$LOKMA/tools/limited" free clang -w -O2 -o "$out/listing-default" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DLISTING_ENGINE="\"$sources/engine/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/listing.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p3=$!
"$LOKMA/tools/limited" free clang -w -DLOKMA_REGISTERS -O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all -o "$out/listing-marks" -std=gnu17 -D_GNU_SOURCE -funsigned-char -DLISTING_ENGINE="\"$sources/engine/quickjs.c\"" -I"$sources" -I"$sources/engine" \
  "$here/listing.c" "$sources"/engine/libregexp.c "$sources"/engine/libunicode.c "$sources"/engine/dtoa.c -lm -lpthread &
p4=$!
status=0
wait "$p1" || status=1
wait "$p2" || status=1
wait "$p3" || status=1
wait "$p4" || status=1
[ "$status" = 0 ]
"$LOKMA/tools/limited" run "$out/check-asan" cases "$here/cases.txt"
cat > "$out/using.js" <<'EOF'
async function f(a) {
  using x = a();
  await using y = a();
  using z = a();
  return function inner() { return eval("z"); };
}
function g(a) {
  for (using x of a) {
    if (x) continue;
    break;
  }
  for (using y = a; y; ) break;
}
EOF
printf '%s\n' "$out/using.js" | "$LOKMA/tools/limited" run "$out/check-asan" nest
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
printf 'function ok() { return 1; }\nclass C { f() { return this.#missing; } }\n' > "$out/late-invalid.js"
printf '%s\n' "$out/late-invalid.js" > "$out/late-invalid.list"
printf '%s\n%s\n' "$out/valid.js" "$out/invalid.js" > "$out/mixed.list"
rc=0
"$LOKMA/tools/limited" run "$out/check-asan" nest < "$out/mixed.list" > "$out/mixed-strict.out" 2>&1 || rc=$?
[ "$rc" -eq 1 ]
grep -Fq "refused $out/invalid.js" "$out/mixed-strict.out"
grep -Fq "files 2, accepted 1, rejected 1, functions 6, faults 0," "$out/mixed-strict.out"
"$LOKMA/tools/limited" run "$out/check-asan" nest --allow-refused < "$out/mixed.list" > "$out/mixed-allow.out"
grep -Fq "files 2, accepted 1, rejected 1, functions 6, faults 0," "$out/mixed-allow.out"
rc=0
"$LOKMA/tools/limited" run "$out/check-asan" nest --allow-refused < "$out/late-invalid.list" > "$out/invalid-allow.out" 2>&1 || rc=$?
[ "$rc" -eq 1 ]
grep -Fq "files 1, accepted 0, rejected 1, functions 2, faults 0," "$out/invalid-allow.out"
"$LOKMA/tools/limited" run "$out/listing-default" < "$out/valid.list" > "$out/listing-default.out" 2> "$out/listing-default.err"
"$LOKMA/tools/limited" run "$out/listing-marks" < "$out/valid.list" > "$out/listing-marks.out" 2> "$out/listing-marks.err"
test -s "$out/listing-default.out"
cmp "$out/listing-default.out" "$out/listing-marks.out"
grep -Fq "files 1, refused 0 of 2" "$out/listing-default.err"
cmp "$out/listing-default.err" "$out/listing-marks.err"
if [ $# -gt 0 ]; then
  if [ "$1" = "--allow-refused" ]; then
    shift
    "$LOKMA/tools/limited" run "$out/check" nest --allow-refused < "$1"
  else
    "$LOKMA/tools/limited" run "$out/check" nest < "$1"
  fi
fi
