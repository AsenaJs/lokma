set -eu
here=$(cd "$(dirname "$0")" && pwd)
jsc=$here/../../jsc
out=$(mktemp -d "$TMPDIR/ptr-set.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
for sanitizer in address,undefined thread; do
    "$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -Wall -Wextra -Werror -pthread -g -O1 \
        -fsanitize="$sanitizer" -fno-sanitize-recover=all -I"$jsc/borders" "$here/concurrent_ptr_hash_set.c" \
        "$jsc/wtf/ConcurrentPtrHashSet.c" "$jsc/wtf/Lock.c" "$jsc/wtf/Arena.c" -lm -o "$out/test"
    "$LOKMA/tools/limited" run "$out/test"
done
