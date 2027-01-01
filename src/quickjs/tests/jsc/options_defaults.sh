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
compile -x c -c - -o "$out/check.o" <<'END'
#include "options.h"
#include <assert.h>

int main(int argc, char **argv)
{
    (void)argv;
    if (argc == 1) {
        assert(Options.useB3TailDup);
        assert(Options.maxB3TailDupBlockSize == 3);
        assert(Options.maxB3TailDupBlockSuccessors == 3);
        assert(Options.defaultB3OptLevel == 2);
        assert(Options.useJIT && Options.useGenerationalGC);
    } else {
        assert(!Options.useB3TailDup);
        assert(Options.maxB3TailDupBlockSize == 7);
        assert(Options.maxB3TailDupBlockSuccessors == 9);
    }
    Options.maxB3TailDupBlockSize = 11;
    assert(Options.maxB3TailDupBlockSize == 11);
}
END
compile -x c -c - -o "$out/override.o" <<'END'
#include "options.h"

OptionsStorage Options = {
    .useB3TailDup = false,
    .maxB3TailDupBlockSize = 7,
    .maxB3TailDupBlockSuccessors = 9,
};
END
compile "$out/check.o" "$out/defaults.o" -o "$out/defaults"
"$limited" run "$out/defaults"
compile "$out/check.o" "$out/defaults.o" "$out/override.o" -o "$out/override"
"$limited" run "$out/override" override
compile "$out/check.o" "$out/override.o" "$out/defaults.o" -o "$out/reversed"
"$limited" run "$out/reversed" override
