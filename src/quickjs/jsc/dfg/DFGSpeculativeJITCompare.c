/// Machine code of the DFG for comparisons, alone or written together with the branch behind them, for Branch, ToBoolean, LogicalNot and Switch, and for the questions about numbers and kinds of values.
/// Follows those of dfg/DFGSpeculativeJIT.cpp and DFGSpeculativeJIT64.cpp of JavaScriptCore (two-clause BSD).
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "dfg_abstract.h"
#include "operations.h"
#include "thunks.h"

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define M (j->masm)
#define T(n) TrustedImm(n)
#define CHILD(i) (node->children.child[i])
#define USE(i) DFGEdge_useKind(CHILD(i))
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define POINTER(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define ARGS(...) (sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg)), (EmitArg[]){ __VA_ARGS__ }
#define REALM realmArgument(j, node)
#define OPERATION(name) ((const void *)operation##name)
#define FIELD(reg, type, field) ((Address){ reg, offsetof(type, field) })
#define MAYBE_OPERAND(name) DFG_SCOPED name = { .jit = j, .reg = InvalidReg }

/// LinkableConstant::globalObject as an argument: in unlinked code it is read through jitDataRegister when the other arguments lie in their places.
static EmitArg realmArgument(J *j, const DFGNode *node)
{
    const DFGLinkableConstant c = SELF(globalObjectConstant)(j, node->origin.semantic);
    return c.isUnlinked ? (EmitArg){ .kind = Arg_Addr, .reg = jitDataRegister, .offset = (int32_t)(offsetof(DFGJITData, constants) + c.index * sizeof(void *)) } : POINTER(c.pointer);
}
static bool isBinaryUseKinds(const DFGNode *node, DFGUseKind left, DFGUseKind right) { return USE(0) == left && USE(1) == right; }
static bool isBinaryUseKind(const DFGNode *node, DFGUseKind use) { return isBinaryUseKinds(node, use, use); }
static SpeculatedType typeOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e)))->type; }
static bool isKnownInteger(J *j, DFGEdge e) { return !(typeOf(j, e) & ~SpecInt32Only); }
static bool isKnownNotInteger(J *j, DFGEdge e) { return !(typeOf(j, e) & SpecInt32Only); }
static bool isInt32Constant(DFGEdge e, int32_t *value)
{
    const DFGNode *node = DFGEdge_node(e);
    if (!DFGNode_hasConstant(node) || !JSValue_isInt32(DFGNode_constant(node)->value))
        return false;
    *value = JSValue_asInt32(DFGNode_constant(node)->value);
    return true;
}
static bool masqueradesAsUndefinedWatchpointSetIsStillValid(J *j)
{
    JSGlobalObject *realm = DFGGraph_baselineCodeBlockFor(j->graph, j->currentNode->origin.semantic.inlineCallFrame)->globalObject;
    return DFGGraph_isWatchingGlobalObjectWatchpoint(j->graph, realm, &JSGlobalObject_watchpoints(realm)->masqueradesAsUndefinedWatchpointSet);
}
static RelationalCondition commute(RelationalCondition c)
{
    switch (c) {
    case Equal: case NotEqual: return c;
    case Above: return Below;
    case AboveOrEqual: return BelowOrEqual;
    case Below: return Above;
    case BelowOrEqual: return AboveOrEqual;
    case GreaterThan: return LessThan;
    case GreaterThanOrEqual: return LessThanOrEqual;
    case LessThan: return GreaterThan;
    case LessThanOrEqual: return GreaterThanOrEqual;
    }
    __builtin_trap();
}
static RelationalCondition invert(RelationalCondition c)
{
    switch (c) {
    case Equal: return NotEqual;
    case NotEqual: return Equal;
    case Above: return BelowOrEqual;
    case AboveOrEqual: return Below;
    case Below: return AboveOrEqual;
    case BelowOrEqual: return Above;
    case GreaterThan: return LessThanOrEqual;
    case GreaterThanOrEqual: return LessThan;
    case LessThan: return GreaterThanOrEqual;
    case LessThanOrEqual: return GreaterThan;
    }
    __builtin_trap();
}
static DoubleCondition invertDouble(DoubleCondition c)
{
    switch (c) {
    case DoubleEqualAndOrdered: return DoubleNotEqualOrUnordered;
    case DoubleNotEqualAndOrdered: return DoubleEqualOrUnordered;
    case DoubleGreaterThanAndOrdered: return DoubleLessThanOrEqualOrUnordered;
    case DoubleGreaterThanOrEqualAndOrdered: return DoubleLessThanOrUnordered;
    case DoubleLessThanAndOrdered: return DoubleGreaterThanOrEqualOrUnordered;
    case DoubleLessThanOrEqualAndOrdered: return DoubleGreaterThanOrUnordered;
    case DoubleEqualOrUnordered: return DoubleNotEqualAndOrdered;
    case DoubleNotEqualOrUnordered: return DoubleEqualAndOrdered;
    case DoubleGreaterThanOrUnordered: return DoubleLessThanOrEqualAndOrdered;
    case DoubleGreaterThanOrEqualOrUnordered: return DoubleLessThanAndOrdered;
    case DoubleLessThanOrUnordered: return DoubleGreaterThanOrEqualAndOrdered;
    case DoubleLessThanOrEqualOrUnordered: return DoubleGreaterThanAndOrdered;
    }
    __builtin_trap();
}
/// SpeculateWhicheverInt52Operand: the form that the value has already; the second operand takes that of the first.
static DFGRegisterOperandKind whicheverInt52(J *j, DFGEdge e)
{
    return SELF(generationInfo)(j, DFGEdge_node(e))->registerFormat == DataFormatInt52 ? DFG_SpeculateInt52 : DFG_SpeculateStrictInt52;
}

/// The two ends of a branch. swapIfTakenIsNext: the block behind is reached without a jump; then the condition has to be turned round.
typedef struct Ends { DFGBasicBlock *taken, *notTaken; } Ends;
static Ends endsOf(const DFGNode *branch) { return (Ends){ DFGNode_branchData(branch)->taken.block, DFGNode_branchData(branch)->notTaken.block }; }
static bool swapIfTakenIsNext(J *j, Ends *to)
{
    if (to->taken != SELF(nextBlock)(j))
        return false;
    *to = (Ends){ to->notTaken, to->taken };
    return true;
}
#define BRANCH_TO(jump, block) SELF(addBranch)(j, jump, block)
#define FORCE_JUMP(block) BRANCH_TO(MacroAssembler_jump(M), block)

static void compilePeepHoleBooleanBranch(J *j, DFGNode *node, DFGNode *branch, RelationalCondition condition)
{
    Ends to = endsOf(branch);
    int32_t imm;
    if (swapIfTakenIsNext(j, &to))
        condition = invert(condition);
    if (isInt32Constant(CHILD(0), &imm)) {
        DFG_OPERAND(op2, SpeculateBoolean, CHILD(1));
        BRANCH_TO(branch32_cri(M, commute(condition), DFG_reg(op2), ScriptImm(imm)), to.taken);
    } else if (isInt32Constant(CHILD(1), &imm)) {
        DFG_OPERAND(op1, SpeculateBoolean, CHILD(0));
        BRANCH_TO(branch32_cri(M, condition, DFG_reg(op1), ScriptImm(imm)), to.taken);
    } else {
        DFG_OPERAND(op1, SpeculateBoolean, CHILD(0));
        DFG_OPERAND(op2, SpeculateBoolean, CHILD(1));
        const Reg a = DFG_reg(op1), b = DFG_reg(op2);
        BRANCH_TO(branch32_crr(M, condition, a, b), to.taken);
    }
    SELF(jumpTo)(j, to.notTaken);
}
static void compilePeepHoleInt32Branch(J *j, DFGNode *node, DFGNode *branch, RelationalCondition condition)
{
    Ends to = endsOf(branch);
    int32_t imm;
    if (swapIfTakenIsNext(j, &to))
        condition = invert(condition);
    if (isInt32Constant(CHILD(0), &imm)) {
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        BRANCH_TO(branch32_cri(M, commute(condition), DFG_reg(op2), ScriptImm(imm)), to.taken);
    } else if (isInt32Constant(CHILD(1), &imm)) {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        BRANCH_TO(branch32_cri(M, condition, DFG_reg(op1), ScriptImm(imm)), to.taken);
    } else {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        const Reg a = DFG_reg(op1), b = DFG_reg(op2);
        BRANCH_TO(branch32_crr(M, condition, a, b), to.taken);
    }
    SELF(jumpTo)(j, to.notTaken);
}
static void compilePeepHoleInt52Branch(J *j, DFGNode *node, DFGNode *branch, RelationalCondition condition)
{
    Ends to = endsOf(branch);
    if (swapIfTakenIsNext(j, &to))
        condition = invert(condition);
    const DFGRegisterOperandKind kind = whicheverInt52(j, CHILD(0));
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, kind, CHILD(0), false);
    DFG_SCOPED op2 = DFGRegisterOperand_begin(j, kind, CHILD(1), false);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    BRANCH_TO(branch64_crr(M, condition, a, b), to.taken);
    SELF(jumpTo)(j, to.notTaken);
}
static void compilePeepHoleDoubleBranch(J *j, DFGNode *node, DFGNode *branch, DoubleCondition condition)
{
    Ends to = endsOf(branch);
    if (swapIfTakenIsNext(j, &to))
        condition = invertDouble(condition);
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_OPERAND(op2, SpeculateDouble, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    BRANCH_TO(branchDouble_cff(M, condition, a, b), to.taken);
    SELF(jumpTo)(j, to.notTaken);
}
static void compileInt32Compare(J *j, DFGNode *node, RelationalCondition condition)
{
    int32_t imm;
    if (isInt32Constant(CHILD(0), &imm)) {
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        DFG_GPR_REUSE(result, op2);
        compare32_crir(M, commute(condition), DFG_reg(op2), ScriptImm(imm), DFG_reg(result));
        SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
    } else if (isInt32Constant(CHILD(1), &imm)) {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        DFG_GPR_REUSE(result, op1);
        compare32_crir(M, condition, DFG_reg(op1), ScriptImm(imm), DFG_reg(result));
        SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
    } else {
        DFG_OPERAND(op1, SpeculateInt32, CHILD(0));
        DFG_OPERAND(op2, SpeculateInt32, CHILD(1));
        const Reg a = DFG_reg(op1), b = DFG_reg(op2);
        DFG_GPR_REUSE2(result, op1, op2);
        compare32_crrr(M, condition, a, b, DFG_reg(result));
        SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
    }
}
static void compileInt52Compare(J *j, DFGNode *node, RelationalCondition condition)
{
    const DFGRegisterOperandKind kind = whicheverInt52(j, CHILD(0));
    DFG_SCOPED op1 = DFGRegisterOperand_begin(j, kind, CHILD(0), false);
    DFG_SCOPED op2 = DFGRegisterOperand_begin(j, kind, CHILD(1), false);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_GPR_REUSE2(result, op1, op2);
    const Reg r = DFG_reg(result);
    compare64_crrr(M, condition, a, b, r);
    or32_ir(M, T(ValueFalse), r);
    SELF(blessedBooleanResult)(j, r, node);
}
static void compileDoubleCompare(J *j, DFGNode *node, DoubleCondition condition)
{
    DFG_OPERAND(op1, SpeculateDouble, CHILD(0));
    DFG_OPERAND(op2, SpeculateDouble, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    compareDouble_cffr(M, condition, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileBooleanCompare(J *j, DFGNode *node, RelationalCondition condition)
{
    DFG_OPERAND(op1, SpeculateBoolean, CHILD(0));
    DFG_OPERAND(op2, SpeculateBoolean, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    compare32_crrr(M, condition, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void unblessedBooleanResultUsed(J *j, Reg r, DFGNode *node)
{
    or32_ir(M, T(ValueFalse), r);
    SELF(blessedBooleanResultUsed)(j, r, node);
}
static void genericJSValueNonPeepholeCompare(J *j, DFGNode *node, RelationalCondition condition, const void *operation)
{
    DFG_OPERAND_MANUAL(arg1, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(arg2, JSValue, CHILD(1));
    SELF(speculate)(j, CHILD(0));
    SELF(speculate)(j, CHILD(1));
    const Reg a = DFG_reg(arg1), b = DFG_reg(arg2);
    if (isKnownNotInteger(j, CHILD(0)) || isKnownNotInteger(j, CHILD(1))) {
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        const Reg r = DFG_reg(result);
        DFGRegisterOperand_use(&arg1);
        DFGRegisterOperand_use(&arg2);
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, operation, r, ARGS(REALM, REG(a), REG(b)));
        unblessedBooleanResultUsed(j, r, node);
        return;
    }
    DFG_GPR_REUSE(result, arg1);
    const Reg r = DFG_reg(result);
    DFGRegisterOperand_use(&arg1);
    DFGRegisterOperand_use(&arg2);
    JumpList slowPath = { 0 };
    const bool isFirstKnown = isKnownInteger(j, CHILD(0)), isSecondKnown = isKnownInteger(j, CHILD(1));
    if (!isFirstKnown)
        JumpList_append(M, &slowPath, branchIfNotInt32(M, a));
    if (!isSecondKnown)
        JumpList_append(M, &slowPath, branchIfNotInt32(M, b));
    compare32_crrr(M, condition, a, b, r);
    if (!isFirstKnown || !isSecondKnown)
        SELF(addSlowPathGeneratorForCall)(j, &slowPath, operation, r, ARGS(REALM, REG(a), REG(b)));
    unblessedBooleanResultUsed(j, r, node);
}
static void genericJSValuePeepholeBranch(J *j, DFGNode *node, DFGNode *branch, RelationalCondition condition, const void *operation)
{
    Ends to = endsOf(branch);
    ResultCondition callResultCondition = NonZero;
    if (swapIfTakenIsNext(j, &to)) {
        condition = invert(condition);
        callResultCondition = Zero;
    }
    DFG_OPERAND_MANUAL(arg1, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(arg2, JSValue, CHILD(1));
    SELF(speculate)(j, CHILD(0));
    SELF(speculate)(j, CHILD(1));
    const Reg a = DFG_reg(arg1), b = DFG_reg(arg2);
    if (isKnownNotInteger(j, CHILD(0)) || isKnownNotInteger(j, CHILD(1))) {
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        const Reg r = DFG_reg(result);
        DFGRegisterOperand_use(&arg1);
        DFGRegisterOperand_use(&arg2);
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, operation, r, ARGS(REALM, REG(a), REG(b)));
        BRANCH_TO(branchTest32_crr(M, callResultCondition, r, r), to.taken);
    } else {
        DFG_GPR_REUSE(result, arg2);
        const Reg r = DFG_reg(result);
        DFGRegisterOperand_use(&arg1);
        DFGRegisterOperand_use(&arg2);
        JumpList slowPath = { 0 };
        const bool isFirstKnown = isKnownInteger(j, CHILD(0)), isSecondKnown = isKnownInteger(j, CHILD(1));
        if (!isFirstKnown)
            JumpList_append(M, &slowPath, branchIfNotInt32(M, a));
        if (!isSecondKnown)
            JumpList_append(M, &slowPath, branchIfNotInt32(M, b));
        BRANCH_TO(branch32_crr(M, condition, a, b), to.taken);
        if (!isFirstKnown || !isSecondKnown) {
            FORCE_JUMP(to.notTaken);
            JumpList_link(M, &slowPath);
            SELF(callOperationWithSilentSpill)(j, NULL, operation, r, ARGS(REALM, REG(a), REG(b)));
            BRANCH_TO(branchTest32_crr(M, callResultCondition, r, r), to.taken);
        }
    }
    SELF(jumpTo)(j, to.notTaken);
}
/// An object of a class that says it is undefined: `==` with it is not a comparison of addresses.
static void speculateObjectForEquality(J *j, DFGEdge e, Reg r, SpeculatedType passes, bool mayMasquerade)
{
    DFG_TYPE_CHECK(r, e, passes, branchIfNotObject(M, r));
    if (mayMasquerade)
        SELF(speculationCheckJump)(j, ExitKind_BadType, r, DFGEdge_node(e), branchTest8_cmi(M, NonZero, FIELD(r, JSCell, flags), T(MasqueradesAsUndefined)));
}
static void branchOnEqualCells(J *j, Reg a, Reg b, Ends to)
{
    if (to.taken == SELF(nextBlock)(j)) {
        BRANCH_TO(branch64_crr(M, NotEqual, a, b), to.notTaken);
        SELF(jumpTo)(j, to.taken);
    } else {
        BRANCH_TO(branch64_crr(M, Equal, a, b), to.taken);
        SELF(jumpTo)(j, to.notTaken);
    }
}
static void compilePeepHoleObjectEquality(J *j, DFGNode *node, DFGNode *branch)
{
    DFG_OPERAND(op1, SpeculateCell, CHILD(0));
    DFG_OPERAND(op2, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    speculateObjectForEquality(j, CHILD(0), a, SpecObject, mayMasquerade);
    speculateObjectForEquality(j, CHILD(1), b, SpecObject, mayMasquerade);
    branchOnEqualCells(j, a, b, endsOf(branch));
}
static void compileObjectEquality(J *j, DFGNode *node)
{
    DFG_OPERAND(op1, SpeculateCell, CHILD(0));
    DFG_OPERAND(op2, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_GPR_REUSE(result, op1);
    const Reg r = DFG_reg(result);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    speculateObjectForEquality(j, CHILD(0), a, SpecObject, mayMasquerade);
    speculateObjectForEquality(j, CHILD(1), b, SpecObject, mayMasquerade);
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileObjectToObjectOrOtherEquality(J *j, DFGNode *node, DFGEdge left, DFGEdge right)
{
    DFG_OPERAND(op1, SpeculateCell, left);
    DFG_OPERAND_MANUAL(op2, JSValue, right);
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    speculateObjectForEquality(j, left, a, SpecObject, mayMasquerade);
    const Jump rightNotCell = branchIfNotCell(M, b);
    speculateObjectForEquality(j, right, b, ~SpecCellCheck | SpecObject, mayMasquerade);
    compare64_crrr(M, Equal, a, b, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, rightNotCell);
    DFG_TYPE_CHECK(b, right, SpecCellCheck | SpecOther, branchIfNotOther(M, b, r));
    move_ir(M, T(0), r);
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compilePeepHoleObjectToObjectOrOtherEquality(J *j, DFGEdge left, DFGEdge right, DFGNode *branch)
{
    const Ends to = endsOf(branch);
    DFG_OPERAND(op1, SpeculateCell, left);
    DFG_OPERAND_MANUAL(op2, JSValue, right);
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    speculateObjectForEquality(j, left, a, SpecObject, mayMasquerade);
    const Jump rightNotCell = branchIfNotCell(M, b);
    speculateObjectForEquality(j, right, b, ~SpecCellCheck | SpecObject, mayMasquerade);
    BRANCH_TO(branch64_crr(M, Equal, a, b), to.taken);
    if (!SELF(needsTypeCheck)(j, right, SpecCellCheck | SpecOther))
        Jump_link(M, rightNotCell);
    else {
        FORCE_JUMP(to.notTaken);
        Jump_link(M, rightNotCell);
        SELF(typeCheck)(j, b, right, SpecCellCheck | SpecOther, branchIfNotOther(M, b, r));
    }
    SELF(jumpTo)(j, to.notTaken);
}
static void compileObjectStrictEquality(J *j, DFGNode *node, DFGEdge object, DFGEdge other)
{
    DFG_OPERAND(op1, SpeculateCell, object);
    DFG_OPERAND(op2, JSValue, other);
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    DFG_TYPE_CHECK(a, object, SpecObject, branchIfNotObject(M, a));
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compilePeepHoleObjectStrictEquality(J *j, DFGEdge object, DFGEdge other, DFGNode *branch)
{
    DFG_OPERAND(op1, SpeculateCell, object);
    DFG_OPERAND(op2, JSValue, other);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2);
    DFG_TYPE_CHECK(a, object, SpecObject, branchIfNotObject(M, a));
    branchOnEqualCells(j, a, b, endsOf(branch));
}
static void compileSymbolEquality(J *j, DFGNode *node)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    DFG_GPR_REUSE2(result, left, right);
    const Reg r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), a, SymbolUse);
    SELF(speculateCellKind)(j, CHILD(1), b, SymbolUse);
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compilePeepHoleSymbolEquality(J *j, DFGNode *node, DFGNode *branch)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculateCellKind)(j, CHILD(0), a, SymbolUse);
    SELF(speculateCellKind)(j, CHILD(1), b, SymbolUse);
    branchOnEqualCells(j, a, b, endsOf(branch));
}
static void compileSymbolUntypedEquality(J *j, DFGNode *node, DFGEdge symbolEdge, DFGEdge untypedEdge)
{
    DFG_OPERAND(symbol, SpeculateCell, symbolEdge);
    DFG_OPERAND(untyped, JSValue, untypedEdge);
    const Reg a = DFG_reg(symbol), b = DFG_reg(untyped);
    DFG_GPR_REUSE2(result, symbol, untyped);
    const Reg r = DFG_reg(result);
    SELF(speculateCellKind)(j, symbolEdge, a, SymbolUse);
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static bool isKnownCell(J *j, DFGEdge e) { return !(typeOf(j, e) & ~SpecCell); }
static bool isKnownNotCell(J *j, DFGEdge e) { return !(typeOf(j, e) & SpecCell); }
static bool isKnownNotOther(J *j, DFGEdge e) { return !(typeOf(j, e) & SpecOther); }
static void nonSpeculativeNonPeepholeCompareNullOrUndefined(J *j, DFGNode *node, DFGEdge operand)
{
    DFG_OPERAND_MANUAL(arg, JSValue, operand);
    const Reg v = DFG_reg(arg);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    JumpList done = { 0 };
    move_ir(M, T(0), r);
    if (masqueradesAsUndefinedWatchpointSetIsStillValid(j)) {
        if (!isKnownNotCell(j, operand))
            JumpList_append(M, &done, branchIfCell(M, v));
    } else {
        DFG_GPR_TEMPORARY(localGlobalObject);
        DFG_GPR_TEMPORARY(remoteGlobalObject);
        const Reg local = DFG_reg(localGlobalObject), remote = DFG_reg(remoteGlobalObject);
        Jump notCell = { 0 };
        if (!isKnownCell(j, operand))
            notCell = branchIfNotCell(M, v);
        JumpList_append(M, &done, branchTest8_cmi(M, Zero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined)));
        SELF(loadLinkableConstant)(j, SELF(globalObjectConstant)(j, node->origin.semantic), local);
        emitLoadStructure(M, v, r);
        load64_mr(M, FIELD(r, Structure, realm), remote);
        compare64_crrr(M, Equal, local, remote, r);
        JumpList_append(M, &done, MacroAssembler_jump(M));
        if (!isKnownCell(j, operand))
            Jump_link(M, notCell);
    }
    if (!isKnownNotOther(j, operand)) {
        and64_irr(M, T(~(int64_t)UndefinedTag), v, r);
        compare64_crir(M, Equal, r, T(ValueNull), r);
    }
    JumpList_link(M, &done);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void nonSpeculativePeepholeBranchNullOrUndefined(J *j, DFGNode *node, DFGEdge operand, DFGNode *branch)
{
    Ends to = endsOf(branch);
    DFG_OPERAND_MANUAL(arg, JSValue, operand);
    const Reg v = DFG_reg(arg);
    DFG_GPR_REUSE(result, arg);
    const Reg r = DFG_reg(result);
    if (masqueradesAsUndefinedWatchpointSetIsStillValid(j)) {
        if (!isKnownNotCell(j, operand))
            BRANCH_TO(branchIfCell(M, v), to.notTaken);
    } else {
        DFG_GPR_TEMPORARY(localGlobalObject);
        DFG_GPR_TEMPORARY(remoteGlobalObject);
        const Reg local = DFG_reg(localGlobalObject), remote = DFG_reg(remoteGlobalObject);
        Jump notCell = { 0 };
        if (!isKnownCell(j, operand))
            notCell = branchIfNotCell(M, v);
        BRANCH_TO(branchTest8_cmi(M, Zero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined)), to.notTaken);
        SELF(loadLinkableConstant)(j, SELF(globalObjectConstant)(j, node->origin.semantic), local);
        emitLoadStructure(M, v, r);
        load64_mr(M, FIELD(r, Structure, realm), remote);
        BRANCH_TO(branch64_crr(M, Equal, local, remote), to.taken);
        if (!isKnownCell(j, operand)) {
            FORCE_JUMP(to.notTaken);
            Jump_link(M, notCell);
        }
    }
    if (!isKnownNotOther(j, operand)) {
        const RelationalCondition condition = swapIfTakenIsNext(j, &to) ? NotEqual : Equal;
        and64_irr(M, T(~(int64_t)UndefinedTag), v, r);
        BRANCH_TO(branch64_cri(M, condition, r, T(ValueNull)), to.taken);
    }
    SELF(jumpTo)(j, to.notTaken);
}

static bool isHeapBigIntZeroConstant(DFGEdge e)
{
    const DFGNode *node = DFGEdge_node(e);
    if (!DFGNode_hasConstant(node))
        return false;
    const JSValue v = DFGNode_constant(node)->value;
    return JSValue_isCell(v) && JSValue_asCell(v)->type == HeapBigIntType && !((const JSBigInt *)JSValue_asCell(v))->length;
}
/// A VM has one BigInt that is zero, so its address says enough.
static bool tryCompileHeapBigIntCompareWithZero(J *j, DFGNode *node, RelationalCondition condition)
{
    DFGEdge valueEdge = CHILD(0), zeroEdge = CHILD(1);
    if (!isHeapBigIntZeroConstant(zeroEdge)) {
        if (!isHeapBigIntZeroConstant(valueEdge))
            return false;
        zeroEdge = CHILD(0);
        valueEdge = CHILD(1);
        condition = commute(condition);
    }
    DFG_OPERAND(value, SpeculateCell, valueEdge);
    DFG_OPERAND(zero, SpeculateCell, zeroEdge);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch);
    const Reg v = DFG_reg(value), z = DFG_reg(zero), r = DFG_reg(result), t = DFG_reg(scratch);
    SELF(speculateCellKind)(j, valueEdge, v, HeapBigIntUse);
    SELF(speculateCellKind)(j, zeroEdge, z, HeapBigIntUse);
    const Address sign = FIELD(v, JSCell, flags);
    switch (condition) {
    case LessThan:
        test8_cmir(M, NonZero, sign, T(TypeInfoPerCellBit), r);
        break;
    case GreaterThanOrEqual:
        test8_cmir(M, Zero, sign, T(TypeInfoPerCellBit), r);
        break;
    case Equal:
        compare64_crrr(M, Equal, v, z, r);
        break;
    case LessThanOrEqual:
        test8_cmir(M, NonZero, sign, T(TypeInfoPerCellBit), r);
        compare64_crrr(M, Equal, v, z, t);
        or32_rr(M, t, r);
        break;
    case GreaterThan:
        test8_cmir(M, Zero, sign, T(TypeInfoPerCellBit), r);
        compare64_crrr(M, NotEqual, v, z, t);
        and32_rr(M, t, r);
        break;
    case NotEqual: case Above: case AboveOrEqual: case Below: case BelowOrEqual:
        DFG_CRASH("no comparison of BigInts");
    }
    SELF(unblessedBooleanResult)(j, r, node);
    return true;
}
static void compileHeapBigIntEquality(J *j, DFGNode *node)
{
    if (tryCompileHeapBigIntCompareWithZero(j, node, Equal))
        return;
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    DFG_GPR_REUSE(result, left);
    const Reg r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), a, HeapBigIntUse);
    SELF(speculateCellKind)(j, CHILD(1), b, HeapBigIntUse);
    DFGRegisterOperand_use(&left);
    DFGRegisterOperand_use(&right);
    const Jump notEqualCase = branch64_crr(M, NotEqual, a, b);
    move_ir(M, T(1), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notEqualCase);
    SELF(silentSpillAllRegisters)(j, r);
    SELF(callOperationWithoutExceptionCheck)(j, OPERATION(CompareHeapBigIntEq), r, ARGS(REG(a), REG(b)));
    SELF(silentFillAllRegisters)(j);
    Jump_link(M, done);
    unblessedBooleanResultUsed(j, r, node);
}
/// Four operations by the condition: LessThan, LessThanOrEqual, GreaterThan, GreaterThanOrEqual.
#define BY_CONDITION(condition, name) \
    ((condition) == LessThan ? OPERATION(name##Less) : (condition) == LessThanOrEqual ? OPERATION(name##LessEq) : (condition) == GreaterThan ? OPERATION(name##Greater) : (condition) == GreaterThanOrEqual ? OPERATION(name##GreaterEq) : (DFG_CRASH("no order"), NULL))
static void compileHeapBigIntCompare(J *j, DFGNode *node, RelationalCondition condition)
{
    if (tryCompileHeapBigIntCompareWithZero(j, node, condition))
        return;
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculateCellKind)(j, CHILD(0), a, HeapBigIntUse);
    SELF(speculateCellKind)(j, CHILD(1), b, HeapBigIntUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperationWithoutExceptionCheck)(j, BY_CONDITION(condition, CompareHeapBigInt), r, ARGS(REG(a), REG(b)));
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileStringCompare(J *j, DFGNode *node, RelationalCondition condition)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculateCellKind)(j, CHILD(0), a, StringUse);
    SELF(speculateCellKind)(j, CHILD(1), b, StringUse);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(flushRegisters)(j);
    SELF(callOperation)(j, BY_CONDITION(condition, CompareString), r, ARGS(REALM, REG(a), REG(b)));
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileStringIdentCompare(J *j, DFGNode *node, RelationalCondition condition)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    const Reg a = DFG_reg(left), b = DFG_reg(right), r = DFG_reg(result), x = DFG_reg(leftTemp), y = DFG_reg(rightTemp);
    SELF(speculateCellKind)(j, CHILD(0), a, StringUse);
    SELF(speculateCellKind)(j, CHILD(1), b, StringUse);
    SELF(speculateStringIdentAndLoadStorage)(j, CHILD(0), a, x);
    SELF(speculateStringIdentAndLoadStorage)(j, CHILD(1), b, y);
    SELF(flushRegisters)(j);
    SELF(callOperationWithoutExceptionCheck)(j, BY_CONDITION(condition, CompareStringImpl), r, ARGS(REG(x), REG(y)));
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileStringIdentEquality(J *j, DFGNode *node)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    const Reg a = DFG_reg(left), b = DFG_reg(right), x = DFG_reg(leftTemp), y = DFG_reg(rightTemp);
    SELF(speculateCellKind)(j, CHILD(0), a, StringUse);
    SELF(speculateCellKind)(j, CHILD(1), b, StringUse);
    SELF(speculateStringIdentAndLoadStorage)(j, CHILD(0), a, x);
    SELF(speculateStringIdentAndLoadStorage)(j, CHILD(1), b, y);
    compare64_crrr(M, Equal, x, y, x);
    SELF(unblessedBooleanResult)(j, x, node);
}
static void compileStringIdentToNotStringVarEquality(J *j, DFGNode *node, DFGEdge stringEdge, DFGEdge notStringVarEdge)
{
    DFG_OPERAND(left, SpeculateCell, stringEdge);
    DFG_OPERAND_MANUAL(right, JSValue, notStringVarEdge);
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    const Reg x = DFG_reg(leftTemp), y = DFG_reg(rightTemp), a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculateCellKind)(j, stringEdge, a, StringUse);
    SELF(speculateStringIdentAndLoadStorage)(j, stringEdge, a, x);
    move_ir(M, T(ValueFalse), y);
    JumpList notString = { 0 };
    JumpList_append(M, &notString, branchIfNotCell(M, b));
    JumpList_append(M, &notString, branchIfNotString(M, b));
    SELF(speculateStringIdentAndLoadStorage)(j, notStringVarEdge, b, y);
    compare64_crrr(M, Equal, x, y, y);
    JumpList_link(M, &notString);
    SELF(unblessedBooleanResult)(j, y, node);
}
static void compileBitwiseStrictEq(J *j, DFGNode *node)
{
    DFG_OPERAND_MANUAL(op1, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(op2, JSValue, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg a = DFG_reg(op1), b = DFG_reg(op2), r = DFG_reg(result);
    SELF(speculate)(j, CHILD(0));
    SELF(speculate)(j, CHILD(1));
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
/// The letters of a text that is known here, NULL for a rope. The thread of the runtime may resolve it meanwhile, so the fiber is read once.
static const StringImpl *resolvedLetters(JSValue v)
{
    if (!v || !JSValue_isCell(v) || JSValue_asCell(v)->type != StringType)
        return NULL;
    const uintptr_t fiber = __atomic_load_n(&((const JSString *)JSValue_asCell(v))->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)fiber;
}
/// Letters that the source has as an atom: they stay as long as the code, so their address may stand in it.
static const StringImpl *tryGetAtomConstant(J *j, DFGEdge e)
{
    const DFGNode *node = DFGEdge_node(e);
    const StringImpl *letters = NULL;
    if (!node)
        return NULL;
    JSValue v = 0;
    if (node->op == DFG_LazyJSConstant) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(node);
        if (lazy->kind == DFG_KnownStringImpl)
            letters = lazy->letters;
        else
            v = lazy->value->value;
    } else if (DFGNode_hasConstant(node))
        v = DFGNode_constant(node)->value;
    if (!letters)
        letters = resolvedLetters(v);
    if (!letters || !(letters->hashAndFlags & StringImpl_flagIsAtom))
        return NULL;
    DesiredIdentifiers_ensure(j->graph->arena, &((DFGPlan *)(void *)j->graph->plan)->identifiers, letters->atom);
    return letters;
}
typedef struct StringEquality { JumpList slowCase, ropeCase; Label falseResult, done; Reg left, right, leftTemp, rightTemp; const StringImpl *leftAtom, *rightAtom; DFGSilentRegisterSavePlans plans; EmitArg realm; } StringEquality;
static void loadStringLength(J *j, Reg string, Reg result)
{
    load64_mr(M, FIELD(string, JSString, fiber), result);
    const Jump isRope = branchIfRopeStringImpl(M, result);
    load32_mr(M, FIELD(result, StringImpl, length), result);
    const Jump lengthLoaded = MacroAssembler_jump(M);
    Jump_link(M, isRope);
    load32_mr(M, FIELD(string, JSRopeString, length), result);
    Jump_link(M, lengthLoaded);
}
static void generateStringEqualitySlowPath(J *j, DFGSlowPathGenerator *self)
{
    StringEquality *s = self->data;
    JumpList_link(M, &s->ropeCase);
    if (s->leftAtom && !s->rightAtom) {
        loadStringLength(j, s->right, s->rightTemp);
        Jump_linkTo(M, branch32_cri(M, NotEqual, s->rightTemp, T((int32_t)s->leftAtom->length)), s->falseResult);
    } else if (s->rightAtom && !s->leftAtom) {
        loadStringLength(j, s->left, s->leftTemp);
        Jump_linkTo(M, branch32_cri(M, NotEqual, s->leftTemp, T((int32_t)s->rightAtom->length)), s->falseResult);
    } else if (!s->leftAtom && !s->rightAtom) {
        loadStringLength(j, s->left, s->leftTemp);
        loadStringLength(j, s->right, s->rightTemp);
        Jump_linkTo(M, branch32_crr(M, NotEqual, s->leftTemp, s->rightTemp), s->falseResult);
    }
    JumpList_link(M, &s->slowCase);
    SELF(callOperationWithSilentSpill)(j, &s->plans, JITThunks_getByGenerator(j->vm, stringEqualThunkGenerator), s->leftTemp, ARGS(s->realm, REG(s->left), REG(s->right)));
    Jump_linkTo(M, MacroAssembler_jump(M), s->done);
}
/// `left` and `right` are texts here, or a jump of `fastTrue` or `fastFalse` was taken. Compared from the end, by bytes below 8 and else by words; the head once more as a whole word.
static void compareStrings(J *j, DFGNode *node, Reg left, Reg right, Reg length, Reg leftTemp, Reg rightTemp, Reg leftTemp2, Reg rightTemp2, const JumpList *fastTrue, const JumpList *fastFalse, DFGEdge leftEdge, DFGEdge rightEdge)
{
    StringEquality *s = Arena_allocate(j->graph->arena, sizeof *s);
    *s = (StringEquality){ .left = left, .right = right, .leftTemp = leftTemp, .rightTemp = rightTemp, .leftAtom = tryGetAtomConstant(j, leftEdge), .rightAtom = tryGetAtomConstant(j, rightEdge), .realm = REALM };
    const StringImpl *leftAtom = s->leftAtom, *rightAtom = s->rightAtom;
    JumpList trueCase = { 0 }, falseCase = { 0 };
    Vector_for(fastTrue, i)
        JumpList_append(M, &trueCase, fastTrue->data[i]);
    Vector_for(fastFalse, i)
        JumpList_append(M, &falseCase, fastFalse->data[i]);
    if (!leftAtom) {
        load64_mr(M, FIELD(left, JSString, fiber), leftTemp);
        JumpList_append(M, &s->ropeCase, branchIfRopeStringImpl(M, leftTemp));
    }
    if (!rightAtom) {
        load64_mr(M, FIELD(right, JSString, fiber), rightTemp);
        JumpList_append(M, &s->ropeCase, branchIfRopeStringImpl(M, rightTemp));
    }
    if (leftAtom || rightAtom) {
        const StringImpl *known = leftAtom ? leftAtom : rightAtom;
        const Reg other = leftAtom ? rightTemp : leftTemp;
        const bool is8Bit = known->hashAndFlags & StringImpl_flagIs8Bit, areBoth = leftAtom && rightAtom;
        if (!areBoth)
            JumpList_append(M, &falseCase, branch32_cmi(M, NotEqual, FIELD(other, StringImpl, length), T((int32_t)known->length)));
        else if (leftAtom->length != rightAtom->length)
            JumpList_append(M, &falseCase, MacroAssembler_jump(M));
        move_ir(M, T((int32_t)known->length), length);
        if (!known->length)
            JumpList_append(M, &trueCase, MacroAssembler_jump(M));
        if (!areBoth)
            JumpList_append(M, &s->slowCase, branchTest32_cmi(M, is8Bit ? Zero : NonZero, FIELD(other, StringImpl, hashAndFlags), T(StringImpl_flagIs8Bit)));
        else if (is8Bit != !!(rightAtom->hashAndFlags & StringImpl_flagIs8Bit))
            JumpList_append(M, &s->slowCase, MacroAssembler_jump(M));
        if (!is8Bit)
            lshift32_ir(M, T(1), length);
    } else {
        load32_mr(M, FIELD(leftTemp, StringImpl, length), length);
        JumpList_append(M, &falseCase, branch32_cmr(M, NotEqual, FIELD(rightTemp, StringImpl, length), length));
        JumpList_append(M, &trueCase, branchTest32_crr(M, Zero, length, length));
        const Address leftFlags = FIELD(leftTemp, StringImpl, hashAndFlags), rightFlags = FIELD(rightTemp, StringImpl, hashAndFlags);
        const Jump leftIs8Bit = branchTest32_cmi(M, NonZero, leftFlags, T(StringImpl_flagIs8Bit));
        JumpList_append(M, &s->slowCase, branchTest32_cmi(M, NonZero, rightFlags, T(StringImpl_flagIs8Bit)));
        lshift32_ir(M, T(1), length);
        const Jump widthDone = MacroAssembler_jump(M);
        Jump_link(M, leftIs8Bit);
        JumpList_append(M, &s->slowCase, branchTest32_cmi(M, Zero, rightFlags, T(StringImpl_flagIs8Bit)));
        Jump_link(M, widthDone);
    }
    if (leftAtom)
        move_ir(M, T((int64_t)(uintptr_t)leftAtom->data), leftTemp);
    else
        load64_mr(M, FIELD(leftTemp, StringImpl, data), leftTemp);
    if (rightAtom)
        move_ir(M, T((int64_t)(uintptr_t)rightAtom->data), rightTemp);
    else
        load64_mr(M, FIELD(rightTemp, StringImpl, data), rightTemp);
    enum { wordSize = sizeof(void *) };
    const BaseIndex leftAt = { .base = leftTemp, .index = length, .scale = TimesOne }, rightAt = { .base = rightTemp, .index = length, .scale = TimesOne };
    const Jump longString = branch32_cri(M, AboveOrEqual, length, T(wordSize));
    const Label byteLoop = MacroAssembler_label(M);
    sub32_ir(M, T(1), length);
    load8_xr(M, leftAt, leftTemp2);
    load8_xr(M, rightAt, rightTemp2);
    JumpList_append(M, &falseCase, branch32_crr(M, NotEqual, leftTemp2, rightTemp2));
    Jump_linkTo(M, branchTest32_crr(M, NonZero, length, length), byteLoop);
    JumpList_append(M, &trueCase, MacroAssembler_jump(M));
    Jump_link(M, longString);
    const Label wordLoop = MacroAssembler_label(M);
    sub32_ir(M, T(wordSize), length);
    load64_xr(M, leftAt, leftTemp2);
    load64_xr(M, rightAt, rightTemp2);
    JumpList_append(M, &falseCase, branch64_crr(M, NotEqual, leftTemp2, rightTemp2));
    Jump_linkTo(M, branch32_cri(M, AboveOrEqual, length, T(wordSize)), wordLoop);
    JumpList_append(M, &trueCase, branchTest32_crr(M, Zero, length, length));
    load64_mr(M, (Address){ leftTemp, 0 }, leftTemp2);
    load64_mr(M, (Address){ rightTemp, 0 }, rightTemp2);
    JumpList_append(M, &falseCase, branch64_crr(M, NotEqual, leftTemp2, rightTemp2));
    JumpList_link(M, &trueCase);
    move_ir(M, T(ValueTrue), leftTemp);
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &falseCase);
    s->falseResult = MacroAssembler_label(M);
    move_ir(M, T(ValueFalse), leftTemp);
    Jump_link(M, done);
    SELF(silentSavePlans)(j, &s->plans, leftTemp);
    s->done = MacroAssembler_label(M);
    SELF(addSlowPathGenerator)(j, generateStringEqualitySlowPath, s);
    SELF(blessedBooleanResult)(j, leftTemp, node);
}
static void compileStringEquality(J *j, DFGNode *node)
{
    DFG_OPERAND(left, SpeculateCell, CHILD(0));
    DFG_OPERAND(right, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(length);
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    DFG_GPR_REUSE(leftTemp2, left);
    DFG_GPR_REUSE(rightTemp2, right);
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    JumpList fastTrue = { 0 }, fastFalse = { 0 };
    SELF(speculateCellKind)(j, CHILD(0), a, StringUse);
    JumpList_append(M, &fastTrue, branch64_crr(M, Equal, a, b));
    SELF(speculateCellKind)(j, CHILD(1), b, StringUse);
    compareStrings(j, node, a, b, DFG_reg(length), DFG_reg(leftTemp), DFG_reg(rightTemp), DFG_reg(leftTemp2), DFG_reg(rightTemp2), &fastTrue, &fastFalse, CHILD(0), CHILD(1));
}
static void compileStringToUntypedEquality(J *j, DFGNode *node, DFGEdge stringEdge, DFGEdge untypedEdge)
{
    DFG_OPERAND(left, SpeculateCell, stringEdge);
    DFG_OPERAND_MANUAL(right, JSValue, untypedEdge);
    DFG_GPR_TEMPORARY(length);
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    DFG_GPR_REUSE(leftTemp2, left);
    DFG_GPR_TEMPORARY(rightTemp2);
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    JumpList fastTrue = { 0 }, fastFalse = { 0 };
    SELF(speculateCellKind)(j, stringEdge, a, StringUse);
    JumpList_append(M, &fastFalse, branchIfNotCell(M, b));
    JumpList_append(M, &fastTrue, branch64_crr(M, Equal, a, b));
    JumpList_append(M, &fastFalse, branchIfNotString(M, b));
    compareStrings(j, node, a, b, DFG_reg(length), DFG_reg(leftTemp), DFG_reg(rightTemp), DFG_reg(leftTemp2), DFG_reg(rightTemp2), &fastTrue, &fastFalse, stringEdge, DFG_NO_EDGE);
}
static void speculateNotDouble(J *j, DFGEdge e, Reg r)
{
    if (!SELF(needsTypeCheck)(j, e, ~SpecFullDouble))
        return;
    Jump done = { 0 };
    const bool mayBeInt32 = SELF(needsTypeCheck)(j, e, ~SpecInt32Only);
    if (mayBeInt32)
        done = branchIfInt32(M, r);
    SELF(typeCheck)(j, r, e, ~SpecFullDouble, branchIfNumber(M, r));
    if (mayBeInt32)
        Jump_link(M, done);
}
#define MAY_FAIL(edge, type) SELF(needsTypeCheck)(j, edge, type)
static void compileNeitherDoubleNorHeapBigIntToNotDoubleStrictEquality(J *j, DFGNode *node, DFGEdge leftEdge, DFGEdge rightEdge)
{
    DFG_ASSERT(DFGEdge_useKind(leftEdge) == NeitherDoubleNorHeapBigIntUse && DFGEdge_useKind(rightEdge) == NotDoubleUse);
    DFG_OPERAND_MANUAL(left, JSValue, leftEdge);
    DFG_OPERAND_MANUAL(right, JSValue, rightEdge);
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(leftTemp);
    DFG_GPR_TEMPORARY(rightTemp);
    DFG_GPR_REUSE(leftTemp2, left);
    DFG_GPR_REUSE(rightTemp2, right);
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    JumpList trueCase = { 0 }, falseCase = { 0 };
    const Jump notEqual = branch64_crr(M, NotEqual, a, b);
    if (MAY_FAIL(leftEdge, ~SpecFullDouble)) {
        if (MAY_FAIL(leftEdge, ~SpecInt32Only))
            JumpList_append(M, &trueCase, branchIfInt32(M, a));
        SELF(speculationCheckJump)(j, ExitKind_BadType, a, DFGEdge_node(leftEdge), branchIfNumber(M, a));
    }
    if (MAY_FAIL(leftEdge, ~SpecHeapBigInt)) {
        if (MAY_FAIL(leftEdge, SpecCell))
            JumpList_append(M, &trueCase, branchIfNotCell(M, a));
        SELF(speculationCheckJump)(j, ExitKind_BadType, a, DFGEdge_node(leftEdge), branchIfType(M, a, HeapBigIntType, HeapBigIntType));
    }
    JumpList_append(M, &trueCase, MacroAssembler_jump(M));
    Jump_link(M, notEqual);
    speculateNotDouble(j, rightEdge, b);
    speculateNotDouble(j, leftEdge, a);
    if (MAY_FAIL(leftEdge, SpecCellCheck))
        JumpList_append(M, &falseCase, branchIfNotCell(M, a));
    DFG_TYPE_CHECK(a, leftEdge, ~SpecHeapBigInt, branchIfType(M, a, HeapBigIntType, HeapBigIntType));
    if (MAY_FAIL(leftEdge, SpecString))
        JumpList_append(M, &falseCase, branchIfNotString(M, a));
    if (MAY_FAIL(rightEdge, SpecCellCheck))
        JumpList_append(M, &falseCase, branchIfNotCell(M, b));
    if (MAY_FAIL(rightEdge, SpecString))
        JumpList_append(M, &falseCase, branchIfNotString(M, b));
    compareStrings(j, node, a, b, DFG_reg(temp), DFG_reg(leftTemp), DFG_reg(rightTemp), DFG_reg(leftTemp2), DFG_reg(rightTemp2), &trueCase, &falseCase, DFG_NO_EDGE, DFG_NO_EDGE);
}
static void compileNotDoubleNeitherDoubleNorHeapBigIntNorStringStrictEquality(J *j, DFGNode *node, DFGEdge notDouble, DFGEdge neither)
{
    DFG_OPERAND_MANUAL(left, JSValue, notDouble);
    DFG_OPERAND_MANUAL(right, JSValue, neither);
    DFG_GPR_REUSE2(result, left, right);
    const Reg a = DFG_reg(left), b = DFG_reg(right), r = DFG_reg(result);
    SELF(speculate)(j, notDouble);
    SELF(speculate)(j, neither);
    compare64_crrr(M, Equal, a, b, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compilePeepHoleNotDoubleNeitherDoubleNorHeapBigIntNorStringStrictEquality(J *j, DFGNode *branch, DFGEdge notDouble, DFGEdge neither)
{
    DFG_OPERAND_MANUAL(left, JSValue, notDouble);
    DFG_OPERAND_MANUAL(right, JSValue, neither);
    const Reg a = DFG_reg(left), b = DFG_reg(right);
    SELF(speculate)(j, notDouble);
    SELF(speculate)(j, neither);
    branchOnEqualCells(j, a, b, endsOf(branch));
}
#define LowestOfHighBits (INT64_C(1) << 49)
/// The jump: one of the two is a double. An int32 plus 1 << 49 runs over and leaves no high bit, what is no number has that one bit, so only doubles come to 1 << 50 and above.
static Jump branchIfOneIsDouble(J *j, Reg a, Reg b, Reg r, Reg scratch)
{
    move_rr(M, a, r);
    move_rr(M, b, scratch);
    add64_ir(M, T(LowestOfHighBits), r);
    add64_ir(M, T(LowestOfHighBits), scratch);
    or64_rrr(M, scratch, r, r);
    return branch64_cri(M, AboveOrEqual, r, T(LowestOfHighBits << 1));
}
static void nonSpeculativePeepholeStrictEq(J *j, DFGNode *node, DFGNode *branch)
{
    Ends to = endsOf(branch);
    const bool invert = swapIfTakenIsNext(j, &to);
    DFG_ASSERT(isBinaryUseKind(node, UntypedUse));
    DFG_OPERAND_MANUAL(arg1, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(arg2, JSValue, CHILD(1));
    const Reg a = DFG_reg(arg1), b = DFG_reg(arg2);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    DFGRegisterOperand_use(&arg1);
    DFGRegisterOperand_use(&arg2);
    if (isKnownCell(j, CHILD(0)) && isKnownCell(j, CHILD(1))) {
        BRANCH_TO(branch64_crr(M, Equal, a, b), invert ? to.notTaken : to.taken);
        SELF(callOperationWithSilentSpill)(j, NULL, OPERATION(CompareStrictEqCell), r, ARGS(REALM, REG(a), REG(b)));
    } else {
        JumpList slowPath = { 0 };
        DFG_GPR_TEMPORARY(scratch);
        JumpList_append(M, &slowPath, branchIfOneIsDouble(j, a, b, r, DFG_reg(scratch)));
        BRANCH_TO(branch64_crr(M, Equal, a, b), invert ? to.notTaken : to.taken);
        or64_rrr(M, a, b, r);
        JumpList_append(M, &slowPath, branchIfCell(M, r));
        FORCE_JUMP(invert ? to.taken : to.notTaken);
        SELF(addSlowPathGeneratorForCall)(j, &slowPath, OPERATION(CompareStrictEq), r, ARGS(REALM, REG(a), REG(b)));
    }
    BRANCH_TO(branchTest32_crr(M, invert ? Zero : NonZero, r, r), to.taken);
    SELF(jumpTo)(j, to.notTaken);
}
static void genericJSValueNonPeepholeStrictEq(J *j, DFGNode *node)
{
    DFG_OPERAND_MANUAL(arg1, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(arg2, JSValue, CHILD(1));
    const Reg a = DFG_reg(arg1), b = DFG_reg(arg2);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    DFGRegisterOperand_use(&arg1);
    DFGRegisterOperand_use(&arg2);
    if (isKnownCell(j, CHILD(0)) && isKnownCell(j, CHILD(1))) {
        const Jump notEqualCase = branch64_crr(M, NotEqual, a, b);
        move_ir(M, T(1), r);
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, notEqualCase);
        SELF(callOperationWithSilentSpill)(j, NULL, OPERATION(CompareStrictEqCell), r, ARGS(REALM, REG(a), REG(b)));
        Jump_link(M, done);
        unblessedBooleanResultUsed(j, r, node);
        return;
    }
    JumpList slowPath = { 0 };
    DFG_GPR_TEMPORARY(scratch);
    JumpList_append(M, &slowPath, branchIfOneIsDouble(j, a, b, r, DFG_reg(scratch)));
    compare64_crrr(M, Equal, a, b, r);
    const Jump done = branchTest64_crr(M, NonZero, r, r);
    or64_rrr(M, a, b, r);
    JumpList_append(M, &slowPath, branchIfCell(M, r));
    move_ir(M, T(0), r);
    SELF(addSlowPathGeneratorForCall)(j, &slowPath, OPERATION(CompareStrictEq), r, ARGS(REALM, REG(a), REG(b)));
    Jump_link(M, done);
    unblessedBooleanResultUsed(j, r, node);
}
/// The rest of compilePeepHoleBranch and of its likes in compileStrictEq: the operands are used up, and the branch counts as written.
static bool finishPeepHole(J *j, DFGNode *node, uint32_t at)
{
    SELF(use)(j, CHILD(0));
    SELF(use)(j, CHILD(1));
    j->indexInBlock = at;
    j->currentNode = j->block->nodes.data[at];
    return true;
}
/// True if the comparison was written together with the branch behind it.
static bool compilePeepHoleBranch(J *j, DFGNode *node, RelationalCondition condition, DoubleCondition doubleCondition, const void *operation)
{
    const uint32_t at = SELF(detectPeepHoleBranch)(j);
    if (at == UINT32_MAX)
        return false;
    DFGNode *branch = j->block->nodes.data[at];
    DFG_ASSERT(node->refCount - !!(node->flags & NodeMustGenerate) == 1);
    if (isBinaryUseKind(node, Int32Use))
        compilePeepHoleInt32Branch(j, node, branch, condition);
    else if (isBinaryUseKind(node, Int52RepUse))
        compilePeepHoleInt52Branch(j, node, branch, condition);
    else if (isBinaryUseKind(node, StringUse) || isBinaryUseKind(node, StringIdentUse))
        return false;
    else if (isBinaryUseKind(node, DoubleRepUse))
        compilePeepHoleDoubleBranch(j, node, branch, doubleCondition);
    else if (node->op == DFG_CompareEq && isBinaryUseKind(node, BooleanUse))
        compilePeepHoleBooleanBranch(j, node, branch, condition);
    else if (node->op == DFG_CompareEq && isBinaryUseKind(node, SymbolUse))
        compilePeepHoleSymbolEquality(j, node, branch);
    else if (node->op == DFG_CompareEq && isBinaryUseKind(node, ObjectUse))
        compilePeepHoleObjectEquality(j, node, branch);
    else if (node->op == DFG_CompareEq && isBinaryUseKinds(node, ObjectUse, ObjectOrOtherUse))
        compilePeepHoleObjectToObjectOrOtherEquality(j, CHILD(0), CHILD(1), branch);
    else if (node->op == DFG_CompareEq && isBinaryUseKinds(node, ObjectOrOtherUse, ObjectUse))
        compilePeepHoleObjectToObjectOrOtherEquality(j, CHILD(1), CHILD(0), branch);
    else if (node->op == DFG_CompareEq && !SELF(needsTypeCheck)(j, CHILD(0), SpecOther))
        nonSpeculativePeepholeBranchNullOrUndefined(j, node, CHILD(1), branch);
    else if (node->op == DFG_CompareEq && !SELF(needsTypeCheck)(j, CHILD(1), SpecOther))
        nonSpeculativePeepholeBranchNullOrUndefined(j, node, CHILD(0), branch);
    else {
        genericJSValuePeepholeBranch(j, node, branch, condition, operation);
        j->indexInBlock = at;
        j->currentNode = branch;
        return true;
    }
    return finishPeepHole(j, node, at);
}
static void compare(J *j, DFGNode *node, RelationalCondition condition, DoubleCondition doubleCondition, const void *operation)
{
    if (compilePeepHoleBranch(j, node, condition, doubleCondition, operation))
        return;
    const bool isEq = node->op == DFG_CompareEq;
    if (isBinaryUseKind(node, Int32Use))
        compileInt32Compare(j, node, condition);
    else if (isBinaryUseKind(node, Int52RepUse))
        compileInt52Compare(j, node, condition);
    else if (isBinaryUseKind(node, DoubleRepUse))
        compileDoubleCompare(j, node, doubleCondition);
    else if (isBinaryUseKind(node, StringUse) && isEq)
        compileStringEquality(j, node);
    else if (isBinaryUseKind(node, StringUse))
        compileStringCompare(j, node, condition);
    else if (isBinaryUseKind(node, StringIdentUse) && isEq)
        compileStringIdentEquality(j, node);
    else if (isBinaryUseKind(node, StringIdentUse))
        compileStringIdentCompare(j, node, condition);
    else if (isBinaryUseKind(node, HeapBigIntUse) && isEq)
        compileHeapBigIntEquality(j, node);
    else if (isBinaryUseKind(node, HeapBigIntUse))
        compileHeapBigIntCompare(j, node, condition);
    else if (isEq && isBinaryUseKind(node, BooleanUse))
        compileBooleanCompare(j, node, condition);
    else if (isEq && isBinaryUseKind(node, SymbolUse))
        compileSymbolEquality(j, node);
    else if (isEq && isBinaryUseKind(node, ObjectUse))
        compileObjectEquality(j, node);
    else if (isEq && isBinaryUseKinds(node, ObjectUse, ObjectOrOtherUse))
        compileObjectToObjectOrOtherEquality(j, node, CHILD(0), CHILD(1));
    else if (isEq && isBinaryUseKinds(node, ObjectOrOtherUse, ObjectUse))
        compileObjectToObjectOrOtherEquality(j, node, CHILD(1), CHILD(0));
    else if (isEq && !SELF(needsTypeCheck)(j, CHILD(0), SpecOther))
        nonSpeculativeNonPeepholeCompareNullOrUndefined(j, node, CHILD(1));
    else if (isEq && !SELF(needsTypeCheck)(j, CHILD(1), SpecOther))
        nonSpeculativeNonPeepholeCompareNullOrUndefined(j, node, CHILD(0));
    else
        genericJSValueNonPeepholeCompare(j, node, condition, operation);
}
NODE(CompareLess) { compare(j, node, LessThan, DoubleLessThanAndOrdered, OPERATION(CompareLess)); }
NODE(CompareLessEq) { compare(j, node, LessThanOrEqual, DoubleLessThanOrEqualAndOrdered, OPERATION(CompareLessEq)); }
NODE(CompareGreater) { compare(j, node, GreaterThan, DoubleGreaterThanAndOrdered, OPERATION(CompareGreater)); }
NODE(CompareGreaterEq) { compare(j, node, GreaterThanOrEqual, DoubleGreaterThanOrEqualAndOrdered, OPERATION(CompareGreaterEq)); }
NODE(CompareEq) { compare(j, node, Equal, DoubleEqualAndOrdered, OPERATION(CompareEq)); }
NODE(CompareStrictEq)
{
    const uint32_t at = SELF(detectPeepHoleBranch)(j);
    DFGNode *branch = at == UINT32_MAX ? NULL : j->block->nodes.data[at];
    const DFGEdge left = CHILD(0), right = CHILD(1);
#define EITHER(fused, alone) do { if (branch) { fused; finishPeepHole(j, node, at); } else alone; return; } while (0)
#define SYMMETRIC(a, b) (isBinaryUseKinds(node, a, b) || isBinaryUseKinds(node, b, a))
    if (isBinaryUseKind(node, BooleanUse))
        EITHER(compilePeepHoleBooleanBranch(j, node, branch, Equal), compileBooleanCompare(j, node, Equal));
    if (isBinaryUseKind(node, Int32Use))
        EITHER(compilePeepHoleInt32Branch(j, node, branch, Equal), compileInt32Compare(j, node, Equal));
    if (isBinaryUseKind(node, Int52RepUse))
        EITHER(compilePeepHoleInt52Branch(j, node, branch, Equal), compileInt52Compare(j, node, Equal));
    if (isBinaryUseKind(node, DoubleRepUse))
        EITHER(compilePeepHoleDoubleBranch(j, node, branch, DoubleEqualAndOrdered), compileDoubleCompare(j, node, DoubleEqualAndOrdered));
    if (isBinaryUseKind(node, SymbolUse))
        EITHER(compilePeepHoleSymbolEquality(j, node, branch), compileSymbolEquality(j, node));
    if (SYMMETRIC(NotDoubleUse, NeitherDoubleNorHeapBigIntNorStringUse)) {
        const bool isFirst = USE(0) == NotDoubleUse;
        const DFGEdge notDouble = isFirst ? left : right, neither = isFirst ? right : left;
        EITHER(compilePeepHoleNotDoubleNeitherDoubleNorHeapBigIntNorStringStrictEquality(j, branch, notDouble, neither), compileNotDoubleNeitherDoubleNorHeapBigIntNorStringStrictEquality(j, node, notDouble, neither));
    }
    if (isBinaryUseKinds(node, NeitherDoubleNorHeapBigIntUse, NotDoubleUse))
        compileNeitherDoubleNorHeapBigIntToNotDoubleStrictEquality(j, node, left, right);
    else if (isBinaryUseKinds(node, NotDoubleUse, NeitherDoubleNorHeapBigIntUse))
        compileNeitherDoubleNorHeapBigIntToNotDoubleStrictEquality(j, node, right, left);
    else if (isBinaryUseKind(node, HeapBigIntUse))
        compileHeapBigIntEquality(j, node);
    else if (isBinaryUseKinds(node, SymbolUse, UntypedUse))
        compileSymbolUntypedEquality(j, node, left, right);
    else if (isBinaryUseKinds(node, UntypedUse, SymbolUse))
        compileSymbolUntypedEquality(j, node, right, left);
    else if (isBinaryUseKind(node, StringUse))
        compileStringEquality(j, node);
    else if (isBinaryUseKind(node, StringIdentUse))
        compileStringIdentEquality(j, node);
    else if (isBinaryUseKinds(node, ObjectUse, UntypedUse))
        EITHER(compilePeepHoleObjectStrictEquality(j, left, right, branch), compileObjectStrictEquality(j, node, left, right));
    else if (isBinaryUseKinds(node, UntypedUse, ObjectUse))
        EITHER(compilePeepHoleObjectStrictEquality(j, right, left, branch), compileObjectStrictEquality(j, node, right, left));
    else if (isBinaryUseKind(node, ObjectUse))
        EITHER(compilePeepHoleObjectEquality(j, node, branch), compileObjectEquality(j, node));
    else if (SYMMETRIC(BooleanUse, UntypedUse) || isBinaryUseKind(node, OtherUse) || SYMMETRIC(OtherUse, UntypedUse) || isBinaryUseKind(node, MiscUse) || SYMMETRIC(MiscUse, UntypedUse))
        compileBitwiseStrictEq(j, node);
    else if (isBinaryUseKinds(node, StringIdentUse, NotStringVarUse))
        compileStringIdentToNotStringVarEquality(j, node, left, right);
    else if (isBinaryUseKinds(node, NotStringVarUse, StringIdentUse))
        compileStringIdentToNotStringVarEquality(j, node, right, left);
    else if (isBinaryUseKinds(node, StringUse, UntypedUse))
        compileStringToUntypedEquality(j, node, left, right);
    else if (isBinaryUseKinds(node, UntypedUse, StringUse))
        compileStringToUntypedEquality(j, node, right, left);
    else if (branch) {
        nonSpeculativePeepholeStrictEq(j, node, branch);
        j->indexInBlock = at;
        j->currentNode = branch;
    } else
        genericJSValueNonPeepholeStrictEq(j, node);
#undef EITHER
#undef SYMMETRIC
}
NODE(CompareEqPtr)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(value), r = DFG_reg(result);
    SELF(loadLinkableConstant)(j, SELF(cellConstant)(j, JSValue_asCell(DFGNode_cellOperand(node)->value)), r);
    compare64_crrr(M, Equal, v, r, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(SameValue)
{
    if (isBinaryUseKind(node, DoubleRepUse)) {
        DFG_OPERAND(arg1, SpeculateDouble, CHILD(0));
        DFG_OPERAND(arg2, SpeculateDouble, CHILD(1));
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(temp);
        DFG_GPR_TEMPORARY(temp2);
        const Reg a = DFG_reg(arg1), b = DFG_reg(arg2), r = DFG_reg(result), t = DFG_reg(temp), t2 = DFG_reg(temp2);
        moveDoubleTo64_fr(M, a, t);
        moveDoubleTo64_fr(M, b, t2);
        const Jump trueCase = branch64_crr(M, Equal, t, t2);
        compareDouble_cffr(M, DoubleNotEqualOrUnordered, a, a, t);
        compareDouble_cffr(M, DoubleNotEqualOrUnordered, b, b, t2);
        and32_rrr(M, t, t2, r);
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, trueCase);
        move_ir(M, T(1), r);
        Jump_link(M, done);
        SELF(unblessedBooleanResult)(j, r, node);
        return;
    }
    DFG_ASSERT(isBinaryUseKind(node, UntypedUse));
    DFG_OPERAND(arg1, JSValue, CHILD(0));
    DFG_OPERAND(arg2, JSValue, CHILD(1));
    const Reg a = DFG_reg(arg1), b = DFG_reg(arg2);
    DFGRegisterOperand_use(&arg1);
    DFGRegisterOperand_use(&arg2);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperation)(j, OPERATION(SameValue), r, ARGS(REALM, REG(a), REG(b)));
    unblessedBooleanResultUsed(j, r, node);
}
NODE(CompareBelow) { compileInt32Compare(j, node, Below); }
NODE(CompareBelowEq) { compileInt32Compare(j, node, BelowOrEqual); }

/// Truth of an object, null or undefined. An object of this realm that says it is undefined leaves the code.
static void emitObjectOrOtherBranch(J *j, DFGNode *node, DFGEdge e, Ends to)
{
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(scratch);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    MAYBE_OPERAND(structure);
    if (mayMasquerade)
        structure = DFGRegisterOperand_temporary(j);
    const Reg v = DFG_reg(value), temp = DFG_reg(scratch);
    const Jump notCell = branchIfNotCell(M, v);
    DFG_TYPE_CHECK(v, e, ~SpecCellCheck | SpecObject, branchIfNotObject(M, v));
    if (mayMasquerade) {
        const Jump isNot = branchTest8_cmi(M, Zero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined));
        emitLoadStructure(M, v, structure.reg);
        SELF(speculationCheckJump)(j, ExitKind_BadType, v, DFGEdge_node(e), SELF(branchLinkableConstantAt)(j, Equal, FIELD(structure.reg, Structure, realm), SELF(globalObjectConstant)(j, node->origin.semantic)));
        Jump_link(M, isNot);
    }
    FORCE_JUMP(to.taken);
    Jump_link(M, notCell);
    DFG_TYPE_CHECK(v, e, SpecCellCheck | SpecOther, branchIfNotOther(M, v, temp));
    SELF(jumpTo)(j, to.notTaken);
    SELF(noResult)(j, node);
}
static void emitStringBranch(J *j, DFGNode *node, DFGEdge e, Ends to)
{
    DFG_OPERAND(string, SpeculateCell, e);
    const Reg s = DFG_reg(string);
    SELF(speculateCellKind)(j, e, s, StringUse);
    BRANCH_TO(SELF(branchLinkableConstant)(j, Equal, s, SELF(cellConstant)(j, &jsEmptyString(j->vm)->cell)), to.notTaken);
    SELF(jumpTo)(j, to.taken);
    SELF(noResult)(j, node);
}
static void emitStringOrOtherBranch(J *j, DFGNode *node, DFGEdge e, Ends to)
{
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(scratch);
    const Reg v = DFG_reg(value), temp = DFG_reg(scratch);
    const Jump notCell = branchIfNotCell(M, v);
    DFG_TYPE_CHECK(v, e, ~SpecCellCheck | SpecString, branchIfNotString(M, v));
    BRANCH_TO(SELF(branchLinkableConstant)(j, Equal, v, SELF(cellConstant)(j, &jsEmptyString(j->vm)->cell)), to.notTaken);
    FORCE_JUMP(to.taken);
    Jump_link(M, notCell);
    DFG_TYPE_CHECK(v, e, SpecCellCheck | SpecOther, branchIfNotOther(M, v, temp));
    SELF(jumpTo)(j, to.notTaken);
    SELF(noResult)(j, node);
}
/// The order of the questions: cell (text, BigInt, any other), boolean, int32, double, else false. What the types say already is not asked.
static void emitUntypedBranch(J *j, DFGNode *node, DFGEdge e, Ends to)
{
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_FPR_TEMPORARY(fprValue);
    DFG_FPR_TEMPORARY(fprTemp);
    const Reg v = DFG_reg(value), temp1 = DFG_reg(scratch1), temp2 = DFG_reg(scratch2), f = DFG_reg(fprValue), fTemp = DFG_reg(fprTemp);
#define MAY_BE_OTHER_THAN(type) SELF(needsTypeCheck)(j, e, type)
    if (MAY_BE_OTHER_THAN(~SpecCell)) {
        const bool isDefinitelyCell = !MAY_BE_OTHER_THAN(SpecCell);
        Jump skipCell = { 0 };
        if (!isDefinitelyCell)
            skipCell = branchIfNotCell(M, v);
        if (MAY_BE_OTHER_THAN(~SpecString)) {
            const bool isDefinitelyString = !MAY_BE_OTHER_THAN(SpecString | ~SpecCellCheck);
            Jump skipString = { 0 };
            if (!isDefinitelyString)
                skipString = branchIfNotString(M, v);
            BRANCH_TO(SELF(branchLinkableConstant)(j, Equal, v, SELF(cellConstant)(j, &jsEmptyString(j->vm)->cell)), to.notTaken);
            FORCE_JUMP(to.taken);
            if (!isDefinitelyString)
                Jump_link(M, skipString);
        }
        if (MAY_BE_OTHER_THAN(~SpecHeapBigInt)) {
            const bool isDefinitelyHeapBigInt = !MAY_BE_OTHER_THAN(SpecHeapBigInt | ~SpecCellCheck);
            Jump skipHeapBigInt = { 0 };
            if (!isDefinitelyHeapBigInt)
                skipHeapBigInt = branchIfNotType(M, v, HeapBigIntType, HeapBigIntType);
            BRANCH_TO(branchTest32_cmi(M, NonZero, FIELD(v, JSBigInt, length), T(-1)), to.taken);
            FORCE_JUMP(to.notTaken);
            if (!isDefinitelyHeapBigInt)
                Jump_link(M, skipHeapBigInt);
        }
        if (!masqueradesAsUndefinedWatchpointSetIsStillValid(j)) {
            BRANCH_TO(branchTest8_cmi(M, Zero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined)), to.taken);
            emitLoadStructure(M, v, temp1);
            SELF(loadLinkableConstant)(j, SELF(globalObjectConstant)(j, node->origin.semantic), temp2);
            BRANCH_TO(branch64_cmr(M, NotEqual, FIELD(temp1, Structure, realm), temp2), to.taken);
            FORCE_JUMP(to.notTaken);
        } else
            FORCE_JUMP(to.taken);
        if (!isDefinitelyCell)
            Jump_link(M, skipCell);
    }
    if (MAY_BE_OTHER_THAN(~SpecBoolean)) {
        BRANCH_TO(branch64_cri(M, Equal, v, T(ValueFalse)), to.notTaken);
        BRANCH_TO(branch64_cri(M, Equal, v, T(ValueTrue)), to.taken);
    }
    if (MAY_BE_OTHER_THAN(~SpecInt32Only)) {
        BRANCH_TO(branch64_crr(M, Above, v, numberTagRegister), to.taken);
        BRANCH_TO(branch64_crr(M, Equal, v, numberTagRegister), to.notTaken);
    }
    if (MAY_BE_OTHER_THAN(~SpecFullDouble)) {
        const bool isDefinitelyDouble = !MAY_BE_OTHER_THAN(SpecCell | SpecBoolean | SpecInt32Only | SpecFullDouble);
        Jump skipDouble = { 0 };
        if (!isDefinitelyDouble)
            skipDouble = branchIfNotNumber(M, v);
        unboxDouble(M, v, temp1, f);
        BRANCH_TO(branchDoubleZeroOrNaN_ff(M, f, fTemp), to.notTaken);
        FORCE_JUMP(to.taken);
        if (!isDefinitelyDouble)
            Jump_link(M, skipDouble);
    }
#undef MAY_BE_OTHER_THAN
    SELF(jumpTo)(j, to.notTaken);
    SELF(noResult)(j, node);
}
NODE(Branch)
{
    Ends to = endsOf(node);
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = DFGEdge_useKind(e);
    if (use == ObjectOrOtherUse)
        emitObjectOrOtherBranch(j, node, e, to);
    else if (use == Int32Use) {
        const ResultCondition condition = swapIfTakenIsNext(j, &to) ? Zero : NonZero;
        DFG_OPERAND(value, SpeculateInt32, e);
        const Reg v = DFG_reg(value);
        BRANCH_TO(branchTest32_crr(M, condition, v, v), to.taken);
        SELF(jumpTo)(j, to.notTaken);
        SELF(noResult)(j, node);
    } else if (use == DoubleRepUse) {
        DFG_OPERAND(value, SpeculateDouble, e);
        DFG_FPR_TEMPORARY(scratch);
        const Reg v = DFG_reg(value);
        BRANCH_TO(branchDoubleNonZero_ff(M, v, DFG_reg(scratch)), to.taken);
        SELF(jumpTo)(j, to.notTaken);
        SELF(noResult)(j, node);
    } else if (use == StringUse)
        emitStringBranch(j, node, e, to);
    else if (use == StringOrOtherUse)
        emitStringOrOtherBranch(j, node, e, to);
    else if (use == BooleanUse || use == KnownBooleanUse) {
        DFG_OPERAND_MANUAL(value, JSValue, e);
        const Reg v = DFG_reg(value);
        if (!SELF(needsTypeCheck)(j, e, SpecBoolean)) {
            const ResultCondition condition = swapIfTakenIsNext(j, &to) ? Zero : NonZero;
            BRANCH_TO(branchTest32_cri(M, condition, v, T(1)), to.taken);
            SELF(jumpTo)(j, to.notTaken);
        } else {
            BRANCH_TO(branch64_cri(M, Equal, v, T(ValueFalse)), to.notTaken);
            BRANCH_TO(branch64_cri(M, Equal, v, T(ValueTrue)), to.taken);
            SELF(typeCheck)(j, v, e, SpecBoolean, MacroAssembler_jump(M));
        }
        SELF(noResult)(j, node);
    } else if (use == UntypedUse)
        emitUntypedBranch(j, node, e, to);
    else
        DFG_CRASH("Bad use kind");
}

/// ToBoolean, and LogicalNot with `invert`.
static void compileToBooleanObjectOrOther(J *j, DFGNode *node, bool invert)
{
    const DFGEdge e = CHILD(0);
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(result);
    const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
    MAYBE_OPERAND(structure);
    if (mayMasquerade)
        structure = DFGRegisterOperand_temporary(j);
    const Reg v = DFG_reg(value), r = DFG_reg(result);
    const Jump notCell = branchIfNotCell(M, v);
    DFG_TYPE_CHECK(v, e, ~SpecCellCheck | SpecObject, branchIfNotObject(M, v));
    if (mayMasquerade) {
        const Jump isNot = branchTest8_cmi(M, Zero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined));
        emitLoadStructure(M, v, structure.reg);
        SELF(speculationCheckJump)(j, ExitKind_BadType, v, DFGEdge_node(e), SELF(branchLinkableConstantAt)(j, Equal, FIELD(structure.reg, Structure, realm), SELF(globalObjectConstant)(j, node->origin.semantic)));
        Jump_link(M, isNot);
    }
    move_ir(M, T(invert ? ValueFalse : ValueTrue), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notCell);
    DFG_TYPE_CHECK(v, e, SpecCellCheck | SpecOther, branchIfNotOther(M, v, r));
    move_ir(M, T(invert ? ValueTrue : ValueFalse), r);
    Jump_link(M, done);
    SELF(blessedBooleanResult)(j, r, node);
}
static void compileToBooleanString(J *j, DFGNode *node, bool invert)
{
    DFG_OPERAND(string, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(string);
    SELF(speculateCellKind)(j, CHILD(0), s, StringUse);
    DFG_GPR_TEMPORARY(eq);
    const Reg r = DFG_reg(eq);
    SELF(loadLinkableConstant)(j, SELF(cellConstant)(j, &jsEmptyString(j->vm)->cell), r);
    compare64_crrr(M, invert ? Equal : NotEqual, s, r, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileToBooleanStringOrOther(J *j, DFGNode *node, bool invert)
{
    const DFGEdge e = CHILD(0);
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(temp);
    const Reg v = DFG_reg(value), r = DFG_reg(temp);
    const Jump notCell = branchIfNotCell(M, v);
    DFG_TYPE_CHECK(v, e, ~SpecCellCheck | SpecString, branchIfNotString(M, v));
    SELF(loadLinkableConstant)(j, SELF(cellConstant)(j, &jsEmptyString(j->vm)->cell), r);
    compare64_crrr(M, invert ? Equal : NotEqual, v, r, r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, notCell);
    DFG_TYPE_CHECK(v, e, SpecCellCheck | SpecOther, branchIfNotOther(M, v, r));
    move_ir(M, T(invert), r);
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileToBoolean(J *j, DFGNode *node, bool invert)
{
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = DFGEdge_useKind(e);
    if (use == ObjectOrOtherUse)
        compileToBooleanObjectOrOther(j, node, invert);
    else if (use == Int32Use) {
        DFG_OPERAND(value, SpeculateInt32, e);
        DFG_GPR_REUSE(result, value);
        const Reg r = DFG_reg(result);
        compare32_crir(M, invert ? Equal : NotEqual, DFG_reg(value), T(0), r);
        or32_ir(M, T(ValueFalse), r);
        SELF(blessedBooleanResult)(j, r, node);
    } else if (use == DoubleRepUse) {
        DFG_OPERAND(value, SpeculateDouble, e);
        DFG_FPR_TEMPORARY(scratch);
        DFG_GPR_TEMPORARY(result);
        const Reg f = DFG_reg(value), zero = DFG_reg(scratch), r = DFG_reg(result);
        moveZeroToDouble_f(M, zero);
        compareDouble_cffr(M, invert ? DoubleEqualOrUnordered : DoubleNotEqualAndOrdered, f, zero, r);
        or32_ir(M, T(ValueFalse), r);
        SELF(blessedBooleanResult)(j, r, node);
    } else if (use == BooleanUse || use == KnownBooleanUse) {
        if (!SELF(needsTypeCheck)(j, e, SpecBoolean)) {
            DFG_OPERAND(value, SpeculateBoolean, e);
            DFG_GPR_REUSE(result, value);
            if (invert)
                xor32_irr(M, T(1), DFG_reg(value), DFG_reg(result));
            else
                move_rr(M, DFG_reg(value), DFG_reg(result));
            SELF(blessedBooleanResult)(j, DFG_reg(result), node);
            return;
        }
        DFG_OPERAND_MANUAL(value, JSValue, e);
        DFG_GPR_TEMPORARY(result);
        const Reg v = DFG_reg(value), r = DFG_reg(result);
        xor64_irr(M, T(ValueFalse), v, r);
        SELF(typeCheck)(j, v, e, SpecBoolean, branchTest64_cri(M, NonZero, r, T(~1)));
        xor64_ir(M, T(invert ? ValueTrue : ValueFalse), r);
        SELF(blessedBooleanResult)(j, r, node);
    } else if (use == UntypedUse) {
        DFG_OPERAND(arg1, JSValue, e);
        DFG_GPR_TEMPORARY(result);
        const Reg v = DFG_reg(arg1), r = DFG_reg(result);
        DFG_FPR_TEMPORARY(valueFPR);
        DFG_FPR_TEMPORARY(tempFPR);
        const bool mayMasquerade = !masqueradesAsUndefinedWatchpointSetIsStillValid(j);
        MAYBE_OPERAND(scratch);
        if (mayMasquerade)
            scratch = DFGRegisterOperand_temporary(j);
        emitConvertValueToBoolean(M, j->vm, v, r, scratch.reg, DFG_reg(valueFPR), DFG_reg(tempFPR), mayMasquerade, DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject, invert);
        or32_ir(M, T(ValueFalse), r);
        SELF(blessedBooleanResult)(j, r, node);
    } else if (use == StringUse)
        compileToBooleanString(j, node, invert);
    else if (use == StringOrOtherUse)
        compileToBooleanStringOrOther(j, node, invert);
    else
        DFG_CRASH("Bad use kind");
}
NODE(ToBoolean) { compileToBoolean(j, node, false); }
NODE(LogicalNot) { compileToBoolean(j, node, true); }

static void addBranches(J *j, const JumpList *jumps, DFGBasicBlock *destination)
{
    Vector_for(jumps, i)
        BRANCH_TO(jumps->data[i], destination);
}
/// `value` is overwritten. Without a table: a tree of comparisons.
static void emitSwitchIntJump(J *j, DFGSwitchData *data, Reg value, Reg scratch)
{
    if (data->switchTableIndex == UINT32_MAX) {
        int64_t *cases = Arena_allocate(j->graph->arena, (data->cases.size + 1) * sizeof *cases);
        Vector_for(&data->cases, i)
            cases[i] = DFGLazyJSValue_switchLookupValue(&data->cases.data[i].value, (DFGSwitchKind)data->kind);
        BinarySwitch *binarySwitch = BinarySwitch_new(M, value, cases, data->cases.size, false);
        uint32_t caseIndex;
        while (BinarySwitch_advance(binarySwitch, &caseIndex))
            FORCE_JUMP(data->cases.data[caseIndex].target.block);
        addBranches(j, BinarySwitch_fallThrough(binarySwitch), data->fallThrough.block);
        return;
    }
    const struct SimpleJumpTable *table = SELF(ensureSimpleJumpTable)(j, data);
    sub32_ir(M, ScriptImm(table->min), value);
    BRANCH_TO(branch32_cri(M, AboveOrEqual, value, ScriptImm((int32_t)table->size)), data->fallThrough.block);
    move_ir(M, T((int64_t)(uintptr_t)table->ctiOffsets), scratch);
    farJump_x(M, (BaseIndex){ .base = scratch, .index = value, .scale = TimesEight });
}
static void emitSwitchImm(J *j, DFGNode *node, DFGSwitchData *data)
{
    if (USE(0) == Int32Use) {
        DFG_OPERAND(value, SpeculateInt32, CHILD(0));
        const Reg v = DFG_reg(value);
        DFG_GPR_REUSE(target, value);
        DFG_GPR_TEMPORARY(scratch);
        const Reg to = DFG_reg(target), temp = DFG_reg(scratch);
        move_rr(M, v, to);
        emitSwitchIntJump(j, data, to, temp);
        SELF(noResult)(j, node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_FPR_TEMPORARY(scratch3);
    DFG_FPR_TEMPORARY(scratch4);
    const Reg v = DFG_reg(value), temp1 = DFG_reg(scratch1), temp2 = DFG_reg(scratch2), f3 = DFG_reg(scratch3), f4 = DFG_reg(scratch4);
    const Jump notInt32 = branchIfNotInt32(M, v);
    move_rr(M, v, temp1);
    const Label dispatch = MacroAssembler_label(M);
    emitSwitchIntJump(j, data, temp1, temp2);
    Jump_link(M, notInt32);
    JumpList failureCases = { 0 };
    JumpList_append(M, &failureCases, branchIfNotNumber(M, v));
    unboxDouble(M, v, temp1, f3);
    branchConvertDoubleToInt32(M, f3, temp1, &failureCases, f4, false);
    addBranches(j, &failureCases, data->fallThrough.block);
    Jump_linkTo(M, MacroAssembler_jump(M), dispatch);
    SELF(noResult)(j, node);
}
static bool canBeRope(J *j, DFGEdge e)
{
    const DFGAbstractValue *known = DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e)));
    return known->type & SpecString & ~SpecStringResolved && !resolvedLetters(known->value) && DFGEdge_node(e)->op != DFG_LazyJSConstant;
}
/// `value` is a text here and is overwritten.
static void emitSwitchCharStringJump(J *j, DFGNode *node, DFGSwitchData *data, Reg value, Reg scratch, DFGEdge stringEdge)
{
    load64_mr(M, FIELD(value, JSString, fiber), scratch);
    if (canBeRope(j, stringEdge)) {
        JumpList isRope = { 0 };
        JumpList_append(M, &isRope, branchIfRopeStringImpl(M, scratch));
        SELF(addSlowPathGeneratorForCall)(j, &isRope, OPERATION(ResolveRope), scratch, ARGS(REALM, REG(value)));
    }
    BRANCH_TO(branch32_cmi(M, NotEqual, FIELD(scratch, StringImpl, length), T(1)), data->fallThrough.block);
    load64_mr(M, FIELD(scratch, StringImpl, data), value);
    const Jump is8Bit = branchTest32_cmi(M, NonZero, FIELD(scratch, StringImpl, hashAndFlags), T(StringImpl_flagIs8Bit));
    load16_mr(M, (Address){ value, 0 }, scratch);
    const Jump ready = MacroAssembler_jump(M);
    Jump_link(M, is8Bit);
    load8_mr(M, (Address){ value, 0 }, scratch);
    Jump_link(M, ready);
    emitSwitchIntJump(j, data, scratch, value);
}
static void emitSwitchChar(J *j, DFGNode *node, DFGSwitchData *data)
{
    if (USE(0) == StringUse) {
        DFG_OPERAND(op1, SpeculateCell, CHILD(0));
        DFG_GPR_TEMPORARY(temp);
        const Reg v = DFG_reg(op1), t = DFG_reg(temp);
        SELF(speculateCellKind)(j, CHILD(0), v, StringUse);
        DFGRegisterOperand_use(&op1);
        emitSwitchCharStringJump(j, node, data, v, t, CHILD(0));
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(op1, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(temp);
    const Reg v = DFG_reg(op1), t = DFG_reg(temp);
    DFGRegisterOperand_use(&op1);
    BRANCH_TO(branchIfNotCell(M, v), data->fallThrough.block);
    BRANCH_TO(branchIfNotString(M, v), data->fallThrough.block);
    emitSwitchCharStringJump(j, node, data, v, t, CHILD(0));
}

typedef struct StringSwitchCase { const StringImpl *string; DFGBasicBlock *target; } StringSwitchCase;
static uint8_t letterAt(const StringImpl *s, uint32_t i) { return ((const uint8_t *)s->data)[i]; }
/// Letter by letter, and what is the beginning of another text comes in front of it.
static bool comesBefore(const StringImpl *a, const StringImpl *b)
{
    for (uint32_t i = 0; i < a->length && i < b->length; i++) {
        if (letterAt(a, i) != letterAt(b, i))
            return letterAt(a, i) < letterAt(b, i);
    }
    return a->length < b->length;
}
/// `cases` from `begin` to `end` agree with the text in their first `numChecked` letters; the text has at least, or with `checkedExactLength` just, `alreadyCheckedLength` letters.
static void emitBinarySwitchStringRecurse(J *j, DFGSwitchData *data, const StringSwitchCase *cases, uint32_t numChecked, uint32_t begin, uint32_t end, Reg buffer, Reg length, Reg temp, uint32_t alreadyCheckedLength, bool checkedExactLength)
{
    if (begin == end) {
        FORCE_JUMP(data->fallThrough.block);
        return;
    }
    const StringImpl *first = cases[begin].string;
    uint32_t minLength = first->length, commonChars = minLength;
    bool allLengthsEqual = true;
    for (uint32_t i = begin + 1; i < end; i++) {
        const StringImpl *other = cases[i].string;
        uint32_t myCommonChars = numChecked;
        while (myCommonChars < first->length && myCommonChars < other->length && letterAt(first, myCommonChars) == letterAt(other, myCommonChars))
            myCommonChars++;
        commonChars = myCommonChars < commonChars ? myCommonChars : commonChars;
        allLengthsEqual = allLengthsEqual && minLength == other->length;
        minLength = other->length < minLength ? other->length : minLength;
    }
    DFG_ASSERT(!checkedExactLength || (alreadyCheckedLength == minLength && allLengthsEqual));
    DFG_ASSERT(minLength >= commonChars);
    if (!allLengthsEqual && alreadyCheckedLength < minLength)
        BRANCH_TO(branch32_cri(M, Below, length, ScriptImm((int32_t)minLength)), data->fallThrough.block);
    if (allLengthsEqual && (alreadyCheckedLength < minLength || !checkedExactLength))
        BRANCH_TO(branch32_cri(M, NotEqual, length, ScriptImm((int32_t)minLength)), data->fallThrough.block);
    for (uint32_t i = numChecked; i < commonChars; i++)
        BRANCH_TO(branch8_cmi(M, NotEqual, (Address){ buffer, (int32_t)i }, T(letterAt(first, i))), data->fallThrough.block);
    if (minLength == commonChars) {
        DFG_ASSERT(first->length == commonChars);
        if (allLengthsEqual) {
            DFG_ASSERT(end == begin + 1);
            FORCE_JUMP(cases[begin].target);
            return;
        }
        BRANCH_TO(branch32_cri(M, Equal, length, ScriptImm((int32_t)commonChars)), cases[begin].target);
        emitBinarySwitchStringRecurse(j, data, cases, commonChars, begin + 1, end, buffer, length, temp, minLength + 1, false);
        return;
    }
    DFG_ASSERT(end >= begin + 2);
    load8_mr(M, (Address){ buffer, (int32_t)commonChars }, temp);
    typedef struct CharacterCase { uint32_t begin, end; } CharacterCase;
    CharacterCase *characterCases = Arena_allocate(j->graph->arena, (end - begin) * sizeof *characterCases);
    int64_t *values = Arena_allocate(j->graph->arena, (end - begin) * sizeof *values);
    uint32_t count = 0;
    for (uint32_t i = begin; i < end; i++) {
        const uint8_t letter = letterAt(cases[i].string, commonChars);
        if (!count || values[count - 1] != letter) {
            values[count] = letter;
            characterCases[count++].begin = i;
        }
        characterCases[count - 1].end = i + 1;
    }
    BinarySwitch *binarySwitch = BinarySwitch_new(M, temp, values, count, false);
    uint32_t caseIndex;
    while (BinarySwitch_advance(binarySwitch, &caseIndex))
        emitBinarySwitchStringRecurse(j, data, cases, commonChars + 1, characterCases[caseIndex].begin, characterCases[caseIndex].end, buffer, length, temp, minLength, allLengthsEqual);
    addBranches(j, BinarySwitch_fallThrough(binarySwitch), data->fallThrough.block);
}
static void emitSwitchStringOnString(J *j, DFGNode *node, DFGSwitchData *data, Reg string, DFGEdge stringEdge)
{
    SELF(ensureStringJumpTable)(j, data);
    const UnlinkedStringJumpTable *unlinkedTable = j->graph->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
    const EmitArg args[] = { REALM, POINTER((uintptr_t)data->switchTableIndex), POINTER(unlinkedTable), REG(string) };
    bool canDoBinarySwitch = true;
    uint32_t totalLength = 0;
    Vector_for(&data->cases, i) {
        const StringImpl *letters = data->cases.data[i].value.letters;
        DFG_ASSERT(data->cases.data[i].value.kind == DFG_KnownStringImpl);
        if (!(letters->hashAndFlags & StringImpl_flagIs8Bit) || letters->length > Options.maximumBinaryStringSwitchCaseLength) {
            canDoBinarySwitch = false;
            break;
        }
        totalLength += letters->length;
    }
    if (!canDoBinarySwitch || totalLength > Options.maximumBinaryStringSwitchTotalLength) {
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, OPERATION(SwitchString), string, 4, args);
        farJump_r(M, string);
        return;
    }
    DFG_GPR_TEMPORARY(lengthOf);
    DFG_GPR_TEMPORARY(tempOf);
    const Reg length = DFG_reg(lengthOf), temp = DFG_reg(tempOf);
    const bool mayBeRope = canBeRope(j, stringEdge);
    JumpList slowCases = { 0 };
    Jump isRope = { 0 };
    load64_mr(M, FIELD(string, JSString, fiber), temp);
    if (mayBeRope)
        isRope = branchIfRopeStringImpl(M, temp);
    load32_mr(M, FIELD(temp, StringImpl, length), length);
    JumpList_append(M, &slowCases, branchTest32_cmi(M, Zero, FIELD(temp, StringImpl, hashAndFlags), T(StringImpl_flagIs8Bit)));
    load64_mr(M, FIELD(temp, StringImpl, data), string);
    if (mayBeRope) {
        JumpList atBinarySwitch = { 0 }, notReadableInPlace = { 0 };
        JumpList_append(M, &atBinarySwitch, MacroAssembler_jump(M));
        Jump_link(M, isRope);
        JumpList_append(M, &notReadableInPlace, branchTest64_cri(M, Zero, temp, T(isSubstringInPointer)));
        load64_mr(M, FIELD(string, JSRopeString, fiber1Lower), temp);
        and64_ir(M, T(INT64_C(0xffffffffffff)), temp);
        load64_mr(M, FIELD(temp, JSString, fiber), temp);
        JumpList_append(M, &notReadableInPlace, branchTest32_cmi(M, Zero, FIELD(temp, StringImpl, hashAndFlags), T(StringImpl_flagIs8Bit)));
        load32_mr(M, FIELD(string, JSRopeString, fiber2Lower), length);
        load64_mr(M, FIELD(temp, StringImpl, data), temp);
        add64_rr(M, length, temp);
        load32_mr(M, FIELD(string, JSRopeString, length), length);
        move_rr(M, temp, string);
        JumpList_append(M, &atBinarySwitch, MacroAssembler_jump(M));
        JumpList_link(M, &notReadableInPlace);
        load32_mr(M, FIELD(string, JSRopeString, length), temp);
        sub32_ir(M, T((int32_t)unlinkedTable->minLength), temp);
        BRANCH_TO(branch32_cri(M, Above, temp, T((int32_t)(unlinkedTable->maxLength - unlinkedTable->minLength))), data->fallThrough.block);
        JumpList_append(M, &slowCases, MacroAssembler_jump(M));
        JumpList_link(M, &atBinarySwitch);
    }
    StringSwitchCase *cases = Arena_allocate(j->graph->arena, (data->cases.size + 1) * sizeof *cases);
    Vector_for(&data->cases, i) {
        const StringSwitchCase each = { data->cases.data[i].value.letters, data->cases.data[i].target.block };
        uint32_t at = i;
        for (; at && comesBefore(each.string, cases[at - 1].string); at--)
            cases[at] = cases[at - 1];
        cases[at] = each;
    }
    emitBinarySwitchStringRecurse(j, data, cases, 0, 0, data->cases.size, string, length, temp, 0, false);
    JumpList_link(M, &slowCases);
    SELF(callOperationWithSilentSpill)(j, NULL, OPERATION(SwitchString), string, 4, args);
    farJump_r(M, string);
}
static void emitSwitchString(J *j, DFGNode *node, DFGSwitchData *data)
{
    if (USE(0) == StringIdentUse) {
        DFG_OPERAND(op1, SpeculateCell, CHILD(0));
        DFG_GPR_TEMPORARY(temp);
        const Reg v = DFG_reg(op1), t = DFG_reg(temp);
        SELF(speculateCellKind)(j, CHILD(0), v, StringUse);
        SELF(speculateStringIdentAndLoadStorage)(j, CHILD(0), v, t);
        int64_t *values = Arena_allocate(j->graph->arena, (data->cases.size + 1) * sizeof *values);
        Vector_for(&data->cases, i)
            values[i] = (int64_t)(uintptr_t)data->cases.data[i].value.letters;
        BinarySwitch *binarySwitch = BinarySwitch_new(M, t, values, data->cases.size, true);
        uint32_t caseIndex;
        while (BinarySwitch_advance(binarySwitch, &caseIndex))
            FORCE_JUMP(data->cases.data[caseIndex].target.block);
        addBranches(j, BinarySwitch_fallThrough(binarySwitch), data->fallThrough.block);
        SELF(noResult)(j, node);
    } else if (USE(0) == StringUse) {
        DFG_OPERAND(op1, SpeculateCell, CHILD(0));
        const Reg v = DFG_reg(op1);
        SELF(speculateCellKind)(j, CHILD(0), v, StringUse);
        DFGRegisterOperand_use(&op1);
        emitSwitchStringOnString(j, node, data, v, CHILD(0));
    } else {
        DFG_ASSERT(USE(0) == UntypedUse);
        DFG_OPERAND(op1, JSValue, CHILD(0));
        const Reg v = DFG_reg(op1);
        DFGRegisterOperand_use(&op1);
        BRANCH_TO(branchIfNotCell(M, v), data->fallThrough.block);
        BRANCH_TO(branchIfNotString(M, v), data->fallThrough.block);
        emitSwitchStringOnString(j, node, data, v, CHILD(0));
    }
}
NODE(Switch)
{
    DFGSwitchData *data = DFGNode_switchData(node);
    switch ((DFGSwitchKind)data->kind) {
    case DFG_SwitchImm: emitSwitchImm(j, node, data); return;
    case DFG_SwitchChar: emitSwitchChar(j, node, data); return;
    case DFG_SwitchString: emitSwitchString(j, node, data); return;
    case DFG_SwitchCell: break;
    }
    DFG_CRASH("Bad switch kind");
}

static bool hasFloatingPointRounding(void)
{
#if defined(__x86_64__)
    return CPUFeatures_supported() & CPU_SSE4_1;
#else
    return true;
#endif
}
enum { numberOfDigitsForSafeInt32 = 9 };
/// Up to nine digits are read here. From the first letter that is none on, the operation goes on with what has been read.
static void compileToNumberString(J *j, DFGNode *node)
{
    DFG_OPERAND(argument, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(dataOf);
    DFG_GPR_TEMPORARY(lengthOf);
    DFG_GPR_TEMPORARY(indexOf);
    DFG_GPR_TEMPORARY(characterOf);
    const Reg string = DFG_reg(argument), r = DFG_reg(result), data = DFG_reg(dataOf), length = DFG_reg(lengthOf), index = DFG_reg(indexOf), character = DFG_reg(characterOf);
    SELF(speculateCellKind)(j, CHILD(0), string, StringUse);
    JumpList slowCases = { 0 }, notDigit = { 0 };
    load64_mr(M, FIELD(string, JSString, fiber), data);
    if (canBeRope(j, CHILD(0)))
        JumpList_append(M, &slowCases, branchIfRopeStringImpl(M, data));
    load32_mr(M, FIELD(data, StringImpl, length), length);
    sub32_rir(M, length, T(1), character);
    JumpList_append(M, &slowCases, branch32_cri(M, AboveOrEqual, character, T(numberOfDigitsForSafeInt32)));
    JumpList_append(M, &slowCases, branchTest32_cmi(M, Zero, FIELD(data, StringImpl, hashAndFlags), T(StringImpl_flagIs8Bit)));
    load64_mr(M, FIELD(data, StringImpl, data), data);
    move_ir(M, T(0), index);
    move_ir(M, T(0), r);
    const Label loop = MacroAssembler_label(M);
    load8_xr(M, (BaseIndex){ .base = data, .index = index, .scale = TimesOne }, character);
    sub32_ir(M, T('0'), character);
    JumpList_append(M, &notDigit, branch32_cri(M, Above, character, T(9)));
    mul32_irr(M, T(10), r, r);
    add32_rr(M, character, r);
    add32_ir(M, T(1), index);
    Jump_linkTo(M, branch32_crr(M, NotEqual, index, length), loop);
    boxInt32(M, r, r);
    SELF(addSlowPathGeneratorForCall)(j, &notDigit, OPERATION(ToNumberStringAfterInteger), r, ARGS(REALM, REG(string), REG(index), REG(r)));
    SELF(addSlowPathGeneratorForCall)(j, &slowCases, OPERATION(ToNumberString), r, ARGS(REALM, REG(string)));
    SELF(jsValueResult)(j, r, node);
}
NODE(ToNumber)
{
    if (USE(0) == StringUse) {
        compileToNumberString(j, node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    const Reg v = DFG_reg(argument);
    DFG_GPR_REUSE(result, argument);
    const Reg r = DFG_reg(result);
    DFGRegisterOperand_use(&argument);
    if (!(typeOf(j, CHILD(0)) & SpecBytecodeNumber)) {
        SELF(flushRegisters)(j);
        SELF(callOperation)(j, OPERATION(ToNumber), r, ARGS(REALM, REG(v)));
    } else {
        const Jump notNumber = branchIfNotNumber(M, v);
        move_rr(M, v, r);
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, notNumber);
        SELF(callOperationWithSilentSpill)(j, NULL, OPERATION(ToNumber), r, ARGS(REALM, REG(v)));
        Jump_link(M, done);
    }
    SELF(jsValueResultUsed)(j, r, node);
}
NODE(ToNumeric)
{
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    JumpList slowCases = { 0 };
    const Jump notCell = branchIfNotCell(M, v);
    JumpList_append(M, &slowCases, branchIfNotType(M, v, HeapBigIntType, HeapBigIntType));
    const Jump isHeapBigInt = MacroAssembler_jump(M);
    Jump_link(M, notCell);
    JumpList_append(M, &slowCases, branchIfNotNumber(M, v));
    Jump_link(M, isHeapBigInt);
    move_rr(M, v, r);
    SELF(addSlowPathGeneratorForCall)(j, &slowCases, OPERATION(ToNumeric), r, ARGS(REALM, REG(v)));
    SELF(jsValueResult)(j, r, node);
}
NODE(CallNumberConstructor)
{
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    JumpList slowCases = { 0 };
    JumpList_append(M, &slowCases, branchIfNotNumber(M, v));
    move_rr(M, v, r);
    SELF(addSlowPathGeneratorForCall)(j, &slowCases, OPERATION(CallNumberConstructor), r, ARGS(REALM, REG(v)));
    SELF(jsValueResult)(j, r, node);
}
/// The operations for a double ask nobody and throw nothing.
static void callForDouble(J *j, DFGNode *node, const void *operation, bool isBoolean)
{
    DFG_OPERAND(argument, SpeculateDouble, CHILD(0));
    const Reg f = DFG_reg(argument);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperationWithoutExceptionCheck)(j, operation, r, ARGS(REG(f)));
    if (isBoolean)
        SELF(unblessedBooleanResult)(j, r, node);
    else
        SELF(jsValueResult)(j, r, node);
}
NODE(ToIntegerOrInfinity)
{
    if (USE(0) == DoubleRepUse) {
        callForDouble(j, node, OPERATION(ToIntegerOrInfinityDouble), false);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const bool mayBeInt32 = typeOf(j, CHILD(0)) & SpecInt32Only;
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    SELF(flushRegisters)(j);
    Jump isInt32 = { 0 };
    if (mayBeInt32) {
        move_rr(M, v, r);
        isInt32 = branchIfInt32(M, v);
    }
    SELF(callOperation)(j, OPERATION(ToIntegerOrInfinityUntyped), r, ARGS(REALM, REG(v)));
    if (mayBeInt32)
        Jump_link(M, isInt32);
    SELF(jsValueResult)(j, r, node);
}
static void clampNegativeToZero(J *j, Reg v, Reg r)
{
    move_ir(M, T(0), r);
    moveConditionally32_crirrr(M, LessThan, v, T(0), r, v, r);
    zeroExtend32ToWord_rr(M, r, r);
}
NODE(ToLength)
{
    if (USE(0) == Int32Use) {
        DFG_OPERAND(argument, SpeculateInt32, CHILD(0));
        DFG_GPR_TEMPORARY(scratch);
        const Reg v = DFG_reg(argument), r = DFG_reg(scratch);
        clampNegativeToZero(j, v, r);
        SELF(strictInt32Result)(j, r, node);
        return;
    }
    if (USE(0) == DoubleRepUse) {
        callForDouble(j, node, OPERATION(ToLengthDouble), false);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const bool mayBeInt32 = typeOf(j, CHILD(0)) & SpecInt32Only;
    const Reg v = DFG_reg(argument), r = DFG_reg(result);
    SELF(flushRegisters)(j);
    Jump done = { 0 };
    if (mayBeInt32) {
        const Jump isNotInt32 = branchIfNotInt32(M, v);
        clampNegativeToZero(j, v, r);
        boxInt32(M, r, r);
        done = MacroAssembler_jump(M);
        Jump_link(M, isNotInt32);
    }
    SELF(callOperation)(j, OPERATION(ToLengthUntyped), r, ARGS(REALM, REG(v)));
    if (mayBeInt32)
        Jump_link(M, done);
    SELF(jsValueResult)(j, r, node);
}

/// isNaN() and isFinite() of the global object: what is no int32 goes to the operation.
static void compileGlobalPredicate(J *j, DFGNode *node, const void *operation, bool resultForInt32)
{
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(scratch);
    const bool mayBeInt32 = typeOf(j, CHILD(0)) & SpecInt32Only;
    const Reg v = DFG_reg(argument), r = DFG_reg(scratch);
    SELF(flushRegisters)(j);
    Jump isInt32 = { 0 };
    if (mayBeInt32) {
        move_ir(M, T(resultForInt32), r);
        isInt32 = branchIfInt32(M, v);
    }
    SELF(callOperation)(j, operation, r, ARGS(REALM, REG(v)));
    if (mayBeInt32)
        Jump_link(M, isInt32);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(GlobalIsNaN) { compileGlobalPredicate(j, node, OPERATION(IsNaN), false); }
NODE(GlobalIsFinite) { compileGlobalPredicate(j, node, OPERATION(IsFinite), true); }
static void emitDoubleIsNaN(J *j, Reg f, Reg r) { compareDouble_cffr(M, DoubleNotEqualOrUnordered, f, f, r); }
static void emitDoubleIsFinite(J *j, Reg f, Reg r, Reg scratch)
{
    subDouble_fff(M, f, f, scratch);
    compareDouble_cffr(M, DoubleEqualAndOrdered, scratch, scratch, r);
}
static void emitDoubleIsSafeInteger(J *j, Reg f, Reg r, Reg scratch, Reg fScratch, Reg limit)
{
    const double maxSafeInteger = 9007199254740991.0;
    int64_t bits;
    memcpy(&bits, &maxSafeInteger, 8);
    truncDouble_ff(M, f, fScratch);
    compareDouble_cffr(M, DoubleEqualAndOrdered, f, fScratch, r);
    absDouble_ff(M, f, fScratch);
    move64ToDouble_if(M, T(bits), limit);
    compareDouble_cffr(M, DoubleLessThanOrEqualAndOrdered, fScratch, limit, scratch);
    and32_rr(M, scratch, r);
}
/// Behind this the number is in `f`; the jumps have the answer in `r` already.
static JumpList unboxDoubleForNumberPredicate(J *j, DFGEdge e, Reg v, Reg r, Reg f, bool resultForInt32)
{
    const SpeculatedType type = typeOf(j, e);
    JumpList done = { 0 };
    if (type & SpecInt32Only) {
        move_ir(M, T(resultForInt32), r);
        JumpList_append(M, &done, branchIfInt32(M, v));
    }
    if (type & ~SpecFullNumber) {
        move_ir(M, T(0), r);
        JumpList_append(M, &done, branchIfNotNumber(M, v));
    }
    unboxDouble(M, v, r, f);
    return done;
}
NODE(NumberIsNaN)
{
    if (USE(0) == DoubleRepUse) {
        DFG_OPERAND(argument, SpeculateDouble, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        const Reg f = DFG_reg(argument), r = DFG_reg(result);
        emitDoubleIsNaN(j, f, r);
        SELF(unblessedBooleanResult)(j, r, node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_FPR_TEMPORARY(number);
    const Reg v = DFG_reg(argument), r = DFG_reg(result), f = DFG_reg(number);
    JumpList done = unboxDoubleForNumberPredicate(j, CHILD(0), v, r, f, false);
    emitDoubleIsNaN(j, f, r);
    JumpList_link(M, &done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(NumberIsFinite)
{
    if (USE(0) == DoubleRepUse) {
        DFG_OPERAND(argument, SpeculateDouble, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        DFG_FPR_TEMPORARY(scratch);
        const Reg f = DFG_reg(argument), r = DFG_reg(result);
        emitDoubleIsFinite(j, f, r, DFG_reg(scratch));
        SELF(unblessedBooleanResult)(j, r, node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_FPR_TEMPORARY(number);
    DFG_FPR_TEMPORARY(scratch);
    const Reg v = DFG_reg(argument), r = DFG_reg(result), f = DFG_reg(number);
    JumpList done = unboxDoubleForNumberPredicate(j, CHILD(0), v, r, f, true);
    emitDoubleIsFinite(j, f, r, DFG_reg(scratch));
    JumpList_link(M, &done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(NumberIsSafeInteger)
{
    if (USE(0) == DoubleRepUse) {
        if (!hasFloatingPointRounding()) {
            callForDouble(j, node, OPERATION(NumberIsSafeIntegerDouble), true);
            return;
        }
        DFG_OPERAND(argument, SpeculateDouble, CHILD(0));
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(scratch);
        DFG_FPR_TEMPORARY(scratchFloat);
        DFG_FPR_TEMPORARY(limit);
        const Reg f = DFG_reg(argument), r = DFG_reg(result);
        emitDoubleIsSafeInteger(j, f, r, DFG_reg(scratch), DFG_reg(scratchFloat), DFG_reg(limit));
        SELF(unblessedBooleanResult)(j, r, node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(argument, JSValue, CHILD(0));
    if (!hasFloatingPointRounding()) {
        const Reg v = DFG_reg(argument);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        const Reg r = DFG_reg(result);
        SELF(callOperation)(j, OPERATION(NumberIsSafeInteger), r, ARGS(REG(v)));
        SELF(unblessedBooleanResult)(j, r, node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch);
    DFG_FPR_TEMPORARY(number);
    DFG_FPR_TEMPORARY(scratchFloat);
    DFG_FPR_TEMPORARY(limit);
    const Reg v = DFG_reg(argument), r = DFG_reg(result), f = DFG_reg(number);
    JumpList done = unboxDoubleForNumberPredicate(j, CHILD(0), v, r, f, true);
    emitDoubleIsSafeInteger(j, f, r, DFG_reg(scratch), DFG_reg(scratchFloat), DFG_reg(limit));
    JumpList_link(M, &done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(NumberIsInteger)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    DFG_FPR_TEMPORARY(temp1);
    DFG_FPR_TEMPORARY(temp2);
    const Reg r = DFG_reg(result), f1 = DFG_reg(temp1), f2 = DFG_reg(temp2);
    const Jump isInt32 = branchIfInt32(M, v), notNumber = branchIfNotDoubleKnownNotInt32(M, v);
    unboxDouble(M, v, r, f1);
    truncDouble_ff(M, f1, f2);
    subDouble_fff(M, f1, f2, f2);
    moveZeroToDouble_f(M, f1);
    compareDouble_cffr(M, DoubleEqualAndOrdered, f2, f1, r);
    or32_ir(M, T(ValueFalse), r);
    JumpList done = { 0 };
    JumpList_append(M, &done, MacroAssembler_jump(M));
    Jump_link(M, isInt32);
    move_ir(M, T(ValueTrue), r);
    JumpList_append(M, &done, MacroAssembler_jump(M));
    Jump_link(M, notNumber);
    move_ir(M, T(ValueFalse), r);
    JumpList_link(M, &done);
    SELF(blessedBooleanResult)(j, r, node);
}

NODE(IsEmpty)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    compare64_crir(M, Equal, v, T(ValueEmpty), DFG_reg(result));
    SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
}
NODE(IsEmptyStorage)
{
    DFG_OPERAND(keySlot, Storage, CHILD(0));
    const Reg v = DFG_reg(keySlot);
    DFG_GPR_REUSE(result, keySlot);
    compare64_crir(M, Equal, v, T(0), DFG_reg(result));
    SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
}
NODE(TypeOfIsUndefined)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(localGlobalObject);
    DFG_GPR_TEMPORARY(remoteGlobalObject);
    const Reg v = DFG_reg(value), r = DFG_reg(result);
    const Jump isCell = branchIfCell(M, v);
    compare64_crir(M, Equal, v, T(ValueUndefined), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isCell);
    Jump notMasquerading;
    if (masqueradesAsUndefinedWatchpointSetIsStillValid(j)) {
        move_ir(M, T(0), r);
        notMasquerading = MacroAssembler_jump(M);
    } else {
        const Reg local = DFG_reg(localGlobalObject), remote = DFG_reg(remoteGlobalObject);
        const Jump isMasquerading = branchTest8_cmi(M, NonZero, FIELD(v, JSCell, flags), T(MasqueradesAsUndefined));
        move_ir(M, T(0), r);
        notMasquerading = MacroAssembler_jump(M);
        Jump_link(M, isMasquerading);
        SELF(loadLinkableConstant)(j, SELF(globalObjectConstant)(j, node->origin.semantic), local);
        emitLoadStructure(M, v, r);
        load64_mr(M, FIELD(r, Structure, realm), remote);
        compare64_crrr(M, Equal, local, remote, r);
    }
    Jump_link(M, notMasquerading);
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(IsUndefinedOrNull)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    and64_irr(M, T(~(int64_t)UndefinedTag), v, r);
    compare64_crir(M, Equal, r, T(ValueNull), r);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(IsBoolean)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    xor64_irr(M, T(ValueFalse), v, r);
    test64_crir(M, Zero, r, T(~1), r);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(IsNumber)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    test64_crrr(M, NonZero, v, numberTagRegister, r);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(IsObject)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    const Jump isNotCell = branchIfNotCell(M, v);
    compare8_cmir(M, AboveOrEqual, FIELD(v, JSCell, type), T(ObjectType), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isNotCell);
    move_ir(M, T(0), r);
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
/// `opInfo` has the first and the last type that is asked for.
static void compareType(J *j, const DFGNode *node, Reg cell, Reg r)
{
    const uint8_t first = (uint8_t)node->opInfo, last = (uint8_t)(node->opInfo >> 8);
    if (first == last) {
        compare8_cmir(M, Equal, FIELD(cell, JSCell, type), T(first), r);
        return;
    }
    load8_mr(M, FIELD(cell, JSCell, type), r);
    sub32_ir(M, T(first), r);
    compare32_crir(M, BelowOrEqual, r, T(last - first), r);
}
NODE(IsCellWithType)
{
    if (USE(0) == CellUse) {
        DFG_OPERAND(cell, SpeculateCell, CHILD(0));
        const Reg v = DFG_reg(cell);
        DFG_GPR_REUSE(result, cell);
        compareType(j, node, v, DFG_reg(result));
        SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(USE(0) == UntypedUse);
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_REUSE(result, value);
    const Reg r = DFG_reg(result);
    const Jump isNotCell = branchIfNotCell(M, v);
    compareType(j, node, v, r);
    or32_ir(M, T(ValueFalse), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isNotCell);
    move_ir(M, T(ValueFalse), r);
    Jump_link(M, done);
    SELF(blessedBooleanResult)(j, r, node);
}
static Jump branchIfClassHasToBeAsked(J *j, Reg cell) { return branchTest8_cmi(M, NonZero, FIELD(cell, JSCell, flags), T(MasqueradesAsUndefined | OverridesGetCallData)); }
NODE(TypeOfIsObject)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    const Jump isCell = branchIfCell(M, v), isNull = branch64_cri(M, Equal, v, T(ValueNull)), isNonNullNonCell = MacroAssembler_jump(M);
    Jump_link(M, isCell);
    const Jump isFunction = branchIfType(M, v, JSFunctionType, JSFunctionType), notObject = branchIfNotObject(M, v);
    JumpList slowPath = { 0 };
    JumpList_append(M, &slowPath, branchIfClassHasToBeAsked(j, v));
    Jump_link(M, isNull);
    move_ir(M, T(1), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isNonNullNonCell);
    Jump_link(M, isFunction);
    Jump_link(M, notObject);
    move_ir(M, T(0), r);
    SELF(addSlowPathGeneratorForCall)(j, &slowPath, OPERATION(TypeOfIsObject), r, ARGS(REALM, REG(v)));
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
static void compileIsCallable(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    const Jump notCell = branchIfNotCell(M, v), isFunction = branchIfType(M, v, JSFunctionType, JSFunctionType), notObject = branchIfNotObject(M, v);
    JumpList slowPath = { 0 };
    JumpList_append(M, &slowPath, branchIfClassHasToBeAsked(j, v));
    Jump_link(M, notCell);
    Jump_link(M, notObject);
    move_ir(M, T(0), r);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isFunction);
    move_ir(M, T(1), r);
    SELF(addSlowPathGeneratorForCall)(j, &slowPath, operation, r, ARGS(REALM, REG(v)));
    Jump_link(M, done);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(TypeOfIsFunction) { compileIsCallable(j, node, OPERATION(TypeOfIsFunction)); }
NODE(IsCallable) { compileIsCallable(j, node, OPERATION(ObjectIsCallable)); }
NODE(IsConstructor)
{
    DFG_OPERAND(input, JSValue, CHILD(0));
    const Reg v = DFG_reg(input);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    SELF(callOperationWithoutExceptionCheck)(j, OPERATION(IsConstructor), r, ARGS(REALM, REG(v)));
    SELF(unblessedBooleanResult)(j, r, node);
}
static void loadTypeofString(J *j, TypeofType type, Reg r, JumpList *done)
{
    SELF(loadLinkableConstant)(j, SELF(cellConstant)(j, &VM_typeofString(j->vm, type)->cell), r);
    if (done)
        JumpList_append(M, done, MacroAssembler_jump(M));
}
/// emitTypeOf of AssemblyHelpers.h: the questions in its order.
NODE(TypeOf)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Reg v = DFG_reg(value);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    JumpList done = { 0 }, slowPath = { 0 };
    const Jump notCell = branchIfNotCell(M, v), notObject = branchIfNotObject(M, v), notFunction = branchIfNotType(M, v, JSFunctionType, JSFunctionType);
    loadTypeofString(j, TypeofType_Function, r, &done);
    Jump_link(M, notFunction);
    JumpList_append(M, &slowPath, branchIfClassHasToBeAsked(j, v));
    loadTypeofString(j, TypeofType_Object, r, &done);
    Jump_link(M, notObject);
    const Jump notString = branchIfNotString(M, v);
    loadTypeofString(j, TypeofType_String, r, &done);
    Jump_link(M, notString);
    const Jump notHeapBigInt = branchIfNotType(M, v, HeapBigIntType, HeapBigIntType);
    loadTypeofString(j, TypeofType_BigInt, r, &done);
    Jump_link(M, notHeapBigInt);
    loadTypeofString(j, TypeofType_Symbol, r, &done);
    Jump_link(M, notCell);
    const Jump notNumber = branchIfNotNumber(M, v);
    loadTypeofString(j, TypeofType_Number, r, &done);
    Jump_link(M, notNumber);
    const Jump notNull = branch64_cri(M, NotEqual, v, T(ValueNull));
    loadTypeofString(j, TypeofType_Object, r, &done);
    Jump_link(M, notNull);
    const Jump notBoolean = branchIfNotBoolean(M, v, r);
    loadTypeofString(j, TypeofType_Boolean, r, &done);
    Jump_link(M, notBoolean);
    loadTypeofString(j, TypeofType_Undefined, r, NULL);
    JumpList_link(M, &done);
    SELF(addSlowPathGeneratorForCall)(j, &slowPath, OPERATION(TypeOfObject), r, ARGS(REALM, REG(v)));
    SELF(cellResult)(j, r, node);
}
