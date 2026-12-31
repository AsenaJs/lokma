/// The handlers of inline caches for names, by a constant name and by one in a register. After bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
///
/// A handler asks for the structure of the base (and the name, and what cannot be watched), does its access and returns; else it goes to the next one. handlerGPR points at its InlineCacheHandler.
/// Until everything is asked, only scratch registers are written, so the next handler finds the values of the place where they were. The barrier for a stored value is the caller's.
#include "InlineCacheHandlers.h"
#include "yarr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define I(n) TrustedImm(n)
#if defined(__x86_64__) || defined(_M_X64)
#define X64 1
#else
#define X64 0
#endif
#define HANDLER(field) ((Address){ handlerGPR, (int32_t)offsetof(InlineCacheHandler, field) })
#define CACHE(field) ((Address){ r->propertyCache, (int32_t)offsetof(PropertyInlineCache, field) })
#define STRUCTURE_ID(cell) ((Address){ cell, (int32_t)offsetof(JSCell, structureID) })

typedef struct Registers { GPRReg base, thisValue, property, value, result, propertyCache, profile, scratch1, scratch2, scratch3, scratch4; } Registers;
static Registers registersFor(AccessType type)
{
    const BaselineICRegisters *b = &baselineICRegisters[type];
    const PropertyInlineCacheRegisters *c = &b->cache;
    Registers r = { .base = c->baseGPR, .thisValue = c->baseGPR, .property = c->extraGPR, .value = c->valueGPR, .result = b->resultGPR, .propertyCache = c->propertyCacheGPR, .profile = c->arrayProfileGPR,
        .scratch1 = b->scratch[0], .scratch2 = b->scratch[1], .scratch3 = b->scratch[2], .scratch4 = b->scratch[3] };
    if (type == AccessType_GetByIdWithThis)
        r.thisValue = c->extraGPR, r.property = InvalidReg;
    if (type == AccessType_GetByValWithThis)
        r.thisValue = c->extraGPR, r.property = c->extra2GPR;
    return r;
}

static void transfer32(MacroAssembler *jit, Address from, Address to)
{
    bool before = MacroAssembler_beginDisallowScratch(jit);
    load32_mr(jit, from, scratchRegister);
    store32_rm(jit, scratchRegister, to);
    MacroAssembler_endScratchScope(jit, before);
}
static void storeCallSiteIndex(MacroAssembler *jit, const Registers *r)
{
    transfer32(jit, CACHE(callSiteIndex), (Address){ callFrameRegister, CallFrameSlot_argumentCountIncludingThis * 8 + 4 });
}
static EmitArg argument(GPRReg reg) { return (EmitArg){ .kind = Arg_Reg, .reg = reg }; }
static EmitArg pointerArgument(const void *p) { return (EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)p }; }

void InlineCacheCompiler_emitICStubPrologue(MacroAssembler *jit)
{
#if X64
    push_r(jit, callFrameRegister);
#else
    (void)jit;
#endif
}
void InlineCacheCompiler_emitICStubEpilogue(MacroAssembler *jit)
{
#if X64
    emitFunctionEpilogueWithEmptyFrame(jit);
#else
    (void)jit;
#endif
}
void InlineCacheCompiler_emitICStubPrepareForCall(MacroAssembler *jit)
{
#if X64
    (void)jit;
#else
    pushPair_rr(jit, callFrameRegister, linkRegister);
#endif
}
void InlineCacheCompiler_emitICStubRestoreAfterCall(MacroAssembler *jit)
{
#if X64
    (void)jit;
#else
    emitFunctionEpilogueWithEmptyFrame(jit);
#endif
}
void InlineCacheCompiler_emitDataICCheckStructure(MacroAssembler *jit, GPRReg baseGPR, GPRReg scratchGPR, JumpList *fallThrough)
{
    load32_mr(jit, STRUCTURE_ID(baseGPR), scratchGPR);
    JumpList_append(jit, fallThrough, branch32_crm(jit, NotEqual, scratchGPR, HANDLER(structureID)));
}
void InlineCacheCompiler_emitDataICCheckUid(MacroAssembler *jit, bool isSymbol, GPRReg propertyGPR, GPRReg scratchGPR, JumpList *fallThrough)
{
    JumpList_append(jit, fallThrough, branchIfNotCell(jit, propertyGPR));
    if (isSymbol) {
        JumpList_append(jit, fallThrough, branchIfNotType(jit, propertyGPR, SymbolType, SymbolType));
        loadPtr_mr(jit, (Address){ propertyGPR, offsetof(Symbol, symbolImpl) }, scratchGPR);
    } else {
        JumpList_append(jit, fallThrough, branchIfNotString(jit, propertyGPR));
        loadPtr_mr(jit, (Address){ propertyGPR, offsetof(JSString, fiber) }, scratchGPR);
        JumpList_append(jit, fallThrough, branchIfRopeStringImpl(jit, scratchGPR));
    }
    load32_mr(jit, (Address){ scratchGPR, offsetof(StringImpl, atom) }, scratchGPR);
    JumpList_append(jit, fallThrough, branch32_crm(jit, NotEqual, scratchGPR, HANDLER(uid)));
}
void InlineCacheCompiler_emitDataICJumpNextHandler(MacroAssembler *jit)
{
    loadPtr_mr(jit, HANDLER(next), handlerGPR);
    farJump_m(jit, HANDLER(jumpTarget));
}
static void emitReturn(MacroAssembler *jit)
{
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
}
static void jumpIfException(MacroAssembler *jit, VM *vm, GPRReg exceptionGPR)
{
    Jump_linkThunk(jit, emitExceptionCheck(jit, vm, exceptionGPR), JITThunks_get(vm, ThunkID_HandleException));
}

static void emitCheckConditions(MacroAssembler *jit, GPRReg scratchGPR, const ObjectPropertyCondition *checks, uint32_t count, JumpList *fallThrough)
{
    for (uint32_t i = 0; i < count; ++i) {
        move_ir(jit, I((int64_t)(uintptr_t)checks[i].object), scratchGPR);
        JumpList_append(jit, fallThrough, branch32_cmi(jit, NotEqual, STRUCTURE_ID(scratchGPR), I((int32_t)checks[i].object->cell.structureID)));
    }
}
static void emitLoadPrototypeOfStructureID(MacroAssembler *jit, GPRReg object, GPRReg structureGPR)
{
    emitNonNullDecodeZeroExtendedStructureID(jit, structureGPR, structureGPR);
    load64_mr(jit, (Address){ structureGPR, offsetof(Structure, prototype) }, structureGPR);
    Jump hasMonoProto = branchIfNotEmpty(jit, structureGPR);
    load64_mr(jit, (Address){ object, sizeof(JSObject) + knownPolyProtoOffset * 8 }, structureGPR);
    Jump_link(jit, hasMonoProto);
}
/// Behind it the last object of the chain stands in `holder`. `chainEnd` may be InvalidReg.
static void emitPolyProtoAccessChainCheck(MacroAssembler *jit, GPRReg base, GPRReg holder, GPRReg index, GPRReg structure, GPRReg chainEnd, bool checkChainEnds, JumpList *fallThrough)
{
    move_rr(jit, base, holder);
    if (checkChainEnds)
        load32_mr(jit, HANDLER(structureID), structure);
    load32_mr(jit, HANDLER(u.s2.polyProtoAccessChainLength), index);
    Jump done = branchTest32_crr(jit, Zero, index, index);
    if (!checkChainEnds)
        load32_mr(jit, HANDLER(structureID), structure);
    neg64_r(jit, index);
    if (chainEnd != InvalidReg)
        loadPtr_mr(jit, HANDLER(u.s2.polyProtoAccessChainEnd), chainEnd);
    Label loop = MacroAssembler_label(jit);
    emitLoadPrototypeOfStructureID(jit, holder, structure);
    JumpList_append(jit, fallThrough, branchIfNotCell(jit, structure));
    move_rr(jit, structure, holder);
    GPRReg end = chainEnd;
    if (chainEnd == InvalidReg)
        loadPtr_mr(jit, HANDLER(u.s2.polyProtoAccessChainEnd), end = structure);
    load32_xr(jit, (BaseIndex){ .base = end, .index = index, .scale = TimesFour }, structure);
    JumpList_append(jit, fallThrough, branch32_cmr(jit, NotEqual, STRUCTURE_ID(holder), structure));
    Jump_linkTo(jit, branchAdd64_cir(jit, NonZero, I(1), index), loop);
    Jump_link(jit, done);
    if (checkChainEnds) {
        emitNonNullDecodeZeroExtendedStructureID(jit, structure, structure);
        load64_mr(jit, (Address){ structure, offsetof(Structure, prototype) }, structure);
        Jump endsWithMonoProto = branchIfNotEmpty(jit, structure);
        load64_mr(jit, (Address){ holder, sizeof(JSObject) + knownPolyProtoOffset * 8 }, structure);
        JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, structure, I((int64_t)ValueNull)));
        Jump_link(jit, endsWithMonoProto);
    }
}

/// The place's own stack pointer: the frame pointer and the CodeBlock's stack offset. A callee that was called by a tail call may have moved it.
static void restoreStackPointer(MacroAssembler *jit, GPRReg scratchGPR)
{
    loadPtr_mr(jit, (Address){ jitDataRegister, offsetof(BaselineJITData, stackOffset) }, scratchGPR);
    add64_ir(jit, I(-16), scratchGPR);
    add64_rrr(jit, scratchGPR, callFrameRegister, stackPointerRegister);
}
static void callHandlerFunction(MacroAssembler *jit, const Registers *r, const GPRReg *arguments, uint32_t parameters, bool isSetter);
/// `scratch1` holds the GetterSetter. A missing half is a function too: the getter's gives undefined, the sloppy setter's does nothing. In the place of a missing setter a strict place calls the function of its
/// own realm that throws.
static void accessorCall(MacroAssembler *jit, const Registers *r, bool isSetter, bool isStrict)
{
    loadPtr_mr(jit, (Address){ r->scratch1, isSetter ? offsetof(GetterSetter, setter) : offsetof(GetterSetter, getter) }, r->scratch1);
    if (isStrict) {
        Jump shouldNotThrowError = branchIfNotType(jit, r->scratch1, NullSetterFunctionType, NullSetterFunctionType);
        loadPtr_mr(jit, CACHE(globalObject), r->scratch1);
        loadPtr_mr(jit, (Address){ r->scratch1, (int32_t)JSGlobalObject_offsetOfNullSetterStrictFunction }, r->scratch1);
        Jump_link(jit, shouldNotThrowError);
    }
    const GPRReg arguments[] = { r->thisValue, r->value };
    callHandlerFunction(jit, r, arguments, isSetter ? 2 : 1, isSetter);
}
static void callHandlerFunction(MacroAssembler *jit, const Registers *r, const GPRReg *arguments, uint32_t parameters, bool isSetter)
{
    storeCallSiteIndex(jit, r);
    uint32_t bytes = (((CallFrameSlot_thisArgument + parameters + 1) & ~1u) * 8) - 16;
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    sub64_ir(jit, I(bytes), stackPointerRegister);
    store32_im(jit, I(parameters), (Address){ stackPointerRegister, CallFrameSlot_argumentCountIncludingThis * 8 - 16 });
    store64_rm(jit, r->scratch1, (Address){ stackPointerRegister, CallFrameSlot_callee * 8 - 16 });
    for (uint32_t i = 0; i < parameters; ++i)
        store64_rm(jit, arguments[i], (Address){ stackPointerRegister, (int32_t)(CallFrameSlot_thisArgument + i) * 8 - 16 });
    GPRReg handler = handlerGPR;
    if ((GPRReg)handlerGPR == (GPRReg)regT0)
        swap64_rr(jit, r->scratch1, regT0), handler = r->scratch1;
    else
        move_rr(jit, r->scratch1, regT0);
    add64_irr(jit, I(offsetof(InlineCacheHandlerWithJSCall, callLinkInfo)), handler, regT2);
    CallLinkInfo_emitDataICFastPath(jit);
    if (!isSetter)
        setupResults(jit, r->result, InvalidReg);
    restoreStackPointer(jit, r->scratch1);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
}
static void proxyCall(MacroAssembler *jit, const Registers *r, HandlerShape shape, JumpList *fallThrough)
{
    JumpList_append(jit, fallThrough, branchIfNotType(jit, r->base, ProxyObjectType, ProxyObjectType));
    GPRReg key = r->property;
    if (PropertyInlineCache_hasConstantIdentifier(shape.accessType))
        loadPtr_mr(jit, HANDLER(u.proxy.name), key = r->scratch2);
    loadPtr_mr(jit, HANDLER(u.proxy.callee), r->scratch1);
    bool isStore = shape.type == AccessCase_ProxyObjectStore || shape.type == AccessCase_IndexedProxyObjectStore;
    bool isIn = shape.type == AccessCase_ProxyObjectIn || shape.type == AccessCase_IndexedProxyObjectIn;
    const GPRReg arguments[] = { r->base, key, r->thisValue, r->value };
    callHandlerFunction(jit, r, arguments, isIn ? 2 : isStore ? 4 : 3, isStore);
    emitReturn(jit);
}
void InlineCacheCompiler_emitGetterCallFromGetterSetter(MacroAssembler *jit, AccessType type)
{
    const Registers registers = registersFor(type);
    accessorCall(jit, &registers, false, false);
}
static void customAccessorCall(MacroAssembler *jit, VM *vm, const Registers *r, bool isSetter, bool isAccessor)
{
    if (!isAccessor) {
        loadPtr_mr(jit, HANDLER(u.s1.holder), r->scratch2);
        moveConditionally64_crirrr(jit, Equal, r->scratch2, I(0), r->base, r->scratch2, r->base);
    }
    storeCallSiteIndex(jit, r);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, vm);
    loadPtr_mr(jit, HANDLER(u.s1.globalObject), r->scratch1);
    load32_mr(jit, HANDLER(uid), r->scratch2);
    if (isSetter)
        setupArguments(jit, 4, (EmitArg[]){ argument(r->scratch1), argument(r->base), argument(r->value), argument(r->scratch2) });
    else
        setupArguments(jit, 3, (EmitArg[]){ argument(r->scratch1), argument(r->base), argument(r->scratch2) });
    call_m(jit, HANDLER(u.s1.customAccessor));
    if (!isSetter)
        setupResults(jit, r->result, InvalidReg);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    jumpIfException(jit, vm, InvalidReg);
}

static void emitCopyLoop(MacroAssembler *jit, GPRReg source, GPRReg to, GPRReg bytes)
{
    Jump empty = branchTest32_crr(jit, Zero, bytes, bytes);
    Label loop = MacroAssembler_label(jit);
    if (source == InvalidReg)
        store64_im(jit, I((int64_t)ValueEmpty), (Address){ to, 0 });
    else {
        move_mmr(jit, (Address){ source, -8 }, (Address){ to, 0 }, scratchRegister);
        add64_ir(jit, I(8), source);
    }
    add64_ir(jit, I(8), to);
    Jump_linkTo(jit, branchSub32_cir(jit, NonZero, I(8), bytes), loop);
    Jump_link(jit, empty);
}
static void allocatingTransition(MacroAssembler *jit, VM *vm, const Registers *r, bool reallocating, JumpList *allocationFailure)
{
    assert(r->scratch3 != InvalidReg && r->scratch4 != InvalidReg);
    load32_mr(jit, HANDLER(u.s2.newSize), r->scratch1);
    emitAllocateVariableSized(jit, Heap_allocatorTable(vm, (CellAttributes){ .needsDestruction = false, .cellKind = HeapCell_Auxiliary }), r->scratch1, r->scratch2, r->scratch4, r->scratch3, allocationFailure);
    if (reallocating) {
        load32_mr(jit, HANDLER(u.s2.oldSize), r->scratch3);
        sub32_rrr(jit, r->scratch1, r->scratch3, r->scratch1);
    }
    emitCopyLoop(jit, InvalidReg, r->scratch2, r->scratch1);
    if (reallocating) {
        loadPtr_mr(jit, (Address){ r->base, offsetof(JSObject, butterfly) }, r->scratch1);
        sub64_rrr(jit, r->scratch1, r->scratch3, r->scratch1);
        emitCopyLoop(jit, r->scratch1, r->scratch2, r->scratch3);
    }
    add64_ir(jit, I(8), r->scratch2);
    nukeStructureAndStoreButterfly(jit, vm, r->scratch2, r->base);
    transfer32(jit, HANDLER(u.s2.newStructureID), STRUCTURE_ID(r->base));
    load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch1);
    store64_rx(jit, r->value, (BaseIndex){ .base = r->scratch2, .index = r->scratch1, .scale = TimesEight });
}
static void callReallocate(MacroAssembler *jit, VM *vm, const Registers *r)
{
    storeCallSiteIndex(jit, r);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    setupArguments(jit, 4, (EmitArg[]){ pointerArgument(vm), argument(r->base), argument(handlerGPR), argument(r->value) });
    prepareCallOperation(jit, vm);
    MacroAssembler_callOperation(jit, operationReallocateButterflyAndTransition);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    emitReturn(jit);
}
/// By name in a register: everything is asked, nobody goes on to the next handler any more, so the registers of the name and of the profile are free.
static void emitTransition(MacroAssembler *jit, VM *vm, const Registers *places, HandlerTransition kind)
{
    Registers registers = *places, *r = &registers;
    if (r->property != InvalidReg)
        r->scratch3 = r->property, r->scratch4 = r->profile;
    JumpList allocationFailure = { 0 };
    switch (kind) {
    case HandlerTransition_NonAllocating:
        load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch1);
        storePropertyWithEncodedOffset(jit, r->value, r->base, r->scratch1, r->scratch2);
        storeFence(jit);
        transfer32(jit, HANDLER(u.s2.newStructureID), STRUCTURE_ID(r->base));
        emitReturn(jit);
        return;
    case HandlerTransition_ReallocatingOutOfLine:
        callReallocate(jit, vm, r);
        return;
    case HandlerTransition_NewlyAllocating:
    case HandlerTransition_Reallocating:
        allocatingTransition(jit, vm, r, kind == HandlerTransition_Reallocating, &allocationFailure);
        emitReturn(jit);
        JumpList_link(jit, &allocationFailure);
        callReallocate(jit, vm, r);
        return;
    }
}

static bool isStrictPut(AccessType t)
{
    return t == AccessType_PutByIdStrict || t == AccessType_PutByIdDirectStrict || t == AccessType_PutByValStrict || t == AccessType_PutByValDirectStrict || t == AccessType_DefinePrivateNameById
        || t == AccessType_SetPrivateNameById || t == AccessType_DefinePrivateNameByVal || t == AccessType_SetPrivateNameByVal;
}
static bool isPut(AccessCaseType t)
{
    return t == AccessCase_Setter || t == AccessCase_CustomAccessorSetter || t == AccessCase_CustomValueSetter || t == AccessCase_Replace || t == AccessCase_Transition;
}
/// The property has to hold the getter that this code stands for.
static void intrinsicGetter(MacroAssembler *jit, VM *vm, const Registers *r, const HandlerShape *s, JumpList *fallThrough)
{
    const AccessCase *a = s->intrinsicGetter;
    if (!s->usesPolyProto) {
        loadPtr_mr(jit, HANDLER(u.s1.holder), r->scratch2);
        moveConditionally64_crirrr(jit, Equal, r->scratch2, I(0), r->base, r->scratch2, r->scratch1);
    }
    load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch2);
    loadPropertyWithEncodedOffset(jit, r->scratch1, r->scratch2, r->scratch1);
    loadPtr_mr(jit, (Address){ r->scratch1, offsetof(GetterSetter, getter) }, r->scratch1);
    JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, r->scratch1, I((int64_t)(uintptr_t)a->intrinsicFunction)));
    if (!IntrinsicGetter_isBufferOfView(a)) {
        IntrinsicGetter_emitValue(jit, a, r->base, r->result, r->scratch1, r->scratch2, fpTempRegister, fallThrough);
        emitReturn(jit);
        return;
    }
    JumpList slow = loadTypedArrayBufferWrapper(jit, r->base, r->scratch1);
    move_rr(jit, r->scratch1, r->result);
    emitReturn(jit);
    JumpList_link(jit, &slow);
    storeCallSiteIndex(jit, r);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, vm);
    setupArguments(jit, 2, (EmitArg[]){ pointerArgument(a->structure->realm), argument(r->base) });
    MacroAssembler_callOperation(jit, operationGetTypedArrayBuffer);
    setupResults(jit, r->result, InvalidReg);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    jumpIfException(jit, vm, InvalidReg);
    emitReturn(jit);
}
/// Everything is asked. With poly proto the holder stands in scratch1.
static void emitAccess(MacroAssembler *jit, VM *vm, const Registers *r, const HandlerShape *s, JumpList *fallThrough)
{
    switch ((int)s->type) {
    case AccessCase_Load:
        load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch2);
        if (s->usesPolyProto)
            loadPropertyWithEncodedOffset(jit, r->scratch1, r->scratch2, r->result);
        else if (s->ownProperty)
            loadPropertyWithEncodedOffset(jit, r->base, r->scratch2, r->result);
        else {
            loadPtr_mr(jit, HANDLER(u.s1.holder), r->result);
            loadPropertyWithEncodedOffset(jit, r->result, r->scratch2, r->result);
        }
        emitReturn(jit);
        return;
    case AccessCase_Miss:
        move_ir(jit, I((int64_t)ValueUndefined), r->result);
        emitReturn(jit);
        return;
    case AccessCase_Getter:
    case AccessCase_Setter:
        if (!s->usesPolyProto) {
            loadPtr_mr(jit, HANDLER(u.s1.holder), r->scratch2);
            moveConditionally64_crirrr(jit, Equal, r->scratch2, I(0), r->base, r->scratch2, r->scratch1);
        }
        load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch2);
        loadPropertyWithEncodedOffset(jit, r->scratch1, r->scratch2, r->scratch1);
        accessorCall(jit, r, s->type == AccessCase_Setter, s->type == AccessCase_Setter && isStrictPut(s->accessType));
        emitReturn(jit);
        return;
    case AccessCase_IntrinsicGetter:
        intrinsicGetter(jit, vm, r, s, fallThrough);
        return;
    case AccessCase_CustomAccessorGetter:
    case AccessCase_CustomValueGetter:
        customAccessorCall(jit, vm, r, false, s->type == AccessCase_CustomAccessorGetter);
        emitReturn(jit);
        return;
    case AccessCase_CustomAccessorSetter:
    case AccessCase_CustomValueSetter:
        customAccessorCall(jit, vm, r, true, s->type == AccessCase_CustomAccessorSetter);
        emitReturn(jit);
        return;
    case AccessCase_Replace:
        load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch1);
        storePropertyWithEncodedOffset(jit, r->value, r->base, r->scratch1, r->scratch2);
        emitReturn(jit);
        return;
    case AccessCase_Transition:
        emitTransition(jit, vm, r, s->transition);
        return;
    case AccessCase_InHit:
    case AccessCase_InMiss:
        move_ir(jit, I((int64_t)(s->type == AccessCase_InHit ? ValueTrue : ValueFalse)), r->result);
        emitReturn(jit);
        return;
    case AccessCase_Delete:
        load32SignedExtendTo64_mr(jit, HANDLER(encodedOffset), r->scratch1);
        assert(r->scratch3 != InvalidReg);
        move_ir(jit, I((int64_t)ValueEmpty), r->scratch3);
        storePropertyWithEncodedOffset(jit, r->scratch3, r->base, r->scratch1, r->scratch2);
        storeFence(jit);
        transfer32(jit, HANDLER(u.s2.newStructureID), STRUCTURE_ID(r->base));
        move_ir(jit, I(1), r->result);
        emitReturn(jit);
        return;
    case AccessCase_DeleteMiss:
    case AccessCase_DeleteNonConfigurable:
        move_ir(jit, I(s->type == AccessCase_DeleteMiss), r->result);
        emitReturn(jit);
        return;
    case AccessCase_InstanceOfHit:
    case AccessCase_InstanceOfMiss:
        JumpList_append(jit, fallThrough, branch64_crm(jit, NotEqual, r->property, HANDLER(u.s1.holder)));
        move_ir(jit, I((int64_t)(s->type == AccessCase_InstanceOfHit ? ValueTrue : ValueFalse)), r->result);
        emitReturn(jit);
        return;
    case AccessCase_CheckPrivateBrand:
        emitReturn(jit);
        return;
    case AccessCase_SetPrivateBrand:
        transfer32(jit, HANDLER(u.s2.newStructureID), STRUCTURE_ID(r->base));
        emitReturn(jit);
        return;
    }
    fprintf(stderr, "InlineCacheHandlers: no handler for case %d\n", s->type);
    abort();
}
static ExecutableMemoryHandle *finish(Arena *arena, MacroAssembler *jit, VM *vm, JITCompilationEffort effort, const char *name)
{
    LinkBuffer *l = LinkBuffer_new(jit, vm, Profile_InlineCache, effort);
    ExecutableMemoryHandle *code = l ? LinkBuffer_finalizeCode(l, name) : NULL;
    Arena_end(arena);
    return code;
}
/// x64 has two scratch registers at a put by a register and a chain needs three, so one that the callee saves is lent. arm64 has enough.
static void pushSpare(MacroAssembler *jit)
{
#if X64
    push_r(jit, regCS0);
#else
    (void)jit, abort();
#endif
}
static void popSpare(MacroAssembler *jit)
{
#if X64
    pop_r(jit, regCS0);
#else
    (void)jit, abort();
#endif
}
static void emitCheckKey(MacroAssembler *jit, HandlerKey key, const Registers *r, JumpList *fallThrough)
{
    switch (key) {
    case HandlerKey_Constant: return;
    case HandlerKey_String:
    case HandlerKey_Symbol: InlineCacheCompiler_emitDataICCheckUid(jit, key == HandlerKey_Symbol, r->property, r->scratch1, fallThrough); return;
    case HandlerKey_Undefined: JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, r->property, I((int64_t)ValueUndefined))); return;
    case HandlerKey_Null: JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, r->property, I((int64_t)ValueNull))); return;
    case HandlerKey_True: JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, r->property, I((int64_t)ValueTrue))); return;
    case HandlerKey_False: JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, r->property, I((int64_t)ValueFalse))); return;
    }
}
ExecutableMemoryHandle *InlineCacheHandlers_generate(VM *vm, HandlerShape s, const ObjectPropertyCondition *checks, uint32_t checkCount, JITCompilationEffort effort)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Registers registers = registersFor(s.accessType), *r = &registers;
    JumpList fallThrough = { 0 }, polyFallThrough = { 0 };
    InlineCacheCompiler_emitICStubPrologue(jit);
    if (isProxyAccess(s.type)) {
        proxyCall(jit, r, s, &fallThrough);
        JumpList_link(jit, &fallThrough);
        InlineCacheCompiler_emitDataICJumpNextHandler(jit);
        return finish(&arena, jit, vm, effort, "proxy handler");
    }
    InlineCacheCompiler_emitDataICCheckStructure(jit, r->base, r->scratch1, &fallThrough);
    emitCheckKey(jit, s.key, r, &fallThrough);
    emitCheckConditions(jit, r->scratch1, checks, checkCount, &fallThrough);
    if (s.usesPolyProto) {
        bool checkChainEnds = s.type == AccessCase_Miss || s.type == AccessCase_InMiss || s.type == AccessCase_Transition;
        if (r->scratch3 != InvalidReg)
            emitPolyProtoAccessChainCheck(jit, r->base, r->scratch1, r->scratch2, r->scratch3, r->scratch4, checkChainEnds, &fallThrough);
        else {
            pushSpare(jit);
            emitPolyProtoAccessChainCheck(jit, r->base, r->scratch1, r->scratch2, regCS0, InvalidReg, checkChainEnds, &polyFallThrough);
            popSpare(jit);
        }
    }
    emitAccess(jit, vm, r, &s, &fallThrough);
    if (polyFallThrough.size) {
        JumpList_link(jit, &polyFallThrough);
        popSpare(jit);
    }
    JumpList_link(jit, &fallThrough);
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
    return finish(&arena, jit, vm, effort, isPut(s.type) ? "put handler" : "get, in, delete or instanceof handler");
}

#define SHAPE(...) InlineCacheHandlers_generate(NULL, (HandlerShape){ __VA_ARGS__ }, NULL, 0, JITCompilationMustSucceed)
#define SHAPE_OF(vm, ...) InlineCacheHandlers_generate(vm, (HandlerShape){ __VA_ARGS__ }, NULL, 0, JITCompilationMustSucceed)
#define SHARED(name, ...) ExecutableMemoryHandle *name(void) { return SHAPE(__VA_ARGS__); }
#define RUNTIME(name, ...) ExecutableMemoryHandle *name(VM *vm) { return SHAPE_OF(vm, __VA_ARGS__); }
#define GET(prefix, access, k) \
    SHARED(prefix##LoadOwnPropertyHandler, .type = AccessCase_Load, .accessType = access, .key = k, .ownProperty = true) \
    SHARED(prefix##LoadPrototypePropertyHandler, .type = AccessCase_Load, .accessType = access, .key = k) SHARED(prefix##MissHandler, .type = AccessCase_Miss, .accessType = access, .key = k) \
    SHARED(prefix##GetterHandler, .type = AccessCase_Getter, .accessType = access, .key = k)
#define GET_POLY(prefix, access, k) \
    SHARED(prefix##LoadPolyProtoHandler, .type = AccessCase_Load, .accessType = access, .key = k, .usesPolyProto = true) \
    SHARED(prefix##MissPolyProtoHandler, .type = AccessCase_Miss, .accessType = access, .key = k, .usesPolyProto = true) \
    SHARED(prefix##GetterPolyProtoHandler, .type = AccessCase_Getter, .accessType = access, .key = k, .usesPolyProto = true)
#define GET_CUSTOM(prefix, access, k) \
    RUNTIME(prefix##CustomAccessorHandler, .type = AccessCase_CustomAccessorGetter, .accessType = access, .key = k) RUNTIME(prefix##CustomValueHandler, .type = AccessCase_CustomValueGetter, .accessType = access, .key = k)
GET(getById, AccessType_GetById, HandlerKey_Constant) GET_POLY(getById, AccessType_GetById, HandlerKey_Constant) GET_CUSTOM(getById, AccessType_GetById, HandlerKey_Constant)
GET(getByIdWithThis, AccessType_GetByIdWithThis, HandlerKey_Constant) GET_POLY(getByIdWithThis, AccessType_GetByIdWithThis, HandlerKey_Constant)
GET(getByValWithString, AccessType_GetByVal, HandlerKey_String) GET_POLY(getByValWithString, AccessType_GetByVal, HandlerKey_String) GET_CUSTOM(getByValWithString, AccessType_GetByVal, HandlerKey_String)
GET(getByValWithSymbol, AccessType_GetByVal, HandlerKey_Symbol) GET_POLY(getByValWithSymbol, AccessType_GetByVal, HandlerKey_Symbol) GET_CUSTOM(getByValWithSymbol, AccessType_GetByVal, HandlerKey_Symbol)
GET(getByValWithThisWithString, AccessType_GetByValWithThis, HandlerKey_String) GET(getByValWithThisWithSymbol, AccessType_GetByValWithThis, HandlerKey_Symbol)

#define PUT(prefix, strict, sloppy, k) \
    SHARED(prefix##ReplaceHandler, .type = AccessCase_Replace, .accessType = strict, .key = k) SHARED(prefix##StrictSetterHandler, .type = AccessCase_Setter, .accessType = strict, .key = k) \
    SHARED(prefix##SloppySetterHandler, .type = AccessCase_Setter, .accessType = sloppy, .key = k) \
    RUNTIME(prefix##CustomAccessorHandler, .type = AccessCase_CustomAccessorSetter, .accessType = strict, .key = k) RUNTIME(prefix##CustomValueHandler, .type = AccessCase_CustomValueSetter, .accessType = strict, .key = k)
#define TRANSITION(prefix, suffix, access, k, poly) \
    SHARED(prefix##TransitionNonAllocating##suffix, .type = AccessCase_Transition, .accessType = access, .key = k, .usesPolyProto = poly) \
    RUNTIME(prefix##TransitionNewlyAllocating##suffix, .type = AccessCase_Transition, .accessType = access, .key = k, .usesPolyProto = poly, .transition = HandlerTransition_NewlyAllocating) \
    RUNTIME(prefix##TransitionReallocating##suffix, .type = AccessCase_Transition, .accessType = access, .key = k, .usesPolyProto = poly, .transition = HandlerTransition_Reallocating) \
    RUNTIME(prefix##TransitionReallocatingOutOfLine##suffix, .type = AccessCase_Transition, .accessType = access, .key = k, .usesPolyProto = poly, .transition = HandlerTransition_ReallocatingOutOfLine)
PUT(putById, AccessType_PutByIdStrict, AccessType_PutByIdSloppy, HandlerKey_Constant)
PUT(putByValWithString, AccessType_PutByValStrict, AccessType_PutByValSloppy, HandlerKey_String) PUT(putByValWithSymbol, AccessType_PutByValStrict, AccessType_PutByValSloppy, HandlerKey_Symbol)
SHARED(putByIdStrictSetterPolyProtoHandler, .type = AccessCase_Setter, .accessType = AccessType_PutByIdStrict, .usesPolyProto = true)
SHARED(putByIdSloppySetterPolyProtoHandler, .type = AccessCase_Setter, .accessType = AccessType_PutByIdSloppy, .usesPolyProto = true)
TRANSITION(putById, Handler, AccessType_PutByIdStrict, HandlerKey_Constant, false) TRANSITION(putById, PolyProtoHandler, AccessType_PutByIdStrict, HandlerKey_Constant, true)

#define IN(prefix, access, k) \
    SHARED(prefix##HitHandler, .type = AccessCase_InHit, .accessType = access, .key = k) SHARED(prefix##MissHandler, .type = AccessCase_InMiss, .accessType = access, .key = k) \
    SHARED(prefix##HitPolyProtoHandler, .type = AccessCase_InHit, .accessType = access, .key = k, .usesPolyProto = true) \
    SHARED(prefix##MissPolyProtoHandler, .type = AccessCase_InMiss, .accessType = access, .key = k, .usesPolyProto = true)
IN(inById, AccessType_InById, HandlerKey_Constant) IN(inByValWithString, AccessType_InByVal, HandlerKey_String) IN(inByValWithSymbol, AccessType_InByVal, HandlerKey_Symbol)
#define DELETE(prefix, access, k) \
    SHARED(prefix##DeleteHandler, .type = AccessCase_Delete, .accessType = access, .key = k) \
    SHARED(prefix##DeleteNonConfigurableHandler, .type = AccessCase_DeleteNonConfigurable, .accessType = access, .key = k) SHARED(prefix##DeleteMissHandler, .type = AccessCase_DeleteMiss, .accessType = access, .key = k)
DELETE(deleteById, AccessType_DeleteByIdStrict, HandlerKey_Constant)
DELETE(deleteByValWithString, AccessType_DeleteByValStrict, HandlerKey_String) DELETE(deleteByValWithSymbol, AccessType_DeleteByValStrict, HandlerKey_Symbol)
SHARED(instanceOfHitHandler, .type = AccessCase_InstanceOfHit, .accessType = AccessType_InstanceOf) SHARED(instanceOfMissHandler, .type = AccessCase_InstanceOfMiss, .accessType = AccessType_InstanceOf)
SHARED(checkPrivateBrandHandler, .type = AccessCase_CheckPrivateBrand, .accessType = AccessType_CheckPrivateBrand, .key = HandlerKey_Symbol)
SHARED(setPrivateBrandHandler, .type = AccessCase_SetPrivateBrand, .accessType = AccessType_SetPrivateBrand, .key = HandlerKey_Symbol)
TRANSITION(putByValWithString, Handler, AccessType_PutByValStrict, HandlerKey_String, false) TRANSITION(putByValWithString, PolyProtoHandler, AccessType_PutByValStrict, HandlerKey_String, true)
TRANSITION(putByValWithSymbol, Handler, AccessType_PutByValStrict, HandlerKey_Symbol, false) TRANSITION(putByValWithSymbol, PolyProtoHandler, AccessType_PutByValStrict, HandlerKey_Symbol, true)

#define FIXED_KEY(name) \
    SHARED(getByValWith##name##KeyLoadOwnPropertyHandler, .type = AccessCase_Load, .accessType = AccessType_GetByVal, .key = HandlerKey_##name, .ownProperty = true) \
    SHARED(getByValWith##name##KeyLoadPrototypePropertyHandler, .type = AccessCase_Load, .accessType = AccessType_GetByVal, .key = HandlerKey_##name) \
    SHARED(getByValWith##name##KeyMissHandler, .type = AccessCase_Miss, .accessType = AccessType_GetByVal, .key = HandlerKey_##name) \
    SHARED(putByValWith##name##KeyReplaceHandler, .type = AccessCase_Replace, .accessType = AccessType_PutByValStrict, .key = HandlerKey_##name) \
    TRANSITION(putByValWith##name##Key, Handler, AccessType_PutByValStrict, HandlerKey_##name, false)
FIXED_KEY(Undefined) FIXED_KEY(Null) FIXED_KEY(True) FIXED_KEY(False)

/// `length` and `lastIndex`: the type of the cell is the question, not its structure. A length that is no Int32 is not worth another look, so the place's countdown goes up again.
static ExecutableMemoryHandle *lengthHandler(AccessCaseType type, AccessType accessType)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Registers registers = registersFor(accessType), *r = &registers;
    JumpList fallThrough = { 0 }, failAndIgnore = { 0 };
    InlineCacheCompiler_emitICStubPrologue(jit);
    if (r->property != InvalidReg)
        InlineCacheCompiler_emitDataICCheckUid(jit, false, r->property, r->scratch1, &fallThrough);
    switch ((int)type) {
    case AccessCase_ArrayLength:
        load8_mr(jit, (Address){ r->base, offsetof(JSCell, indexingTypeAndMisc) }, r->scratch1);
        JumpList_append(jit, &fallThrough, branchTest32_cri(jit, Zero, r->scratch1, I(IsArray)));
        JumpList_append(jit, &fallThrough, branchTest32_cri(jit, Zero, r->scratch1, I(IndexingShapeMask)));
        loadPtr_mr(jit, (Address){ r->base, offsetof(JSObject, butterfly) }, r->scratch1);
        load32_mr(jit, (Address){ r->scratch1, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) }, r->scratch1);
        JumpList_append(jit, &failAndIgnore, branch32_cri(jit, LessThan, r->scratch1, I(0)));
        boxInt32(jit, r->scratch1, r->result);
        break;
    case AccessCase_StringLength: {
        JumpList_append(jit, &fallThrough, branchIfNotString(jit, r->base));
        loadPtr_mr(jit, (Address){ r->base, offsetof(JSString, fiber) }, r->scratch1);
        Jump isRope = branchIfRopeStringImpl(jit, r->scratch1);
        load32_mr(jit, (Address){ r->scratch1, offsetof(StringImpl, length) }, r->result);
        Jump done = MacroAssembler_jump(jit);
        Jump_link(jit, isRope);
        load32_mr(jit, (Address){ r->base, offsetof(JSRopeString, length) }, r->result);
        Jump_link(jit, done);
        boxInt32(jit, r->result, r->result);
        break;
    }
    case AccessCase_DirectArgumentsLength:
        JumpList_append(jit, &fallThrough, branchIfNotType(jit, r->base, DirectArgumentsType, DirectArgumentsType));
        JumpList_append(jit, &fallThrough, branchTest64_cmi(jit, NonZero, (Address){ r->base, offsetof(DirectArguments, mappedArguments) }, I(-1)));
        load32_mr(jit, (Address){ r->base, offsetof(DirectArguments, length) }, r->result);
        boxInt32(jit, r->result, r->result);
        break;
    case AccessCase_ScopedArgumentsLength:
        JumpList_append(jit, &fallThrough, branchIfNotType(jit, r->base, ScopedArgumentsType, ScopedArgumentsType));
        JumpList_append(jit, &fallThrough, branchTest8_cmi(jit, NonZero, (Address){ r->base, offsetof(ScopedArguments, overrodeThings) }, I(-1)));
        load32_mr(jit, (Address){ r->base, offsetof(ScopedArguments, totalLength) }, r->result);
        boxInt32(jit, r->result, r->result);
        break;
    case AccessCase_RegExpLastIndexLoad:
        JumpList_append(jit, &fallThrough, branchIfNotType(jit, r->base, RegExpObjectType, RegExpObjectType));
        load64_mr(jit, (Address){ r->base, offsetof(RegExpObject, lastIndex) }, r->result);
        break;
    case AccessCase_RegExpLastIndexStore:
        JumpList_append(jit, &fallThrough, branchIfNotType(jit, r->base, RegExpObjectType, RegExpObjectType));
        JumpList_append(jit, &fallThrough, branchTest64_cmi(jit, NonZero, (Address){ r->base, offsetof(RegExpObject, regExpAndFlags) }, I(RegExpObject_lastIndexIsNotWritableFlag)));
        store64_rm(jit, r->value, (Address){ r->base, offsetof(RegExpObject, lastIndex) });
        break;
    }
    emitReturn(jit);
    if (failAndIgnore.size) {
        JumpList_link(jit, &failAndIgnore);
        add8_im(jit, I(1), CACHE(countdown));
    }
    JumpList_link(jit, &fallThrough);
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
    return finish(&arena, jit, NULL, JITCompilationMustSucceed, "length handler");
}
#define LENGTH(name, type, access) ExecutableMemoryHandle *name(void) { return lengthHandler(type, access); }
#define LENGTHS(prefix, access) \
    LENGTH(prefix##ArrayLengthHandler, AccessCase_ArrayLength, access) LENGTH(prefix##StringLengthHandler, AccessCase_StringLength, access)
#define ARGUMENTS_LENGTHS(prefix, access) \
    LENGTH(prefix##DirectArgumentsLengthHandler, AccessCase_DirectArgumentsLength, access) LENGTH(prefix##ScopedArgumentsLengthHandler, AccessCase_ScopedArgumentsLength, access) \
    LENGTH(prefix##RegExpLastIndexLoadHandler, AccessCase_RegExpLastIndexLoad, access)
LENGTHS(getById, AccessType_GetById) LENGTHS(getByIdWithThis, AccessType_GetByIdWithThis) LENGTHS(getByVal, AccessType_GetByVal) LENGTHS(getByValWithThis, AccessType_GetByValWithThis)
ARGUMENTS_LENGTHS(getById, AccessType_GetById) ARGUMENTS_LENGTHS(getByVal, AccessType_GetByVal) ARGUMENTS_LENGTHS(getByValWithThis, AccessType_GetByValWithThis)
LENGTH(putByIdRegExpLastIndexStoreHandler, AccessCase_RegExpLastIndexStore, AccessType_PutByIdStrict)

/// The last link: the slow operation of the place, whose arguments stand where they are wanted, then the exception.
static ExecutableMemoryHandle *slowPathCode(VM *vm, AccessType type, GPRReg exceptionGPR)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Registers registers = registersFor(type), *r = &registers;
    InlineCacheCompiler_emitICStubPrologue(jit);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, vm);
    call_m(jit, (Address){ r->propertyCache, offsetof(HandlerPropertyInlineCache, slowOperation) });
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    jumpIfException(jit, vm, exceptionGPR);
    emitReturn(jit);
    return finish(&arena, jit, vm, JITCompilationMustSucceed, "slow handler");
}
#define SLOW(name, type, exception) static ExecutableMemoryHandle *name(VM *vm) { return slowPathCode(vm, type, exception); }
SLOW(getByIdSlowPathCodeGenerator, AccessType_GetById, returnValueGPR2) SLOW(getByIdWithThisSlowPathCodeGenerator, AccessType_GetByIdWithThis, returnValueGPR2)
SLOW(getByValSlowPathCodeGenerator, AccessType_GetByVal, returnValueGPR2) SLOW(getByValWithThisSlowPathCodeGenerator, AccessType_GetByValWithThis, returnValueGPR2)
SLOW(getPrivateNameSlowPathCodeGenerator, AccessType_GetPrivateName, returnValueGPR2) SLOW(setPrivateBrandSlowPathCodeGenerator, AccessType_CheckPrivateBrand, returnValueGPR)
SLOW(putByIdSlowPathCodeGenerator, AccessType_PutByIdStrict, returnValueGPR) SLOW(putByValSlowPathCodeGenerator, AccessType_PutByValStrict, returnValueGPR)
SLOW(instanceOfSlowPathCodeGenerator, AccessType_InstanceOf, returnValueGPR2) SLOW(delByIdSlowPathCodeGenerator, AccessType_DeleteByIdStrict, returnValueGPR2)
SLOW(delByValSlowPathCodeGenerator, AccessType_DeleteByValStrict, returnValueGPR2)
ThunkGenerator *InlineCacheCompiler_slowPathGenerator(AccessType type)
{
    switch (type) {
    case AccessType_GetById: case AccessType_GetByIdDirect: case AccessType_InById: case AccessType_GetPrivateNameById: return getByIdSlowPathCodeGenerator;
    case AccessType_GetByIdWithThis: return getByIdWithThisSlowPathCodeGenerator;
    case AccessType_GetByVal: case AccessType_InByVal: return getByValSlowPathCodeGenerator;
    case AccessType_GetByValWithThis: return getByValWithThisSlowPathCodeGenerator;
    case AccessType_GetPrivateName: case AccessType_HasPrivateBrand: case AccessType_HasPrivateName: return getPrivateNameSlowPathCodeGenerator;
    case AccessType_CheckPrivateBrand: case AccessType_SetPrivateBrand: return setPrivateBrandSlowPathCodeGenerator;
    case AccessType_PutByIdStrict: case AccessType_PutByIdSloppy: case AccessType_PutByIdDirectStrict: case AccessType_PutByIdDirectSloppy: case AccessType_DefinePrivateNameById:
    case AccessType_SetPrivateNameById: return putByIdSlowPathCodeGenerator;
    case AccessType_PutByValStrict: case AccessType_PutByValSloppy: case AccessType_PutByValDirectStrict: case AccessType_PutByValDirectSloppy: case AccessType_DefinePrivateNameByVal:
    case AccessType_SetPrivateNameByVal: return putByValSlowPathCodeGenerator;
    case AccessType_InstanceOf: return instanceOfSlowPathCodeGenerator;
    case AccessType_DeleteByIdStrict: case AccessType_DeleteByIdSloppy: return delByIdSlowPathCodeGenerator;
    case AccessType_DeleteByValStrict: case AccessType_DeleteByValSloppy: return delByValSlowPathCodeGenerator;
    case numberOfAccessTypes: break;
    }
    abort();
}
