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
for arch do
    dir=$out/$arch
    case "$host/$arch" in
        x86_64/x64)
            target="-ffixed-r12 -ffixed-r13 -ffixed-r14 -ffixed-r15"
            ;;
        x86_64/arm64|aarch64/arm64)
            target="--target=aarch64-unknown-linux-gnu -ffreestanding -fno-builtin -mno-outline-atomics"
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
        ld.lld --gc-sections -static --image-base=0x10000000 -o "$dir/protocol" "$dir/protocol.o" "$dir/stubs.o" "$dir/frame.o" "$dir/instructions.o"
        if [ "$host" = x86_64 ]; then
            clang -std=gnu23 -O2 -Wall -Wextra "$here/arm64_run.c" -o "$dir/arm64_run"
            "$dir/arm64_run" "$dir/protocol"
            continue
        fi
    else
        clang -fuse-ld=lld -Wl,--gc-sections -no-pie "$dir/protocol.o" "$dir/stubs.o" "$dir/frame.o" "$dir/instructions.o" -o "$dir/protocol"
    fi
    "$dir/protocol"
done
