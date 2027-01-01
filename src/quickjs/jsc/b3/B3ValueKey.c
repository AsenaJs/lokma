/// JavaScriptCore: b3/B3ValueKey.cpp, B3ValueKey.h, B3Value.cpp (key) (BSD, two clauses). When two pure values are the same, written anew in C.
#include "B3Internal.h"

static B3ValueKey empty(void)
{
    return (B3ValueKey){ .kind = B3Kind_make(B3_Oops), .type = B3_Void };
}

static B3ValueKey withChildren(const B3Value *v, uint32_t count)
{
    B3ValueKey k = { .kind = v->kind, .type = v->type };
    B3Value *const *c = B3Value_children((B3Value *)v);
    for (uint32_t i = 0; i < count; i++)
        k.child[i] = c[i]->index;
    return k;
}

B3ValueKey B3Value_key(const B3Value *v)
{
    B3ValueKey k = withChildren(v, 0);
    switch ((B3Opcode)v->kind.opcode) {
    case B3_FramePointer:
    case B3_BottomTuple:
        return k;
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    case B3_Check:
        return withChildren(v, 1);
    B3_CASES_BINARY:
    B3_CASES_DIVISION:
    B3_CASES_COMPARE:
    B3_CASES_CHECK_MATH:
        return withChildren(v, 2);
    case B3_Select:
        return withChildren(v, 3);
    case B3_Const32:
        k.bits[0] = (uint64_t)(int64_t)((const B3ConstValue *)v)->i32;
        return k;
    case B3_ConstFloat:
        memcpy(&k.bits[0], &((const B3ConstValue *)v)->f32, sizeof(float));
        return k;
    case B3_Const64:
    case B3_ConstDouble:
        k.bits[0] = ((const B3ConstValue *)v)->bits;
        return k;
    case B3_Const128:
        memcpy(k.bits, ((const B3ConstValue *)v)->v128, sizeof k.bits);
        return k;
    case B3_ArgumentReg:
        k.bits[0] = ((const B3ArgumentRegValue *)v)->reg;
        return k;
    case B3_SlotBase:
        k.bits[0] = ((const B3SlotBaseValue *)v)->slot->index;
        return k;
    case B3_Extract:
        k = withChildren(v, 1);
        k.bits[0] = (uint64_t)(int64_t)((const B3ExtractValue *)v)->index;
        return k;
    B3_CASES_VECTOR:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_TERMINAL:
    case B3_MemoryMove:
    case B3_Nop:
    case B3_Set:
    case B3_Get:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Upsilon:
    case B3_Phi:
        return empty();
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3Value_key");
}

uint64_t B3ValueKey_hash(const B3ValueKey *k)
{
    uint64_t h = k->kind.opcode | (uint64_t)k->kind.isChill << 8 | (uint64_t)k->kind.traps << 9 | (uint64_t)k->kind.isCloningForbidden << 10 | (uint64_t)k->type << 16;
    for (int i = 0; i < 3; i++)
        h = (h ^ k->child[i]) * UINT64_C(0x9e3779b97f4a7c15);
    for (int i = 0; i < 2; i++)
        h = (h ^ k->bits[i]) * UINT64_C(0x9e3779b97f4a7c15);
    return h;
}
