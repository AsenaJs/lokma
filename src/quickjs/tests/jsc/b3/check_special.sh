set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
b3=$root/jsc/b3
air=$b3/air
wtf=$root/jsc/wtf
asm=$root/jsc/assembler
jit=$root/jsc/jit
out=$(mktemp -d "$TMPDIR/b3-checks.XXXXXX")
trap 'rm -f "$out/test" "$out/arm64-forms.c"; rmdir "$out"' EXIT
build_check() {
    "$LOKMA/tools/limited" free nice clang -std=c23 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror \
        -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I"$root/jsc/borders" -I"$jit" -I"$asm" -I"$b3" "$@" "$b3/B3CheckSpecial.c" \
        "$b3/B3StackmapSpecial.c" "$b3/B3StackmapValue.c" "$air/AirCCallSpecial.c" "$b3/B3Procedure.c" "$b3/B3Value.c" \
        "$b3/B3Effects.c" "$air/AirCode.c" "$air/AirArg.c" "$air/AirInst.c" "$air/AirInstGenerate.c" \
        "$asm/AbstractMacroAssembler.c" "$asm/MacroAssemblerX86_64.c" "$asm/X86Assembler.c" "$asm/MacroAssemblerEmit.c" \
        "$asm/MacroAssemblerVector.c" "$jit/SelectScratchGPR.c" "$jit/RegisterSet.c" "$root/jsc/runtime/OptionsDefaults.c" \
        "$wtf/Arena.c" "$wtf/Vector.c" "$wtf/HashMap.c" -lm -o "$out/test"
}
build_check -DLOKMA_JIT_TESTS "$here/check_special.c" "$air/AirOpcodeGenerated.c" "$b3/B3Dump.c" "$air/AirDump.c"
test "$(nm -g --defined-only "$out/test" | awk '$3 == "selectScratchGPR" { n++ } END { print n+0 }')" -eq 1
"$LOKMA/tools/limited" run "$out/test"
printf '%s\n' "#include \"$air/AirInternal.h\"" '#undef __x86_64__' '#undef _M_X64' "#include \"$air/AirOpcodeGenerated.c\"" > "$out/arm64-forms.c"
build_check "$here/check_special_arm64.c" "$out/arm64-forms.c"
"$LOKMA/tools/limited" run "$out/test"
