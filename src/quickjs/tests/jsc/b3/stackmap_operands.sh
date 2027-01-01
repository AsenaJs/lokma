set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
wtf=$root/jsc/wtf
asm=$root/jsc/assembler
out=$(mktemp -d "$TMPDIR/b3-operands.XXXXXX")
trap 'rm -f "$out/test"; rmdir "$out"' EXIT
"$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$root/jsc/borders" -I"$root/jsc/jit" -I"$asm" "$here/stackmap_operands.c" "$b3/B3StackmapValue.c" \
    "$b3/B3ValueRep.c" "$b3/B3StackmapSpecial.c" "$b3/B3PatchpointSpecial.c" "$b3/B3Procedure.c" "$b3/B3Value.c" \
    "$b3/B3Effects.c" "$b3/air/AirCode.c" "$b3/air/AirArg.c" "$b3/air/AirInst.c" "$asm/AbstractMacroAssembler.c" \
    "$asm/MacroAssemblerX86_64.c" "$asm/X86Assembler.c" "$asm/MacroAssemblerEmit.c" "$wtf/Arena.c" "$wtf/Vector.c" -lm -o "$out/test"
"$LOKMA/tools/limited" run "$out/test"
