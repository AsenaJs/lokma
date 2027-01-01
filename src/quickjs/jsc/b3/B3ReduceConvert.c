/// JavaScriptCore: b3/B3ReduceStrength.cpp (BSD, two clauses). The rules of reduceStrength for conversions and for what has one operand of floating point, in the order of the source.
/// Written anew in C.
///
/// Two pairs have no rule on purpose, as there: FloatToDouble(DoubleToFloat(x)) loses digits, DoubleToFloat(FloatToDouble(x)) may change the bits of a NaN.
#include "B3ReduceStrength.h"

#define KIND(opcode) B3Kind_make(B3_##opcode)
#define IS(v, opcode) B3Value_is(v, B3_##opcode)

/// JSValue::int52ShiftAmount.
enum { int52ShiftAmount = 12 };

static void setChild(B3ReduceStrength *r, uint32_t i, B3Value *child)
{
    B3Value_children(r->value)[i] = child;
    r->changed = true;
}

/// Whether the only operand was a constant that `fold` knows.
static bool foldOperand(B3ReduceStrength *r, B3FoldUnary *fold)
{
    return B3ReduceStrength_replaceWithNewValue(r, fold(r->proc, r->value->child[0]));
}

static void replaceWithIntConstant(B3ReduceStrength *r, int64_t value)
{
    B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addIntConstant(r->proc, r->value->origin, r->value->type, value));
}

static bool isAtomicXchg(const B3Value *v)
{
    return v->kind.opcode >= B3_AtomicXchgAdd && v->kind.opcode <= B3_AtomicXchg;
}

static void reduceAbs(B3ReduceStrength *r)
{
    B3Value *input = r->value->child[0];
    if (foldOperand(r, B3Value_absConstant)) {
        B3_RULE("Abs(constant)");
        return;
    }
    if (IS(input, Abs)) {
        B3_RULE("Abs(Abs(x))");
        B3ReduceStrength_replaceWithIdentity(r, input);
        return;
    }
    if (IS(input, Neg)) {
        B3_RULE("Abs(Neg(x))");
        setChild(r, 0, input->child[0]);
        return;
    }
    if (IS(input, BitwiseCast)) {
        B3_RULE("Abs(BitwiseCast(x))");
        B3Value *mask = r->value->type == B3_Double ? B3ReduceStrength_insertInt64(r, INT64_MAX) : B3ReduceStrength_insertInt32(r, INT32_MAX);
        B3Value *bitAnd = B3ReduceStrength_insert2(r, KIND(BitAnd), input->child[0], mask);
        B3ReduceStrength_replaceWithIdentity(r, B3ReduceStrength_insert1(r, KIND(BitwiseCast), bitAnd));
    }
}

static void reduceRounding(B3ReduceStrength *r, B3FoldUnary *fold)
{
    if (foldOperand(r, fold)) {
        B3_RULE("Ceil, Floor, FTrunc of a constant");
        return;
    }
    if (B3Value_isRounded(r->value->child[0])) {
        B3_RULE("Ceil, Floor, FTrunc of what is rounded");
        B3ReduceStrength_replaceWithIdentity(r, r->value->child[0]);
    }
}

static void reduceBitwiseCast(B3ReduceStrength *r)
{
    if (foldOperand(r, B3Value_bitwiseCastConstant)) {
        B3_RULE("BitwiseCast(constant)");
        return;
    }
    if (IS(r->value->child[0], BitwiseCast)) {
        B3_RULE("BitwiseCast(BitwiseCast(x))");
        B3ReduceStrength_replaceWithIdentity(r, r->value->child[0]->child[0]);
    }
}

/// BitAnd(input, constant) of 32 bits below the value.
static bool isMasked(const B3Value *v, B3Value **input, int32_t *mask)
{
    if (!IS(v, BitAnd) || !B3Value_hasInt32(v->child[1]))
        return false;
    *input = v->child[0];
    *mask = B3Value_asInt32(v->child[1]);
    return true;
}

static void reduceSExt8(B3ReduceStrength *r)
{
    B3Value *v = r->value, *input;
    int32_t mask;
    if (B3Value_hasInt32(v->child[0])) {
        B3_RULE("SExt8(constant)");
        replaceWithIntConstant(r, (int8_t)B3Value_asInt32(v->child[0]));
        return;
    }
    if (IS(v->child[0], SExt8) || IS(v->child[0], SExt16)) {
        B3_RULE("SExt8(SExt8 or SExt16)");
        setChild(r, 0, v->child[0]->child[0]);
    }
    if (isMasked(v->child[0], &input, &mask)) {
        if ((mask & 0xff) == 0xff) {
            B3_RULE("SExt8(BitAnd) that keeps 8 bits");
            setChild(r, 0, input);
            return;
        }
        if (!(mask & 0x80)) {
            B3_RULE("SExt8(BitAnd) without the sign");
            B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), input, B3ReduceStrength_insertInt32(r, mask & 0x7f));
            return;
        }
    }
    if (!r->proc->hasQuirks && isAtomicXchg(v->child[0]) && ((const B3MemoryValue *)v->child[0])->accessWidth == Width8) {
        B3_RULE("SExt8(AtomicXchg)");
        B3ReduceStrength_replaceWithIdentity(r, v->child[0]);
    }
}

static void reduceSExt16(B3ReduceStrength *r)
{
    B3Value *v = r->value, *input;
    int32_t mask;
    if (B3Value_hasInt32(v->child[0])) {
        B3_RULE("SExt16(constant)");
        replaceWithIntConstant(r, (int16_t)B3Value_asInt32(v->child[0]));
        return;
    }
    if (IS(v->child[0], SExt16)) {
        B3_RULE("SExt16(SExt16)");
        setChild(r, 0, v->child[0]->child[0]);
    }
    if (IS(v->child[0], SExt8)) {
        B3_RULE("SExt16(SExt8)");
        B3ReduceStrength_replaceWithIdentity(r, v->child[0]);
        return;
    }
    if (isMasked(v->child[0], &input, &mask)) {
        if ((mask & 0xffff) == 0xffff) {
            B3_RULE("SExt16(BitAnd) that keeps 16 bits");
            setChild(r, 0, input);
            return;
        }
        if (!(mask & 0x8000)) {
            B3_RULE("SExt16(BitAnd) without the sign");
            B3ReduceStrength_replaceWithNew2(r, KIND(BitAnd), input, B3ReduceStrength_insertInt32(r, mask & 0x7fff));
            return;
        }
    }
    if (!r->proc->hasQuirks && isAtomicXchg(v->child[0]) && ((const B3MemoryValue *)v->child[0])->accessWidth == Width16) {
        B3_RULE("SExt16(AtomicXchg)");
        B3ReduceStrength_replaceWithIdentity(r, v->child[0]);
    }
}

static void replaceWithMaskedZExt32(B3ReduceStrength *r, B3Value *input, int32_t mask)
{
    B3Value *constant = B3ReduceStrength_insertInt32(r, mask);
    B3ReduceStrength_replaceWithNew1(r, KIND(ZExt32), B3ReduceStrength_insert2(r, KIND(BitAnd), input, constant));
}

static void reduceSExt8To64(B3ReduceStrength *r)
{
    B3Value *v = r->value, *input;
    int32_t mask;
    if (B3Value_hasInt32(v->child[0])) {
        B3_RULE("SExt8To64(constant)");
        replaceWithIntConstant(r, (int8_t)B3Value_asInt32(v->child[0]));
        return;
    }
    if (IS(v->child[0], SExt8) || IS(v->child[0], SExt16)) {
        B3_RULE("SExt8To64(SExt8 or SExt16)");
        setChild(r, 0, v->child[0]->child[0]);
    }
    if (isMasked(v->child[0], &input, &mask)) {
        if ((mask & 0xff) == 0xff) {
            B3_RULE("SExt8To64(BitAnd) that keeps 8 bits");
            setChild(r, 0, input);
            return;
        }
        if (!(mask & 0x80)) {
            B3_RULE("SExt8To64(BitAnd) without the sign");
            replaceWithMaskedZExt32(r, input, mask & 0x7f);
        }
    }
}

static void reduceSExt16To64(B3ReduceStrength *r)
{
    B3Value *v = r->value, *input;
    int32_t mask;
    if (B3Value_hasInt32(v->child[0])) {
        B3_RULE("SExt16To64(constant)");
        replaceWithIntConstant(r, (int16_t)B3Value_asInt32(v->child[0]));
        return;
    }
    if (IS(v->child[0], SExt16)) {
        B3_RULE("SExt16To64(SExt16)");
        setChild(r, 0, v->child[0]->child[0]);
    }
    if (IS(v->child[0], SExt8)) {
        B3_RULE("SExt16To64(SExt8)");
        B3ReduceStrength_replaceWithNew1(r, KIND(SExt8To64), v->child[0]);
        return;
    }
    if (isMasked(v->child[0], &input, &mask)) {
        if ((mask & 0xffff) == 0xffff) {
            B3_RULE("SExt16To64(BitAnd) that keeps 16 bits");
            setChild(r, 0, input);
            return;
        }
        if (!(mask & 0x8000)) {
            B3_RULE("SExt16To64(BitAnd) without the sign");
            replaceWithMaskedZExt32(r, input, mask & 0x7fff);
        }
    }
}

static void reduceSExt32(B3ReduceStrength *r)
{
    B3Value *child = r->value->child[0], *input;
    int32_t mask;
    if (B3Value_hasInt32(child)) {
        B3_RULE("SExt32(constant)");
        replaceWithIntConstant(r, B3Value_asInt32(child));
        return;
    }
    if (isMasked(child, &input, &mask) && mask >= 0) {
        B3_RULE("SExt32(BitAnd) without the sign");
        B3ReduceStrength_replaceWithNew1(r, KIND(ZExt32), child);
        return;
    }
    if (IS(child, SExt8)) {
        B3_RULE("SExt32(SExt8)");
        B3ReduceStrength_replaceWithNew1(r, KIND(SExt8To64), child->child[0]);
        return;
    }
    if (IS(child, SExt16)) {
        B3_RULE("SExt32(SExt16)");
        B3ReduceStrength_replaceWithNew1(r, KIND(SExt16To64), child->child[0]);
    }
}

enum { maxShiftedInt52TreeDepth = 4, maxShiftedInt52TreeNodes = 8 };

typedef struct ShiftedInt52Tree { const B3Value *visited[maxShiftedInt52TreeNodes]; uint32_t size; } ShiftedInt52Tree;

/// An Int52 as FTL has it: the lowest 12 bits are zero.
static bool isShiftedInt52(int64_t value)
{
    return !(value & ((INT64_C(1) << int52ShiftAmount) - 1));
}

/// When the low 12 bits of every leaf of a tree of Add and Sub are zero, so are those of every sum in it, and the bits 12 to 43 of the sum are the sum of the leaves' bits 12 to 43 in 32
/// bits.
static bool canTruncateShiftedInt52(const B3Value *v, unsigned depth, ShiftedInt52Tree *tree)
{
    if (B3Value_hasInt64(v))
        return isShiftedInt52(B3Value_asInt64(v));
    if (IS(v, Shl))
        return B3Value_isInt32(v->child[1], int52ShiftAmount) && IS(v->child[0], SExt32);
    if ((!IS(v, Add) && !IS(v, Sub)) || !depth)
        return false;
    for (uint32_t i = 0; i < tree->size; i++) {
        if (tree->visited[i] == v)
            return true;
    }
    if (tree->size >= maxShiftedInt52TreeNodes)
        return false;
    if (!canTruncateShiftedInt52(v->child[0], depth - 1, tree) || !canTruncateShiftedInt52(v->child[1], depth - 1, tree))
        return false;
    if (tree->size >= maxShiftedInt52TreeNodes)
        return false;
    tree->visited[tree->size++] = v;
    return true;
}

typedef struct TruncatedInt52 { const B3Value *original; B3Value *truncated; } TruncatedInt52;
typedef Vector(TruncatedInt52) TruncatedInt52s;

static B3Value *truncateShiftedInt52(B3ReduceStrength *r, const B3Value *v, TruncatedInt52s *memo)
{
    if (IS(v, Shl))
        return v->child[0]->child[0];
    Vector_for(memo, i) {
        if (memo->data[i].original == v)
            return memo->data[i].truncated;
    }
    B3Value *result;
    if (B3Value_hasInt64(v))
        result = B3Procedure_addInt32Constant(r->proc, v->origin, (int32_t)(B3Value_asInt64(v) >> int52ShiftAmount));
    else {
        B3Value *children[2];
        children[0] = truncateShiftedInt52(r, v->child[0], memo);
        children[1] = truncateShiftedInt52(r, v->child[1], memo);
        result = B3Procedure_add(r->proc, B3Kind_make(v->kind.opcode), B3_Int32, v->origin, 2, children);
    }
    B3ReduceStrength_insertValue(r, result);
    TruncatedInt52 entry = { v, result };
    Vector_append(&r->temporary, memo, entry);
    return result;
}

/// Trunc(SShr(x, constant)). True when nothing more is asked, whether a rule fitted or not.
static bool reduceTruncOfSShr(B3ReduceStrength *r, B3Value *sshr)
{
    B3Value *shifted = sshr->child[0];
    int32_t shiftAmount = B3Value_asInt32(sshr->child[1]);
    if (IS(shifted, Shl) && B3Value_hasInt32(shifted->child[1]) && IS(shifted->child[0], SExt32)) {
        unsigned shlAmount = (unsigned)B3Value_asInt32(shifted->child[1]) & 63, sshrAmount = (unsigned)shiftAmount & 63;
        if (shlAmount == sshrAmount && sshrAmount <= 32) {
            B3_RULE("Trunc(SShr(Shl(SExt32(x), c), c))");
            B3ReduceStrength_replaceWithIdentity(r, shifted->child[0]->child[0]);
            return true;
        }
    }
    if (shiftAmount != int52ShiftAmount)
        return false;
    ShiftedInt52Tree tree = { .size = 0 };
    if (canTruncateShiftedInt52(shifted, maxShiftedInt52TreeDepth, &tree)) {
        B3_RULE("Int52 to Int32 of a tree of Int32");
        TruncatedInt52s memo = { 0 };
        B3ReduceStrength_replaceWithIdentity(r, truncateShiftedInt52(r, shifted, &memo));
        return true;
    }
    if (IS(shifted, Add) && B3Value_hasInt64(shifted->child[1]) && isShiftedInt52(B3Value_asInt64(shifted->child[1]))) {
        B3_RULE("Int52 to Int32 of Add(x, constant)");
        B3Value *children[2] = { shifted->child[0], sshr->child[1] };
        B3Value *rest = B3ReduceStrength_insertValue(r, B3Procedure_add(r->proc, KIND(SShr), B3_Int64, sshr->origin, 2, children));
        B3Value *left = B3ReduceStrength_insert1(r, KIND(Trunc), rest);
        B3Value *right = B3ReduceStrength_insertInt32(r, (int32_t)(B3Value_asInt64(shifted->child[1]) >> int52ShiftAmount));
        B3ReduceStrength_replaceWithNew2(r, KIND(Add), right, left);
    }
    return true;
}

static void reduceTrunc(B3ReduceStrength *r)
{
    B3Value *child = r->value->child[0];
    if (B3Value_hasInt64(child)) {
        B3_RULE("Trunc(Const64)");
        replaceWithIntConstant(r, (int32_t)B3Value_asInt64(child));
        return;
    }
    if (B3Value_hasDouble(child)) {
        B3_RULE("Trunc(ConstDouble)");
        B3ConstValue low = { .i32 = (int32_t)B3Value_asInt64(child) };
        B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addFloatConstant(r->proc, r->value->origin, low.f32));
        return;
    }
    if (IS(child, SExt32) || IS(child, ZExt32)) {
        B3_RULE("Trunc(SExt32 or ZExt32)");
        B3ReduceStrength_replaceWithIdentity(r, child->child[0]);
        return;
    }
    if (IS(child, SExt8To64)) {
        B3_RULE("Trunc(SExt8To64)");
        B3ReduceStrength_replaceWithNew1(r, KIND(SExt8), child->child[0]);
        return;
    }
    if (IS(child, SExt16To64)) {
        B3_RULE("Trunc(SExt16To64)");
        B3ReduceStrength_replaceWithNew1(r, KIND(SExt16), child->child[0]);
        return;
    }
    if (IS(child, SShr) && B3Value_hasInt32(child->child[1]) && reduceTruncOfSShr(r, child))
        return;
    if ((IS(child, Add) || IS(child, Sub) || IS(child, BitOr) || IS(child, BitXor)) && B3Value_hasInt64(child->child[1]) && !(uint32_t)B3Value_asInt64(child->child[1])) {
        B3_RULE("Trunc of a constant above 32 bits");
        setChild(r, 0, child->child[0]);
    }
}

void B3_reduceConvert(B3ReduceStrength *r)
{
    B3Value *v = r->value;
    switch ((B3Opcode)v->kind.opcode) {
    case B3_PurifyNaN:
        if (foldOperand(r, B3Value_purifyNaNConstant)) {
            B3_RULE("PurifyNaN(constant)");
            return;
        }
        if (IS(v->child[0], PurifyNaN)) {
            B3_RULE("PurifyNaN(PurifyNaN(x))");
            B3ReduceStrength_replaceWithIdentity(r, v->child[0]);
        }
        return;
    case B3_FMax:
        if (B3ReduceStrength_replaceWithNewValue(r, B3Value_fMaxConstant(r->proc, v->child[0], v->child[1])))
            B3_RULE("FMax of constants");
        return;
    case B3_FMin:
        if (B3ReduceStrength_replaceWithNewValue(r, B3Value_fMinConstant(r->proc, v->child[0], v->child[1])))
            B3_RULE("FMin of constants");
        return;
    case B3_Abs:
        reduceAbs(r);
        return;
    case B3_Ceil:
        reduceRounding(r, B3Value_ceilConstant);
        return;
    case B3_FTrunc:
        reduceRounding(r, B3Value_fTruncConstant);
        return;
    case B3_Floor:
        reduceRounding(r, B3Value_floorConstant);
        return;
    case B3_Sqrt:
        if (foldOperand(r, B3Value_sqrtConstant))
            B3_RULE("Sqrt(constant)");
        return;
    case B3_BitwiseCast:
        reduceBitwiseCast(r);
        return;
    case B3_SExt8:
        reduceSExt8(r);
        return;
    case B3_SExt16:
        reduceSExt16(r);
        return;
    case B3_SExt8To64:
        reduceSExt8To64(r);
        return;
    case B3_SExt16To64:
        reduceSExt16To64(r);
        return;
    case B3_SExt32:
        reduceSExt32(r);
        return;
    case B3_ZExt32:
        if (B3Value_hasInt32(v->child[0])) {
            B3_RULE("ZExt32(constant)");
            replaceWithIntConstant(r, (uint32_t)B3Value_asInt32(v->child[0]));
        }
        return;
    case B3_Trunc:
        reduceTrunc(r);
        return;
    case B3_IToD:
        if (foldOperand(r, B3Value_iToDConstant))
            B3_RULE("IToD(constant)");
        return;
    case B3_IToF:
        if (foldOperand(r, B3Value_iToFConstant))
            B3_RULE("IToF(constant)");
        return;
    case B3_FloatToDouble:
        if (foldOperand(r, B3Value_floatToDoubleConstant))
            B3_RULE("FloatToDouble(constant)");
        return;
    case B3_DoubleToFloat:
        if (foldOperand(r, B3Value_doubleToFloatConstant))
            B3_RULE("DoubleToFloat(constant)");
        return;
    B3_CASES_CONSTANT:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_COMPARE:
    B3_CASES_DIVISION:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    case B3_Nop:
    case B3_Identity:
    case B3_Opaque:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_Add:
    case B3_Sub:
    case B3_Mul:
    case B3_MulHigh:
    case B3_UMulHigh:
    case B3_Neg:
    case B3_BitAnd:
    case B3_BitOr:
    case B3_BitXor:
    case B3_Shl:
    case B3_SShr:
    case B3_ZShr:
    case B3_RotR:
    case B3_RotL:
    case B3_Clz:
    case B3_Select:
    case B3_Depend:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_MemoryMove:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Check:
    case B3_Upsilon:
    case B3_Phi:
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3_reduceConvert: another opcode");
}
