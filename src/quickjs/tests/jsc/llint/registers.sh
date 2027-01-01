#!/bin/sh
set -eu
bad=0
for object in "$@"; do
  llvm-objdump -d --no-show-raw-insn "$object" | awk -v file="$(basename "$object")" '
    /file format/ { arm = /aarch64|arm64/ }
    /^[0-9a-f]+ <.*>:$/ { body = $2; if (body ~ /llint_(op|after|step|catch)_/) bodies++; next }
    body !~ /llint_/ || body ~ /initialization/ { next }
    /\tcall|\tblr?\t/ { print file ": calls: " body " " $0; bad = 1 }
    !arm && /, %r1[2-5][dwb]?$|\t(pop|inc|dec|neg|not)[a-z]*\t%r1[2-5]/ && !/\t(cmp|test)/ { print file ": writes: " body " " $0; bad = 1 }
    arm && !/\t(st|cmp|tst|cb|tb)/ && /\t[wx]2[5-8],/ { print file ": writes: " body " " $0; bad = 1 }
    /\tpush|\[sp, #-/ && body != last { print file ": saves registers: " body; last = body }
    END { if (!bodies) { print file ": no body"; bad = 1 } exit bad }' || bad=1
done
[ "$bad" = 0 ] && echo "registers: good"
exit "$bad"
