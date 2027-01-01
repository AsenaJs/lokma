/// Baseline, access to properties and elements: by name, by value, private names and brands, `in`, `delete`, accessors, arguments, scopes, the names of `for (name in object)` and
/// `instanceof`. After jit/JITPropertyAccess.cpp, emit_op_instanceof of jit/JITCall.cpp and the parts for Baseline of jit/JITInlineCacheGenerator.cpp of JavaScriptCore (two-clause BSD).
#include "JITEmitters.h"
#include "LinkBuffer.h"
#include "JSSegmentedVariableObject.h"
#include "JSString.h"
#include "IteratorOperations.h"
#include "InlineCacheHandlers.h"
#include "InlineCacheInternals.h"
#include "InlineCacheWanted.h"

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};
/// PrivateFieldPutKind, as the generator writes it.
enum { PrivateFieldPutKind_Set = 1, PrivateFieldPutKind_Define = 2 };

static const void *slowOperationFor(AccessType type)
{
#define ONE(access, name) case AccessType_##access: return (const void *)(uintptr_t)operation##name##Optimize;
    switch (type) {
    ONE(GetById, GetById) ONE(GetByIdWithThis, GetByIdWithThis) ONE(GetByIdDirect, GetByIdDirect) ONE(GetByVal, GetByVal) ONE(GetByValWithThis, GetByValWithThis)
    ONE(PutByIdStrict, PutByIdStrict) ONE(PutByIdSloppy, PutByIdSloppy) ONE(PutByIdDirectStrict, PutByIdDirectStrict) ONE(PutByIdDirectSloppy, PutByIdDirectSloppy)
    ONE(PutByValStrict, PutByValStrict) ONE(PutByValSloppy, PutByValSloppy) ONE(PutByValDirectStrict, DirectPutByValStrict) ONE(PutByValDirectSloppy, DirectPutByValSloppy)
    ONE(DefinePrivateNameByVal, PutByValDefinePrivateField) ONE(DefinePrivateNameById, PutByIdDefinePrivateFieldStrict) ONE(SetPrivateNameByVal, PutByValSetPrivateField)
    ONE(SetPrivateNameById, PutByIdSetPrivateFieldStrict) ONE(InById, InById) ONE(InByVal, InByVal) ONE(HasPrivateName, HasPrivateName) ONE(HasPrivateBrand, HasPrivateBrand)
    ONE(InstanceOf, InstanceOf) ONE(DeleteByIdStrict, DeleteByIdStrict) ONE(DeleteByIdSloppy, DeleteByIdSloppy) ONE(DeleteByValStrict, DeleteByValStrict) ONE(DeleteByValSloppy, DeleteByValSloppy)
    ONE(GetPrivateName, GetPrivateName) ONE(GetPrivateNameById, GetPrivateNameById) ONE(CheckPrivateBrand, CheckPrivateBrand) ONE(SetPrivateBrand, SetPrivateBrand)
    case numberOfAccessTypes: break;
    }
#undef ONE
    __builtin_unreachable();
}

/// HandlerPropertyInlineCache::initializeFromUnlinkedPropertyInlineCache. On the thread of the program; the memory is zero.
void HandlerPropertyInlineCache_initializeFromUnlinked(HandlerPropertyInlineCache *cache, VM *vm, CodeBlock *code, const BaselineUnlinkedPropertyInlineCache *unlinked)
{
    PropertyInlineCache *base = &cache->base;
    base->accessType = unlinked->accessType;
    base->preconfiguredCacheType = unlinked->preconfiguredCacheType;
    base->cacheType = unlinked->preconfiguredCacheType == CacheType_ArrayLength ? CacheType_ArrayLength : CacheType_Unset;
    base->identifier = unlinked->identifier;
    base->globalObject = code->globalObject;
    base->callSiteIndex = BytecodeIndex_offset(unlinked->bytecodeIndex);
    base->codeOrigin = (CodeOrigin){ .bytecodeIndex = unlinked->bytecodeIndex };
    base->countdown = 1;
    base->propertyIsInt32 = unlinked->propertyIsInt32;
    base->propertyIsString = unlinked->propertyIsString;
    base->propertyIsSymbol = unlinked->propertyIsSymbol;
    base->prototypeIsKnownObject = unlinked->prototypeIsKnownObject;
    base->canBeMegamorphic = unlinked->canBeMegamorphic;
    base->throwsIfAbsent = unlinked->throwsIfAbsent;
    base->handler = InlineCacheCompiler_generateSlowPathHandler(vm, unlinked->accessType);
    InlineCacheHandler_addOwner(base->handler, code);
    cache->slowOperation = unlinked->slowOperation;
}
/// CodeBlock::forEachPropertyInlineCache, the half for Baseline: the row `forEachPropertyInlineCache` of baselineJITCodeMethods.
void BaselineJITCode_forEachPropertyInlineCache(JITCode *jitCode, CodeBlock *code, void (*each)(void *opaque, PropertyInlineCache *cache), void *opaque)
{
    (void)jitCode;
    BaselineJITData *data = code->jitData;
    for (uint32_t n = 0; data && n < data->propertyCacheCount; n++)
        each(opaque, &BaselineJITData_propertyCache(data, n)->base);
}
/// The end of the caches with their CodeBlock: aboutToDie() and the counts of the handlers. BaselineJITData_destroy calls it before it gives the memory back.
void BaselineJITData_destroyPropertyInlineCaches(BaselineJITData *data)
{
    for (uint32_t n = 0; n < data->propertyCacheCount; n++) {
        HandlerPropertyInlineCache *cache = BaselineJITData_propertyCache(data, n);
        if (!cache->base.handler)
            continue;
        PropertyInlineCache_aboutToDie(&cache->base);
        if (cache->inlinedHandler)
            InlineCacheHandler_deref(cache->inlinedHandler);
        InlineCacheHandler_deref(cache->base.handler);
    }
}

uint32_t JIT_addPropertyInlineCache(JIT *jit, AccessType type, CacheableIdentifier identifier, const void *slowOperation)
{
    Vector_append(jit->arena, &jit->unlinkedPropertyInlineCaches, (BaselineUnlinkedPropertyInlineCache){ .bytecodeIndex = jit->bytecodeIndex, .accessType = (uint8_t)type,
        .preconfiguredCacheType = CacheType_Unset, .identifier = identifier, .slowOperation = slowOperation });
    Vector_append(jit->arena, &jit->propertyInlineCacheDoneLabels, (Label){ 0 });
    return jit->unlinkedPropertyInlineCaches.size - 1;
}
/// emitDataICHandlerDispatch.
static void emitDataICHandlerDispatch(JIT *jit, GPRReg propertyCacheGPR)
{
    load64_mr(jit->masm, (Address){ propertyCacheGPR, offsetof(PropertyInlineCache, handler) }, handlerGPR);
    call_m(jit->masm, (Address){ handlerGPR, offsetof(InlineCacheHandler, callTarget) });
}
/// JITInlineCacheGenerator::generateDataICFastPath. The place behind the call is where an exit out of optimized code comes back to.
void JIT_generateDataICFastPath(JIT *jit, uint32_t propertyCacheIndex, GPRReg propertyCacheGPR)
{
    emitDataICHandlerDispatch(jit, propertyCacheGPR);
    jit->linkedJumps++;
    jit->propertyInlineCacheDoneLabels.data[propertyCacheIndex] = MacroAssembler_label(jit->masm);
}
void JIT_generateHandlerICSlowPath(JIT *jit, uint32_t propertyCacheIndex)
{
    AccessType type = (AccessType)jit->unlinkedPropertyInlineCaches.data[propertyCacheIndex].accessType;
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, InlineCacheCompiler_slowPathGenerator(type)));
}
static uint32_t cacheOfThisInstruction(const JIT *jit)
{
    Vector_for (&jit->unlinkedPropertyInlineCaches, n)
        if (jit->unlinkedPropertyInlineCaches.data[n].bytecodeIndex == jit->bytecodeIndex)
            return n;
    assert(!"the main pass made no cache for this instruction");
    __builtin_unreachable();
}

static CacheableIdentifier identifierAt(const JIT *jit, int32_t index) { return CacheableIdentifier_fromAtom(jit->unlinkedCodeBlock->identifiers[index]); }
static uint32_t addCache(JIT *jit, AccessType type, CacheableIdentifier identifier)
{
    uint32_t index = JIT_addPropertyInlineCache(jit, type, identifier, slowOperationFor(type));
    JIT_loadPropertyInlineCache(jit->masm, index, baselineICRegisters[type].cache.propertyCacheGPR);
    return index;
}
static uint32_t addCacheByVal(JIT *jit, AccessType type, VirtualRegister property)
{
    uint32_t index = addCache(jit, type, (CacheableIdentifier){ 0 });
    if (JIT_isOperandConstantInt(jit, property))
        jit->unlinkedPropertyInlineCaches.data[index].propertyIsInt32 = true;
    return index;
}
static void jumpSlowCaseIfNotJSCell(JIT *jit, GPRReg gpr, VirtualRegister r)
{
    if (!JIT_isKnownCell(jit, r))
        JIT_addSlowCase(jit, branchIfNotCell(jit->masm, gpr));
}
/// addSlowCase() without a jump: the slow pass has to come by, also if every question was left out.
static void addEmptySlowCase(JIT *jit) { JIT_addSlowCase(jit, (Jump){ 0 }); }
static void emitArrayProfile(JIT *jit, GPRReg cell, GPRReg profile, GPRReg scratch)
{
    if (!jit->shouldEmitProfiling)
        return;
    load32_mr(jit->masm, (Address){ cell, offsetof(JSCell, structureID) }, scratch);
    store32_rm(jit->masm, scratch, (Address){ profile, offsetof(ArrayProfile, lastSeenStructureID) });
}
static void finishValue(JIT *jit, const JSInstruction *i, GPRReg result, int profileOperand)
{
    JIT_setFastPathResumePoint(jit);
    if (profileOperand >= 0)
        JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(profileOperand), result);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), result);
}

typedef enum WriteBarrierMode { UnconditionalWriteBarrier, ShouldFilterBase, ShouldFilterValue } WriteBarrierMode;
static void emitWriteBarrierWith(JIT *jit, GPRReg owner, GPRReg scratch, bool filterBase)
{
    Jump ownerNotCell = { 0 };
    if (filterBase)
        ownerNotCell = branchIfNotCell(jit->masm, owner);
    Jump ownerIsRememberedOrInEden = barrierBranch(jit->masm, jit->vm, owner, scratch);
    JIT_callOperationNoExceptionCheck(jit, operationWriteBarrierSlowPath, JIT_argumentPtr(jit->vm), JIT_argument(owner));
    JIT_link(jit, ownerIsRememberedOrInEden);
    if (filterBase)
        JIT_link(jit, ownerNotCell);
}
static void emitWriteBarrier(JIT *jit, VirtualRegister owner, VirtualRegister value, WriteBarrierMode mode)
{
    Jump valueNotCell = { 0 };
    if (mode == ShouldFilterValue) {
        JIT_emitGetVirtualRegister(jit, value, regT0);
        valueNotCell = branchIfNotCell(jit->masm, regT0);
    }
    JIT_emitGetVirtualRegister(jit, owner, argumentGPR1);
    emitWriteBarrierWith(jit, argumentGPR1, argumentGPR1 == regT2 ? regT0 : regT2, mode == ShouldFilterBase);
    if (mode == ShouldFilterValue)
        JIT_link(jit, valueNotCell);
}

/// generateGetByIdInlineAccessBaselineDataIC. Its slow cases stand in front of all others of the instruction.
static void getByIdInlineAccess(JIT *jit, const BaselineICRegisters *r, CacheType cacheType)
{
    MacroAssembler *masm = jit->masm;
    GPRReg base = r->cache.baseGPR, cache = r->cache.propertyCacheGPR, scratch = r->scratch[0], result = r->resultGPR;
    if (cacheType == CacheType_ArrayLength) {
        load8_mr(masm, (Address){ base, offsetof(JSCell, indexingTypeAndMisc) }, scratch);
        JIT_addSlowCase(jit, branchTest32_cri(masm, Zero, scratch, imm(IsArray)));
        JIT_addSlowCase(jit, branchTest32_cri(masm, Zero, scratch, imm(IndexingShapeMask)));
        load64_mr(masm, (Address){ base, offsetof(JSObject, butterfly) }, scratch);
        load32_mr(masm, (Address){ scratch, -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, publicLength) }, scratch);
        JIT_addSlowCase(jit, branch32_cri(masm, LessThan, scratch, imm(0)));
        boxInt32(masm, scratch, result);
        return;
    }
    assert(cacheType == CacheType_GetByIdSelf || cacheType == CacheType_GetByIdPrototype);
    load32_mr(masm, (Address){ base, offsetof(JSCell, structureID) }, scratch);
    JIT_addSlowCase(jit, branch32_crm(masm, NotEqual, scratch, (Address){ cache, offsetof(PropertyInlineCache, inlineAccessBaseStructureID) }));
    load32SignedExtendTo64_mr(masm, (Address){ cache, offsetof(PropertyInlineCache, byIdSelfEncodedOffset) }, scratch);
    if (cacheType == CacheType_GetByIdPrototype) {
        load64_mr(masm, (Address){ cache, offsetof(PropertyInlineCache, inlineHolder) }, result);
        base = result;
    }
    loadPropertyWithEncodedOffset(masm, base, scratch, result);
}
/// The questions about cells come before the inline access in the code, but their slow cases have to stand behind it: the slow pass binds in order.
typedef struct NotCells { Jump jumps[2]; uint32_t count; } NotCells;
static void askForCell(JIT *jit, NotCells *notCells, GPRReg gpr, VirtualRegister r)
{
    if (!JIT_isKnownCell(jit, r))
        notCells->jumps[notCells->count++] = branchIfNotCell(jit->masm, gpr);
}
static void endInlineAccess(JIT *jit, uint32_t index, const NotCells *notCells)
{
    jit->linkedJumps++;
    jit->propertyInlineCacheDoneLabels.data[index] = MacroAssembler_label(jit->masm);
    for (uint32_t n = 0; n < notCells->count; n++)
        JIT_addSlowCase(jit, notCells->jumps[n]);
    addEmptySlowCase(jit);
}
static void emitSlowById(JIT *jit)
{
    uint32_t index = cacheOfThisInstruction(jit);
    const BaselineUnlinkedPropertyInlineCache *cache = &jit->unlinkedPropertyInlineCaches.data[index];
    for (uint32_t n = cache->preconfiguredCacheType == CacheType_ArrayLength ? 3 : 1; n; n--)
        JIT_linkSlowCase(jit);
    emitDataICHandlerDispatch(jit, baselineICRegisters[cache->accessType].cache.propertyCacheGPR);
    Jump_linkTo(jit->masm, MacroAssembler_jump(jit->masm), jit->propertyInlineCacheDoneLabels.data[index]);
    JIT_linkAllSlowCases(jit);
    JIT_generateHandlerICSlowPath(jit, index);
}
static void emitSlowByHandler(JIT *jit)
{
    JIT_linkAllSlowCases(jit);
    JIT_generateHandlerICSlowPath(jit, cacheOfThisInstruction(jit));
}
#define SLOW_BY_ID(name) EMIT_SLOW(name) { (void)i; emitSlowById(jit); }
#define SLOW_BY_HANDLER(name) EMIT_SLOW(name) { (void)i; emitSlowByHandler(jit); }

static void emitGetById(JIT *jit, const JSInstruction *i, AccessType type, CacheableIdentifier identifier, CacheType cacheType, int profileOperand)
{
    const BaselineICRegisters *r = &baselineICRegisters[type];
    NotCells notCells = { 0 };
    if (type == AccessType_GetByIdWithThis)
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), r->cache.baseGPR }, { OPERAND(2), r->cache.extraGPR } });
    else
        JIT_emitGetVirtualRegister(jit, OPERAND(1), r->cache.baseGPR);
    uint32_t index = addCache(jit, type, identifier);
    jit->unlinkedPropertyInlineCaches.data[index].preconfiguredCacheType = (uint8_t)cacheType;
    askForCell(jit, &notCells, r->cache.baseGPR, OPERAND(1));
    if (type == AccessType_GetByIdWithThis)
        askForCell(jit, &notCells, r->cache.extraGPR, OPERAND(2));
    if (i->opcodeID == op_get_length)
        JIT_emitArrayProfilingSiteWithCell(jit, i, offsetof(OpGetLength_Metadata, arrayProfile), r->cache.baseGPR, r->scratch[0]);
    getByIdInlineAccess(jit, r, cacheType);
    endInlineAccess(jit, index, &notCells);
    if (type != AccessType_GetByIdDirect)
        JIT_resetSP(jit);
    finishValue(jit, i, r->resultGPR, profileOperand);
}
EMIT(get_by_id)
{
    const OpGetById_Metadata *metadata = MetadataTable_get(jit->profiledCodeBlock->metadata, op_get_by_id, (uint32_t)i->metadataID);
    emitGetById(jit, i, AccessType_GetById, identifierAt(jit, OPERAND(2)), __atomic_load_n(&metadata->mode, __ATOMIC_RELAXED) == GetByIdMode_ProtoLoad ? CacheType_GetByIdPrototype : CacheType_GetByIdSelf, 3);
}
EMIT(get_by_id_direct) { emitGetById(jit, i, AccessType_GetByIdDirect, identifierAt(jit, OPERAND(2)), CacheType_GetByIdSelf, 3); }
EMIT(get_by_id_with_this) { emitGetById(jit, i, AccessType_GetByIdWithThis, identifierAt(jit, OPERAND(3)), CacheType_GetByIdSelf, 4); }
EMIT(get_length) { emitGetById(jit, i, AccessType_GetById, CacheableIdentifier_fromAtom(JS_ATOM_length), CacheType_ArrayLength, 2); }
SLOW_BY_ID(get_by_id) SLOW_BY_ID(get_by_id_direct) SLOW_BY_ID(get_by_id_with_this) SLOW_BY_ID(get_length)

EMIT(put_by_id)
{
    MacroAssembler *masm = jit->masm;
    bool isDirect = OPERAND(3) & 1, isStrict = OPERAND(3) & 2;
    AccessType type = isDirect ? isStrict ? AccessType_PutByIdDirectStrict : AccessType_PutByIdDirectSloppy : isStrict ? AccessType_PutByIdStrict : AccessType_PutByIdSloppy;
    const BaselineICRegisters *r = &baselineICRegisters[type];
    GPRReg base = r->cache.baseGPR, cache = r->cache.propertyCacheGPR, scratch = r->scratch[0];
    NotCells notCells = { 0 };
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), base }, { OPERAND(2), r->cache.valueGPR } });
    uint32_t index = addCache(jit, type, identifierAt(jit, OPERAND(1)));
    jit->unlinkedPropertyInlineCaches.data[index].preconfiguredCacheType = CacheType_PutByIdReplace;
    askForCell(jit, &notCells, base, OPERAND(0));
    load32_mr(masm, (Address){ base, offsetof(JSCell, structureID) }, scratch);
    JIT_addSlowCase(jit, branch32_crm(masm, NotEqual, scratch, (Address){ cache, offsetof(PropertyInlineCache, inlineAccessBaseStructureID) }));
    load32SignedExtendTo64_mr(masm, (Address){ cache, offsetof(PropertyInlineCache, byIdSelfEncodedOffset) }, scratch);
    storePropertyWithEncodedOffset(masm, r->cache.valueGPR, base, scratch, base);
    endInlineAccess(jit, index, &notCells);
    JIT_resetSP(jit);
    emitWriteBarrier(jit, OPERAND(0), 0, ShouldFilterBase);
}
SLOW_BY_ID(put_by_id)

static void emitGetByVal(JIT *jit, const JSInstruction *i, AccessType type, VirtualRegister property, bool hasProfile, int profileOperand)
{
    MacroAssembler *masm = jit->masm;
    const BaselineICRegisters *r = &baselineICRegisters[type];
    GPRReg base = r->cache.baseGPR, scratch = r->scratch[0], propertyGPR = type == AccessType_GetByValWithThis ? r->cache.extra2GPR : r->cache.extraGPR;
    if (type == AccessType_GetByValWithThis)
        JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(1), base }, { property, propertyGPR }, { OPERAND(2), r->cache.extraGPR } });
    else
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), base }, { property, propertyGPR } });
    uint32_t index = type == AccessType_GetByVal || type == AccessType_GetByValWithThis ? addCacheByVal(jit, type, property) : addCache(jit, type, (CacheableIdentifier){ 0 });
    if (hasProfile)
        JIT_materializePointerIntoMetadata(jit, i, 0, r->cache.arrayProfileGPR);
    jumpSlowCaseIfNotJSCell(jit, base, OPERAND(1));
    if (hasProfile)
        emitArrayProfile(jit, base, r->cache.arrayProfileGPR, scratch);
    JumpList notInlineAccess = { 0 };
    Jump inlineAccessDone = { 0 };
    bool emitInlineAccess = type == AccessType_GetByVal && (!VirtualRegister_isConstant(property) || JIT_isOperandConstantInt(jit, property));
    if (emitInlineAccess) {
        GPRReg scratch2 = r->scratch[1];
        _Static_assert(ContiguousShape - Int32Shape == 4, "one bit apart");
        if (!VirtualRegister_isConstant(property))
            JumpList_append(masm, &notInlineAccess, branchIfNotInt32(masm, propertyGPR));
        load8_mr(masm, (Address){ base, offsetof(JSCell, indexingTypeAndMisc) }, scratch);
        and32_ir(masm, imm(IndexingShapeMask), scratch);
        sub32_ir(masm, imm(Int32Shape), scratch);
        JumpList_append(masm, &notInlineAccess, branchTest32_cri(masm, NonZero, scratch, imm(~4)));
        load64_mr(masm, (Address){ base, offsetof(JSObject, butterfly) }, scratch);
        zeroExtend32ToWord_rr(masm, propertyGPR, scratch2);
        JumpList_append(masm, &notInlineAccess, branch32_crm(masm, AboveOrEqual, scratch2, (Address){ scratch, -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, publicLength) }));
        load64_xr(masm, (BaseIndex){ .base = scratch, .index = scratch2, .scale = TimesEight }, scratch2);
        JumpList_append(masm, &notInlineAccess, branchIfEmpty(masm, scratch2));
        move_rr(masm, scratch2, r->resultGPR);
        inlineAccessDone = MacroAssembler_jump(masm);
        JIT_linkList(jit, &notInlineAccess);
    }
    JIT_generateDataICFastPath(jit, index, r->cache.propertyCacheGPR);
    if (emitInlineAccess)
        JIT_link(jit, inlineAccessDone);
    addEmptySlowCase(jit);
    if (type != AccessType_GetPrivateName)
        JIT_resetSP(jit);
    finishValue(jit, i, r->resultGPR, profileOperand);
}
EMIT(get_by_val) { emitGetByVal(jit, i, AccessType_GetByVal, OPERAND(2), true, 3); }
EMIT(get_by_val_with_this) { emitGetByVal(jit, i, AccessType_GetByValWithThis, OPERAND(3), true, 4); }
EMIT(get_private_name) { emitGetByVal(jit, i, AccessType_GetPrivateName, OPERAND(2), false, 3); }
EMIT(in_by_val) { emitGetByVal(jit, i, AccessType_InByVal, OPERAND(2), true, -1); }
EMIT(has_private_name) { emitGetByVal(jit, i, AccessType_HasPrivateName, OPERAND(2), false, -1); }
EMIT(has_private_brand) { emitGetByVal(jit, i, AccessType_HasPrivateBrand, OPERAND(2), false, -1); }
SLOW_BY_HANDLER(get_by_val) SLOW_BY_HANDLER(get_by_val_with_this) SLOW_BY_HANDLER(get_private_name) SLOW_BY_HANDLER(in_by_val) SLOW_BY_HANDLER(has_private_name) SLOW_BY_HANDLER(has_private_brand)

static void emitPutByVal(JIT *jit, const JSInstruction *i, AccessType type, bool hasProfile)
{
    const BaselineICRegisters *r = &baselineICRegisters[type];
    GPRReg base = r->cache.baseGPR;
    JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(0), base }, { OPERAND(1), r->cache.extraGPR }, { OPERAND(2), r->cache.valueGPR } });
    uint32_t index = hasProfile ? addCacheByVal(jit, type, OPERAND(1)) : addCache(jit, type, (CacheableIdentifier){ 0 });
    if (hasProfile)
        JIT_materializePointerIntoMetadata(jit, i, 0, r->cache.arrayProfileGPR);
    jumpSlowCaseIfNotJSCell(jit, base, OPERAND(0));
    if (hasProfile)
        emitArrayProfile(jit, base, r->cache.arrayProfileGPR, r->scratch[0]);
    JIT_generateDataICFastPath(jit, index, r->cache.propertyCacheGPR);
    if (hasProfile)
        JIT_resetSP(jit);
    addEmptySlowCase(jit);
    emitWriteBarrier(jit, OPERAND(0), 0, ShouldFilterBase);
    JIT_setFastPathResumePoint(jit);
}
EMIT(put_by_val) { emitPutByVal(jit, i, OPERAND(3) ? AccessType_PutByValStrict : AccessType_PutByValSloppy, true); }
EMIT(put_by_val_direct) { emitPutByVal(jit, i, OPERAND(3) ? AccessType_PutByValDirectStrict : AccessType_PutByValDirectSloppy, true); }
EMIT(put_private_name) { emitPutByVal(jit, i, OPERAND(3) == PrivateFieldPutKind_Define ? AccessType_DefinePrivateNameByVal : AccessType_SetPrivateNameByVal, false); }
SLOW_BY_HANDLER(put_by_val) SLOW_BY_HANDLER(put_by_val_direct) SLOW_BY_HANDLER(put_private_name)

static void emitPrivateBrand(JIT *jit, const JSInstruction *i, AccessType type)
{
    const BaselineICRegisters *r = &baselineICRegisters[type];
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), r->cache.baseGPR }, { OPERAND(1), r->cache.extraGPR } });
    uint32_t index = addCache(jit, type, (CacheableIdentifier){ 0 });
    jumpSlowCaseIfNotJSCell(jit, r->cache.baseGPR, OPERAND(0));
    JIT_generateDataICFastPath(jit, index, r->cache.propertyCacheGPR);
    addEmptySlowCase(jit);
}
EMIT(check_private_brand) { emitPrivateBrand(jit, i, AccessType_CheckPrivateBrand); }
EMIT(set_private_brand)
{
    emitPrivateBrand(jit, i, AccessType_SetPrivateBrand);
    emitWriteBarrier(jit, OPERAND(0), 0, ShouldFilterBase);
}
SLOW_BY_HANDLER(check_private_brand) SLOW_BY_HANDLER(set_private_brand)

EMIT(in_by_id)
{
    const BaselineICRegisters *r = &baselineICRegisters[AccessType_InById];
    JIT_emitGetVirtualRegister(jit, OPERAND(1), r->cache.baseGPR);
    uint32_t index = addCache(jit, AccessType_InById, identifierAt(jit, OPERAND(2)));
    jumpSlowCaseIfNotJSCell(jit, r->cache.baseGPR, OPERAND(1));
    JIT_generateDataICFastPath(jit, index, r->cache.propertyCacheGPR);
    addEmptySlowCase(jit);
    JIT_resetSP(jit);
    finishValue(jit, i, r->resultGPR, -1);
}
SLOW_BY_HANDLER(in_by_id)

static void emitDelete(JIT *jit, const JSInstruction *i, AccessType type, bool byVal)
{
    const BaselineICRegisters *r = &baselineICRegisters[type];
    if (byVal)
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), r->cache.baseGPR }, { OPERAND(2), r->cache.extraGPR } });
    else
        JIT_emitGetVirtualRegister(jit, OPERAND(1), r->cache.baseGPR);
    uint32_t index = addCache(jit, type, byVal ? (CacheableIdentifier){ 0 } : identifierAt(jit, OPERAND(2)));
    jumpSlowCaseIfNotJSCell(jit, r->cache.baseGPR, OPERAND(1));
    JIT_generateDataICFastPath(jit, index, r->cache.propertyCacheGPR);
    addEmptySlowCase(jit);
    JIT_setFastPathResumePoint(jit);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), r->scratch[0]);
    boxBoolean(jit->masm, r->resultGPR, r->resultGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), r->resultGPR);
    emitWriteBarrierWith(jit, r->scratch[0], regT0, true);
}
EMIT(del_by_id) { emitDelete(jit, i, OPERAND(3) ? AccessType_DeleteByIdStrict : AccessType_DeleteByIdSloppy, false); }
EMIT(del_by_val) { emitDelete(jit, i, OPERAND(3) ? AccessType_DeleteByValStrict : AccessType_DeleteByValSloppy, true); }
SLOW_BY_HANDLER(del_by_id) SLOW_BY_HANDLER(del_by_val)

static void emitPutAccessorById(JIT *jit, const JSInstruction *i, bool isGetter)
{
    JSAtom uid = jit->unlinkedCodeBlock->identifiers[OPERAND(1)];
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), regT0 }, { OPERAND(3), regT1 } });
    if (isGetter)
        JIT_callOperation(jit, operationPutGetterById, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argumentImm(uid), JIT_argumentImm(OPERAND(2)), JIT_argument(regT1));
    else
        JIT_callOperation(jit, operationPutSetterById, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argumentImm(uid), JIT_argumentImm(OPERAND(2)), JIT_argument(regT1));
}
EMIT(put_getter_by_id) { emitPutAccessorById(jit, i, true); }
EMIT(put_setter_by_id) { emitPutAccessorById(jit, i, false); }
EMIT(put_getter_setter_by_id)
{
    JSAtom uid = jit->unlinkedCodeBlock->identifiers[OPERAND(1)];
    JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(0), regT0 }, { OPERAND(3), regT1 }, { OPERAND(4), regT2 } });
    JIT_callOperation(jit, operationPutGetterSetter, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argumentImm(uid), JIT_argumentImm(OPERAND(2)), JIT_argument(regT1), JIT_argument(regT2));
}
static void loadAccessorByVal(JIT *jit, const JSInstruction *i)
{
    JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(0), regT0 }, { OPERAND(1), regT1 }, { OPERAND(3), regT2 } });
}
EMIT(put_getter_by_val)
{
    loadAccessorByVal(jit, i);
    JIT_callOperation(jit, operationPutGetterByVal, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argument(regT1), JIT_argumentImm(OPERAND(2)), JIT_argument(regT2));
}
EMIT(put_setter_by_val)
{
    loadAccessorByVal(jit, i);
    JIT_callOperation(jit, operationPutSetterByVal, JIT_argumentGlobalObject(), JIT_argument(regT0), JIT_argument(regT1), JIT_argumentImm(OPERAND(2)), JIT_argument(regT2));
}

EMIT(get_from_arguments)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    load64_mr(jit->masm, (Address){ regT0, (int32_t)(offsetof(DirectArguments, storage) + (size_t)OPERAND(2) * sizeof(JSValue)) }, regT0);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(3), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(put_to_arguments)
{
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), regT2 }, { OPERAND(2), regT0 } });
    store64_rm(jit->masm, regT0, (Address){ regT2, (int32_t)(offsetof(DirectArguments, storage) + (size_t)OPERAND(1) * sizeof(JSValue)) });
    emitWriteBarrier(jit, OPERAND(0), OPERAND(2), ShouldFilterValue);
}

/// --- scopes
extern const uint32_t LLInt_realmScopeFieldsOffset;
SlowPathFunction slow_path_throw_strict_mode_readonly_property_write_error, slow_path_enumerator_next, slow_path_enumerator_in_by_val, slow_path_enumerator_has_own_property, slow_path_throw_static_error_from_instanceof;
/// The registers of BaselineJITRegisters::ResolveScope, GetFromScope and PutToScope. The thunks take them and serve only the interpreter and Baseline: the realm is the one of CallFrame.codeBlock.
enum { ResolveScope_metadataGPR = regT2, ResolveScope_scopeGPR = regT0, ResolveScope_bytecodeOffsetGPR = regT3, ResolveScope_scratch1GPR = regT5 };
enum { GetFromScope_metadataGPR = regT4, GetFromScope_scopeGPR = regT2, GetFromScope_bytecodeOffsetGPR = regT3, GetFromScope_scratch1GPR = regT5 };
#define PutToScope_bytecodeOffsetGPR argumentGPR2
_Static_assert((int)ResolveScope_scopeGPR == (int)returnValueGPR, "the walk through the scopes ends in the register of the result");
_Static_assert(offsetof(OpPutToScope_Metadata, operand) == offsetof(OpPutToScope_Metadata, watchpointSet) + sizeof(void *), "loaded as a pair");
#define REALM_SCOPE_FIELD(base, field) ((Address){ (base), (int32_t)(LLInt_realmScopeFieldsOffset + offsetof(RealmScopeFields, field)) })
#define RESOLVE_SCOPE(jit, i) ((const OpResolveScope_Metadata *)MetadataTable_get((jit)->profiledCodeBlock->metadata, op_resolve_scope, (uint32_t)(i)->metadataID))
#define GET_FROM_SCOPE(jit, i) ((const OpGetFromScope_Metadata *)MetadataTable_get((jit)->profiledCodeBlock->metadata, op_get_from_scope, (uint32_t)(i)->metadataID))
#define PUT_TO_SCOPE(jit, i) ((const OpPutToScope_Metadata *)MetadataTable_get((jit)->profiledCodeBlock->metadata, op_put_to_scope, (uint32_t)(i)->metadataID))
#define FOR_EACH_CHECKED_SCOPE_TYPE(V) V(GlobalVar) V(GlobalProperty) V(GlobalLexicalVar) V(GlobalVarWithVarInjectionChecks) V(GlobalPropertyWithVarInjectionChecks) V(GlobalLexicalVarWithVarInjectionChecks)
#define FOR_EACH_SCOPE_THUNK(V) FOR_EACH_CHECKED_SCOPE_TYPE(V) V(ClosureVarWithVarInjectionChecks)

typedef struct ScopeThunk { Arena arena; MacroAssembler *masm; JumpList slowCase, skipToEnd; } ScopeThunk;
static MacroAssembler *beginScopeThunk(ScopeThunk *t)
{
    *t = (ScopeThunk){ 0 };
    Arena_begin(&t->arena);
    return t->masm = MacroAssembler_new(&t->arena);
}
static ExecutableMemoryHandle *finishScopeThunk(ScopeThunk *t, VM *vm, const char *name)
{
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(t->masm, vm, Profile_ExtraCTIThunk, JITCompilationMustSucceed), name);
    Arena_end(&t->arena);
    return code;
}
static void slowCasesGoTo(ScopeThunk *t, VM *vm, ThunkGenerator *generator)
{
    JumpList_link(t->masm, &t->slowCase);
    Jump_linkThunk(t->masm, MacroAssembler_jump(t->masm), JITThunks_getByGenerator(vm, generator));
}
/// emitCTIThunkPrologue: the frame pointer of the caller stays.
static void emitCTIThunkPrologue(MacroAssembler *masm)
{
#if defined(__x86_64__) || defined(_M_X64)
    push_r(masm, callFrameRegister);
#else
    pushPair_rr(masm, callFrameRegister, linkRegister);
#endif
}
static void emitCTIThunkEpilogue(MacroAssembler *masm)
{
#if defined(__x86_64__) || defined(_M_X64)
    pop_r(masm, callFrameRegister);
#else
    popPair_rr(masm, callFrameRegister, linkRegister);
#endif
}
static Jump varInjectionHappened(MacroAssembler *masm, GPRReg globalObject, GPRReg scratch)
{
    load64_mr(masm, REALM_SCOPE_FIELD(globalObject, varInjectionWatchpointSet), scratch);
    return branch8_cmi(masm, Equal, (Address){ scratch, offsetof(WatchpointSet, state) }, imm(IsInvalidated));
}
/// What every slow thunk of a scope does in front of its operation: the frame is noted, the arguments are the realm and the instruction.
static void setRealmAndInstruction(MacroAssembler *masm, VM *vm, GPRReg bytecodeOffset, GPRReg codeBlock)
{
    store32_rm(masm, bytecodeOffset, addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
    prepareCallOperation(masm, vm);
    load64_mr(masm, addressFor(CallFrameSlot_codeBlock), codeBlock);
    load64_mr(masm, (Address){ codeBlock, offsetof(CodeBlock, globalObject) }, argumentGPR0);
    load64_mr(masm, (Address){ codeBlock, offsetof(CodeBlock, instructionsRawPointer) }, argumentGPR1);
    add64_rr(masm, bytecodeOffset, argumentGPR1);
}

ExecutableMemoryHandle *slow_op_resolve_scopeGenerator(VM *vm)
{
    ScopeThunk t;
    MacroAssembler *masm = beginScopeThunk(&t);
    emitCTIThunkPrologue(masm);
    setRealmAndInstruction(masm, vm, ResolveScope_bytecodeOffsetGPR, regT2);
    MacroAssembler_callOperation(masm, (const void *)(uintptr_t)operationResolveScopeForBaseline);
    emitCTIThunkEpilogue(masm);
    Jump_linkThunk(masm, MacroAssembler_jump(masm), JITThunks_get(vm, ThunkID_CheckException));
    return finishScopeThunk(&t, vm, "slow_op_resolve_scope");
}
static void emitResolveScope(ScopeThunk *t, ResolveType type)
{
    MacroAssembler *masm = t->masm;
    const GPRReg metadata = ResolveScope_metadataGPR, scratch = ResolveScope_scratch1GPR;
    const bool checks = ResolveType_needsVarInjectionChecks(type);
    switch (type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks:
        JIT_loadGlobalObject(masm, returnValueGPR);
        if (checks)
            JumpList_append(masm, &t->slowCase, varInjectionHappened(masm, returnValueGPR, scratch));
        load32_mr(masm, (Address){ metadata, offsetof(OpResolveScope_Metadata, globalLexicalBindingEpoch) }, scratch);
        JumpList_append(masm, &t->slowCase, branch32_cmr(masm, NotEqual, REALM_SCOPE_FIELD(returnValueGPR, globalLexicalBindingEpoch), scratch));
        break;
    case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks:
        JIT_loadGlobalObject(masm, returnValueGPR);
        if (checks)
            JumpList_append(masm, &t->slowCase, varInjectionHappened(masm, returnValueGPR, scratch));
        if (type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)
            load64_mr(masm, REALM_SCOPE_FIELD(returnValueGPR, globalLexicalEnvironment), returnValueGPR);
        break;
    case ClosureVar: case ClosureVarWithVarInjectionChecks: {
        if (checks) {
            JIT_loadGlobalObject(masm, scratch);
            JumpList_append(masm, &t->slowCase, varInjectionHappened(masm, scratch, scratch));
        }
        load32_mr(masm, (Address){ metadata, offsetof(OpResolveScope_Metadata, localScopeDepth) }, scratch);
        Label loop = MacroAssembler_label(masm);
        Jump done = branchTest32_crr(masm, Zero, scratch, scratch);
        load64_mr(masm, (Address){ returnValueGPR, offsetof(JSScope, next) }, returnValueGPR);
        sub32_ir(masm, imm(1), scratch);
        Jump_linkTo(masm, MacroAssembler_jump(masm), loop);
        Jump_link(masm, done);
        break;
    }
    case Dynamic:
        JumpList_append(masm, &t->slowCase, MacroAssembler_jump(masm));
        break;
    case ResolvedClosureVar: case ModuleVar: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks:
        RELEASE_ASSERT(!"no thunk for this type");
    }
}
static void emitGetFromScope(ScopeThunk *t, ResolveType type)
{
    MacroAssembler *masm = t->masm;
    const GPRReg metadata = GetFromScope_metadataGPR, scope = GetFromScope_scopeGPR, scratch = GetFromScope_scratch1GPR;
    const Address operand = { metadata, offsetof(OpGetFromScope_Metadata, operand) };
    const bool checks = ResolveType_needsVarInjectionChecks(type);
    switch (type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks:
        load32_mr(masm, (Address){ metadata, offsetof(OpGetFromScope_Metadata, structureID) }, scratch);
        JumpList_append(masm, &t->slowCase, branch32_cmr(masm, NotEqual, (Address){ scope, offsetof(JSCell, structureID) }, scratch));
        load64_mr(masm, operand, scratch);
#if ASSERT_ENABLED
        {
            Jump isOutOfLine = branch32_cri(masm, GreaterThanOrEqual, scratch, imm(firstOutOfLineOffset));
            breakpoint(masm);
            Jump_link(masm, isOutOfLine);
        }
#endif
        load64_mr(masm, (Address){ scope, offsetof(JSObject, butterfly) }, scope);
        neg64_r(masm, scratch);
        load64_xr(masm, (BaseIndex){ .base = scope, .index = scratch, .scale = TimesEight, .offset = (firstOutOfLineOffset - 2) * (int32_t)sizeof(JSValue) }, returnValueGPR);
        break;
    case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks: case ClosureVar: case ClosureVarWithVarInjectionChecks:
        if (checks) {
            JIT_loadGlobalObject(masm, scratch);
            JumpList_append(masm, &t->slowCase, varInjectionHappened(masm, scratch, scratch));
        }
        load64_mr(masm, operand, scratch);
        if (type == ClosureVar || type == ClosureVarWithVarInjectionChecks) {
            load64_xr(masm, (BaseIndex){ .base = scope, .index = scratch, .scale = TimesEight, .offset = offsetof(JSLexicalEnvironment, variables) }, returnValueGPR);
            break;
        }
        load64_mr(masm, (Address){ scratch, 0 }, returnValueGPR);
        if (type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)
            JumpList_append(masm, &t->slowCase, branchIfEmpty(masm, returnValueGPR));
        break;
    case Dynamic:
        JumpList_append(masm, &t->slowCase, MacroAssembler_jump(masm));
        break;
    case ResolvedClosureVar: case ModuleVar: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks:
        RELEASE_ASSERT(!"no thunk for this type");
    }
}
/// The profiled type first, then the others: another CodeBlock of the same text may have found another one.
static void emitScopeCases(ScopeThunk *t, ResolveType profiled, GPRReg typeGPR, void (*emitCode)(ScopeThunk *t, ResolveType type))
{
    static const uint8_t types[] = {
#define ONE(type) type,
        FOR_EACH_CHECKED_SCOPE_TYPE(ONE)
#undef ONE
    };
    for (int n = -1; n < (int)sizeof types; n++) {
        ResolveType type = n < 0 ? profiled : (ResolveType)types[n];
        if (n >= 0 && type == profiled)
            continue;
        Jump notCase = branch32_cri(t->masm, NotEqual, typeGPR, imm(type));
        emitCode(t, type);
        JumpList_append(t->masm, &t->skipToEnd, MacroAssembler_jump(t->masm));
        Jump_link(t->masm, notCase);
    }
    JumpList_append(t->masm, &t->slowCase, MacroAssembler_jump(t->masm));
    JumpList_link(t->masm, &t->skipToEnd);
}
static ExecutableMemoryHandle *generateOpResolveScopeThunk(VM *vm, ResolveType profiled)
{
    ScopeThunk t;
    MacroAssembler *masm = beginScopeThunk(&t);
    if (profiled == ClosureVarWithVarInjectionChecks)
        emitResolveScope(&t, profiled);
    else {
        load32_mr(masm, (Address){ ResolveScope_metadataGPR, offsetof(OpResolveScope_Metadata, resolveType) }, regT1);
        emitScopeCases(&t, profiled, regT1, emitResolveScope);
    }
    ret(masm);
    slowCasesGoTo(&t, vm, slow_op_resolve_scopeGenerator);
    return finishScopeThunk(&t, vm, "resolve_scope");
}
ExecutableMemoryHandle *slow_op_get_from_scopeGenerator(VM *vm)
{
    ScopeThunk t;
    MacroAssembler *masm = beginScopeThunk(&t);
    emitCTIThunkPrologue(masm);
    setRealmAndInstruction(masm, vm, GetFromScope_bytecodeOffsetGPR, argumentGPR1);
    sub64_ir(masm, imm(16), stackPointerRegister);
    store64_rm(masm, GetFromScope_metadataGPR, (Address){ stackPointerRegister, 0 });
    MacroAssembler_callOperation(masm, (const void *)(uintptr_t)operationGetFromScope);
    Jump exceptionCheck = emitExceptionCheck(masm, vm, InvalidReg);
    load64_mr(masm, (Address){ stackPointerRegister, 0 }, GetFromScope_metadataGPR);
    add64_ir(masm, imm(16), stackPointerRegister);
    emitCTIThunkEpilogue(masm);
    ret(masm);
    Jump_link(masm, exceptionCheck);
    add64_ir(masm, imm(16), stackPointerRegister);
    Jump_linkThunk(masm, MacroAssembler_jump(masm), JITThunks_getByGenerator(vm, popThunkStackPreservesAndHandleExceptionGenerator));
    return finishScopeThunk(&t, vm, "slow_op_get_from_scope");
}
static ExecutableMemoryHandle *generateOpGetFromScopeThunk(VM *vm, ResolveType profiled)
{
    ScopeThunk t;
    MacroAssembler *masm = beginScopeThunk(&t);
    if (profiled == ClosureVarWithVarInjectionChecks)
        emitGetFromScope(&t, profiled);
    else {
        load32_mr(masm, (Address){ GetFromScope_metadataGPR, offsetof(OpGetFromScope_Metadata, getPutInfo) }, GetFromScope_scratch1GPR);
        and32_ir(masm, imm(GetPutInfo_typeBits), GetFromScope_scratch1GPR);
        emitScopeCases(&t, profiled, GetFromScope_scratch1GPR, emitGetFromScope);
    }
    ret(masm);
    slowCasesGoTo(&t, vm, slow_op_get_from_scopeGenerator);
    return finishScopeThunk(&t, vm, "get_from_scope");
}
ExecutableMemoryHandle *slow_op_put_to_scopeGenerator(VM *vm)
{
    ScopeThunk t;
    MacroAssembler *masm = beginScopeThunk(&t);
    emitCTIThunkPrologue(masm);
    setRealmAndInstruction(masm, vm, PutToScope_bytecodeOffsetGPR, argumentGPR3);
    MacroAssembler_callOperation(masm, (const void *)(uintptr_t)operationPutToScope);
    emitCTIThunkEpilogue(masm);
    Jump_linkThunk(masm, MacroAssembler_jump(masm), JITThunks_get(vm, ThunkID_CheckException));
    return finishScopeThunk(&t, vm, "slow_op_put_to_scope");
}
#define ONE(type) \
    ExecutableMemoryHandle *op_resolve_scope_##type##Generator(VM *vm) { return generateOpResolveScopeThunk(vm, type); } \
    ExecutableMemoryHandle *op_get_from_scope_##type##Generator(VM *vm) { return generateOpGetFromScopeThunk(vm, type); }
FOR_EACH_SCOPE_THUNK(ONE)
#undef ONE
/// A type without a thunk of its own takes the one of GlobalVar, which asks for every type and sends Dynamic and the unresolved ones the slow way.
static const void *scopeThunk(VM *vm, ResolveType type, bool isGet)
{
    ThunkGenerator *generator = isGet ? op_get_from_scope_GlobalVarGenerator : op_resolve_scope_GlobalVarGenerator;
    switch (type) {
#define ONE(name) case name: generator = isGet ? op_get_from_scope_##name##Generator : op_resolve_scope_##name##Generator; break;
    FOR_EACH_SCOPE_THUNK(ONE)
#undef ONE
    case ClosureVar: case ResolvedClosureVar: case ModuleVar: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic: break;
    }
    return JITThunks_getByGenerator(vm, generator);
}

EMIT(resolve_scope)
{
    MacroAssembler *masm = jit->masm;
    const ResolveType profiled = (ResolveType)__atomic_load_n(&RESOLVE_SCOPE(jit, i)->resolveType, __ATOMIC_RELAXED);
    const Address type = JIT_metadataAddress(jit, i, offsetof(OpResolveScope_Metadata, resolveType));
    const GPRReg scratch = ResolveScope_scratch1GPR;
    switch (profiled) {
    case ModuleVar:
        load64_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpResolveScope_Metadata, lexicalEnvironment)), returnValueGPR);
        break;
    case ClosureVar: {
        JIT_emitGetVirtualRegister(jit, OPERAND(1), ResolveScope_scopeGPR);
        const uint32_t localScopeDepth = RESOLVE_SCOPE(jit, i)->localScopeDepth;
        if (localScopeDepth < 8) {
            for (uint32_t n = 0; n < localScopeDepth; n++)
                load64_mr(masm, (Address){ returnValueGPR, offsetof(JSScope, next) }, returnValueGPR);
            break;
        }
        load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpResolveScope_Metadata, localScopeDepth)), scratch);
        Label loop = MacroAssembler_label(masm);
        load64_mr(masm, (Address){ returnValueGPR, offsetof(JSScope, next) }, returnValueGPR);
        Jump_linkTo(masm, branchSub32_cir(masm, NonZero, imm(1), scratch), loop);
        break;
    }
    case GlobalProperty:
        JIT_addSlowCase(jit, branch32_cmi(masm, NotEqual, type, imm(profiled)));
        JIT_loadGlobalObject(masm, returnValueGPR);
        load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpResolveScope_Metadata, globalLexicalBindingEpoch)), scratch);
        JIT_addSlowCase(jit, branch32_cmr(masm, NotEqual, REALM_SCOPE_FIELD(returnValueGPR, globalLexicalBindingEpoch), scratch));
        break;
    case GlobalVar: case GlobalLexicalVar:
        JIT_addSlowCase(jit, branch32_cmi(masm, NotEqual, type, imm(profiled)));
        JIT_loadGlobalObject(masm, returnValueGPR);
        if (profiled == GlobalLexicalVar)
            load64_mr(masm, REALM_SCOPE_FIELD(returnValueGPR, globalLexicalEnvironment), returnValueGPR);
        break;
    case ResolvedClosureVar: case GlobalPropertyWithVarInjectionChecks: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVarWithVarInjectionChecks: case ClosureVarWithVarInjectionChecks:
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic:
        JIT_emitGetVirtualRegister(jit, OPERAND(1), ResolveScope_scopeGPR);
        JIT_materializePointerIntoMetadata(jit, i, 0, ResolveScope_metadataGPR);
        move_ir(masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), ResolveScope_bytecodeOffsetGPR);
        JIT_nearCallThunk(jit, scopeThunk(jit->vm, profiled, false));
        break;
    }
    JIT_setFastPathResumePoint(jit);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);
}
EMIT_SLOW(resolve_scope)
{
    JIT_linkAllSlowCases(jit);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), ResolveScope_scopeGPR);
    JIT_materializePointerIntoMetadata(jit, i, 0, ResolveScope_metadataGPR);
    move_ir(jit->masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), ResolveScope_bytecodeOffsetGPR);
    JIT_nearCallThunk(jit, scopeThunk(jit->vm, (ResolveType)RESOLVE_SCOPE(jit, i)->resolveType, false));
}

EMIT(get_from_scope)
{
    MacroAssembler *masm = jit->masm;
    const ResolveType profiled = (ResolveType)(GET_FROM_SCOPE(jit, i)->getPutInfo & GetPutInfo_typeBits);
    const Address operand = JIT_metadataAddress(jit, i, offsetof(OpGetFromScope_Metadata, operand));
    const GPRReg scope = GetFromScope_scopeGPR, scratch = GetFromScope_scratch1GPR;
    if (profiled != GlobalVar && profiled != GlobalLexicalVar)
        JIT_emitGetVirtualRegister(jit, OPERAND(1), scope);
    if (profiled == GlobalProperty || profiled == GlobalVar || profiled == GlobalLexicalVar) {
        load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpGetFromScope_Metadata, getPutInfo)), scratch);
        and32_ir(masm, imm(GetPutInfo_typeBits), scratch);
        JIT_addSlowCase(jit, branch32_cri(masm, NotEqual, scratch, imm(profiled)));
    }
    switch (profiled) {
    case ClosureVar:
        load64_mr(masm, operand, scratch);
        load64_xr(masm, (BaseIndex){ .base = scope, .index = scratch, .scale = TimesEight, .offset = offsetof(JSLexicalEnvironment, variables) }, returnValueGPR);
        break;
    case GlobalProperty:
        load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpGetFromScope_Metadata, structureID)), scratch);
        JIT_addSlowCase(jit, branch32_cmr(masm, NotEqual, (Address){ scope, offsetof(JSCell, structureID) }, scratch));
        load64_mr(masm, operand, scratch);
        load64_mr(masm, (Address){ scope, offsetof(JSObject, butterfly) }, scope);
        neg64_r(masm, scratch);
        load64_xr(masm, (BaseIndex){ .base = scope, .index = scratch, .scale = TimesEight, .offset = (firstOutOfLineOffset - 2) * (int32_t)sizeof(JSValue) }, returnValueGPR);
        break;
    case GlobalVar: case GlobalLexicalVar:
        load64_mr(masm, operand, scratch);
        load64_mr(masm, (Address){ scratch, 0 }, returnValueGPR);
        if (profiled == GlobalLexicalVar)
            JIT_addSlowCase(jit, branchIfEmpty(masm, returnValueGPR));
        break;
    case ResolvedClosureVar: case ModuleVar: case GlobalPropertyWithVarInjectionChecks: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVarWithVarInjectionChecks:
    case ClosureVarWithVarInjectionChecks: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic:
        JIT_materializePointerIntoMetadata(jit, i, 0, GetFromScope_metadataGPR);
        move_ir(masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), GetFromScope_bytecodeOffsetGPR);
        JIT_nearCallThunk(jit, scopeThunk(jit->vm, profiled, true));
        break;
    }
    finishValue(jit, i, returnValueGPR, 6);
}
EMIT_SLOW(get_from_scope)
{
    JIT_linkAllSlowCases(jit);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), GetFromScope_scopeGPR);
    JIT_materializePointerIntoMetadata(jit, i, 0, GetFromScope_metadataGPR);
    move_ir(jit->masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), GetFromScope_bytecodeOffsetGPR);
    JIT_nearCallThunk(jit, scopeThunk(jit->vm, (ResolveType)(GET_FROM_SCOPE(jit, i)->getPutInfo & GetPutInfo_typeBits), true));
}

static void emitVarInjectionCheck(JIT *jit, bool needsVarInjectionChecks, GPRReg scratch)
{
    if (!needsVarInjectionChecks)
        return;
    JIT_loadGlobalObject(jit->masm, scratch);
    JIT_addSlowCase(jit, varInjectionHappened(jit->masm, scratch, scratch));
}
static void emitVarReadOnlyCheck(JIT *jit, ResolveType type, GPRReg scratch)
{
    if (type != GlobalVar && type != GlobalVarWithVarInjectionChecks)
        return;
    JIT_loadGlobalObject(jit->masm, scratch);
    load64_mr(jit->masm, REALM_SCOPE_FIELD(scratch, varReadOnlyWatchpointSet), scratch);
    JIT_addSlowCase(jit, branch8_cmi(jit->masm, Equal, (Address){ scratch, offsetof(WatchpointSet, state) }, imm(IsInvalidated)));
}
static void emitNotifyWriteWatchpoint(JIT *jit, GPRReg setThenScratch)
{
    Jump ok = branchTest64_crr(jit->masm, Zero, setThenScratch, setThenScratch);
    JumpList isStillValid = branchIfInlineWatchpointSetIsStillValid(jit->masm, setThenScratch);
    JIT_addSlowCases(jit, &isStillValid);
    JIT_link(jit, ok);
}
static void loadWatchpointSetAndOperand(JIT *jit, const JSInstruction *i, GPRReg set, GPRReg operand)
{
    const Address address = JIT_metadataAddress(jit, i, offsetof(OpPutToScope_Metadata, watchpointSet));
#if defined(__x86_64__) || defined(_M_X64)
    load64_mr(jit->masm, address, set);
    load64_mr(jit->masm, (Address){ address.base, address.offset + 8 }, operand);
#else
    loadPair64_mrr(jit->masm, address, set, operand);
#endif
}
/// The owner is what the fast way has stored into. The scope operand can be the global object still, when the place was linked to a name declared after the scope had been looked up. The value is in regT0.
static void emitGlobalWriteBarrier(JIT *jit, ResolveType type)
{
    MacroAssembler *masm = jit->masm;
    const Jump valueNotCell = branchIfNotCell(masm, regT0);
    JIT_loadGlobalObject(masm, argumentGPR1);
    if (type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)
        load64_mr(masm, REALM_SCOPE_FIELD(argumentGPR1, globalLexicalEnvironment), argumentGPR1);
    else
        load64_mr(masm, REALM_SCOPE_FIELD(argumentGPR1, globalObject), argumentGPR1);
    emitWriteBarrierWith(jit, argumentGPR1, argumentGPR1 == regT2 ? regT0 : regT2, false);
    JIT_link(jit, valueNotCell);
}
static void emitPutToScope(JIT *jit, const JSInstruction *i, ResolveType type)
{
    MacroAssembler *masm = jit->masm;
    const InitializationMode mode = (InitializationMode)((uint32_t)(OPERAND(3) & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift);
    const bool checks = ResolveType_needsVarInjectionChecks(type);
    switch (type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks:
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(2), regT0 }, { OPERAND(0), regT2 } });
        load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpPutToScope_Metadata, structureID)), regT3);
        JIT_addSlowCase(jit, branch32_cmr(masm, NotEqual, (Address){ regT2, offsetof(JSCell, structureID) }, regT3));
        load64_mr(masm, (Address){ regT2, offsetof(JSObject, butterfly) }, regT4);
        load64_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpPutToScope_Metadata, operand)), regT3);
        neg64_r(masm, regT3);
        store64_rx(masm, regT0, (BaseIndex){ .base = regT4, .index = regT3, .scale = TimesEight, .offset = (firstOutOfLineOffset - 2) * (int32_t)sizeof(JSValue) });
        break;
    case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks:
        JIT_emitGetVirtualRegister(jit, OPERAND(2), regT0);
        emitVarInjectionCheck(jit, checks, regT2);
        emitVarReadOnlyCheck(jit, type, regT2);
        loadWatchpointSetAndOperand(jit, i, regT3, regT2);
        if (mode != InitializationMode_Initialization && mode != InitializationMode_ConstInitialization && (type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)) {
            load64_mr(masm, (Address){ regT2, 0 }, regT1);
            JIT_addSlowCase(jit, branchIfEmpty(masm, regT1));
        }
        emitNotifyWriteWatchpoint(jit, regT3);
        store64_rm(masm, regT0, (Address){ regT2, 0 });
        emitGlobalWriteBarrier(jit, type);
        return;
    case ResolvedClosureVar: case ClosureVar: case ClosureVarWithVarInjectionChecks:
        JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(2), regT0 }, { OPERAND(0), regT1 } });
        emitVarInjectionCheck(jit, checks, regT3);
        loadWatchpointSetAndOperand(jit, i, regT3, regT2);
        emitNotifyWriteWatchpoint(jit, regT3);
        store64_rx(masm, regT0, (BaseIndex){ .base = regT1, .index = regT2, .scale = TimesEight, .offset = offsetof(JSLexicalEnvironment, variables) });
        break;
    case ModuleVar: case Dynamic:
        JIT_addSlowCase(jit, MacroAssembler_jump(masm));
        return;
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks:
        RELEASE_ASSERT(!"an unresolved name has no fast way");
    }
    emitWriteBarrier(jit, OPERAND(0), OPERAND(2), ShouldFilterValue);
}
EMIT(put_to_scope)
{
    static const uint8_t types[] = {
#define ONE(type) type,
        FOR_EACH_CHECKED_SCOPE_TYPE(ONE)
#undef ONE
    };
    MacroAssembler *masm = jit->masm;
    const ResolveType profiled = (ResolveType)(PUT_TO_SCOPE(jit, i)->getPutInfo & GetPutInfo_typeBits);
    if (profiled == ClosureVar || profiled == ResolvedClosureVar || profiled == ClosureVarWithVarInjectionChecks) {
        emitPutToScope(jit, i, profiled);
        addEmptySlowCase(jit);
        return;
    }
    JumpList skipToEnd = { 0 };
    load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpPutToScope_Metadata, getPutInfo)), regT0);
    and32_ir(masm, imm(GetPutInfo_typeBits), regT0);
    for (int n = profiled == UnresolvedProperty || profiled == UnresolvedPropertyWithVarInjectionChecks ? 0 : -1; n < (int)sizeof types; n++) {
        const ResolveType type = n < 0 ? profiled : (ResolveType)types[n];
        if (n >= 0 && type == profiled)
            continue;
        Jump notCase = branch32_cri(masm, NotEqual, regT0, imm(type));
        emitPutToScope(jit, i, type);
        JumpList_append(masm, &skipToEnd, MacroAssembler_jump(masm));
        JIT_link(jit, notCase);
    }
    JIT_addSlowCase(jit, MacroAssembler_jump(masm));
    JIT_linkList(jit, &skipToEnd);
}
EMIT_SLOW(put_to_scope)
{
    JIT_linkAllSlowCases(jit);
    if ((PUT_TO_SCOPE(jit, i)->getPutInfo & GetPutInfo_typeBits) == ModuleVar) {
        JITSlowPathCall_call(jit->masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), slow_path_throw_strict_mode_readonly_property_write_error);
        return;
    }
    move_ir(jit->masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), PutToScope_bytecodeOffsetGPR);
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, slow_op_put_to_scopeGenerator));
}

/// --- for (name in object)
#define ENUMERATOR(field) offsetof(JSPropertyNameEnumerator, field)
static Address enumeratorMetadata(JIT *jit, const JSInstruction *i) { return JIT_metadataAddress(jit, i, offsetof(OpEnumerator_Metadata, enumeratorMetadata)); }
static void callSlowPath(JIT *jit, SlowPathFunction *function) { JITSlowPathCall_call(jit->masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), function); }
static void rememberMode(JIT *jit, const JSInstruction *i, GPRReg mode, GPRReg scratch)
{
    load8_mr(jit->masm, enumeratorMetadata(jit, i), scratch);
    or32_rr(jit->masm, mode, scratch);
    store8_rm(jit->masm, scratch, enumeratorMetadata(jit, i));
}
EMIT(enumerator_next)
{
    MacroAssembler *masm = jit->masm;
    const OpEnumerator_Metadata *metadata = MetadataTable_get(jit->profiledCodeBlock->metadata, op_enumerator_next, (uint32_t)i->metadataID);
    JumpList done = { 0 }, operationCases = { 0 };
    if (__atomic_load_n(&metadata->enumeratorMetadata, __ATOMIC_RELAXED) & JSPropertyNameEnumerator_OwnStructureMode) {
        const GPRReg mode = regT0, index = regT1, base = regT2, enumerator = regT3, scratch = regT4;
        const int32_t otherModes = JSPropertyNameEnumerator_IndexedMode | JSPropertyNameEnumerator_GenericMode;
        JIT_emitGetVirtualRegister(jit, OPERAND(4), enumerator);
        JumpList_append(masm, &operationCases, branchTest32_cmi(masm, NonZero, (Address){ enumerator, ENUMERATOR(flags) }, imm(otherModes)));
        JIT_emitGetVirtualRegister(jit, OPERAND(3), base);
        load8_mr(masm, enumeratorMetadata(jit, i), scratch);
        or32_ir(masm, imm(JSPropertyNameEnumerator_OwnStructureMode), scratch);
        store8_rm(masm, scratch, enumeratorMetadata(jit, i));
        load32_mr(masm, (Address){ enumerator, ENUMERATOR(cachedStructureIDForNames) }, index);
        JumpList_append(masm, &operationCases, branch32_crm(masm, NotEqual, index, (Address){ base, offsetof(JSCell, structureID) }));
        JIT_emitGetVirtualRegister(jit, OPERAND(1), mode);
        JIT_emitGetVirtualRegister(jit, OPERAND(2), index);
        Jump notInit = branchTest32_crr(masm, Zero, mode, mode);
        add64_ir(masm, imm(1), index);
        JIT_emitPutVirtualRegister(jit, OPERAND(2), index);
        JIT_link(jit, notInit);
        move_ir(masm, imm((int64_t)JSValue_fromInt32(JSPropertyNameEnumerator_OwnStructureMode)), scratch);
        store64_rm(masm, scratch, addressFor(OPERAND(1)));
        Jump outOfBounds = branch32_crm(masm, AboveOrEqual, index, (Address){ enumerator, ENUMERATOR(endStructurePropertyIndex) });
        load64_mr(masm, (Address){ enumerator, ENUMERATOR(cachedPropertyNamesVector) }, enumerator);
        zeroExtend32ToWord_rr(masm, index, index);
        load64_xr(masm, (BaseIndex){ .base = enumerator, .index = index, .scale = TimesEight }, enumerator);
        JIT_emitPutVirtualRegister(jit, OPERAND(0), enumerator);
        JumpList_append(masm, &done, MacroAssembler_jump(masm));
        JIT_link(jit, outOfBounds);
        move_ir(masm, imm((int64_t)JSValue_fromCell(VM_texts(jit->vm)->smallStrings.sentinelString)), scratch);
        store64_rm(masm, scratch, addressFor(OPERAND(0)));
        JumpList_append(masm, &done, MacroAssembler_jump(masm));
    }
    JIT_linkList(jit, &operationCases);
    callSlowPath(jit, slow_path_enumerator_next);
    JIT_linkList(jit, &done);
}
static void emitEnumeratorHasProperty(JIT *jit, const JSInstruction *i, SlowPathFunction *generalCase)
{
    MacroAssembler *masm = jit->masm;
    JumpList slowCases = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(2), regT0);
    rememberMode(jit, i, regT0, regT1);
    JumpList_append(masm, &slowCases, branchTest32_cri(masm, Zero, regT0, imm(JSPropertyNameEnumerator_OwnStructureMode)));
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList_append(masm, &slowCases, branchIfNotCell(masm, regT0));
    JIT_emitGetVirtualRegister(jit, OPERAND(5), regT1);
    load32_mr(masm, (Address){ regT0, offsetof(JSCell, structureID) }, regT0);
    JumpList_append(masm, &slowCases, branch32_crm(masm, NotEqual, regT0, (Address){ regT1, ENUMERATOR(cachedStructureIDForNames) }));
    move_ir(masm, imm((int64_t)ValueTrue), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    Jump done = MacroAssembler_jump(masm);
    JIT_linkList(jit, &slowCases);
    callSlowPath(jit, generalCase);
    JIT_link(jit, done);
}
EMIT(enumerator_in_by_val) { emitEnumeratorHasProperty(jit, i, slow_path_enumerator_in_by_val); }
EMIT(enumerator_has_own_property) { emitEnumeratorHasProperty(jit, i, slow_path_enumerator_has_own_property); }

enum { NotOwnStructureModes = JSPropertyNameEnumerator_IndexedMode | JSPropertyNameEnumerator_GenericMode };
/// For a name behind the inline ones: `index` becomes the distance in words, negative. The answer is the address of the butterfly, which the caller loads into `enumerator`.
static Address outOfLinePlaceOfName(MacroAssembler *masm, GPRReg base, GPRReg enumerator, GPRReg index, BaseIndex *place)
{
    const Address inlineCapacity = { enumerator, ENUMERATOR(cachedInlineCapacity) };
    sub32_mr(masm, inlineCapacity, index);
    neg32_r(masm, index);
    signExtend32To64_rr(masm, index, index);
    *place = (BaseIndex){ .base = enumerator, .index = index, .scale = TimesEight, .offset = -2 * (int32_t)sizeof(JSValue) };
    return (Address){ base, offsetof(JSObject, butterfly) };
}
/// A name that the enumerator has seen lies where its number says as long as the structure is the same. All else goes the way of base[name], or of base[index] for elements.
static void beginEnumeratorAccess(JIT *jit, const JSInstruction *i, const BaselineICRegisters *r)
{
    JIT_materializePointerIntoMetadata(jit, i, offsetof(OpEnumerator_Metadata, arrayProfile), r->cache.arrayProfileGPR);
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, r->cache.baseGPR));
}
static void replaceNameByIndex(JIT *jit, const BaselineICRegisters *r, GPRReg mode, VirtualRegister index)
{
    MacroAssembler *masm = jit->masm;
    Jump isNotIndexed = branchTest32_cri(masm, Zero, mode, imm(JSPropertyNameEnumerator_IndexedMode));
    JIT_emitGetVirtualRegister(jit, index, r->cache.extraGPR);
    JIT_link(jit, isNotIndexed);
    emitArrayProfile(jit, r->cache.baseGPR, r->cache.arrayProfileGPR, r->scratch[0]);
}
EMIT(enumerator_get_by_val)
{
    MacroAssembler *masm = jit->masm;
    const BaselineICRegisters *r = &baselineICRegisters[AccessType_GetByVal];
    const GPRReg base = r->cache.baseGPR, scratch1 = r->scratch[0], scratch2 = r->scratch[1], mode = r->scratch[2];
    JumpList doneCases = { 0 };
    JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(1), base }, { OPERAND(2), mode }, { OPERAND(3), r->cache.extraGPR } });
    rememberMode(jit, i, mode, scratch2);
    const uint32_t cache = addCache(jit, AccessType_GetByVal, (CacheableIdentifier){ 0 });
    beginEnumeratorAccess(jit, i, r);
    Jump isNotOwnStructureMode = branchTest32_cri(masm, NonZero, mode, imm(NotOwnStructureModes));

    JIT_emitGetVirtualRegister(jit, OPERAND(5), scratch1);
    load32_mr(masm, (Address){ base, offsetof(JSCell, structureID) }, scratch2);
    Jump structureMismatch = branch32_crm(masm, NotEqual, scratch2, (Address){ scratch1, ENUMERATOR(cachedStructureIDForNamesAndOffsets) });
    JIT_emitGetVirtualRegister(jit, OPERAND(4), scratch2);
    Jump outOfLineAccess = branch32_crm(masm, AboveOrEqual, scratch2, (Address){ scratch1, ENUMERATOR(cachedInlineCapacity) });
    signExtend32To64_rr(masm, scratch2, scratch2);
    load64_xr(masm, (BaseIndex){ .base = base, .index = scratch2, .scale = TimesEight, .offset = sizeof(JSObject) }, r->resultGPR);
    JumpList_append(masm, &doneCases, MacroAssembler_jump(masm));

    JIT_link(jit, outOfLineAccess);
    BaseIndex place;
    load64_mr(masm, outOfLinePlaceOfName(masm, base, scratch1, scratch2, &place), scratch1);
    load64_xr(masm, place, r->resultGPR);
    JumpList_append(masm, &doneCases, MacroAssembler_jump(masm));

    JIT_link(jit, structureMismatch);
    store8_im(masm, imm(JSPropertyNameEnumerator_HasSeenOwnStructureModeStructureMismatch), enumeratorMetadata(jit, i));
    JIT_link(jit, isNotOwnStructureMode);
    replaceNameByIndex(jit, r, mode, OPERAND(4));
    JIT_generateDataICFastPath(jit, cache, r->cache.propertyCacheGPR);
    JIT_resetSP(jit);
    addEmptySlowCase(jit);
    JIT_linkList(jit, &doneCases);
    finishValue(jit, i, r->resultGPR, 6);
}
SLOW_BY_HANDLER(enumerator_get_by_val)
EMIT(enumerator_put_by_val)
{
    MacroAssembler *masm = jit->masm;
    const AccessType type = OPERAND(6) ? AccessType_PutByValStrict : AccessType_PutByValSloppy;
    const BaselineICRegisters *r = &baselineICRegisters[type];
    const GPRReg base = r->cache.baseGPR, value = r->cache.valueGPR, scratch1 = r->scratch[0], mode = r->scratch[1], scratch2 = mode;
    JumpList doneCases = { 0 }, structureMismatch = { 0 };
    JIT_emitGetVirtualRegisters(jit, 3, (OperandLoad[]){ { OPERAND(0), base }, { OPERAND(5), value }, { OPERAND(2), r->cache.extraGPR } });
    JIT_emitGetVirtualRegister(jit, OPERAND(1), mode);
    rememberMode(jit, i, mode, scratch1);
    const uint32_t cache = addCache(jit, type, (CacheableIdentifier){ 0 });
    beginEnumeratorAccess(jit, i, r);
    Jump isNotOwnStructureMode = branchTest32_cri(masm, NonZero, mode, imm(NotOwnStructureModes));

    JIT_emitGetVirtualRegister(jit, OPERAND(4), scratch1);
    load32_mr(masm, (Address){ base, offsetof(JSCell, structureID) }, scratch2);
    JumpList_append(masm, &structureMismatch, branch32_crm(masm, NotEqual, scratch2, (Address){ scratch1, ENUMERATOR(cachedStructureIDForNamesAndOffsets) }));
    emitNonNullDecodeZeroExtendedStructureID(masm, scratch2, scratch2);
    JumpList_append(masm, &structureMismatch, branchTest32_cmi(masm, NonZero, (Address){ scratch2, offsetof(Structure, bitField) }, imm(Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_isWatchingReplacement)));
    JIT_emitGetVirtualRegister(jit, OPERAND(3), scratch2);
    Jump outOfLineAccess = branch32_crm(masm, AboveOrEqual, scratch2, (Address){ scratch1, ENUMERATOR(cachedInlineCapacity) });
    signExtend32To64_rr(masm, scratch2, scratch2);
    store64_rx(masm, value, (BaseIndex){ .base = base, .index = scratch2, .scale = TimesEight, .offset = sizeof(JSObject) });
    JumpList_append(masm, &doneCases, MacroAssembler_jump(masm));

    JIT_link(jit, outOfLineAccess);
    BaseIndex place;
    load64_mr(masm, outOfLinePlaceOfName(masm, base, scratch1, scratch2, &place), scratch1);
    store64_rx(masm, value, place);
    JumpList_append(masm, &doneCases, MacroAssembler_jump(masm));

    _Static_assert(JSPropertyNameEnumerator_IndexedMode == nukedStructureIDBit, "behind a mismatch the register holds a structure or its id, and neither has this bit");
    JIT_linkList(jit, &structureMismatch);
    store8_im(masm, imm(JSPropertyNameEnumerator_HasSeenOwnStructureModeStructureMismatch), enumeratorMetadata(jit, i));
    JIT_link(jit, isNotOwnStructureMode);
    replaceNameByIndex(jit, r, mode, OPERAND(3));
    JIT_generateDataICFastPath(jit, cache, r->cache.propertyCacheGPR);
    JIT_resetSP(jit);
    addEmptySlowCase(jit);
    JIT_linkList(jit, &doneCases);
    emitWriteBarrier(jit, OPERAND(0), 0, ShouldFilterBase);
    JIT_setFastPathResumePoint(jit);
}
SLOW_BY_HANDLER(enumerator_put_by_val)

/// --- value instanceof constructor, in three steps with a cache each
#define INSTANCEOF_REGISTERS const BaselineICRegisters *get = &baselineICRegisters[AccessType_GetById], *test = &baselineICRegisters[AccessType_InstanceOf]; \
    const GPRReg value = test->cache.baseGPR, prototype = test->cache.extraGPR, globalObject = test->cache.propertyCacheGPR, constructor = test->scratch[0], hasInstance = prototype
static void emitGetByIdOfStep(JIT *jit, const BaselineICRegisters *get, JSAtom name, const NotCells *notCells, int32_t profile)
{
    uint32_t cache = addCache(jit, AccessType_GetById, CacheableIdentifier_fromAtom(name));
    jit->unlinkedPropertyInlineCaches.data[cache].preconfiguredCacheType = CacheType_GetByIdSelf;
    getByIdInlineAccess(jit, get, CacheType_GetByIdSelf);
    endInlineAccess(jit, cache, notCells);
    JIT_resetSP(jit);
    JIT_advanceToNextCheckpoint(jit);
    JIT_emitValueProfilingSite(jit, (uint32_t)profile, get->resultGPR);
}
/// The way behind a miss of the inline access: the handlers, and back.
static void emitSlowGetByIdOfStep(JIT *jit)
{
    const uint32_t index = cacheOfThisInstruction(jit);
    JIT_linkSlowCase(jit);
    emitDataICHandlerDispatch(jit, baselineICRegisters[AccessType_GetById].cache.propertyCacheGPR);
    Jump_linkTo(jit->masm, MacroAssembler_jump(jit->masm), jit->propertyInlineCacheDoneLabels.data[index]);
}
EMIT(instanceof)
{
    MacroAssembler *masm = jit->masm;
    INSTANCEOF_REGISTERS;
    JumpList falseCases = { 0 };

    JIT_emitGetVirtualRegister(jit, OPERAND(2), get->cache.baseGPR);
    NotCells notObject = { .count = 2 };
    notObject.jumps[0] = branchIfNotCell(masm, get->cache.baseGPR);
    notObject.jumps[1] = branchIfNotObject(masm, get->cache.baseGPR);
    emitGetByIdOfStep(jit, get, JS_ATOM_Symbol_hasInstance, &notObject, OPERAND(4));

    move_rr(masm, get->resultGPR, hasInstance);
    JIT_loadGlobalObject(masm, globalObject);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), value);
    JIT_emitGetVirtualRegister(jit, OPERAND(2), constructor);
    NotCells isCustom = { .count = 2 };
    isCustom.jumps[0] = branch64_crm(masm, NotEqual, hasInstance, (Address){ globalObject, (int32_t)(LLInt_realmIterationOffset + offsetof(RealmIteration, functionProtoHasInstanceSymbolFunction)) });
    isCustom.jumps[1] = branchTest8_cmi(masm, Zero, (Address){ constructor, offsetof(JSCell, flags) }, imm(ImplementsDefaultHasInstance));
    JumpList_append(masm, &falseCases, branchIfNotCell(masm, value));
    JumpList_append(masm, &falseCases, branchIfNotObject(masm, value));
    JIT_emitGetVirtualRegister(jit, OPERAND(2), get->cache.baseGPR);
    emitGetByIdOfStep(jit, get, JS_ATOM_prototype, &isCustom, OPERAND(5));

    move_rr(masm, get->resultGPR, prototype);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), value);
    const uint32_t cache = addCache(jit, AccessType_InstanceOf, (CacheableIdentifier){ 0 });
    jumpSlowCaseIfNotJSCell(jit, value, OPERAND(1));
    JIT_addSlowCase(jit, branchIfNotCell(masm, prototype));
    JIT_generateDataICFastPath(jit, cache, test->cache.propertyCacheGPR);
    addEmptySlowCase(jit);
    JIT_setFastPathResumePoint(jit);
    Jump done = MacroAssembler_jump(masm);

    JIT_linkList(jit, &falseCases);
    move_ir(masm, imm((int64_t)ValueFalse), test->resultGPR);
    JIT_link(jit, done);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), test->resultGPR);
}
EMIT_SLOW(instanceof)
{
    MacroAssembler *masm = jit->masm;
    INSTANCEOF_REGISTERS;
    (void)get;
    emitSlowGetByIdOfStep(jit);
    JIT_linkAllSlowCases(jit);
    callSlowPath(jit, slow_path_throw_static_error_from_instanceof);
    JIT_emitJumpSlowToHotForCheckpoint(jit, MacroAssembler_jump(masm));

    emitSlowGetByIdOfStep(jit);
    JIT_linkAllSlowCases(jit);
    JIT_callOperation(jit, operationInstanceOfCustom, JIT_argument(globalObject), JIT_argument(value), JIT_argument(constructor), JIT_argument(hasInstance));
    boxBoolean(masm, returnValueGPR, returnValueGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);
    Jump done = MacroAssembler_jump(masm);
    JIT_emitJumpSlowToHotForCheckpoint(jit, (Jump){ 0 });

    JIT_linkAllSlowCases(jit);
    JIT_generateHandlerICSlowPath(jit, cacheOfThisInstruction(jit));
    JIT_link(jit, done);
}
