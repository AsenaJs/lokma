set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
unset REFERENCE TIERUP BASELINE DFG FTL EVERY PROFILING SAY CACHES SECONDS_EACH
python3 -I "$here/test_driver.py"
out=$(mktemp -d "$OUT/core.XXXXXXXX")
cd "$here/../../.."
sanitizers=(-fsanitize=address,undefined -fno-sanitize-recover=all)
limited free clang -std=gnu17 -D_GNU_SOURCE -funsigned-char -O0 -w "${sanitizers[@]}" -I. \
    tests/jsc/core/host_check.c engine/{libregexp,libunicode,dtoa}.c -lm -lpthread -o "$out/host"
printf '%s\n' 'export const value = 42' > "$out/dep.js"
limited run "$out/host" "$out/main.js"
limited free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_REGISTERS -ffunction-sections -fdata-sections -Wl,--gc-sections -O1 \
    "${sanitizers[@]}" -Ijsc/borders -I. -Iengine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode -Ijsc/heap -Ijsc/jit -Ijsc/assembler \
    tests/jsc/core/cache_check.c jsc/bytecode/{MetadataTable,Opcode,Profiles}.c jsc/runtime/OptionsDefaults.c -o "$out/cache"
limited run "$out/cache"
status=0
limited run "$out/cache" dead > "$out/dead.log" 2>&1 || status=$?
test "$status" -eq 134
grep -F 'a cache of the interpreter names something dead: last_array' "$out/dead.log"
suite="$out/test262"
mkdir -p "$suite/harness" "$suite/test/language"
printf '%s\n' '[exclude]' > "$out/conf"
printf '%s\n' 'function check(x) { if (!x) throw Error("wrong result"); }' > "$suite/harness/assert.js"
printf '%s\n' 'function add(a, b) { return a + b; }' > "$suite/harness/sta.js"
printf '%s\n' 'check(add(20, 22) === 42)' > "$suite/test/language/add.js"
python3 -I "$here/test262.py" rows "$suite" "$out/conf" language > "$out/rows"
limited run bun "$here/test262_bun.ts" "$out/rows" "$suite" > "$out/reference"
diff -u <(printf 'language/add.js\tok\n') "$out/reference"
python3 -I "$here/../../../tools/jsc/build.py" "$out/build" --jobs=1
first="$out/build/first"
SUITE="$suite" limited run "$first" test262 whole "$out/rows" > "$out/result"
grep -Fx $'1\tran\tok' "$out/result"
python3 -I "$here/tiers.py" "$first" "$out/tiers" --strict "$here/caches.txt" "$here/list_names.txt" "$here/tierup.txt"
