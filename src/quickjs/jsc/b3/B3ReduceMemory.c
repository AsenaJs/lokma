/// JavaScriptCore: b3/B3ReduceStrength.cpp (BSD, two clauses). The rules of reduceStrength for loads, stores, MemoryMove, MemoryFill and CCall, in the order of the source. Written anew in C.
#include "B3ReduceStrength.h"
#include "B3BulkMemoryValue.h"
#include "operations.h"

#define KIND(opcode) B3Kind_make(B3_##opcode)

/// Up to so many bytes a MemoryMove or a MemoryFill becomes loads and stores.
enum { BulkThreshold = 128 };

static void reduceLoadOrStore(B3ReduceStrength *r)
{
    B3Value *v = r->value;
    B3MemoryValue *memory = (B3MemoryValue *)v;
    B3Value **address = &v->child[B3Value_numChildren(v) - 1];

    if (B3Value_is(*address, B3_Add) && B3Value_hasInt64((*address)->child[1])) {
        int64_t offset;
        if (!__builtin_add_overflow(B3Value_asInt64((*address)->child[1]), (int64_t)memory->offset, &offset) && offset == (int32_t)offset) {
            B3_RULE("address Add(x, constant)");
            *address = (*address)->child[0];
            memory->offset = (int32_t)offset;
            r->changed = true;
        }
    }

    if (memory->offset) {
        B3Value *newAddress = B3Value_addConstantInt32(r->proc, *address, memory->offset);
        if (newAddress) {
            B3_RULE("constant address with an offset");
            *address = B3ReduceStrength_insertValue(r, newAddress);
            memory->offset = 0;
            r->changed = true;
        }
    }

    if (!B3Value_is(v, B3_Store))
        return;
    B3Value *stored = v->child[0];
    if (B3Value_hasFloat(stored)) {
        B3_RULE("Store(ConstFloat)");
        v->child[0] = B3ReduceStrength_insertValue(r, B3Procedure_addInt32Constant(r->proc, stored->origin, B3Value_asInt32(stored)));
        r->changed = true;
    } else if (B3Value_hasDouble(stored)) {
        B3_RULE("Store(ConstDouble)");
        v->child[0] = B3ReduceStrength_insertValue(r, B3Procedure_addInt64Constant(r->proc, stored->origin, B3Value_asInt64(stored)));
        r->changed = true;
    }
}

static B3Value *insertMemory(B3ReduceStrength *r, B3Opcode opcode, B3Type type, uint32_t count, B3Value *const *children, int32_t offset, B3HeapRange range)
{
    B3MemoryValue *memory = (B3MemoryValue *)B3Procedure_add(r->proc, B3Kind_make(opcode), type, r->value->origin, count, children);
    memory->offset = offset;
    memory->range = range;
    return B3ReduceStrength_insertValue(r, &memory->base);
}

static void insertStore(B3ReduceStrength *r, Width width, B3Value *value, int32_t offset)
{
    B3Value *children[2] = { value, r->value->child[0] };
    insertMemory(r, B3Opcode_storeOfWidth(width), B3_Void, 2, children, offset, ((const B3BulkMemoryValue *)r->value)->writeRange);
}

/// All loads come before the first store, so that the two places may lie over each other.
static void reduceMemoryMove(B3ReduceStrength *r)
{
    static const struct { uint8_t load; uint8_t type; } forWidth[] = {
        [Width8] = { B3_Load8Z, B3_Int32 }, [Width16] = { B3_Load16Z, B3_Int32 }, [Width32] = { B3_Load, B3_Int32 }, [Width64] = { B3_Load, B3_Int64 }, [Width128] = { B3_Load, B3_V128 },
    };
    const B3BulkMemoryValue *move = (const B3BulkMemoryValue *)r->value;
    if (move->base.kind.traps || !B3Value_hasInt(move->base.child[2]))
        return;
    uint64_t count = (uint64_t)B3Value_asInt(move->base.child[2]);
    if (count > BulkThreshold)
        return;
    B3_RULE("MemoryMove of a few bytes");
    B3_check(!move->isGCSafe || !(count % 8), "a move that the collector may see is cut into bytes");
    struct { B3Value *value; int32_t offset; Width width; } loads[BulkThreshold / 8 + 3];
    uint32_t numLoads = 0;
    int32_t offset = 0;
    for (Width width = r->proc->usesSIMD && !move->isGCSafe ? Width128 : Width64;; width--) {
        uint32_t bytes = Width_bytes(width);
        for (; count >= bytes; count -= bytes, offset += (int32_t)bytes) {
            B3Value *load = insertMemory(r, forWidth[width].load, forWidth[width].type, 1, &move->base.child[1], offset, move->readRange);
            loads[numLoads++] = (typeof(*loads)){ load, offset, width };
        }
        if (width == Width8)
            break;
    }
    for (uint32_t i = 0; i < numLoads; i++)
        insertStore(r, loads[i].width, loads[i].value, loads[i].offset);
    B3Value_replaceWithNop(r->value);
    r->changed = true;
}

static void insertPattern(void *data, B3Value *v)
{
    B3ReduceStrength_insertValue(data, v);
}

/// The last store may lie over the one before it.
static void reduceMemoryFill(B3ReduceStrength *r)
{
    const B3BulkMemoryValue *fill = (const B3BulkMemoryValue *)r->value;
    if (fill->base.kind.traps || !B3Value_hasInt(fill->base.child[2]))
        return;
    uint32_t elementSize = Width_bytes(B3BulkMemoryValue_fillWidth(fill));
    uint64_t count = (uint64_t)B3Value_asInt(fill->base.child[2]);
    if (count > BulkThreshold / elementSize)
        return;
    B3_RULE("MemoryFill of a few bytes");
    int32_t byteCount = (int32_t)(count * elementSize);
    if (byteCount) {
        Width storeWidth = B3BulkMemoryValue_widestFillStoreWidth(fill, r->proc);
        while (Width_bytes(storeWidth) > (uint32_t)byteCount)
            storeWidth--;
        int32_t storeSize = (int32_t)Width_bytes(storeWidth), offset = 0;
        B3Value *pattern = B3BulkMemoryValue_splatFillPattern(fill, r->proc, storeWidth, insertPattern, r);
        for (; offset + storeSize <= byteCount; offset += storeSize)
            insertStore(r, storeWidth, pattern, offset);
        if (offset < byteCount) {
            B3_RULE("MemoryFill with an odd end");
            insertStore(r, storeWidth, pattern, byteCount - storeSize);
        }
    }
    B3Value_replaceWithNop(r->value);
    r->changed = true;
}

static void reduceCCall(B3ReduceStrength *r)
{
    if (r->value->type != B3_Double || B3Value_numChildren(r->value) != 3)
        return;
    B3Value *const *children = B3Value_children(r->value);
    if (!B3Value_isInt64(children[0], (int64_t)(uintptr_t)operationFModDouble) || children[1]->type != B3_Double || children[2]->type != B3_Double)
        return;
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_modConstant(r->proc, children[1], children[2])))
        B3_RULE("CCall(fmod) of constants");
}

void B3_reduceMemory(B3ReduceStrength *r)
{
    switch ((B3Opcode)r->value->kind.opcode) {
    B3_CASES_LOAD:
    B3_CASES_STORE:
        reduceLoadOrStore(r);
        return;
    case B3_MemoryMove:
        reduceMemoryMove(r);
        return;
    B3_CASES_MEMORY_FILL:
        reduceMemoryFill(r);
        return;
    case B3_CCall:
        reduceCCall(r);
        return;
    B3_CASES_CONSTANT:
    B3_CASES_ATOMIC:
    B3_CASES_COMPARE:
    B3_CASES_DIVISION:
    B3_CASES_BINARY:
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_Select:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_Fence:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Check:
    case B3_Upsilon:
    case B3_Phi:
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3_reduceMemory: another opcode");
}
