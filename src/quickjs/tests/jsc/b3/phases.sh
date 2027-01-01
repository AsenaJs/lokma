#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
borders=${BORDERS:-$root/jsc/borders}
out=${OUT:-$LOKMA/.cache/tmp}/b3-phases${TAG:-}
mkdir -p "$out"
out=$(cd "$out" && pwd)
test=$1
shift
export root borders out here
export SANITIZE="${SANITIZE--fsanitize=address,undefined -fno-sanitize-recover=undefined}"
cd "$root"
flags=$(printf '%s\n' "$root" "$borders" "${OPTIMIZE:--O1}" "$SANITIZE" | cksum)
if [ ! -f "$out/flags" ] || [ "$(cat "$out/flags")" != "$flags" ]; then
    printf '%s\n' "$flags" > "$out/flags"
fi
files=$(echo "tests/jsc/b3/$test.c" ${EXTRA:-} tests/jsc/b3/B3Interpreter.c tests/jsc/b3/B3Random.c tests/jsc/b3/standin_fmod.c jsc/runtime/OptionsDefaults.c tests/jsc/B3Reader.c tests/jsc/air/standins.c jsc/b3/*.c jsc/b3/air/*.c jsc/wtf/*.c jsc/wtf/graph/*.c)
if [ -f jsc/b3/B3CheckSpecial.c ]; then
  files="$files jsc/jit/SelectScratchGPR.c jsc/jit/RegisterSet.c jsc/assembler/AbstractMacroAssembler.c jsc/assembler/MacroAssemblerX86_64.c jsc/assembler/X86Assembler.c jsc/assembler/MacroAssemblerEmit.c jsc/assembler/MacroAssemblerVector.c"
fi
echo "$files" | tr ' ' '\n' | "$LOKMA/tools/limited" free xargs -P 3 -n 1 sh -c '
  o=$out/$(echo "$1" | tr / _).o
  if [ -e "$o" ] && [ "$o" -nt "$1" ] && [ "$o" -nt "$here/phases.sh" ] && [ "$o" -nt "$out/flags" ] && [ -z "$(find jsc/b3 jsc/wtf jsc/jit jsc/assembler tests/jsc "$borders" -maxdepth 2 -name "*.h" -newer "$o" -print -quit)" ]; then exit 0; fi
  nice clang -std=c23 -D_GNU_SOURCE -DLOKMA_JIT_TESTS -g ${OPTIMIZE:--O1} -Wall -Wextra -ffunction-sections -fdata-sections $SANITIZE -I"$borders" -Ijsc/b3 -Ijsc/b3/air -Ijsc/jit -Ijsc/assembler -c "$1" -o "$o" || exit 255' sh
link() {
  set --
  for file in $files; do
    set -- "$@" "$out/$(echo "$file" | tr / _).o"
  done
  "$LOKMA/tools/limited" free nice clang -Wl,--gc-sections $SANITIZE "$@" -lm -o "$out/$test.bin" ${LINK:-}
}
link
[ -z "${ONLY_BUILD:-}" ] || exit 0
exec "$LOKMA/tools/limited" run "$out/$test.bin" "$@"
