/// One stub for all cases of a cache of FTL: the list of cases is cleaned, a chain of questions or a tree over the structures leads to each, the rest calls the slow operation. After the functions of
/// RepatchingPropertyInlineCache in bytecode/InlineCacheCompiler.cpp and bytecode/PropertyInlineCache.cpp of JavaScriptCore (two-clause BSD).
#include "InlineCacheHandlers.h"
#include "StructureInternals.h"
#include "InlineCacheCompiler.h"
#include "SharedJITStubSet.h"
#include "BinarySwitch.h"
#include <stdlib.h>
#include <string.h>

#if defined(__x86_64__) || defined(_M_X64)
enum { stackSizeInBytesAfterICStubPrologue = 16 };
#else
enum { stackSizeInBytesAfterICStubPrologue = 0 };
#endif
enum { sizeOfCallerFrameAndPC = 16 };

static void *grown(void *data, uint32_t *capacity, uint32_t size, size_t each)
{
    if (size < *capacity)
        return data;
    *capacity = *capacity ? *capacity * 2 : 8;
    data = realloc(data, *capacity * each);
    RELEASE_ASSERT(data);
    return data;
}

void InlineCacheCompiler_succeed(InlineCacheCompiler *c)
{
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(c->allocator, c->jit, c->preservedReusedRegisterState);
    InlineCacheCompiler_emitICStubEpilogue(c->jit);
    ret(c->jit);
}
ScratchRegisterAllocator InlineCacheCompiler_makeDefaultScratchAllocator(const InlineCacheCompiler *c, GPRReg extraToLock)
{
    ScratchRegisterAllocator a = { .usedRegisters = c->cache->usedRegisters };
    const PropertyInlineCacheRegisters *r = &c->cache->registers;
    const GPRReg locked[] = { r->baseGPR, r->valueGPR, r->extraGPR, r->extra2GPR, r->propertyCacheGPR, r->arrayProfileGPR, extraToLock };
    for (size_t i = 0; i < sizeof locked / sizeof *locked; ++i)
        ScratchRegisterAllocator_lock(&a, locked[i]);
    return a;
}

/// --- calls: what lives is saved around them
static RegisterSet calleeSaveRegisters(void)
{
    RegisterSet set = RegisterSet_filter(RegisterSet_vmCalleeSaveRegisters(), RegisterSet_calleeSaveRegisters());
    set = RegisterSet_merge(RegisterSet_merge(set, RegisterSet_reservedHardwareRegisters()), RegisterSet_stackRegisters());
    set.upper = set.bits;
    return set;
}
static void calculateLiveRegisters(InlineCacheCompiler *c)
{
    if (c->calculatedRegistersForCallAndExceptionHandling)
        return;
    c->calculatedRegistersForCallAndExceptionHandling = true;
    JITCode *code = c->codeBlock->jitCode;
    RegisterSet live = code->vtable->liveRegistersToPreserveAtExceptionHandlingCallSite(code, c->codeBlock, c->cache->base.callSiteIndex);
    live.upper = 0;
    c->liveRegistersToPreserveAtExceptionHandlingCallSite = live;
    c->needsToRestoreRegistersIfException = RegisterSet_numberOfSetRegisters(live) > 0;
    RELEASE_ASSERT(!c->needsToRestoreRegistersIfException || JITCode_isOptimizingJIT(CodeBlock_jitType(c->codeBlock)));
    c->liveRegistersForCall = RegisterSet_exclude(RegisterSet_merge(live, c->allocator->usedRegisters), calleeSaveRegisters());
    c->liveRegistersForCall.upper = 0;
}
SpillState InlineCacheCompiler_preserveLiveRegistersToStackForCall(InlineCacheCompiler *c, RegisterSet extra)
{
    calculateLiveRegisters(c);
    RegisterSet live = RegisterSet_filter(RegisterSet_merge(c->liveRegistersForCall, extra), RegisterSet_allScalarRegisters());
    live.upper = 0;
    return (SpillState){ live, preserveRegistersToStackForCall(c->jit, live, 0) };
}
void InlineCacheCompiler_restoreLiveRegistersFromStackForCall(InlineCacheCompiler *c, SpillState spill, GPRReg result)
{
    RegisterSet ignore = { 0 };
    if (result != InvalidReg)
        RegisterSet_add(&ignore, result);
    restoreRegistersFromStackForCall(c->jit, spill.spilledRegisters, ignore, spill.numberOfStackBytesUsedForRegisterPreservation, 0);
}
void InlineCacheCompiler_restoreLiveRegistersFromStackForCallWithThrownException(InlineCacheCompiler *c, SpillState spill)
{
    calculateLiveRegisters(c);
    RegisterSet ignore = RegisterSet_exclude(spill.spilledRegisters, c->liveRegistersToPreserveAtExceptionHandlingCallSite);
    restoreRegistersFromStackForCall(c->jit, spill.spilledRegisters, ignore, spill.numberOfStackBytesUsedForRegisterPreservation, 0);
}
static CallSiteIndex callSiteIndexForExceptionHandlingOrOriginal(InlineCacheCompiler *c)
{
    calculateLiveRegisters(c);
    if (!c->calculatedCallSiteIndex) {
        c->calculatedCallSiteIndex = true;
        const CallSiteIndex original = c->cache->base.callSiteIndex;
        c->callSiteIndex = c->needsToRestoreRegistersIfException ? CodeBlock_newExceptionHandlingCallSiteIndex(c->codeBlock, original) : original;
    }
    return c->callSiteIndex;
}
static void storeCallSiteIndex(InlineCacheCompiler *c, CallSiteIndex index)
{
    store32_im(c->jit, I((int32_t)index), (Address){ callFrameRegister, CallFrameSlot_argumentCountIncludingThis * 8 + 4 });
}
void InlineCacheCompiler_emitStoreCallSiteIndexForJSCall(InlineCacheCompiler *c) { storeCallSiteIndex(c, callSiteIndexForExceptionHandlingOrOriginal(c)); }
/// The check behind a call into C restores the registers itself, so the place's own index is enough.
void InlineCacheCompiler_emitStoreCallSiteIndexForCCall(InlineCacheCompiler *c) { storeCallSiteIndex(c, c->cache->base.callSiteIndex); }
#if defined(__x86_64__) || defined(_M_X64)
static void pushScratch(MacroAssembler *jit, GPRReg reg) { push_r(jit, reg); }
static void popScratch(MacroAssembler *jit, GPRReg reg) { pop_r(jit, reg); }
#else
static void pushScratch(MacroAssembler *jit, GPRReg reg) { pushToSave_r(jit, reg); }
static void popScratch(MacroAssembler *jit, GPRReg reg) { popToRestore_r(jit, reg); }
#endif
static HandlerInfo originalExceptionHandler(const InlineCacheCompiler *c)
{
    RELEASE_ASSERT(c->needsToRestoreRegistersIfException);
    const HandlerInfo *handler = CodeBlock_handlerForIndex(c->codeBlock, c->cache->base.callSiteIndex);
    RELEASE_ASSERT(handler);
    return *handler;
}
void InlineCacheCompiler_emitExplicitExceptionHandler(InlineCacheCompiler *c)
{
    MacroAssembler *jit = c->jit;
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(c->allocator, jit, c->preservedReusedRegisterState);
    pushScratch(jit, regT0);
    copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(jit, c->vm, regT0);
    popScratch(jit, regT0);
    const void *target = JITThunks_get(c->vm, ThunkID_HandleException);
    if (c->needsToRestoreRegistersIfException) {
        storePtr_ra(jit, callFrameRegister, (AbsoluteAddress){ &VM_fields(c->vm)->callFrameForCatch });
        target = originalExceptionHandler(c).nativeCode;
    }
    Jump_linkThunk(jit, MacroAssembler_jump(jit), target);
}
void InlineCacheCompiler_emitCheckExceptionAfterCCall(InlineCacheCompiler *c, SpillState spill)
{
    MacroAssembler *jit = c->jit;
    Jump exception = emitExceptionCheck(jit, c->vm, InvalidReg), noException = MacroAssembler_jump(jit);
    Jump_link(jit, exception);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCallWithThrownException(c, spill);
    InlineCacheCompiler_emitExplicitExceptionHandler(c);
    Jump_link(jit, noException);
}
void InlineCacheCompiler_emitJSCall(InlineCacheCompiler *c, uint32_t index, uint32_t count, const EmitArg *arguments, GPRReg resultGPR, SpillState spill)
{
    MacroAssembler *jit = c->jit;
    c->hasSpillStateForJSCall = true, c->spillStateForJSCall = spill;
    const uint32_t bytes = ((CallFrameSlot_thisArgument + count + 1) & ~1u) * 8 - sizeOfCallerFrameAndPC;
    sub64_ir(jit, I(bytes), stackPointerRegister);
    store32_im(jit, I(count), (Address){ stackPointerRegister, CallFrameSlot_argumentCountIncludingThis * 8 - sizeOfCallerFrameAndPC });
    store64_rm(jit, c->scratchGPR, (Address){ stackPointerRegister, CallFrameSlot_callee * 8 - sizeOfCallerFrameAndPC });
    for (uint32_t i = 0; i < count; ++i) {
        const Address slot = { stackPointerRegister, (int32_t)(CallFrameSlot_thisArgument + i) * 8 - sizeOfCallerFrameAndPC };
        if (arguments[i].kind == Arg_Reg)
            store64_rm(jit, arguments[i].reg, slot);
        else
            store64_im(jit, I(arguments[i].value), slot);
    }
    move_rr(jit, c->scratchGPR, regT0);
    CallLinkInfo *info = c->callLinkInfos[index] = calloc(1, sizeof *info);
    RELEASE_ASSERT(info);
    CallLinkInfo_initialize(info, c->vm, c->codeBlock, CallType_Call, c->cache->base.codeOrigin);
    info->isOptimizing = true;
    OptimizingCallLinkInfo_emitFastPath(info, jit);
    if (resultGPR != InvalidReg)
        setupResults(jit, resultGPR, InvalidReg);
    const int32_t stubStackSize = sizeOfCallerFrameAndPC + (int32_t)c->preservedReusedRegisterState.numberOfBytesPreserved + (int32_t)spill.numberOfStackBytesUsedForRegisterPreservation;
    add64_irr(jit, I(CodeBlock_stackPointerOffset(c->codeBlock) * 8 - stubStackSize), callFrameRegister, stackPointerRegister);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, resultGPR);
    InlineCacheCompiler_succeed(c);
}

/// --- the way of a miss: the slow operation, then back like any other answer
static void emitSlowPathCallForRepatchingIC(InlineCacheCompiler *c)
{
    MacroAssembler *jit = c->jit;
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitStoreCallSiteIndexForCCall(c);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, c->vm);
    const EmitArg base = EmitArg_reg(c->baseGPR), value = EmitArg_reg(c->valueGPR), property = EmitArg_reg(c->propertyGPR), thisValue = EmitArg_reg(c->thisGPR), cache = EmitArg_number((int64_t)(uintptr_t)c->cache), profile = EmitArg_number(0);
    bool hasResult = true;
#define ARGUMENTS(...) setupArguments(jit, sizeof (EmitArg[]){ __VA_ARGS__ } / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ })
    switch ((AccessType)c->cache->base.accessType) {
    case AccessType_GetById: case AccessType_GetByIdDirect: case AccessType_InById: case AccessType_GetPrivateNameById: case AccessType_DeleteByIdStrict: case AccessType_DeleteByIdSloppy:
        ARGUMENTS(base, cache);
        break;
    case AccessType_GetByIdWithThis:
        ARGUMENTS(base, thisValue, cache);
        break;
    case AccessType_GetByVal: case AccessType_InByVal:
        ARGUMENTS(base, property, cache, profile);
        break;
    case AccessType_GetByValWithThis:
        ARGUMENTS(base, property, thisValue, cache, profile);
        break;
    case AccessType_CheckPrivateBrand: case AccessType_SetPrivateBrand:
        hasResult = false;
        [[fallthrough]];
    case AccessType_GetPrivateName: case AccessType_HasPrivateName: case AccessType_HasPrivateBrand: case AccessType_DeleteByValStrict: case AccessType_DeleteByValSloppy: case AccessType_InstanceOf:
        ARGUMENTS(base, property, cache);
        break;
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy: case AccessType_DefinePrivateNameById: case AccessType_SetPrivateNameById:
        ARGUMENTS(value, base, cache);
        hasResult = false;
        break;
    case AccessType_PutByValStrict: case AccessType_PutByValSloppy: case AccessType_PutByValDirectStrict: case AccessType_PutByValDirectSloppy: case AccessType_DefinePrivateNameByVal: case AccessType_SetPrivateNameByVal:
        ARGUMENTS(base, property, value, cache, profile);
        hasResult = false;
        break;
    case numberOfAccessTypes:
        RELEASE_ASSERT(false);
    }
#undef ARGUMENTS
    move_ir(jit, POINTER(&c->cache->slowOperation), nonPreservedNonArgumentGPR0);
    call_m(jit, (Address){ nonPreservedNonArgumentGPR0, 0 });
    const GPRReg result = hasResult ? c->valueGPR : InvalidReg;
    if (hasResult)
        setupResults(jit, result, InvalidReg);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    InlineCacheCompiler_emitCheckExceptionAfterCCall(c, spill);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, result);
    InlineCacheCompiler_succeed(c);
}

/// --- which cases, and in which order
static void retainUsefulCases(InlineCacheCompiler *c, const PolymorphicAccess *poly, AccessCaseList *cases, WatchpointSet **additional, uint32_t *additionalCount)
{
    for (uint32_t i = 0; i < poly->size; ++i) {
        AccessCase *some = poly->list[i];
        if (!AccessCase_couldStillSucceed(some))
            continue;
        WatchpointSet *sets[2];
        uint32_t count = 0;
        if (some->additionalSet)
            sets[count++] = some->additionalSet;
        InlineWatchpointSet *shared = some->structure ? Structure_sharedPolyProtoWatchpoint(some->structure) : NULL;
        if (shared && InlineWatchpointSet_isStillValid(shared))
            sets[count++] = InlineWatchpointSet_inflate(shared);
        bool useful = true;
        for (uint32_t k = 0; k < count; ++k)
            useful &= WatchpointSet_isStillValid(sets[k]);
        for (uint32_t j = i + 1; j < poly->size && useful; ++j)
            useful = !AccessCase_canReplace(poly->list[j], some);
        if (!useful)
            continue;
        AccessCase_ref(some);
        AccessCaseList_append(cases, some);
        for (uint32_t k = 0; k < count; ++k)
            additional[(*additionalCount)++] = sets[k];
    }
    AccessCase *folded = InlineCacheCompiler_tryFoldToMegamorphic(c->vm, &c->cache->base, cases);
    if (!folded)
        return;
    for (uint32_t i = 0; i < cases->size; ++i)
        AccessCase_deref(cases->data[i]);
    cases->size = 0, *additionalCount = 0;
    AccessCaseList_append(cases, folded);
}
typedef enum KeyKind { KeyKind_Int32, KeyKind_String, KeyKind_Symbol, KeyKind_Value, numberOfKeyKinds } KeyKind;
static KeyKind keyKindOf(const InlineCacheCompiler *c, const AccessCase *a)
{
    if (AccessCase_requiresIdentifierNameMatch(a)) {
        const JSCell *cell = CacheableIdentifier_cell(a->identifier);
        return (cell ? cell->type == SymbolType : JSAtom_isSymbol(c->vm, CacheableIdentifier_uid(a->identifier))) ? KeyKind_Symbol : KeyKind_String;
    }
    return AccessCase_requiresInt32PropertyCheck(a) ? KeyKind_Int32 : KeyKind_Value;
}
static void emitCascade(InlineCacheCompiler *c, const AccessCaseList *keys, bool hasConstantIdentifier)
{
    MacroAssembler *jit = c->jit;
    JumpList fallThrough = { 0 };
    uint32_t count[numberOfKeyKinds] = { 0 };
    for (uint32_t i = 0; i < keys->size; ++i)
        ++count[hasConstantIdentifier ? KeyKind_Value : keyKindOf(c, keys->data[i])];
    const PropertyInlineCache *cache = &c->cache->base;
    for (KeyKind kind = KeyKind_Int32; kind < numberOfKeyKinds; ++kind) {
        if (!count[kind])
            continue;
        JumpList_link(jit, &fallThrough);
        fallThrough = (JumpList){ 0 };
        JumpList otherKey = { 0 };
        switch (kind) {
        case KeyKind_Int32:
            if (!cache->propertyIsInt32)
                JumpList_append(jit, &otherKey, branchIfNotInt32(jit, c->propertyGPR));
            break;
        case KeyKind_String:
            if (!cache->propertyIsString) {
                JumpList_append(jit, &otherKey, branchIfNotCell(jit, c->propertyGPR));
                JumpList_append(jit, &otherKey, branchIfNotString(jit, c->propertyGPR));
            }
            loadPtr_mr(jit, FIELD(c->propertyGPR, JSString, fiber), c->scratchGPR);
            JumpList_append(jit, &c->failAndRepatch, branchIfRopeStringImpl(jit, c->scratchGPR));
            break;
        case KeyKind_Symbol:
            if (!cache->propertyIsSymbol) {
                JumpList_append(jit, &otherKey, branchIfNotCell(jit, c->propertyGPR));
                JumpList_append(jit, &otherKey, branchIfNotType(jit, c->propertyGPR, SymbolType, SymbolType));
            }
            break;
        case KeyKind_Value: case numberOfKeyKinds:
            break;
        }
        for (uint32_t i = keys->size; i--;) {
            if ((hasConstantIdentifier ? KeyKind_Value : keyKindOf(c, keys->data[i])) != kind)
                continue;
            JumpList_link(jit, &fallThrough);
            fallThrough = (JumpList){ 0 };
            InlineCacheCompiler_generateWithGuard(c, i, keys->data[i], &fallThrough);
        }
        bool more = false;
        for (KeyKind later = kind + 1; later < numberOfKeyKinds; ++later)
            more |= count[later] != 0;
        for (uint32_t i = 0; i < otherKey.size; ++i)
            JumpList_append(jit, more ? &fallThrough : &c->failAndRepatch, otherKey.data[i]);
    }
    for (uint32_t i = 0; i < fallThrough.size; ++i)
        JumpList_append(jit, &c->failAndRepatch, fallThrough.data[i]);
}
static void emitTreeOverStructures(InlineCacheCompiler *c, const AccessCaseList *keys)
{
    MacroAssembler *jit = c->jit;
    int64_t *values = malloc(keys->size * sizeof *values);
    RELEASE_ASSERT(values);
    for (uint32_t i = 0; i < keys->size; ++i)
        values[i] = (int32_t)StructureID_encode(keys->data[i]->structure);
    load32_mr(jit, FIELD(c->baseGPR, JSCell, structureID), c->scratchGPR);
    BinarySwitch *tree = BinarySwitch_new(jit, c->scratchGPR, values, keys->size, false);
    for (uint32_t at; BinarySwitch_advance(tree, &at);)
        InlineCacheCompiler_generateWithoutGuard(c, at, keys->data[at]);
    const JumpList *rest = BinarySwitch_fallThrough(tree);
    for (uint32_t i = 0; i < rest->size; ++i)
        JumpList_append(jit, &c->failAndRepatch, rest->data[i]);
    free(values);
}

/// --- the whole stub
typedef struct HandlerTask { InlineCacheCompiler *compiler; HandlerInfo handler; Label at; } HandlerTask;
static void registerHandler(LinkBuffer *l, void *data)
{
    HandlerTask *task = data;
    task->handler.nativeCode = LinkBuffer_locationOf(l, task->at);
    task->handler.start = task->compiler->callSiteIndex, task->handler.end = task->compiler->callSiteIndex + 1;
    CodeBlock_appendExceptionHandler(task->compiler->codeBlock, task->handler);
}
/// Only an exception out of a getter, a setter or a trap comes here, from genericUnwind: the saved registers are given back, then the handler of the place goes on.
static void emitMakeshiftCatchHandler(InlineCacheCompiler *c)
{
    MacroAssembler *jit = c->jit;
    HandlerTask task = { c, originalExceptionHandler(c), MacroAssembler_label(jit) };
    loadPtr_ar(jit, (AbsoluteAddress){ &VM_fields(c->vm)->callFrameForCatch }, callFrameRegister);
    const int32_t used = stackSizeInBytesAfterICStubPrologue + (int32_t)c->preservedReusedRegisterState.numberOfBytesPreserved + (int32_t)c->spillStateForJSCall.numberOfStackBytesUsedForRegisterPreservation;
    add64_irr(jit, I(CodeBlock_stackPointerOffset(c->codeBlock) * 8 - used), callFrameRegister, stackPointerRegister);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCallWithThrownException(c, c->spillStateForJSCall);
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(c->allocator, jit, c->preservedReusedRegisterState);
    Jump_linkThunk(jit, MacroAssembler_jump(jit), task.handler.nativeCode);
    MacroAssembler_addLinkTask(jit, registerHandler, &task, sizeof task);
}
static InlineCacheHandler *createHandler(InlineCacheCompiler *c, PolymorphicAccessJITStubRoutine *stub)
{
    InlineCacheHandler *h = aligned_alloc(64, (sizeof *h + 63) & ~(size_t)63);
    RELEASE_ASSERT(h);
    memset(h, 0, sizeof *h);
    h->refCount = 1;
    h->callTarget = stub->base.code->start, h->jumpTarget = stub->base.code->start + prologueSizeInBytesICStub;
    h->stubRoutine = stub;
    h->next = InlineCacheCompiler_generateSlowPathHandler(c->vm, c->cache->base.accessType);
    InlineCacheHandler_watchStub(h, c->codeBlock, &c->cache->base);
    return h;
}
typedef struct CellList { uint32_t size, capacity; JSCell **data; } CellList;
static void addCell(void *opaque, JSCell *cell)
{
    CellList *l = opaque;
    l->data = grown(l->data, &l->capacity, l->size, sizeof *l->data);
    l->data[l->size++] = cell;
}
/// Takes the old list of the place out and puts the cases of the new stub in.
static void replaceList(PolymorphicAccess *poly, const AccessCaseList *keys)
{
    AccessCase **list = malloc(keys->size * sizeof *list + sizeof *list);
    RELEASE_ASSERT(list);
    for (uint32_t i = 0; i < keys->size; ++i)
        AccessCase_ref(list[i] = keys->data[i]);
    for (uint32_t i = 0; i < poly->size; ++i)
        AccessCase_deref(poly->list[i]);
    free(poly->list);
    poly->list = list, poly->size = keys->size, poly->capacity = keys->size + 1;
}
static void setRegisters(InlineCacheCompiler *c)
{
    const PropertyInlineCacheRegisters *r = &c->cache->registers;
    const AccessType type = c->cache->base.accessType;
    c->baseGPR = r->baseGPR, c->valueGPR = r->valueGPR, c->thisGPR = r->baseGPR, c->propertyGPR = r->extraGPR;
    if (type == AccessType_GetByIdWithThis || type == AccessType_GetByValWithThis)
        c->thisGPR = r->extraGPR, c->propertyGPR = r->extra2GPR;
}

static AccessGenerationResult compile(InlineCacheCompiler *c, AccessCaseList *keys, WatchpointSet **additional, uint32_t additionalCount)
{
    MacroAssembler *jit = c->jit;
    ScratchRegisterAllocator allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, InvalidReg);
    c->allocator = &allocator;
    c->scratchGPR = ScratchRegisterAllocator_allocateScratchGPR(&allocator), c->scratchFPR = InvalidReg;
    const bool hasConstantIdentifier = PropertyInlineCache_hasConstantIdentifier(c->cache->base.accessType);
    bool doesCalls = false, doesJSCalls = false, allGuardedByStructureCheck = hasConstantIdentifier;
    CellList cells = { 0 };
    for (uint32_t i = 0; i < keys->size; ++i) {
        const AccessCase *a = keys->data[i];
        if (c->scratchFPR == InvalidReg && AccessCaseType_needsScratchFPR(a->type))
            c->scratchFPR = ScratchRegisterAllocator_allocateScratchFPR(&allocator);
        if (AccessCase_doesCalls(a))
            doesCalls = true, AccessCase_forEachDependentCell(a, addCell, &cells);
        doesJSCalls |= AccessCaseType_doesJSCalls(a->type);
        allGuardedByStructureCheck &= AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(a);
    }

    InlineCacheCompiler_emitICStubPrologue(jit);
#if ASSERT_ENABLED
    add64_irr(jit, I(CodeBlock_stackPointerOffset(c->codeBlock) * 8 - stackSizeInBytesAfterICStubPrologue), callFrameRegister, scratchRegister);
    Jump ok = branch64_crr(jit, Equal, stackPointerRegister, scratchRegister);
    breakpoint(jit);
    Jump_link(jit, ok);
#endif
    c->preservedReusedRegisterState = ScratchRegisterAllocator_preserveReusedRegistersByPushing(&allocator, jit, NoExtraSpace);

    if (!keys->size)
        JumpList_append(jit, &c->failAndRepatch, MacroAssembler_jump(jit));
    else if (!allGuardedByStructureCheck || keys->size == 1)
        emitCascade(c, keys, hasConstantIdentifier);
    else
        emitTreeOverStructures(c, keys);

    if (c->failAndIgnore.size) {
        JumpList_link(jit, &c->failAndIgnore);
        move_ir(jit, POINTER(&c->cache->base.countdown), c->scratchGPR);
        add8_im(jit, I(1), (Address){ c->scratchGPR, 0 });
    }
    RELEASE_ASSERT(c->cache->slowOperation);
    JumpList_link(jit, &c->failAndRepatch);
    emitSlowPathCallForRepatchingIC(c);
    const bool ownsHandler = c->needsToRestoreRegistersIfException && doesJSCalls;
    if (ownsHandler)
        emitMakeshiftCatchHandler(c);

    LinkBuffer *l = LinkBuffer_new(jit, c->vm, Profile_InlineCache, JITCompilationCanFail);
    ExecutableMemoryHandle *code = l ? LinkBuffer_finalizeCode(l, "access stub") : NULL;
    if (!code) {
        if (l && ownsHandler)
            CodeBlock_removeExceptionHandlerForCallSite(c->codeBlock, c->callSiteIndex);
        else if (c->calculatedCallSiteIndex && c->needsToRestoreRegistersIfException)
            CodeBlock_removeDisposableCallSiteIndex(c->codeBlock, c->callSiteIndex);
        for (uint32_t i = 0; i < keys->size; ++i) {
            AccessCase_deref(keys->data[i]);
            if (c->callLinkInfos[i])
                CallLinkInfo_destroy(c->vm, c->callLinkInfos[i]), free(c->callLinkInfos[i]);
        }
        free(cells.data);
        return (AccessGenerationResult){ .kind = GaveUp };
    }
    const ICJITStubRoutineParts parts = { .code = code, .cases = keys->data, .caseCount = keys->size, .weakStructures = c->weakStructures.data, .weakStructureCount = c->weakStructures.size, .owner = &c->codeBlock->cell,
        .cells = cells.data, .cellCount = cells.size, .callLinkInfos = c->callLinkInfos, .callLinkInfoCount = keys->size, .makesCalls = doesCalls, .codeBlockForExceptionHandlers = ownsHandler ? c->codeBlock : NULL,
        .exceptionHandlerCallSiteIndex = c->callSiteIndex };
    PolymorphicAccessJITStubRoutine *stub = createICJITStubRoutine(c->vm, &parts);
    free(cells.data);
    PolymorphicAccessJITStubRoutine_connectWatchpointSets(c->vm, stub, c->conditions.data, c->conditions.size, additional, additionalCount);
    bool isMegamorphic = false;
    for (uint32_t i = 0; i < keys->size; ++i)
        isMegamorphic |= AccessCase_isMegamorphic(keys->data[i]);
    replaceList(c->cache->stub, keys);
    return (AccessGenerationResult){ .kind = isMegamorphic ? GeneratedMegamorphicCode : keys->size >= Options.maxAccessVariantListSize ? GeneratedFinalCode : GeneratedNewCode, .handler = createHandler(c, stub) };
}
AccessGenerationResult InlineCacheCompiler_compileStub(JSGlobalObject *ctx, CodeBlock *code, RepatchingPropertyInlineCache *cache, bool isStrict)
{
    Arena arena;
    Arena_begin(&arena);
    InlineCacheCompiler c = { .vm = code->vm, .globalObject = cache->base.globalObject ? cache->base.globalObject : ctx, .codeBlock = code, .cache = cache, .jit = MacroAssembler_new(&arena), .arena = &arena, .isStrict = isStrict };
    setRegisters(&c);
    AccessCaseList keys;
    AccessCaseList_init(&keys);
    WatchpointSet **additional = malloc((cache->stub->size * 2 + 1) * sizeof *additional);
    uint32_t additionalCount = 0;
    RELEASE_ASSERT(additional);
    retainUsefulCases(&c, cache->stub, &keys, additional, &additionalCount);
    RELEASE_ASSERT((c.callLinkInfos = calloc(keys.size + 1, sizeof *c.callLinkInfos)));
    AccessGenerationResult result = compile(&c, &keys, additional, additionalCount);
    AccessCaseList_destroy(&keys);
    free(additional), free(c.callLinkInfos);
    Arena_end(&arena);
    return result;
}

/// --- the place in the code
static void initializeWithUnitHandler(CodeBlock *code, PropertyInlineCache *cache, InlineCacheHandler *handler)
{
    if (cache->handler) {
        InlineCacheHandler_removeOwner(cache->handler, code);
        InlineCacheHandler_deref(cache->handler);
    }
    cache->handler = handler;
    InlineCacheHandler_addOwner(handler, code);
}
void RepatchingPropertyInlineCache_rewireStubAsCallInAccess(CodeBlock *code, RepatchingPropertyInlineCache *cache, InlineCacheHandler *handler)
{
    initializeWithUnitHandler(code, &cache->base, handler);
    const uint32_t callSize = MacroAssembler_callReplacementSize(), inlineCodeSize = (uint32_t)(cache->doneLocation - cache->startLocation);
    RELEASE_ASSERT(inlineCodeSize >= callSize);
    uint8_t *call = cache->doneLocation - callSize;
    MacroAssembler_replaceWithCall(call, handler->callTarget);
    if (inlineCodeSize - callSize >= MacroAssembler_maxJumpReplacementSize())
        MacroAssembler_replaceWithJump(cache->startLocation, call);
    else if (inlineCodeSize > callSize)
        MacroAssembler_replaceWithNops(cache->startLocation, inlineCodeSize - callSize);
}
void RepatchingPropertyInlineCache_rewireStubAsJumpInAccess(CodeBlock *code, RepatchingPropertyInlineCache *cache)
{
    InlineCacheHandler *h = aligned_alloc(64, (sizeof *h + 63) & ~(size_t)63);
    RELEASE_ASSERT(h);
    memset(h, 0, sizeof *h);
    h->refCount = 1, h->callTarget = h->jumpTarget = cache->slowPathStartLocation;
    initializeWithUnitHandler(code, &cache->base, h);
    MacroAssembler_replaceWithJump(cache->startLocation, cache->slowPathStartLocation);
}

/// --- handlers that a stub adds to its CodeBlock
void CodeBlock_removeExceptionHandlerForCallSite(CodeBlock *code, CallSiteIndex index)
{
    for (uint32_t i = 0; i < code->exceptionHandlerCount; ++i) {
        HandlerInfo *h = &code->exceptionHandlers[i];
        if (h->start > index || h->end <= index)
            continue;
        memmove(h, h + 1, (code->exceptionHandlerCount - i - 1) * sizeof *h);
        --code->exceptionHandlerCount;
        CodeBlock_removeDisposableCallSiteIndex(code, index);
        return;
    }
    RELEASE_ASSERT(false);
}
