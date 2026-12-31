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
    VALIDATE((((const B3MemoryValue *)v)->accessWidth == Width64 ? B3_Int64 : B3_Int32) == accessType(v));
}

static void validateStackAccess(const Validater *val, const B3Value *v)
{
    if (v->child[v->shape - 1]->kind.opcode == B3_SlotBase)
        VALIDATE(((const B3MemoryValue *)v)->offset >= 0);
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
    bool hasExtraBits = v->kind.isChill || v->kind.traps;
    B3Type type = v->type;
    for (uint32_t i = 0; i < numChildren; i++)
        VALIDATE(child[i]->type != B3_Void);

    switch ((B3Opcode)v->kind.opcode) {
    case B3_Nop:
    case B3_Fence:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        break;
    case B3_Identity:
    case B3_Opaque:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(type != B3_Void);
        break;
    B3_CASES_CONSTANT:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(v->kind.opcode != B3_Const32 || type == B3_Int32);
        VALIDATE(v->kind.opcode != B3_Const64 || type == B3_Int64);
        VALIDATE(v->kind.opcode != B3_ConstDouble || type == B3_Double);
        VALIDATE(v->kind.opcode != B3_ConstFloat || type == B3_Float);
        VALIDATE(v->kind.opcode != B3_Const128 || type == B3_V128);
        break;
    case B3_BottomTuple:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(B3Type_isTuple(type));
        break;
    case B3_Set:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == ((const B3VariableValue *)v)->variable->type);
        break;
    case B3_Get:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type == ((const B3VariableValue *)v)->variable->type);
        break;
    case B3_SlotBase:
    case B3_FramePointer:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Int64);
        break;
    case B3_ArgumentReg:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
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
        VALIDATE(!v->kind.traps);
        VALIDATE(!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod);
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
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(isNumeric(type));
        break;
    case B3_PurifyNaN:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isFloat(type));
        break;
    case B3_Shl:
    case B3_SShr:
    case B3_ZShr:
    case B3_RotR:
    case B3_RotL:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(child[1]->type == B3_Int32);
        VALIDATE(B3Type_isInt(type));
        break;
    case B3_BitwiseCast:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE((type == B3_Int64 && child[0]->type == B3_Double) || (type == B3_Double && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Int32)
            || (type == B3_Int32 && child[0]->type == B3_Float));
        break;
    case B3_SExt8:
    case B3_SExt16:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int32);
        VALIDATE(type == B3_Int32);
        break;
    case B3_SExt8To64:
    case B3_SExt16To64:
    case B3_SExt32:
    case B3_ZExt32:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int32);
        VALIDATE(type == B3_Int64);
        break;
    case B3_Clz:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3Type_isInt(type));
        break;
    case B3_Trunc:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE((type == B3_Int32 && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Double));
        break;
    case B3_Abs:
    case B3_Ceil:
    case B3_Floor:
    case B3_FTrunc:
    case B3_Sqrt:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isFloat(child[0]->type));
        VALIDATE(B3Type_isFloat(type));
        break;
    case B3_IToD:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Double);
        break;
    case B3_IToF:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Float);
        break;
    case B3_FloatToDouble:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Float);
        VALIDATE(type == B3_Double);
        break;
    case B3_DoubleToFloat:
        VALIDATE(!hasExtraBits);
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
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(type == B3_Int32);
        break;
    case B3_Above:
    case B3_Below:
    case B3_AboveEqual:
    case B3_BelowEqual:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Int32);
        break;
    case B3_EqualOrUnordered:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 2);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isFloat(child[0]->type));
        VALIDATE(type == B3_Int32);
        break;
    case B3_Select:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 3);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == child[1]->type);
        VALIDATE(type == child[2]->type);
        break;
    B3_CASES_LOAD:
        VALIDATE(!v->kind.isChill);
        VALIDATE(numChildren == 1);
        VALIDATE(child[0]->type == B3_Int64);
        VALIDATE(v->kind.opcode == B3_Load ? isNumeric(type) : type == B3_Int32);
        validateFence(val, v);
        validateStackAccess(val, v);
        break;
    B3_CASES_STORE:
        VALIDATE(!v->kind.isChill);
        VALIDATE(numChildren == 2);
        VALIDATE(v->kind.opcode == B3_Store || child[0]->type == B3_Int32);
        VALIDATE(child[1]->type == B3_Int64);
        VALIDATE(type == B3_Void);
        validateFence(val, v);
        validateStackAccess(val, v);
        break;
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove:
        VALIDATE(!v->kind.isChill);
        VALIDATE(numChildren == 3);
        VALIDATE(child[0]->type == B3_Int64);
        VALIDATE(child[1]->type
            == (v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64 ? B3_Int64 : v->kind.opcode == B3_MemoryFill128 ? B3_V128 : B3_Int32));
        VALIDATE(child[2]->type == B3_Int64);
        VALIDATE(type == B3_Void);
        VALIDATE(!((const B3BulkMemoryValue *)v)->isGCSafe || v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64);
        break;
    case B3_AtomicWeakCAS:
        VALIDATE(!v->kind.isChill);
        VALIDATE(numChildren == 3);
        VALIDATE(type == B3_Int32);
        VALIDATE(child[0]->type == child[1]->type);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(child[2]->type == B3_Int64);
        validateAtomic(val, v);
        validateStackAccess(val, v);
        break;
    case B3_AtomicStrongCAS:
        VALIDATE(!v->kind.isChill);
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
        VALIDATE(!v->kind.isChill);
        VALIDATE(numChildren == 2);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isInt(type));
        VALIDATE(child[1]->type == B3_Int64);
        validateAtomic(val, v);
        validateStackAccess(val, v);
        break;
    case B3_Depend:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(type == child[0]->type);
        VALIDATE(B3Type_isInt(type));
        break;
    B3_CASES_VECTOR:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
        VALIDATE(!"part W writes the rules for vectors and WebAssembly");
        break;
    case B3_CCall:
        VALIDATE(!hasExtraBits);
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
        VALIDATE(!hasExtraBits);
        validatePatchpointResult(val, v);
        validateStackmap(val, v);
        break;
    case B3_Extract:
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isTuple(child[0]->type));
        VALIDATE(isNumeric(type));
        break;
    B3_CASES_CHECK_MATH:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren >= 2);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3Type_isInt(child[1]->type));
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 0).kind == B3ValueRep_WarmAny);
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 1).kind == B3ValueRep_WarmAny);
        validateStackmap(val, v);
        break;
    case B3_Check:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren >= 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(B3StackmapValue_rep((const B3StackmapValue *)v, 0).kind == B3ValueRep_WarmAny);
        validateStackmap(val, v);
        break;
    case B3_Upsilon: {
        const B3Value *phi = ((const B3UpsilonValue *)v)->phi;
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(phi);
        VALIDATE(isInProcedure(val, phi));
        VALIDATE(phi->kind.opcode == B3_Phi);
        VALIDATE(child[0]->type == phi->type);
        break;
    }
    case B3_Phi:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type != B3_Void);
        break;
    case B3_Jump:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        VALIDATE(numSuccessors == 1);
        break;
    case B3_Oops:
        VALIDATE(!hasExtraBits);
        VALIDATE(!numChildren);
        VALIDATE(type == B3_Void);
        VALIDATE(!numSuccessors);
        break;
    case B3_Return:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren <= 1);
        VALIDATE(type == B3_Void);
        VALIDATE(!numSuccessors);
        break;
    case B3_Branch:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Void);
        VALIDATE(numSuccessors == 2);
        break;
    case B3_Switch:
        VALIDATE(!hasExtraBits);
        VALIDATE(numChildren == 1);
        VALIDATE(B3Type_isInt(child[0]->type));
        VALIDATE(type == B3_Void);
        validateSwitch(val, v);
        break;
    case B3_EntrySwitch:
        VALIDATE(!hasExtraBits);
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
