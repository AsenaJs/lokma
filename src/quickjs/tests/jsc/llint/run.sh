#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../.." && pwd)
host=$(uname -m)
out=$(mktemp -d "${OUT:?}/llint.XXXXXXXX")
if [ "$#" = 0 ]; then
    case "$host" in
        x86_64) set -- x64 arm64 ;;
        aarch64) set -- arm64 ;;
        *) exit 2 ;;
    esac
fi
check_reg_reject() {
    printf '.globl llint_op_probe\nllint_op_probe:\n%s\nret\n' "$2" \
        | clang $1 -c -x assembler - -o "$dir/reg_neg.o"
    if out_msg=$(sh "$here/registers.sh" "$dir/reg_neg.o" 2>&1); then
        echo "registers.sh accepted prohibited write: $2" >&2
        exit 1
    fi
    case "$out_msg" in
        *"writes:"*) ;;
        *)
            echo "registers.sh failed without writes diagnostic for: $2 ($out_msg)" >&2
            exit 1
            ;;
    esac
}
check_reg_accept() {
    printf '.globl llint_op_probe\nllint_op_probe:\n%s\nret\n' "$2" \
        | clang $1 -c -x assembler - -o "$dir/reg_pos.o"
    sh "$here/registers.sh" "$dir/reg_pos.o" >/dev/null
}
check_init_call_reject() {
    printf '.globl llint_op_probe\nllint_op_probe:\nret\n.globl llint_function_initialization\nllint_function_initialization:\n%s\nret\n' "$2" \
        | clang $1 -c -x assembler - -o "$dir/reg_init_call.o"
    if out_msg=$(sh "$here/registers.sh" "$dir/reg_init_call.o" 2>&1); then
        echo "registers.sh accepted call in initialization: $2" >&2
        exit 1
    fi
    case "$out_msg" in
        *"calls:"*) ;;
        *)
            echo "registers.sh failed without calls diagnostic for: $2 ($out_msg)" >&2
            exit 1
            ;;
    esac
}
for arch do
    dir=$out/$arch
    case "$host/$arch" in
        x86_64/x64)
            target="-ffixed-r12 -ffixed-r13 -ffixed-r14 -ffixed-r15"
            asm_target=""
            ;;
        x86_64/arm64|aarch64/arm64)
            target="--target=aarch64-unknown-linux-gnu -ffreestanding -fno-builtin -mno-outline-atomics"
            asm_target="--target=aarch64-unknown-linux-gnu"
            ;;
        *) exit 2 ;;
    esac
    mkdir "$dir"
    common="-std=c23 -g -Wall -Wextra -fno-pic -ffunction-sections -fno-stack-protector $target"
    body="-O2 -fomit-frame-pointer -fno-vectorize -fno-slp-vectorize -fno-unroll-loops"
    clang $common $body -I"$src/jsc/borders" -c "$src/jsc/llint/LLIntStubs.c" -o "$dir/stubs.o"
    clang $common $body -I"$src/jsc/borders" -c "$src/jsc/llint/LowLevelInterpreter.c" -o "$dir/frame.o"
    clang $common $body -I"$src/jsc/borders" -c "$here/instructions.c" -o "$dir/instructions.o"
    clang $common -I"$src/jsc/borders" -O1 -fno-omit-frame-pointer -fno-optimize-sibling-calls -Wno-frame-address -c "$here/protocol.c" -o "$dir/protocol.o"
    echo "$arch"
    sh "$here/registers.sh" "$dir/frame.o" "$dir/instructions.o"
    if [ "$arch" = arm64 ]; then
        check_reg_reject "$asm_target" "ldp x24, x25, [x0]"
        check_reg_reject "$asm_target" "ldr x8, [x26], #8"
        check_reg_reject "$asm_target" "str x8, [x27, #16]!"
        check_reg_reject "$asm_target" "stxr w28, x8, [x0]"
        check_reg_reject "$asm_target" "mov x25, x0"
        check_reg_accept "$asm_target" "$(printf 'str x25, [x0]\ncmp x26, x27\nadd x9, x2, #0x28')"
        check_init_call_reject "$asm_target" "bl llint_op_probe"
        ld.lld --gc-sections -static --image-base=0x10000000 -o "$dir/protocol" "$dir/protocol.o" "$dir/stubs.o" "$dir/frame.o" "$dir/instructions.o"
        if [ "$host" = x86_64 ]; then
            clang -std=gnu23 -O2 -Wall -Wextra "$here/arm64_run.c" -o "$dir/arm64_run"
            "$dir/arm64_run" "$dir/protocol"
            continue
        fi
    else
        check_reg_reject "$asm_target" "sete %r12b"
        check_reg_reject "$asm_target" "bswapq %r13"
        check_reg_reject "$asm_target" "xchgq %r14, %rax"
        check_reg_reject "$asm_target" "cmpxchgq %rax, %r12"
        check_reg_reject "$asm_target" "mulxq %rax, %r13, %rcx"
        check_reg_reject "$asm_target" "movq %rax, %r15"
        check_reg_accept "$asm_target" "testq %rax, %r15
cmpq %rax, %r12
movq (%r13,%rsi), %rax"
        check_init_call_reject "$asm_target" "callq llint_op_probe"
        clang -fuse-ld=lld -Wl,--gc-sections -no-pie "$dir/protocol.o" "$dir/stubs.o" "$dir/frame.o" "$dir/instructions.o" -o "$dir/protocol"
    fi
    "$dir/protocol"
done
