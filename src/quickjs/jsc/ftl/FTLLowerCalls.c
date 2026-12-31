/// The lowering of calls, varargs, scopes and arguments (the lowering of calls). JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "FTLLowerArrays.h"
#include "AssemblyHelpers.h"
#include "DFGEffects.h"
#include "CallFrameShuffler.h"
#include "FTLSlowPathCall.h"
#include "LinkBuffer.h"
#include "ScratchRegisterAllocator.h"
#include "call_link.h"
#include "executable.h"
#include "options.h"
#include "plan.h"
#include "thunks.h"
#include <stdlib.h>
#include <string.h>

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define USE(e) DFGEdge_useKind(e)
#define UNSURE(b) FTLWeightedTarget_unsure(b)
enum { Interpreter_maxArguments = 0x100000 };
/// In a generator, where the lowering is long gone.
#define FTL_ASSERT_SITE(x) ((x) ? (void)0 : abort())

static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }

static void generateBoxedDouble(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (data ? sub64_fff : add64_fff)(jit, params->reps[1].reg, params->reps[2].reg, params->reps[0].reg);
}
static LValue shiftDouble(L *l, LValue value, bool isBoxing)
{
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Double);
    B3StackmapValue_append(l->proc, &p->stackmap, value, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_append(l->proc, &p->stackmap, l->numberTagAsDouble, B3ValueRep_make(B3ValueRep_SomeRegister));
    if (isBoxing)
        B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedFPRs());
    B3StackmapValue_setGenerator(&p->stackmap, generateBoxedDouble, isBoxing ? p : NULL);
    p->effects = (B3Effects){ 0 };
    return &p->stackmap.base;
}
static LValue unboxNumberAsDouble(L *l, LValue boxed, DFGNode *node)
{
    FTLOutput *o = &l->out;
    LBasicBlock nanCase = FTLOutput_newBlock(o), intCase = FTLOutput_newBlock(o), nonIntCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, nanCase);
    LValue doubleValue = shiftDouble(l, boxed, false);
    FTLValueFromBlock results[3] = { FTLOutput_anchor(o, doubleValue) };
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, doubleValue, doubleValue), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(nanCase));

    FTLOutput_appendTo(o, nanCase, intCase);
    LValue boxedJSValue = FTLOutput_bitCast(o, boxed, B3_Int64);
    FTLOutput_branch(o, SELF(isInt32)(l, boxedJSValue, SpecFullTop), UNSURE(intCase), UNSURE(nonIntCase));

    FTLOutput_appendTo(o, intCase, nonIntCase);
    results[1] = FTLOutput_anchor(o, FTLOutput_intToDouble(o, SELF(unboxInt32)(l, boxedJSValue)));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, nonIntCase, continuation);
    SELF(speculate)(l, ExitKind_BadType, FTL_NO_VALUE, node, SELF(isNotNumber)(l, boxedJSValue, SpecFullTop));
    results[2] = FTLOutput_anchor(o, doubleValue);
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Double, 3, results);
}

static void loadVariable(L *l, DFGNode *node, B3TypedPointer place)
{
    FTLOutput *o = &l->out;
    if (hasDoubleResult(node))
        SELF(setDouble)(l, unboxNumberAsDouble(l, FTLOutput_loadDouble(o, place), node));
    else
        SELF(setJSValue)(l, FTLOutput_load64(o, place));
}
/// The double form of what is stored, NULL if the value is stored as it is.
static LValue lowBoxedDouble(L *l, DFGEdge e)
{
    if (USE(e) != DoubleRepUse)
        return NULL;
    LValue value = SELF(lowDouble)(l, e);
    if (SELF(provenType)(l, e) & SpecDoubleImpureNaN)
        value = FTLOutput_purifyNaN(&l->out, value);
    return shiftDouble(l, value, true);
}

FTL_NODE(GetScope) { SELF(setJSValue)(l, FTLOutput_loadPtrAt(&l->out, SELF(lowCell)(l, FTL_CHILD1), &l->heaps->JSCallee_scope)); }
FTL_NODE(GetEvalScope) { FTLLowerDFGToB3_compileGetScope(l, node); }
FTL_NODE(SkipScope) { SELF(setJSValue)(l, FTLOutput_loadPtrAt(&l->out, SELF(lowCell)(l, FTL_CHILD1), &l->heaps->JSScope_next)); }
FTL_NODE(GetGlobalObject)
{
    LValue structure = SELF(loadStructure)(l, SELF(lowObject)(l, FTL_CHILD1));
    SELF(setJSValue)(l, FTLOutput_loadPtrAt(&l->out, structure, &l->heaps->Structure_realm));
}
static B3TypedPointer closureVariable(L *l, LValue base, const DFGNode *node) { return FTLOutput_address(&l->out, base, B3IndexedAbstractHeap_at(&l->heaps->JSLexicalEnvironment_variables, (uint32_t)node->opInfo), 0); }
FTL_NODE(GetClosureVar) { loadVariable(l, node, closureVariable(l, SELF(lowCell)(l, FTL_CHILD1), node)); }
FTL_NODE(PutClosureVar)
{
    FTLOutput *o = &l->out;
    LValue asDouble = lowBoxedDouble(l, FTL_CHILD2);
    if (asDouble) {
        FTLOutput_storeDouble(o, asDouble, closureVariable(l, SELF(lowCell)(l, FTL_CHILD1), node));
        return;
    }
    LValue value = SELF(lowJSValue)(l, FTL_CHILD2);
    FTLOutput_store64(o, value, closureVariable(l, SELF(lowCell)(l, FTL_CHILD1), node));
}
FTL_NODE(GetGlobalVar) { loadVariable(l, node, FTLOutput_absolute(&l->out, DFGNode_variablePointer(node))); }
FTL_NODE(GetGlobalLexicalVariable) { FTLLowerDFGToB3_compileGetGlobalVar(l, node); }
FTL_NODE(PutGlobalVariable)
{
    FTLOutput *o = &l->out;
    LValue asDouble = lowBoxedDouble(l, FTL_CHILD2);
    if (asDouble)
        FTLOutput_storeDouble(o, asDouble, FTLOutput_absolute(o, DFGNode_variablePointer(node)));
    else
        FTLOutput_store64(o, SELF(lowJSValue)(l, FTL_CHILD2), FTLOutput_absolute(o, DFGNode_variablePointer(node)));
}

FTL_NODE(GetCallee)
{
    (void)node;
    SELF(setJSValue)(l, FTLOutput_loadPtr(&l->out, SELF(addressFor)(l, CallFrameSlot_callee)));
}
FTL_NODE(SetCallee) { FTLOutput_storePtr(&l->out, SELF(lowCell)(l, FTL_CHILD1), SELF(lowWordFor)(l, CallFrameSlot_callee)); }
FTL_NODE(GetArgumentCountIncludingThis)
{
    const InlineCallFrame *inlined = DFGNode_argumentsInlineCallFrame(node);
    SELF(setInt32)(l, FTLOutput_load32(&l->out, SELF(lowWordFor)(l, inlined ? inlined->argumentCountRegister : CallFrameSlot_argumentCountIncludingThis)));
}
FTL_NODE(SetArgumentCountIncludingThis)
{
    FTLOutput *o = &l->out;
    FTLOutput_store32(o, FTLOutput_constInt32(o, (int32_t)node->opInfo), SELF(lowWordFor)(l, CallFrameSlot_argumentCountIncludingThis));
}
static B3TypedPointer directArgument(L *l, LValue base, const DFGNode *node) { return FTLOutput_address(&l->out, base, B3IndexedAbstractHeap_at(&l->heaps->DirectArguments_storage, (uint32_t)node->opInfo), 0); }
FTL_NODE(GetFromArguments) { SELF(setJSValue)(l, FTLOutput_load64(&l->out, directArgument(l, SELF(lowCell)(l, FTL_CHILD1), node))); }
FTL_NODE(PutToArguments)
{
    LValue value = SELF(lowJSValue)(l, FTL_CHILD2);
    FTLOutput_store64(&l->out, value, directArgument(l, SELF(lowCell)(l, FTL_CHILD1), node));
}

/// AssemblyHelpers::argumentCount and argumentsStart. An inlined frame has the register only if the number of its arguments was not known.
static VirtualRegister argumentCount(L *l, const InlineCallFrame *inlined)
{
    FTL_ASSERT(!inlined || InlineCallFrame_isVarargs(inlined));
    return inlined ? inlined->argumentCountRegister : CallFrameSlot_argumentCountIncludingThis;
}
static VirtualRegister argumentsStart(const InlineCallFrame *inlined)
{
    if (!inlined)
        return CallFrameSlot_firstArgument;
    return inlined->argumentsWithFixupCount <= 1 ? virtualRegisterForLocal(0) : inlined->argumentsWithFixup[1].source.virtualReg;
}
static LValue undefinedValue(L *l) { return FTLOutput_constInt64(&l->out, (int64_t)ValueUndefined); }

FTL_NODE(GetArgument)
{
    FTLOutput *o = &l->out;
    const InlineCallFrame *inlined = l->origin.semantic.inlineCallFrame;
    const int32_t index = (int32_t)node->opInfo;
    LValue count = FTLOutput_load32(o, SELF(lowWordFor)(l, argumentCount(l, inlined)));
    LBasicBlock inBounds = FTLOutput_newBlock(o), outOfBounds = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, FTLOutput_lessThanOrEqual(o, count, FTLOutput_constInt32(o, index)), UNSURE(outOfBounds), UNSURE(inBounds));

    LBasicBlock lastNext = FTLOutput_appendTo(o, inBounds, outOfBounds);
    FTLValueFromBlock results[2] = { FTLOutput_anchor(o, FTLOutput_load64(o, SELF(addressFor)(l, argumentsStart(inlined) + index - 1))) };
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, outOfBounds, continuation);
    results[1] = FTLOutput_anchor(o, undefinedValue(l));
    FTLOutput_jump(o, continuation);

    FTLOutput_appendTo(o, continuation, lastNext);
    SELF(setJSValue)(l, FTLOutput_phi(o, B3_Int64, 2, results));
}

FTL_NODE(GetMyArgumentByVal)
{
    FTLOutput *o = &l->out;
    const InlineCallFrame *inlined = DFGEdge_node(FTL_CHILD1)->origin.semantic.inlineCallFrame;
    const bool mayBeOutOfBounds = node->op == DFG_GetMyArgumentByValOutOfBounds;
    LValue originalIndex = SELF(lowInt32)(l, FTL_CHILD2), countIncludingThis;
    if (inlined && !InlineCallFrame_isVarargs(inlined))
        countIncludingThis = FTLOutput_constInt32(o, (int32_t)inlined->argumentCountIncludingThis);
    else
        countIncludingThis = FTLOutput_load32(o, SELF(lowWordFor)(l, argumentCount(l, inlined)));
    SELF(speculate)(l, ExitKind_NegativeIndex, FTL_NO_VALUE, NULL, FTLOutput_lessThan(o, originalIndex, o->int32Zero));

    LValue count = FTLOutput_sub(o, countIncludingThis, o->int32One), indexToCheck = originalIndex;
    if (node->opInfo) {
        B3CheckValue *check = FTLOutput_speculateAdd(o, indexToCheck, FTLOutput_constInt32(o, (int32_t)node->opInfo));
        SELF(blessSpeculation)(l, check, ExitKind_Overflow, FTL_NO_VALUE, NULL, l->origin);
        indexToCheck = &check->base;
    }
    LValue isOutOfBounds = FTLOutput_aboveOrEqual(o, indexToCheck, count);
    LBasicBlock continuation = NULL, lastNext = NULL;
    FTLValueFromBlock results[2];
    if (mayBeOutOfBounds) {
        LBasicBlock normalCase = FTLOutput_newBlock(o);
        continuation = FTLOutput_newBlock(o);
        results[0] = FTLOutput_anchor(o, undefinedValue(l));
        FTLOutput_branch(o, isOutOfBounds, UNSURE(continuation), UNSURE(normalCase));
        lastNext = FTLOutput_appendTo(o, normalCase, continuation);
    } else
        SELF(speculate)(l, ExitKind_OutOfBounds, FTL_NO_VALUE, NULL, isOutOfBounds);

    LValue result;
    if (inlined && inlined->argumentCountIncludingThis <= 1)
        result = undefinedValue(l);
    else {
        B3TypedPointer base = SELF(addressFor)(l, inlined ? inlined->argumentsWithFixup[0].source.virtualReg : CallFrameSlot_thisArgument);
        LValue pointer = FTLOutput_baseIndexScaled(o, base.value, FTLOutput_zeroExtPtr(o, indexToCheck), FTLScale_Eight, sizeof(JSValue));
        result = FTLOutput_load64(o, (B3TypedPointer){ &l->heaps->variables.atAnyIndex, pointer });
    }
    if (mayBeOutOfBounds) {
        results[1] = FTLOutput_anchor(o, result);
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
        result = FTLOutput_phi(o, B3_Int64, 2, results);
    }
    SELF(setJSValue)(l, result);
}
FTL_NODE(GetMyArgumentByValOutOfBounds) { FTLLowerDFGToB3_compileGetMyArgumentByVal(l, node); }

static LValue realmOf(L *l) { return SELF(weakPointer)(l, (JSCell *)DFG_globalObjectFor(l->graph, l->node)); }
/// JSCellButterfly::toButterfly().
static LValue toButterfly(L *l, LValue cell) { return FTLOutput_addPtr(&l->out, cell, offsetof(JSCellButterfly, values)); }
static B3TypedPointer elementOf(L *l, B3IndexedAbstractHeap *heap, LValue start, LValue index) { return FTLOutput_baseIndex(&l->out, heap, start, index, ValueEmpty, 0); }

FTL_NODE(VarargsLength)
{
    FTLOutput *o = &l->out;
    const DFGEdge arguments = *DFGNode_argumentsChild(node);
    LValue length;
    if (USE(arguments) == KnownCellUse) {
        length = FTLOutput_load32NonNegativeAt(o, toButterfly(l, SELF(lowCell)(l, arguments)), &l->heaps->Butterfly_publicLength);
        SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_above(o, length, FTLOutput_constInt32(o, Interpreter_maxArguments)));
    } else {
        LValue list = SELF(lowJSValue)(l, arguments);
        length = FTL_VM_CALL(l, B3_Int32, SizeOfVarargs, realmOf(l), list, FTLOutput_constInt32(o, (int32_t)DFGNode_loadVarargsData(node)->offset));
    }
    SELF(setInt32)(l, FTLOutput_add(o, length, o->int32One));
}

/// Copies from the end to the front, first the undefined values of parameters that nobody has given.
static void emitLoadVarargsFromContiguousStorage(L *l, B3IndexedAbstractHeap *sourceHeap, LValue sourceStart, LValue lengthIncludingThis)
{
    FTLOutput *o = &l->out;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(l->node);
    LValue length = FTLOutput_sub(o, lengthIncludingThis, o->int32One), targetStart = SELF(addressFor)(l, data->machineStart).value;
    LBasicBlock undefinedLoop = FTLOutput_newBlock(o), mainLoopEntry = FTLOutput_newBlock(o), mainLoop = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LValue lengthAsPtr = FTLOutput_zeroExtPtr(o, length), bound = FTLOutput_constInt64(o, data->mandatoryMinimum);
    FTLValueFromBlock loopBound = FTLOutput_anchor(o, bound);
    FTLOutput_branch(o, FTLOutput_above(o, bound, lengthAsPtr), UNSURE(undefinedLoop), UNSURE(mainLoopEntry));

    LBasicBlock lastNext = FTLOutput_appendTo(o, undefinedLoop, mainLoopEntry);
    LValue previousIndex = FTLOutput_phi(o, B3_Int64, 1, &loopBound), currentIndex = FTLOutput_sub(o, previousIndex, o->intPtrOne);
    FTLOutput_store64(o, undefinedValue(l), elementOf(l, &l->heaps->variables, targetStart, currentIndex));
    FTLOutput_addIncomingToPhi(previousIndex, FTLOutput_anchor(o, currentIndex));
    FTLOutput_branch(o, FTLOutput_above(o, currentIndex, lengthAsPtr), UNSURE(undefinedLoop), UNSURE(mainLoopEntry));

    FTLOutput_appendTo(o, mainLoopEntry, mainLoop);
    loopBound = FTLOutput_anchor(o, lengthAsPtr);
    FTLOutput_branch(o, FTLOutput_notNull(o, lengthAsPtr), UNSURE(mainLoop), UNSURE(continuation));

    FTLOutput_appendTo(o, mainLoop, continuation);
    previousIndex = FTLOutput_phi(o, B3_Int64, 1, &loopBound);
    currentIndex = FTLOutput_sub(o, previousIndex, o->intPtrOne);
    LValue value = FTLOutput_load64(o, elementOf(l, sourceHeap, sourceStart, currentIndex));
    FTLOutput_store64(o, value, elementOf(l, &l->heaps->variables, targetStart, currentIndex));
    FTLOutput_addIncomingToPhi(previousIndex, FTLOutput_anchor(o, currentIndex));
    FTLOutput_branch(o, FTLOutput_isNull(o, currentIndex), UNSURE(continuation), UNSURE(mainLoop));

    FTLOutput_appendTo(o, continuation, lastNext);
}
static void fillMissingVarargsWithUndefined(L *l, LValue targetStart, LValue storeIndex)
{
    FTLOutput *o = &l->out;
    LBasicBlock undefinedLoop = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    FTLValueFromBlock start = FTLOutput_anchor(o, storeIndex);
    LValue bound = FTLOutput_constInt64(o, DFGNode_loadVarargsData(l->node)->mandatoryMinimum);
    FTLOutput_branch(o, FTLOutput_below(o, storeIndex, bound), UNSURE(undefinedLoop), UNSURE(continuation));

    LBasicBlock lastNext = FTLOutput_appendTo(o, undefinedLoop, continuation);
    LValue index = FTLOutput_phi(o, B3_Int64, 1, &start);
    FTLOutput_store64(o, undefinedValue(l), elementOf(l, &l->heaps->variables, targetStart, index));
    LValue next = FTLOutput_add(o, index, FTLOutput_constInt64(o, 1));
    FTLOutput_addIncomingToPhi(index, FTLOutput_anchor(o, next));
    FTLOutput_branch(o, FTLOutput_below(o, next, bound), UNSURE(undefinedLoop), UNSURE(continuation));

    FTLOutput_appendTo(o, continuation, lastNext);
}

FTL_NODE(LoadVarargs)
{
    FTLOutput *o = &l->out;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const DFGEdge arguments = *DFGNode_argumentsChild(node);
    LValue list = SELF(lowJSValueManual)(l, arguments), lengthIncludingThis = SELF(lowInt32)(l, FTL_CHILD1);
    SELF(speculateEdge)(l, arguments);
    if (USE(arguments) == OtherUse) {
        if (!data->limit) {
            SELF(terminate)(l, ExitKind_VarargsOverflow);
            return;
        }
        FTLOutput_store32(o, lengthIncludingThis, SELF(lowWordFor)(l, data->machineCount));
        if (data->mandatoryMinimum)
            fillMissingVarargsWithUndefined(l, SELF(addressFor)(l, data->machineStart).value, o->intPtrZero);
        return;
    }
    FTL_ASSERT(USE(arguments) == UntypedUse || USE(arguments) == KnownCellUse);
    LValue isTooMany = FTLOutput_above(o, lengthIncludingThis, FTLOutput_constInt32(o, (int32_t)data->limit));
    SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_bitOr(o, FTLOutput_isZero32(o, lengthIncludingThis), isTooMany));
    FTLOutput_store32(o, lengthIncludingThis, SELF(lowWordFor)(l, data->machineCount));
    if (USE(arguments) == KnownCellUse) {
        emitLoadVarargsFromContiguousStorage(l, &l->heaps->indexedContiguousProperties, toButterfly(l, SELF(lowCell)(l, arguments)), lengthIncludingThis);
        return;
    }
    LValue machineStart = FTLOutput_lShr(o, FTLOutput_sub(o, SELF(addressFor)(l, data->machineStart).value, l->callFrame), FTLOutput_constInt32(o, 3));
    FTL_VM_CALL(l, B3_Void, LoadVarargs, realmOf(l), FTLOutput_castToInt32(o, machineStart), list, FTLOutput_constInt32(o, (int32_t)data->offset), lengthIncludingThis, FTLOutput_constInt32(o, (int32_t)data->mandatoryMinimum));
}

/// --- Spreads that were never made

/// After DFGNode.h: a marked operand of CallVarargsWithSpread, VarargsLengthWithSpread and LoadVarargsWithSpread is a PhantomSpread over the PhantomCreateRest of a frame, or over a PhantomNewArrayBuffer, or it
/// has a value, the cell of a spread that was made.
static const DFGNode *eliminatedSpreadOf(const DFGNode *operand, DFGNodeType op)
{
    if (operand->op != DFG_PhantomSpread)
        return NULL;
    const DFGNode *inner = DFGEdge_node(operand->children.child[0]);
    return inner->op == op ? inner : NULL;
}
static bool isEliminatedSpread(const DFGNode *node) { return node && (node->op == DFG_PhantomNewArrayWithSpread || node->op == DFG_PhantomNewArrayBuffer || node->op == DFG_PhantomSpread); }

static LValue copyVarargs(L *l, B3IndexedAbstractHeap *sourceHeap, LValue sourceStart, LValue length, LValue targetStart, LValue storeIndex)
{
    FTLOutput *o = &l->out;
    LBasicBlock loop = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    const FTLValueFromBlock startLoadIndex = FTLOutput_anchor(o, o->intPtrZero), startStoreIndex = FTLOutput_anchor(o, storeIndex);
    FTLValueFromBlock ends[2] = { FTLOutput_anchor(o, storeIndex) };
    FTLOutput_branch(o, FTLOutput_isZero64(o, length), UNSURE(continuation), UNSURE(loop));

    LBasicBlock lastNext = FTLOutput_appendTo(o, loop, continuation);
    LValue loopStoreIndex = FTLOutput_phi(o, B3_Int64, 1, &startStoreIndex), loadIndex = FTLOutput_phi(o, B3_Int64, 1, &startLoadIndex);
    LValue value = FTLOutput_load64(o, elementOf(l, sourceHeap, sourceStart, loadIndex));
    FTLOutput_store64(o, value, elementOf(l, &l->heaps->variables, targetStart, loopStoreIndex));
    LValue nextLoadIndex = FTLOutput_add(o, o->intPtrOne, loadIndex), nextStoreIndex = FTLOutput_add(o, o->intPtrOne, loopStoreIndex);
    FTLOutput_addIncomingToPhi(loadIndex, FTLOutput_anchor(o, nextLoadIndex));
    FTLOutput_addIncomingToPhi(loopStoreIndex, FTLOutput_anchor(o, nextStoreIndex));
    ends[1] = FTLOutput_anchor(o, nextStoreIndex);
    FTLOutput_branch(o, FTLOutput_below(o, nextLoadIndex, length), UNSURE(loop), UNSURE(continuation));

    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Int64, 2, ends);
}
static LValue forwardSpread(L *l, const DFGNode *target, LValue targetStart, LValue storeIndex)
{
    FTLOutput *o = &l->out;
    if (target->op == DFG_PhantomSpread)
        return forwardSpread(l, DFGEdge_node(target->children.child[0]), targetStart, storeIndex);
    if (target->op == DFG_PhantomNewArrayWithSpread) {
        const BitVector *isSpread = (const BitVector *)(uintptr_t)target->opInfo;
        for (uint32_t i = 0; i < target->children.list.count; i++) {
            const DFGEdge e = *DFGGraph_varArgChild(l->graph, target, i);
            if (BitVector_get(isSpread, i)) {
                storeIndex = forwardSpread(l, DFGEdge_node(e), targetStart, storeIndex);
                continue;
            }
            FTLOutput_store64(o, SELF(lowJSValue)(l, e), elementOf(l, &l->heaps->variables, targetStart, storeIndex));
            storeIndex = FTLOutput_add(o, o->intPtrOne, storeIndex);
        }
        return storeIndex;
    }
    if (target->op == DFG_PhantomNewArrayBuffer) {
        const JSCellButterfly *list = constantButterfly(target);
        const uint32_t length = list->header.publicLength, room = DFGNode_loadVarargsData(l->node)->limit - 1, stores = length < room ? length : room;
        for (uint32_t i = 0; i < stores; i++)
            FTLOutput_store64(o, FTLOutput_constInt64(o, (int64_t)butterflyValueAt(list, i)), FTLOutput_baseIndex(o, &l->heaps->variables, targetStart, storeIndex, ValueEmpty, (int32_t)i * 8));
        return FTLOutput_add(o, FTLOutput_constInt64(o, length), storeIndex);
    }
    FTL_ASSERT(target->op == DFG_PhantomCreateRest);
    const InlineCallFrame *inlined = frameOf(target);
    LValue sourceStart = SELF(addressFor)(l, argumentsStart(inlined) + (int32_t)skippedByRest(target)).value;
    LValue length = FTLOutput_zeroExtPtr(o, SELF(getSpreadLengthFromInlineCallFrame)(l, inlined, skippedByRest(target)));
    return copyVarargs(l, &l->heaps->variables, sourceStart, length, targetStart, storeIndex);
}
static void forwardVarargsWithSpread(L *l, const DFGNode *arguments)
{
    FTLOutput *o = &l->out;
    const DFGNode *node = l->node;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    LValue lengthIncludingThis = SELF(lowInt32)(l, FTL_CHILD1);
    SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_above(o, lengthIncludingThis, FTLOutput_constInt32(o, (int32_t)data->limit)));
    FTLOutput_store32(o, lengthIncludingThis, SELF(lowWordFor)(l, data->machineCount));
    LValue targetStart = SELF(addressFor)(l, data->machineStart).value;
    fillMissingVarargsWithUndefined(l, targetStart, forwardSpread(l, arguments, targetStart, o->intPtrZero));
}

FTL_NODE(VarargsLengthWithSpread)
{
    FTLOutput *o = &l->out;
    const BitVector *isSpread = DFGNode_loadVarargsData(node)->bitVector;
    uint64_t knownLength = 0;
    LValue length = o->int64Zero;
    for (uint32_t i = 0; i < node->children.list.count; i++) {
        if (!BitVector_get(isSpread, i)) {
            knownLength++;
            continue;
        }
        const DFGEdge e = *DFGGraph_varArgChild(l->graph, node, i);
        const DFGNode *rest = eliminatedSpreadOf(DFGEdge_node(e), DFG_PhantomCreateRest), *constant = eliminatedSpreadOf(DFGEdge_node(e), DFG_PhantomNewArrayBuffer);
        if (rest)
            length = FTLOutput_add(o, length, FTLOutput_zeroExtPtr(o, SELF(getSpreadLengthFromInlineCallFrame)(l, frameOf(rest), skippedByRest(rest))));
        else if (constant)
            knownLength += constantButterfly(constant)->header.publicLength;
        else
            length = FTLOutput_add(o, length, FTLOutput_zeroExtPtr(o, FTLOutput_load32NonNegativeAt(o, toButterfly(l, SELF(lowCell)(l, e)), &l->heaps->Butterfly_publicLength)));
    }
    length = FTLOutput_add(o, length, FTLOutput_constInt64(o, (int64_t)knownLength));
    SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_above(o, length, FTLOutput_constInt64(o, Interpreter_maxArguments)));
    SELF(setInt32)(l, FTLOutput_add(o, FTLOutput_castToInt32(o, length), o->int32One));
}
FTL_NODE(LoadVarargsWithSpread)
{
    FTLOutput *o = &l->out;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    LValue lengthIncludingThis = SELF(lowInt32)(l, *DFGGraph_varArgChild(l->graph, node, 0));
    LValue isTooMany = FTLOutput_above(o, lengthIncludingThis, FTLOutput_constInt32(o, (int32_t)data->limit));
    SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_bitOr(o, FTLOutput_isZero32(o, lengthIncludingThis), isTooMany));
    FTLOutput_store32(o, lengthIncludingThis, SELF(lowWordFor)(l, data->machineCount));

    LValue targetStart = SELF(addressFor)(l, data->machineStart).value, storeIndex = o->intPtrZero;
    for (uint32_t i = 1; i < node->children.list.count; i++) {
        const DFGEdge e = *DFGGraph_varArgChild(l->graph, node, i);
        if (!BitVector_get(data->bitVector, i - 1)) {
            FTLOutput_store64(o, SELF(lowJSValue)(l, e), elementOf(l, &l->heaps->variables, targetStart, storeIndex));
            storeIndex = FTLOutput_add(o, o->intPtrOne, storeIndex);
            continue;
        }
        if (DFGEdge_node(e)->op == DFG_PhantomSpread) {
            storeIndex = forwardSpread(l, DFGEdge_node(e), targetStart, storeIndex);
            continue;
        }
        LValue butterfly = toButterfly(l, SELF(lowCell)(l, e));
        LValue length = FTLOutput_zeroExtPtr(o, FTLOutput_load32NonNegativeAt(o, butterfly, &l->heaps->Butterfly_publicLength));
        storeIndex = copyVarargs(l, &l->heaps->indexedContiguousProperties, butterfly, length, targetStart, storeIndex);
    }
    fillMissingVarargsWithUndefined(l, targetStart, storeIndex);
}

FTL_NODE(ForwardVarargs)
{
    FTLOutput *o = &l->out;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const DFGEdge arguments = *DFGNode_argumentsChild(node);
    const DFGNode *list = arguments.word ? DFGEdge_node(arguments) : NULL;
    if (isEliminatedSpread(list)) {
        forwardVarargsWithSpread(l, list);
        return;
    }
    const InlineCallFrame *inlined = (list ? list->origin.semantic : l->origin.semantic).inlineCallFrame;
    LValue lengthIncludingThis = SELF(lowInt32)(l, FTL_CHILD1);
    SELF(speculate)(l, ExitKind_VarargsOverflow, FTL_NO_VALUE, NULL, FTLOutput_above(o, lengthIncludingThis, FTLOutput_constInt32(o, (int32_t)data->limit)));
    FTLOutput_store32(o, lengthIncludingThis, SELF(lowWordFor)(l, data->machineCount));
    LValue source = SELF(addressFor)(l, argumentsStart(inlined) + (int32_t)data->offset).value;
    emitLoadVarargsFromContiguousStorage(l, &l->heaps->variables, source, lengthIncludingThis);
}

/// What the generator of a call has to know; lives as long as the plan.
typedef struct CallSite {
    FTLState *state;
    FTLPatchpointExceptionHandle *handle;
    CodeOrigin callSite, semantic;
    CallType type;
    uint32_t numPassedArgs, numAllocatedArgs;
    /// Only of a direct call.
    JSCell *executable;
    JSObject *calleeScope;
} CallSite;
/// FTLState::addCallLinkInfo. The address stands in the code, so each lies alone.
static CallLinkInfo *addCallLinkInfo(FTLState *s, CodeOrigin origin, CallType type)
{
    DFGCommonData *common = s->jitCode->dfgCommon;
    CallLinkInfo *info = calloc(1, sizeof *info), **list = realloc(common->callLinkInfos, (common->callLinkInfoCount + 1) * sizeof *list);
    if (!info || !list)
        abort();
    common->callLinkInfos = list;
    list[common->callLinkInfoCount++] = info;
    CallLinkInfo_initialize(info, s->graph->vm, s->graph->codeBlock, type, origin);
    info->isOptimizing = true;
    return info;
}
static void storeCallSiteIndex(MacroAssembler *jit, uint32_t index) { store32_im(jit, TrustedImm((int32_t)index), (Address){ callFrameRegister, CallFrameSlot_argumentCountIncludingThis * 8 + 4 }); }
static void beginCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, const CallSite *site)
{
    const uint32_t index = FTLState_addUniqueCallSiteIndex(site->state, site->callSite);
    FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(site->handle, params, index);
    storeCallSiteIndex(jit, index);
}
static void putBackStackPointer(MacroAssembler *jit, const B3StackmapGenerationParams *params) { addPtr_irr(jit, TrustedImm(-(int32_t)params->context->code->frameSize), callFrameRegister, stackPointerRegister); }
static void generateCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const CallSite *site = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    beginCall(jit, params, site);
    OptimizingCallLinkInfo_emitFastPath(addCallLinkInfo(site->state, site->semantic, site->type), jit);
    putBackStackPointer(jit, params);
    MacroAssembler_endScratchScope(jit, before);
}

typedef Vector(struct { LValue value; B3ValueRep rep; }) ConstrainedValues;
static void addOperand(L *l, ConstrainedValues *list, LValue value, B3ValueRep rep)
{
    __typeof__(*list->data) row = { value, rep };
    Vector_append(l->graph->arena, list, row);
}
/// A slot of the new frame. The stack pointer lies at its CodeBlock.
static void addToFrame(L *l, ConstrainedValues *list, LValue value, VirtualRegister slot) { addOperand(l, list, value, B3ValueRep_stackArgument((slot - CallFrameSlot_codeBlock) * 8)); }

static uint32_t sizeOfCall(uint32_t numArgs) { return ((CallFrameSlot_thisArgument + numArgs) * 8 + 15) & ~15u; }
static B3PatchpointValue *patchpointOf(L *l, B3Type type, const ConstrainedValues *operands)
{
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, type);
    Vector_for(operands, i)
        B3StackmapValue_append(l->proc, &p->stackmap, operands->data[i].value, operands->data[i].rep);
    return p;
}
static CallSite *newCallSite(L *l, FTLPatchpointExceptionHandle *handle, CallType type, uint32_t numPassedArgs)
{
    CallSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (CallSite){ .state = l->ftlState, .handle = handle, .callSite = SELF(codeOriginDescriptionOfCallSite)(l), .semantic = l->node->origin.semantic, .type = type, .numPassedArgs = numPassedArgs, .numAllocatedArgs = numPassedArgs };
    return site;
}
static void returnsLikeACall(L *l, B3PatchpointValue *p)
{
    B3StackmapValue_clobberLate(&p->stackmap, RegisterSet_registersToSaveForJSCall(RegisterSet_allScalarRegisters()));
    p->resultConstraints.size = 0;
    Vector_append(l->proc->arena, &p->resultConstraints, B3ValueRep_reg(returnValueGPR));
}
static LValue calleeOrArgument(L *l, uint32_t i) { return SELF(lowJSValue)(l, *DFGGraph_varArgChild(l->graph, l->node, i)); }

FTL_NODE(Call)
{
    FTLOutput *o = &l->out;
    const uint32_t numArgs = (uint32_t)node->children.list.count - 1;
    LValue callee = calleeOrArgument(l, 0);
    B3Procedure_requestCallArgAreaSizeInBytes(l->proc, sizeOfCall(numArgs));

    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_reg(regT0));
    addToFrame(l, &operands, callee, CallFrameSlot_callee);
    addToFrame(l, &operands, FTLOutput_constInt32(o, (int32_t)numArgs), CallFrameSlot_argumentCountIncludingThis);
    for (uint32_t i = 0; i < numArgs; i++)
        addToFrame(l, &operands, calleeOrArgument(l, 1 + i), virtualRegisterForArgumentIncludingThis(i));

    B3PatchpointValue *p = patchpointOf(l, B3_Int64, &operands);
    CallSite *site = newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), node->op == DFG_Construct ? CallType_Construct : CallType_Call, numArgs);
    SELF(appendTagRegisters)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    returnsLikeACall(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateCall, site);
    SELF(setJSValue)(l, &p->stackmap.base);
}
FTL_NODE(Construct) { FTLLowerDFGToB3_compileCall(l, node); }
FTL_NODE(TailCallInlinedCaller) { FTLLowerDFGToB3_compileCall(l, node); }

/// --- Tail calls

/// The arguments stand in `reps`, this first.
static CallFrameShuffleData shuffleDataFor(const CallSite *site, const B3StackmapGenerationParams *params, const B3ValueRep *reps)
{
    const AirCode *code = params->context->code;
    CallFrameShuffleData data;
    CallFrameShuffleData_init(&data);
    data.numLocals = code->frameSize / 8;
    data.numPassedArgs = site->numPassedArgs, data.numArgs = site->numAllocatedArgs;
    data.numParameters = site->state->graph->codeBlock->numParameters;
    data.args = Arena_allocate(site->state->graph->arena, data.numArgs * sizeof *data.args);
    for (uint32_t i = 0; i < data.numArgs; i++)
        data.args[i] = i < data.numPassedArgs ? B3ValueRep_recoveryForJSValue(reps[i]) : ValueRecovery_constant(ValueUndefined);
    CallFrameShuffleData_setupCalleeSaveRegisters(&data, AirCode_calleeSaveRegisterAtOffsetList(code));
    return data;
}
typedef struct TailCallState { CallFrameShuffleData data; bool isDirect; } TailCallState;
static void shuffleForTailCall(MacroAssembler *jit, void *opaque)
{
    const TailCallState *s = opaque;
    CallFrameShuffler *shuffler = CallFrameShuffler_new(jit, &s->data);
    if (!s->isDirect)
        CallFrameShuffler_setCalleeGPR(shuffler, regT0);
    CallFrameShuffler_prepareForTailCall(shuffler);
}
enum { JITDidReturnFromTailCall = 0 };
static void generateTailCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const CallSite *site = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    storeCallSiteIndex(jit, FTLState_addUniqueCallSiteIndex(site->state, site->callSite));
    TailCallState s = { shuffleDataFor(site, params, params->reps + 1), false };
    s.data.callee = ValueRecovery_inGPR(regT0, DataFormatJS);
    s.data.registers[regT2] = ValueRecovery_inGPR(regT2, DataFormatJS);
    s.data.registers[regT5] = ValueRecovery_inGPR(regT5, DataFormatJS);
    OptimizingCallLinkInfo_emitTailCallFastPath(addCallLinkInfo(site->state, site->callSite, site->type), jit, shuffleForTailCall, &s);
    abortWithReason(jit, JITDidReturnFromTailCall);
    MacroAssembler_endScratchScope(jit, before);
}
FTL_NODE(TailCall)
{
    const uint32_t numArgs = (uint32_t)node->children.list.count - 1;
    B3Procedure_requestCallArgAreaSizeInBytes(l->proc, sizeOfCall(numArgs));
    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, calleeOrArgument(l, 0), B3ValueRep_reg(regT0));
    for (uint32_t i = 0; i < numArgs; i++)
        addOperand(l, &operands, calleeOrArgument(l, 1 + i), B3ValueRep_make(B3ValueRep_WarmAny));
    B3PatchpointValue *p = patchpointOf(l, B3_Void, &operands);
    SELF(appendTagRegisters)(l, p);
    RegisterSet ofTheCall = RegisterSet_macroClobberedGPRs();
    ofTheCall.bits |= RegisterSet_bit(regT2) | RegisterSet_bit(regT5);
    B3StackmapValue_clobberEarly(&p->stackmap, ofTheCall);
    p->effects.terminal = true;
    B3StackmapValue_setGenerator(&p->stackmap, generateTailCall, newCallSite(l, NULL, CallType_TailCall, numArgs));
}

/// --- Direct calls

static DirectCallLinkInfo *addDirectCallLinkInfo(const CallSite *site)
{
    const FTLState *s = site->state;
    DFGCommonData *common = s->jitCode->dfgCommon;
    DirectCallLinkInfo *info = calloc(1, sizeof *info), **list = realloc(common->directCallLinkInfos, (common->directCallLinkInfoCount + 1) * sizeof *list);
    if (!info || !list)
        abort();
    common->directCallLinkInfos = list;
    list[common->directCallLinkInfoCount++] = info;
    info->base.callSiteType = CallSiteType_DirectCall;
    info->callType = site->type;
    info->codeOrigin = site->semantic;
    info->executable = site->executable, info->owner = (JSCell *)s->graph->codeBlock;
    info->maxArgumentCountIncludingThis = site->numAllocatedArgs;
    return info;
}
typedef struct SlowPathStart { DirectCallLinkInfo *info; Label start; } SlowPathStart;
static void linkSlowPathStart(LinkBuffer *linkBuffer, void *data)
{
    const SlowPathStart *it = data;
    it->info->slowPathStart = LinkBuffer_locationOf(linkBuffer, it->start);
}
/// Links the callee, which may compile it and throw, and begins anew.
static void emitLinkDirectCall(MacroAssembler *jit, const CallSite *site, DirectCallLinkInfo *info, RegisterSet used, JumpList *exceptions, GPRReg callee, Label start, Label mainPath)
{
    const EmitArg args[] = { { .kind = Arg_BigImm, .value = (intptr_t)info }, { .kind = Arg_Reg, .reg = callee } };
    FTL_callOperation(jit, site->state->graph->vm, used, FTLState_addCodeOrigin(site->state, site->semantic), exceptions, (const void *)(uintptr_t)operationLinkDirectCall, InvalidReg, 2, args);
    Jump_linkTo(jit, MacroAssembler_jump(jit), mainPath);
    const SlowPathStart it = { info, start };
    MacroAssembler_addLinkTask(jit, linkSlowPathStart, &it, sizeof it);
}
typedef struct LateDirectCall { const CallSite *site; DirectCallLinkInfo *info; B3StackmapGenerationParams params; JumpList *exceptions; GPRReg callee; Label mainPath; } LateDirectCall;
static void generateLateDirectCall(MacroAssembler *jit, void *data)
{
    const LateDirectCall *late = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    const Label start = MacroAssembler_label(jit);
#if defined(__x86_64__) || defined(_M_X64)
    pop_r(jit, late->callee == regT0 ? regT1 : regT0);
#endif
    emitLinkDirectCall(jit, late->site, late->info, B3StackmapGenerationParams_unavailableRegisters(&late->params), late->exceptions, late->callee, start, late->mainPath);
    MacroAssembler_endScratchScope(jit, before);
}
static void generateDirectCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const CallSite *site = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    const uint32_t index = FTLState_addUniqueCallSiteIndex(site->state, site->callSite);
    FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(site->handle, params, index);
    LateDirectCall *late = Arena_allocate(site->state->graph->arena, sizeof *late);
    *late = (LateDirectCall){ .site = site, .info = addDirectCallLinkInfo(site), .params = *params, .callee = params->reps[1].reg };
    late->exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    late->mainPath = MacroAssembler_label(jit);
    storeCallSiteIndex(jit, index);
    DirectCallLinkInfo_emitFastPath(late->info, jit, NULL, NULL, NULL);
    putBackStackPointer(jit, params);
    B3StackmapGenerationParams_addLatePath(params, generateLateDirectCall, late);
    MacroAssembler_endScratchScope(jit, before);
}
static void generateDirectTailCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const CallSite *site = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    const uint32_t index = FTLState_addUniqueCallSiteIndex(site->state, site->callSite);
    FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(site->handle, params, index);
    JumpList *exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    const GPRReg callee = params->reps[0].reg;
    TailCallState s = { shuffleDataFor(site, params, params->reps + 1), true };
    s.data.callee = ValueRecovery_inGPR(callee, DataFormatCell);
    RegisterSet toSave = B3StackmapGenerationParams_unavailableRegisters(params);
    toSave.bits |= RegisterSet_bit(callee) | B3ValueRep_usedRegistersOfList(params->reps + 1, site->numPassedArgs, false).bits;
    DirectCallLinkInfo *info = addDirectCallLinkInfo(site);
    const Label mainPath = MacroAssembler_label(jit);
    storeCallSiteIndex(jit, index);
    DirectCallLinkInfo_emitFastPath(info, jit, NULL, shuffleForTailCall, &s);
    abortWithReason(jit, JITDidReturnFromTailCall);
    emitLinkDirectCall(jit, site, info, toSave, exceptions, callee, MacroAssembler_label(jit), mainPath);
    MacroAssembler_endScratchScope(jit, before);
}
static void compileDirect(L *l, CallType type)
{
    FTLOutput *o = &l->out;
    const DFGNode *node = l->node;
    const bool isTail = type == CallType_DirectTailCall;
    JSCell *executable = JSValue_asCell(DFGNode_cellOperand(node)->value);
    const uint32_t numPassedArgs = (uint32_t)node->children.list.count - 1;
    uint32_t numAllocatedArgs = numPassedArgs;
    if (executable->type == FunctionExecutableType) {
        const uint32_t parameters = ((const FunctionExecutable *)(const void *)executable)->unlinkedExecutable->parameterCount + 1;
        const uint32_t wanted = parameters < Options.maximumDirectCallStackSize ? parameters : Options.maximumDirectCallStackSize;
        numAllocatedArgs = wanted > numPassedArgs ? wanted : numPassedArgs;
    }
    LValue callee = calleeOrArgument(l, 0);
    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_make(B3ValueRep_SomeRegister));
    if (isTail)
        for (uint32_t i = 0; i < numPassedArgs; i++)
            addOperand(l, &operands, calleeOrArgument(l, 1 + i), B3ValueRep_make(B3ValueRep_WarmAny));
    else {
        B3Procedure_requestCallArgAreaSizeInBytes(l->proc, sizeOfCall(numAllocatedArgs));
        addToFrame(l, &operands, callee, CallFrameSlot_callee);
        addToFrame(l, &operands, FTLOutput_constInt32(o, (int32_t)numPassedArgs), CallFrameSlot_argumentCountIncludingThis);
        for (uint32_t i = 0; i < numAllocatedArgs; i++)
            addToFrame(l, &operands, i < numPassedArgs ? calleeOrArgument(l, 1 + i) : undefinedValue(l), virtualRegisterForArgumentIncludingThis(i));
    }
    l->proc->needsUsedRegisters = true;
    B3PatchpointValue *p = patchpointOf(l, isTail ? B3_Void : B3_Int64, &operands);
    CallSite *site = newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), type, numPassedArgs);
    site->numAllocatedArgs = numAllocatedArgs, site->executable = executable;
    if (isTail)
        SELF(appendTagRegisters)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    if (isTail) {
        p->effects.terminal = true;
        B3StackmapValue_setGenerator(&p->stackmap, generateDirectTailCall, site);
        return;
    }
    returnsLikeACall(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateDirectCall, site);
    SELF(setJSValue)(l, &p->stackmap.base);
}
FTL_NODE(DirectCall) { (void)node, compileDirect(l, CallType_DirectCall); }
FTL_NODE(DirectTailCallInlinedCaller) { (void)node, compileDirect(l, CallType_DirectCall); }
FTL_NODE(DirectConstruct) { (void)node, compileDirect(l, CallType_DirectConstruct); }
FTL_NODE(DirectTailCall) { (void)node, compileDirect(l, CallType_DirectTailCall); }

/// --- Calls with a list, and calls that hand on the arguments of a frame

enum { sizeofCallerFrameAndPC = 16, minimumJSCallAreaSize = sizeofCallerFrameAndPC + ((5 * 8 + 15) & ~15), DFGVarargsThrowingPathDidNotThrow = 0 };
typedef struct VarargsCallSite { CallSite *site; JSGlobalObject *realm; const InlineCallFrame *forwarded; uint32_t firstVarArgOffset; bool isForwarding; } VarargsCallSite;
/// Asked while the code is made: before that nobody knows where Air puts the locals (placeLocals in FTLCompile.c).
static VarargsSource varargsSourceOf(const InlineCallFrame *inlined)
{
    VarargsSource source = { .countRegister = CallFrameSlot_argumentCountIncludingThis, .firstArgument = argumentsStart(inlined) };
    if (inlined && !InlineCallFrame_isVarargs(inlined))
        source.countIsConstant = true, source.count = (int32_t)inlined->argumentCountIncludingThis;
    else if (inlined)
        source.countRegister = inlined->argumentCountRegister;
    return source;
}
#define REGISTER(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define NUMBER(n) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(n) })
static void callAndCheck(MacroAssembler *jit, VM *vm, const void *operation, GPRReg exception, JumpList *exceptions, uint32_t count, const EmitArg *args)
{
    setupArguments(jit, count, args);
    prepareCallOperation(jit, vm);
    MacroAssembler_callOperation(jit, operation);
    JumpList_append(jit, exceptions, emitExceptionCheck(jit, vm, exception));
}
/// The frame of a list, by two operations: how long it is, and its arguments. The stack pointer lies at the CodeBlock of the new frame then.
static void emitFrameOfList(MacroAssembler *jit, VM *vm, const VarargsCallSite *it, int32_t usedSlots, GPRReg list, B3ValueRep listLate, GPRReg length, GPRReg frame, JumpList *exceptions)
{
    move_ir(jit, TrustedImm(usedSlots), length);
    const EmitArg first[] = { NUMBER((intptr_t)it->realm), REGISTER(list), REGISTER(length), NUMBER(it->firstVarArgOffset) };
    callAndCheck(jit, vm, (const void *)(uintptr_t)operationSizeFrameForVarargs, returnValueGPR2, exceptions, 4, first);
    move_rr(jit, returnValueGPR, length);
    move_ir(jit, TrustedImm(usedSlots), frame);
    B3ValueRep_emitRestore(listLate, jit, list);
    emitSetVarargsFrame(jit, length, false, frame, frame);
    addPtr_irr(jit, TrustedImm(-minimumJSCallAreaSize), frame, stackPointerRegister);
    const EmitArg second[] = { NUMBER((intptr_t)it->realm), REGISTER(frame), REGISTER(list), NUMBER(it->firstVarArgOffset), REGISTER(length) };
    callAndCheck(jit, vm, (const void *)(uintptr_t)operationSetupVarargsFrame, returnValueGPR2, exceptions, 5, second);
    addPtr_irr(jit, TrustedImm(sizeofCallerFrameAndPC), returnValueGPR, stackPointerRegister);
}
static void emitForwardedFrame(MacroAssembler *jit, VM *vm, const VarargsCallSite *it, int32_t usedSlots, GPRReg count, GPRReg frame, GPRReg scratch, JumpList *exceptions)
{
    JumpList slow = { 0 };
    move_ir(jit, TrustedImm(usedSlots), frame);
    emitSetupVarargsFrameFastCaseFrom(jit, vm, frame, count, frame, scratch, varargsSourceOf(it->forwarded), it->firstVarArgOffset, &slow);
    const Jump done = MacroAssembler_jump(jit);
    JumpList_link(jit, &slow);
    const EmitArg realm = NUMBER((intptr_t)it->realm);
    callAndCheck(jit, vm, (const void *)(uintptr_t)operationThrowStackOverflowForVarargs, returnValueGPR, exceptions, 1, &realm);
    abortWithReason(jit, DFGVarargsThrowingPathDidNotThrow);
    Jump_link(jit, done);
}
static void moveFrameForTailCall(MacroAssembler *jit, void *opaque)
{
    const B3StackmapGenerationParams *params = opaque;
    emitRestoreCalleeSavesFor(jit, AirCode_calleeSaveRegisterAtOffsetList(params->context->code));
    prepareForTailCallSlow(jit, (RegisterSet){ .bits = RegisterSet_bit(regT0) | RegisterSet_bit(regT2) | RegisterSet_bit(regT5) });
}
/// Callee and `this` go into the frame at the stack pointer, then the call itself.
static void finishVarargsCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, const CallSite *site, GPRReg thisGPR)
{
    store64_rm(jit, regT0, (Address){ stackPointerRegister, (CallFrameSlot_callee - CallFrameSlot_codeBlock) * 8 });
    store64_rm(jit, thisGPR, (Address){ stackPointerRegister, (CallFrameSlot_thisArgument - CallFrameSlot_codeBlock) * 8 });
    CallLinkInfo *info = addCallLinkInfo(site->state, site->semantic, site->type);
    if (site->type == CallType_TailCallVarargs) {
        OptimizingCallLinkInfo_emitTailCallFastPath(info, jit, moveFrameForTailCall, (void *)(uintptr_t)params);
        abortWithReason(jit, JITDidReturnFromTailCall);
        return;
    }
    OptimizingCallLinkInfo_emitFastPath(info, jit);
    putBackStackPointer(jit, params);
}
static void generateVarargsCall(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const VarargsCallSite *it = data;
    const CallSite *site = it->site;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList *exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    beginCall(jit, params, site);

    const B3ValueRep *next = params->reps + 1;
    const GPRReg callee = next++->reg, list = it->isForwarding ? InvalidReg : next++->reg, thisGPR = next++->reg;
    FTL_ASSERT_SITE(callee == regT0);
    ScratchRegisterAllocator allocator = { 0 };
    RegisterSet *used = &allocator.usedRegisters;
    used->bits = RegisterSet_stackRegisters().bits | RegisterSet_reservedHardwareRegisters().bits | RegisterSet_calleeSaveRegisters().bits | RegisterSet_bit(callee) | RegisterSet_bit(thisGPR);
    if (!it->isForwarding)
        used->bits |= RegisterSet_bit(list) | B3ValueRep_usedRegistersOfList(next, 3, false).bits;
    const GPRReg scratch1 = ScratchRegisterAllocator_allocateScratchGPR(&allocator), scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    const GPRReg scratch3 = it->isForwarding ? ScratchRegisterAllocator_allocateScratchGPR(&allocator) : InvalidReg;
    FTL_ASSERT_SITE(!allocator.numberOfReusedRegisters);

    VM *vm = site->state->graph->vm;
    const int32_t usedSlots = (int32_t)(params->context->code->frameSize / 8);
    if (it->isForwarding)
        emitForwardedFrame(jit, vm, it, usedSlots, scratch1, scratch2, scratch3, exceptions);
    else {
        bool isInline = !it->firstVarArgOffset;
        GPRReg fast[4];
        for (uint32_t i = 0; isInline && i < 4; i++)
            fast[i] = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
        isInline &= !allocator.numberOfReusedRegisters;
        Jump fastDone = { 0 };
        if (isInline) {
            JumpList slow = { 0 };
            move32_ir(jit, TrustedImm(usedSlots), scratch1);
            move_rr(jit, list, fast[0]);
            emitInlineVarargsFrameForContiguousArray(jit, vm, fast[0], scratch1, scratch2, fast[1], fast[2], fast[3], &slow, 0);
            B3ValueRep_emitRestore(next[0], jit, regT0);
            B3ValueRep_emitRestore(next[2], jit, thisGPR);
            fastDone = MacroAssembler_jump(jit);
            JumpList_link(jit, &slow);
        }
        emitFrameOfList(jit, vm, it, usedSlots, list, next[1], scratch1, scratch2, exceptions);
        B3ValueRep_emitRestore(next[0], jit, regT0);
        B3ValueRep_emitRestore(next[2], jit, thisGPR);
        if (isInline)
            Jump_link(jit, fastDone);
    }
    finishVarargsCall(jit, params, site, thisGPR);
    MacroAssembler_endScratchScope(jit, before);
}

/// compileCallOrConstructVarargsSpread(). The graph is gone when the code is made, so the lowering walks through the spreads and writes down what goes into the frame, from the last argument to the first.
typedef enum SpreadArgumentKind { SpreadArgument_Value, SpreadArgument_Constant, SpreadArgument_ConstantsEnd, SpreadArgument_Rest } SpreadArgumentKind;
/// `parameter` is a place in the reps of the patchpoint: the value, or how many arguments of `inlined` there are. `offset` is where a constant goes, from its end.
typedef struct SpreadArgument { SpreadArgumentKind kind; uint32_t parameter, count; int32_t offset; int64_t constant; const InlineCallFrame *inlined; } SpreadArgument;
enum { firstSpreadParameter = 4, storeOffsetOfVarargs = CallFrameSlot_thisArgument * 8 };
typedef struct SpreadWalk { ConstrainedValues values; Vector(SpreadArgument) arguments; LValue count; uint32_t staticCount; } SpreadWalk;
typedef struct SpreadCallSite { CallSite *site; JSGlobalObject *realm; __typeof__(((SpreadWalk *)0)->arguments) arguments; } SpreadCallSite;

static void collectSpread(L *l, SpreadWalk *w, const DFGNode *target)
{
    FTLOutput *o = &l->out;
    Arena *arena = l->graph->arena;
    if (target->op == DFG_PhantomSpread) {
        collectSpread(l, w, DFGEdge_node(target->children.child[0]));
        return;
    }
    if (target->op == DFG_PhantomNewArrayWithSpread) {
        const BitVector *isSpread = (const BitVector *)(uintptr_t)target->opInfo;
        for (uint32_t i = target->children.list.count; i--;) {
            const DFGEdge e = *DFGGraph_varArgChild(l->graph, target, i);
            if (BitVector_get(isSpread, i)) {
                collectSpread(l, w, DFGEdge_node(e));
                continue;
            }
            const SpreadArgument it = { .kind = SpreadArgument_Value, .parameter = firstSpreadParameter + w->values.size };
            w->staticCount++;
            addOperand(l, &w->values, SELF(lowJSValue)(l, e), B3ValueRep_make(B3ValueRep_WarmAny));
            Vector_append(arena, &w->arguments, it);
        }
        return;
    }
    if (target->op == DFG_PhantomNewArrayBuffer) {
        const JSCellButterfly *list = constantButterfly(target);
        const uint32_t length = list->header.publicLength;
        w->staticCount += length;
        for (uint32_t i = length; i--;) {
            const SpreadArgument it = { .kind = SpreadArgument_Constant, .constant = (int64_t)butterflyValueAt(list, i), .offset = storeOffsetOfVarargs - (int32_t)(length - i) * 8 };
            Vector_append(arena, &w->arguments, it);
        }
        const SpreadArgument end = { .kind = SpreadArgument_ConstantsEnd, .count = length };
        Vector_append(arena, &w->arguments, end);
        return;
    }
    FTL_ASSERT(target->op == DFG_PhantomCreateRest);
    const SpreadArgument it = { .kind = SpreadArgument_Rest, .parameter = firstSpreadParameter + w->values.size, .count = skippedByRest(target), .inlined = frameOf(target) };
    LValue length = FTLOutput_zeroExtPtr(o, SELF(getSpreadLengthFromInlineCallFrame)(l, it.inlined, it.count));
    addOperand(l, &w->values, length, B3ValueRep_make(B3ValueRep_WarmAny));
    Vector_append(arena, &w->arguments, it);
    w->count = FTLOutput_add(o, length, w->count);
}
static void emitSpreadArgument(MacroAssembler *jit, const B3StackmapGenerationParams *params, const SpreadArgument *it, GPRReg frame, GPRReg index, GPRReg scratch, GPRReg value)
{
    const BaseIndex target = { .base = frame, .index = index, .scale = TimesEight, .offset = storeOffsetOfVarargs };
    switch (it->kind) {
    case SpreadArgument_Value:
        subPtr_ir(jit, TrustedImm(1), index);
        B3ValueRep_emitRestore(params->reps[it->parameter], jit, scratch);
        store64_rx(jit, scratch, target);
        return;
    case SpreadArgument_Constant: {
        BaseIndex place = target;
        place.offset = it->offset;
        move_ir(jit, TrustedImm(it->constant), scratch);
        store64_rx(jit, scratch, place);
        return;
    }
    case SpreadArgument_ConstantsEnd:
        subPtr_ir(jit, TrustedImm(it->count), index);
        return;
    case SpreadArgument_Rest: {
        const int32_t loadOffset = (argumentsStart(it->inlined) + (int32_t)it->count) * 8;
        B3ValueRep_emitRestore(params->reps[it->parameter], jit, scratch);
        const Jump done = branchTest64_crr(jit, Zero, scratch, scratch);
        const Label loop = MacroAssembler_label(jit);
        subPtr_ir(jit, TrustedImm(1), scratch);
        subPtr_ir(jit, TrustedImm(1), index);
        load64_xr(jit, (BaseIndex){ .base = callFrameRegister, .index = scratch, .scale = TimesEight, .offset = loadOffset }, value);
        store64_rx(jit, value, target);
        Jump_linkTo(jit, branchTest64_crr(jit, NonZero, scratch, scratch), loop);
        Jump_link(jit, done);
        return;
    }
    }
}
/// No operand lies in a register that a call may change: they are clobbered from the start.
static RegisterSet usedBesideVolatile(GPRReg callee)
{
    const RegisterSet all = RegisterSet_allScalarRegisters();
    return (RegisterSet){ .bits = (all.bits & ~RegisterSet_registersToSaveForJSCall(all).bits) | RegisterSet_stackRegisters().bits | RegisterSet_reservedHardwareRegisters().bits | RegisterSet_bit(callee) };
}
static void generateCallOfSpread(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const SpreadCallSite *it = data;
    const CallSite *site = it->site;
    VM *vm = site->state->graph->vm;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList *exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit), slow = { 0 };
    beginCall(jit, params, site);
    const GPRReg callee = params->reps[1].reg;
    FTL_ASSERT_SITE(callee == regT0);
    ScratchRegisterAllocator allocator = { .usedRegisters = usedBesideVolatile(callee) };
    const GPRReg frame = ScratchRegisterAllocator_allocateScratchGPR(&allocator), index = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    const GPRReg scratch = ScratchRegisterAllocator_allocateScratchGPR(&allocator), value = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    FTL_ASSERT_SITE(!allocator.numberOfReusedRegisters);

    const int32_t usedSlots = (int32_t)(params->context->code->frameSize / 8 + 1) & ~1;
    B3ValueRep_emitRestore(params->reps[3], jit, index);
    JumpList_append(jit, &slow, branch32_cri(jit, Above, index, TrustedImm(Interpreter_maxArguments + 1)));
    move_rr(jit, index, frame);
    addPtr_ir(jit, TrustedImm(usedSlots + CallFrame_headerSizeInRegisters + 1), frame);
    andPtr_ir(jit, TrustedImm(~1), frame);
    negPtr_r(jit, frame);
    getEffectiveAddress_xr(jit, (BaseIndex){ .base = callFrameRegister, .index = frame, .scale = TimesEight }, frame);
    JumpList_append(jit, &slow, branch64_crr(jit, Above, frame, callFrameRegister));
    JumpList_append(jit, &slow, branch64_car(jit, GreaterThan, (AbsoluteAddress){ &VM_fields(vm)->softStackLimit }, frame));
    addPtr_irr(jit, TrustedImm(sizeofCallerFrameAndPC), frame, stackPointerRegister);
    store32_rm(jit, index, (Address){ frame, CallFrameSlot_argumentCountIncludingThis * 8 });
    Vector_for(&it->arguments, i)
        emitSpreadArgument(jit, params, &it->arguments.data[i], frame, index, scratch, value);

    const Jump done = MacroAssembler_jump(jit);
    JumpList_link(jit, &slow);
    const EmitArg realm = NUMBER((intptr_t)it->realm);
    callAndCheck(jit, vm, (const void *)(uintptr_t)operationThrowStackOverflowForVarargs, returnValueGPR, exceptions, 1, &realm);
    abortWithReason(jit, DFGVarargsThrowingPathDidNotThrow);
    Jump_link(jit, done);
    B3ValueRep_emitRestore(params->reps[2], jit, scratch);
    finishVarargsCall(jit, params, site, scratch);
    MacroAssembler_endScratchScope(jit, before);
}
static void requestVarargsArea(L *l, B3PatchpointValue *p)
{
    SELF(appendTagRegisters)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    returnsLikeACall(l, p);
    B3Procedure_requestCallArgAreaSizeInBytes(l->proc, minimumJSCallAreaSize);
}
static void compileCallOfSpread(L *l, CallType type, const DFGNode *arguments)
{
    FTLOutput *o = &l->out;
    const DFGNode *node = l->node;
    LValue callee = SELF(lowJSValue)(l, FTL_CHILD1), thisArg = SELF(lowJSValue)(l, FTL_CHILD2);
    SpreadWalk w = { .count = o->intPtrZero };
    collectSpread(l, &w, arguments);
    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_reg(regT0));
    addOperand(l, &operands, thisArg, B3ValueRep_make(B3ValueRep_WarmAny));
    addOperand(l, &operands, FTLOutput_add(o, w.count, FTLOutput_constInt64(o, w.staticCount + 1)), B3ValueRep_make(B3ValueRep_WarmAny));
    Vector_for(&w.values, i)
        addOperand(l, &operands, w.values.data[i].value, w.values.data[i].rep);
    B3PatchpointValue *p = patchpointOf(l, B3_Int64, &operands);
    SpreadCallSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (SpreadCallSite){ .site = newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), type, 0), .realm = DFG_globalObjectFor(l->graph, node), .arguments = w.arguments };
    requestVarargsArea(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_registersToSaveForJSCall(RegisterSet_allScalarRegisters()));
    B3StackmapValue_setGenerator(&p->stackmap, generateCallOfSpread, site);
    if (type == CallType_TailCallVarargs)
        FTLOutput_unreachable(o);
    else
        SELF(setJSValue)(l, &p->stackmap.base);
}

/// compileCallVarargsWithSpread(): the operands go into a scratch buffer, two operations make the frame out of it. A rest that was never made is an empty place there, with a row beside it.
struct VarargsSpreadForwardDescriptor { InlineCallFrame *inlineCallFrame; uint32_t numberOfArgumentsToSkip; };
typedef struct VarargsSpreadForwardDescriptor ForwardedRest;
typedef struct BufferCallSite { CallSite *site; JSGlobalObject *realm; EncodedJSValue *buffer; ForwardedRest *descriptors, *rests; bool *isRest, hasRest, isSingleTrailing; uint32_t count; } BufferCallSite;

static void fillBufferOfSpread(MacroAssembler *jit, const B3StackmapGenerationParams *params, const BufferCallSite *it, GPRReg buffer, GPRReg scratch)
{
    move_ir(jit, TrustedImm((intptr_t)it->buffer), buffer);
    for (uint32_t i = 0; i < it->count; i++) {
        const Address place = { buffer, (int32_t)i * 8 };
        if (!it->isRest[i]) {
            B3ValueRep_emitRestore(params->reps[3 + i], jit, scratch);
            store64_rm(jit, scratch, place);
            continue;
        }
        const int32_t row = (int32_t)((const char *)&it->descriptors[i] - (const char *)it->buffer);
        store64_im(jit, TrustedImm(ValueEmpty), place);
        move_ir(jit, TrustedImm((intptr_t)it->rests[i].inlineCallFrame), scratch);
        store64_rm(jit, scratch, (Address){ buffer, row + (int32_t)offsetof(ForwardedRest, inlineCallFrame) });
        store32_im(jit, TrustedImm(it->rests[i].numberOfArgumentsToSkip), (Address){ buffer, row + (int32_t)offsetof(ForwardedRest, numberOfArgumentsToSkip) });
    }
}
static void generateCallOfBuffer(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const BufferCallSite *it = data;
    const CallSite *site = it->site;
    VM *vm = site->state->graph->vm;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList *exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit), slow = { 0 };
    beginCall(jit, params, site);
    FTL_ASSERT_SITE(params->reps[1].reg == regT0);
    ScratchRegisterAllocator allocator = { .usedRegisters = usedBesideVolatile(regT0) };
    const GPRReg scratch1 = ScratchRegisterAllocator_allocateScratchGPR(&allocator), scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    FTL_ASSERT_SITE(!allocator.numberOfReusedRegisters);
    bool isInline = it->isSingleTrailing;
    GPRReg fast[4];
    for (uint32_t i = 0; isInline && i < 4; i++)
        fast[i] = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    isInline &= !allocator.numberOfReusedRegisters;

    fillBufferOfSpread(jit, params, it, scratch1, scratch2);
    const int32_t usedSlots = (int32_t)(params->context->code->frameSize / 8);
    Jump fastDone = { 0 };
    if (isInline) {
        const uint32_t prefix = it->count - 1;
        load64_mr(jit, (Address){ scratch1, (int32_t)prefix * 8 }, fast[0]);
        move32_ir(jit, TrustedImm(usedSlots), fast[1]);
        emitInlineVarargsFrameForSpreadButterfly(jit, vm, fast[0], fast[1], scratch2, fast[2], fast[3], &slow, prefix);
        for (uint32_t i = 0; i < prefix; i++) {
            load64_mr(jit, (Address){ scratch1, (int32_t)i * 8 }, fast[2]);
            store64_rm(jit, fast[2], (Address){ stackPointerRegister, (int32_t)(CallFrameSlot_firstArgument + i - CallFrameSlot_codeBlock) * 8 });
        }
        fastDone = MacroAssembler_jump(jit);
        JumpList_link(jit, &slow);
    }

    const EmitArg realm = NUMBER((intptr_t)it->realm), buffer = NUMBER((intptr_t)it->buffer), count = NUMBER(it->count), descriptors = NUMBER((intptr_t)it->descriptors);
    move_ir(jit, TrustedImm(usedSlots), scratch1);
    if (it->hasRest)
        callAndCheck(jit, vm, (const void *)(uintptr_t)operationSizeFrameForVarargsWithSpreadForwardBuffer, returnValueGPR2, exceptions, 5, (const EmitArg[]){ realm, buffer, count, descriptors, REGISTER(scratch1) });
    else
        callAndCheck(jit, vm, (const void *)(uintptr_t)operationSizeFrameForVarargsWithSpreadBuffer, returnValueGPR2, exceptions, 4, (const EmitArg[]){ realm, buffer, count, REGISTER(scratch1) });
    move_rr(jit, returnValueGPR, scratch1);
    move_ir(jit, TrustedImm(usedSlots), scratch2);
    emitSetVarargsFrame(jit, scratch1, false, scratch2, scratch2);
    addPtr_irr(jit, TrustedImm(-minimumJSCallAreaSize), scratch2, stackPointerRegister);
    if (it->hasRest)
        callAndCheck(jit, vm, (const void *)(uintptr_t)operationSetupVarargsFrameWithSpreadForwardBuffer, returnValueGPR2, exceptions, 6, (const EmitArg[]){ realm, REGISTER(scratch2), buffer, count, descriptors, REGISTER(scratch1) });
    else
        callAndCheck(jit, vm, (const void *)(uintptr_t)operationSetupVarargsFrameWithSpreadBuffer, returnValueGPR2, exceptions, 5, (const EmitArg[]){ realm, REGISTER(scratch2), buffer, count, REGISTER(scratch1) });
    addPtr_irr(jit, TrustedImm(sizeofCallerFrameAndPC), returnValueGPR, stackPointerRegister);
    B3ValueRep_emitRestore(params->reps[3 + it->count], jit, regT0);
    if (isInline)
        Jump_link(jit, fastDone);
    B3ValueRep_emitRestore(params->reps[2], jit, scratch1);
    finishVarargsCall(jit, params, site, scratch1);
    MacroAssembler_endScratchScope(jit, before);
}
FTL_NODE(CallVarargsWithSpread)
{
    FTLOutput *o = &l->out;
    Arena *arena = l->graph->arena;
    LValue callee = calleeOrArgument(l, 0), thisArg = calleeOrArgument(l, 1);
    const uint32_t count = node->children.list.count - 2;
    const BitVector *isSpread = DFGNode_callVarargsData(node)->bitVector;
    BufferCallSite *it = Arena_allocate(arena, sizeof *it);
    *it = (BufferCallSite){ .realm = DFG_globalObjectFor(l->graph, node), .count = count, .isRest = Arena_allocate(arena, count + 1), .rests = Arena_allocate(arena, (count + 1) * sizeof *it->rests) };
    memset(it->isRest, 0, count + 1);
    it->buffer = VM_scratchBufferForSize(l->graph->vm, count * (sizeof(EncodedJSValue) + sizeof(ForwardedRest)))->values;
    it->descriptors = (ForwardedRest *)(void *)(it->buffer + count);
    it->isSingleTrailing = count && BitVector_get(isSpread, count - 1);

    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_reg(regT0));
    addOperand(l, &operands, thisArg, B3ValueRep_make(B3ValueRep_WarmAny));
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge e = *DFGGraph_varArgChild(l->graph, node, 2 + i);
        const bool isMarked = BitVector_get(isSpread, i);
        const DFGNode *rest = isMarked ? eliminatedSpreadOf(DFGEdge_node(e), DFG_PhantomCreateRest) : NULL, *constant = isMarked ? eliminatedSpreadOf(DFGEdge_node(e), DFG_PhantomNewArrayBuffer) : NULL;
        LValue value;
        if (rest) {
            it->isRest[i] = it->hasRest = true;
            it->rests[i] = (ForwardedRest){ (InlineCallFrame *)(uintptr_t)frameOf(rest), skippedByRest(rest) };
            value = o->int64Zero;
        } else if (constant)
            value = SELF(weakPointer)(l, (JSCell *)constantButterfly(constant));
        else
            value = isMarked ? SELF(lowCell)(l, e) : SELF(lowJSValue)(l, e);
        it->isSingleTrailing &= i + 1 == count || !isMarked;
        addOperand(l, &operands, value, B3ValueRep_make(B3ValueRep_WarmAny));
    }
    FTL_ASSERT(!it->isSingleTrailing || DFGEdge_node(*DFGGraph_varArgChild(l->graph, node, 1 + count))->op != DFG_PhantomSpread);
    addOperand(l, &operands, callee, B3ValueRep_make(B3ValueRep_LateColdAny));
    B3PatchpointValue *p = patchpointOf(l, B3_Int64, &operands);
    it->site = newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), CallType_CallVarargs, 0);
    requestVarargsArea(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_registersToSaveForJSCall(RegisterSet_allScalarRegisters()));
    B3StackmapValue_setGenerator(&p->stackmap, generateCallOfBuffer, it);
    SELF(setJSValue)(l, &p->stackmap.base);
}

static void compileVarargs(L *l, CallType type, bool isForwarding)
{
    FTLOutput *o = &l->out;
    const DFGNode *node = l->node, *arguments = FTL_CHILD3.word ? DFGEdge_node(FTL_CHILD3) : NULL;
    if (isForwarding && isEliminatedSpread(arguments)) {
        compileCallOfSpread(l, type, arguments);
        return;
    }
    LValue callee = SELF(lowJSValue)(l, FTL_CHILD1), thisArg = SELF(lowJSValue)(l, FTL_CHILD2), list = isForwarding ? NULL : SELF(lowJSValue)(l, FTL_CHILD3);
    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_reg(regT0));
    if (list)
        addOperand(l, &operands, list, B3ValueRep_make(B3ValueRep_SomeRegister));
    addOperand(l, &operands, thisArg, B3ValueRep_make(B3ValueRep_SomeRegister));
    if (list) {
        const LValue late[] = { callee, list, thisArg };
        for (uint32_t i = 0; i < 3; i++)
            addOperand(l, &operands, late[i], B3ValueRep_make(B3ValueRep_LateColdAny));
    }
    B3PatchpointValue *p = patchpointOf(l, B3_Int64, &operands);
    VarargsCallSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (VarargsCallSite){
        .site = newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), type, 0), .realm = DFG_globalObjectFor(l->graph, node),
        .forwarded = (arguments ? arguments : node)->origin.semantic.inlineCallFrame, .firstVarArgOffset = (uint32_t)DFGNode_callVarargsData(node)->firstVarArgOffset, .isForwarding = isForwarding,
    };
    requestVarargsArea(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateVarargsCall, site);
    if (type == CallType_TailCallVarargs)
        FTLOutput_unreachable(o);
    else
        SELF(setJSValue)(l, &p->stackmap.base);
}
FTL_NODE(CallVarargs) { (void)node, compileVarargs(l, CallType_CallVarargs, false); }
FTL_NODE(TailCallVarargsInlinedCaller) { (void)node, compileVarargs(l, CallType_CallVarargs, false); }
FTL_NODE(ConstructVarargs) { (void)node, compileVarargs(l, CallType_ConstructVarargs, false); }
FTL_NODE(TailCallVarargs) { (void)node, compileVarargs(l, CallType_TailCallVarargs, false); }
FTL_NODE(CallForwardVarargs) { (void)node, compileVarargs(l, CallType_CallVarargs, true); }
FTL_NODE(TailCallForwardVarargsInlinedCaller) { (void)node, compileVarargs(l, CallType_CallVarargs, true); }
FTL_NODE(ConstructForwardVarargs) { (void)node, compileVarargs(l, CallType_ConstructVarargs, true); }
FTL_NODE(TailCallForwardVarargs) { (void)node, compileVarargs(l, CallType_TailCallVarargs, true); }

/// --- eval(...)

enum { StrictModeLexicallyScopedFeature = 1 << 0, TaintedByWithScopeLexicallyScopedFeature = 1 << 1 };
typedef struct EvalCallSite { CallSite *site; CodeBlock *baseline; uint32_t features; } EvalCallSite;
static const void *selectCallDirectEvalOperation(uint32_t features)
{
    const bool isStrict = features & StrictModeLexicallyScopedFeature;
    if (features & TaintedByWithScopeLexicallyScopedFeature)
        return (const void *)(uintptr_t)(isStrict ? operationCallDirectEvalStrictTaintedByWithScope : operationCallDirectEvalSloppyTaintedByWithScope);
    return (const void *)(uintptr_t)(isStrict ? operationCallDirectEvalStrict : operationCallDirectEvalSloppy);
}
typedef struct VirtualCall { Call call; const void *thunk; } VirtualCall;
static void linkVirtualCall(LinkBuffer *linkBuffer, void *data)
{
    const VirtualCall *it = data;
    LinkBuffer_link(linkBuffer, it->call, it->thunk);
}
/// The frame of a usual call stands already; the operation gets it, or ValueEmpty comes back, and then the call is made.
static void generateDirectEval(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    enum { requiredBytes = 2 * sizeofCallerFrameAndPC };
    const EvalCallSite *it = data;
    const CallSite *site = it->site;
    VM *vm = site->state->graph->vm;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList *exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    beginCall(jit, params, site);
    CallLinkInfo *info = addCallLinkInfo(site->state, site->semantic, CallType_Call);
    addPtr_irr(jit, TrustedImm(-sizeofCallerFrameAndPC), stackPointerRegister, regT1);
    storePtr_rm(jit, callFrameRegister, (Address){ regT1, offsetof(CallFrame, callerFrame) });
    subPtr_ir(jit, TrustedImm(requiredBytes), stackPointerRegister);
    const EmitArg arguments[] = { REGISTER(regT1), REGISTER(regT2), REGISTER(regT3), NUMBER((intptr_t)it->baseline), NUMBER(site->semantic.bytecodeIndex) };
    callAndCheck(jit, vm, selectCallDirectEvalOperation(it->features), returnValueGPR2, exceptions, 5, arguments);
    const Jump done = branchIfNotEmpty(jit, returnValueGPR);
    addPtr_ir(jit, TrustedImm(requiredBytes), stackPointerRegister);
    load64_mr(jit, (Address){ stackPointerRegister, (CallFrameSlot_callee - CallFrameSlot_codeBlock) * 8 }, regT0);
    move_ir(jit, TrustedImm((intptr_t)info), regT2);
    const VirtualCall call = { MacroAssembler_nearCall(jit), JITThunks_get(vm, ThunkID_VirtualThunkForRegularCall) };
    MacroAssembler_addLinkTask(jit, linkVirtualCall, &call, sizeof call);
    Jump_link(jit, done);
    putBackStackPointer(jit, params);
    MacroAssembler_endScratchScope(jit, before);
}
FTL_NODE(CallDirectEval)
{
    const uint32_t last = node->children.list.count - 1, numArgs = last - 2;
    LValue callee = calleeOrArgument(l, 0), thisValue = calleeOrArgument(l, last - 1), scope = SELF(lowCell)(l, *DFGGraph_varArgChild(l->graph, node, last));
    B3Procedure_requestCallArgAreaSizeInBytes(l->proc, sizeOfCall(numArgs));
    ConstrainedValues operands = { 0 };
    addOperand(l, &operands, callee, B3ValueRep_reg(regT0));
    addOperand(l, &operands, scope, B3ValueRep_reg(regT2));
    addOperand(l, &operands, thisValue, B3ValueRep_reg(regT3));
    addToFrame(l, &operands, callee, CallFrameSlot_callee);
    addToFrame(l, &operands, FTLOutput_constInt32(&l->out, (int32_t)numArgs), CallFrameSlot_argumentCountIncludingThis);
    for (uint32_t i = 0; i < numArgs; i++)
        addToFrame(l, &operands, calleeOrArgument(l, 1 + i), CallFrameSlot_thisArgument + (int32_t)i);
    B3PatchpointValue *p = patchpointOf(l, B3_Int64, &operands);
    EvalCallSite *it = Arena_allocate(l->graph->arena, sizeof *it);
    *it = (EvalCallSite){ newCallSite(l, SELF(preparePatchpointForExceptions)(l, p), CallType_Call, numArgs), DFGGraph_baselineCodeBlockFor(l->graph, node->origin.semantic.inlineCallFrame), (uint32_t)node->opInfo };
    SELF(appendTagRegisters)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    returnsLikeACall(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateDirectEval, it);
    SELF(setJSValue)(l, &p->stackmap.base);
}

/// --- Accessors in C

/// Not an operation, so nobody in it sets topCallFrame. Its exception lies in the VM alone, as that of an operation which gives a fraction.
static LValue callCustomAccessor(L *l, B3Type type, const DFGCallCustomAccessorData *data, uint32_t count, const LValue *args)
{
    FTLOutput *o = &l->out;
    FTLOutput_storePtr(o, l->callFrame, FTLOutput_absolute(o, &VM_fields(l->graph->vm)->topCallFrame));
    SELF(callPreflight)(l);
    LValue result = FTLOutput_call(o, type, data->customAccessor, count, args);
    SELF(operationExceptionCheck)(l, operationIDArithSqrt, result);
    return result;
}
static LValue identifierOf(L *l, const DFGCallCustomAccessorData *data) { return FTLOutput_constInt64(&l->out, (int64_t)CacheableIdentifier_uid(data->identifier)); }
FTL_NODE(CallCustomAccessorGetter)
{
    const DFGCallCustomAccessorData *data = DFGNode_callCustomAccessorData(node);
    SELF(setJSValue)(l, callCustomAccessor(l, B3_Int64, data, 3, (LValue[]){ realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1), identifierOf(l, data) }));
}
FTL_NODE(CallCustomAccessorSetter)
{
    const DFGCallCustomAccessorData *data = DFGNode_callCustomAccessorData(node);
    callCustomAccessor(l, B3_Void, data, 4, (LValue[]){ realmOf(l), SELF(lowJSValue)(l, FTL_CHILD1), SELF(lowJSValue)(l, FTL_CHILD2), identifierOf(l, data) });
}
