#!/bin/sh
usage='usage: test.sh [file ...]   compresses each file with the zstd of the system and compares what unzstd.c makes of it'
set -eu
case ${1-} in -*) echo "$usage" >&2; exit 2 ;; esac
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all "$here/test.c" -o "$work/unzstd"
failed=0 count=0
check() {
    for level in 1 3 9 19 22; do
        zstd -q -f --ultra -$level "$1" -o "$work/packed"
        count=$((count + 1))
        "$work/unzstd" "$work/packed" "$1" || { echo "FAIL level $level $1"; failed=$((failed + 1)); }
    done
}
: > "$work/empty"
printf 'a' > "$work/one"
head -c 100000 /dev/urandom > "$work/random"
head -c 3000000 /dev/zero > "$work/zeros"
python3 -I -c '
import random, sys
random.seed(1)
words = [bytes(random.choices(b"abcdefgh \n", k=random.randint(1, 9))) for _ in range(300)]
sys.stdout.buffer.write(b"".join(random.choices(words, k=400000)))' > "$work/words"
python3 -I -c '
import random, sys
random.seed(2)
out = bytearray()
while len(out) < 4000000:
    kind = random.random()
    if kind < .3: out += random.randbytes(random.randint(1, 3000))
    elif kind < .6: out += bytes([random.randrange(256)]) * random.randint(1, 5000)
    elif out:
        back = random.randint(1, min(len(out), 200000)); n = random.randint(1, 500)
        for i in range(n): out.append(out[-back])
    else: out += b"x"
sys.stdout.buffer.write(bytes(out))' > "$work/mixed"
for file in "$work/empty" "$work/one" "$work/random" "$work/zeros" "$work/words" "$work/mixed" "$work/unzstd" "$here/unzstd.c" "$@"; do
    check "$file"
done
echo "$count checks, $failed failures"
[ "$failed" = 0 ]
