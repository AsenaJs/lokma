/// JavaScriptCore: b3/B3BulkMemoryValue.cpp (BSD, two clauses). The pattern of a MemoryFill for stores that are wider than one element, written anew in C.
#include "B3BulkMemoryValue.h"

/// SIMDLane::i8x16, i16x8, i32x4, i64x2.
enum { SIMDLane_i8x16 = 1 };

Width B3BulkMemoryValue_fillWidth(const B3BulkMemoryValue *v)
{
    B3_check(v->base.kind.opcode >= B3_MemoryFill8 && v->base.kind.opcode <= B3_MemoryFill128, "the element of something that fills nothing");
    return (Width)(v->base.kind.opcode - B3_MemoryFill8);
}

Width B3BulkMemoryValue_widestFillStoreWidth(const B3BulkMemoryValue *v, const B3Procedure *p)
{
    return B3BulkMemoryValue_fillWidth(v) == Width128 || (p->usesSIMD && !v->isGCSafe) ? Width128 : Width64;
}

B3Value *B3BulkMemoryValue_splatFillPattern(const B3BulkMemoryValue *v, B3Procedure *p, Width storeWidth, void (*insert)(void *data, B3Value *v), void *data)
{
    Width elementWidth = B3BulkMemoryValue_fillWidth(v);
    B3Value *pattern = v->base.child[1];
    B3Origin origin = v->base.origin;
    B3_check(storeWidth >= elementWidth, "a store that is narrower than the pattern");
    if (storeWidth == elementWidth)
        return pattern;

#define ADD(value_) ({ B3Value *added_ = (value_); insert(data, added_); added_; })
#define ADD2(opcode, a, b) ADD(B3Procedure_add(p, B3Kind_make(opcode), (a)->type, origin, 2, (B3Value *[]){ a, b }))
    uint64_t elementMask = UINT64_MAX >> (64 - 8 * Width_bytes(elementWidth)), multiplier = UINT64_MAX / elementMask;
    B3Type wide = storeWidth == Width64 ? B3_Int64 : B3_Int32;
    if (pattern->kind.opcode == B3_Const32 || pattern->kind.opcode == B3_Const64) {
        const B3ConstValue *constant = (const B3ConstValue *)pattern;
        uint64_t splat = ((pattern->kind.opcode == B3_Const32 ? (uint32_t)constant->i32 : (uint64_t)constant->i64) & elementMask) * multiplier;
        if (storeWidth < Width128)
            return ADD(B3Procedure_addIntConstant(p, origin, wide, (int64_t)splat));
        B3Value *vector = B3Procedure_add(p, B3Kind_make(B3_Const128), B3_V128, origin, 0, NULL);
        ((B3ConstValue *)vector)->v128[0] = splat;
        ((B3ConstValue *)vector)->v128[1] = splat;
        return ADD(vector);
    }
    if (storeWidth == Width128) {
        B3Value *vector = B3Procedure_add(p, B3Kind_make(B3_VectorSplat), B3_V128, origin, 1, &pattern);
        ((B3SIMDValue *)vector)->lane = SIMDLane_i8x16 + elementWidth;
        return ADD(vector);
    }

    B3_check(pattern->type == B3_Int32, "the pattern of a MemoryFill");
    B3Value *element = pattern;
    if (elementWidth < Width32) {
        B3Value *mask = ADD(B3Procedure_addInt32Constant(p, origin, (int32_t)elementMask));
        element = ADD2(B3_BitAnd, pattern, mask);
    }
    if (storeWidth == Width64)
        element = ADD(B3Procedure_add(p, B3Kind_make(B3_ZExt32), B3_Int64, origin, 1, &element));
    B3Value *factor = ADD(B3Procedure_addIntConstant(p, origin, wide, (int64_t)multiplier));
    return ADD2(B3_Mul, element, factor);
#undef ADD2
#undef ADD
}

B3Opcode B3Opcode_storeOfWidth(Width width)
{
    switch (width) {
    case Width8:
        return B3_Store8;
    case Width16:
        return B3_Store16;
    case Width32:
    case Width64:
    case Width128:
        return B3_Store;
    }
    B3_unreachable("a store of this width");
}
