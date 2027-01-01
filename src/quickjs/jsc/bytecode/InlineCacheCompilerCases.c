/// The cases of a stub whose question is part of the access: lengths of arguments, `lastIndex`, module namespaces, Proxy, everything by index and the megamorphic cache. After generateWithGuard,
/// emitModuleNamespaceLoad and emitProxyObjectAccess of bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
#include "InlineCacheHandlers.h"
#include "InlineCacheIndexed.h"
#include "StructureInternals.h"
#include "InlineCacheCompiler.h"
#include "InlineCacheCompilerWanted.h"
#include "yarr.h"

static void appendAll(MacroAssembler *jit, JumpList *list, const JumpList *more)
{
    for (uint32_t i = 0; i < more->size; ++i)
        JumpList_append(jit, list, more->data[i]);
}
/// Registers for one case beside scratchGPR; used ones are saved from `preserve` on.
typedef struct Extra { InlineCacheCompiler *c; ScratchRegisterAllocator allocator; PreservedState preserved; } Extra;
static void preserve(MacroAssembler *jit, void *context)
{
    Extra *e = context;
    e->preserved = ScratchRegisterAllocator_preserveReusedRegistersByPushing(&e->allocator, jit, NoExtraSpace);
}
static void giveBack(Extra *e) { ScratchRegisterAllocator_restoreReusedRegistersByPopping(&e->allocator, e->c->jit, e->preserved); }
static void succeed(MacroAssembler *jit, void *context)
{
    Extra *e = context;
    (void)jit;
    giveBack(e);
    InlineCacheCompiler_succeed(e->c);
}
/// The jumps from behind `preserve`: first the registers, then the way of the others.
static void failAfterPreserve(Extra *e, JumpList *jumps, JumpList *to)
{
    MacroAssembler *jit = e->c->jit;
    if (!jumps->size)
        return;
    if (!ScratchRegisterAllocator_didReuseRegisters(&e->allocator)) {
        appendAll(jit, to, jumps);
        return;
    }
    JumpList_link(jit, jumps);
    giveBack(e);
    JumpList_append(jit, to, MacroAssembler_jump(jit));
}

/// --- by index
static uint32_t scratchRegistersFor(AccessCaseType type)
{
    switch ((int)type) {
    case AccessCase_ArrayLengthStore: case AccessCase_IndexedScopedArgumentsLoad: case AccessCase_IndexedScopedArgumentsInHit: return 2;
    case AccessCase_IndexedDirectArgumentsLoad: case AccessCase_IndexedDirectArgumentsInHit: return 0;
    }
    return 1;
}
static void indexedAccess(InlineCacheCompiler *c, AccessCaseType type, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    const AccessType access = c->cache->base.accessType;
    Extra extra = { .c = c, .allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, c->scratchGPR) };
    const uint32_t count = scratchRegistersFor(type);
    IndexedAccessRegisters regs = { .baseGPR = c->baseGPR, .propertyGPR = c->propertyGPR, .valueGPR = c->valueGPR, .arrayProfileGPR = c->cache->registers.arrayProfileGPR, .scratchGPR = c->scratchGPR,
        .scratch2GPR = InvalidReg, .scratch3GPR = InvalidReg, .scratchFPR = c->scratchFPR };
    if (count > 0)
        regs.scratch2GPR = ScratchRegisterAllocator_allocateScratchGPR(&extra.allocator);
    if (count > 1)
        regs.scratch3GPR = ScratchRegisterAllocator_allocateScratchGPR(&extra.allocator);
    IndexedAccessJumps jumps = { 0 };
    const IndexedAccessHooks hooks = { count ? preserve : NULL, succeed, &extra };
    InlineCacheCompiler_emitIndexedAccess(jit, c->vm, type, access == AccessType_PutByValDirectStrict || access == AccessType_PutByValDirectSloppy, &regs, &jumps, &hooks);
    appendAll(jit, fallThrough, &jumps.fallThrough);
    appendAll(jit, &c->failAndIgnore, &jumps.failAndIgnore);
    appendAll(jit, &c->failAndRepatch, &jumps.failAndRepatch);
    failAfterPreserve(&extra, &jumps.failAndIgnoreAfterPreserve, &c->failAndIgnore);
    failAfterPreserve(&extra, &jumps.failAndRepatchAfterPreserve, &c->failAndRepatch);
}
static bool isByIndex(AccessCaseType type)
{
    if (type >= AccessCase_IndexedTypedArrayInt8Load)
        return type < numberOfAccessCaseTypes;
    switch ((int)type) {
    case AccessCase_ArrayLengthStore: case AccessCase_IndexedInt32Load: case AccessCase_IndexedDoubleLoad: case AccessCase_IndexedContiguousLoad: case AccessCase_IndexedArrayStorageLoad:
    case AccessCase_IndexedScopedArgumentsLoad: case AccessCase_IndexedDirectArgumentsLoad: case AccessCase_IndexedStringLoad: case AccessCase_IndexedInt32Store: case AccessCase_IndexedDoubleStore:
    case AccessCase_IndexedContiguousStore: case AccessCase_IndexedArrayStorageStore: case AccessCase_IndexedInt32Delete: case AccessCase_IndexedDoubleDelete: case AccessCase_IndexedContiguousDelete:
    case AccessCase_IndexedInt32InHit: case AccessCase_IndexedDoubleInHit: case AccessCase_IndexedContiguousInHit: case AccessCase_IndexedArrayStorageInHit: case AccessCase_IndexedScopedArgumentsInHit:
    case AccessCase_IndexedDirectArgumentsInHit: case AccessCase_IndexedStringInHit:
        return true;
    }
    return false;
}
bool AccessCaseType_needsScratchFPR(AccessCaseType type)
{
    return type >= AccessCase_IndexedTypedArrayInt8Load || type == AccessCase_IndexedDoubleLoad || type == AccessCase_IndexedDoubleStore || type == AccessCase_IndexedDoubleInHit || type == AccessCase_IntrinsicGetter;
}
bool AccessCaseType_doesJSCalls(AccessCaseType type)
{
    switch ((int)type) {
    case AccessCase_Getter: case AccessCase_Setter: case AccessCase_LoadMegamorphicGetter: case AccessCase_ProxyObjectIn: case AccessCase_ProxyObjectLoad: case AccessCase_ProxyObjectStore:
    case AccessCase_IndexedProxyObjectIn: case AccessCase_IndexedProxyObjectLoad: case AccessCase_IndexedProxyObjectStore:
        return true;
    }
    return false;
}

/// --- Proxy and modules
static void proxyObjectAccess(InlineCacheCompiler *c, uint32_t index, const AccessCase *a, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    const bool isIn = a->type == AccessCase_ProxyObjectIn || a->type == AccessCase_IndexedProxyObjectIn, isStore = a->type == AccessCase_ProxyObjectStore || a->type == AccessCase_IndexedProxyObjectStore;
    const bool isIndexed = a->type == AccessCase_IndexedProxyObjectIn || a->type == AccessCase_IndexedProxyObjectLoad || a->type == AccessCase_IndexedProxyObjectStore;
    load8_mr(jit, FIELD(c->baseGPR, JSCell, type), c->scratchGPR);
    JumpList_append(jit, fallThrough, branch32_cri(jit, NotEqual, c->scratchGPR, I(ProxyObjectType)));
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    InlineCacheCompiler_emitStoreCallSiteIndexForJSCall(c);
    EmitArg name = EmitArg_reg(c->propertyGPR);
    if (PropertyInlineCache_hasConstantIdentifier(c->cache->base.accessType)) {
        const JSCell *cell = CacheableIdentifier_cell(a->identifier);
        RELEASE_ASSERT(cell);
        name = EmitArg_number((int64_t)(uintptr_t)cell);
    }
    const EmitArg arguments[] = { EmitArg_reg(c->baseGPR), name, EmitArg_reg(c->thisGPR), EmitArg_reg(c->valueGPR) };
    const PerformProxyObject what = isIn ? PerformProxyObject_Has : !isStore ? PerformProxyObject_Get : c->isStrict ? PerformProxyObject_SetStrict : PerformProxyObject_SetSloppy;
    move_ir(jit, POINTER(JSGlobalObject_performProxyObjectFunction(c->globalObject, what, isIndexed)), c->scratchGPR);
    InlineCacheCompiler_emitJSCall(c, index, isIn ? 2 : isStore ? 4 : 3, arguments, isStore ? InvalidReg : c->valueGPR, spill);
}
static void moduleNamespaceLoad(InlineCacheCompiler *c, const AccessCase *a, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, c->baseGPR, POINTER(a->moduleNamespaceObject)));
    move_ir(jit, POINTER(JSLexicalEnvironment_variableAt((JSLexicalEnvironment *)a->moduleEnvironment, a->scopeOffset)), c->scratchGPR);
    load64_mr(jit, (Address){ c->scratchGPR, 0 }, c->scratchGPR);
    JumpList_append(jit, &c->failAndIgnore, branchIfEmpty(jit, c->scratchGPR));
    move_rr(jit, c->scratchGPR, c->valueGPR);
    InlineCacheCompiler_succeed(c);
}

/// --- megamorphic
typedef struct MegamorphicRegisters { GPRReg scratch2, scratch3, scratch4; } MegamorphicRegisters;
static MegamorphicRegisters beginMegamorphic(InlineCacheCompiler *c, Extra *e)
{
    *e = (Extra){ .c = c, .allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, c->scratchGPR) };
    MegamorphicRegisters r;
    r.scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&e->allocator);
    r.scratch3 = ScratchRegisterAllocator_allocateScratchGPR(&e->allocator);
    r.scratch4 = ScratchRegisterAllocator_allocateScratchGPR(&e->allocator);
    preserve(c->jit, e);
    return r;
}
/// AssemblyHelpers::loadCacheableIdentifierImpl: the number of the name in `dest`; a rope and a text that is no name yet go the slow way.
static void loadCacheableIdentifier(InlineCacheCompiler *c, GPRReg dest, JumpList *slowCases)
{
    MacroAssembler *jit = c->jit;
    const PropertyInlineCache *cache = &c->cache->base;
    const GPRReg property = c->propertyGPR;
    JumpList done = { 0 };
    if (!cache->propertyIsString && !cache->propertyIsSymbol)
        JumpList_append(jit, slowCases, branchIfNotCell(jit, property));
    if (!cache->propertyIsString) {
        Jump notSymbol = { 0 };
        if (!cache->propertyIsSymbol)
            notSymbol = branchIfNotType(jit, property, SymbolType, SymbolType);
        loadPtr_mr(jit, FIELD(property, Symbol, symbolImpl), dest);
        if (!cache->propertyIsSymbol) {
            JumpList_append(jit, &done, MacroAssembler_jump(jit));
            Jump_link(jit, notSymbol);
        }
    }
    if (!cache->propertyIsSymbol) {
        if (!cache->propertyIsString)
            JumpList_append(jit, slowCases, branchIfNotString(jit, property));
        loadPtr_mr(jit, FIELD(property, JSString, fiber), dest);
        JumpList_append(jit, slowCases, branchIfRopeStringImpl(jit, dest));
    }
    JumpList_link(jit, &done);
    load32_mr(jit, FIELD(dest, StringImpl, atom), dest);
    JumpList_append(jit, slowCases, branchTest32_crr(jit, Zero, dest, dest));
}
static void finishMegamorphic(InlineCacheCompiler *c, Extra *e, JumpList *slowCases)
{
    succeed(c->jit, e);
    failAfterPreserve(e, slowCases, &c->failAndRepatch);
}
static void loadMegamorphic(InlineCacheCompiler *c, const AccessCase *a, bool byConstant)
{
    MacroAssembler *jit = c->jit;
    const AccessType access = c->cache->base.accessType;
    JumpList slowCases = { 0 };
    Extra e;
    const MegamorphicRegisters r = beginMegamorphic(c, &e);
    const JSAtom uid = byConstant ? CacheableIdentifier_uid(a->identifier) : 0;
    if (!byConstant)
        loadCacheableIdentifier(c, r.scratch4, &slowCases);
    const GPRReg uidGPR = byConstant ? InvalidReg : r.scratch4;
    JumpList more = access == AccessType_GetPrivateName || access == AccessType_GetPrivateNameById
        ? loadMegamorphicPrivateProperty(jit, c->vm, c->baseGPR, uidGPR, uid, c->valueGPR, c->scratchGPR, r.scratch2, r.scratch3)
        : loadMegamorphicProperty(jit, c->vm, c->baseGPR, c->baseGPR, uidGPR, uid, c->valueGPR, c->scratchGPR, r.scratch2, r.scratch3);
    appendAll(jit, &slowCases, &more);
    finishMegamorphic(c, &e, &slowCases);
}
static void inMegamorphic(InlineCacheCompiler *c, const AccessCase *a, bool byConstant)
{
    MacroAssembler *jit = c->jit;
    JumpList slowCases = { 0 };
    Extra e;
    const MegamorphicRegisters r = beginMegamorphic(c, &e);
    if (!byConstant)
        loadCacheableIdentifier(c, r.scratch4, &slowCases);
    JumpList more = hasMegamorphicProperty(jit, c->vm, c->baseGPR, byConstant ? InvalidReg : r.scratch4, byConstant ? CacheableIdentifier_uid(a->identifier) : 0, c->valueGPR, c->scratchGPR, r.scratch2, r.scratch3);
    appendAll(jit, &slowCases, &more);
    finishMegamorphic(c, &e, &slowCases);
}
/// The storage that has to grow is the operation's: it finds the entry in scratch3.
static void storeMegamorphic(InlineCacheCompiler *c, const AccessCase *a, bool byConstant)
{
    MacroAssembler *jit = c->jit;
    JumpList slowCases = { 0 }, reallocating = { 0 };
    Extra e;
    const MegamorphicRegisters r = beginMegamorphic(c, &e);
    if (!byConstant)
        loadCacheableIdentifier(c, r.scratch4, &slowCases);
    JumpList more = storeMegamorphicProperty(jit, c->vm, c->baseGPR, byConstant ? InvalidReg : r.scratch4, byConstant ? CacheableIdentifier_uid(a->identifier) : 0, c->valueGPR, c->scratchGPR, r.scratch2, r.scratch3, &reallocating);
    appendAll(jit, &slowCases, &more);
    Label done = MacroAssembler_label(jit);
    finishMegamorphic(c, &e, &slowCases);
    JumpList_link(jit, &reallocating);
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitStoreCallSiteIndexForCCall(c);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, c->vm);
    setupArguments(jit, 4, (EmitArg[]){ EmitArg_number((int64_t)(uintptr_t)c->vm), EmitArg_reg(c->baseGPR), EmitArg_reg(c->valueGPR), EmitArg_reg(r.scratch3) });
    MacroAssembler_callOperation(jit, operationPutByMegamorphicReallocating);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, InvalidReg);
    Jump_linkTo(jit, MacroAssembler_jump(jit), done);
}
void InlineCacheCompiler_emitLoadMegamorphicGetterSetter(InlineCacheCompiler *c, AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    Extra e;
    const MegamorphicRegisters r = beginMegamorphic(c, &e);
    JumpList slowCases = loadMegamorphicGetterSetter(jit, c->vm, c->baseGPR, InvalidReg, CacheableIdentifier_uid(a->identifier), c->scratchGPR, r.scratch2, r.scratch3, r.scratch4);
    giveBack(&e);
    if (!ScratchRegisterAllocator_didReuseRegisters(&e.allocator)) {
        appendAll(jit, &c->failAndRepatch, &slowCases);
        return;
    }
    Jump ok = MacroAssembler_jump(jit);
    failAfterPreserve(&e, &slowCases, &c->failAndRepatch);
    Jump_link(jit, ok);
}
static void instanceOfMegamorphic(InlineCacheCompiler *c)
{
    MacroAssembler *jit = c->jit;
    const GPRReg prototype = c->propertyGPR;
    Extra e = { .c = c, .allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, c->scratchGPR) };
    const GPRReg scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&e.allocator);
    if (!c->cache->base.prototypeIsKnownObject)
        JumpList_append(jit, &c->failAndIgnore, branchIfNotObject(jit, prototype));
    preserve(jit, &e);
    JumpList failAndIgnore = { 0 };
    move_rr(jit, c->baseGPR, c->scratchGPR);
    Label loop = MacroAssembler_label(jit);
    emitLoadPrototype(jit, c->scratchGPR, scratch2, &failAndIgnore);
    Jump isInstance = branch64_crr(jit, Equal, scratch2, prototype);
    move_rr(jit, scratch2, c->scratchGPR);
    Jump_linkTo(jit, branchIfCell(jit, c->scratchGPR), loop);
    move_ir(jit, I((int64_t)ValueFalse), c->valueGPR);
    succeed(jit, &e);
    Jump_link(jit, isInstance);
    move_ir(jit, I((int64_t)ValueTrue), c->valueGPR);
    succeed(jit, &e);
    failAfterPreserve(&e, &failAndIgnore, &c->failAndIgnore);
}

bool InlineCacheCompiler_generateSelfGuarded(InlineCacheCompiler *c, uint32_t index, AccessCase *a, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    const GPRReg base = c->baseGPR, value = c->valueGPR;
    if (isByIndex(a->type)) {
        indexedAccess(c, a->type, fallThrough);
        return true;
    }
    switch ((int)a->type) {
    case AccessCase_DirectArgumentsLength:
        JumpList_append(jit, fallThrough, branchIfNotType(jit, base, DirectArgumentsType, DirectArgumentsType));
        JumpList_append(jit, fallThrough, branchTest64_cmi(jit, NonZero, FIELD(base, DirectArguments, mappedArguments), I(-1)));
        load32_mr(jit, FIELD(base, DirectArguments, length), value);
        boxInt32(jit, value, value);
        break;
    case AccessCase_ScopedArgumentsLength:
        JumpList_append(jit, fallThrough, branchIfNotType(jit, base, ScopedArgumentsType, ScopedArgumentsType));
        JumpList_append(jit, fallThrough, branchTest8_cmi(jit, NonZero, FIELD(base, ScopedArguments, overrodeThings), I(-1)));
        load32_mr(jit, FIELD(base, ScopedArguments, totalLength), value);
        boxInt32(jit, value, value);
        break;
    case AccessCase_RegExpLastIndexLoad:
        JumpList_append(jit, fallThrough, branchIfNotType(jit, base, RegExpObjectType, RegExpObjectType));
        load64_mr(jit, FIELD(base, RegExpObject, lastIndex), value);
        break;
    case AccessCase_RegExpLastIndexStore:
        JumpList_append(jit, fallThrough, branchIfNotType(jit, base, RegExpObjectType, RegExpObjectType));
        JumpList_append(jit, fallThrough, branchTest64_cmi(jit, NonZero, FIELD(base, RegExpObject, regExpAndFlags), I(RegExpObject_lastIndexIsNotWritableFlag)));
        store64_rm(jit, value, FIELD(base, RegExpObject, lastIndex));
        break;
    case AccessCase_ModuleNamespaceLoad: moduleNamespaceLoad(c, a, fallThrough); return true;
    case AccessCase_ProxyObjectIn: case AccessCase_ProxyObjectLoad: case AccessCase_ProxyObjectStore:
    case AccessCase_IndexedProxyObjectIn: case AccessCase_IndexedProxyObjectLoad: case AccessCase_IndexedProxyObjectStore:
        proxyObjectAccess(c, index, a, fallThrough);
        return true;
    case AccessCase_LoadMegamorphic: case AccessCase_IndexedMegamorphicLoad: loadMegamorphic(c, a, a->type == AccessCase_LoadMegamorphic); return true;
    case AccessCase_InMegamorphic: case AccessCase_IndexedMegamorphicIn: inMegamorphic(c, a, a->type == AccessCase_InMegamorphic); return true;
    case AccessCase_StoreMegamorphic: case AccessCase_IndexedMegamorphicStore: storeMegamorphic(c, a, a->type == AccessCase_StoreMegamorphic); return true;
    case AccessCase_InstanceOfMegamorphic: instanceOfMegamorphic(c); return true;
    default: return false;
    }
    InlineCacheCompiler_succeed(c);
    return true;
}
