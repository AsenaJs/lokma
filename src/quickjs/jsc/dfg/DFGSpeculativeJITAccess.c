/// The nodes of names, scopes, structures and inline caches. Follows dfg/DFGSpeculativeJIT.cpp, DFGSpeculativeJIT64.cpp and jit/JITInlineCacheGenerator.cpp (two-clause BSD).
/// No node here writes a barrier: StoreBarrierInsertion has put a node StoreBarrier behind each store that needs one. MultiGetByOffset, MultiPutByOffset, MultiDeleteByOffset and CheckStructureImmediate exist
/// only in FTL's graphs, as in JavaScriptCore: here they stop.
#include "dfg_codegen.h"
#include "DFGSpeculativeJITCache.h"
#include "AssemblyHelpers.h"
#include "BinarySwitch.h"
#include "inline_cache.h"
#include "operations.h"
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};

/// StructureInternals.h and JSGlobalObjectWatch.h of the objects bring the engine's header along.
bool Structure_canAllocatePropertyStorageInJIT(const Structure *s);
JSObject *JSGlobalObject_stringPrototype(const JSGlobalObject *ctx);
/// Of DFGGraph.cpp, the graph: true when no number can have the property, and then that is watched.
bool DFGGraph_isPropertyAbsentFromNumbers(DFGGraph *g, JSGlobalObject *ctx, CacheableIdentifier identifier);

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define NODE(name) void DFGSpeculativeJIT_compile##name(DFGSpeculativeJIT *j, DFGNode *node)
#define M j->masm
#define T(n) TrustedImm(n)
#define ARENA j->graph->arena
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define IMM(n) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(n) })
#define POINTER(p) IMM((uintptr_t)(p))
#define GLOBAL POINTER(realmOf(j, node))
#define OPERATION(name) ((const void *)(uintptr_t)operation##name)
#define CALL(operation, result, ...) \
    SELF(callOperation)(j, operation, result, sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ })
#define SLOW_CALL(from, operation, result, ...) \
    SELF(addSlowPathGeneratorForCall)(j, from, operation, result, sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ })
#define CHILD(n) node->children.child[n]
#define VARARG(n) (*DFGGraph_varArgChild(j->graph, node, n))
#define USE(e) DFGEdge_useKind(e)
#define FIELD(type, field) (int32_t)offsetof(type, field)
enum { PrivateFieldPutKind_Set = 1, PrivateFieldPutKind_Define = 2 };

static DFGPlan *planOf(J *j) { return (DFGPlan *)(void *)j->graph->plan; }
/// LinkableConstant: the code holds the address, the plan holds the cell weakly.
static const void *weak(J *j, const void *cell)
{
    DesiredWeakReferences_addLazily(ARENA, &planOf(j)->weakReferences, (JSCell *)(uintptr_t)cell);
    return cell;
}
static JSGlobalObject *realmOf(J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static JSAtom identifierAt(J *j, const DFGNode *node) { return j->graph->identifiers.data[DFGNode_identifierNumber(node)]; }
/// ECMAMode of JavaScriptCore: 0 is strict, 1 sloppy.
static bool isStrictMode(const DFGNode *node) { return !DFGNode_ecmaMode(node); }
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }
static DFGAbstractValue *stateOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }
static bool isType(J *j, DFGEdge e, SpeculatedType type) { return DFGAbstractValue_isType(stateOf(j, e), type); }
static int32_t offsetRelativeToBase(PropertyOffset offset)
{
    return offset < firstOutOfLineOffset ? (int32_t)sizeof(JSObject) + offset * 8 : -(int32_t)sizeof(IndexingHeader) - (offset - firstOutOfLineOffset + 1) * 8;
}

/// shuffleRegisters: a parallel move of up to three registers.
static void shuffleRegisters(MacroAssembler *m, uint32_t count, const GPRReg *sources, const GPRReg *destinations)
{
    GPRReg from[3], to[3];
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (sources[i] != destinations[i]) {
            from[n] = sources[i];
            to[n++] = destinations[i];
        }
    }
    while (n) {
        uint32_t i = 0;
        for (; i < n; i++) {
            bool isRead = false;
            for (uint32_t k = 0; k < n; k++)
                isRead |= from[k] == to[i];
            if (!isRead)
                break;
        }
        if (i < n) {
            move_rr(m, from[i], to[i]);
            n--;
            from[i] = from[n];
            to[i] = to[n];
            continue;
        }
        const GPRReg a = from[0], b = to[0];
        swap_rr(m, a, b);
        for (uint32_t k = 0; k < n; k++)
            from[k] = from[k] == a ? b : from[k] == b ? a : from[k];
        uint32_t kept = 0;
        for (uint32_t k = 0; k < n; k++) {
            if (from[k] != to[k]) {
                from[kept] = from[k];
                to[kept++] = to[k];
            }
        }
        n = kept;
    }
}

static const void *slowOperationFor(AccessType type)
{
#define ONE(access, name) case AccessType_##access: return OPERATION(name##Optimize);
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

/// One place with a cache. The caller has flushed and holds the result's register; the values go to the registers of Baseline, where the slow operation wants them too.
typedef struct Cache {
    J *jit;
    const BaselineICRegisters *registers;
    DFGUnlinkedPropertyInlineCache *unlinked;
    uint32_t index;
    GPRReg result;
    JumpList notCells, handlerCases;
    Label done;
} Cache;
static void emitHandlerDispatch(J *j, GPRReg propertyCacheGPR)
{
    load64_mr(M, (Address){ propertyCacheGPR, FIELD(PropertyInlineCache, handler) }, handlerGPR);
    call_m(M, (Address){ handlerGPR, FIELD(InlineCacheHandler, callTarget) });
}
/// JITByIdGenerator::generateDataICSlowPath: the inline access did not fit, the handlers are asked.
static void generateHandlerCases(J *j, DFGSlowPathGenerator *self)
{
    Cache *c = self->data;
    JumpList_link(M, &c->handlerCases);
    emitHandlerDispatch(j, c->registers->cache.propertyCacheGPR);
    Jump_linkTo(M, MacroAssembler_jump(M), c->done);
}
/// CallResultAndArgumentsSlowPathICGenerator. The arguments stand in the registers of C already.
static void generateSlowOperation(J *j, DFGSlowPathGenerator *self)
{
    Cache *c = self->data;
    const GPRReg cache = c->registers->cache.propertyCacheGPR;
    JumpList_link(M, &c->notCells);
    SELF(loadPropertyInlineCache)(j, c->index, cache);
    store32_im(M, T((int32_t)SELF(addCallSite)(j, self->origin.semantic)), (Address){ callFrameRegister, FIELD(CallFrame, callSiteIndex) });
    prepareCallOperation(M, j->vm);
    call_m(M, (Address){ cache, FIELD(HandlerPropertyInlineCache, slowOperation) });
    if (c->result != InvalidReg && c->result != returnValueGPR)
        move_rr(M, returnValueGPR, c->result);
    SELF(exceptionCheck)(j, c->result != InvalidReg ? returnValueGPR2 : returnValueGPR);
    Jump_linkTo(M, MacroAssembler_jump(M), c->done);
}
static Cache *beginCache(J *j, AccessType type, CacheType cacheType, CacheableIdentifier identifier, GPRReg result, uint32_t count, const GPRReg *values)
{
    DFG_ASSERT(SELF(isFlushed)(j));
    const CodeOrigin origin = j->origin.semantic;
    const uint32_t callSite = SELF(recordCallSite)(j, origin, SELF(streamIndex)(j));
    Cache *c = Arena_allocate(ARENA, sizeof *c);
    *c = (Cache){ .jit = j, .registers = &baselineICRegisters[type], .result = result };
    c->index = SELF(addPropertyInlineCache)(j);
    c->unlinked = &j->unlinkedPropertyInlineCaches.data[c->index];
    *c->unlinked = (DFGUnlinkedPropertyInlineCache){
        .base = { .bytecodeIndex = origin.bytecodeIndex, .accessType = (uint8_t)type, .preconfiguredCacheType = (uint8_t)cacheType, .identifier = identifier, .slowOperation = slowOperationFor(type) },
        .callSiteIndex = (CallSiteIndex)callSite, .codeOrigin = origin,
    };
    DFG_ASSERT(result == InvalidReg || result == c->registers->resultGPR);
    const PropertyInlineCacheRegisters *r = &c->registers->cache;
    const bool isPutById = cacheType == CacheType_PutByIdReplace;
    const GPRReg to[3] = { r->baseGPR, isPutById ? r->valueGPR : r->extraGPR, r->extra2GPR != InvalidReg ? r->extra2GPR : r->valueGPR };
    shuffleRegisters(M, count, values, to);
    if (r->arrayProfileGPR != InvalidReg)
        addPtr_irr(M, T(offsetof(DFGJITData, dummyArrayProfile)), jitDataRegister, r->arrayProfileGPR);
    return c;
}
static void cacheOnlyForCells(Cache *c, GPRReg value)
{
    J *j = c->jit;
    JumpList_append(M, &c->notCells, branchIfNotCell(M, value));
}
static void endCache(Cache *c)
{
    J *j = c->jit;
    c->done = MacroAssembler_label(M);
    if (c->notCells.size)
        SELF(addSlowPathGenerator)(j, generateSlowOperation, c);
    if (c->handlerCases.size)
        SELF(addSlowPathGenerator)(j, generateHandlerCases, c);
}
static void emitCache(Cache *c)
{
    J *j = c->jit;
    SELF(loadPropertyInlineCache)(j, c->index, c->registers->cache.propertyCacheGPR);
    emitHandlerDispatch(j, c->registers->cache.propertyCacheGPR);
    endCache(c);
}
void DFGSpeculativeJIT_emitCacheByVal(J *j, AccessType type, GPRReg result, uint32_t count, const GPRReg *values, bool mayBeNoCell, SpeculatedType keyType)
{
    Cache *c = beginCache(j, type, CacheType_Unset, (CacheableIdentifier){ 0 }, result, count, values);
    if (mayBeNoCell)
        cacheOnlyForCells(c, c->registers->cache.baseGPR);
    c->unlinked->base.propertyIsString = keyType && !(keyType & ~SpecString);
    c->unlinked->base.propertyIsInt32 = keyType && !(keyType & ~SpecInt32Only);
    c->unlinked->base.propertyIsSymbol = keyType && !(keyType & ~SpecSymbol);
    emitCache(c);
}
/// The structure of the cache's own case, and its offset into scratch.
static void emitInlineStructureCheck(Cache *c, GPRReg base, GPRReg scratch)
{
    J *j = c->jit;
    const GPRReg cache = c->registers->cache.propertyCacheGPR;
    load32_mr(M, (Address){ base, FIELD(JSCell, structureID) }, scratch);
    JumpList_append(M, &c->handlerCases, branch32_crm(M, NotEqual, scratch, (Address){ cache, FIELD(PropertyInlineCache, inlineAccessBaseStructureID) }));
    load32SignedExtendTo64_mr(M, (Address){ cache, FIELD(PropertyInlineCache, byIdSelfEncodedOffset) }, scratch);
}
/// generateGetByIdInlineAccessBaselineDataIC.
static void emitGetByIdCache(Cache *c, CacheType cacheType)
{
    J *j = c->jit;
    const GPRReg base = c->registers->cache.baseGPR, cache = c->registers->cache.propertyCacheGPR, scratch = c->registers->scratch[0], result = c->registers->resultGPR;
    SELF(loadPropertyInlineCache)(j, c->index, cache);
    if (cacheType == CacheType_ArrayLength) {
        load8_mr(M, (Address){ base, FIELD(JSCell, indexingTypeAndMisc) }, scratch);
        JumpList_append(M, &c->handlerCases, branchTest32_cri(M, Zero, scratch, T(IsArray)));
        JumpList_append(M, &c->handlerCases, branchTest32_cri(M, Zero, scratch, T(IndexingShapeMask)));
        load64_mr(M, (Address){ base, FIELD(JSObject, butterfly) }, scratch);
        load32_mr(M, (Address){ scratch, FIELD(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) }, scratch);
        JumpList_append(M, &c->handlerCases, branch32_cri(M, LessThan, scratch, T(0)));
        boxInt32(M, scratch, result);
    } else {
        DFG_ASSERT(cacheType == CacheType_GetByIdSelf || cacheType == CacheType_GetByIdPrototype);
        emitInlineStructureCheck(c, base, scratch);
        GPRReg holder = base;
        if (cacheType == CacheType_GetByIdPrototype) {
            load64_mr(M, (Address){ cache, FIELD(PropertyInlineCache, inlineHolder) }, result);
            holder = result;
        }
        loadPropertyWithEncodedOffset(M, holder, scratch, result);
    }
    endCache(c);
}

static void cachedGetById(J *j, DFGNode *node, GPRReg base, GPRReg result, bool needsBaseCellCheck, AccessType type, CacheType cacheType)
{
    Cache *c = beginCache(j, type, cacheType, DFGNode_cacheableIdentifier(node), result, 1, (GPRReg[]){ base });
    c->unlinked->base.throwsIfAbsent = DFGNode_hasGetByIdData(node) && DFGNode_getByIdData(node)->throwsIfAbsent;
    if (needsBaseCellCheck)
        cacheOnlyForCells(c, c->registers->cache.baseGPR);
    emitGetByIdCache(c, cacheType);
}
static void compileGetByIdOf(J *j, DFGNode *node, AccessType type)
{
    const DFGEdge e = CHILD(0);
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    CacheType cacheType = CacheType_GetByIdSelf;
    if (type != AccessType_GetPrivateNameById) {
        if (CacheableIdentifier_uid(identifier) == JS_ATOM_length)
            cacheType = CacheType_ArrayLength;
        else if (type == AccessType_GetById)
            cacheType = DFGNode_getByIdData(node)->cacheType;
    }
    if (USE(e) == CellUse) {
        DFG_OPERAND(base, SpeculateCell, e);
        const Reg b = DFG_reg(base);
        SELF(flushRegisters)(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        cachedGetById(j, node, b, DFG_reg(result), false, type, cacheType);
        SELF(jsValueResult)(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(USE(e) == UntypedUse);
    DFG_OPERAND(base, JSValue, e);
    const Reg b = DFG_reg(base);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    Jump numberDone = { 0 };
    const bool isNumberPossible = type == AccessType_GetById && (stateOf(j, e)->type & SpecBytecodeNumber) && DFGGraph_isPropertyAbsentFromNumbers(j->graph, realmOf(j, node), identifier);
    if (isNumberPossible) {
        const Jump notNumber = branchIfNotNumber(M, b);
        moveValue(M, ValueUndefined, r, HaveTagRegisters);
        numberDone = MacroAssembler_jump(M);
        Jump_link(M, notNumber);
    }
    cachedGetById(j, node, b, r, true, type, cacheType);
    if (isNumberPossible)
        Jump_link(M, numberDone);
    SELF(jsValueResult)(j, r, node);
}
NODE(GetById) { compileGetByIdOf(j, node, AccessType_GetById); }
NODE(GetByIdFlush) { compileGetByIdOf(j, node, AccessType_GetById); }
NODE(GetByIdDirect) { compileGetByIdOf(j, node, AccessType_GetByIdDirect); }
NODE(GetByIdDirectFlush) { compileGetByIdOf(j, node, AccessType_GetByIdDirect); }
NODE(GetPrivateNameById) { compileGetByIdOf(j, node, AccessType_GetPrivateNameById); }
NODE(GetByIdWithThis)
{
    const bool areCells = USE(CHILD(0)) == CellUse && USE(CHILD(1)) == CellUse;
    DFG_SCOPED base = DFGRegisterOperand_begin(j, areCells ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    DFG_SCOPED thisValue = DFGRegisterOperand_begin(j, areCells ? DFG_SpeculateCell : DFG_JSValue, CHILD(1), false);
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    Cache *c = beginCache(j, AccessType_GetByIdWithThis, CacheType_GetByIdSelf, DFGNode_cacheableIdentifier(node), DFG_reg(result), 2, (GPRReg[]){ b, t });
    if (!areCells) {
        cacheOnlyForCells(c, c->registers->cache.baseGPR);
        cacheOnlyForCells(c, c->registers->cache.extraGPR);
    }
    emitGetByIdCache(c, CacheType_GetByIdSelf);
    SELF(jsValueResult)(j, DFG_reg(result), node);
}

/// generatePutByIdInlineAccessBaselineDataIC: the base is overwritten.
static void compileCachedPutById(J *j, DFGNode *node, AccessType type)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(value, JSValue, CHILD(1));
    const Reg b = DFG_reg(base), v = DFG_reg(value);
    SELF(flushRegisters)(j);
    Cache *c = beginCache(j, type, CacheType_PutByIdReplace, DFGNode_cacheableIdentifier(node), InvalidReg, 2, (GPRReg[]){ b, v });
    const PropertyInlineCacheRegisters *r = &c->registers->cache;
    SELF(loadPropertyInlineCache)(j, c->index, r->propertyCacheGPR);
    emitInlineStructureCheck(c, r->baseGPR, c->registers->scratch[0]);
    storePropertyWithEncodedOffset(M, r->valueGPR, r->baseGPR, c->registers->scratch[0], r->baseGPR);
    endCache(c);
    SELF(noResult)(j, node);
}
NODE(PutById) { compileCachedPutById(j, node, isStrictMode(node) ? AccessType_PutByIdStrict : AccessType_PutByIdSloppy); }
NODE(PutByIdFlush) { DFGSpeculativeJIT_compilePutById(j, node); }
NODE(PutByIdDirect) { compileCachedPutById(j, node, isStrictMode(node) ? AccessType_PutByIdDirectStrict : AccessType_PutByIdDirectSloppy); }
NODE(PutPrivateNameById) { compileCachedPutById(j, node, node->opInfo2 == PrivateFieldPutKind_Define ? AccessType_DefinePrivateNameById : AccessType_SetPrivateNameById); }

NODE(InById)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    const Reg b = DFG_reg(base);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    Cache *c = beginCache(j, AccessType_InById, CacheType_InByIdSelf, DFGNode_cacheableIdentifier(node), DFG_reg(result), 1, (GPRReg[]){ b });
    const GPRReg scratch = c->registers->scratch[0], cache = c->registers->cache.propertyCacheGPR;
    SELF(loadPropertyInlineCache)(j, c->index, cache);
    load32_mr(M, (Address){ c->registers->cache.baseGPR, FIELD(JSCell, structureID) }, scratch);
    JumpList_append(M, &c->handlerCases, branch32_crm(M, NotEqual, scratch, (Address){ cache, FIELD(PropertyInlineCache, inlineAccessBaseStructureID) }));
    moveValue(M, ValueTrue, DFG_reg(result), HaveTagRegisters);
    endCache(c);
    SELF(blessedBooleanResult)(j, DFG_reg(result), node);
}
NODE(InByVal)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(key, JSValue, CHILD(1));
    const Reg b = DFG_reg(base), k = DFG_reg(key);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    emitCache(beginCache(j, AccessType_InByVal, CacheType_Unset, (CacheableIdentifier){ 0 }, DFG_reg(result), 2, (GPRReg[]){ b, k }));
    SELF(blessedBooleanResult)(j, DFG_reg(result), node);
}
/// Places whose key is a symbol: private names and brands.
static Cache *beginSymbolCache(J *j, AccessType type, GPRReg result, uint32_t count, const GPRReg *values)
{
    Cache *c = beginCache(j, type, CacheType_Unset, (CacheableIdentifier){ 0 }, result, count, values);
    c->unlinked->base.propertyIsSymbol = true;
    return c;
}
static void compileHasPrivate(J *j, DFGNode *node, AccessType type)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(key, SpeculateCell, CHILD(1));
    const Reg b = DFG_reg(base), k = DFG_reg(key);
    SELF(speculateCellKind)(j, CHILD(1), k, SymbolUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    emitCache(beginSymbolCache(j, type, DFG_reg(result), 2, (GPRReg[]){ b, k }));
    SELF(blessedBooleanResult)(j, DFG_reg(result), node);
}
NODE(HasPrivateName) { compileHasPrivate(j, node, AccessType_HasPrivateName); }
NODE(HasPrivateBrand) { compileHasPrivate(j, node, AccessType_HasPrivateBrand); }
NODE(GetPrivateName)
{
    DFG_ASSERT(USE(CHILD(0)) == CellUse || USE(CHILD(0)) == UntypedUse);
    DFG_ASSERT(USE(CHILD(1)) == SymbolUse);
    DFG_SCOPED base = DFGRegisterOperand_begin(j, USE(CHILD(0)) == CellUse ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    DFG_OPERAND(key, SpeculateCell, CHILD(1));
    const Reg b = DFG_reg(base), k = DFG_reg(key);
    SELF(speculateCellKind)(j, CHILD(1), k, SymbolUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    Cache *c = beginSymbolCache(j, AccessType_GetPrivateName, DFG_reg(result), 2, (GPRReg[]){ b, k });
    if (!isType(j, CHILD(0), SpecCell))
        cacheOnlyForCells(c, c->registers->cache.baseGPR);
    emitCache(c);
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(PutPrivateName)
{
    const bool isDefine = node->opInfo2 == PrivateFieldPutKind_Define;
    const bool isCell = USE(CHILD(0)) == CellUse || USE(CHILD(0)) == KnownCellUse;
    const bool isSlow = !isCell || HashMap_find(&j->graph->slowPutByVal, (uintptr_t)node);
    DFG_ASSERT(isCell || USE(CHILD(0)) == UntypedUse);
    DFG_SCOPED base = DFGRegisterOperand_begin(j, isSlow ? DFG_JSValue : DFG_SpeculateCell, CHILD(0), isSlow && isCell);
    DFG_OPERAND(key, SpeculateCell, CHILD(1));
    DFG_OPERAND(value, JSValue, CHILD(2));
    const Reg b = DFG_reg(base), k = DFG_reg(key), v = DFG_reg(value);
    if (isSlow && isCell)
        SELF(speculate)(j, CHILD(0));
    SELF(speculateCellKind)(j, CHILD(1), k, SymbolUse);
    SELF(flushRegisters)(j);
    if (isSlow)
        CALL(isDefine ? OPERATION(PutByValDefinePrivateFieldGeneric) : OPERATION(PutByValSetPrivateFieldGeneric), InvalidReg, GLOBAL, REG(b), REG(k), REG(v));
    else
        emitCache(beginSymbolCache(j, isDefine ? AccessType_DefinePrivateNameByVal : AccessType_SetPrivateNameByVal, InvalidReg, 3, (GPRReg[]){ b, k, v }));
    SELF(noResult)(j, node);
}
static void compilePrivateBrand(J *j, DFGNode *node, AccessType type)
{
    DFG_ASSERT(USE(CHILD(0)) == CellUse);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(brand, SpeculateCell, CHILD(1));
    const Reg b = DFG_reg(base), k = DFG_reg(brand);
    SELF(speculateCellKind)(j, CHILD(1), k, SymbolUse);
    SELF(flushRegisters)(j);
    emitCache(beginSymbolCache(j, type, InvalidReg, 2, (GPRReg[]){ b, k }));
    SELF(noResult)(j, node);
}
NODE(CheckPrivateBrand) { compilePrivateBrand(j, node, AccessType_CheckPrivateBrand); }
NODE(SetPrivateBrand) { compilePrivateBrand(j, node, AccessType_SetPrivateBrand); }

NODE(DeleteById)
{
    const bool isStrict = isStrictMode(node), isCell = USE(CHILD(0)) == CellUse;
    DFG_ASSERT(isCell || USE(CHILD(0)) == UntypedUse);
    DFG_SCOPED base = DFGRegisterOperand_begin(j, isCell ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    const Reg b = DFG_reg(base);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    if (isCell)
        emitCache(beginCache(j, isStrict ? AccessType_DeleteByIdStrict : AccessType_DeleteByIdSloppy, CacheType_Unset, DFGNode_cacheableIdentifier(node), DFG_reg(result), 1, (GPRReg[]){ b }));
    else
        CALL(isStrict ? OPERATION(DeleteByIdStrictGeneric) : OPERATION(DeleteByIdSloppyGeneric), DFG_reg(result), GLOBAL, REG(b), IMM(DFGNode_cacheableIdentifier(node).bits));
    SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
}
NODE(DeleteByVal)
{
    const bool isStrict = isStrictMode(node), isCell = USE(CHILD(0)) == CellUse;
    DFG_SCOPED base = DFGRegisterOperand_begin(j, isCell ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    DFG_OPERAND_MANUAL(key, JSValue, CHILD(1));
    const Reg b = DFG_reg(base), k = DFG_reg(key);
    SELF(speculate)(j, CHILD(1));
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    if (isCell)
        emitCache(beginCache(j, isStrict ? AccessType_DeleteByValStrict : AccessType_DeleteByValSloppy, CacheType_Unset, (CacheableIdentifier){ 0 }, DFG_reg(result), 2, (GPRReg[]){ b, k }));
    else
        CALL(isStrict ? OPERATION(DeleteByValStrictGeneric) : OPERATION(DeleteByValSloppyGeneric), DFG_reg(result), GLOBAL, REG(b), REG(k));
    SELF(unblessedBooleanResult)(j, DFG_reg(result), node);
}

NODE(InstanceOf)
{
    const bool areCells = USE(CHILD(0)) == CellUse && USE(CHILD(1)) == CellUse;
    DFG_ASSERT(areCells || (USE(CHILD(0)) == UntypedUse && USE(CHILD(1)) == UntypedUse));
    DFG_SCOPED value = DFGRegisterOperand_begin(j, areCells ? DFG_SpeculateCell : DFG_JSValue, CHILD(0), false);
    DFG_SCOPED prototype = DFGRegisterOperand_begin(j, areCells ? DFG_SpeculateCell : DFG_JSValue, CHILD(1), false);
    const Reg v = DFG_reg(value), p = DFG_reg(prototype);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result);
    Jump done = { 0 };
    if (!areCells) {
        const Jump isCell = branchIfCell(M, v);
        moveValue(M, ValueFalse, r, HaveTagRegisters);
        done = MacroAssembler_jump(M);
        Jump_link(M, isCell);
    }
    Cache *c = beginCache(j, AccessType_InstanceOf, CacheType_Unset, (CacheableIdentifier){ 0 }, r, 2, (GPRReg[]){ v, p });
    c->unlinked->base.prototypeIsKnownObject = isType(j, CHILD(1), SpecObject | ~SpecCell);
    if (!areCells)
        cacheOnlyForCells(c, c->registers->cache.extraGPR);
    emitCache(c);
    if (!areCells)
        Jump_link(M, done);
    SELF(blessedBooleanResult)(j, r, node);
}
NODE(InstanceOfMegamorphic)
{
    DFG_OPERAND(value, SpeculateCell, CHILD(0));
    DFG_OPERAND(prototype, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    const Reg v = DFG_reg(value), p = DFG_reg(prototype), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2);
    JumpList slow = { 0 };
    if (!isType(j, CHILD(1), SpecObject))
        JumpList_append(M, &slow, branchIfNotObject(M, p));
    move_rr(M, v, s1);
    const Label loop = MacroAssembler_label(M);
    emitLoadPrototype(M, s1, s2, &slow);
    const Jump isInstance = branch64_crr(M, Equal, s2, p);
    move_rr(M, s2, s1);
    Jump_linkTo(M, branchIfCell(M, s1), loop);
    moveValue(M, ValueFalse, s1, HaveTagRegisters);
    const Jump done = MacroAssembler_jump(M);
    Jump_link(M, isInstance);
    moveValue(M, ValueTrue, s1, HaveTagRegisters);
    Jump_link(M, done);
    SLOW_CALL(&slow, OPERATION(InstanceOfGeneric), s1, GLOBAL, REG(v), REG(p));
    SELF(blessedBooleanResult)(j, s1, node);
}
NODE(InstanceOfCustom)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    DFG_OPERAND(constructor, SpeculateCell, CHILD(1));
    DFG_OPERAND(hasInstance, JSValue, CHILD(2));
    DFG_GPR_TEMPORARY(result);
    const Reg v = DFG_reg(value), c = DFG_reg(constructor), h = DFG_reg(hasInstance), r = DFG_reg(result);
    JumpList slow = { 0 };
    JumpList_append(M, &slow, MacroAssembler_jump(M));
    SLOW_CALL(&slow, OPERATION(InstanceOfCustom), r, GLOBAL, REG(v), REG(c), REG(h));
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(OverridesHasInstance)
{
    const DFGNode *hasInstanceNode = DFGEdge_node(CHILD(1));
    const JSValue defaultFunction = DFGNode_cellOperand(node)->value;
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(hasInstance, JSValue, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    const Reg b = DFG_reg(base), r = DFG_reg(result);
    const bool isKnown = DFGNode_hasConstant(hasInstanceNode) && DFGNode_constant(hasInstanceNode)->value == defaultFunction;
    Jump notDefault = { 0 };
    if (!isKnown) {
        const Reg h = DFG_reg(hasInstance);
        move_ir(M, T((int64_t)(uintptr_t)weak(j, (const void *)(uintptr_t)defaultFunction)), r);
        notDefault = branch64_crr(M, NotEqual, h, r);
    }
    test8_cmir(M, Zero, (Address){ b, FIELD(JSCell, flags) }, T(ImplementsDefaultHasInstance), r);
    if (!isKnown) {
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, notDefault);
        move_ir(M, T(1), r);
        Jump_link(M, done);
    }
    SELF(unblessedBooleanResult)(j, r, node);
}

/// The object whose structure the megamorphic tables are asked for: the prototype of texts for a text.
static void emitLookupBase(J *j, DFGNode *node, GPRReg base, GPRReg to)
{
    move_rr(M, base, to);
    const Jump notString = branchIfNotString(M, base);
    move_ir(M, T((int64_t)(uintptr_t)weak(j, JSGlobalObject_stringPrototype(realmOf(j, node)))), to);
    Jump_link(M, notString);
}
NODE(GetByIdMegamorphic)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    const Reg b = DFG_reg(base), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3), s4 = DFG_reg(scratch4);
    emitLookupBase(j, node, b, s4);
    const JumpList slow = loadMegamorphicProperty(M, j->vm, b, s4, InvalidReg, CacheableIdentifier_uid(identifier), s3, s1, s2, s3);
    SLOW_CALL(&slow, OPERATION(GetByIdMegamorphicGeneric), s3, GLOBAL, REG(b), IMM(identifier.bits));
    SELF(jsValueResult)(j, s3, node);
}
NODE(GetByIdWithThisMegamorphic)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(thisValue, JSValue, CHILD(1));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3);
    const JumpList slow = loadMegamorphicProperty(M, j->vm, b, b, InvalidReg, CacheableIdentifier_uid(identifier), s3, s1, s2, s3);
    SLOW_CALL(&slow, OPERATION(GetByIdWithThisMegamorphicGeneric), s3, GLOBAL, REG(b), REG(t), IMM(identifier.bits));
    SELF(jsValueResult)(j, s3, node);
}
NODE(InByIdMegamorphic)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    const Reg b = DFG_reg(base), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3);
    const JumpList slow = hasMegamorphicProperty(M, j->vm, b, InvalidReg, CacheableIdentifier_uid(identifier), s3, s1, s2, s3);
    SLOW_CALL(&slow, OPERATION(InByIdMegamorphicGeneric), s3, GLOBAL, REG(b), IMM(identifier.bits));
    SELF(jsValueResult)(j, s3, node);
}
NODE(PutByIdMegamorphic)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(value, JSValue, CHILD(1));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    const Reg b = DFG_reg(base), v = DFG_reg(value), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3);
    JumpList reallocating = { 0 };
    const JumpList slow = storeMegamorphicProperty(M, j->vm, b, InvalidReg, CacheableIdentifier_uid(identifier), v, s1, s2, s3, &reallocating);
    SLOW_CALL(&slow, isStrictMode(node) ? OPERATION(PutByIdStrictMegamorphicGeneric) : OPERATION(PutByIdSloppyMegamorphicGeneric), InvalidReg, GLOBAL, REG(v), REG(b), IMM(identifier.bits));
    SLOW_CALL(&reallocating, OPERATION(PutByMegamorphicReallocating), InvalidReg, POINTER(j->vm), REG(b), REG(v), REG(s3));
    SELF(noResult)(j, node);
}
NODE(PutByIdWithThis)
{
    DFG_OPERAND(base, JSValue, CHILD(0));
    DFG_OPERAND(thisValue, JSValue, CHILD(1));
    DFG_OPERAND(value, JSValue, CHILD(2));
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue), v = DFG_reg(value);
    SELF(flushRegisters)(j);
    CALL(isStrictMode(node) ? OPERATION(PutByIdWithThisStrict) : OPERATION(PutByIdWithThis), InvalidReg, GLOBAL, REG(b), REG(t), REG(v), IMM(DFGNode_cacheableIdentifier(node).bits));
    SELF(noResult)(j, node);
}
NODE(PutByValWithThis)
{
    DFG_OPERAND(base, JSValue, VARARG(0));
    DFG_OPERAND(thisValue, JSValue, VARARG(1));
    DFG_OPERAND(key, JSValue, VARARG(2));
    DFG_OPERAND(value, JSValue, VARARG(3));
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue), k = DFG_reg(key), v = DFG_reg(value);
    SELF(flushRegisters)(j);
    CALL(isStrictMode(node) ? OPERATION(PutByValWithThisStrict) : OPERATION(PutByValWithThis), InvalidReg, GLOBAL, REG(b), REG(t), REG(k), REG(v));
    SELF(noResult)(j, node);
}

NODE(CheckStructure)
{
    const DFGEdge e = CHILD(0);
    if (USE(e) == CellOrOtherUse) {
        DFG_OPERAND_MANUAL(value, JSValue, e);
        DFG_GPR_TEMPORARY(temp);
        const Reg r = DFG_reg(value);
        const Jump cell = branchIfCell(M, r);
        DFG_TYPE_CHECK(r, e, SpecCell | SpecOther, branchIfNotOther(M, r, DFG_reg(temp)));
        const Jump done = MacroAssembler_jump(M);
        Jump_link(M, cell);
        SELF(emitStructureCheck)(j, node, r, DFG_reg(temp));
        Jump_link(M, done);
    } else {
        DFG_ASSERT(USE(e) == CellUse || USE(e) == KnownCellUse);
        DFG_OPERAND(cell, SpeculateCell, e);
        SELF(emitStructureCheck)(j, node, DFG_reg(cell), InvalidReg);
    }
    SELF(noResult)(j, node);
}
NODE(CheckStructureOrEmpty)
{
    DFG_OPERAND(cell, SpeculateCell, CHILD(0));
    const Reg r = DFG_reg(cell);
    DFGRegisterOperand holder = { 0 };
    const bool needsTemp = DFGNode_structureSet(node)->size > 1;
    if (needsTemp)
        holder = DFGRegisterOperand_temporary(j);
    const bool mayBeEmpty = stateOf(j, CHILD(0))->type & SpecEmpty;
    const Jump isEmpty = mayBeEmpty ? branchIfEmpty(M, r) : (Jump){ 0 };
    SELF(emitStructureCheck)(j, node, r, needsTemp ? DFG_reg(holder) : InvalidReg);
    if (mayBeEmpty)
        Jump_link(M, isEmpty);
    if (needsTemp)
        DFGRegisterOperand_end(&holder);
    SELF(noResult)(j, node);
}
NODE(MatchStructure)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(temp);
    const Reg b = DFG_reg(base), t = DFG_reg(temp);
    const DFGMatchStructureData *data = DFGNode_matchStructureData(node);
    load32_mr(M, (Address){ b, FIELD(JSCell, structureID) }, t);
    int64_t *cases = Arena_allocate(ARENA, data->variants.size * sizeof *cases);
    Vector_for(&data->variants, i)
        cases[i] = (int32_t)StructureID_encode(data->variants.data[i].structure);
    BinarySwitch *binarySwitch = BinarySwitch_new(M, t, cases, data->variants.size, false);
    JumpList done = { 0 };
    for (uint32_t i; BinarySwitch_advance(binarySwitch, &i);) {
        moveValue(M, data->variants.data[i].result ? ValueTrue : ValueFalse, t, HaveTagRegisters);
        JumpList_append(M, &done, MacroAssembler_jump(M));
    }
    SELF(speculationCheck)(j, ExitKind_BadCache, InvalidReg, node, BinarySwitch_fallThrough(binarySwitch), NULL);
    JumpList_link(M, &done);
    SELF(blessedBooleanResult)(j, t, node);
}
NODE(PutStructure)
{
    Structure *from = DFGNode_transition(node)->previous, *to = DFGNode_transition(node)->next;
    const InlineCallFrame *frame = node->origin.semantic.inlineCallFrame;
    DesiredTransitions_addLazily(ARENA, &planOf(j)->transitions, frame ? frame->baselineCodeBlock : NULL, from, to);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_ASSERT(Structure_indexingMode(from) == Structure_indexingMode(to) && Structure_type(from) == Structure_type(to) && !((from->typeInfoBlob ^ to->typeInfoBlob) >> 16 & 0xff));
    storeFence(M);
    store32_im(M, T((int32_t)StructureID_encode(to)), (Address){ DFG_reg(base), FIELD(JSCell, structureID) });
    SELF(noResult)(j, node);
}
NODE(NukeStructureAndSetButterfly)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(storage, Storage, CHILD(1));
    const Reg b = DFG_reg(base), s = DFG_reg(storage);
    nukeStructureAndStoreButterfly(M, j->vm, s, b);
    SELF(noResult)(j, node);
}
NODE(GetButterfly)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    const Reg from = DFG_reg(base);
    DFG_GPR_REUSE(result, base);
    load64_mr(M, (Address){ from, FIELD(JSObject, butterfly) }, DFG_reg(result));
    SELF(storageResult)(j, DFG_reg(result), node);
}

static void fillExit(J *j, uint32_t exit, Jump jump) { JumpList_append(M, &j->exitInfo.data[exit].failureJumps, jump); }

static bool couldHaveIndexingHeader(const Structure *s)
{
    return (Structure_indexingType(s) & IndexingShapeMask) || (Structure_type(s) >= FirstTypedArrayType && Structure_type(s) < DataViewType);
}
static const CellAttributes auxiliary = { DoesNotNeedDestruction, HeapCell_Auxiliary };
static Address outOfLine(GPRReg storage, uint32_t slot) { return (Address){ storage, -(int32_t)((slot + 1) * 8 + sizeof(IndexingHeader)) }; }
static uint32_t capacityOf(const Structure *s) { return Structure_outOfLineCapacity(Structure_maxOffset(s)); }
static void allocatePropertyStorageWithIndexingHeader(J *j, DFGNode *node)
{
    const uint32_t oldCapacity = capacityOf(DFGNode_transition(node)->previous), newCapacity = capacityOf(DFGNode_transition(node)->next);
    const int32_t inFront = (int32_t)(newCapacity * 8 + sizeof(IndexingHeader)), vectorLength = FIELD(IndexingHeader, vectorLength) - (int32_t)sizeof(IndexingHeader);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    const Reg b = DFG_reg(base), r = DFG_reg(result), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2);
    load64_mr(M, (Address){ b, FIELD(JSObject, butterfly) }, s1);
    load32_mr(M, (Address){ s1, vectorLength }, s1);
    lshift64_ir(M, T(3), s1);
    add64_ir(M, T(inFront), s1);
    JumpList slow = { 0 };
    emitAllocateVariableSized(M, Heap_allocatorTable(j->vm, auxiliary), s1, r, s1, s2, &slow);
    add64_ir(M, T(inFront), r);
    emitFillStorageWithJSEmpty(M, r, -inFront, newCapacity - oldCapacity, s1);
    load64_mr(M, (Address){ b, FIELD(JSObject, butterfly) }, s1);
    for (uint32_t i = 0; i < oldCapacity; i++) {
        load64_mr(M, outOfLine(s1, i), s2);
        store64_rm(M, s2, outOfLine(r, i));
    }
    load32_mr(M, (Address){ s1, vectorLength }, s2);
    const Label loop = MacroAssembler_label(M);
    load64_xr(M, (BaseIndex){ s1, s2, TimesEight, -(int32_t)sizeof(IndexingHeader), 0 }, scratchRegister);
    store64_rx(M, scratchRegister, (BaseIndex){ r, s2, TimesEight, -(int32_t)sizeof(IndexingHeader), 0 });
    Jump_linkTo(M, branchSub32_cir(M, PositiveOrZero, T(1), s2), loop);
    SLOW_CALL(&slow, OPERATION(AllocateComplexPropertyStorage), r, POINTER(j->vm), REG(b), IMM(newCapacity));
    SELF(storageResult)(j, r, node);
}
static void allocateComplexPropertyStorage(J *j, DFGNode *node, uint32_t capacity)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    const Reg b = DFG_reg(base);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    if (capacity)
        CALL(OPERATION(AllocateComplexPropertyStorage), DFG_reg(result), POINTER(j->vm), REG(b), IMM(capacity));
    else
        CALL(OPERATION(AllocateComplexPropertyStorageWithInitialCapacity), DFG_reg(result), POINTER(j->vm), REG(b));
    SELF(storageResult)(j, DFG_reg(result), node);
}
/// Room for `capacity` properties and nothing behind them. The new places are cleared, so a collection may look at them.
static void emitAllocateSimple(J *j, LocalAllocator *allocator, uint32_t capacity, uint32_t cleared, GPRReg r, GPRReg s2, GPRReg s3)
{
    JumpList slow = { 0 };
    emitAllocate(M, r, (JITAllocator){ JITAllocator_Constant, allocator }, s2, s3, &slow, SlowAllocationResult_UndefinedBehavior);
    add64_ir(M, T(capacity * 8 + sizeof(IndexingHeader)), r);
    if (cleared)
        SLOW_CALL(&slow, OPERATION(AllocateSimplePropertyStorage), r, POINTER(j->vm), IMM(capacity));
    else
        SLOW_CALL(&slow, OPERATION(AllocateSimplePropertyStorageWithInitialCapacity), r, POINTER(j->vm));
    for (uint32_t i = cleared; i < capacity; i++)
        store64_im(M, T(0), outOfLine(r, i));
}
NODE(AllocatePropertyStorage)
{
    const DFGTransition *transition = DFGNode_transition(node);
    DFG_ASSERT(!capacityOf(transition->previous) && capacityOf(transition->next) == initialOutOfLineCapacity);
    const bool hasIndexing = couldHaveIndexingHeader(transition->previous);
    if (hasIndexing && Structure_canAllocatePropertyStorageInJIT(transition->previous)) {
        allocatePropertyStorageWithIndexingHeader(j, node);
        return;
    }
    LocalAllocator *allocator = Heap_allocatorFor(j->vm, initialOutOfLineCapacity * 8, auxiliary, false);
    if (!allocator || hasIndexing) {
        allocateComplexPropertyStorage(j, node, 0);
        return;
    }
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    emitAllocateSimple(j, allocator, initialOutOfLineCapacity, 0, DFG_reg(scratch1), DFG_reg(scratch2), DFG_reg(scratch3));
    SELF(storageResult)(j, DFG_reg(scratch1), node);
}
NODE(ReallocatePropertyStorage)
{
    const DFGTransition *transition = DFGNode_transition(node);
    const uint32_t oldCapacity = capacityOf(transition->previous), newCapacity = oldCapacity * outOfLineGrowthFactor;
    DFG_ASSERT(newCapacity == capacityOf(transition->next));
    const bool hasIndexing = couldHaveIndexingHeader(transition->previous);
    if (hasIndexing && Structure_canAllocatePropertyStorageInJIT(transition->previous)) {
        allocatePropertyStorageWithIndexingHeader(j, node);
        return;
    }
    LocalAllocator *allocator = Heap_allocatorFor(j->vm, newCapacity * 8, auxiliary, false);
    if (!allocator || hasIndexing) {
        allocateComplexPropertyStorage(j, node, newCapacity);
        return;
    }
    DFG_OPERAND(oldStorage, Storage, CHILD(1));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    const Reg o = DFG_reg(oldStorage), r = DFG_reg(scratch1), s2 = DFG_reg(scratch2);
    emitAllocateSimple(j, allocator, newCapacity, oldCapacity, r, s2, DFG_reg(scratch3));
    for (uint32_t i = 0; i < oldCapacity; i++) {
        load64_mr(M, outOfLine(o, i), s2);
        store64_rm(M, s2, outOfLine(r, i));
    }
    SELF(storageResult)(j, r, node);
}

/// unboxNumberAsDouble: a fraction on the short way; a whole number, and the exit for what is no number, behind the function.
typedef struct Unbox { Reg boxed, temp, result; uint32_t exit; Jump notDouble; Label done; } Unbox;
static void generateUnbox(J *j, DFGSlowPathGenerator *self)
{
    Unbox *u = self->data;
    Jump_link(M, u->notDouble);
    const Jump notInt32 = branchIfNotInt32(M, u->boxed);
    convertInt32ToDouble_rf(M, u->boxed, u->result);
    Jump_linkTo(M, MacroAssembler_jump(M), u->done);
    Jump_link(M, notInt32);
    fillExit(j, u->exit, branchIfNotNumber(M, u->boxed));
    Jump_linkTo(M, MacroAssembler_jump(M), u->done);
}
static void loadNumberAsDouble(J *j, DFGNode *node, Address from)
{
    DFG_GPR_TEMPORARY(boxed);
    DFG_GPR_TEMPORARY(temp);
    DFG_FPR_TEMPORARY(result);
    Unbox *u = Arena_allocate(ARENA, sizeof *u);
    *u = (Unbox){ .boxed = DFG_reg(boxed), .temp = DFG_reg(temp), .result = DFG_reg(result) };
    load64_mr(M, from, u->boxed);
    unboxDouble(M, u->boxed, u->temp, u->result);
    u->notDouble = branchIfNaN(M, u->result);
    SELF(speculationCheck)(j, ExitKind_BadType, InvalidReg, node, NULL, NULL);
    u->exit = j->exits.size - 1;
    u->done = MacroAssembler_label(M);
    SELF(addSlowPathGenerator)(j, generateUnbox, u);
    SELF(doubleResult)(j, u->result, node);
}
/// boxDoubleAsDouble. A value of the edge that may be an impure NaN is made pure.
static Reg boxedDouble(J *j, DFGEdge e, DFGRegisterOperand *value, DFGRegisterOperand *pure, DFGRegisterOperand *boxed)
{
    Reg f = DFGRegisterOperand_reg(value);
    if (stateOf(j, e)->type & SpecDoubleImpureNaN) {
        purifyNaN_ff(M, f, DFGRegisterOperand_reg(pure));
        f = DFGRegisterOperand_reg(pure);
    }
    boxDouble(M, f, DFGRegisterOperand_reg(boxed));
    return DFGRegisterOperand_reg(boxed);
}
static void loadField(J *j, DFGNode *node, Reg base, int32_t offset)
{
    if (hasDoubleResult(node)) {
        loadNumberAsDouble(j, node, (Address){ base, offset });
        return;
    }
    DFG_GPR_TEMPORARY(result);
    load64_mr(M, (Address){ base, offset }, DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
static void storeField(J *j, DFGEdge valueEdge, Reg base, int32_t offset)
{
    if (USE(valueEdge) == DoubleRepUse) {
        DFG_OPERAND(value, SpeculateDouble, valueEdge);
        DFG_FPR_TEMPORARY(pure);
        DFG_GPR_TEMPORARY(boxed);
        store64_rm(M, boxedDouble(j, valueEdge, &value, &pure, &boxed), (Address){ base, offset });
        return;
    }
    DFG_OPERAND(value, JSValue, valueEdge);
    store64_rm(M, DFG_reg(value), (Address){ base, offset });
}

NODE(GetByOffset)
{
    const int32_t offset = offsetRelativeToBase(DFGNode_storageAccessData(node)->offset);
    DFG_OPERAND(storage, Storage, CHILD(0));
    const Reg from = DFG_reg(storage);
    if (hasDoubleResult(node)) {
        loadNumberAsDouble(j, node, (Address){ from, offset });
        return;
    }
    DFG_GPR_REUSE(result, storage);
    load64_mr(M, (Address){ from, offset }, DFG_reg(result));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(GetGetterSetterByOffset) { DFGSpeculativeJIT_compileGetByOffset(j, node); }
NODE(PutByOffset)
{
    DFG_OPERAND(storage, Storage, CHILD(0));
    const Reg to = DFG_reg(storage);
    SELF(speculate)(j, CHILD(1));
    storeField(j, CHILD(2), to, offsetRelativeToBase(DFGNode_storageAccessData(node)->offset));
    SELF(noResult)(j, node);
}
NODE(GetClosureVar)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    loadField(j, node, DFG_reg(base), FIELD(JSLexicalEnvironment, variables) + (int32_t)node->opInfo * 8);
}
NODE(PutClosureVar)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    storeField(j, CHILD(1), DFG_reg(base), FIELD(JSLexicalEnvironment, variables) + (int32_t)node->opInfo * 8);
    SELF(noResult)(j, node);
}
NODE(GetInternalField)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    loadField(j, node, DFG_reg(base), FIELD(JSInternalFieldObject, internalFields) + (int32_t)node->opInfo * 8);
}
NODE(PutInternalField)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    storeField(j, CHILD(1), DFG_reg(base), FIELD(JSInternalFieldObject, internalFields) + (int32_t)node->opInfo * 8);
    SELF(noResult)(j, node);
}
NODE(GetGlobalVar)
{
    DFG_GPR_TEMPORARY(address);
    move_ir(M, T((int64_t)(uintptr_t)DFGNode_variablePointer(node)), DFG_reg(address));
    loadField(j, node, DFG_reg(address), 0);
}
NODE(GetGlobalLexicalVariable) { DFGSpeculativeJIT_compileGetGlobalVar(j, node); }
NODE(PutGlobalVariable)
{
    DFG_GPR_TEMPORARY(address);
    move_ir(M, T((int64_t)(uintptr_t)DFGNode_variablePointer(node)), DFG_reg(address));
    storeField(j, CHILD(1), DFG_reg(address), 0);
    SELF(noResult)(j, node);
}

static void loadCellField(J *j, DFGNode *node, int32_t offset)
{
    DFG_OPERAND(cell, SpeculateCell, CHILD(0));
    const Reg from = DFG_reg(cell);
    DFG_GPR_REUSE(result, cell);
    load64_mr(M, (Address){ from, offset }, DFG_reg(result));
    SELF(cellResult)(j, DFG_reg(result), node);
}
NODE(GetScope) { loadCellField(j, node, FIELD(JSCallee, scopeChain)); }
NODE(GetEvalScope) { loadCellField(j, node, FIELD(JSCallee, scopeChain)); }
NODE(SkipScope) { loadCellField(j, node, FIELD(JSScope, next)); }
NODE(GetGetter) { loadCellField(j, node, FIELD(GetterSetter, getter)); }
NODE(GetSetter) { loadCellField(j, node, FIELD(GetterSetter, setter)); }
NODE(GetGlobalObject)
{
    DFG_OPERAND(object, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg o = DFG_reg(object), r = DFG_reg(result);
    SELF(speculateCellKind)(j, CHILD(0), o, ObjectUse);
    emitLoadStructure(M, o, r);
    load64_mr(M, (Address){ r, FIELD(Structure, realm) }, r);
    SELF(cellResult)(j, r, node);
}
NODE(GetExecutable)
{
    DFG_OPERAND(function, SpeculateCell, CHILD(0));
    const Reg f = DFG_reg(function);
    SELF(speculateCellKind)(j, CHILD(0), f, FunctionUse);
    DFG_GPR_REUSE(result, function);
    const Reg r = DFG_reg(result);
    load64_mr(M, (Address){ f, FIELD(JSFunction, executableOrRareData) }, r);
    const Jump hasExecutable = branchTest64_cri(M, Zero, r, T(1));
    load64_mr(M, (Address){ r, FIELD(FunctionRareData, executable) - 1 }, r);
    Jump_link(M, hasExecutable);
    SELF(cellResult)(j, r, node);
}

NODE(CheckIsConstant)
{
    const DFGEdge e = CHILD(0);
    const ExitKind given = (ExitKind)node->opInfo2, kind = given == ExitKind_Unset ? ExitKind_BadConstantValue : given;
    const JSValue wanted = DFGNode_constant(node)->value;
    if (USE(e) == CellUse) {
        DFG_OPERAND(cell, SpeculateCell, e);
        const Reg r = DFG_reg(cell);
        SELF(speculationCheckJump)(j, kind, r, DFGEdge_node(e), branch64_cri(M, NotEqual, r, T((int64_t)(uintptr_t)weak(j, (const void *)(uintptr_t)wanted))));
    } else {
        DFG_ASSERT(!JSValue_isCell(wanted) || wanted == ValueEmpty);
        DFG_OPERAND(value, JSValue, e);
        const Reg r = DFG_reg(value);
        SELF(speculationCheckJump)(j, kind, r, DFGEdge_node(e), branch64_cri(M, NotEqual, r, T((int64_t)wanted)));
    }
    SELF(noResult)(j, node);
}
NODE(CheckNotEmpty)
{
    DFG_OPERAND(value, JSValue, CHILD(0));
    SELF(speculationCheckJump)(j, ExitKind_TDZFailure, InvalidReg, NULL, branchIfEmpty(M, DFG_reg(value)));
    SELF(noResult)(j, node);
}
NODE(AssertNotEmpty)
{
#if ASSERT_ENABLED
    DFG_OPERAND(value, JSValue, CHILD(0));
    const Jump done = branchIfNotEmpty(M, DFG_reg(value));
    breakpoint(M);
    Jump_link(M, done);
#endif
    SELF(noResult)(j, node);
}
static void loadIdent(J *j, DFGEdge e, Reg string, Reg impl)
{
    SELF(speculateCellKind)(j, e, string, StringUse);
    SELF(speculateStringIdentAndLoadStorage)(j, e, string, impl);
}
NODE(CheckIdent)
{
    const DFGEdge e = CHILD(0);
    DFG_OPERAND(stringOrSymbol, SpeculateCell, e);
    DFG_GPR_TEMPORARY(impl);
    const Reg s = DFG_reg(stringOrSymbol), i = DFG_reg(impl);
    if (USE(e) == StringIdentUse)
        loadIdent(j, e, s, i);
    else {
        DFG_ASSERT(USE(e) == SymbolUse);
        SELF(speculateCellKind)(j, e, s, SymbolUse);
        load64_mr(M, (Address){ s, FIELD(Symbol, symbolImpl) }, i);
    }
    load32_mr(M, (Address){ i, FIELD(StringImpl, atom) }, i);
    SELF(speculationCheckJump)(j, ExitKind_BadIdent, InvalidReg, NULL, branch32_cri(M, NotEqual, i, T((int32_t)(JSAtom)node->opInfo)));
    SELF(noResult)(j, node);
}
NODE(CheckTypeInfoFlags)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    SELF(speculationCheckJump)(j, ExitKind_BadTypeInfoFlags, InvalidReg, NULL, branchTest8_cmi(M, Zero, (Address){ DFG_reg(base), FIELD(JSCell, flags) }, T((uint8_t)node->opInfo)));
    SELF(noResult)(j, node);
}

NODE(ResolveScope)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(OPERATION(ResolveScope), DFG_reg(result), GLOBAL, REG(s), IMM(identifierAt(j, node)));
    SELF(cellResult)(j, DFG_reg(result), node);
}
NODE(ResolveScopeForHoistingFuncDeclInEval)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(OPERATION(ResolveScopeForHoistingFuncDeclInEval), DFG_reg(result), GLOBAL, REG(s), IMM(identifierAt(j, node)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(GetDynamicVar)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(OPERATION(GetDynamicVar), DFG_reg(result), GLOBAL, REG(s), IMM(identifierAt(j, node)), IMM(DFGNode_getPutInfo(node)));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(PutDynamicVar)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    DFG_OPERAND(value, JSValue, CHILD(1));
    const Reg s = DFG_reg(scope), v = DFG_reg(value);
    SELF(flushRegisters)(j);
    CALL(isStrictMode(node) ? OPERATION(PutDynamicVarStrict) : OPERATION(PutDynamicVarSloppy), InvalidReg, GLOBAL, REG(s), REG(v), IMM(identifierAt(j, node)), IMM(DFGNode_getPutInfo(node)));
    SELF(noResult)(j, node);
}
NODE(PushWithScope)
{
    const DFGEdge e = CHILD(1);
    const bool isObject = USE(e) == ObjectUse;
    DFG_ASSERT(isObject || USE(e) == UntypedUse);
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    DFG_SCOPED object = DFGRegisterOperand_begin(j, isObject ? DFG_SpeculateCell : DFG_JSValue, e, false);
    const Reg s = DFG_reg(scope), o = DFG_reg(object);
    if (isObject)
        SELF(speculateCellKind)(j, e, o, ObjectUse);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    if (isObject)
        SELF(callOperationWithoutExceptionCheck)(j, OPERATION(PushWithScopeObject), DFG_reg(result), 3, (EmitArg[]){ GLOBAL, REG(s), REG(o) });
    else
        CALL(OPERATION(PushWithScope), DFG_reg(result), GLOBAL, REG(s), REG(o));
    SELF(cellResult)(j, DFG_reg(result), node);
}

static void compilePutAccessorById(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(accessor, SpeculateCell, CHILD(1));
    const Reg b = DFG_reg(base), a = DFG_reg(accessor);
    SELF(flushRegisters)(j);
    CALL(operation, InvalidReg, GLOBAL, REG(b), IMM(identifierAt(j, node)), IMM(DFGNode_accessorAttributes(node)), REG(a));
    SELF(noResult)(j, node);
}
NODE(PutGetterById) { compilePutAccessorById(j, node, OPERATION(PutGetterById)); }
NODE(PutSetterById) { compilePutAccessorById(j, node, OPERATION(PutSetterById)); }
static void compilePutAccessorByVal(J *j, DFGNode *node, const void *operation)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(key, JSValue, CHILD(1));
    DFG_OPERAND(accessor, SpeculateCell, CHILD(2));
    const Reg b = DFG_reg(base), k = DFG_reg(key), a = DFG_reg(accessor);
    SELF(flushRegisters)(j);
    CALL(operation, InvalidReg, GLOBAL, REG(b), REG(k), IMM(DFGNode_accessorAttributes(node)), REG(a));
    SELF(noResult)(j, node);
}
NODE(PutGetterByVal) { compilePutAccessorByVal(j, node, OPERATION(PutGetterByVal)); }
NODE(PutSetterByVal) { compilePutAccessorByVal(j, node, OPERATION(PutSetterByVal)); }
NODE(PutGetterSetterById)
{
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(getter, JSValue, CHILD(1));
    DFG_OPERAND(setter, JSValue, CHILD(2));
    const Reg b = DFG_reg(base), g = DFG_reg(getter), s = DFG_reg(setter);
    SELF(flushRegisters)(j);
    CALL(OPERATION(PutGetterSetter), InvalidReg, GLOBAL, REG(b), IMM(identifierAt(j, node)), IMM(DFGNode_accessorAttributes(node)), REG(g), REG(s));
    SELF(noResult)(j, node);
}

/// The kind of the key, when the state knows it: the handlers ask no more then.
static void noteKeyType(J *j, Cache *c, DFGEdge key)
{
    if (isType(j, key, SpecString))
        c->unlinked->base.propertyIsString = true;
    else if (isType(j, key, SpecInt32Only))
        c->unlinked->base.propertyIsInt32 = true;
    else if (isType(j, key, SpecSymbol))
        c->unlinked->base.propertyIsSymbol = true;
}
NODE(GetByValWithThis)
{
    DFG_OPERAND_MANUAL(base, JSValue, CHILD(0));
    DFG_OPERAND_MANUAL(thisValue, JSValue, CHILD(1));
    DFG_OPERAND_MANUAL(key, JSValue, CHILD(2));
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue), k = DFG_reg(key);
    for (uint32_t i = 0; i < 3; i++)
        SELF(speculate)(j, CHILD(i));
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    Cache *c = beginCache(j, AccessType_GetByValWithThis, CacheType_Unset, (CacheableIdentifier){ 0 }, DFG_reg(result), 3, (GPRReg[]){ b, t, k });
    if (!isType(j, CHILD(0), SpecCell))
        cacheOnlyForCells(c, c->registers->cache.baseGPR);
    noteKeyType(j, c, CHILD(2));
    emitCache(c);
    SELF(jsValueResult)(j, DFG_reg(result), node);
}

static void appendAll(MacroAssembler *m, JumpList *to, const JumpList *from)
{
    Vector_for(from, i)
        JumpList_append(m, to, from->data[i]);
}
/// loadCacheableIdentifierImpl: the number of the name that a key stands for, or a jump.
static JumpList loadKeyAtom(J *j, DFGEdge e, Reg key, Reg to)
{
    JumpList slow = { 0 };
    Jump symbolDone = { 0 };
    const bool isSymbol = USE(e) == SymbolUse || isType(j, e, SpecSymbol), isString = USE(e) == StringUse || isType(j, e, SpecString);
    if (isSymbol)
        load64_mr(M, (Address){ key, FIELD(Symbol, symbolImpl) }, to);
    else {
        if (!isString) {
            JumpList_append(M, &slow, branchIfNotCell(M, key));
            const Jump string = branchIfType(M, key, StringType, StringType);
            JumpList_append(M, &slow, branchIfNotType(M, key, SymbolType, SymbolType));
            load64_mr(M, (Address){ key, FIELD(Symbol, symbolImpl) }, to);
            symbolDone = MacroAssembler_jump(M);
            Jump_link(M, string);
        }
        load64_mr(M, (Address){ key, FIELD(JSString, fiber) }, to);
        const JumpList notAtom = branchIfNotAtomStringImpl(M, key, to, stateOf(j, e)->type & ~SpecStringIdent & SpecString);
        appendAll(M, &slow, &notAtom);
        if (!isString)
            Jump_link(M, symbolDone);
    }
    load32_mr(M, (Address){ to, FIELD(StringImpl, atom) }, to);
    return slow;
}
static DFGRegisterOperand keyOperand(J *j, DFGEdge e)
{
    const DFGUseKind use = USE(e);
    DFG_ASSERT(use == UntypedUse || use == StringUse || use == SymbolUse);
    DFGRegisterOperand key = DFGRegisterOperand_begin(j, use == UntypedUse ? DFG_JSValue : DFG_SpeculateCell, e, false);
    return key;
}
static void speculateKey(J *j, DFGEdge e, Reg key)
{
    if (USE(e) != UntypedUse)
        SELF(speculateCellKind)(j, e, key, USE(e));
}
NODE(GetByValMegamorphic)
{
    const DFGEdge e = VARARG(1);
    DFG_OPERAND(base, SpeculateCell, VARARG(0));
    DFG_SCOPED key = keyOperand(j, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const Reg b = DFG_reg(base), k = DFG_reg(key), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3), s4 = DFG_reg(scratch4);
    speculateKey(j, e, k);
    JumpList slow = loadKeyAtom(j, e, k, s4);
    emitLookupBase(j, node, b, s1);
    const JumpList more = loadMegamorphicProperty(M, j->vm, b, s1, s4, 0, s3, s1, s2, s3);
    appendAll(M, &slow, &more);
    SLOW_CALL(&slow, OPERATION(GetByValMegamorphicGeneric), s3, GLOBAL, REG(b), REG(k));
    SELF(jsValueResult)(j, s3, node);
}
NODE(GetByValWithThisMegamorphic)
{
    const DFGEdge e = CHILD(2);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_OPERAND(thisValue, JSValue, CHILD(1));
    DFG_OPERAND(key, JSValue, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const Reg b = DFG_reg(base), t = DFG_reg(thisValue), k = DFG_reg(key), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3), s4 = DFG_reg(scratch4);
    JumpList slow = { 0 };
    JumpList_append(M, &slow, branchIfNotCell(M, k));
    JumpList_append(M, &slow, branchIfNotString(M, k));
    load64_mr(M, (Address){ k, FIELD(JSString, fiber) }, s4);
    const JumpList notAtom = branchIfNotAtomStringImpl(M, k, s4, stateOf(j, e)->type & ~SpecStringIdent & SpecString);
    appendAll(M, &slow, &notAtom);
    load32_mr(M, (Address){ s4, FIELD(StringImpl, atom) }, s4);
    const JumpList more = loadMegamorphicProperty(M, j->vm, b, b, s4, 0, s3, s1, s2, s3);
    appendAll(M, &slow, &more);
    SLOW_CALL(&slow, OPERATION(GetByValWithThisMegamorphicGeneric), s3, GLOBAL, REG(b), REG(k), REG(t));
    SELF(jsValueResult)(j, s3, node);
}
NODE(InByValMegamorphic)
{
    const DFGEdge e = CHILD(1);
    DFG_OPERAND(base, SpeculateCell, CHILD(0));
    DFG_SCOPED key = keyOperand(j, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const Reg b = DFG_reg(base), k = DFG_reg(key), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3), s4 = DFG_reg(scratch4);
    speculateKey(j, e, k);
    JumpList slow = loadKeyAtom(j, e, k, s4);
    const JumpList more = hasMegamorphicProperty(M, j->vm, b, s4, 0, s3, s1, s2, s3);
    appendAll(M, &slow, &more);
    SLOW_CALL(&slow, OPERATION(InByValMegamorphicGeneric), s3, GLOBAL, REG(b), REG(k));
    SELF(jsValueResult)(j, s3, node);
}
NODE(PutByValMegamorphic)
{
    const DFGEdge e = VARARG(1);
    DFG_OPERAND(base, SpeculateCell, VARARG(0));
    DFG_SCOPED key = keyOperand(j, e);
    DFG_OPERAND(value, JSValue, VARARG(2));
    DFG_GPR_TEMPORARY(scratch1);
    DFG_GPR_TEMPORARY(scratch2);
    DFG_GPR_TEMPORARY(scratch3);
    DFG_GPR_TEMPORARY(scratch4);
    const Reg b = DFG_reg(base), k = DFG_reg(key), v = DFG_reg(value), s1 = DFG_reg(scratch1), s2 = DFG_reg(scratch2), s3 = DFG_reg(scratch3), s4 = DFG_reg(scratch4);
    speculateKey(j, e, k);
    JumpList slow = loadKeyAtom(j, e, k, s4), reallocating = { 0 };
    const JumpList more = storeMegamorphicProperty(M, j->vm, b, s4, 0, v, s1, s2, s3, &reallocating);
    appendAll(M, &slow, &more);
    SLOW_CALL(&slow, isStrictMode(node) ? OPERATION(PutByValStrictMegamorphicGeneric) : OPERATION(PutByValSloppyMegamorphicGeneric), InvalidReg, GLOBAL, REG(b), REG(k), REG(v));
    SLOW_CALL(&reallocating, OPERATION(PutByMegamorphicReallocating), InvalidReg, POINTER(j->vm), REG(b), REG(v), REG(s3));
    SELF(noResult)(j, node);
}

/// The operands stand in registers that no key takes: 0 the base, then value and attributes, or getter, setter and attributes. `operations`: for any key, for a text, for a name, for a symbol.
static void compileDefineProperty(J *j, DFGNode *node, uint32_t count, const Reg *others, const void *const *operations)
{
    const DFGEdge e = VARARG(1), baseEdge = VARARG(0);
    const DFGUseKind use = USE(e);
    if (use == NumberUse)
        SELF(speculate)(j, e);
    const DFGRegisterOperandKind kind = use == StringUse || use == StringIdentUse || use == SymbolUse ? DFG_SpeculateCell : use == Int32Use ? DFG_SpeculateInt32 : DFG_JSValue;
    DFG_ASSERT(kind != DFG_JSValue || use == UntypedUse || use == NumberUse);
    DFG_SCOPED key = DFGRegisterOperand_begin(j, kind, e, use == NumberUse);
    DFGRegisterOperand temp = { 0 };
    const bool needsTemp = use == Int32Use || use == StringIdentUse;
    if (needsTemp)
        temp = DFGRegisterOperand_temporary(j);
    Reg k = DFG_reg(key);
    SELF(speculateCellKind)(j, baseEdge, others[0], ObjectUse);
    if (use == StringUse || use == SymbolUse)
        SELF(speculateCellKind)(j, e, k, use);
    else if (use == StringIdentUse)
        loadIdent(j, e, k, DFG_reg(temp));
    else if (use == Int32Use)
        boxInt32(M, k, DFG_reg(temp));
    if (use == StringIdentUse)
        load32_mr(M, (Address){ DFG_reg(temp), FIELD(StringImpl, atom) }, DFG_reg(temp));
    if (needsTemp)
        k = DFG_reg(temp);
    const void *operation = operations[use == StringUse ? 1 : use == StringIdentUse ? 2 : use == SymbolUse ? 3 : 0];
    SELF(flushRegisters)(j);
    EmitArg arguments[6] = { GLOBAL, REG(others[0]), REG(k) };
    for (uint32_t i = 1; i < count; i++)
        arguments[2 + i] = REG(others[i]);
    SELF(callOperation)(j, operation, InvalidReg, count + 2, arguments);
    if (needsTemp)
        DFGRegisterOperand_end(&temp);
    SELF(noResult)(j, node);
}
NODE(DefineDataProperty)
{
    DFG_OPERAND(base, SpeculateCell, VARARG(0));
    DFG_OPERAND(value, JSValue, VARARG(2));
    DFG_OPERAND(attributes, SpeculateInt32, VARARG(3));
    static const void *const operations[4] = { OPERATION(DefineDataProperty), OPERATION(DefineDataPropertyString), OPERATION(DefineDataPropertyStringIdent), OPERATION(DefineDataPropertySymbol) };
    compileDefineProperty(j, node, 3, (Reg[]){ DFG_reg(base), DFG_reg(value), DFG_reg(attributes) }, operations);
}
NODE(DefineAccessorProperty)
{
    DFG_OPERAND(base, SpeculateCell, VARARG(0));
    DFG_OPERAND(getter, SpeculateCell, VARARG(2));
    DFG_OPERAND(setter, SpeculateCell, VARARG(3));
    DFG_OPERAND(attributes, SpeculateInt32, VARARG(4));
    static const void *const operations[4] = { OPERATION(DefineAccessorProperty), OPERATION(DefineAccessorPropertyString), OPERATION(DefineAccessorPropertyStringIdent), OPERATION(DefineAccessorPropertySymbol) };
    compileDefineProperty(j, node, 4, (Reg[]){ DFG_reg(base), DFG_reg(getter), DFG_reg(setter), DFG_reg(attributes) }, operations);
}
NODE(SetFunctionName)
{
    DFG_OPERAND(function, SpeculateCell, CHILD(0));
    DFG_OPERAND(name, JSValue, CHILD(1));
    const Reg f = DFG_reg(function), n = DFG_reg(name);
    SELF(flushRegisters)(j);
    CALL(OPERATION(SetFunctionName), InvalidReg, GLOBAL, REG(f), REG(n));
    SELF(noResult)(j, node);
}
NODE(HasStructureWithFlags)
{
    DFG_OPERAND(object, SpeculateCell, CHILD(0));
    const Reg o = DFG_reg(object);
    DFG_GPR_REUSE(result, object);
    const Reg r = DFG_reg(result);
    emitLoadStructure(M, o, r);
    test32_cmir(M, NonZero, (Address){ r, FIELD(Structure, bitField) }, T((int32_t)node->opInfo), r);
    SELF(unblessedBooleanResult)(j, r, node);
}
NODE(GetPrototypeOf)
{
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = USE(e);
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    if (use == ArrayUse || use == FunctionUse || use == FinalObjectUse) {
        DFG_OPERAND(object, SpeculateCell, e);
        const Reg o = DFG_reg(object);
        SELF(speculateCellKind)(j, e, o, use);
        emitLoadStructure(M, o, r);
        const DFGAbstractValue *value = stateOf(j, e);
        bool hasPolyProto = true, hasMonoProto = true;
        if (value->type && !(value->type & ~SpecObject) && DFGStructureAbstractValue_isFinite(&value->structure)) {
            hasPolyProto = hasMonoProto = false;
            for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&value->structure); i++) {
                if (Structure_hasPolyProto(DFGStructureAbstractValue_at(&value->structure, i)))
                    hasPolyProto = true;
                else
                    hasMonoProto = true;
            }
        }
        const Address own = { o, offsetRelativeToBase(knownPolyProtoOffset) };
        if (hasPolyProto && !hasMonoProto)
            load64_mr(M, own, r);
        else {
            load64_mr(M, (Address){ r, FIELD(Structure, prototype) }, r);
            if (hasPolyProto) {
                const Jump isMono = branchIfNotEmpty(M, r);
                load64_mr(M, own, r);
                Jump_link(M, isMono);
            }
        }
        SELF(jsValueResult)(j, r, node);
        return;
    }
    JumpList slow = { 0 };
    if (use == ObjectUse) {
        DFG_OPERAND(object, SpeculateCell, e);
        const Reg o = DFG_reg(object);
        SELF(speculateCellKind)(j, e, o, ObjectUse);
        emitLoadPrototype(M, o, r, &slow);
        SLOW_CALL(&slow, OPERATION(GetPrototypeOfObject), r, GLOBAL, REG(o));
        SELF(jsValueResult)(j, r, node);
        return;
    }
    DFG_ASSERT(use == UntypedUse);
    DFG_OPERAND(value, JSValue, e);
    const Reg v = DFG_reg(value);
    JumpList_append(M, &slow, branchIfNotCell(M, v));
    JumpList_append(M, &slow, branchIfNotObject(M, v));
    emitLoadPrototype(M, v, r, &slow);
    SLOW_CALL(&slow, OPERATION(GetPrototypeOf), r, GLOBAL, REG(v));
    SELF(jsValueResult)(j, r, node);
}

/// What the parser learned from a cache stays in the graph for the phases; no code comes of it.
#define NOTHING(name) NODE(name) { DFGAbstractInterpreter_filterICStatus(j->state, node); SELF(noResult)(j, node); }
NOTHING(FilterCallLinkStatus) NOTHING(FilterGetByStatus) NOTHING(FilterPutByStatus) NOTHING(FilterInByStatus) NOTHING(FilterDeleteByStatus) NOTHING(FilterCheckPrivateBrandStatus) NOTHING(FilterSetPrivateBrandStatus)
#undef NOTHING
