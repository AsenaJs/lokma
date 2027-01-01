#include "B3Interpreter.h"
#include "../../../jsc/b3/B3Lowering.h"
#include "operations.h"
#include <string.h>

static void compare(B3Opcode op, bool collector, unsigned dst, unsigned src, unsigned count)
{
    uint64_t actual[32], expected[32];
    for (unsigned i = 0; i < sizeof actual; i++)
        ((uint8_t *)actual)[i] = i;
    memcpy(expected, actual, sizeof actual);
    uint64_t pattern = UINT64_C(0xfedcba988765abcd);
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *address = B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int64, B3InterpreterBase + dst);
    B3Type type = op == B3_MemoryMove || op == B3_MemoryFill64 ? B3_Int64 : B3_Int32;
    B3Value *input = B3BasicBlock_appendIntConstant(p, b, NULL, type, (int64_t)(op == B3_MemoryMove ? B3InterpreterBase + src : pattern));
    B3Value *size = B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int64, count);
    B3Value *v = B3Procedure_add(p, B3Kind_make(op), B3_Void, NULL, 3, (B3Value *[]){ address, input, size });
    ((B3BulkMemoryValue *)v)->isGCSafe = collector;
    B3BasicBlock_append(p, b, v);
    B3BasicBlock_append(p, b, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL));
    B3Run run = { .memory = (uint8_t *)expected, .size = sizeof expected, .immutableFrom = sizeof expected, .maxSteps = 32, .heapsAreNames = true };
    B3Interpreter_run(p, &run);
    B3_check(!run.error, "B3 bulk operation failed");
    Arena_end(&arena);

    uint8_t *to = (uint8_t *)actual + dst;
    uint8_t *from = (uint8_t *)actual + src;
    switch (op) {
    case B3_MemoryMove:
        (collector ? operationGCSafeMemoryMove : operationMemoryMove)(to, from, count);
        break;
    case B3_MemoryFill8:
        operationMemoryFill8(to, (int32_t)pattern, count);
        break;
    case B3_MemoryFill16:
        operationMemoryFill16(to, (uint32_t)pattern, count);
        break;
    case B3_MemoryFill32:
        operationMemoryFill32(to, (uint32_t)pattern, count);
        break;
    case B3_MemoryFill64:
        (collector ? operationGCSafeMemoryFill64 : operationMemoryFill64)(to, pattern, count);
        break;
    default:
        B3_check(false, "unexpected bulk opcode");
    }
    B3_check(!memcmp(actual, expected, sizeof actual), "operation differs from B3");
}

int main(void)
{
    operationMemoryMove(NULL, NULL, 0);
    operationMemoryFill8(NULL, 0, 0);
    operationGCSafeMemoryMove(NULL, NULL, 0);
    operationGCSafeMemoryFill64(NULL, 0, 0);
    for (unsigned n = 0; n <= 15; n++) {
        compare(B3_MemoryMove, false, 3, 7, n);
        compare(B3_MemoryMove, false, 7, 3, n);
        compare(B3_MemoryMove, true, 8, 16, n * 8);
        compare(B3_MemoryMove, true, 16, 8, n * 8);
        compare(B3_MemoryMove, true, 8, 8, n * 8);
        compare(B3_MemoryFill64, true, 8, 0, n);
        for (B3Opcode op = B3_MemoryFill8; op <= B3_MemoryFill64; op++)
            compare(op, false, 3, 0, n);

        uint64_t lanes[] = { UINT64_C(0x0123456789abcdef), UINT64_C(0xffeeddccbbaa9988) };
        uint8_t actual[256] = {0}, expected[256] = {0};
        for (unsigned i = 0; i < n; i++)
            memcpy(expected + 3 + i * sizeof lanes, lanes, sizeof lanes);
        operationMemoryFill128(actual + 3, lanes[0], lanes[1], n);
        B3_check(!memcmp(actual, expected, sizeof actual), "128-bit fill bytes");
    }
}
