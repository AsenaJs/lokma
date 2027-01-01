/// JavaScriptCore: b3/B3Value.cpp, B3Value.h, B3Kind.h (BSD, two clauses). Values and the in-place changes of them, written anew in C.
#include "B3Internal.h"

size_t B3Value_sizeForOpcode(B3Opcode opcode)
{
    switch (opcode) {
    B3_CASES_CONSTANT:
        return sizeof(B3ConstValue);
    B3_CASES_LOAD:
    B3_CASES_STORE:
        return sizeof(B3MemoryValue);
    B3_CASES_ATOMIC:
        return sizeof(B3AtomicValue);
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove:
        return sizeof(B3BulkMemoryValue);
    B3_CASES_VECTOR:
        return sizeof(B3SIMDValue);
    B3_CASES_CHECK_MATH:
    case B3_Check:
        return sizeof(B3CheckValue);
    case B3_Patchpoint:
        return sizeof(B3PatchpointValue);
    case B3_ArgumentReg:
        return sizeof(B3ArgumentRegValue);
    case B3_SlotBase:
        return sizeof(B3SlotBaseValue);
    case B3_Set:
    case B3_Get:
        return sizeof(B3VariableValue);
    case B3_Upsilon:
        return sizeof(B3UpsilonValue);
    case B3_Extract:
        return sizeof(B3ExtractValue);
    case B3_Fence:
        return sizeof(B3FenceValue);
    case B3_CCall:
        return sizeof(B3CCallValue);
    case B3_Switch:
        return sizeof(B3SwitchValue);
    case B3_WasmAddress:
        return sizeof(B3WasmAddressValue);
    case B3_WasmBoundsCheck:
        return sizeof(B3WasmBoundsCheckValue);
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_BINARY:
    B3_CASES_DIVISION:
    B3_CASES_COMPARE:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_FramePointer:
    case B3_Select:
    case B3_Phi:
    case B3_Jump:
    case B3_Branch:
    case B3_EntrySwitch:
    case B3_Return:
    case B3_Oops:
        return sizeof(B3Value);
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3Value_sizeForOpcode");
}

bool B3Opcode_hasVarArgs(B3Opcode opcode)
{
    return opcode == B3_CCall || opcode == B3_Patchpoint || B3Opcode_isCheck(opcode);
}

B3Type B3Value_typeFor(B3Kind kind, B3Value *const *children, uint32_t count)
{
    B3Type first = count ? children[0]->type : B3_Void;
    switch ((B3Opcode)kind.opcode) {
    B3_CASES_UNARY:
    B3_CASES_BINARY:
    B3_CASES_DIVISION:
    B3_CASES_CHECK_MATH:
        return first;
    B3_CASES_COMPARE:
    case B3_SExt8:
    case B3_SExt16:
        return B3_Int32;
    case B3_FramePointer:
    case B3_SExt8To64:
    case B3_SExt16To64:
    case B3_SExt32:
    case B3_ZExt32:
        return B3_Int64;
    case B3_Trunc:
        return first == B3_Int64 ? B3_Int32 : B3_Float;
    case B3_FloatToDouble:
    case B3_IToD:
        return B3_Double;
    case B3_DoubleToFloat:
    case B3_IToF:
        return B3_Float;
    case B3_BitwiseCast:
        if (first == B3_Int64)
            return B3_Double;
        if (first == B3_Double)
            return B3_Int64;
        if (first == B3_Int32)
            return B3_Float;
        B3_check(first == B3_Float, "BitwiseCast of this type");
        return B3_Int32;
    case B3_Nop:
    case B3_Jump:
    case B3_Branch:
    case B3_Return:
    case B3_Oops:
    case B3_EntrySwitch:
    case B3_WasmBoundsCheck:
        return B3_Void;
    case B3_Select:
        B3_check(count > 1, "Select without a second child");
        return children[1]->type;
    B3_CASES_CONSTANT:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_VECTOR:
    case B3_MemoryMove:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_WasmAddress:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Check:
    case B3_Upsilon:
    case B3_Phi:
    case B3_Switch:
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("B3Value_typeFor: the type has to be given");
}

static void replaceWith(B3Value *v, B3Opcode opcode, B3Type type, B3Value *child)
{
    v->kind = B3Kind_make(opcode);
    v->type = type;
    v->shape = child ? 1 : 0;
    v->child[0] = child;
    v->child[1] = NULL;
    v->child[2] = NULL;
}

static void replaceWithNopIgnoringType(B3Value *v)
{
    replaceWith(v, B3_Nop, B3_Void, NULL);
}

void B3Value_replaceWithIdentity(B3Value *v, B3Value *with)
{
    B3_check(v->type == with->type && v != with, "replaceWithIdentity");
    if (v->type == B3_Void)
        replaceWithNopIgnoringType(v);
    else
        replaceWith(v, B3_Identity, v->type, with);
}

void B3Value_replaceWithNop(B3Value *v)
{
    B3_check(v->type == B3_Void, "replaceWithNop");
    replaceWithNopIgnoringType(v);
}

void B3Value_replaceWithBottom(B3Procedure *p, B3Value *v, uint32_t at, B3InsertionSet *set)
{
    (void)p;
    if (v->type == B3_Void) {
        B3Value_replaceWithNop(v);
        return;
    }
    if (B3Value_isConstant(v))
        return;
    B3Value_replaceWithIdentity(v, B3InsertionSet_insertBottom(set, at, v->origin, v->type));
}

void B3Value_replaceWithPhi(B3Value *v)
{
    if (v->type == B3_Void) {
        B3Value_replaceWithNop(v);
        return;
    }
    replaceWith(v, B3_Phi, v->type, NULL);
}

void B3BasicBlock_replaceTerminalWithJump(B3BasicBlock *block, B3Value *terminal, B3FrequentedBlock to)
{
    B3_check(block->values.size && Vector_last(&block->values) == terminal, "terminal is not last");
    replaceWith(terminal, B3_Jump, B3_Void, NULL);
    block->successors.size = 0;
    B3BasicBlock_appendSuccessor(block, to);
}

void B3BasicBlock_replaceTerminalWithOops(B3BasicBlock *block, B3Value *terminal)
{
    B3_check(block->values.size && Vector_last(&block->values) == terminal, "terminal is not last");
    replaceWith(terminal, B3_Oops, B3_Void, NULL);
    block->successors.size = 0;
}

bool B3Value_isConstant(const B3Value *v)
{
    return v->kind.opcode >= B3_Const32 && v->kind.opcode <= B3_Const128;
}

B3Value *B3Value_foldIdentity(B3Value *v)
{
    while (v->kind.opcode == B3_Identity)
        v = v->child[0];
    return v;
}

bool B3Value_performSubstitution(B3Value *v)
{
    bool result = false;
    B3Value **children = B3Value_children(v);
    for (uint32_t i = 0; i < B3Value_numChildren(v); i++) {
        if (children[i]->kind.opcode == B3_Identity) {
            result = true;
            children[i] = B3Value_foldIdentity(children[i]);
        }
    }
    return result;
}

/// The answers for the values that ask two others: without them a value that both sides share is asked twice on each level (Bun's fork). When there is no more room the answer is "not known to be".
typedef struct BoolAnswers {
    const B3Value *value[256];
    bool answer[256];
    uint32_t count;
} BoolAnswers;

static bool returnsBool(const B3Value *v, BoolAnswers *answers)
{
    while (v->kind.opcode == B3_Identity)
        v = v->child[0];
    if (v->type != B3_Int32)
        return false;
    B3Opcode opcode = v->kind.opcode;
    if (opcode == B3_Const32)
        return ((const B3ConstValue *)v)->i32 == 0 || ((const B3ConstValue *)v)->i32 == 1;
    if (opcode != B3_BitAnd && opcode != B3_BitOr && opcode != B3_BitXor && opcode != B3_Select)
        return (opcode >= B3_Equal && opcode <= B3_EqualOrUnordered) || opcode == B3_AtomicWeakCAS;
    for (uint32_t i = 0; i < answers->count; i++) {
        if (answers->value[i] == v)
            return answers->answer[i];
    }
    if (answers->count == sizeof answers->answer)
        return false;
    uint32_t place = answers->count++;
    answers->value[place] = v;
    answers->answer[place] = false;
    const B3Value *left = v->child[opcode == B3_Select], *right = v->child[opcode == B3_Select ? 2 : 1];
    bool answer = returnsBool(left, answers);
    if (answer != (opcode == B3_BitAnd))
        answer = returnsBool(right, answers);
    return answers->answer[place] = answer;
}

bool B3Value_returnsBool(const B3Value *v)
{
    BoolAnswers answers;
    answers.count = 0;
    return returnsBool(v, &answers);
}

void B3StackmapValue_append(B3Procedure *p, B3StackmapValue *v, B3Value *child, B3ValueRep rep)
{
    if (rep.kind == B3ValueRep_ColdAny) {
        Vector_append(p->arena, &v->base.list, child);
        return;
    }
    while (v->reps.size < v->base.list.size)
        Vector_append(p->arena, &v->reps, B3ValueRep_make(B3ValueRep_ColdAny));
    Vector_append(p->arena, &v->base.list, child);
    Vector_append(p->arena, &v->reps, rep);
}

void B3StackmapValue_setGenerator(B3StackmapValue *v, B3StackmapGenerator *generator, void *data)
{
    v->generator = generator;
    v->generatorData = data;
}

void B3StackmapValue_clobber(B3StackmapValue *v, RegisterSet set)
{
    v->earlyClobbered.bits |= set.bits;
    v->earlyClobbered.upper |= set.upper;
    v->lateClobbered.bits |= set.bits;
    v->lateClobbered.upper |= set.upper;
}
