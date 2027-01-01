/// The nodes of FTL's lowering that ask an inline cache: a jump that the first miss rewrites, the slow call behind it, and the ways out of an exception. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp and
/// jit/JITInlineCacheGenerator.cpp (BSD, two clauses).
#include "ftl.h"
#include "inline_cache.h"
#include "FTLLowerSupport.h"
#include "FTLExceptionTarget.h"
#include "FTLOSRExit.h"
#include "FTLLowerArrays.h"
#include "../bytecode/InlineCacheInternals.h"
#include "../assembler/LinkBuffer.h"
#include "operations.h"
#include "../dfg/DFGEffects.h"
#include "../dfg/DFGGraphSpeculation.h"
#include <stdlib.h>

enum {
    JS_ATOM_nameBeforeAll,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
bool DFGGraph_isPropertyAbsentFromNumbers(DFGGraph *g, JSGlobalObject *ctx, CacheableIdentifier identifier);

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define OUT(name) FTLOutput_##name
#define ARENA (l->graph->arena)
#define VALUE_OF(node) (&(node)->stackmap.base)

enum { noOperand = 0xff, maxArguments = 4 };
enum { PrivateFieldPutKind_Set = 1, PrivateFieldPutKind_Define = 2 };
#if defined(__aarch64__)
enum { sizeForPropertyAccess = 40, sizeForPropertyReplace = 40, sizeForLengthAccess = 44 };
#else
enum { sizeForPropertyAccess = 26, sizeForPropertyReplace = 26, sizeForLengthAccess = 43 };
#endif

/// One place with a cache. `base`, `extra`, `extra2`, `value` and `arguments` are numbers in the list of the patchpoint, whose result, where there is one, is number 0.
typedef struct CacheSite {
    FTLState *state;
    FTLPatchpointExceptionHandle *handle;
    CodeOrigin origin;
    CacheableIdentifier identifier;
    AccessType type;
    CacheType cacheType;
    const void *slowOperation;
    /// 0: the place is one jump.
    uint32_t inlineSize;
    uint8_t base, extra, extra2, value, argumentCount;
    uint8_t arguments[maxArguments];
    bool hasResult, takesProfile, checksBase, checksExtra, notCellIsFalse, prototypeIsObject, propertyIsString, propertyIsInt32, propertyIsSymbol, throwsIfAbsent, clobbersFPRs;
} CacheSite;
typedef struct LateCache {
    const CacheSite *site;
    B3StackmapGenerationParams params;
    RepatchingPropertyInlineCache *cache;
    JumpList slowCases, *exceptions;
    Label start, done;
} LateCache;
typedef struct LinkedPlace { RepatchingPropertyInlineCache *cache; Label start, done, slowBegin; Call slowCall; } LinkedPlace;

/// FTLState::addPropertyInlineCache. The address stands in the code, so each lies alone; DFGCommonData_destroyPropertyInlineCaches() frees them.
static RepatchingPropertyInlineCache *addPropertyInlineCache(FTLState *s)
{
    DFGCommonData *common = s->jitCode->dfgCommon;
    RepatchingPropertyInlineCache *cache = calloc(1, sizeof *cache), **list = realloc(common->repatchingPropertyInlineCaches, (common->repatchingPropertyInlineCacheCount + 1) * sizeof *list);
    if (!cache || !list)
        abort();
    common->repatchingPropertyInlineCaches = list;
    list[common->repatchingPropertyInlineCacheCount++] = cache;
    return cache;
}
void DFGCommonData_destroyPropertyInlineCaches(DFGCommonData *common)
{
    for (uint32_t i = 0; i < common->repatchingPropertyInlineCacheCount; i++) {
        RepatchingPropertyInlineCache *cache = common->repatchingPropertyInlineCaches[i];
        PropertyInlineCache_aboutToDie(&cache->base);
        PropertyInlineCache_deref(&cache->base);
        if (cache->base.handler)
            InlineCacheHandler_deref(cache->base.handler);
        free(cache->bufferedStructures), free(cache);
    }
    free(common->repatchingPropertyInlineCaches);
    common->repatchingPropertyInlineCaches = NULL, common->repatchingPropertyInlineCacheCount = 0;
}

static GPRReg registerOf(const B3StackmapGenerationParams *params, uint8_t operand) { return operand == noOperand ? InvalidReg : params->reps[operand].reg; }
static void setUpPropertyInlineCache(RepatchingPropertyInlineCache *cache, const CacheSite *site, const B3StackmapGenerationParams *params, uint32_t callSite)
{
    cache->base = (PropertyInlineCache){
        .codeOrigin = site->origin, .identifier = site->identifier, .callSiteIndex = callSite, .accessType = (uint8_t)site->type, .preconfiguredCacheType = (uint8_t)site->cacheType,
        .countdown = 1, .isRepatching = true, .prototypeIsKnownObject = site->prototypeIsObject, .throwsIfAbsent = site->throwsIfAbsent,
        .propertyIsString = site->propertyIsString, .propertyIsInt32 = site->propertyIsInt32, .propertyIsSymbol = site->propertyIsSymbol,
        .globalObject = (site->origin.inlineCallFrame ? site->origin.inlineCallFrame->baselineCodeBlock : site->state->graph->codeBlock)->globalObject,
    };
    cache->bufferingCountdown = (uint8_t)Options.repatchBufferingCountdown;
    cache->slowOperation = site->slowOperation;
    cache->usedRegisters = B3StackmapGenerationParams_unavailableRegisters(params);
    cache->registers = (PropertyInlineCacheRegisters){
        .baseGPR = registerOf(params, site->base), .valueGPR = registerOf(params, site->value), .extraGPR = registerOf(params, site->extra), .extra2GPR = registerOf(params, site->extra2),
        .propertyCacheGPR = InvalidReg, .arrayProfileGPR = InvalidReg,
    };
}

/// JITInlineCacheGenerator::finalize.
static void finalizePlace(LinkBuffer *link, void *data)
{
    const LinkedPlace *p = data;
    p->cache->startLocation = LinkBuffer_locationOf(link, p->start), p->cache->doneLocation = LinkBuffer_locationOf(link, p->done);
    p->cache->slowPathStartLocation = LinkBuffer_locationOf(link, p->slowBegin), p->cache->slowPathCallLocation = LinkBuffer_locationOf(link, p->slowCall);
}
static void generateLateCache(MacroAssembler *jit, void *data)
{
    LateCache *late = data;
    const CacheSite *site = late->site;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList_link(jit, &late->slowCases);
    LinkedPlace place = { .cache = late->cache, .start = late->start, .done = late->done, .slowBegin = MacroAssembler_label(jit) };
    EmitArg args[maxArguments + 2];
    uint32_t count = 0;
    for (; count < site->argumentCount; count++)
        args[count] = (EmitArg){ .kind = Arg_Reg, .reg = late->params.reps[site->arguments[count]].reg };
    args[count++] = (EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(intptr_t)late->cache };
    if (site->takesProfile)
        args[count++] = (EmitArg){ .kind = Arg_BigImm, .value = 0 };
    place.slowCall = FTL_callOperation(jit, site->state->graph->vm, late->cache->usedRegisters, late->cache->base.callSiteIndex, late->exceptions, site->slowOperation,
        site->hasResult ? late->params.reps[0].reg : InvalidReg, count, args);
    Jump_linkTo(jit, MacroAssembler_jump(jit), late->done);
    MacroAssembler_addLinkTask(jit, finalizePlace, &place, sizeof place);
    MacroAssembler_endScratchScope(jit, before);
}
static bool isDelete(AccessType type) { return type == AccessType_DeleteByIdStrict || type == AccessType_DeleteByIdSloppy || type == AccessType_DeleteByValStrict || type == AccessType_DeleteByValSloppy; }
static void generateCache(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const CacheSite *site = data;
    FTLState *s = site->state;
    FTL_REQUIRE(!isDelete(site->type) || registerOf(params, site->base) != params->reps[0].reg);
    const bool before = MacroAssembler_beginAllowScratch(jit);
    LateCache *late = Arena_allocate(s->graph->arena, sizeof *late);
    *late = (LateCache){ .site = site, .params = *params };
    Jump notCell;
    if (site->notCellIsFalse) {
        const Jump isCell = branchIfCell(jit, registerOf(params, site->base));
        move_ir(jit, TrustedImm(ValueFalse), params->reps[0].reg);
        notCell = MacroAssembler_jump(jit);
        Jump_link(jit, isCell);
    } else if (site->checksBase)
        JumpList_append(jit, &late->slowCases, branchIfNotCell(jit, registerOf(params, site->base)));
    if (site->checksExtra)
        JumpList_append(jit, &late->slowCases, branchIfNotCell(jit, registerOf(params, site->extra)));
    const uint32_t callSite = FTLState_addUniqueCallSiteIndex(s, site->origin);
    late->exceptions = FTLExceptionTarget_jumps(FTLPatchpointExceptionHandle_scheduleExitCreation(site->handle, params), jit);
    FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(site->handle, params, callSite);
    late->cache = addPropertyInlineCache(s);
    setUpPropertyInlineCache(late->cache, site, params, callSite);
    late->start = MacroAssembler_label(jit);
    JumpList_append(jit, &late->slowCases, MacroAssembler_patchableJump(jit));
    if (site->inlineSize)
        emitNops(jit, site->inlineSize - MacroAssembler_patchableJumpSize());
    late->done = MacroAssembler_label(jit);
    if (site->notCellIsFalse)
        Jump_link(jit, notCell);
    B3StackmapGenerationParams_addLatePath(params, generateLateCache, late);
    MacroAssembler_endScratchScope(jit, before);
}

static const void *slowOperationFor(AccessType type)
{
#define ONE(access, name) case AccessType_##access: return operation##name##Optimize;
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
/// A place whose slow way wants its operands in the order in which they come, and whose cache has them as base, extra and extra2. The caller changes what is otherwise.
static CacheSite *newSite(L *l, AccessType type, bool hasResult, uint32_t count)
{
    FTL_ASSERT(count && count <= maxArguments);
    CacheSite *site = Arena_allocate(ARENA, sizeof *site);
    const uint8_t first = hasResult;
    *site = (CacheSite){
        .state = l->ftlState, .origin = l->node->origin.semantic, .type = type, .cacheType = CacheType_Unset, .slowOperation = slowOperationFor(type), .hasResult = hasResult, .argumentCount = (uint8_t)count,
        .base = first, .extra = count > 1 ? first + 1 : noOperand, .extra2 = count > 2 ? first + 2 : noOperand, .value = hasResult ? 0 : noOperand,
    };
    for (uint32_t i = 0; i < count; i++)
        site->arguments[i] = (uint8_t)(first + i);
    return site;
}
static B3PatchpointValue *placeOf(L *l, CacheSite *site, uint32_t count, const LValue *operands, B3ValueRep rep)
{
    B3PatchpointValue *p = OUT(patchpoint)(&l->out, site->hasResult ? B3_Int64 : B3_Void);
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(l->proc, &p->stackmap, operands[i], rep);
    SELF(appendTagRegistersLate)(l, p);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    if (site->clobbersFPRs)
        B3StackmapValue_clobber(&p->stackmap, (RegisterSet){ .bits = UINT64_C(1) << fpTempRegister });
    site->handle = SELF(preparePatchpointForExceptions)(l, p);
    B3StackmapValue_setGenerator(&p->stackmap, generateCache, site);
    return p;
}
#define SOME_REGISTER B3ValueRep_make(B3ValueRep_SomeRegister)
#define PLACE(l, site, rep, ...) VALUE_OF(placeOf(l, site, (uint32_t)(sizeof((LValue[]){ __VA_ARGS__ }) / sizeof(LValue)), (LValue[]){ __VA_ARGS__ }, rep))

static LValue realm(L *l) { return SELF(weakPointer)(l, (JSCell *)DFG_globalObjectFor(l->graph, l->node)); }
static LValue nameOf(L *l, const DFGNode *node) { return OUT(constIntPtr)(&l->out, (const void *)DFGNode_cacheableIdentifier(node).bits); }

static LValue getById(L *l, LValue base, AccessType type)
{
    CacheSite *site = newSite(l, type, true, 1);
    site->identifier = DFGNode_cacheableIdentifier(l->node);
    site->throwsIfAbsent = DFGNode_hasGetByIdData(l->node) && DFGNode_getByIdData(l->node)->throwsIfAbsent;
    site->cacheType = CacheType_GetByIdSelf;
    site->inlineSize = CacheableIdentifier_uid(site->identifier) == JS_ATOM_length ? sizeForLengthAccess : sizeForPropertyAccess;
    return PLACE(l, site, SOME_REGISTER, base);
}

/// The blocks of a node that asks its cache for a cell and an operation for all else.
typedef struct CellSplit { LBasicBlock notCell, continuation, lastNext; FTLValueFromBlock results[3]; uint32_t count; } CellSplit;
static CellSplit beginCell(L *l, LValue value, DFGEdge e, bool isUsual)
{
    FTLOutput *o = &l->out;
    LBasicBlock cellCase = OUT(newBlock)(o);
    CellSplit s = { .notCell = OUT(newBlock)(o), .continuation = OUT(newBlock)(o) };
    OUT(branch)(o, SELF(isCell)(l, value, SELF(provenType)(l, e)), isUsual ? FTLWeightedTarget_usually(cellCase) : FTLWeightedTarget_unsure(cellCase),
        isUsual ? FTLWeightedTarget_rarely(s.notCell) : FTLWeightedTarget_unsure(s.notCell));
    s.lastNext = OUT(appendTo)(o, cellCase, s.notCell);
    return s;
}
static void giveCase(L *l, CellSplit *s, LValue result) { s->results[s->count++] = OUT(anchor)(&l->out, result), OUT(jump)(&l->out, s->continuation); }
static void beginNotCell(L *l, CellSplit *s) { OUT(appendTo)(&l->out, s->notCell, s->continuation); }
static LValue endCell(L *l, CellSplit *s)
{
    OUT(appendTo)(&l->out, s->continuation, s->lastNext);
    return OUT(phi)(&l->out, B3_Int64, s->count, s->results);
}

static void compileGetById(L *l, DFGNode *node, AccessType type)
{
    FTLOutput *o = &l->out;
    if (DFGEdge_useKind(FTL_CHILD1) == CellUse) {
        SELF(setJSValue)(l, getById(l, SELF(lowCell)(l, FTL_CHILD1), type));
        return;
    }
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == UntypedUse);
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1);
    const SpeculatedType valueType = SELF(provenType)(l, FTL_CHILD1);
    CellSplit s = beginCell(l, value, FTL_CHILD1, type == AccessType_GetPrivateNameById);
    giveCase(l, &s, getById(l, value, type));
    beginNotCell(l, &s);
    if (type == AccessType_GetById && (valueType & SpecBytecodeNumber) && DFGGraph_isPropertyAbsentFromNumbers(l->graph, DFG_globalObjectFor(l->graph, node), DFGNode_cacheableIdentifier(node))) {
        LBasicBlock numberCase = OUT(newBlock)(o), notNumber = OUT(newBlock)(o);
        OUT(branch)(o, SELF(isNumber)(l, value, valueType & ~SpecCell), FTLWeightedTarget_unsure(numberCase), FTLWeightedTarget_unsure(notNumber));
        OUT(appendTo)(o, numberCase, notNumber);
        giveCase(l, &s, OUT(constInt64)(o, (int64_t)ValueUndefined));
        OUT(appendTo)(o, notNumber, s.continuation);
    }
    giveCase(l, &s, type == AccessType_GetById ? FTL_VM_CALL(l, B3_Int64, GetByIdGeneric, realm(l), value, nameOf(l, node))
            : type == AccessType_GetByIdDirect ? FTL_VM_CALL(l, B3_Int64, GetByIdDirectGeneric, realm(l), value, nameOf(l, node))
                                               : FTL_VM_CALL(l, B3_Int64, GetPrivateNameByIdGeneric, realm(l), value, nameOf(l, node)));
    SELF(setJSValue)(l, endCell(l, &s));
}
FTL_NODE(GetById) { compileGetById(l, node, AccessType_GetById); }
FTL_NODE(GetByIdFlush) { compileGetById(l, node, AccessType_GetById); }
FTL_NODE(GetByIdDirect) { compileGetById(l, node, AccessType_GetByIdDirect); }
FTL_NODE(GetByIdDirectFlush) { compileGetById(l, node, AccessType_GetByIdDirect); }
FTL_NODE(GetPrivateNameById) { compileGetById(l, node, AccessType_GetPrivateNameById); }

static void cachedPutById(L *l, DFGNode *node, AccessType type)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1), value = SELF(lowJSValue)(l, FTL_CHILD2);
    CacheSite *site = newSite(l, type, false, 2);
    site->identifier = DFGNode_cacheableIdentifier(node);
    site->cacheType = CacheType_PutByIdReplace;
    site->inlineSize = sizeForPropertyReplace;
    site->extra = noOperand, site->value = 1;
    site->arguments[0] = 1, site->arguments[1] = 0;
    (void)PLACE(l, site, SOME_REGISTER, base, value);
}
static bool isStrict(const DFGNode *node) { return ECMAMode_isStrict(DFGNode_ecmaMode(node)); }
FTL_NODE(PutById) { FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse), cachedPutById(l, node, isStrict(node) ? AccessType_PutByIdStrict : AccessType_PutByIdSloppy); }
FTL_NODE(PutByIdFlush) { FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse), cachedPutById(l, node, isStrict(node) ? AccessType_PutByIdStrict : AccessType_PutByIdSloppy); }
FTL_NODE(PutByIdDirect) { FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse), cachedPutById(l, node, isStrict(node) ? AccessType_PutByIdDirectStrict : AccessType_PutByIdDirectSloppy); }
FTL_NODE(PutPrivateNameById)
{
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse);
    cachedPutById(l, node, node->opInfo2 == PrivateFieldPutKind_Define ? AccessType_DefinePrivateNameById : AccessType_SetPrivateNameById);
}

static LValue getByIdWithThis(L *l, DFGNode *node, LValue base, LValue thisValue)
{
    CacheSite *site = newSite(l, AccessType_GetByIdWithThis, true, 2);
    site->identifier = DFGNode_cacheableIdentifier(node);
    site->inlineSize = sizeForPropertyAccess;
    return PLACE(l, site, SOME_REGISTER, base, thisValue);
}
FTL_NODE(GetByIdWithThis)
{
    FTLOutput *o = &l->out;
    if (DFGEdge_useKind(FTL_CHILD1) == CellUse && DFGEdge_useKind(FTL_CHILD2) == CellUse) {
        LValue base = SELF(lowCell)(l, FTL_CHILD1);
        SELF(setJSValue)(l, getByIdWithThis(l, node, base, SELF(lowCell)(l, FTL_CHILD2)));
        return;
    }
    LValue base = SELF(lowJSValue)(l, FTL_CHILD1), thisValue = SELF(lowJSValue)(l, FTL_CHILD2);
    CellSplit s = beginCell(l, base, FTL_CHILD1, false);
    LBasicBlock bothCells = OUT(newBlock)(o);
    OUT(branch)(o, SELF(isCell)(l, thisValue, SELF(provenType)(l, FTL_CHILD2)), FTLWeightedTarget_unsure(bothCells), FTLWeightedTarget_unsure(s.notCell));
    OUT(appendTo)(o, bothCells, s.notCell);
    giveCase(l, &s, getByIdWithThis(l, node, base, thisValue));
    beginNotCell(l, &s);
    giveCase(l, &s, FTL_VM_CALL(l, B3_Int64, GetByIdWithThisGeneric, realm(l), base, thisValue, nameOf(l, node)));
    SELF(setJSValue)(l, endCell(l, &s));
}

FTL_NODE(InById)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    CacheSite *site = newSite(l, AccessType_InById, true, 1);
    site->identifier = DFGNode_cacheableIdentifier(node);
    site->cacheType = CacheType_InByIdSelf;
    site->inlineSize = sizeForPropertyAccess;
    SELF(setJSValue)(l, PLACE(l, site, SOME_REGISTER, base));
}

static void knowKind(L *l, CacheSite *site, DFGEdge property)
{
    const SpeculatedType type = SELF(provenType)(l, property);
    site->propertyIsString = !(type & ~SpecString);
    site->propertyIsInt32 = !site->propertyIsString && !(type & ~SpecInt32Only);
    site->propertyIsSymbol = !site->propertyIsString && !site->propertyIsInt32 && !(type & ~SpecSymbol);
}
FTL_NODE(InByVal)
{
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    CacheSite *site = newSite(l, AccessType_InByVal, true, 2);
    site->takesProfile = true;
    SELF(setJSValue)(l, PLACE(l, site, SOME_REGISTER, base, SELF(lowJSValue)(l, FTL_CHILD2)));
}
static void compileWithSymbol(L *l, DFGNode *node, AccessType type, bool hasResult)
{
    (void)node;
    FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == CellUse);
    LValue base = SELF(lowCell)(l, FTL_CHILD1);
    LValue result = PLACE(l, newSite(l, type, hasResult, 2), SOME_REGISTER, base, SELF(lowSymbol)(l, FTL_CHILD2));
    if (hasResult)
        SELF(setJSValue)(l, result);
}
FTL_NODE(HasPrivateName) { compileWithSymbol(l, node, AccessType_HasPrivateName, true); }
FTL_NODE(HasPrivateBrand) { compileWithSymbol(l, node, AccessType_HasPrivateBrand, true); }
FTL_NODE(CheckPrivateBrand) { compileWithSymbol(l, node, AccessType_CheckPrivateBrand, false); }
FTL_NODE(SetPrivateBrand) { compileWithSymbol(l, node, AccessType_SetPrivateBrand, false); }
FTL_NODE(GetPrivateName)
{
    if (DFGEdge_useKind(FTL_CHILD1) == CellUse) {
        compileWithSymbol(l, node, AccessType_GetPrivateName, true);
        return;
    }
    LValue base = SELF(lowJSValue)(l, FTL_CHILD1), property = SELF(lowSymbol)(l, FTL_CHILD2);
    CellSplit s = beginCell(l, base, FTL_CHILD1, true);
    giveCase(l, &s, PLACE(l, newSite(l, AccessType_GetPrivateName, true, 2), SOME_REGISTER, base, property));
    beginNotCell(l, &s);
    giveCase(l, &s, FTL_VM_CALL(l, B3_Int64, GetPrivateNameGeneric, realm(l), base, property));
    SELF(setJSValue)(l, endCell(l, &s));
}

/// GetByVal, PutByVal and their kin with values that are low already: for EnumeratorGetByVal and EnumeratorPutByVal (the lowering of the library), whose other ways come out at the same place.
LValue FTLLowerDFGToB3_cachedGetByVal(L *l, LValue base, DFGEdge baseEdge, LValue name, DFGEdge property);
void FTLLowerDFGToB3_cachedPutByVal(L *l, AccessType type, LValue base, LValue name, DFGEdge property, LValue value);
/// The value of a store stands behind base and property.
static CacheSite *newStore(L *l, AccessType type)
{
    CacheSite *site = newSite(l, type, false, 3);
    site->extra2 = noOperand, site->value = 2, site->takesProfile = true;
    return site;
}
FTL_NODE(PutPrivateName)
{
    const bool isDefine = node->opInfo2 == PrivateFieldPutKind_Define;
    if (HashMap_find(&l->graph->slowPutByVal, (uint64_t)(uintptr_t)node) || (DFGEdge_useKind(FTL_CHILD1) != CellUse && DFGEdge_useKind(FTL_CHILD1) != KnownCellUse)) {
        FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == UntypedUse);
        LValue base = SELF(lowJSValue)(l, FTL_CHILD1), property = SELF(lowSymbol)(l, FTL_CHILD2), value = SELF(lowJSValue)(l, FTL_CHILD3);
        if (isDefine)
            FTL_VM_CALL(l, B3_Void, PutByValDefinePrivateFieldGeneric, realm(l), base, property, value);
        else
            FTL_VM_CALL(l, B3_Void, PutByValSetPrivateFieldGeneric, realm(l), base, property, value);
        return;
    }
    LValue base = SELF(lowCell)(l, FTL_CHILD1), property = SELF(lowSymbol)(l, FTL_CHILD2);
    (void)PLACE(l, newStore(l, isDefine ? AccessType_DefinePrivateNameByVal : AccessType_SetPrivateNameByVal), SOME_REGISTER, base, property, SELF(lowJSValue)(l, FTL_CHILD3));
}

LValue FTLLowerDFGToB3_cachedGetByVal(L *l, LValue base, DFGEdge baseEdge, LValue name, DFGEdge property)
{
    CacheSite *site = newSite(l, AccessType_GetByVal, true, 2);
    site->takesProfile = true;
    site->clobbersFPRs = true;
    knowKind(l, site, property);
    site->checksBase = (SELF(provenType)(l, baseEdge) & ~SpecCell) != 0;
    return PLACE(l, site, SOME_REGISTER, base, name);
}
void FTLLowerDFGToB3_cachedPutByVal(L *l, AccessType type, LValue base, LValue name, DFGEdge property, LValue value)
{
    CacheSite *site = newStore(l, type);
#if defined(__x86_64__)
    site->clobbersFPRs = true;
#endif
    knowKind(l, site, property);
    (void)PLACE(l, site, SOME_REGISTER, base, name, value);
}
void FTLLowerDFGToB3_getByValWithCache(L *l, DFGNode *node)
{
    const DFGEdge base = *DFGGraph_varArgChild(l->graph, node, 0), property = *DFGGraph_varArgChild(l->graph, node, 1);
    LValue baseValue = SELF(lowJSValueManual)(l, base), propertyValue = SELF(lowJSValueManual)(l, property);
    SELF(speculateEdge)(l, base), SELF(speculateEdge)(l, property);
    SELF(setJSValue)(l, SELF(cachedGetByVal)(l, baseValue, base, propertyValue, property));
}
void FTLLowerDFGToB3_putByValWithCache(L *l, DFGNode *node)
{
    const DFGEdge base = *DFGGraph_varArgChild(l->graph, node, 0), property = *DFGGraph_varArgChild(l->graph, node, 1), value = *DFGGraph_varArgChild(l->graph, node, 2);
    const bool strict = isStrict(node);
    LValue baseValue = SELF(lowCell)(l, base), propertyValue = SELF(lowJSValueManual)(l, property), stored = SELF(lowJSValueManual)(l, value);
    SELF(speculateEdge)(l, property), SELF(speculateEdge)(l, value);
    SELF(cachedPutByVal)(l, node->op == DFG_PutByValDirect ? strict ? AccessType_PutByValDirectStrict : AccessType_PutByValDirectSloppy : strict ? AccessType_PutByValStrict : AccessType_PutByValSloppy,
        baseValue, propertyValue, property, stored);
}

FTL_NODE(GetByValWithThis)
{
    LValue base = SELF(lowJSValueManual)(l, FTL_CHILD1), thisValue = SELF(lowJSValueManual)(l, FTL_CHILD2), property = SELF(lowJSValueManual)(l, FTL_CHILD3);
    SELF(speculateEdge)(l, FTL_CHILD1), SELF(speculateEdge)(l, FTL_CHILD2), SELF(speculateEdge)(l, FTL_CHILD3);
    CacheSite *site = newSite(l, AccessType_GetByValWithThis, true, 3);
    site->arguments[1] = site->extra2, site->arguments[2] = site->extra;
    site->takesProfile = true;
    site->clobbersFPRs = true;
    site->checksBase = (SELF(provenType)(l, FTL_CHILD1) & ~SpecCell) != 0;
    knowKind(l, site, FTL_CHILD3);
    SELF(setJSValue)(l, PLACE(l, site, SOME_REGISTER, base, thisValue, property));
}
FTL_NODE(PutByIdWithThis)
{
    LValue base = SELF(lowJSValue)(l, FTL_CHILD1), thisValue = SELF(lowJSValue)(l, FTL_CHILD2), value = SELF(lowJSValue)(l, FTL_CHILD3);
    if (isStrict(node))
        FTL_VM_CALL(l, B3_Void, PutByIdWithThisStrict, realm(l), base, thisValue, value, nameOf(l, node));
    else
        FTL_VM_CALL(l, B3_Void, PutByIdWithThis, realm(l), base, thisValue, value, nameOf(l, node));
}
FTL_NODE(PutByValWithThis)
{
    LValue operands[4];
    for (uint32_t i = 0; i < 4; i++)
        operands[i] = SELF(lowJSValue)(l, *DFGGraph_varArgChild(l->graph, node, i));
    if (isStrict(node))
        FTL_VM_CALL(l, B3_Void, PutByValWithThisStrict, realm(l), operands[0], operands[1], operands[2], operands[3]);
    else
        FTL_VM_CALL(l, B3_Void, PutByValWithThis, realm(l), operands[0], operands[1], operands[2], operands[3]);
}
/// The door of HasIndexedProperty for the modes that have no code of their own.
void FTLLowerDFGToB3_hasIndexedPropertyWithCache(L *l, DFGNode *node)
{
    const DFGEdge baseEdge = *DFGGraph_varArgChild(l->graph, node, 0), propertyEdge = *DFGGraph_varArgChild(l->graph, node, 1);
    LValue base = DFGEdge_useKind(baseEdge) == ObjectUse ? SELF(lowObject)(l, baseEdge) : SELF(lowCell)(l, baseEdge), property = SELF(lowJSValueManual)(l, propertyEdge);
    SELF(speculateEdge)(l, propertyEdge);
    CacheSite *site = newSite(l, AccessType_InByVal, true, 2);
    site->takesProfile = true;
    SELF(setJSValue)(l, PLACE(l, site, SOME_REGISTER, base, property));
}

static LValue deletion(L *l, DFGNode *node, AccessType type, uint32_t count, LValue base, LValue property)
{
    CacheSite *site = newSite(l, type, true, count);
    if (count == 1)
        site->identifier = DFGNode_cacheableIdentifier(node);
    return VALUE_OF(placeOf(l, site, count, (LValue[]){ base, property }, B3ValueRep_make(B3ValueRep_SomeLateRegister)));
}
FTL_NODE(DeleteById)
{
    FTLOutput *o = &l->out;
    const bool strict = isStrict(node);
    LValue result;
    if (DFGEdge_useKind(FTL_CHILD1) == CellUse)
        result = deletion(l, node, strict ? AccessType_DeleteByIdStrict : AccessType_DeleteByIdSloppy, 1, SELF(lowCell)(l, FTL_CHILD1), NULL);
    else {
        FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == UntypedUse);
        LValue base = SELF(lowJSValue)(l, FTL_CHILD1);
        result = strict ? FTL_VM_CALL(l, B3_Int64, DeleteByIdStrictGeneric, realm(l), base, nameOf(l, node)) : FTL_VM_CALL(l, B3_Int64, DeleteByIdSloppyGeneric, realm(l), base, nameOf(l, node));
    }
    SELF(setBoolean)(l, OUT(notZero64)(o, result));
}
FTL_NODE(DeleteByVal)
{
    FTLOutput *o = &l->out;
    const bool strict = isStrict(node);
    LValue result;
    if (DFGEdge_useKind(FTL_CHILD1) == CellUse) {
        LValue base = SELF(lowCell)(l, FTL_CHILD1);
        FTL_ASSERT(DFGEdge_useKind(FTL_CHILD2) == CellUse || DFGEdge_useKind(FTL_CHILD2) == UntypedUse);
        LValue property = DFGEdge_useKind(FTL_CHILD2) == CellUse ? SELF(lowCell)(l, FTL_CHILD2) : SELF(lowJSValue)(l, FTL_CHILD2);
        result = deletion(l, node, strict ? AccessType_DeleteByValStrict : AccessType_DeleteByValSloppy, 2, base, property);
    } else {
        FTL_ASSERT(DFGEdge_useKind(FTL_CHILD1) == UntypedUse);
        LValue base = SELF(lowJSValue)(l, FTL_CHILD1), property = SELF(lowJSValue)(l, FTL_CHILD2);
        result = strict ? FTL_VM_CALL(l, B3_Int64, DeleteByValStrictGeneric, realm(l), base, property) : FTL_VM_CALL(l, B3_Int64, DeleteByValSloppyGeneric, realm(l), base, property);
    }
    SELF(setBoolean)(l, OUT(notZero64)(o, result));
}

FTL_NODE(InstanceOf)
{
    const bool cells = DFGEdge_useKind(FTL_CHILD1) == CellUse && DFGEdge_useKind(FTL_CHILD2) == CellUse;
    FTL_ASSERT(cells || (DFGEdge_useKind(FTL_CHILD1) == UntypedUse && DFGEdge_useKind(FTL_CHILD2) == UntypedUse));
    LValue value = cells ? SELF(lowCell)(l, FTL_CHILD1) : SELF(lowJSValue)(l, FTL_CHILD1), prototype = cells ? SELF(lowCell)(l, FTL_CHILD2) : SELF(lowJSValue)(l, FTL_CHILD2);
    CacheSite *site = newSite(l, AccessType_InstanceOf, true, 2);
    site->notCellIsFalse = !cells && (SELF(provenType)(l, FTL_CHILD1) & ~SpecCell);
    site->checksExtra = !cells && (SELF(provenType)(l, FTL_CHILD2) & ~SpecCell);
    site->prototypeIsObject = !(SELF(provenType)(l, FTL_CHILD2) & ~(SpecObject | ~SpecCell));
    B3PatchpointValue *p = placeOf(l, site, 2, (LValue[]){ value, prototype }, SOME_REGISTER);
    p->resultConstraints.size = 0;
    Vector_append(l->proc->arena, &p->resultConstraints, B3ValueRep_make(B3ValueRep_SomeEarlyRegister));
    SELF(setJSValue)(l, VALUE_OF(p));
}
FTL_NODE(OverridesHasInstance)
{
    FTLOutput *o = &l->out;
    LValue constructor = SELF(lowCell)(l, FTL_CHILD1), hasInstance = SELF(lowJSValue)(l, FTL_CHILD2);
    LBasicBlock defaultHasInstance = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, o->booleanTrue) };
    OUT(branch)(o, OUT(notEqual)(o, hasInstance, SELF(frozenPointer)(l, DFGNode_cellOperand(node))), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(defaultHasInstance));
    LBasicBlock lastNext = OUT(appendTo)(o, defaultHasInstance, continuation);
    results[1] = OUT(anchor)(o, OUT(testIsZero32)(o, OUT(load8ZeroExt32At)(o, constructor, &l->heaps->JSCell_typeInfoFlags), OUT(constInt32)(o, ImplementsDefaultHasInstance)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, lastNext);
    SELF(setBoolean)(l, OUT(phi)(o, B3_Int32, 2, results));
}
FTL_NODE(CheckTypeInfoFlags)
{
    FTLOutput *o = &l->out;
    SELF(speculate)(l, ExitKind_BadTypeInfoFlags, FTL_NO_VALUE, NULL, OUT(testIsZero32)(o, OUT(load8ZeroExt32At)(o, SELF(lowCell)(l, FTL_CHILD1), &l->heaps->JSCell_typeInfoFlags), OUT(constInt32)(o, (int32_t)node->opInfo)));
}
FTL_NODE(GetGetter) { SELF(setJSValue)(l, OUT(loadPtrAt)(&l->out, SELF(lowCell)(l, FTL_CHILD1), &l->heaps->GetterSetter_getter)); }
FTL_NODE(GetSetter) { SELF(setJSValue)(l, OUT(loadPtrAt)(&l->out, SELF(lowCell)(l, FTL_CHILD1), &l->heaps->GetterSetter_setter)); }
FTL_NODE(InstanceOfCustom)
{
    FTLOutput *o = &l->out;
    LValue value = SELF(lowJSValue)(l, FTL_CHILD1), constructor = SELF(lowCell)(l, FTL_CHILD2), hasInstance = SELF(lowJSValue)(l, FTL_CHILD3);
    SELF(setBoolean)(l, OUT(notZero64)(o, FTL_VM_CALL(l, B3_Int64, InstanceOfCustom, realm(l), value, constructor, hasInstance)));
}
