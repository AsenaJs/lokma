set -eu
. "$LOKMA/tools/env.sh"
cd "$(dirname "$0")/../.."
out=$(mktemp -d "$TMPDIR/vm_trap_tiers.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
set -- -std=gnu17 -D_GNU_SOURCE -DLOKMA_JSVALUE64 -DLOKMA_CORE=1 -O1 -g1 \
    -Ijsc/borders -I. -isystem engine -Ijsc -Ijsc/runtime -Ijsc/interpreter -Ijsc/bytecode \
    -Ijsc/heap -Ijsc/jit -Ijsc/dfg -Ijsc/assembler -Ijsc/wtf -Wall -Wextra -Werror
for mode in interpreter baseline tests; do
    flags=
    case "$mode" in
        baseline) flags=-DLOKMA_JIT ;;
        tests) flags=-DLOKMA_JIT_TESTS ;;
    esac
    limited free clang "$@" $flags -fsanitize=address,undefined -fno-sanitize-recover=all \
        -c jsc/runtime/VMTrapsSignals.c -o "$out/$mode.o"
    llvm-nm -u "$out/$mode.o" > "$out/references"
    if grep -E '[[:space:]]_?(MacroAssembler_replaceWithVMHalt|JITCode_dfgCommon|Thread_initializeSuspension|activateAccessFaultHandler)$' "$out/references"; then
        echo "unexpected signal dependency in $mode" >&2
        exit 1
    fi
    limited free clang "$@" $flags -ffunction-sections -fdata-sections -fuse-ld=lld -Wl,--gc-sections \
        -fsanitize=address,undefined -fno-sanitize-recover=all tests/jsc/vm_trap_tiers.c \
        jsc/runtime/VMAccessors.c jsc/runtime/OptionsDefaults.c jsc/runtime/VMTraps.c \
        "$out/$mode.o" jsc/wtf/Lock.c jsc/wtf/Arena.c jsc/heap/MarkedBlock.c -pthread -lm -o "$out/$mode"
    limited run "$out/$mode"
    echo "ok    $mode polling"
done
limited free clang "$@" -DLOKMA_JIT -DLOKMA_DFG -c jsc/runtime/VMTrapsSignals.c -o "$out/signals.o"
llvm-nm -u "$out/signals.o" > "$out/references"
grep -Eq '[[:space:]]_?MacroAssembler_replaceWithVMHalt$' "$out/references"
grep -Eq '[[:space:]]_?JITCode_dfgCommon$' "$out/references"
echo "ok    DFG trap breakpoints"
