/// JavaScriptCore: b3/B3Validate.cpp (BSD, two clauses). The rules of a procedure, in the order of that file, written anew in C.
#include "B3Internal.h"

typedef struct Validater {
    B3Procedure *p;
    const char *dumpBefore;
    Dominators *dominators;
    /// By the number of a value.
    B3BasicBlock **owner;
    uint32_t *place;
} Validater;

static void toErrorOutput(void *data, const char *text)
{
    fputs(text, data);
}

_Noreturn static void fail(const Validater *val, const char *condition, int line, const B3Value *v, const B3BasicBlock *block)
{
    B3Printer out = { toErrorOutput, stderr };
    fprintf(stderr, "B3 VALIDATION FAILURE\n    %s (B3Validate.c:%d)\n    At ", condition, line);
    if (v)
        B3Value_dump(v, &out);
    if (block)
        fprintf(stderr, "#%u", block->index);
    fprintf(stderr, "\n    After %s\n", val->p->lastPhaseName);
    if (val->dumpBefore)
        fprintf(stderr, "Before %s:\n%s", val->p->lastPhaseName, val->dumpBefore);
    fputs("At time of failure:\n", stderr);
    B3Procedure_dump(val->p, toErrorOutput, stderr);
    abort();
}

#define VALIDATE(condition) ((condition) ? (void)0 : fail(val, #condition, __LINE__, v, NULL))
#define VALIDATE_BLOCK(condition) ((condition) ? (void)0 : fail(val, #condition, __LINE__, NULL, block))
#define VALIDATE_ALL(condition) ((condition) ? (void)0 : fail(val, #condition, __LINE__, NULL, NULL))

static bool isNumeric(B3Type type) { return type >= B3_Int32 && type <= B3_V128; }
static bool isInProcedure(const Validater *val, const B3Value *v) { return v->index < val->p->values.size && val->p->values.data[v->index] == v; }

typedef enum ConstraintRole { ConstraintRole_Use, ConstraintRole_Def } ConstraintRole;

static void validateConstraint(const Validater *val, const B3Value *v, B3Type type, B3ValueRep rep, ConstraintRole role)
{
    switch ((B3ValueRepKind)rep.kind) {
    case B3ValueRep_WarmAny:
    case B3ValueRep_SomeRegister:
    case B3ValueRep_StackArgument:
        return;
    case B3ValueRep_LateColdAny:
    case B3ValueRep_ColdAny:
        VALIDATE(role == ConstraintRole_Use);
        return;
    case B3ValueRep_SomeRegisterWithClobber:
        VALIDATE(role == ConstraintRole_Use);
        VALIDATE(v->kind.opcode == B3_Patchpoint);
        return;
    case B3ValueRep_SomeLateRegister:
        VALIDATE(B3Type_isInt(type));
        return;
    case B3ValueRep_SomeEarlyRegister:
        VALIDATE(role == ConstraintRole_Def);
        return;
    case B3ValueRep_LateRegister:
        VALIDATE(role == ConstraintRole_Use);
        [[fallthrough]];
    case B3ValueRep_Register:
        VALIDATE(B3Reg_name(rep.reg));
        if (rep.reg < firstFPRIndex)
            VALIDATE(B3Type_isInt(type));
        else
            VALIDATE(B3Type_isFloat(type) || type == B3_V128);
        return;
    case B3ValueRep_Constant:
    case B3ValueRep_Stack:
        VALIDATE(!"a place that only the result of the compiler may name");
        return;
    }
}

static void validateStackmap(const Validater *val, const B3Value *v)
{
    const B3StackmapValue *stackmap = (const B3StackmapValue *)v;
    VALIDATE(v->list.size >= stackmap->reps.size);
    Vector_for(&v->list, i)
        validateConstraint(val, v, v->list.data[i]->type, B3StackmapValue_rep(stackmap, i), ConstraintRole_Use);
}

static void validatePatchpointResult(const Validater *val, const B3Value *v)
{
    const B3PatchpointValue *patch = (const B3PatchpointValue *)v;
    if (v->type == B3_Void) {
        VALIDATE(patch->resultConstraints.size == 1);
        VALIDATE(patch->resultConstraints.data[0].kind == B3ValueRep_WarmAny);
        return;
    }
    if (isNumeric(v->type)) {
        VALIDATE(patch->resultConstraints.size == 1);
        validateConstraint(val, v, v->type, patch->resultConstraints.data[0], ConstraintRole_Def);
        return;
    }
    uint32_t tuple = v->type & ~B3_Tuple;
    VALIDATE(B3Type_isTuple(v->type) && tuple < val->p->tuples.size);
    VALIDATE(patch->resultConstraints.size == val->p->tuples.data[tuple].count);
    Vector_for(&patch->resultConstraints, i)
        validateConstraint(val, v, val->p->tuples.data[tuple].types[i], patch->resultConstraints.data[i], ConstraintRole_Def);
}

static B3Type accessType(const B3Value *v)
{
    return B3Opcode_isLoad(v->kind.opcode) ? v->type : v->child[0]->type;
}

static void validateFence(const Validater *val, const B3Value *v)
{
    const B3MemoryValue *memory = (const B3MemoryValue *)v;
    if (memory->fenceRange.begin != memory->fenceRange.end)
        VALIDATE(B3Type_isInt(accessType(v)));
}

static void validateAtomic(const Validater *val, const B3Value *v)
{
    VALIDATE(((const B3MemoryValue *)v)->accessWidth <= Width64);
    VALIDATE((((const B3MemoryValue *)v)->accessWidth == Width64 ? B3_Int64 : B3_Int32) == accessType(v));
}

static void validateStackAccess(const Validater *val, const B3Value *v)
{
    const B3Value *base = v->child[v->shape - 1];
    if (base->kind.opcode != B3_SlotBase)
        return;
    const AirStackSlot *slot = ((const B3SlotBaseValue *)base)->slot;
    VALIDATE(slot);
    VALIDATE(((const B3MemoryValue *)v)->offset >= 0);
    const B3MemoryValue *memory = (const B3MemoryValue *)v;
    Width width;
    switch (v->kind.opcode) {
    case B3_Load8Z: case B3_Load8S: case B3_Store8:
        width = Width8;
        break;
    case B3_Load16Z: case B3_Load16S: case B3_Store16:
        width = Width16;
        break;
    B3_CASES_ATOMIC:
        VALIDATE(memory->accessWidth <= Width64);
        width = memory->accessWidth;
        break;
    default:
        width = B3Type_width(accessType(v));
        break;
    }
    VALIDATE((uint64_t)memory->offset + (1u << width) <= slot->byteSize);
}

static void validateVector(const Validater *val, const B3Value *v)
{
    static const B3Type scalar[] = { B3_Void, B3_Int32, B3_Int32, B3_Int32, B3_Int64, B3_Float, B3_Double };
    static const uint8_t lanes[] = { 0, 16, 8, 4, 2, 4, 2 };
    const B3SIMDValue *simd = (const B3SIMDValue *)v;
    VALIDATE(simd->lane < sizeof lanes && simd->signMode <= 2);
    enum { Whole, I8x16, I16x8, I32x4, I64x2, F32x4, F64x2 };
    unsigned lane = simd->lane;
    bool integral = lane >= I8x16 && lane <= I64x2;
    bool floating = lane == F32x4 || lane == F64x2;
    switch (v->kind.opcode) {
    case B3_VectorPopcnt: case B3_VectorSwizzle: case B3_VectorRelaxedSwizzle:
        VALIDATE(lane == I8x16);
        break;
    case B3_VectorMulSat:
        VALIDATE(lane == I16x8);
        break;
    case B3_VectorReverse:
        VALIDATE(simd->immediate == 2 || simd->immediate == 4 || simd->immediate == 8);
        break;
    case B3_VectorRelaxedMAdd: case B3_VectorRelaxedNMAdd: case B3_VectorRelaxedMin: case B3_VectorRelaxedMax:
        VALIDATE(!simd->signMode);
        [[fallthrough]];
    case B3_VectorCeil: case B3_VectorFloor: case B3_VectorTrunc: case B3_VectorTruncSat:
    case B3_VectorRelaxedTruncSat: case B3_VectorNearest: case B3_VectorSqrt:
    case B3_VectorPmin: case B3_VectorPmax: case B3_VectorDiv:
        VALIDATE(floating);
        break;
    case B3_VectorConvert: case B3_VectorConvertLow: case B3_VectorDotProduct:
        VALIDATE(lane == I32x4);
        break;
    case B3_VectorMulHigh: case B3_VectorMulLow:
        VALIDATE(lane != I8x16);
        [[fallthrough]];
    case B3_VectorExtendLow: case B3_VectorExtendHigh: case B3_VectorExtaddPairwise: case B3_VectorNarrow:
        VALIDATE(integral && simd->signMode);
        break;
    case B3_VectorPromote: case B3_VectorDemote:
        VALIDATE(lane == (v->kind.opcode == B3_VectorPromote ? F32x4 : F64x2));
        break;
    case B3_VectorAvgRound:
        VALIDATE(lane == I8x16 || lane == I16x8);
        break;
    case B3_VectorShr:
        VALIDATE(simd->signMode);
        break;
    case B3_VectorBitwiseSelect:
        VALIDATE(lane == Whole && !simd->signMode);
        break;
    case B3_VectorRelaxedLaneSelect:
        VALIDATE(integral && !simd->signMode);
        break;
    case B3_VectorRelaxedQ15Mulr: case B3_VectorRelaxedDotI8x16I7x16: case B3_VectorRelaxedDotI8x16I7x16Add:
        VALIDATE(lane == (v->kind.opcode == B3_VectorRelaxedDotI8x16I7x16Add ? I32x4 : I16x8));
        VALIDATE(simd->signMode == 1);
        break;
    }
    uint32_t count = B3Value_numChildren(v);
    B3Value *const *child = B3Value_children((B3Value *)v);
    B3Type result = B3_V128, first = B3_V128, second = B3_V128;
    uint32_t expected = 2;
    switch (v->kind.opcode) {
    case B3_VectorSplat:
        VALIDATE(simd->lane);
        first = scalar[simd->lane];
        expected = 1;
        break;
    case B3_VectorExtractLane:
        VALIDATE(simd->immediate < lanes[simd->lane]);
        result = scalar[simd->lane];
        expected = 1;
        break;
    case B3_VectorReplaceLane:
        VALIDATE(simd->immediate < lanes[simd->lane]);
        second = scalar[simd->lane];
        break;
    case B3_VectorMulByElement:
        VALIDATE(floating);
        VALIDATE(simd->immediate < lanes[simd->lane]);
        break;
    case B3_VectorDupElement:
        VALIDATE(simd->immediate < lanes[simd->lane]);
        [[fallthrough]];
    case B3_VectorNot: case B3_VectorAbs: case B3_VectorNeg: case B3_VectorPopcnt:
    case B3_VectorCeil: case B3_VectorFloor: case B3_VectorTrunc: case B3_VectorTruncSat:
    case B3_VectorRelaxedTruncSat: case B3_VectorNearest: case B3_VectorSqrt:
    case B3_VectorConvert: case B3_VectorConvertLow: case B3_VectorExtendLow: case B3_VectorExtendHigh:
    case B3_VectorExtaddPairwise: case B3_VectorPromote: case B3_VectorDemote: case B3_VectorReverse:
        expected = 1;
        break;
    case B3_VectorAnyTrue: case B3_VectorAllTrue: case B3_VectorBitmask:
        VALIDATE(v->kind.opcode == B3_VectorAnyTrue ? lane == Whole : integral);
        VALIDATE(B3Type_isInt(v->type));
        result = v->type;
        expected = 1;
        break;
    case B3_VectorShl: case B3_VectorShr:
        second = B3_Int32;
        break;
    case B3_VectorSwizzle:
        expected = count == 3 ? 3 : 2;
        break;
    case B3_VectorBitwiseSelect: case B3_VectorRelaxedMAdd: case B3_VectorRelaxedNMAdd:
    case B3_VectorRelaxedLaneSelect: case B3_VectorRelaxedDotI8x16I7x16Add:
        expected = 3;
        break;
    }
    VALIDATE(count == expected);
    VALIDATE(v->type == result);
    VALIDATE(child[0]->type == first);
    VALIDATE(count < 2 || child[1]->type == second);
    VALIDATE(count < 3 || child[2]->type == B3_V128);
}

static int byCase(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static void validateSwitch(const Validater *val, const B3Value *v)
{
    const B3SwitchValue *cases = (const B3SwitchValue *)v;
    uint32_t count = cases->values.size;
    VALIDATE(val->owner[v->index]->successors.size == count + 1);
    if (count < 2)
        return;
    int64_t *sorted = Arena_allocate(val->p->arena, count * sizeof *sorted);
    memcpy(sorted, cases->values.data, count * sizeof *sorted);
    qsort(sorted, count, sizeof *sorted, byCase);
    for (uint32_t i = 1; i < count; i++)
        VALIDATE(sorted[i - 1] != sorted[i]);
}

static void validateValue(const Validater *val, const B3Value *v)
{
    uint32_t numChildren = B3Value_numChildren(v), numSuccessors = val->owner[v->index]->successors.size;
    B3Value *const *child = B3Value_children((B3Value *)v);
    VALIDATE(!v->kind.isCloningForbidden || v->kind.opcode == B3_Patchpoint);
    VALIDATE(!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod);
    VALIDATE(!v->kind.traps || B3Opcode_isMemory(v->kind.opcode) || v->kind.opcode == B3_MemoryMove
        || (v->kind.opcode >= B3_MemoryFill8 && v->kind.opcode <= B3_MemoryFill128));
    B3Type type = v->type;
    for (uint32_t i = 0; i < numChildren; i++)
        VALIDATE(child[i]->type != B3_Void);

    switch ((B3Opcode)v->kind.opcode) {
    case B3_Nop:
    case B3_Fence:
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        break;
    case B3_Identity:
    case B3_Opaque:
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(type != B3_Void);
        break;
    B3_CASES_CONSTANT:
        VALIDATE(!numChildren);
        VALIDATE(v->kind.opcode != B3_Const32 || type == B3_Int32);
        VALIDATE(v->kind.opcode != B3_Const64 || type == B3_Int64);
        VALIDATE(v->kind.opcode != B3_ConstDouble || type == B3_Double);
        VALIDATE(v->kind.opcode != B3_ConstFloat || type == B3_Float);
        VALIDATE(v->kind.opcode != B3_Const128 || type == B3_V128);
        break;
    case B3_BottomTuple:
        VALIDATE(!numChildren);
        VALIDATE(B3Type_isTuple(type));
        VALIDATE((type & ~B3_Tuple) < val->p->tuples.size);
        break;
    case B3_Set:
        VALIDATE(type == B3_Void);
        VALIDATE(((const B3VariableValue *)v)->variable);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == ((const B3VariableValue *)v)->variable->type);
        break;
    case B3_Get:
        VALIDATE(((const B3VariableValue *)v)->variable);
        VALIDATE(!numChildren);
        VALIDATE(type == ((const B3VariableValue *)v)->variable->type);
        break;
    case B3_SlotBase:
        VALIDATE(((const B3SlotBaseValue *)v)->slot);
        [[fallthrough]];
    case B3_FramePointer:
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Int64);
        break;
    case B3_ArgumentReg:
        VALIDATE(!numChildren);
        VALIDATE(B3Reg_name(((const B3ArgumentRegValue *)v)->reg));
        VALIDATE(((const B3ArgumentRegValue *)v)->reg < firstFPRIndex ? type == B3_Int64 : type == B3_V128 || type == B3_Double);
        break;
    case B3_Add:
    case B3_Sub:
    case B3_Mul:
    case B3_MulHigh:
    case B3_UMulHigh:
    case B3_Div:
    case B3_UDiv:
    case B3_Mod:
    case B3_UMod:
    case B3_BitAnd:
    case B3_BitOr:
    case B3_BitXor:
        VALIDATE(!v->kind.isChill || B3Type_isInt(type));
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(type == child[1]->type);
        VALIDATE(isNumeric(type));
        break;
    case B3_FMax:
    case B3_FMin:
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(type == child[1]->type);
        VALIDATE(B3Type_isFloat(type));
        break;
    case B3_Neg:
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(isNumeric(type));
        break;
    case B3_PurifyNaN:
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isFloat(type));
        break;
    case B3_Shl:
    case B3_SShr:
    case B3_ZShr:
    case B3_RotR:
    case B3_RotL:
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(child[1]->type == B3_Int32);
        VALIDATE(B3Type_isInt(type));
        break;
    case B3_BitwiseCast:
        VALIDATE(numChildren == 1);
        VALIDATE((type == B3_Int64 && child[0]->type == B3_Double) || (type == B3_Double && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Int32)
            || (type == B3_Int32 && child[0]->type == B3_Float));
        break;
    case B3_SExt8:
    case B3_SExt16:
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int32);
        VALIDATE(type == B3_Int32);
        break;
    case B3_SExt8To64:
    case B3_SExt16To64:
    case B3_SExt32:
    case B3_ZExt32:
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int32);
        VALIDATE(type == B3_Int64);
        break;
    case B3_Clz:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3Type_isInt(type));
        break;
    case B3_Trunc:
        VALIDATE(numChildren == 1);
        VALIDATE((type == B3_Int32 && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Double));
        break;
    case B3_Abs:
    case B3_Ceil:
    case B3_Floor:
    case B3_FTrunc:
    case B3_Sqrt:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isFloat(child[0]->type));
        VALIDATE(B3Type_isFloat(type));
        break;
    case B3_IToD:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Double);
        break;
    case B3_IToF:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Float);
        break;
    case B3_FloatToDouble:
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Float);
        VALIDATE(type == B3_Double);
        break;
    case B3_DoubleToFloat:
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Double);
        VALIDATE(type == B3_Float);
        break;
    case B3_Equal:
    case B3_NotEqual:
    case B3_LessThan:
    case B3_GreaterThan:
    case B3_LessEqual:
    case B3_GreaterEqual:
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(type == B3_Int32);
        break;
    case B3_Above:
    case B3_Below:
    case B3_AboveEqual:
    case B3_BelowEqual:
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Int32);
        break;
    case B3_EqualOrUnordered:
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isFloat(child[0]->type));
        VALIDATE(type == B3_Int32);
        break;
    case B3_Select:
        VALIDATE(numChildren == 3);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == child[1]->type);
        VALIDATE(type == child[2]->type);
        break;
    B3_CASES_LOAD:
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int64);
        VALIDATE(v->kind.opcode == B3_Load ? isNumeric(type) : type == B3_Int32);
        validateFence(val, v);
        validateStackAccess(val, v);
        break;
    B3_CASES_STORE:
        VALIDATE(numChildren == 2);
        VALIDATE(v->kind.opcode == B3_Store || child[0]->type == B3_Int32);
        VALIDATE(child[1]->type == B3_Int64);
        VALIDATE(type == B3_Void);
        validateFence(val, v);
        validateStackAccess(val, v);
        break;
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove:
        VALIDATE(numChildren == 3);
        VALIDATE(child[0]->type == B3_Int64);
        VALIDATE(child[1]->type
            == (v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64 ? B3_Int64 : v->kind.opcode == B3_MemoryFill128 ? B3_V128 : B3_Int32));
        VALIDATE(child[2]->type == B3_Int64);
        VALIDATE(type == B3_Void);
        VALIDATE(!((const B3BulkMemoryValue *)v)->isGCSafe || v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64);
        break;
    case B3_AtomicWeakCAS:
        VALIDATE(numChildren == 3);
        VALIDATE(type == B3_Int32);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(child[2]->type == B3_Int64);
        validateAtomic(val, v);
        validateStackAccess(val, v);
        break;
    case B3_AtomicStrongCAS:
        VALIDATE(numChildren == 3);
        VALIDATE(type == child[0]->type);
        VALIDATE(type == child[1]->type);
        VALIDATE(B3Type_isInt(type));
        VALIDATE(child[2]->type == B3_Int64);
        validateAtomic(val, v);
        validateStackAccess(val, v);
        break;
    case B3_AtomicXchgAdd:
    case B3_AtomicXchgAnd:
    case B3_AtomicXchgOr:
    case B3_AtomicXchgSub:
    case B3_AtomicXchgXor:
    case B3_AtomicXchg:
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isInt(type));
        VALIDATE(child[1]->type == B3_Int64);
        validateAtomic(val, v);
        validateStackAccess(val, v);
        break;
    case B3_Depend:
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isInt(type));
        break;
    B3_CASES_VECTOR:
        validateVector(val, v);
        break;
    case B3_WasmAddress:
        VALIDATE(numChildren == 1);
        VALIDATE(type == B3_Int64 && child[0]->type == B3_Int64);
        break;
    case B3_WasmBoundsCheck:
        VALIDATE(numChildren == 1);
        VALIDATE(type == B3_Void && B3Type_isInt(child[0]->type));
        break;
    case B3_CCall:
        VALIDATE(numChildren >= 1);
        VALIDATE(child[0]->type == B3_Int64);
        if (B3Type_isTuple(type)) {
            uint32_t tuple = type & ~B3_Tuple;
            VALIDATE(tuple < val->p->tuples.size && val->p->tuples.data[tuple].count == 2);
            VALIDATE(B3Type_isInt(val->p->tuples.data[tuple].types[0]));
            VALIDATE(val->p->tuples.data[tuple].types[1] == B3_Int64);
        }
        break;
    case B3_Patchpoint:
        validatePatchpointResult(val, v);
        validateStackmap(val, v);
        break;
    case B3_Extract: {
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isTuple(child[0]->type));
        VALIDATE(isNumeric(type));
        uint32_t tuple = child[0]->type & ~B3_Tuple;
        int32_t index = ((const B3ExtractValue *)v)->index;
        VALIDATE(tuple < val->p->tuples.size);
        VALIDATE(index >= 0 && (uint32_t)index < val->p->tuples.data[tuple].count);
        VALIDATE(type == val->p->tuples.data[tuple].types[index]);
        break;
    }
    B3_CASES_CHECK_MATH:
        VALIDATE(numChildren >= 2);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3Type_isInt(child[1]->type));
        VALIDATE(type == child[0]->type && type == child[1]->type);
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 0).kind == B3ValueRep_WarmAny);
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 1).kind == B3ValueRep_WarmAny);
        validateStackmap(val, v);
        break;
    case B3_Check:
        VALIDATE(type == B3_Void);
        VALIDATE(numChildren >= 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 0).kind == B3ValueRep_WarmAny);
        validateStackmap(val, v);
        break;
    case B3_Upsilon: {
        VALIDATE(type == B3_Void);
        const B3Value *phi = ((const B3UpsilonValue *)v)->phi;
        VALIDATE(numChildren == 1);
        VALIDATE(phi);
        VALIDATE(isInProcedure(val, phi));
        VALIDATE(phi->kind.opcode == B3_Phi);
        VALIDATE(child[0]->type == phi->type);
        break;
    }
    case B3_Phi:
        VALIDATE(!numChildren);
        VALIDATE(type != B3_Void);
        break;
    case B3_Jump:
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        VALIDATE(numSuccessors == 1);
        break;
    case B3_Oops:
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        VALIDATE(!numSuccessors);
        break;
    case B3_Return:
        VALIDATE(numChildren <= 1);
        VALIDATE(type == B3_Void);
        VALIDATE(!numSuccessors);
        break;
    case B3_Branch:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Void);
        VALIDATE(numSuccessors == 2);
        break;
    case B3_Switch:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Void);
        validateSwitch(val, v);
        break;
    case B3_EntrySwitch:
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        VALIDATE(numSuccessors == val->p->numEntrypoints);
        break;
    case B3_NumOpcodes:
        VALIDATE(!"an opcode");
    }

    B3Effects effects = B3Value_effects(v);
    VALIDATE(!(effects.writes.begin != effects.writes.end && B3Value_key(v).kind.opcode != B3_Oops));
    VALIDATE(!effects.exitsSideways || effects.reads.begin != effects.reads.end);
}

static void validateBlocks(Validater *val)
{
    B3Procedure *p = val->p;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        VALIDATE_BLOCK(block->index == b);
        VALIDATE_BLOCK(block->values.size >= 1);
        Vector_for(&block->values, i) {
            const B3Value *v = block->values.data[i];
            VALIDATE(isInProcedure(val, v));
            VALIDATE(!val->owner[v->index]);
            val->owner[v->index] = block;
            val->place[v->index] = i;
            B3Effects effects = B3Value_effects(v);
            if (i + 1 < block->values.size)
                VALIDATE(!effects.terminal);
            else
                VALIDATE(effects.terminal);
        }
    }
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (v)
            VALIDATE(val->owner[i]);
    }
}

static void validateEdges(Validater *val)
{
    B3Procedure *p = val->p;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->successors, i) {
            const B3BasicBlock *successor = block->successors.data[i].block;
            VALIDATE_BLOCK(successor && successor->index < p->blocks.size && p->blocks.data[successor->index] == successor);
            bool isKnown = false;
            Vector_for(&successor->predecessors, k)
                isKnown |= successor->predecessors.data[k] == block;
            VALIDATE_BLOCK(isKnown);
        }
        BitVector seen = { 0 };
        Vector_for(&block->predecessors, i) {
            const B3BasicBlock *predecessor = block->predecessors.data[i];
            VALIDATE_BLOCK(predecessor->index < p->blocks.size && p->blocks.data[predecessor->index] == predecessor);
            bool isEdge = false;
            Vector_for(&predecessor->successors, k)
                isEdge |= predecessor->successors.data[k].block == block;
            VALIDATE_BLOCK(isEdge);
            VALIDATE_BLOCK(!BitVector_get(&seen, predecessor->index));
            BitVector_set(p->arena, &seen, predecessor->index);
        }
    }
}

static void validateDominance(Validater *val)
{
    B3Procedure *p = val->p;
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (!v)
            continue;
        B3Value *const *children = B3Value_children((B3Value *)v);
        for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
            const B3Value *child = children[c];
            VALIDATE(child);
            VALIDATE(isInProcedure(val, child));
            if (val->owner[child->index] == val->owner[i])
                VALIDATE(val->place[i] > val->place[child->index]);
            else
                VALIDATE(Dominators_dominates(val->dominators, val->owner[child->index]->index, val->owner[i]->index));
        }
    }
}

/// Backwards: no way may reach a Phi without an Upsilon to it.
static void validatePhisAreDominatedByUpsilons(Validater *val)
{
    B3Procedure *p = val->p;
    BitVector *undominatedAtTail = Arena_allocate(p->arena, (p->blocks.size + 1) * sizeof *undominatedAtTail);
    BitVector toVisit = { 0 };
    Vector_for(&p->blocks, b) {
        if (p->blocks.data[b])
            BitVector_set(p->arena, &toVisit, b);
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t b = p->blocks.size; b--;) {
            B3BasicBlock *block = p->blocks.data[b];
            if (!block || !BitVector_clear(&toVisit, b))
                continue;
            BitVector undominated = { 0 };
            BitVector_merge(p->arena, &undominated, &undominatedAtTail[b]);
            for (uint32_t i = block->values.size - 1; i--;) {
                const B3Value *v = block->values.data[i];
                if (v->kind.opcode == B3_Upsilon)
                    BitVector_clear(&undominated, ((const B3UpsilonValue *)v)->phi->index);
                else if (v->kind.opcode == B3_Phi)
                    BitVector_set(p->arena, &undominated, v->index);
            }
            Vector_for(&block->predecessors, i) {
                uint32_t predecessor = block->predecessors.data[i]->index;
                if (BitVector_merge(p->arena, &undominatedAtTail[predecessor], &undominated)) {
                    BitVector_set(p->arena, &toVisit, predecessor);
                    changed = true;
                }
            }
            if (!b) {
                bool isAnyPhiUndominatedAtTheEntry = BitVector_find(&undominated, 0, true) < undominated.bits;
                VALIDATE_BLOCK(!isAnyPhiUndominatedAtTheEntry);
            }
        }
    }
}

void B3_validate(B3Procedure *p, const char *dumpBefore)
{
    Validater validater = { .p = p, .dumpBefore = dumpBefore }, *val = &validater;
    val->owner = Arena_allocate(p->arena, (p->values.size + 1) * sizeof *val->owner);
    val->place = Arena_allocate(p->arena, (p->values.size + 1) * sizeof *val->place);
    Vector_for(&p->tuples, tuple) {
        VALIDATE_ALL(p->tuples.data[tuple].count);
        for (uint32_t i = 0; i < p->tuples.data[tuple].count; i++)
            VALIDATE_ALL(isNumeric(p->tuples.data[tuple].types[i]));
    }
    validateBlocks(val);
    validateEdges(val);
    CFG cfg = B3Procedure_cfg(p);
    val->dominators = Dominators_new(p->arena, &cfg);
    validateDominance(val);
    Vector_for(&p->values, i) {
        if (p->values.data[i])
            validateValue(val, p->values.data[i]);
    }
    Vector_for(&p->variables, i) {
        if (p->variables.data[i])
            VALIDATE_ALL(p->variables.data[i]->type != B3_Void);
    }
    validatePhisAreDominatedByUpsilons(val);
}
