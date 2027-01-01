set -eu
ulimit -c 0
src=$(cd "$(dirname "$0")/../.." && pwd)
jsc=$src/jsc
binary=$(mktemp "$TMPDIR/link-buffer.XXXXXX")
trap 'rm -f "$binary"' EXIT
case "$(uname -m)" in
    x86_64 | amd64) arch_sources="$jsc/assembler/X86Assembler.c $jsc/assembler/MacroAssemblerX86_64.c" ;;
    aarch64 | arm64) arch_sources="$jsc/assembler/ARM64Assembler.c $jsc/assembler/MacroAssemblerARM64.c" ;;
    *) echo "unsupported architecture: $(uname -m)" >&2; exit 2 ;;
esac
for flags in "-O2" "-O1 -g1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_JSC_ASSERTS=1 -Wall -Wextra -Werror \
        $flags -I"$jsc/borders" -I"$jsc/assembler" -I"$jsc/jit" -I"$src/tests/jsc/shell" \
        "$jsc/wtf/Arena.c" "$jsc/wtf/Lock.c" "$jsc/wtf/Vector.c" "$jsc/runtime/OptionsDefaults.c" \
        "$jsc/jit/ExecutableAllocator.c" "$jsc/assembler/AbstractMacroAssembler.c" \
        "$jsc/assembler/LinkBuffer.c" "$jsc/assembler/JITOperationList.c" \
        $arch_sources "$src/tests/jsc/shell/standins.c" "$src/tests/jsc/link_buffer.c" \
        -lpthread -lm -o "$binary"
    for mode in two-address one-address process-limit-zero process-limit-reserve; do
        "$LOKMA/tools/limited" run "$binary" "$mode"
    done
done
