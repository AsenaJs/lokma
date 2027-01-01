#include "B3Interpreter.h"
#include "../../../jsc/b3/B3BulkMemoryValue.h"
#include <string.h>

static void insert(void *data, B3Value *v)
{
    B3Procedure *p = data;
    B3BasicBlock *block = p->blocks.data[0];
    B3_check(v->origin == block, "lost fill origin");
    for (uint32_t i = 0; i < B3Value_numChildren(v); i++) {
        uint32_t j = 0;
        while (j < block->values.size && block->values.data[j] != v->child[i])
            j++;
        B3_check(j < block->values.size, "operand inserted after its user");
    }
    B3BasicBlock_append(p, block, v);
}

static void checkBytes(B3Procedure *p, const uint8_t expected[16])
{
    uint8_t memory[16] = {0};
    B3Run run = { .memory = memory, .size = sizeof memory, .immutableFrom = sizeof memory, .framePointer = B3InterpreterBase, .maxSteps = 32 };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && !memcmp(memory, expected, sizeof memory), "scalar store bytes");
}

static void checkFill(Width element, Width width, uint64_t bits, bool dynamic)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *address = B3Procedure_add(p, B3Kind_make(B3_FramePointer), B3_Int64, block, 0, NULL);
    insert(p, address);
    B3Type type = element == Width128 ? B3_V128 : element == Width64 ? B3_Int64 : B3_Int32;
    B3Value *pattern = element == Width128 ? B3Procedure_addBottom(p, block, type) : B3Procedure_addIntConstant(p, block, type, (int64_t)bits);
    if (element == Width128) {
        ((B3ConstValue *)pattern)->v128[0] = bits;
        ((B3ConstValue *)pattern)->v128[1] = ~bits;
    }
    insert(p, pattern);
    if (dynamic) {
        pattern = B3Procedure_add(p, B3Kind_make(B3_Opaque), type, block, 1, &pattern);
        insert(p, pattern);
    }
    B3Value *count = B3Procedure_addInt64Constant(p, block, 1u << (width - element));
    insert(p, count);
    B3BulkMemoryValue *fill = (B3BulkMemoryValue *)B3Procedure_add(p, B3Kind_make(B3_MemoryFill8 + element), B3_Void, block, 3, (B3Value *[]){ address, pattern, count });
    B3_check(B3BulkMemoryValue_fillWidth(fill) == element, "element width");
    B3_check(B3BulkMemoryValue_widestFillStoreWidth(fill, p) == (element == Width128 ? Width128 : Width64), "scalar limit");
    p->usesSIMD = true;
    B3_check(B3BulkMemoryValue_widestFillStoreWidth(fill, p) == Width128, "SIMD limit");
    if (element == Width64) {
        fill->isGCSafe = true;
        B3_check(B3BulkMemoryValue_widestFillStoreWidth(fill, p) == Width64, "collector-visible words must stay 64-bit");
        fill->isGCSafe = false;
    }
    p->usesSIMD = width == Width128;
    uint64_t lanes[] = { bits, ~bits };
    uint8_t expected[16] = {0};
    for (unsigned i = 0; i < Width_bytes(width); i += Width_bytes(element))
        memcpy(expected + i, lanes, Width_bytes(element));
    B3Value *end = B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, block, 0, NULL);
    insert(p, &fill->base);
    insert(p, end);
    B3_validate(p, NULL);
    if (width < Width128)
        checkBytes(p, expected);
    block->values.size -= 2;
    uint32_t start = block->values.size;
    B3Value *result = B3BulkMemoryValue_splatFillPattern(fill, p, width, insert, p);
    if (element == width)
        B3_check(result == pattern && block->values.size == start, "unnecessary widening");
    else {
        B3_check(block->values.size > start && block->values.data[block->values.size - 1] == result, "missing result");
        if (dynamic && width == Width128) {
            B3_check(result->kind.opcode == B3_VectorSplat && result->child[0] == pattern, "vector operand");
            B3_check(((B3SIMDValue *)result)->lane == 1 + element, "vector lane");
        } else if (dynamic)
            B3_check(result->kind.opcode == B3_Mul, "scalar repetition");
        else
            B3_check(result->kind.opcode == (width == Width128 ? B3_Const128 : width == Width64 ? B3_Const64 : B3_Const32), "constant folding");
    }
    B3Procedure_deleteValue(p, &fill->base);
    B3Opcode op = B3Opcode_storeOfWidth(width);
    B3_check(op == (width == Width8 ? B3_Store8 : width == Width16 ? B3_Store16 : B3_Store), "store opcode");
    B3Value *store = B3Procedure_add(p, B3Kind_make(op), B3_Void, block, 2, (B3Value *[]){ result, address });
    B3_check(((B3MemoryValue *)store)->accessWidth == width, "store width");
    insert(p, store);
    insert(p, end);
    B3_validate(p, NULL);
    if (width < Width128)
        checkBytes(p, expected);
    else if (!dynamic)
        B3_check(!memcmp(((B3ConstValue *)result)->v128, expected, sizeof expected), "vector constant bytes");
    Arena_end(&arena);
}

int main(void)
{
    const uint64_t patterns[] = { 0, UINT64_MAX, UINT64_C(0x0123456789abcdef), UINT64_C(0x8000000080000080) };
    for (Width element = Width8; element <= Width128; element++) {
        B3_check(Width_bytes(element) == (1u << element), "width in bytes");
        for (Width width = element; width <= Width128; width++) {
            for (unsigned i = 0; i < sizeof patterns / sizeof *patterns; i++) {
                checkFill(element, width, patterns[i], false);
                checkFill(element, width, patterns[i], true);
            }
        }
    }
    return 0;
}
