#!/bin/sh
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d "$TMPDIR/options-defaults.XXXXXX")
trap 'rm -rf "$out"' EXIT
limited=$LOKMA/tools/limited
compile() {
    "$limited" free clang -std=c23 -Wall -Wextra -Werror -I"$root/jsc/borders" "$@"
}
compile -c "$root/jsc/runtime/OptionsDefaults.c" -o "$out/defaults.o"
compile -c "$root/tests/jsc/options_defaults.c" -o "$out/check.o"
compile -c "$root/tests/jsc/options_override.c" -o "$out/override.o"
compile "$out/check.o" "$out/defaults.o" -o "$out/defaults"
"$limited" run "$out/defaults"
compile "$out/check.o" "$out/defaults.o" "$out/override.o" -o "$out/override"
"$limited" run "$out/override" override
compile "$out/check.o" "$out/override.o" "$out/defaults.o" -o "$out/reversed"
"$limited" run "$out/reversed" override
