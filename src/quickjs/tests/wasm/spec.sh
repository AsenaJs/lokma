#!/bin/sh
set -eu
[ $# -gt 0 ] || { echo "usage: spec.sh <folder with .wast files of WebAssembly/spec>...   JUDGE=1 asks the stock bun as well"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d "${TMPDIR:-/tmp}/wasm-spec.XXXXXX")
trap 'rm -rf "$out"' EXIT
limited=
[ -z "${LOKMA:-}" ] || [ ! -x "$LOKMA/tools/limited" ] || limited=$LOKMA/tools/limited
within() {
  slot=$1
  shift
  ${limited:+"$limited" "$slot"} "$@"
}
within free clang ${SPEC_FLAGS:--O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=undefined} -std=gnu17 -D_GNU_SOURCE -funsigned-char -w -DLOKMA_WASM \
  "$here/shell.c" "$here/../../engine/libregexp.c" "$here/../../engine/libunicode.c" "$here/../../engine/dtoa.c" -lm -lpthread -o "$out/shell"
parts=4
part=0
while [ "$part" -lt "$parts" ]; do
  cat "$here/wast.js" > "$out/$part.js"
  part=$((part + 1))
done
for folder in "$@"; do
  for file in "$folder"/*.wast; do
    part=$(((part + 1) % parts))
    echo "check('$file');" >> "$out/$part.list"
  done
done
part=0
while [ "$part" -lt "$parts" ]; do
  cat >> "$out/$part.js" <<'EOF'
globalThis.print ??= (...args) => console.log(args.join(" "));
globalThis.read ??= path => require("node:fs").readFileSync(path);
const check = path => {
  const bytes = new Uint8Array(read(path));
  let text = "";
  for (let i = 0; i < bytes.length; i += 8192) text += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
  const { passed, failed, skipped } = runWast(text);
  print(`${failed.length ? "FAIL" : "ok  "} ${path.slice(path.lastIndexOf("/") + 1)}: ${passed} hold, ${failed.length} do not, ${skipped} about the text format`);
  for (const line of failed) print("     " + line);
};
EOF
  cat "$out/$part.list" >> "$out/$part.js"
  part=$((part + 1))
done
run() {
  name=$1
  shift
  for part in 0 1 2 3; do
    { within run "$@" "$out/$part.js" > "$out/$name.$part" 2>&1 || echo "FAIL the run ended with $?" >> "$out/$name.$part"; } &
  done
  wait
  cat "$out/$name".? | grep -v '^ok' | sed "s/^/$name: /" || true
  cat "$out/$name".? | awk -v name="$name" '/ hold, /{ files++; for (i = 1; i <= NF; i++) if ($i == "hold,") { held += $(i - 1); not += $(i + 1) } } END { print name ": " files " files, " held " claims hold, " not " do not" }'
}
run here "$out/shell"
[ -z "${JUDGE:-}" ] || run bun bun
