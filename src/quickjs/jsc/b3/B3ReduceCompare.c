/// JavaScriptCore: b3/B3ReduceStrength.cpp (BSD, two clauses). The rules of reduceStrength for comparisons, Select, the checks of arithmetic, Check, Branch and Switch, in the order of the
/// source. Written anew in C.
#include "B3ReduceStrength.h"

#define KIND(opcode) B3Kind_make(B3_##opcode)
#define IS(v, opcode) B3Value_is(v, B3_##opcode)

static B3Value *child(const B3ReduceStrength *r, uint32_t i)
{
    return B3Value_children(r->value)[i];
}

static void setChild(B3ReduceStrength *r, uint32_t i, B3Value *to)
{
    B3Value_children(r->value)[i] = to;
    r->changed = true;
}

/// addBoolConstant: nothing when the answer is not known.
static bool replaceWithBool(B3ReduceStrength *r, TriState answer)
{
    if (answer == TriState_Indeterminate)
        return false;
    return B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addInt32Constant(r->proc, r->value->origin, answer == TriState_True));
}

static bool isSameInteger(const B3Value *a, const B3Value *b)
{
    return B3Value_isInteger(a) && a == b;
}

static void reduceEqual(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);
    B3Value *a = child(r, 0), *b = child(r, 1);
    if (B3Value_returnsBool(a) && B3Value_isInt32(b, 0)) {
        B3_RULE("Equal(bool, 0)");
        B3ReduceStrength_replaceWithNew2(r, KIND(BitXor), a, B3ReduceStrength_insertInt32(r, 1));
        return;
    }
    if (B3Value_returnsBool(a) && B3Value_isInt32(b, 1)) {
        B3_RULE("Equal(bool, 1)");
        B3ReduceStrength_replaceWithIdentity(r, a);
        return;
    }
    if (isSameInteger(a, b)) {
        B3_RULE("Equal(x, x)");
        replaceWithBool(r, TriState_True);
        return;
    }
    if (replaceWithBool(r, B3Value_equalConstant(a, b)))
        B3_RULE("Equal of constants");
}

static void reduceNotEqual(B3ReduceStrength *r)
{
    B3ReduceStrength_handleCommutativity(r);
    B3Value *a = child(r, 0), *b = child(r, 1);
    if (B3Value_returnsBool(a) && B3Value_isInt32(b, 0)) {
        B3_RULE("NotEqual(bool, 0)");
        B3ReduceStrength_replaceWithIdentity(r, a);
        return;
    }
    if (B3Value_returnsBool(a) && B3Value_isInt32(b, 1)) {
        B3_RULE("NotEqual(bool, 1)");
        B3ReduceStrength_replaceWithNew2(r, KIND(Equal), a, B3ReduceStrength_insertInt32(r, 0));
        return;
    }
    if (isSameInteger(a, b)) {
        B3_RULE("NotEqual(x, x)");
        replaceWithBool(r, TriState_False);
        return;
    }
    if (replaceWithBool(r, B3Value_notEqualConstant(a, b)))
        B3_RULE("NotEqual of constants");
}

/// The order of the cases is that of the opcodes: LessThan, GreaterThan, LessEqual, GreaterEqual, Above, Below, AboveEqual, BelowEqual.
enum { NumOrderings = B3_BelowEqual - B3_LessThan + 1 };
static const struct { uint8_t flipped; bool isTrueForSame; B3FoldCompare *foldFlipped; } orderings[NumOrderings] = {
    [B3_LessThan - B3_LessThan] = { B3_GreaterThan, false, B3Value_greaterThanConstant },
    [B3_GreaterThan - B3_LessThan] = { B3_LessThan, false, B3Value_lessThanConstant },
    [B3_LessEqual - B3_LessThan] = { B3_GreaterEqual, true, B3Value_greaterEqualConstant },
    [B3_GreaterEqual - B3_LessThan] = { B3_LessEqual, true, B3Value_lessEqualConstant },
    [B3_Above - B3_LessThan] = { B3_Below, false, B3Value_belowConstant },
    [B3_Below - B3_LessThan] = { B3_Above, false, B3Value_aboveConstant },
    [B3_AboveEqual - B3_LessThan] = { B3_BelowEqual, true, B3Value_belowEqualConstant },
    [B3_BelowEqual - B3_LessThan] = { B3_AboveEqual, true, B3Value_aboveEqualConstant },
};

typedef struct CanonicalizedComparison { B3Opcode opcode; B3Value *operands[2]; } CanonicalizedComparison;

static CanonicalizedComparison canonicalizeComparison(const B3Value *v)
{
    if (B3ReduceStrength_shouldSwapBinaryOperands(v))
        return (CanonicalizedComparison){ orderings[v->kind.opcode - B3_LessThan].flipped, { v->child[1], v->child[0] } };
    return (CanonicalizedComparison){ v->kind.opcode, { v->child[0], v->child[1] } };
}

/// Without a sign, a comparison with 0 or 1 is often one with zero.
static bool tryFoldComparisonToEquality(B3ReduceStrength *r, B3Opcode opcode, B3Value *left, B3Value *right)
{
    if (opcode == B3_BelowEqual && B3Value_isInt(right, 0)) {
        B3_RULE("BelowEqual(x, 0)");
        B3ReduceStrength_replaceWithNew2(r, KIND(Equal), left, right);
        return true;
    }
    if (opcode == B3_Below && B3Value_isInt(right, 1)) {
        B3_RULE("Below(x, 1)");
        B3ReduceStrength_replaceWithNew2(r, KIND(Equal), left, B3ReduceStrength_insertIntConstant(r, right, 0));
        return true;
    }
    if (opcode == B3_AboveEqual && B3Value_isInt(right, 1)) {
        B3_RULE("AboveEqual(x, 1)");
        B3ReduceStrength_replaceWithNew2(r, KIND(NotEqual), left, B3ReduceStrength_insertIntConstant(r, right, 0));
        return true;
    }
    if (opcode == B3_Above && B3Value_isInt(right, 0)) {
        B3_RULE("Above(x, 0)");
        B3ReduceStrength_replaceWithNew2(r, KIND(NotEqual), left, right);
        return true;
    }
    return false;
}

/// Compare(SShr(x, n), constant) becomes Compare(x, constant << n) when the shifted constant stays below the sign: then every x with the sign set is above both, before and after the
/// shift.
static bool tryMoveShiftToConstant(B3ReduceStrength *r)
{
    B3Value *shift = r->value->child[0], *constantValue = r->value->child[1];
    B3Opcode opcode = r->value->kind.opcode;
    unsigned datasize = B3Value_hasInt32(constantValue) ? 32 : 64;
    uint64_t max = datasize == 32 ? UINT32_MAX : UINT64_MAX;
    uint64_t constant = (uint64_t)B3Value_asInt(constantValue) & max;
    uint32_t shiftAmount = (uint32_t)B3Value_asInt32(shift->child[1]);
    if (opcode == B3_AboveEqual) {
        if (!constant)
            return false;
        constant--;
        opcode = B3_Above;
    } else if (opcode == B3_BelowEqual) {
        if (constant == max)
            return false;
        constant++;
        opcode = B3_Below;
    }
    if (!constant)
        return false;
    unsigned bit = 63 - (unsigned)__builtin_clzll(constant), remaining = datasize - 1 - bit;
    if (shiftAmount >= remaining)
        return false;
    uint64_t shifted = constant << shiftAmount;
    if (opcode == B3_Above) {
        B3_RULE("Above or AboveEqual(SShr(x, n), constant)");
        shifted |= (UINT64_C(1) << shiftAmount) - 1;
    } else {
        B3_check(opcode == B3_Below, "a comparison with a sign");
        B3_RULE("Below or BelowEqual(SShr(x, n), constant)");
    }
    B3ReduceStrength_replaceWithNew2(r, B3Kind_make(opcode), shift->child[0], B3ReduceStrength_insertIntConstant(r, constantValue, (int64_t)shifted));
    return true;
}

static void reduceOrdering(B3ReduceStrength *r)
{
    B3Value *v = r->value;
    CanonicalizedComparison comparison = canonicalizeComparison(v);
    if (replaceWithBool(r, orderings[comparison.opcode - B3_LessThan].foldFlipped(comparison.operands[1], comparison.operands[0]))) {
        B3_RULE("ordering with a known answer");
        return;
    }
    if (comparison.opcode != v->kind.opcode) {
        if (!tryFoldComparisonToEquality(r, comparison.opcode, comparison.operands[0], comparison.operands[1])) {
            B3_RULE("ordering the other way round");
            B3ReduceStrength_replaceWithNew2(r, B3Kind_make(comparison.opcode), comparison.operands[0], comparison.operands[1]);
        }
        return;
    }
    if (tryFoldComparisonToEquality(r, v->kind.opcode, v->child[0], v->child[1]))
        return;
    if (isSameInteger(v->child[0], v->child[1])) {
        B3_RULE("ordering(x, x)");
        replaceWithBool(r, orderings[v->kind.opcode - B3_LessThan].isTrueForSame ? TriState_True : TriState_False);
        return;
    }
    if (v->kind.opcode >= B3_Above && B3Value_hasInt(v->child[1]) && IS(v->child[0], SShr) && B3Value_hasInt32(v->child[0]->child[1]))
        tryMoveShiftToConstant(r);
}

static void reduceSelect(B3ReduceStrength *r)
{
    B3Value *condition = child(r, 0), *a = child(r, 1), *b = child(r, 2);
    if (B3Value_hasInt32(condition)) {
        B3_RULE("Select(constant, a, b)");
        B3ReduceStrength_replaceWithIdentity(r, B3Value_asInt32(condition) ? a : b);
        return;
    }
    bool isNot = false;
    if (IS(condition, Equal) && B3Value_isInt(condition->child[1], 0)) {
        B3_RULE("Select(Equal(x, 0), a, b)");
        isNot = true;
    } else if (IS(condition, BitXor) && B3Value_isInt32(condition->child[1], 1) && B3Value_returnsBool(condition->child[0])) {
        B3_RULE("Select(BitXor(bool, 1), a, b)");
        isNot = true;
    }
    if (isNot) {
        setChild(r, 0, condition->child[0]);
        setChild(r, 1, b);
        setChild(r, 2, a);
        return;
    }
    if (IS(condition, BitAnd) && B3Value_hasInt(condition->child[1]) && B3Value_asInt(condition->child[1]) & 1 && B3Value_returnsBool(condition->child[0])) {
        B3_RULE("Select(BitAnd(bool, odd), a, b)");
        setChild(r, 0, condition->child[0]);
        return;
    }
    if (a == b) {
        B3_RULE("Select(c, x, x)");
        B3ReduceStrength_replaceWithIdentity(r, a);
        return;
    }
    if (condition != a || !IS(condition, Select) || !(B3Value_isInt(condition->child[1], 0) || B3Value_isInt(condition->child[2], 0)))
        return;
    bool zeroWhenTrue = B3Value_isInt(condition->child[1], 0);
    B3Value *nonZero = condition->child[zeroWhenTrue ? 2 : 1];
    if (IntRange_contains(B3ReduceStrength_rangeFor(nonZero), 0))
        return;
    B3_RULE("Select(x, x, b) of a Select with 0");
    setChild(r, 0, condition->child[0]);
    setChild(r, 1, zeroWhenTrue ? b : nonZero);
    setChild(r, 2, zeroWhenTrue ? nonZero : b);
}

/// CheckValue::convertToAdd. The operands stay, and with them what the exit reads.
static void convertToCheckAdd(B3ReduceStrength *r, B3Value *right)
{
    r->value->kind = KIND(CheckAdd);
    setChild(r, 1, right);
}

typedef bool CouldOverflow(IntRange a, IntRange b, B3Type type);

static bool dropCheck(B3ReduceStrength *r, B3Kind unchecked, CouldOverflow *couldOverflow)
{
    B3Value *a = child(r, 0), *b = child(r, 1);
    if (couldOverflow(B3ReduceStrength_rangeFor(a), B3ReduceStrength_rangeFor(b), r->value->type))
        return false;
    B3ReduceStrength_replaceWithNew2(r, unchecked, a, b);
    return true;
}

static void reduceCheckAdd(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_checkAddConstant(r->proc, child(r, 0), child(r, 1)))) {
        B3_RULE("CheckAdd of constants");
        return;
    }
    B3ReduceStrength_handleCommutativity(r);
    if (B3Value_isInt(child(r, 1), 0)) {
        B3_RULE("CheckAdd(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, child(r, 0));
        return;
    }
    if (dropCheck(r, KIND(Add), IntRange_couldOverflowAdd))
        B3_RULE("CheckAdd that never overflows");
}

static void reduceCheckSub(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_checkSubConstant(r->proc, child(r, 0), child(r, 1)))) {
        B3_RULE("CheckSub of constants");
        return;
    }
    if (B3Value_isInt(child(r, 1), 0)) {
        B3_RULE("CheckSub(x, 0)");
        B3ReduceStrength_replaceWithIdentity(r, child(r, 0));
        return;
    }
    B3Value *negated = B3Value_checkNegConstant(r->proc, child(r, 1));
    if (negated) {
        B3_RULE("CheckSub(x, constant)");
        convertToCheckAdd(r, B3ReduceStrength_insertValue(r, negated));
        return;
    }
    if (dropCheck(r, KIND(Sub), IntRange_couldOverflowSub))
        B3_RULE("CheckSub that never overflows");
}

static void reduceCheckMul(B3ReduceStrength *r)
{
    if (B3ReduceStrength_replaceWithNewValue(r, B3Value_checkMulConstant(r->proc, child(r, 0), child(r, 1)))) {
        B3_RULE("CheckMul of constants");
        return;
    }
    B3ReduceStrength_handleCommutativity(r);
    if (B3Value_isInt(child(r, 1), 0)) {
        B3_RULE("CheckMul(x, 0)");
        B3ReduceStrength_replaceWithNewValue(r, B3Procedure_addIntConstant(r->proc, r->value->origin, r->value->type, 0));
        return;
    }
    if (B3Value_isInt(child(r, 1), 1)) {
        B3_RULE("CheckMul(x, 1)");
        B3ReduceStrength_replaceWithIdentity(r, child(r, 0));
        return;
    }
    if (B3Value_isInt(child(r, 1), 2)) {
        B3_RULE("CheckMul(x, 2)");
        convertToCheckAdd(r, child(r, 0));
        return;
    }
    if (dropCheck(r, KIND(Mul), IntRange_couldOverflowMul))
        B3_RULE("CheckMul that never overflows");
}

/// A Check that always fails: a patchpoint with the exit, then Oops. What stands behind it in the block stays as Nops and bottoms, because blocks that are not cut off yet may use it.
static void replaceCheckWithExit(B3ReduceStrength *r)
{
    B3CheckValue *check = (B3CheckValue *)r->value;
    B3PatchpointValue *patchpoint = (B3PatchpointValue *)B3ReduceStrength_insertValue(r, B3Procedure_add(r->proc, KIND(Patchpoint), B3_Void, r->value->origin, 0, NULL));
    patchpoint->effects = (B3Effects){ .exitsSideways = true, .reads = B3_HEAP_TOP };
    for (uint32_t i = 1; i < B3Value_numChildren(r->value); i++)
        B3StackmapValue_append(r->proc, &patchpoint->stackmap, child(r, i), B3StackmapValue_rep(check, i));
    patchpoint->stackmap.earlyClobbered = check->earlyClobbered;
    patchpoint->stackmap.lateClobbered = check->lateClobbered;
    B3StackmapValue_setGenerator(&patchpoint->stackmap, check->generator, check->generatorData);

    for (uint32_t i = r->index + 1; i < r->block->values.size; i++) {
        B3Value *v = r->block->values.data[i];
        if (IS(v, Phi)) {
            B3_check(r->phiChildren && v->index < r->phiChildrenValueCount, "a Phi that is younger than the walk");
            const B3UpsilonCollection *upsilons = &r->phiChildren->upsilons[v->index];
            Vector_for(upsilons, u)
                B3Value_replaceWithNop(&upsilons->data[u]->base);
        }
        B3Value_replaceWithBottom(r->proc, v, r->index, &r->insertionSet);
    }
    B3InsertionSet_insertValue(&r->insertionSet, r->block->values.size, B3Procedure_add(r->proc, KIND(Oops), B3_Void, r->value->origin, 0, NULL));
    Vector_for(&r->block->successors, i)
        B3BasicBlock_removePredecessor(r->block->successors.data[i].block, r->block);
    B3BasicBlock_clearSuccessors(r->block);

    B3Value_replaceWithNop(r->value);
    r->changedCFG = true;
    r->mayHaveUnfoldedPhis = true;
}

static void reduceCheck(B3ReduceStrength *r)
{
    TriState fails = B3Value_asTriState(child(r, 0));
    if (fails == TriState_False) {
        B3_RULE("Check that never fails");
        B3Value_replaceWithNop(r->value);
        r->changed = true;
        return;
    }
    if (fails == TriState_True) {
        B3_RULE("Check that always fails");
        replaceCheckWithExit(r);
        return;
    }
    if (IS(child(r, 0), NotEqual) && B3Value_isInt(child(r, 0)->child[1], 0)) {
        B3_RULE("Check(NotEqual(x, 0))");
        setChild(r, 0, child(r, 0)->child[0]);
    }
}

static void swapSuccessors(B3BasicBlock *block)
{
    B3FrequentedBlock taken = block->successors.data[0];
    block->successors.data[0] = block->successors.data[1];
    block->successors.data[1] = taken;
}

static void reduceBranch(B3ReduceStrength *r)
{
    B3Value *condition = child(r, 0);
    if (IS(condition, NotEqual) && B3Value_isInt(condition->child[1], 0)) {
        B3_RULE("Branch(NotEqual(x, 0))");
        setChild(r, 0, condition->child[0]);
    }
    condition = child(r, 0);
    if (IS(condition, Equal) && B3Value_isInt(condition->child[1], 0)) {
        B3_RULE("Branch(Equal(x, 0))");
        setChild(r, 0, condition->child[0]);
        swapSuccessors(r->block);
    }
    condition = child(r, 0);
    if (IS(condition, BitXor) && B3Value_isInt32(condition->child[1], 1) && B3Value_returnsBool(condition->child[0])) {
        B3_RULE("Branch(BitXor(bool, 1))");
        setChild(r, 0, condition->child[0]);
        swapSuccessors(r->block);
    }
    condition = child(r, 0);
    if (IS(condition, BitAnd) && B3Value_hasInt(condition->child[1]) && B3Value_asInt(condition->child[1]) & 1 && B3Value_returnsBool(condition->child[0])) {
        B3_RULE("Branch(BitAnd(bool, odd))");
        setChild(r, 0, condition->child[0]);
    }

    B3FrequentedBlock taken = r->block->successors.data[0], notTaken = r->block->successors.data[1];
    TriState answer = B3Value_asTriState(child(r, 0));
    if (answer == TriState_False) {
        B3_RULE("Branch(0)");
        B3ReduceStrength_replaceTerminalWithJump(r, notTaken);
        return;
    }
    if (answer == TriState_True) {
        B3_RULE("Branch(not 0)");
        B3ReduceStrength_replaceTerminalWithJump(r, taken);
        return;
    }
    if (r->proc->optLevel < 2)
        return;
    B3ValueKey check = { .kind = KIND(Check), .type = B3_Void, .child = { child(r, 0)->index } };
    if (B3ReduceStrength_findDominating(r, &check)) {
        B3_RULE("Branch behind a Check of the same");
        B3ReduceStrength_replaceTerminalWithJump(r, notTaken);
    }
}

static void reduceSwitch(B3ReduceStrength *r)
{
    if (!B3Value_hasInt(child(r, 0)))
        return;
    B3_RULE("Switch(constant)");
    const B3SwitchValue *v = (const B3SwitchValue *)r->value;
    int64_t key = B3Value_asInt(child(r, 0));
    B3FrequentedBlock target = Vector_last(&r->block->successors);
    Vector_for(&v->values, i) {
        if (v->values.data[i] == key) {
            target = r->block->successors.data[i];
            break;
        }
    }
    B3ReduceStrength_replaceTerminalWithJump(r, target);
}

void B3_reduceCompare(B3ReduceStrength *r)
{
    switch ((B3Opcode)r->value->kind.opcode) {
    case B3_Equal:
        reduceEqual(r);
        return;
    case B3_NotEqual:
        reduceNotEqual(r);
        return;
    case B3_LessThan:
    case B3_GreaterThan:
    case B3_LessEqual:
    case B3_GreaterEqual:
    case B3_Above:
    case B3_Below:
    case B3_AboveEqual:
    case B3_BelowEqual:
        reduceOrdering(r);
        return;
    case B3_EqualOrUnordered:
        B3ReduceStrength_handleCommutativity(r);
        if (replaceWithBool(r, B3Value_equalOrUnorderedConstant(child(r, 1), child(r, 0))))
            B3_RULE("EqualOrUnordered with a known answer");
        return;
    case B3_Select:
        reduceSelect(r);
        return;
    case B3_CheckAdd:
        reduceCheckAdd(r);
        return;
    case B3_CheckSub:
        reduceCheckSub(r);
        return;
    case B3_CheckMul:
        reduceCheckMul(r);
        return;
    case B3_Check:
        reduceCheck(r);
        return;
    case B3_Branch:
        reduceBranch(r);
        return;
    case B3_Switch:
        reduceSwitch(r);
        return;
    B3_CASES_CONSTANT:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_DIVISION:
    B3_CASES_BINARY:
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_VECTOR:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_MemoryMove:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Upsilon:
    case B3_Phi:
    case B3_Jump:
    case B3_EntrySwitch:
    case B3_Return:
    case B3_Oops:
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3_reduceCompare: another opcode");
}
