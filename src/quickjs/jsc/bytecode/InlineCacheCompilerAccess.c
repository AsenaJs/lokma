/// The cases of a stub that are asked by structure or by the type of a cell: guard, conditions, access. After generateWithGuard, generateWithConditionChecks and generateAccessCase of
/// bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
#include "InlineCacheHandlers.h"
#include "StructureInternals.h"
#include "InlineCacheCompiler.h"
#include <stdlib.h>

static Address slotOf(GPRReg storage, PropertyOffset offset) { return (Address){ storage, offset < firstOutOfLineOffset ? (int32_t)sizeof(JSObject) + offset * 8 : (firstOutOfLineOffset - 2 - offset) * 8 }; }
static bool isInline(PropertyOffset offset) { return offset < firstOutOfLineOffset; }
static int32_t idOf(const Structure *s) { return (int32_t)StructureID_encode(s); }

/// --- the question
/// The holder is left in scratchGPR.
static void emitPolyProtoGuard(InlineCacheCompiler *c, const AccessCase *a, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    const GPRReg at = c->scratchGPR;
    const PolyProtoAccessChain *chain = a->polyProtoAccessChain;
    const bool toTheEnd = a->type == AccessCase_Miss || a->type == AccessCase_InMiss || a->type == AccessCase_Transition;
    move_rr(jit, c->baseGPR, at);
    for (uint32_t i = 0; i <= chain->size; ++i) {
        const Structure *s = i ? StructureID_decode(chain->chain[i - 1]) : a->structure;
        JumpList_append(jit, fallThrough, branch32_cmi(jit, NotEqual, FIELD(at, JSCell, structureID), I(idOf(s))));
        const Address polyProto = { at, sizeof(JSObject) + knownPolyProtoOffset * 8 };
        if (i == chain->size) {
            if (toTheEnd && Structure_hasPolyProto(s)) {
                load64_mr(jit, polyProto, at);
                JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, at, I((int64_t)ValueNull)));
            }
        } else if (!Structure_hasPolyProto(s)) {
            const JSObject *prototype = Structure_isObject(s) ? (JSObject *)JSValue_asCell(s->prototype) : JSGlobalObject_prototypeForPrimitive(c->globalObject, Structure_type(s));
            move_ir(jit, POINTER(prototype), at);
        } else {
            load64_mr(jit, polyProto, at);
            JumpList_append(jit, fallThrough, branch64_cri(jit, Equal, at, I((int64_t)ValueNull)));
        }
    }
}
static void emitDefaultGuard(InlineCacheCompiler *c, const AccessCase *a, JumpList *fallThrough)
{
    RELEASE_ASSERT(!a->viaGlobalProxy);
    if (a->polyProtoAccessChain)
        emitPolyProtoGuard(c, a, fallThrough);
    else
        JumpList_append(c->jit, fallThrough, branch32_cmi(c->jit, NotEqual, FIELD(c->baseGPR, JSCell, structureID), I(idOf(a->structure))));
}
static void emitNotThisKey(InlineCacheCompiler *c, JSValue key, JumpList *fallThrough) { JumpList_append(c->jit, fallThrough, branch64_cri(c->jit, NotEqual, c->propertyGPR, I((int64_t)key))); }

static void generateAccessCase(InlineCacheCompiler *c, uint32_t index, AccessCase *a);
static void generateWithConditionChecks(InlineCacheCompiler *c, uint32_t index, AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    const uint32_t count = ObjectPropertyConditionSet_size(a->conditionSet);
    for (uint32_t i = 0; i < count; ++i) {
        const ObjectPropertyCondition *key = &a->conditionSet->conditions[i];
        RELEASE_ASSERT(!a->polyProtoAccessChain);
        if (ObjectPropertyCondition_isWatchableAssumingImpurePropertyWatchpoint(c->vm, key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)) {
            Vector_append(c->arena, &c->conditions, *key);
            continue;
        }
        RELEASE_ASSERT(key->kind != PropertyCondition_Equivalence);
        RELEASE_ASSERT(ObjectPropertyCondition_structureEnsuresValidityAssumingImpurePropertyWatchpoint(c->vm, key, Concurrency_MainThread, NULL));
        const StructureID id = key->object->cell.structureID;
        Vector_append(c->arena, &c->weakStructures, id);
        move_ir(jit, POINTER(key->object), c->scratchGPR);
        JumpList_append(jit, &c->failAndRepatch, branch32_cmi(jit, NotEqual, FIELD(c->scratchGPR, JSCell, structureID), I((int32_t)id)));
    }
    generateAccessCase(c, index, a);
}
void InlineCacheCompiler_generateWithoutGuard(InlineCacheCompiler *c, uint32_t index, AccessCase *a)
{
    RELEASE_ASSERT(PropertyInlineCache_hasConstantIdentifier(c->cache->base.accessType));
    generateWithConditionChecks(c, index, a);
}
void InlineCacheCompiler_generateWithGuard(InlineCacheCompiler *c, uint32_t index, AccessCase *a, JumpList *fallThrough)
{
    MacroAssembler *jit = c->jit;
    const GPRReg base = c->baseGPR, scratch = c->scratchGPR;
    if (AccessCase_requiresIdentifierNameMatch(a) && !PropertyInlineCache_hasConstantIdentifier(c->cache->base.accessType)) {
        const JSCell *cell = CacheableIdentifier_cell(a->identifier);
        const JSAtom uid = CacheableIdentifier_uid(a->identifier);
        RELEASE_ASSERT(uid);
        const bool isSymbol = cell ? cell->type == SymbolType : JSAtom_isSymbol(c->vm, uid);
        loadPtr_mr(jit, isSymbol ? FIELD(c->propertyGPR, Symbol, symbolImpl) : FIELD(c->propertyGPR, JSString, fiber), scratch);
        JumpList_append(jit, fallThrough, branch32_cmi(jit, NotEqual, FIELD(scratch, StringImpl, atom), I((int32_t)uid)));
    }
    if (InlineCacheCompiler_generateSelfGuarded(c, index, a, fallThrough))
        return;
    switch ((int)a->type) {
    case AccessCase_ArrayLength:
        load8_mr(jit, FIELD(base, JSCell, indexingTypeAndMisc), scratch);
        JumpList_append(jit, fallThrough, branchTest32_cri(jit, Zero, scratch, I(IsArray)));
        JumpList_append(jit, fallThrough, branchTest32_cri(jit, Zero, scratch, I(IndexingShapeMask)));
        break;
    case AccessCase_StringLength:
        JumpList_append(jit, fallThrough, branchIfNotString(jit, base));
        break;
    case AccessCase_IndexedNoIndexingMiss: case AccessCase_IndexedNoIndexingInMiss:
        emitDefaultGuard(c, a, fallThrough);
        JumpList_append(jit, &c->failAndIgnore, branch32_cri(jit, LessThan, c->propertyGPR, I(0)));
        break;
#define FIXED_KEY(name) \
    case AccessCase_Indexed##name##KeyLoad: case AccessCase_Indexed##name##KeyMiss: case AccessCase_Indexed##name##KeyReplace: case AccessCase_Indexed##name##KeyTransition: \
        emitNotThisKey(c, Value##name, fallThrough); \
        emitDefaultGuard(c, a, fallThrough); \
        break;
    FIXED_KEY(Undefined) FIXED_KEY(Null) FIXED_KEY(True) FIXED_KEY(False)
#undef FIXED_KEY
    case AccessCase_InstanceOfHit: case AccessCase_InstanceOfMiss:
        emitDefaultGuard(c, a, fallThrough);
        JumpList_append(jit, fallThrough, branch64_cri(jit, NotEqual, c->propertyGPR, POINTER(a->prototype)));
        break;
    case AccessCase_CheckPrivateBrand:
        emitDefaultGuard(c, a, fallThrough);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_LoadMegamorphicGetter:
        break;
    default:
        emitDefaultGuard(c, a, fallThrough);
    }
    generateWithConditionChecks(c, index, a);
}

/// --- the access
/// The object that holds the slot: behind a chain it stands in scratchGPR.
static GPRReg propertyOwner(InlineCacheCompiler *c, const AccessCase *a)
{
    const JSObject *holder = AccessCase_tryGetAlternateBase(a);
    if (a->polyProtoAccessChain)
        return c->scratchGPR;
    if (!holder)
        return c->baseGPR;
    move_ir(c->jit, POINTER(holder), c->scratchGPR);
    return c->scratchGPR;
}
static void loadSlot(InlineCacheCompiler *c, const AccessCase *a, GPRReg result)
{
    GPRReg storage = propertyOwner(c, a);
    if (!isInline(a->offset)) {
        loadPtr_mr(c->jit, FIELD(storage, JSObject, butterfly), c->scratchGPR);
        storage = c->scratchGPR;
    }
    load64_mr(c->jit, slotOf(storage, a->offset), result);
}
static void startWatchingForReplacements(InlineCacheCompiler *c, const AccessCase *a)
{
    if (a->offset == invalidOffset)
        return;
    const JSObject *holder = AccessCase_tryGetAlternateBase(a);
    Structure *slotBase = a->polyProtoAccessChain ? PolyProtoAccessChain_slotBaseStructure(a->polyProtoAccessChain, a->structure) : holder ? JSCell_structure(&holder->cell) : a->structure;
    Structure_ensurePropertyReplacementWatchpointSet(c->vm, slotBase, a->offset);
}
static void answer(InlineCacheCompiler *c, JSValue value)
{
    move_ir(c->jit, I((int64_t)value), c->valueGPR);
    InlineCacheCompiler_succeed(c);
}
static void customAccessor(InlineCacheCompiler *c, const AccessCase *a, bool isGetter, bool isValue)
{
    MacroAssembler *jit = c->jit;
    startWatchingForReplacements(c, a);
    const JSObject *holder = AccessCase_tryGetAlternateBase(a);
    const GPRReg base = isValue ? propertyOwner(c, a) : c->thisGPR;
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitStoreCallSiteIndexForCCall(c);
    JSGlobalObject *realm = (holder ? JSCell_structure(&holder->cell) : a->structure)->realm;
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, c->vm);
    const EmitArg realmArgument = EmitArg_number((int64_t)(uintptr_t)realm), name = EmitArg_number((int64_t)CacheableIdentifier_uid(a->identifier));
    if (isGetter)
        setupArguments(jit, 3, (EmitArg[]){ realmArgument, EmitArg_reg(base), name });
    else
        setupArguments(jit, 4, (EmitArg[]){ realmArgument, EmitArg_reg(base), EmitArg_reg(c->valueGPR), name });
    MacroAssembler_callOperation(jit, a->customAccessor);
    const GPRReg result = isGetter ? c->valueGPR : InvalidReg;
    if (isGetter)
        setupResults(jit, result, InvalidReg);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    InlineCacheCompiler_emitCheckExceptionAfterCCall(c, spill);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, result);
    InlineCacheCompiler_succeed(c);
}
/// The GetterSetter stands in scratchGPR.
static void accessorCall(InlineCacheCompiler *c, uint32_t index, bool isGetter)
{
    MacroAssembler *jit = c->jit;
    const GPRReg scratch = c->scratchGPR;
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    InlineCacheCompiler_emitStoreCallSiteIndexForJSCall(c);
    loadPtr_mr(jit, isGetter ? FIELD(scratch, GetterSetter, getter) : FIELD(scratch, GetterSetter, setter), scratch);
    if (!isGetter && c->isStrict) {
        Jump shouldNotThrowError = branchIfNotType(jit, scratch, NullSetterFunctionType, NullSetterFunctionType);
        move_ir(jit, POINTER(*(JSObject **)((char *)c->globalObject + JSGlobalObject_offsetOfNullSetterStrictFunction)), scratch);
        Jump_link(jit, shouldNotThrowError);
    }
    const EmitArg arguments[] = { EmitArg_reg(c->thisGPR), EmitArg_reg(c->valueGPR) };
    InlineCacheCompiler_emitJSCall(c, index, isGetter ? 1 : 2, arguments, isGetter ? c->valueGPR : InvalidReg, spill);
}

static void storeStructure(InlineCacheCompiler *c, const Structure *s) { store32_im(c->jit, I(idOf(s)), FIELD(c->baseGPR, JSCell, structureID)); }
/// A new storage stands in scratchGPR behind it; nothing of the object has changed yet.
static void allocateStorageInline(InlineCacheCompiler *c, const AccessCase *a, GPRReg scratch2, GPRReg scratch3, JumpList *slowPath)
{
    MacroAssembler *jit = c->jit;
    const GPRReg scratch = c->scratchGPR;
    const int32_t newSize = (int32_t)(Structure_outOfLineCapacity(Structure_maxOffset(a->newStructure)) * 8), oldSize = (int32_t)(Structure_outOfLineCapacity(Structure_maxOffset(a->structure)) * 8);
    const int32_t header = sizeof(IndexingHeader);
    const CellAttributes auxiliary = { .needsDestruction = false, .cellKind = HeapCell_Auxiliary };
    RELEASE_ASSERT(newSize > oldSize);
    if (Structure_indexingType(a->structure) & IndexingShapeMask) {
        loadPtr_mr(jit, FIELD(c->baseGPR, JSObject, butterfly), scratch2);
        load32_mr(jit, (Address){ scratch2, (int32_t)offsetof(IndexingHeader, vectorLength) - header }, scratch2);
        lshift64_ir(jit, I(3), scratch2);
        add64_ir(jit, I(newSize + header), scratch2);
        emitAllocateVariableSized(jit, Heap_allocatorTable(c->vm, auxiliary), scratch2, scratch, scratch2, scratch3, slowPath);
        add64_ir(jit, I(newSize + header), scratch);
        loadPtr_mr(jit, FIELD(c->baseGPR, JSObject, butterfly), scratch3);
        load32_mr(jit, (Address){ scratch3, (int32_t)offsetof(IndexingHeader, vectorLength) - header }, scratch2);
        Label loop = MacroAssembler_label(jit);
        load64_xr(jit, (BaseIndex){ .base = scratch3, .index = scratch2, .scale = TimesEight, .offset = -header }, scratchRegister);
        store64_rx(jit, scratchRegister, (BaseIndex){ .base = scratch, .index = scratch2, .scale = TimesEight, .offset = -header });
        Jump_linkTo(jit, branchSub32_cir(jit, PositiveOrZero, I(1), scratch2), loop);
    } else {
        LocalAllocator *allocator = Heap_allocatorFor(c->vm, (size_t)(newSize + header), auxiliary, false);
        emitAllocate(jit, scratch, (JITAllocator){ JITAllocator_Constant, allocator }, scratch2, scratch3, slowPath, SlowAllocationResult_UndefinedBehavior);
        add64_ir(jit, I(newSize + header), scratch);
    }
    if (oldSize)
        loadPtr_mr(jit, FIELD(c->baseGPR, JSObject, butterfly), scratch3);
    for (int32_t offset = 0; offset < oldSize; offset += 8) {
        load64_mr(jit, (Address){ scratch3, -(offset + 16) }, scratch2);
        store64_rm(jit, scratch2, (Address){ scratch, -(offset + 16) });
    }
    emitFillStorageWithJSEmpty(jit, scratch, -(newSize + header), (uint32_t)(newSize - oldSize) / 8, scratch2);
}
static void allocateStorageByCall(InlineCacheCompiler *c, const AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    const size_t before = Structure_outOfLineCapacity(Structure_maxOffset(a->structure)), after = Structure_outOfLineCapacity(Structure_maxOffset(a->newStructure));
    RegisterSet extra = { 0 };
    RegisterSet_add(&extra, c->baseGPR), RegisterSet_add(&extra, c->valueGPR);
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, extra);
    InlineCacheCompiler_emitStoreCallSiteIndexForCCall(c);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, c->vm);
    const EmitArg vm = EmitArg_number((int64_t)(uintptr_t)c->vm);
    if (!before) {
        setupArguments(jit, 2, (EmitArg[]){ vm, EmitArg_reg(c->baseGPR) });
        MacroAssembler_callOperation(jit, operationReallocateButterflyToHavePropertyStorageWithInitialCapacity);
    } else {
        setupArguments(jit, 3, (EmitArg[]){ vm, EmitArg_reg(c->baseGPR), EmitArg_number((int64_t)after) });
        MacroAssembler_callOperation(jit, operationReallocateButterflyToGrowPropertyStorage);
    }
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    move_rr(jit, returnValueGPR, c->scratchGPR);
    InlineCacheCompiler_emitCheckExceptionAfterCCall(c, spill);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, c->scratchGPR);
}
static void transition(InlineCacheCompiler *c, const AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    const bool allocating = Structure_outOfLineCapacity(Structure_maxOffset(a->newStructure)) != Structure_outOfLineCapacity(Structure_maxOffset(a->structure));
    const bool allocatingInline = allocating && Structure_canAllocatePropertyStorageInJIT(a->structure);
    ScratchRegisterAllocator allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, c->scratchGPR);
    GPRReg scratch2 = InvalidReg, scratch3 = InvalidReg;
    if (allocatingInline)
        scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&allocator), scratch3 = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    const PreservedState preserved = ScratchRegisterAllocator_preserveReusedRegistersByPushing(&allocator, jit, SpaceForCCall);
    JumpList slowPath = { 0 };
    if (allocatingInline)
        allocateStorageInline(c, a, scratch2, scratch3, &slowPath);
    else if (allocating)
        allocateStorageByCall(c, a);
    GPRReg storage = c->baseGPR;
    if (!isInline(a->offset)) {
        if (!allocating)
            loadPtr_mr(jit, FIELD(c->baseGPR, JSObject, butterfly), c->scratchGPR);
        storage = c->scratchGPR;
    }
    store64_rm(jit, c->valueGPR, slotOf(storage, a->offset));
    if (allocatingInline)
        nukeStructureAndStoreButterfly(jit, c->vm, c->scratchGPR, c->baseGPR);
    storeStructure(c, a->newStructure);
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(&allocator, jit, preserved);
    InlineCacheCompiler_succeed(c);
    if (!slowPath.size)
        return;
    JumpList_link(jit, &slowPath);
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(&allocator, jit, preserved);
    JumpList_append(jit, &c->failAndIgnore, MacroAssembler_jump(jit));
}

static void generateAccessCase(InlineCacheCompiler *c, uint32_t index, AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    const GPRReg base = c->baseGPR, value = c->valueGPR, scratch = c->scratchGPR;
    switch ((int)a->type) {
    case AccessCase_InHit: case AccessCase_InstanceOfHit: answer(c, ValueTrue); return;
    case AccessCase_InMiss: case AccessCase_InstanceOfMiss: case AccessCase_IndexedNoIndexingInMiss: answer(c, ValueFalse); return;
    case AccessCase_Miss: case AccessCase_IndexedNoIndexingMiss: case AccessCase_IndexedUndefinedKeyMiss: case AccessCase_IndexedNullKeyMiss: case AccessCase_IndexedTrueKeyMiss: case AccessCase_IndexedFalseKeyMiss:
        answer(c, ValueUndefined);
        return;
    case AccessCase_Load: case AccessCase_GetGetter: case AccessCase_IndexedUndefinedKeyLoad: case AccessCase_IndexedNullKeyLoad: case AccessCase_IndexedTrueKeyLoad: case AccessCase_IndexedFalseKeyLoad:
        startWatchingForReplacements(c, a);
        loadSlot(c, a, value);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_CustomValueGetter: case AccessCase_CustomAccessorGetter: customAccessor(c, a, true, a->type == AccessCase_CustomValueGetter); return;
    case AccessCase_CustomValueSetter: case AccessCase_CustomAccessorSetter: customAccessor(c, a, false, a->type == AccessCase_CustomValueSetter); return;
    case AccessCase_LoadMegamorphicGetter:
        InlineCacheCompiler_emitLoadMegamorphicGetterSetter(c, a);
        accessorCall(c, index, true);
        return;
    case AccessCase_Getter: case AccessCase_Setter: case AccessCase_IntrinsicGetter:
        startWatchingForReplacements(c, a);
        loadSlot(c, a, scratch);
        if (a->type != AccessCase_IntrinsicGetter) {
            accessorCall(c, index, a->type == AccessCase_Getter);
            return;
        }
        loadPtr_mr(jit, FIELD(scratch, GetterSetter, getter), scratch);
        JumpList_append(jit, &c->failAndIgnore, branch64_cri(jit, NotEqual, scratch, POINTER(a->intrinsicFunction)));
        InlineCacheCompiler_emitIntrinsicGetter(c, a);
        return;
    case AccessCase_Replace: case AccessCase_IndexedUndefinedKeyReplace: case AccessCase_IndexedNullKeyReplace: case AccessCase_IndexedTrueKeyReplace: case AccessCase_IndexedFalseKeyReplace:
        if (!isInline(a->offset))
            loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
        store64_rm(jit, value, slotOf(isInline(a->offset) ? base : scratch, a->offset));
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_Transition: case AccessCase_IndexedUndefinedKeyTransition: case AccessCase_IndexedNullKeyTransition: case AccessCase_IndexedTrueKeyTransition: case AccessCase_IndexedFalseKeyTransition:
        transition(c, a);
        return;
    case AccessCase_Delete:
        if (!isInline(a->offset))
            loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
        store64_im(jit, I((int64_t)ValueEmpty), slotOf(isInline(a->offset) ? base : scratch, a->offset));
        storeStructure(c, a->newStructure);
        move_ir(jit, I(1), value);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_SetPrivateBrand:
        storeStructure(c, a->newStructure);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_DeleteNonConfigurable: case AccessCase_DeleteMiss:
        move_ir(jit, I(a->type == AccessCase_DeleteMiss), value);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_ArrayLength:
        loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
        load32_mr(jit, (Address){ scratch, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) }, scratch);
        JumpList_append(jit, &c->failAndIgnore, branch32_cri(jit, LessThan, scratch, I(0)));
        boxInt32(jit, scratch, value);
        InlineCacheCompiler_succeed(c);
        return;
    case AccessCase_StringLength: {
        loadPtr_mr(jit, FIELD(base, JSString, fiber), scratch);
        Jump isRope = branchIfRopeStringImpl(jit, scratch);
        load32_mr(jit, FIELD(scratch, StringImpl, length), value);
        Jump done = MacroAssembler_jump(jit);
        Jump_link(jit, isRope);
        load32_mr(jit, FIELD(base, JSRopeString, length), value);
        Jump_link(jit, done);
        boxInt32(jit, value, value);
        InlineCacheCompiler_succeed(c);
        return;
    }
    }
    RELEASE_ASSERT(false);
}
