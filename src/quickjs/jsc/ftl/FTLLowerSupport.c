/// What the nodes of the lowering call: operations with their exceptions, lazy slow paths, births of cells, lists and storages, the barrier and the fences. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp
/// (BSD, two clauses).
#include "FTLLowerSupport.h"
#include "AssemblyHelpers.h"
#include "FTLExceptionTarget.h"
#include "heap.h"
#include "options.h"
#include "thunks.h"
#include "watch.h"
#include <string.h>

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define HEAP(name) (&l->heaps->name)
#define PROPERTIES (&l->heaps->properties.atAnyIndex)
#define USUALLY(block) FTLWeightedTarget_usually(block)
#define RARELY(block) FTLWeightedTarget_rarely(block)
#define UNSURE(block) FTLWeightedTarget_unsure(block)
#define INT32(x) FTLOutput_constInt32(o, (int32_t)(x))
#define INT64(x) FTLOutput_constInt64(o, (int64_t)(x))

extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
bool Structure_canAllocatePropertyStorageInJIT(const Structure *s);
size_t MarkedSpace_sizeClassFor(size_t size);
enum { baseContiguousVectorLen = 3, baseContiguousVectorLenEmpty = 5, maxStorageVectorLength = IndexingHeader_maximumLength - (int)(sizeof(ArrayStorage) / sizeof(JSValue)) };
static const CellAttributes cellKind = { DoesNotNeedDestruction, HeapCell_JSCell }, auxiliaryKind = { DoesNotNeedDestruction, HeapCell_Auxiliary };

static bool hasInt64(LValue v) { return v->kind.opcode == B3_Const64; }
static bool hasInt32(LValue v) { return v->kind.opcode == B3_Const32; }
static int64_t asInt64(LValue v) { return ((const B3ConstValue *)(const void *)v)->i64; }
static int32_t asInt32(LValue v) { return ((const B3ConstValue *)(const void *)v)->i32; }
static uint32_t capacityOf(const Structure *s) { return Structure_outOfLineCapacity(Structure_maxOffset(s)); }
static bool couldHaveIndexingHeader(const Structure *s)
{
    return (Structure_indexingType(s) & IndexingShapeMask) || (Structure_type(s) >= FirstTypedArrayType && Structure_type(s) < DataViewType);
}
JSGlobalObject *FTLLowerDFGToB3_globalObject(L *l) { return DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject; }

static LValue loadException(L *l) { return FTLOutput_load64At(&l->out, FTLOutput_constIntPtr(&l->out, VM_fields(l->graph->vm)), HEAP(VM_exception)); }
static LValue heapState(L *l) { return FTLOutput_constIntPtr(&l->out, Heap_barrierState(l->graph->vm)); }
#if ASSERT_ENABLED
static void storeTopCallFrame(L *l) { FTLOutput_storePtr(&l->out, l->callFrame, FTLOutput_absolute(&l->out, &VM_fields(l->graph->vm)->topCallFrame)); }
#endif

CodeOrigin FTLLowerDFGToB3_codeOriginDescriptionOfCallSite(L *l)
{
    const DFGNodeType op = (DFGNodeType)l->node->op;
    if (op == DFG_TailCallInlinedCaller || op == DFG_TailCallVarargsInlinedCaller || op == DFG_TailCallForwardVarargsInlinedCaller || op == DFG_DirectTailCallInlinedCaller)
        return *InlineCallFrame_getCallerSkippingTailCalls(l->origin.semantic.inlineCallFrame, NULL);
    return l->origin.semantic;
}
void FTLLowerDFGToB3_callPreflightAt(L *l, CodeOrigin origin)
{
    const uint32_t callSite = FTLState_addCodeOrigin(l->ftlState, origin);
    FTLOutput_store32(&l->out, FTLOutput_constInt32(&l->out, (int32_t)callSite), SELF(highWordFor)(l, (VirtualRegister)CallFrameSlot_argumentCountIncludingThis));
#if ASSERT_ENABLED
    storeTopCallFrame(l);
#endif
}
void FTLLowerDFGToB3_callPreflight(L *l) { SELF(callPreflightAt)(l, SELF(codeOriginDescriptionOfCallSite)(l)); }

/// isB3SupportedExceptionOperationResult: the exception comes back beside the value, or as the only word. A fraction and a pair leave it in VM.exception.
static bool returnsException(const JITOperationInfo *info)
{
    const JITOperationResultKind kind = (JITOperationResultKind)info->resultKind;
    return info->declaredThrowing && kind != ResultIsDOUBLE && kind != ResultIsFLOAT && kind != ResultIsPAIR;
}
B3Type FTLLowerDFGToB3_typeForOperation(L *l, JITOperationID operation, B3Type type)
{
    if (!returnsException(&jitOperations[operation]))
        return type;
    if (type == B3_Void)
        return B3_Int64;
    return B3Procedure_addTuple(l->proc, (B3Type[]){ type, B3_Int64 }, 2);
}
void FTLLowerDFGToB3_operationExceptionCheck(L *l, JITOperationID operation, LValue result)
{
    FTLOutput *o = &l->out;
    LValue exception;
    if (returnsException(&jitOperations[operation])) {
        exception = B3Type_isTuple(result->type) ? FTLOutput_extract(o, result, 1) : result;
#if ASSERT_ENABLED
        FTLOutput_verify(o, FTLOutput_equal(o, exception, loadException(l)));
#endif
    } else
        exception = loadException(l);
    LValue hadException = FTLOutput_notZero64(o, exception);
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    if (DFGGraph_willCatchExceptionInMachineFrame(l->graph, l->origin.forExit, &catchOrigin, &handler)) {
        const MethodOfGettingAValueProfile none = { 0 };
        SELF(appendOSRExit)(l, ExitKind_ExceptionCheck, FTL_NO_VALUE, &none, hadException, DFGNodeOrigin_withForExitAndExitOK(l->origin, catchOrigin, true), true);
        return;
    }
    LBasicBlock continuation = FTLOutput_newBlock(o);
    FTLOutput_branch(o, hadException, RARELY(l->handleExceptions), USUALLY(continuation));
    FTLOutput_appendToBlock(o, continuation);
}
LValue FTLLowerDFGToB3_operationExceptionCheckAndExtractResultIfNeeded(L *l, JITOperationID operation, LValue result)
{
    if (DFG_mayExit(l->graph, l->node) != DFG_DoesNotExit)
        SELF(operationExceptionCheck)(l, operation, result);
    else {
        FTL_ASSERT(!jitOperations[operation].declaredThrowing);
#if ASSERT_ENABLED
        FTLOutput_verify(&l->out, FTLOutput_isZero64(&l->out, loadException(l)));
#endif
    }
    return returnsException(&jitOperations[operation]) && B3Type_isTuple(result->type) ? FTLOutput_extract(&l->out, result, 0) : result;
}
LValue FTLLowerDFGToB3_vmCall(L *l, B3Type type, JITOperationID operation, uint32_t count, const LValue *args)
{
    const JITOperationInfo *info = &jitOperations[operation];
    FTL_ASSERT(info->argumentCount == count);
    if (!info->address)
        SELF(notThere)(l, info->name);
    FTL_ASSERT((info->resultKind == ResultIsVOID) == (type == B3_Void));
    SELF(callPreflight)(l);
    LValue result = FTLOutput_call(&l->out, SELF(typeForOperation)(l, operation, type), info->address, count, args);
    return SELF(operationExceptionCheckAndExtractResultIfNeeded)(l, operation, result);
}

typedef struct OutOfMemorySite { FTLState *state; uint32_t callSite; } OutOfMemorySite;
static void generateThrowOutOfMemory(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)params;
    const OutOfMemorySite *site = data;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    store32_im(jit, TrustedImm((int32_t)site->callSite), (Address){ callFrameRegister, CallFrameSlot_argumentCountIncludingThis * 8 + 4 });
    __typeof__(*site->state->thunkJumps.data) out = { MacroAssembler_jump(jit), JITThunks_get(site->state->graph->vm, ThunkID_ThrowOutOfMemoryError) };
    Vector_append(site->state->graph->arena, &site->state->thunkJumps, out);
    MacroAssembler_endScratchScope(jit, before);
}
void FTLLowerDFGToB3_blessSpeculationOutOfMemory(L *l, B3CheckValue *check, FTLFormattedValue lowValue, DFGNode *highValue, DFGNodeOrigin origin)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    if (DFGGraph_willCatchExceptionInMachineFrame(l->graph, origin.forExit, &catchOrigin, &handler)) {
        const MethodOfGettingAValueProfile profile = DFGGraph_methodOfGettingAValueProfileFor(l->graph, l->node, highValue);
        SELF(blessSpeculationWithProfile)(l, check, ExitKind_WillThrowOutOfMemoryError, lowValue, &profile, DFGNodeOrigin_withForExitAndExitOK(origin, catchOrigin, true), true);
        return;
    }
    OutOfMemorySite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (OutOfMemorySite){ l->ftlState, FTLState_addCodeOrigin(l->ftlState, origin.semantic) };
    B3StackmapValue_setGenerator(check, generateThrowOutOfMemory, site);
}

FTLPatchpointExceptionHandle *FTLLowerDFGToB3_preparePatchpointForExceptions(L *l, B3PatchpointValue *p)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    if (!DFGGraph_willCatchExceptionInMachineFrame(l->graph, l->origin.forExit, &catchOrigin, &handler))
        return FTLPatchpointExceptionHandle_defaultHandle(l->ftlState, l->nodeIndexInGraph);
    const DFGNodeOrigin origin = DFGNodeOrigin_withForExitAndExitOK(l->origin, catchOrigin, true);
    const MethodOfGettingAValueProfile none = { 0 };
    FTLOSRExitDescriptor *d = FTLJITCode_appendOSRExitDescriptor(l->ftlState, DataFormatNone, &none);
    const uint32_t offset = B3Value_numChildren(&p->stackmap.base) + (p->stackmap.base.type != B3_Void);
    const uint32_t first = B3Value_numChildren(&p->stackmap.base);
    SELF(buildExitArguments)(l, d, catchOrigin, FTL_NO_VALUE, &p->stackmap);
    for (uint32_t i = first; i < B3Value_numChildren(&p->stackmap.base); i++)
        B3StackmapValue_setConstraint(l->proc, &p->stackmap, i, B3ValueRep_make(B3ValueRep_LateColdAny));
    return FTLPatchpointExceptionHandle_create(l->ftlState, d, origin, l->nodeIndexInGraph, offset, handler);
}
static void appendTags(L *l, B3PatchpointValue *p, B3ValueRepKind kind)
{
#if defined(__x86_64__)
    B3StackmapValue_append(l->proc, &p->stackmap, l->notCellMask, (B3ValueRep){ .kind = (uint8_t)kind, .reg = notCellMaskRegister });
#endif
    B3StackmapValue_append(l->proc, &p->stackmap, l->numberTag, (B3ValueRep){ .kind = (uint8_t)kind, .reg = numberTagRegister });
}
void FTLLowerDFGToB3_appendTagRegisters(L *l, B3PatchpointValue *p) { appendTags(l, p, B3ValueRep_Register); }
void FTLLowerDFGToB3_appendTagRegistersLate(L *l, B3PatchpointValue *p) { appendTags(l, p, B3ValueRep_LateRegister); }

B3PatchpointValue *FTLLowerDFGToB3_lazySlowPath(L *l, FTLLazySlowPathMaker *make, void *data, uint32_t count, const LValue *args)
{
    l->proc->needsUsedRegisters = true;
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Int64);
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(l->proc, &p->stackmap, args[i], B3ValueRep_make(B3ValueRep_SomeRegister));
    FTLLazySlowPathSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    *site = (FTLLazySlowPathSite){ l->ftlState, make, data, SELF(preparePatchpointForExceptions)(l, p), l->origin.semantic };
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    B3StackmapValue_setGenerator(&p->stackmap, FTLLazySlowPath_generate, site);
    return p;
}
/// Which argument is a number, and which one is the next register.
typedef struct LazyCallSite { const void *function; uint32_t count; FTLLazyArgument args[]; } LazyCallSite;
enum { lazyArgumentsAtMost = 8 };
static FTLLazySlowPathCode makeLazyCall(FTLState *s, const B3ValueRep *locations, uint32_t count, void *data)
{
    (void)s, (void)count;
    const LazyCallSite *site = data;
    EmitArg args[lazyArgumentsAtMost];
    uint32_t next = 1;
    for (uint32_t i = 0; i < site->count; i++)
        args[i] = site->args[i].value ? (EmitArg){ .kind = Arg_Reg, .reg = locations[next++].reg } : (EmitArg){ .kind = Arg_BigImm, .value = site->args[i].immediate };
    return FTL_createLazyCallGenerator(site->function, locations[0].reg, site->count, args);
}
LValue FTLLowerDFGToB3_lazyCall(L *l, JITOperationID operation, uint32_t count, const FTLLazyArgument *args)
{
    const JITOperationInfo *info = &jitOperations[operation];
    FTL_ASSERT(info->argumentCount == count && count <= lazyArgumentsAtMost);
    if (!info->address)
        SELF(notThere)(l, info->name);
    LazyCallSite *site = Arena_allocate(l->graph->arena, sizeof *site + count * sizeof *args);
    *site = (LazyCallSite){ info->address, count };
    LValue values[lazyArgumentsAtMost];
    uint32_t valueCount = 0;
    for (uint32_t i = 0; i < count; i++) {
        site->args[i] = args[i];
        if (args[i].value)
            values[valueCount++] = args[i].value;
    }
    return &SELF(lazySlowPath)(l, makeLazyCall, site, valueCount, values)->stackmap.base;
}

LValue FTLLowerDFGToB3_encodeStructureID(L *l, LValue structure) { return FTLOutput_castToInt32(&l->out, structure); }
LValue FTLLowerDFGToB3_decodeNonNullStructure(L *l, LValue id)
{
    FTLOutput *o = &l->out;
    return FTLOutput_bitOr(o, INT64(structureIDBase), FTLOutput_zeroExtPtr(o, id));
}
LValue FTLLowerDFGToB3_loadStructure(L *l, LValue cell) { return SELF(decodeNonNullStructure)(l, FTLOutput_load32At(&l->out, cell, HEAP(JSCell_structureID))); }
void FTLLowerDFGToB3_storeStructure(L *l, LValue object, LValue structure)
{
    FTLOutput *o = &l->out;
    if (hasInt64(structure)) {
        const Structure *s = (const Structure *)(uintptr_t)asInt64(structure);
        FTLOutput_store32At(o, INT32((uint32_t)(uintptr_t)s), object, HEAP(JSCell_structureID));
        FTLOutput_store32At(o, INT32(s->typeInfoBlob), object, HEAP(JSCell_usefulBytes));
        return;
    }
    FTLOutput_store32At(o, SELF(encodeStructureID)(l, structure), object, HEAP(JSCell_structureID));
    FTLOutput_store32At(o, FTLOutput_load32At(o, structure, HEAP(Structure_indexingModeIncludingHistory)), object, HEAP(JSCell_usefulBytes));
}
LValue FTLLowerDFGToB3_loadDoubleProperty(L *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset) { return FTLOutput_loadDouble(&l->out, SELF(addressOfProperty)(l, storage, identifierNumber, offset)); }
void FTLLowerDFGToB3_storeDoubleProperty(L *l, LValue value, LValue storage, uint32_t identifierNumber, PropertyOffset offset)
{
    FTLOutput_storeDouble(&l->out, value, SELF(addressOfProperty)(l, storage, identifierNumber, offset));
}

/// goes on in a new block behind `slowPath`, which is all that can be reached.
static LValue goesTheSlowWay(L *l, LBasicBlock slowPath)
{
    FTLOutput *o = &l->out;
    LBasicBlock continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, continuation);
    FTLOutput_jump(o, slowPath);
    FTLOutput_appendTo(o, continuation, lastNext);
    return o->intPtrZero;
}
typedef struct HeapCellSite { JITAllocator allocator; JumpList slow; Jump success; bool hasSuccess; const Label *continuation, *slowPath; } HeapCellSite;
static void linkHeapCell(MacroAssembler *jit, void *data)
{
    HeapCellSite *site = data;
    JumpList_linkTo(jit, &site->slow, *site->slowPath);
    if (site->hasSuccess)
        Jump_linkTo(jit, site->success, *site->continuation);
}
static void generateHeapCell(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    HeapCellSite *site = data;
    site->continuation = B3StackmapGenerationParams_successorLabel(params, 0);
    site->slowPath = B3StackmapGenerationParams_successorLabel(params, 1);
#if !defined(__x86_64__)
    const bool before = MacroAssembler_beginAllowScratch(jit);
#endif
    const GPRReg allocator = site->allocator.kind == JITAllocator_Constant ? params->gpScratch[1] : params->reps[1].reg;
    emitAllocate(jit, params->reps[0].reg, site->allocator, allocator, params->gpScratch[0], &site->slow, SlowAllocationResult_UndefinedBehavior);
    if (!B3StackmapGenerationParams_fallsThroughToSuccessor(params, 0)) {
        site->success = MacroAssembler_jump(jit);
        site->hasSuccess = true;
    }
#if !defined(__x86_64__)
    MacroAssembler_endScratchScope(jit, before);
#endif
    B3StackmapGenerationParams_addLatePath(params, linkHeapCell, site);
}
LValue FTLLowerDFGToB3_allocateHeapCell(L *l, LValue allocator, LBasicBlock slowPath)
{
    FTLOutput *o = &l->out;
    HeapCellSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    memset(site, 0, sizeof *site);
    if (hasInt64(allocator)) {
        if (!asInt64(allocator))
            return goesTheSlowWay(l, slowPath);
        site->allocator = (JITAllocator){ JITAllocator_Constant, (LocalAllocator *)(uintptr_t)asInt64(allocator) };
    } else {
        site->allocator = (JITAllocator){ JITAllocator_VariableNonNull, NULL };
        LBasicBlock haveAllocator = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, haveAllocator);
        FTLOutput_branch(o, FTLOutput_notEqual(o, allocator, o->intPtrZero), USUALLY(haveAllocator), RARELY(slowPath));
        FTLOutput_appendTo(o, haveAllocator, lastNext);
    }
    LBasicBlock continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, continuation);
    B3PatchpointValue *p = FTLOutput_patchpoint(o, B3_Int64);
#if !defined(__x86_64__)
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
#endif
    p->effects.terminal = true;
    p->numGPScratchRegisters = 1;
    if (site->allocator.kind == JITAllocator_Constant)
        p->numGPScratchRegisters++;
    else
        B3StackmapValue_append(l->proc, &p->stackmap, allocator, B3ValueRep_make(B3ValueRep_SomeRegisterWithClobber));
    p->resultConstraints.data[0] = B3ValueRep_make(B3ValueRep_SomeEarlyRegister);
    FTLOutput_appendSuccessor(o, USUALLY(continuation));
    FTLOutput_appendSuccessor(o, RARELY(slowPath));
    B3StackmapValue_setGenerator(&p->stackmap, generateHeapCell, site);
    FTLOutput_appendTo(o, continuation, lastNext);
    return &p->stackmap.base;
}
LValue FTLLowerDFGToB3_allocateCell(L *l, LValue allocator, LValue structure, LBasicBlock slowPath)
{
    LValue result = SELF(allocateHeapCell)(l, allocator, slowPath);
    SELF(storeStructure)(l, result, structure);
    return result;
}
LValue FTLLowerDFGToB3_allocateObject(L *l, LValue allocator, LValue structure, LValue butterfly, LBasicBlock slowPath)
{
    FTLOutput *o = &l->out;
    LValue result = SELF(allocateCell)(l, allocator, structure, slowPath);
    const uint32_t start = sizeof(JSObject) / 8;
    LValue end = hasInt64(structure) ? INT32(start + ((const Structure *)(uintptr_t)asInt64(structure))->inlineCapacity)
                                     : FTLOutput_add(o, INT32(start), FTLOutput_load8ZeroExt32At(o, structure, HEAP(Structure_inlineCapacity)));
    SELF(splatWords)(l, result, INT32(start), end, o->int64Zero, PROPERTIES);
    FTLOutput_storePtrAt(o, butterfly, result, HEAP(JSObject_butterfly));
    return result;
}
/// The compiler thread may not make an allocator: without one the birth always takes the slow way, which makes it.
LValue FTLLowerDFGToB3_allocatorForConstantSize(L *l, size_t size, CellAttributes attributes) { return FTLOutput_constIntPtr(&l->out, Heap_allocatorFor(l->graph->vm, size, attributes, false)); }
LValue FTLLowerDFGToB3_allocatorForSize(L *l, CellAttributes attributes, LValue size, LBasicBlock slowPath)
{
    static_assert(atomSize == 16, "one allocator for each 16 bytes");
    FTLOutput *o = &l->out;
    if (hasInt64(size)) {
        LocalAllocator *allocator = Heap_allocatorFor(l->graph->vm, (size_t)asInt64(size), attributes, false);
        return allocator ? FTLOutput_constIntPtr(o, allocator) : goesTheSlowWay(l, slowPath);
    }
    LBasicBlock continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, continuation);
    LValue sizeClass = FTLOutput_lShr(o, FTLOutput_add(o, size, INT64(atomSize - 1)), INT32(4));
    FTLOutput_branch(o, FTLOutput_above(o, sizeClass, INT64(largeCutoff >> 4)), RARELY(slowPath), USUALLY(continuation));
    FTLOutput_appendTo(o, continuation, lastNext);
    LValue table = FTLOutput_constIntPtr(o, Heap_allocatorTable(l->graph->vm, attributes));
    return FTLOutput_loadPtr(o, FTLOutput_baseIndex(o, HEAP(CompleteSubspace_allocatorForSizeStep), table, sizeClass, ValueEmpty, 0));
}
LValue FTLLowerDFGToB3_allocateObjectOfSize(L *l, size_t size, LValue structure, LValue butterfly, LBasicBlock slowPath)
{
    return SELF(allocateObject)(l, SELF(allocatorForConstantSize)(l, size, cellKind), structure, butterfly, slowPath);
}
LValue FTLLowerDFGToB3_allocateVariableSizedObject(L *l, LValue size, Structure *structure, LValue butterfly, LBasicBlock slowPath)
{
    LValue allocator = SELF(allocatorForSize)(l, cellKind, size, slowPath);
    return SELF(allocateObject)(l, allocator, SELF(weakStructure)(l, structure), butterfly, slowPath);
}
LValue FTLLowerDFGToB3_allocateVariableSizedCell(L *l, LValue size, Structure *structure, LBasicBlock slowPath)
{
    LValue allocator = SELF(allocatorForSize)(l, cellKind, size, slowPath);
    return SELF(allocateCell)(l, allocator, SELF(weakStructure)(l, structure), slowPath);
}
static LValue joined(L *l, FTLValueFromBlock a, FTLValueFromBlock b) { return FTLOutput_phi(&l->out, B3_Int64, 2, (FTLValueFromBlock[]){ a, b }); }
LValue FTLLowerDFGToB3_allocateObjectOf(L *l, Structure *structure)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, slowPath);
    LValue fast = SELF(allocateObjectOfSize)(l, sizeof(JSObject) + structure->inlineCapacity * sizeof(JSValue), SELF(weakStructure)(l, structure), o->intPtrZero, slowPath);
    const FTLValueFromBlock fastResult = FTLOutput_anchor(o, fast);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    const FTLValueFromBlock slowResult = FTLOutput_anchor(o, FTL_LAZY_CALL(l, NewObject, FTL_lazyPointer(l->graph->vm), FTL_lazyPointer(structure)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return joined(l, fastResult, slowResult);
}

void FTLLowerDFGToB3_splatWords(L *l, LValue base, LValue begin, LValue end, LValue value, const B3AbstractHeap *heap)
{
    FTLOutput *o = &l->out;
    const uint64_t unrollingLimit = 10;
    if (hasInt32(begin) && hasInt32(end)) {
        const uint64_t from = (uint64_t)(int64_t)asInt32(begin), to = (uint64_t)(int64_t)asInt32(end);
        if (to - from <= unrollingLimit) {
            for (uint64_t i = from; i != to; i++)
                FTLOutput_store64(o, value, FTLOutput_addressIn(o, heap, base, (intptr_t)(i * 8)));
            return;
        }
    }
    LBasicBlock oddWord = FTLOutput_newBlock(o), pairCheck = FTLOutput_newBlock(o), initLoop = FTLOutput_newBlock(o), initDone = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, oddWord);
    LValue beginPointer = FTLOutput_add(o, base, FTLOutput_shl(o, FTLOutput_signExt32ToPtr(o, begin), INT32(3)));
    LValue endPointer = FTLOutput_add(o, base, FTLOutput_shl(o, FTLOutput_signExt32ToPtr(o, end), INT32(3)));
    const FTLValueFromBlock withoutOddWord = FTLOutput_anchor(o, beginPointer);
    FTLOutput_branch(o, FTLOutput_testNonZero32(o, FTLOutput_sub(o, end, begin), o->int32One), UNSURE(oddWord), UNSURE(pairCheck));
    FTLOutput_appendTo(o, oddWord, pairCheck);
    FTLOutput_store64(o, value, FTLOutput_addressIn(o, heap, beginPointer, 0));
    const FTLValueFromBlock afterOddWord = FTLOutput_anchor(o, FTLOutput_add(o, beginPointer, o->intPtrEight));
    FTLOutput_jump(o, pairCheck);
    FTLOutput_appendTo(o, pairCheck, initLoop);
    LValue pairBegin = joined(l, withoutOddWord, afterOddWord);
    const FTLValueFromBlock original = FTLOutput_anchor(o, pairBegin);
    FTLOutput_branch(o, FTLOutput_notEqual(o, pairBegin, endPointer), UNSURE(initLoop), UNSURE(initDone));
    FTLOutput_appendTo(o, initLoop, initDone);
    LValue pointer = FTLOutput_phi(o, B3_Int64, 1, &original);
    FTLOutput_store64(o, value, FTLOutput_addressIn(o, heap, pointer, 0));
    FTLOutput_store64(o, value, FTLOutput_addressIn(o, heap, pointer, 8));
    LValue nextPointer = FTLOutput_add(o, pointer, INT64(16));
    FTLOutput_addIncomingToPhi(pointer, FTLOutput_anchor(o, nextPointer));
    FTLOutput_branch(o, FTLOutput_notEqual(o, nextPointer, endPointer), UNSURE(initLoop), UNSURE(initDone));
    FTLOutput_appendTo(o, initDone, lastNext);
}

static LValue loadCellState(L *l, LValue base) { return FTLOutput_load8ZeroExt32At(&l->out, base, HEAP(JSCell_cellState)); }
void FTLLowerDFGToB3_emitStoreBarrier(L *l, LValue base, bool isFenced)
{
    FTLOutput *o = &l->out;
    LBasicBlock recheckPath = isFenced ? FTLOutput_newBlock(o) : NULL, slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, isFenced ? recheckPath : slowPath);
    LValue threshold = isFenced ? FTLOutput_load32At(o, heapState(l), HEAP(VM_heap_barrierThreshold)) : INT32(blackThreshold);
    FTLOutput_branch(o, FTLOutput_above(o, loadCellState(l, base), threshold), USUALLY(continuation), RARELY(isFenced ? recheckPath : slowPath));
    if (isFenced) {
        FTLOutput_appendTo(o, recheckPath, slowPath);
        FTLOutput_fence(o, HEAP(root), HEAP(JSCell_cellState));
        FTLOutput_branch(o, FTLOutput_above(o, loadCellState(l, base), INT32(blackThreshold)), USUALLY(continuation), RARELY(slowPath));
    }
    FTLOutput_appendTo(o, slowPath, continuation);
    LValue call = FTL_VM_CALL(l, B3_Void, WriteBarrierSlowPath, l->vmValue, base);
    B3AbstractHeapRepository_decorate(l->heaps, B3HeapDecoration_CCallRead, HEAP(root), call);
    B3AbstractHeapRepository_decorate(l->heaps, B3HeapDecoration_CCallWrite, HEAP(JSCell_cellState), call);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
#if !defined(__x86_64__)
static LValue mutatorShouldBeFenced(L *l) { return FTLOutput_load8ZeroExt32At(&l->out, heapState(l), HEAP(VM_heap_mutatorShouldBeFenced)); }
#endif
void FTLLowerDFGToB3_mutatorFence(L *l)
{
    FTLOutput *o = &l->out;
#if defined(__x86_64__)
    FTLOutput_fence(o, HEAP(root), NULL);
#else
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, slowPath);
    FTLOutput_branch(o, mutatorShouldBeFenced(l), RARELY(slowPath), USUALLY(continuation));
    FTLOutput_appendTo(o, slowPath, continuation);
    FTLOutput_fence(o, HEAP(root), NULL);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
#endif
}
static void nukeAndStoreWithFences(L *l, LValue butterfly, LValue object)
{
    FTLOutput *o = &l->out;
    FTLOutput_store32At(o, FTLOutput_bitOr(o, FTLOutput_load32At(o, object, HEAP(JSCell_structureID)), INT32(nukedStructureIDBit)), object, HEAP(JSCell_structureID));
    FTLOutput_fence(o, HEAP(root), NULL);
    FTLOutput_storePtrAt(o, butterfly, object, HEAP(JSObject_butterfly));
    FTLOutput_fence(o, HEAP(root), NULL);
}
void FTLLowerDFGToB3_nukeStructureAndSetButterfly(L *l, LValue butterfly, LValue object)
{
#if defined(__x86_64__)
    nukeAndStoreWithFences(l, butterfly, object);
#else
    FTLOutput *o = &l->out;
    LBasicBlock fastPath = FTLOutput_newBlock(o), slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, fastPath);
    FTLOutput_branch(o, mutatorShouldBeFenced(l), RARELY(slowPath), USUALLY(fastPath));
    FTLOutput_appendTo(o, fastPath, slowPath);
    FTLOutput_storePtrAt(o, butterfly, object, HEAP(JSObject_butterfly));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    nukeAndStoreWithFences(l, butterfly, object);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
#endif
}

static LValue allocatePropertyStorageWithSize(L *l, uint32_t capacity)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, slowPath);
    const size_t bytes = capacity * sizeof(JSValue);
    LValue start = SELF(allocateHeapCell)(l, SELF(allocatorForConstantSize)(l, bytes, auxiliaryKind), slowPath);
    const FTLValueFromBlock fast = FTLOutput_anchor(o, FTLOutput_add(o, INT64(bytes + sizeof(IndexingHeader)), start));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    const FTLLazyArgument vm = FTL_lazyPointer(l->graph->vm);
    const FTLValueFromBlock slow = FTLOutput_anchor(o, capacity == initialOutOfLineCapacity ? FTL_LAZY_CALL(l, AllocateSimplePropertyStorageWithInitialCapacity, vm)
                                                                                           : FTL_LAZY_CALL(l, AllocateSimplePropertyStorage, vm, FTL_lazyImmediate(capacity)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return joined(l, fast, slow);
}
/// The first property lies two words in front of the butterfly, the others go down from there.
static intptr_t offsetOfOutOfLine(uint32_t i) { return -(intptr_t)(sizeof(IndexingHeader) + sizeof(JSValue)) - (intptr_t)(i * sizeof(JSValue)); }
static void copyOutOfLine(L *l, LValue from, LValue to, uint32_t count)
{
    FTLOutput *o = &l->out;
    for (uint32_t i = 0; i < count; i++)
        FTLOutput_storePtr(o, FTLOutput_loadPtr(o, FTLOutput_addressIn(o, PROPERTIES, from, offsetOfOutOfLine(i))), FTLOutput_addressIn(o, PROPERTIES, to, offsetOfOutOfLine(i)));
}
static void clearOutOfLine(L *l, LValue storage, uint32_t oldCapacity, uint32_t capacity)
{
    FTLOutput *o = &l->out;
    SELF(splatWords)(l, storage, INT32(-(int32_t)capacity - 1), INT32(-(int32_t)oldCapacity - 1), o->int64Zero, PROPERTIES);
}
static LValue allocatePropertyStorageWithIndexingHeader(L *l, LValue object, Structure *previous, uint32_t capacity)
{
    FTLOutput *o = &l->out;
    const uint32_t oldCapacity = capacityOf(previous);
    LBasicBlock copyLoop = FTLOutput_newBlock(o), copyDone = FTLOutput_newBlock(o), slowPath = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, copyLoop);
    LValue oldButterfly = FTLOutput_loadPtrAt(o, object, HEAP(JSObject_butterfly));
    LValue vectorLength = FTLOutput_zeroExtPtr(o, FTLOutput_load32NonNegativeAt(o, oldButterfly, HEAP(Butterfly_vectorLength)));
    const size_t beforeVector = capacity * sizeof(JSValue) + sizeof(IndexingHeader);
    LValue size = FTLOutput_add(o, FTLOutput_shl(o, vectorLength, INT32(3)), INT64(beforeVector));
    LValue start = SELF(allocateHeapCell)(l, SELF(allocatorForSize)(l, auxiliaryKind, size, slowPath), slowPath);
    LValue butterfly = FTLOutput_add(o, start, INT64(beforeVector));
    clearOutOfLine(l, butterfly, oldCapacity, capacity);
    copyOutOfLine(l, oldButterfly, butterfly, oldCapacity);
    const FTLValueFromBlock startIndex = FTLOutput_anchor(o, INT64(-1));
    FTLOutput_jump(o, copyLoop);
    FTLOutput_appendTo(o, copyLoop, copyDone);
    LValue index = FTLOutput_phi(o, B3_Int64, 1, &startIndex);
    LValue value = FTLOutput_load64(o, FTLOutput_addressIn(o, HEAP(root), FTLOutput_baseIndexScaled(o, oldButterfly, index, FTLScale_Eight, 0), 0));
    FTLOutput_store64(o, value, FTLOutput_addressIn(o, HEAP(root), FTLOutput_baseIndexScaled(o, butterfly, index, FTLScale_Eight, 0), 0));
    LValue nextIndex = FTLOutput_add(o, index, o->intPtrOne);
    FTLOutput_addIncomingToPhi(index, FTLOutput_anchor(o, nextIndex));
    FTLOutput_branch(o, FTLOutput_notEqual(o, nextIndex, vectorLength), UNSURE(copyLoop), UNSURE(copyDone));
    FTLOutput_appendTo(o, copyDone, slowPath);
    const FTLValueFromBlock fast = FTLOutput_anchor(o, butterfly);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, slowPath, continuation);
    const FTLValueFromBlock slow = FTLOutput_anchor(o, FTL_VM_CALL(l, B3_Int64, AllocateComplexPropertyStorage, l->vmValue, object, INT64(capacity)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return joined(l, fast, slow);
}
LValue FTLLowerDFGToB3_allocatePropertyStorage(L *l, LValue object, Structure *previous)
{
    if (couldHaveIndexingHeader(previous)) {
        if (Structure_canAllocatePropertyStorageInJIT(previous))
            return allocatePropertyStorageWithIndexingHeader(l, object, previous, initialOutOfLineCapacity);
        return FTL_VM_CALL(l, B3_Int64, AllocateComplexPropertyStorageWithInitialCapacity, l->vmValue, object);
    }
    LValue result = allocatePropertyStorageWithSize(l, initialOutOfLineCapacity);
    clearOutOfLine(l, result, 0, initialOutOfLineCapacity);
    return result;
}
LValue FTLLowerDFGToB3_reallocatePropertyStorage(L *l, LValue object, LValue oldStorage, Structure *previous, Structure *next)
{
    const uint32_t oldCapacity = capacityOf(previous), capacity = oldCapacity * outOfLineGrowthFactor;
    FTL_ASSERT(capacity == capacityOf(next));
    if (couldHaveIndexingHeader(previous)) {
        if (Structure_canAllocatePropertyStorageInJIT(previous))
            return allocatePropertyStorageWithIndexingHeader(l, object, previous, capacity);
        return FTL_VM_CALL(l, B3_Int64, AllocateComplexPropertyStorage, l->vmValue, object, FTLOutput_constInt64(&l->out, capacity));
    }
    LValue result = allocatePropertyStorageWithSize(l, capacity);
    copyOutOfLine(l, oldStorage, result, oldCapacity);
    clearOutOfLine(l, result, oldCapacity, capacity);
    return result;
}
LValue FTLLowerDFGToB3_storageForTransition(L *l, LValue object, PropertyOffset offset, Structure *previous, Structure *next)
{
    if (offset < firstOutOfLineOffset)
        return object;
    LValue old = capacityOf(previous) ? FTLOutput_loadPtrAt(&l->out, object, HEAP(JSObject_butterfly)) : NULL;
    if (capacityOf(previous) == capacityOf(next))
        return old;
    LValue result = old ? SELF(reallocatePropertyStorage)(l, object, old, previous, next) : SELF(allocatePropertyStorage)(l, object, previous);
    SELF(nukeStructureAndSetButterfly)(l, result, object);
    return result;
}

void FTLLowerDFGToB3_initializeArrayElements(L *l, LValue indexingType, LValue begin, LValue end, LValue butterfly)
{
    FTLOutput *o = &l->out;
    if (begin == end)
        return;
    if (!hasInt32(indexingType)) {
        LValue isDouble = FTLOutput_equal(o, FTLOutput_bitAnd(o, indexingType, INT32(IndexingShapeMask)), INT32(DoubleShape));
        SELF(splatWords)(l, butterfly, begin, end, FTLOutput_select(o, isDouble, INT64(PNaN_BITS), INT64(ValueEmpty)), HEAP(root));
        return;
    }
    const uint8_t shape = (uint8_t)asInt32(indexingType) & IndexingShapeMask;
    if (shape == UndecidedShape)
        return;
    B3IndexedAbstractHeap *heap = B3AbstractHeapRepository_forIndexingType(l->heaps, (uint8_t)asInt32(indexingType));
    FTL_ASSERT(heap);
    SELF(splatWords)(l, butterfly, begin, end, INT64(shape == DoubleShape ? PNaN_BITS : ValueEmpty), &heap->atAnyIndex);
}
/// Butterfly::optimalContiguousVectorLength: what the size class has room for.
static uint32_t optimalContiguousVectorLength(size_t properties, uint32_t vectorLength)
{
    vectorLength = !vectorLength ? baseContiguousVectorLenEmpty : vectorLength < baseContiguousVectorLen ? baseContiguousVectorLen : vectorLength;
    const size_t bytes = (properties + 1 + (size_t)vectorLength) * sizeof(JSValue), sizeClass = MarkedSpace_sizeClassFor(bytes);
    return (uint32_t)((sizeClass ? sizeClass : bytes) / sizeof(JSValue) - 1 - properties);
}
static LValue startOfElements(L *l, LValue base, LValue preCapacity)
{
    FTLOutput *o = &l->out;
    return FTLOutput_add(o, base, FTLOutput_add(o, FTLOutput_shl(o, FTLOutput_zeroExtPtr(o, preCapacity), INT32(3)), INT64(sizeof(IndexingHeader))));
}
static void storeLengths(L *l, LValue butterfly, LValue publicLength, LValue vectorLength)
{
    FTLOutput_store32At(&l->out, publicLength, butterfly, HEAP(Butterfly_publicLength));
    FTLOutput_store32At(&l->out, vectorLength, butterfly, HEAP(Butterfly_vectorLength));
}
LValue FTLLowerDFGToB3_allocateButterfly(L *l, LValue indexingType, LValue preCapacity, LValue publicLength, LValue vectorLength, bool shouldInitializeElements)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowBlock = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    if (hasInt32(preCapacity) && hasInt32(vectorLength) && (uint32_t)asInt32(vectorLength) <= maxStorageVectorLength)
        vectorLength = INT32(optimalContiguousVectorLength((size_t)asInt32(preCapacity), (uint32_t)asInt32(vectorLength)));
    LValue payload = FTLOutput_shl(o, FTLOutput_zeroExtPtr(o, FTLOutput_add(o, vectorLength, preCapacity)), INT32(3));
    LValue size = FTLOutput_add(o, payload, INT64(sizeof(IndexingHeader)));
    LValue base = SELF(allocateHeapCell)(l, SELF(allocatorForSize)(l, auxiliaryKind, size, slowBlock), slowBlock);
    const FTLValueFromBlock fast = FTLOutput_anchor(o, base);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendToBlock(o, slowBlock);
    const FTLValueFromBlock slow = FTLOutput_anchor(o, FTL_LAZY_CALL(l, AllocateUnitializedAuxiliaryBase, FTL_lazyPointer(SELF(globalObject)(l)), FTL_lazyValue(size)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendToBlock(o, continuation);
    LValue butterfly = startOfElements(l, joined(l, fast, slow), preCapacity);
    storeLengths(l, butterfly, publicLength, vectorLength);
    SELF(initializeArrayElements)(l, indexingType, shouldInitializeElements ? o->int32Zero : publicLength, vectorLength, butterfly);
    return butterfly;
}
LValue FTLLowerDFGToB3_allocateJSArrayWithButterfly(L *l, uint8_t indexingType, LValue publicLength, LValue butterfly)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o);
    JSGlobalObject *realm = SELF(globalObject)(l);
    LValue structure = SELF(weakStructure)(l, DFGGraph_registerStructure(l->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(realm, indexingType)));
    const FTLValueFromBlock fast = FTLOutput_anchor(o, SELF(allocateObjectOfSize)(l, sizeof(JSObject), structure, butterfly, slowCase));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendToBlock(o, slowCase);
    const FTLValueFromBlock slow = FTLOutput_anchor(o, FTL_LAZY_CALL(l, NewArrayWithSize, FTL_lazyPointer(realm), FTL_lazyValue(structure), FTL_lazyValue(publicLength), FTL_lazyValue(butterfly)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendToBlock(o, continuation);
    return joined(l, fast, slow);
}
FTLArrayValues FTLLowerDFGToB3_allocateJSArray(L *l, LValue publicLength, LValue vectorLength, LValue structure, LValue indexingType, bool shouldInitializeElements, bool shouldLargeArraySizeCreateArrayStorage)
{
    FTLOutput *o = &l->out;
    JSGlobalObject *realm = SELF(globalObject)(l);
    LBasicBlock fastCase = FTLOutput_newBlock(o), largeCase = FTLOutput_newBlock(o), failCase = FTLOutput_newBlock(o), continuation = FTLOutput_newBlock(o), slowCase = FTLOutput_newBlock(o);
    LBasicBlock lastNext = FTLOutput_insertNewBlocksBefore(o, fastCase);
    bool canRecompute = vectorLength == publicLength, isStatic = false;
    if (hasInt64(structure) && hasInt32(vectorLength) && (uint32_t)asInt32(vectorLength) <= maxStorageVectorLength) {
        const uint32_t properties = capacityOf((const Structure *)(uintptr_t)asInt64(structure)), length = optimalContiguousVectorLength(properties, (uint32_t)asInt32(vectorLength));
        canRecompute |= hasInt32(publicLength) && (uint32_t)asInt32(publicLength) <= maxStorageVectorLength && optimalContiguousVectorLength(properties, (uint32_t)asInt32(publicLength)) == length;
        vectorLength = INT32(length);
        isStatic = true;
    }
    if (!isStatic) {
        LValue atLeast = FTLOutput_select(o, FTLOutput_below(o, vectorLength, INT32(baseContiguousVectorLen)), INT32(baseContiguousVectorLen), vectorLength);
        vectorLength = FTLOutput_select(o, FTLOutput_isZero32(o, vectorLength), INT32(baseContiguousVectorLenEmpty), atLeast);
    }
    const FTLValueFromBlock noButterfly = FTLOutput_anchor(o, o->intPtrZero);
    FTLOutput_branch(o, shouldLargeArraySizeCreateArrayStorage ? FTLOutput_aboveOrEqual(o, publicLength, INT32(MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH)) : o->booleanFalse, RARELY(largeCase), USUALLY(fastCase));
    FTLOutput_appendTo(o, fastCase, largeCase);
    LValue size = FTLOutput_add(o, FTLOutput_shl(o, FTLOutput_zeroExtPtr(o, vectorLength), INT32(3)), INT64(sizeof(IndexingHeader)));
    LValue start = SELF(allocateHeapCell)(l, SELF(allocatorForSize)(l, auxiliaryKind, size, failCase), failCase);
    LValue butterfly = FTLOutput_add(o, start, INT64(sizeof(IndexingHeader)));
    storeLengths(l, butterfly, publicLength, vectorLength);
    SELF(initializeArrayElements)(l, indexingType, shouldInitializeElements ? o->int32Zero : publicLength, vectorLength, butterfly);
    const FTLValueFromBlock haveButterfly = FTLOutput_anchor(o, butterfly);
    LValue object = SELF(allocateObjectOfSize)(l, sizeof(JSObject), structure, butterfly, failCase);
    const FTLValueFromBlock fastResult = FTLOutput_anchor(o, object), fastButterfly = FTLOutput_anchor(o, butterfly);
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, largeCase, failCase);
    const FTLValueFromBlock largeStructure = FTLOutput_anchor(o, SELF(weakStructure)(l, DFGGraph_registerStructure(l->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(realm, IsArray | ArrayStorageShape))));
    FTLOutput_jump(o, slowCase);
    FTLOutput_appendTo(o, failCase, slowCase);
    const FTLValueFromBlock failStructure = FTLOutput_anchor(o, structure);
    FTLOutput_jump(o, slowCase);
    FTLOutput_appendTo(o, slowCase, continuation);
    LValue structureValue = joined(l, largeStructure, failStructure);
    LValue butterflyValue = FTLOutput_phi(o, B3_Int64, 2, (FTLValueFromBlock[]){ noButterfly, haveButterfly });
    const FTLLazyArgument r = FTL_lazyPointer(realm), s = FTL_lazyValue(structureValue), length = FTL_lazyValue(publicLength), b = FTL_lazyValue(butterflyValue);
    LValue slowArray = canRecompute ? FTL_LAZY_CALL(l, NewArrayWithSize, r, s, length, b) : FTL_LAZY_CALL(l, NewArrayWithSizeAndHint, r, s, length, FTL_lazyValue(vectorLength), b);
    const FTLValueFromBlock slowResult = FTLOutput_anchor(o, slowArray), slowButterfly = FTLOutput_anchor(o, FTLOutput_loadPtrAt(o, slowArray, HEAP(JSObject_butterfly)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    LValue array = joined(l, fastResult, slowResult);
    return (FTLArrayValues){ array, joined(l, fastButterfly, slowButterfly) };
}
FTLArrayValues FTLLowerDFGToB3_allocateUninitializedContiguousJSArray(L *l, LValue publicLength, LValue vectorLength, Structure *structure)
{
    return SELF(allocateJSArray)(l, publicLength, vectorLength, SELF(weakStructure)(l, structure), FTLOutput_constInt32(&l->out, Structure_indexingType(structure)), false, false);
}
