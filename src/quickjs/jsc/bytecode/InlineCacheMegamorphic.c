/// The handlers of places that see too many structures: they ask the table of the runtime (MegamorphicCache.h) and not a structure of their own. By a constant name and by a name that stands in a
/// register; and `instanceof`, which walks the chain. After bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
///
/// Such a handler is the first of its list, behind it comes the slow way. The barrier for a stored value is the caller's. A place by value has fewer free registers than the lookup wants on x64:
/// ScratchRegisterAllocator lends what is missing, and each way out gives it back.
#include "InlineCacheHandlers.h"
#include "ScratchRegisterAllocator.h"
#include "operations.h"
#include <assert.h>

#define I(n) TrustedImm(n)
#define HANDLER(field) ((Address){ handlerGPR, (int32_t)offsetof(InlineCacheHandler, field) })
#define CACHE(field) ((Address){ p->propertyCache, (int32_t)offsetof(PropertyInlineCache, field) })

/// A place with the registers of its own and the four that the lookup needs.
typedef struct Place {
    GPRReg base, property, value, result, propertyCache, uid, scratch1, scratch2, scratch3;
    ScratchRegisterAllocator allocator;
    PreservedState preserved;
} Place;
static void lockAll(ScratchRegisterAllocator *a, const BaselineICRegisters *b)
{
    const PropertyInlineCacheRegisters *c = &b->cache;
    const GPRReg own[] = { c->baseGPR, c->valueGPR, c->extraGPR, c->extra2GPR, c->propertyCacheGPR, c->arrayProfileGPR, b->resultGPR, handlerGPR };
    for (size_t i = 0; i < sizeof own / sizeof *own; ++i)
        ScratchRegisterAllocator_lock(a, own[i]);
}
static Place begin(MacroAssembler *jit, AccessType access, ExtraStackSpace space)
{
    const BaselineICRegisters *b = &baselineICRegisters[access];
    Place place = { .base = b->cache.baseGPR, .property = access == AccessType_GetByValWithThis ? b->cache.extra2GPR : b->cache.extraGPR, .value = b->cache.valueGPR, .result = b->resultGPR,
        .propertyCache = b->cache.propertyCacheGPR, .allocator = { .usedRegisters = RegisterSet_stubUnavailableRegisters() } }, *p = &place;
    InlineCacheCompiler_emitICStubPrologue(jit);
    lockAll(&p->allocator, b);
    p->scratch1 = ScratchRegisterAllocator_allocateScratchGPR(&p->allocator);
    p->scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&p->allocator);
    p->scratch3 = ScratchRegisterAllocator_allocateScratchGPR(&p->allocator);
    p->uid = ScratchRegisterAllocator_allocateScratchGPR(&p->allocator);
    p->preserved = ScratchRegisterAllocator_preserveReusedRegistersByPushing(&p->allocator, jit, space);
    return place;
}
static void giveBack(MacroAssembler *jit, const Place *p) { ScratchRegisterAllocator_restoreReusedRegistersByPopping(&p->allocator, jit, p->preserved); }
static void succeed(MacroAssembler *jit, const Place *p)
{
    giveBack(jit, p);
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
}
static void goOn(MacroAssembler *jit, const Place *p, JumpList *slowCases)
{
    JumpList_link(jit, slowCases);
    giveBack(jit, p);
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
}
static ExecutableMemoryHandle *finish(Arena *arena, MacroAssembler *jit, VM *vm, const char *name)
{
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_InlineCache, JITCompilationMustSucceed), name);
    Arena_end(arena);
    return code;
}

static void appendAll(MacroAssembler *jit, JumpList *list, const JumpList *more)
{
    for (uint32_t i = 0; i < more->size; ++i)
        JumpList_append(jit, list, more->data[i]);
}
/// AssemblyHelpers::loadCacheableIdentifierImpl for a key of which nothing is known: a symbol, or a text that is a name already. A rope never is.
static void loadCacheableIdentifier(MacroAssembler *jit, GPRReg propertyGPR, GPRReg destGPR, JumpList *slowCases)
{
    JumpList_append(jit, slowCases, branchIfNotCell(jit, propertyGPR));
    Jump isString = branchIfType(jit, propertyGPR, StringType, StringType);
    JumpList_append(jit, slowCases, branchIfNotType(jit, propertyGPR, SymbolType, SymbolType));
    loadPtr_mr(jit, (Address){ propertyGPR, offsetof(Symbol, symbolImpl) }, destGPR);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, isString);
    loadPtr_mr(jit, (Address){ propertyGPR, offsetof(JSString, fiber) }, destGPR);
    JumpList notAtom = branchIfNotAtomStringImpl(jit, propertyGPR, destGPR, true);
    appendAll(jit, slowCases, &notAtom);
    Jump_link(jit, done);
    load32_mr(jit, (Address){ destGPR, offsetof(StringImpl, atom) }, destGPR);
}
static void loadName(MacroAssembler *jit, const Place *p, bool isConstant, JumpList *slowCases)
{
    if (isConstant)
        load32_mr(jit, HANDLER(uid), p->uid);
    else
        loadCacheableIdentifier(jit, p->property, p->uid, slowCases);
}
/// A text asks with the structure of String.prototype of the place's realm.
static ExecutableMemoryHandle *loadHandler(VM *vm, AccessType access, bool isConstant, bool isPrivate)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Place place = begin(jit, access, NoExtraSpace), *p = &place;
    JumpList slowCases = { 0 }, notThere;
    loadName(jit, p, isConstant, &slowCases);
    if (isPrivate)
        notThere = loadMegamorphicPrivateProperty(jit, vm, p->base, p->uid, 0, p->result, p->scratch1, p->scratch2, p->scratch3);
    else {
        move_rr(jit, p->base, p->scratch1);
        Jump notString = branchIfNotString(jit, p->base);
        loadPtr_mr(jit, CACHE(globalObject), p->scratch1);
        loadPtr_mr(jit, (Address){ p->scratch1, (int32_t)JSGlobalObject_offsetOfStringPrototype }, p->scratch1);
        Jump_link(jit, notString);
        notThere = loadMegamorphicProperty(jit, vm, p->base, p->scratch1, p->uid, 0, p->result, p->scratch1, p->scratch2, p->scratch3);
    }
    appendAll(jit, &slowCases, &notThere);
    succeed(jit, p);
    goOn(jit, p, &slowCases);
    return finish(&arena, jit, vm, "megamorphic load handler");
}
static ExecutableMemoryHandle *inHandler(VM *vm, AccessType access, bool isConstant)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Place place = begin(jit, access, NoExtraSpace), *p = &place;
    JumpList slowCases = { 0 };
    loadName(jit, p, isConstant, &slowCases);
    JumpList notThere = hasMegamorphicProperty(jit, vm, p->base, p->uid, 0, p->result, p->scratch1, p->scratch2, p->scratch3);
    appendAll(jit, &slowCases, &notThere);
    succeed(jit, p);
    goOn(jit, p, &slowCases);
    return finish(&arena, jit, vm, "megamorphic in handler");
}
/// A store that needs more room outside of the object calls into C with the entry, which cannot throw.
static ExecutableMemoryHandle *storeHandler(VM *vm, AccessType access, bool isConstant)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const Place place = begin(jit, access, SpaceForCCall), *p = &place;
    JumpList slowCases = { 0 }, reallocating = { 0 };
    loadName(jit, p, isConstant, &slowCases);
    JumpList notThere = storeMegamorphicProperty(jit, vm, p->base, p->uid, 0, p->value, p->scratch1, p->scratch2, p->scratch3, &reallocating);
    appendAll(jit, &slowCases, &notThere);
    Label done = MacroAssembler_label(jit);
    succeed(jit, p);
    goOn(jit, p, &slowCases);

    JumpList_link(jit, &reallocating);
    load32_mr(jit, CACHE(callSiteIndex), p->scratch1);
    store32_rm(jit, p->scratch1, (Address){ callFrameRegister, CallFrameSlot_argumentCountIncludingThis * 8 + 4 });
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    setupArguments(jit, 4, (EmitArg[]){ { .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)vm }, { .kind = Arg_Reg, .reg = p->base }, { .kind = Arg_Reg, .reg = p->value }, { .kind = Arg_Reg, .reg = p->scratch3 } });
    prepareCallOperation(jit, vm);
    MacroAssembler_callOperation(jit, operationPutByMegamorphicReallocating);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    Jump_linkTo(jit, MacroAssembler_jump(jit), done);
    return finish(&arena, jit, vm, "megamorphic store handler");
}

ExecutableMemoryHandle *getByIdMegamorphicGetterHandler(VM *vm)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const BaselineICRegisters *b = &baselineICRegisters[AccessType_GetById];
    const GPRReg base = b->cache.baseGPR, uid = b->scratch[4];
    InlineCacheCompiler_emitICStubPrologue(jit);
    JumpList fallThrough = { 0 };
    JumpList_append(jit, &fallThrough, branchIfNotCell(jit, base));
    load32_mr(jit, HANDLER(uid), uid);
    JumpList notThere = loadMegamorphicGetterSetter(jit, vm, base, uid, 0, b->scratch[0], b->scratch[1], b->scratch[2], b->scratch[3]);
    appendAll(jit, &fallThrough, &notThere);
    InlineCacheCompiler_emitGetterCallFromGetterSetter(jit, AccessType_GetById);
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
    JumpList_link(jit, &fallThrough);
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
    return finish(&arena, jit, vm, "megamorphic getter handler");
}
ExecutableMemoryHandle *instanceOfMegamorphicHandler(void)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const BaselineICRegisters *b = &baselineICRegisters[AccessType_InstanceOf];
    const GPRReg value = b->cache.baseGPR, prototype = b->cache.extraGPR, scratch1 = b->scratch[0], scratch2 = b->scratch[1];
    InlineCacheCompiler_emitICStubPrologue(jit);
    JumpList failAndIgnore = { 0 };
    JumpList_append(jit, &failAndIgnore, branchIfNotObject(jit, prototype));
    move_rr(jit, value, scratch1);
    Label loop = MacroAssembler_label(jit);
    emitLoadPrototype(jit, scratch1, scratch2, &failAndIgnore);
    Jump isInstance = branch64_crr(jit, Equal, scratch2, prototype);
    move_rr(jit, scratch2, scratch1);
    Jump_linkTo(jit, branchIfCell(jit, scratch1), loop);
    move_ir(jit, I((int64_t)ValueFalse), b->resultGPR);
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
    Jump_link(jit, isInstance);
    move_ir(jit, I((int64_t)ValueTrue), b->resultGPR);
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
    JumpList_link(jit, &failAndIgnore);
    add8_im(jit, I(1), (Address){ b->cache.propertyCacheGPR, offsetof(PropertyInlineCache, countdown) });
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
    return finish(&arena, jit, NULL, "megamorphic instanceof handler");
}

ExecutableMemoryHandle *getByIdLoadMegamorphicHandler(VM *vm) { return loadHandler(vm, AccessType_GetById, true, false); }
ExecutableMemoryHandle *getPrivateNameByIdLoadMegamorphicHandler(VM *vm) { return loadHandler(vm, AccessType_GetPrivateNameById, true, true); }
ExecutableMemoryHandle *getByIdWithThisLoadMegamorphicHandler(VM *vm) { return loadHandler(vm, AccessType_GetByIdWithThis, true, false); }
ExecutableMemoryHandle *getByValIndexedMegamorphicLoadHandler(VM *vm) { return loadHandler(vm, AccessType_GetByVal, false, false); }
ExecutableMemoryHandle *getPrivateNameIndexedMegamorphicLoadHandler(VM *vm) { return loadHandler(vm, AccessType_GetPrivateName, false, true); }
ExecutableMemoryHandle *getByValWithThisIndexedMegamorphicLoadHandler(VM *vm) { return loadHandler(vm, AccessType_GetByValWithThis, false, false); }
ExecutableMemoryHandle *inByIdMegamorphicHandler(VM *vm) { return inHandler(vm, AccessType_InById, true); }
ExecutableMemoryHandle *inByValIndexedMegamorphicInHandler(VM *vm) { return inHandler(vm, AccessType_InByVal, false); }
ExecutableMemoryHandle *putByIdStoreMegamorphicHandler(VM *vm) { return storeHandler(vm, AccessType_PutByIdStrict, true); }
ExecutableMemoryHandle *putByValIndexedMegamorphicStoreHandler(VM *vm) { return storeHandler(vm, AccessType_PutByValStrict, false); }

int InlineCacheCompiler_megamorphicThunk(AccessCaseType type, AccessType access)
{
    const bool isPutById = access == AccessType_PutByIdStrict || access == AccessType_PutByIdSloppy || access == AccessType_PutByIdDirectStrict || access == AccessType_PutByIdDirectSloppy;
    const bool isPutByVal = access == AccessType_PutByValStrict || access == AccessType_PutByValSloppy || access == AccessType_PutByValDirectStrict || access == AccessType_PutByValDirectSloppy;
    switch ((int)type) {
    case AccessCase_LoadMegamorphic:
        return access == AccessType_GetById ? ThunkID_GetByIdLoadMegamorphicHandler : access == AccessType_GetByIdWithThis ? ThunkID_GetByIdWithThisLoadMegamorphicHandler
            : access == AccessType_GetPrivateNameById ? ThunkID_GetPrivateNameByIdLoadMegamorphicHandler : -1;
    case AccessCase_LoadMegamorphicGetter: return access == AccessType_GetById ? ThunkID_GetByIdMegamorphicGetterHandler : -1;
    case AccessCase_StoreMegamorphic: return isPutById ? ThunkID_PutByIdStoreMegamorphicHandler : -1;
    case AccessCase_InMegamorphic: return access == AccessType_InById ? ThunkID_InByIdMegamorphicHandler : -1;
    case AccessCase_InstanceOfMegamorphic: return access == AccessType_InstanceOf ? ThunkID_InstanceOfMegamorphicHandler : -1;
    case AccessCase_IndexedMegamorphicLoad:
        return access == AccessType_GetByVal ? ThunkID_GetByValIndexedMegamorphicLoadHandler : access == AccessType_GetByValWithThis ? ThunkID_GetByValWithThisIndexedMegamorphicLoadHandler
            : access == AccessType_GetPrivateName ? ThunkID_GetPrivateNameIndexedMegamorphicLoadHandler : -1;
    case AccessCase_IndexedMegamorphicStore: return isPutByVal ? ThunkID_PutByValIndexedMegamorphicStoreHandler : -1;
    case AccessCase_IndexedMegamorphicIn: return access == AccessType_InByVal || access == AccessType_HasPrivateName ? ThunkID_InByValIndexedMegamorphicInHandler : -1;
    }
    return -1;
}
