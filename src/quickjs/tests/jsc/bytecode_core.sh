#!/bin/sh
set -eu
ulimit -c 0
src=$(cd "$(dirname "$0")/../.." && pwd)
binary=$(mktemp "$TMPDIR/bytecode_core.XXXXXX")
trap 'rm -f "$binary"' EXIT
for flags in "-O2" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; do
    "$LOKMA/tools/limited" free clang -std=gnu23 -D_GNU_SOURCE -DLOKMA_CORE=1 -DLOKMA_JSVALUE64 \
        -Wall -Wextra -Werror $flags \
        -I"$src/jsc/borders" -I"$src" -I"$src/engine" -I"$src/jsc/runtime" -I"$src/jsc/heap" -I"$src/jsc/bytecode" -I"$src/jsc" \
        "$src/jsc/bytecode/BytecodeIntrinsicRegistry.c" \
        "$src/jsc/runtime/SymbolTable.c" \
        "$src/jsc/bytecode/UnlinkedCodeBlock.c" \
        "$src/jsc/bytecode/CodeBlock.c" \
        "$src/jsc/bytecode/CodeBlockBaselineAlternative.c" \
        "$src/jsc/bytecode/ExecutionCounter.c" \
        "$src/jsc/bytecode/CodeBlockTierUp.c" \
        "$src/jsc/bytecode/CodeBlockSetup.c" \
        "$src/jsc/bytecode/CodeBlockJettison.c" \
        "$src/jsc/bytecode/InstructionStream.c" \
        "$src/jsc/bytecode/BytecodeRewriter.c" \
        "$src/jsc/bytecode/MetadataTable.c" \
        "$src/jsc/bytecode/Opcode.c" \
        "$src/jsc/bytecode/BytecodeLivenessAnalysis.c" \
        "$src/jsc/bytecode/BytecodeUseDef.c" \
        "$src/jsc/bytecode/ExpressionInfo.c" \
        "$src/jsc/runtime/OptionsDefaults.c" \
        "$src/jsc/wtf/Lock.c" \
        "$src/jsc/wtf/BitVector.c" \
        "$src/jsc/wtf/Arena.c" \
        "$src/jsc/wtf/Vector.c" \
        "$src/jsc/wtf/HashMap.c" \
        "$src/tests/jsc/bytecode_core.c" \
        -lm -pthread -o "$binary"
    ASAN_OPTIONS="detect_stack_use_after_return=0:symbolize=0" "$LOKMA/tools/limited" run "$binary"
done
