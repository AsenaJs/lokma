#!/usr/bin/env bash
set -uo pipefail
work=$(mktemp -d "${TMPDIR:-/tmp}/lokma-languages.XXXXXX")
trap 'rm -rf "$work"' EXIT
lokma=$(realpath "${1:?usage: languages.sh <lokma>}")
cd "$work" || exit 1
export BUN_TMPDIR="$work" NO_COLOR=1
least=5000000
failed=0

start() { ${RUN:-} "$@"; }

size_of() {
  local file=$1
  shift
  if ! start "$lokma" build --compile "$@" "$file" --outfile "$work/out" > "$work/log" 2>&1; then
    head -5 "$work/log" >&2
    echo 0
    return
  fi
  wc -c < "$work/out" | tr -d ' '
}

leave() {
  local file=$1
  shift
  local without with
  without=$(size_of "$file" "$@")
  with=$(size_of "$file" "$@" --keep=locale:de)
  if [ "$without" -gt 0 ] && [ $((with - without)) -ge $least ]; then
    echo "ok    $file $*: $without bytes, $with with all languages"
  else
    failed=1
    echo "FAIL  $file $*: $without bytes, $with with all languages: their data stay"
  fi
}

echo 'console.log("hello")' > plain.js
echo 'console.log(typeof Function("return this;")())' > function.js
echo 'console.log(await import(process.argv[2] ?? "/_nowhere.js").catch(error => error.code))' > import.js
echo 'console.log((await Bun.build({ entrypoints: ["/_nowhere.js"], throw: false })).success)' > build.js

leave plain.js
leave function.js
leave import.js
leave build.js --trim

every=$(size_of function.js --keep=locale:de)
one=$(size_of function.js --trim-locales=de)
none=$(size_of function.js)
if [ "$none" -gt 0 ] && [ "$none" -lt "$one" ] && [ "$one" -lt "$every" ]; then
  echo "ok    --trim-locales=de: $one bytes"
else
  failed=1
  echo "FAIL  --trim-locales=de: $one bytes, expected more than $none and less than $every"
fi
exit $failed
