/// The text of a function linked to a realm and a scope: birth, marking, end. After bytecode/CodeBlock.cpp of JavaScriptCore (three-clause BSD). Counters are in CodeBlockTierUp.c, the end of a
/// collection in CodeBlockEndOfCollection.c and jettison() in CodeBlockJettison.c.
#include "CodeBlockWanted.h"
#include "heap.h"
#include "jsc/runtime/JSCell.h"
#include <stdlib.h>
#include <string.h>
#include "CodeLife.h"
#include <time.h>

static void *allocated(size_t count, size_t size)
{
    void *result = count ? calloc(count, size) : NULL;
    if (count && !result)
        crashBecauseMemoryIsExhausted("a CodeBlock");
    return result;
}

static uint32_t approximateMilliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000);
}

void JITCode_ref(JITCode *c) { atomic_fetch_add_explicit(&c->refCount, 1, memory_order_relaxed); }
void JITCode_deref(VM *vm, JITCode *c)
{
    if (atomic_fetch_sub_explicit(&c->refCount, 1, memory_order_acq_rel) == 1)
        c->vtable->destroy(vm, c);
}

static CodeBlock *allocate(VM *vm)
{
    Structure *structure = VM_structureForCellType(vm, CodeBlockType);
    CodeBlock *code = VM_allocateCellFor(vm, structure);
    memset((char *)code + sizeof code->cell, 0, sizeof *code - sizeof code->cell);
    JSCell_initialize(&code->cell, structure);
    SentinelNode_init(&code->incomingCalls);
    code->vm = vm;
    code->creationTime = approximateMilliseconds();
    code->callLinkInfosNeedReconciliationAtGCEnd = code->jitInlineCachesNeedReconciliationAtGCEnd = true;
    CodeBlockSet_add(*VM_codeLife(vm), code);
    return code;
}

/// Copies the constants. A SymbolTable becomes the clone of this realm. True if there is a template among them.
static bool setConstantRegisters(CodeBlock *code)
{
    const UnlinkedCodeBlock *u = code->unlinkedCode;
    bool hasTemplates = false;
    code->constantRegisters = allocated(u->constantRegisterCount, sizeof *code->constantRegisters);
    code->constantRegisterCount = u->constantRegisterCount;
    for (uint32_t i = 0; i < u->constantRegisterCount; i++) {
        JSValue constant = u->constantRegisters[i];
        switch (u->constantsSourceCodeRepresentation ? (SourceCodeRepresentation)u->constantsSourceCodeRepresentation[i] : SourceCodeRepresentation_Other) {
        case SourceCodeRepresentation_LinkTimeConstant:
            constant = JSGlobalObject_linkTimeConstant(code->globalObject, JSValue_asInt32(constant));
            break;
        case SourceCodeRepresentation_Other: case SourceCodeRepresentation_Integer: case SourceCodeRepresentation_Double:
            if (!JSValue_isCell(constant) || constant == ValueEmpty)
                break;
            JSCell *cell = JSValue_asCell(constant);
            if (JSCell_structure(cell) == VM_symbolTableStructure(code->vm)) {
                SymbolTable *clone = JSGlobalObject_symbolTableCacheGet(code->globalObject, (SymbolTable *)cell);
                if (!clone) {
                    clone = SymbolTable_cloneScopePart(code->vm, (SymbolTable *)cell, !u->isBuiltinFunction);
                    if (!clone)
                        crashBecauseMemoryIsExhausted("the names of a scope");
                    JSGlobalObject_symbolTableCacheSet(code->globalObject, (SymbolTable *)cell, clone);
                }
                constant = JSValue_fromCell(clone);
            } else if (JSCell_isTemplateObjectDescriptor(cell))
                hasTemplates = true;
            break;
        }
        code->constantRegisters[i] = constant;
    }
    return hasTemplates;
}

static void addConstant(CodeBlock *code, const void *cell)
{
    for (uint32_t i = code->unlinkedCode->constantRegisterCount; i < code->constantRegisterCount; i++) {
        if (code->constantRegisters[i] == JSValue_fromCell(cell))
            return;
    }
    JSValue *grown = realloc(code->constantRegisters, ((size_t)code->constantRegisterCount + 1) * sizeof *grown);
    if (!grown)
        crashBecauseMemoryIsExhausted("a CodeBlock");
    grown[code->constantRegisterCount] = JSValue_fromCell(cell);
    code->constantRegisters = grown;
    code->constantRegisterCount++;
}

/// A function that the module's environment holds already, made when the environments were set up: its declaration gets the same executable.
static FunctionExecutable *instantiatedModuleFunctionExecutable(JSModuleEnvironment *environment, const FunctionExecutable *topLevel, const UnlinkedFunctionExecutable *u)
{
    const SymbolTableEntry *e = SymbolTable_get(environment->environment.symbolTable, u->name);
    if (!e || e->varKind != VarKind_Scope)
        return NULL;
    JSValue value = *JSLexicalEnvironment_variableAt(&environment->environment, e->offset);
    if (!JSValue_isCell(value) || value == ValueEmpty || JSValue_asCell(value)->type != JSFunctionType)
        return NULL;
    JSCell *executable = JSFunction_executable((JSFunction *)JSValue_asCell(value));
    if (executable->type != FunctionExecutableType)
        return NULL;
    FunctionExecutable *function = (FunctionExecutable *)executable;
    return function->unlinkedExecutable == u && function->topLevelExecutable == topLevel ? function : NULL;
}

/// The link of a record, or NULL. In each of these records it is the first field.
static CallLinkInfo *callLinkInfoOf(MetadataTable *t, OpcodeID op, uint32_t metadataID)
{
    typedef struct none { char empty; } none;
#define HAS(name, operands, metadata, checkpoints, tmps) [op_##name] = _Generic((metadata *)0, \
    OpCall_Metadata *: true, OpCallVarargs_Metadata *: true, OpSuperConstruct_Metadata *: true, OpIteratorOpen_Metadata *: true, OpAsyncIteratorOpen_Metadata *: true, \
    OpIteratorNext_Metadata *: true, OpAsyncIteratorNext_Metadata *: true, default: false),
    static const bool has[numOpcodeIDs] = { FOR_EACH_BYTECODE_ID(HAS) };
#undef HAS
    _Static_assert(!offsetof(OpCall_Metadata, callLinkInfo) && !offsetof(OpCallVarargs_Metadata, callLinkInfo) && !offsetof(OpSuperConstruct_Metadata, callLinkInfo)
        && !offsetof(OpIteratorOpen_Metadata, callLinkInfo) && !offsetof(OpAsyncIteratorOpen_Metadata, callLinkInfo) && !offsetof(OpIteratorNext_Metadata, callLinkInfo)
        && !offsetof(OpAsyncIteratorNext_Metadata, callLinkInfo), "the link is the first field");
    return has[op] ? MetadataTable_get(t, op, metadataID) : NULL;
}

static CallType callTypeFor(OpcodeID op)
{
    if (op == op_construct || op == op_super_construct)
        return CallType_Construct;
    if (op == op_construct_varargs || op == op_super_construct_varargs)
        return CallType_ConstructVarargs;
    if (op == op_call_varargs || op == op_call_varargs_with_spread)
        return CallType_CallVarargs;
    if (op == op_tail_call_varargs)
        return CallType_TailCallVarargs;
    return op == op_tail_call ? CallType_TailCall : CallType_Call;
}

static GetPutInfo withResolveType(GetPutInfo info, ResolveType type) { return (info & ~(uint32_t)GetPutInfo_typeBits) | (uint32_t)type; }
static ResolveType resolveTypeOf(GetPutInfo info) { return (ResolveType)(info & GetPutInfo_typeBits); }
static InitializationMode initializationModeOf(GetPutInfo info) { return (InitializationMode)((info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift); }
static bool isGlobalVariable(ResolveType type) { return type == GlobalVar || type == GlobalVarWithVarInjectionChecks || type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks; }

static void linkResolveScope(CodeBlock *code, const JSInstruction *i, JSScope *scope)
{
    enum { var = 2, resolveType, localScopeDepth };
    OpResolveScope_Metadata *m = MetadataTable_get(code->metadata, op_resolve_scope, (uint32_t)i->metadataID);
    if (i->operands[resolveType] == ResolvedClosureVar)
        __builtin_trap();
    ResolveOp op = JSScope_abstractResolve(code->globalObject, (uint32_t)i->operands[localScopeDepth], scope, code->unlinkedCode->identifiers[i->operands[var]], false, (ResolveType)i->operands[resolveType], InitializationMode_NotInitialization);
    m->resolveType = op.type;
    m->localScopeDepth = op.depth;
    m->globalObject = NULL;
    if (op.lexicalEnvironment) {
        if (op.type == ModuleVar) {
            addConstant(code, op.lexicalEnvironment);
            m->lexicalEnvironment = &op.lexicalEnvironment->scope.object.cell;
        } else
            m->symbolTable = op.lexicalEnvironment->symbolTable;
        return;
    }
    m->constantScope = JSScope_constantScopeForCodeBlock(op.type, code);
    if (op.type == GlobalProperty || op.type == GlobalPropertyWithVarInjectionChecks)
        m->globalLexicalBindingEpoch = JSGlobalObject_globalLexicalBindingEpoch(code->globalObject);
}

static void linkGetFromScope(CodeBlock *code, const JSInstruction *i, JSScope *scope)
{
    enum { var = 2, getPutInfo, localScopeDepth };
    OpGetFromScope_Metadata *m = MetadataTable_get(code->metadata, op_get_from_scope, (uint32_t)i->metadataID);
    GetPutInfo info = (GetPutInfo)i->operands[getPutInfo];
    m->watchpointSet = NULL;
    if (resolveTypeOf(info) == ResolvedClosureVar) {
        m->getPutInfo = withResolveType(info, ClosureVar);
        return;
    }
    ResolveOp op = JSScope_abstractResolve(code->globalObject, (uint32_t)i->operands[localScopeDepth], scope, code->unlinkedCode->identifiers[i->operands[var]], false, resolveTypeOf(info), InitializationMode_NotInitialization);
    m->getPutInfo = withResolveType(info, op.type == ModuleVar ? ClosureVar : op.type);
    if (isGlobalVariable(op.type))
        m->watchpointSet = op.watchpointSet;
    else if (op.structure)
        m->structureID = StructureID_encode(op.structure);
    m->operand = op.operand;
}

static void linkPutToScope(CodeBlock *code, const JSInstruction *i, JSScope *scope, bool isSuspendableBody)
{
    enum { var = 1, value, getPutInfo, symbolTableOrScopeDepth };
    VM *vm = code->vm;
    OpPutToScope_Metadata *m = MetadataTable_get(code->metadata, op_put_to_scope, (uint32_t)i->metadataID);
    GetPutInfo info = (GetPutInfo)i->operands[getPutInfo];
    FireDetail detail = { .what = "a put_to_scope was linked", .about = code };
    m->watchpointSet = NULL;
    if (resolveTypeOf(info) == ResolvedClosureVar) {
        if ((uint32_t)i->operands[var] == UINT32_MAX)
            return;
        SymbolTable *table = (SymbolTable *)JSValue_asCell(code->constantRegisters[i->operands[symbolTableOrScopeDepth]]);
        Lock_lock(&table->lock);
        SymbolTableEntry *e = SymbolTable_get(table, code->unlinkedCode->identifiers[i->operands[var]]);
        if (!e)
            __builtin_trap();
        if (initializationModeOf(info) == InitializationMode_ScopedArgumentInitialization)
            m->watchpointSet = SymbolTable_prepareToWatchScopedArgument(table, e, VirtualRegister_toArgument(i->operands[value]) - 1);
        else
            m->watchpointSet = SymbolTableEntry_prepareToWatch(e);
        Lock_unlock(&table->lock);
        if (m->watchpointSet && isSuspendableBody)
            InlineWatchpointSet_invalidate(vm, m->watchpointSet, &detail);
        return;
    }
    JSAtom ident = code->unlinkedCode->identifiers[i->operands[var]];
    ResolveOp op = JSScope_abstractResolve(code->globalObject, (uint32_t)i->operands[symbolTableOrScopeDepth], scope, ident, true, resolveTypeOf(info), initializationModeOf(info));
    m->getPutInfo = withResolveType(info, op.type);
    if (isGlobalVariable(op.type))
        m->watchpointSet = op.watchpointSet;
    else if (op.type == ClosureVar || op.type == ClosureVarWithVarInjectionChecks) {
        if (op.watchpointSet)
            InlineWatchpointSet_invalidate(vm, op.watchpointSet, &detail);
    } else if (op.structure)
        m->structureID = StructureID_encode(op.structure);
    m->operand = op.operand;
}

static uint32_t bytecodeCostOf(OpcodeID op) { return (uint32_t)strlen(opcodeTraits[op].operands) + (opcodeTraits[op].metadataSize ? 1 : 0) + 1; }

/// The one walk over the text: cost, records, links, names.
static void linkInstructions(CodeBlock *code, JSScope *scope, bool isSuspendableBody)
{
    const UnlinkedCodeBlock *u = code->unlinkedCode;
    uint32_t cost = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        OpcodeID op = (OpcodeID)i.opcodeID;
        cost += bytecodeCostOf(op);
        if (opcodeTraits[op].metadataSize)
            MetadataTable_initializeRecord(code->metadata, &i);
        if (op == op_resolve_scope)
            linkResolveScope(code, &i, scope);
        else if (op == op_get_from_scope)
            linkGetFromScope(code, &i, scope);
        else if (op == op_put_to_scope)
            linkPutToScope(code, &i, scope, isSuspendableBody);
        else if (op == op_new_object)
            ObjectAllocationProfile_initializeProfile(code->vm, code->globalObject, MetadataTable_get(code->metadata, op, (uint32_t)i.metadataID), &code->cell, JSGlobalObject_objectPrototype(code->globalObject), (uint32_t)i.operands[1]);
        else if (op == op_new_array_buffer)
            ArrayAllocationProfile_initializeIndexingMode(MetadataTable_get(code->metadata, op, (uint32_t)i.metadataID), (uint8_t)i.operands[2]);
        else if (op == op_create_rest)
            code->numberOfArgumentsToSkip = (uint8_t)i.operands[1];
        else if (op == op_save_generator_locals)
            cost += (uint32_t)i.operands[3] * bytecodeCostOf(op_put_to_scope) - bytecodeCostOf(op);
        else if (op == op_restore_generator_locals) {
            const BitVector *live = &u->bitVectors[i.operands[1]];
            for (uint32_t k = 0; k < live->bits; k++)
                cost += BitVector_get(live, k) ? bytecodeCostOf(op_get_from_scope) : 0;
            cost -= bytecodeCostOf(op);
        }
        CallLinkInfo *call = callLinkInfoOf(code->metadata, op, (uint32_t)i.metadataID);
        if (call)
            CallLinkInfo_initialize(call, code->vm, code, callTypeFor(op), (CodeOrigin){ NULL, BytecodeIndex_make(offset, 0) });
        offset += i.size;
    }
    code->bytecodeCost = cost;
}

CodeBlock *CodeBlock_create(JSGlobalObject *ctx, FunctionExecutable *owner, UnlinkedCodeBlock *u, JSScope *scope, CodeSpecializationKind kind)
{
    VM *vm = JSGlobalObject_vm(ctx);
    Heap_incrementDeferralDepth(vm);
    CodeBlock *code = allocate(vm);
    code->specializationKind = kind;
    code->numCalleeLocals = u->numCalleeLocals;
    code->numVars = u->numVars;
    code->numParameters = u->numParameters;
    code->unlinkedCode = u;
    code->ownerExecutable = owner;
    code->globalObject = ctx;
    code->instructionsRawPointer = u->instructions;
    if (!UnlinkedCodeBlock_readyProfiles(u))
        crashBecauseMemoryIsExhausted("the profiles of a text");
    if (u->metadata) {
        code->metadata = UnlinkedMetadataTable_link(u->metadata);
        if (!code->metadata && u->metadata->hasMetadata)
            crashBecauseMemoryIsExhausted("the metadata of a CodeBlock");
    }
    if (Options.useJIT)
        code->argumentValueProfiles = allocated(u->numParameters, sizeof *code->argumentValueProfiles);

    bool hasTemplates = setConstantRegisters(code);
    JSModuleEnvironment *moduleEnvironment = NULL;
    if (u->codeType == ModuleCode) {
        moduleEnvironment = (JSModuleEnvironment *)scope;
        uint32_t index = u->moduleEnvironmentSymbolTableConstant;
        if (index >= (uint32_t)FirstConstantRegisterIndex && index <= (uint32_t)INT32_MAX)
            index = VirtualRegister_toConstantIndex((VirtualRegister)index);
        if (index < u->constantRegisterCount)
            code->constantRegisters[index] = JSValue_fromCell(owner->moduleEnvironmentSymbolTable);
    }

    code->functionDecls = allocated(u->functionDeclCount, sizeof *code->functionDecls);
    code->functionExprs = allocated(u->functionExprCount, sizeof *code->functionExprs);
    for (uint32_t i = 0; i < u->functionDeclCount; i++) {
        FunctionExecutable *made = moduleEnvironment ? instantiatedModuleFunctionExecutable(moduleEnvironment, owner->topLevelExecutable, u->functionDecls[i]) : NULL;
        code->functionDecls[i] = made ? made : FunctionExecutable_create(ctx, u->functionDecls[i], owner->topLevelExecutable);
    }
    for (uint32_t i = 0; i < u->functionExprCount; i++)
        code->functionExprs[i] = FunctionExecutable_create(ctx, u->functionExprs[i], owner->topLevelExecutable);

    code->exceptionHandlers = allocated(u->exceptionHandlerCount, sizeof *code->exceptionHandlers);
    code->exceptionHandlerCount = u->exceptionHandlerCount;
    for (uint32_t i = 0; i < u->exceptionHandlerCount; i++) {
        const UnlinkedHandlerInfo *h = &u->exceptionHandlers[i];
        code->exceptionHandlers[i] = (HandlerInfo){ .start = h->start, .end = h->end, .target = h->target, .type = h->type, .nativeCode = LLInt_handleCatch(JSInstructionStream_at(u->instructions, h->target).width) };
    }

    SourceParseMode mode = (SourceParseMode)u->parseMode;
    bool isSuspendableBody = mode == SourceParseMode_GeneratorBodyMode || mode == SourceParseMode_AsyncFunctionBodyMode || mode == SourceParseMode_AsyncArrowFunctionBodyMode || mode == SourceParseMode_AsyncGeneratorBodyMode
        || (u->codeType == ModuleCode && numberOfGeneratorFrameSlots(u));
    linkInstructions(code, scope, isSuspendableBody);
    Heap_writeBarrierOwner(vm, &code->cell);
    if (code->metadata)
        Heap_reportExtraMemoryAllocated(vm, &code->cell, MetadataTable_sizeInBytesForGC(code->metadata));

    for (uint32_t i = 0; hasTemplates && i < u->constantRegisterCount; i++) {
        JSValue constant = code->constantRegisters[i];
        if (!JSValue_isCell(constant) || constant == ValueEmpty || !JSCell_isTemplateObjectDescriptor(JSValue_asCell(constant)))
            continue;
        uint32_t startOffset = JSTemplateObjectDescriptor_startOffset(JSValue_asCell(constant));
        uint32_t endOffset = JSTemplateObjectDescriptor_endOffset(JSValue_asCell(constant));
        JSObject *object = ScriptExecutable_createTemplateObject(ctx, owner->topLevelExecutable, JSValue_asCell(constant), startOffset, endOffset);
        if (!object) {
            code = NULL;
            break;
        }
        WriteBarrier_setSlot(vm, &code->constantRegisters[i], &code->cell, JSValue_fromCell(object));
    }
    Heap_decrementDeferralDepth(vm);
    return JSCell_finishCreation(vm, code);
}

CodeBlock *CodeBlock_createCopy(VM *vm, CodeBlock *other)
{
    Heap_incrementDeferralDepth(vm);
    CodeBlock *code = allocate(vm);
    code->specializationKind = other->specializationKind;
    code->numCalleeLocals = other->numCalleeLocals;
    code->numVars = other->numVars;
    code->numParameters = other->numParameters;
    code->numberOfArgumentsToSkip = other->numberOfArgumentsToSkip;
    code->bytecodeCost = other->bytecodeCost;
    code->unlinkedCode = other->unlinkedCode;
    code->ownerExecutable = other->ownerExecutable;
    code->globalObject = other->globalObject;
    code->instructionsRawPointer = other->instructionsRawPointer;
    code->metadata = other->metadata;
    if (code->metadata)
        MetadataTable_ref(code->metadata);
#define COPY(field, count) \
    code->field = allocated(other->count, sizeof *code->field); \
    if (other->count) \
        memcpy(code->field, other->field, other->count * sizeof *code->field)
    COPY(constantRegisters, constantRegisterCount);
    COPY(exceptionHandlers, exceptionHandlerCount);
    COPY(functionDecls, unlinkedCode->functionDeclCount);
    COPY(functionExprs, unlinkedCode->functionExprCount);
#undef COPY
    code->constantRegisterCount = other->constantRegisterCount;
    code->exceptionHandlerCount = other->exceptionHandlerCount;
    Heap_writeBarrierOwner(vm, &code->cell);
    Heap_decrementDeferralDepth(vm);
    return JSCell_finishCreation(vm, code);
}

static uint32_t timeToLive(JITType type)
{
    bool eager = Options.useEagerCodeBlockJettisonTiming;
    switch (type) {
    case JITType_InterpreterThunk: return eager ? 10 : 5000;
    case JITType_BaselineJIT: return eager ? 30 : 15000;
    case JITType_DFGJIT: return eager ? 40 : 20000;
    case JITType_FTLJIT: return eager ? 120 : 60000;
    case JITType_None: case JITType_HostCallThunk: return UINT32_MAX;
    }
    __builtin_trap();
}

bool CodeBlock_shouldJettisonDueToOldAge(CodeBlock *code, SlotVisitor *v)
{
    (void)v;
    if (Heap_isMarked(code))
        return false;
    if (Options.forceCodeBlockToJettisonDueToOldAge)
        return true;
    return approximateMilliseconds() - code->creationTime >= timeToLive(CodeBlock_jitType(code));
}

bool CodeBlock_shouldVisitStrongly(CodeBlock *code, SlotVisitor *v)
{
    if (Options.forceCodeBlockLiveness)
        return true;
    if (CodeBlock_shouldJettisonDueToOldAge(code, v)) {
        if (Options.verifyGC)
            code->visitChildrenSkippedDueToOldAge = true;
        return false;
    }
    if (code->visitChildrenSkippedDueToOldAge)
        return false;
    return !JITCode_isOptimizingJIT(CodeBlock_jitType(code));
}

static void visitCache(void *opaque, PropertyInlineCache *cache) { PropertyInlineCache_visitAggregate(cache, opaque); }

void CodeBlock_visitChildren(JSCell *cell, SlotVisitor *v)
{
    CodeBlock *code = (CodeBlock *)cell;
    JSCell_visitChildren(cell, v);
    Lock_lock(&code->lock);
    code->visitChildrenSkippedDueToOldAge = false;
    size_t extra = code->metadata ? MetadataTable_sizeInBytesForGC(code->metadata) : 0;
    if (code->jitCode && code->jitCode->vtable && code->jitCode->vtable->sizeInBytes)
        extra += code->jitCode->vtable->sizeInBytes(code->jitCode);
    SlotVisitor_reportExtraMemoryVisited(v, extra);
    SlotVisitor_appendCell(v, JSGlobalObject_cell(code->globalObject));
    SlotVisitor_appendCell(v, code->ownerExecutable);
    SlotVisitor_appendCell(v, code->unlinkedCode);
    if (code->alternative)
        SlotVisitor_appendCell(v, code->alternative);
    if (code->directEvalCodeCache)
        DirectEvalCodeCache_visitAggregate(code->directEvalCodeCache, v);
    for (uint32_t i = 0; i < code->constantRegisterCount; i++)
        SlotVisitor_append(v, code->constantRegisters[i]);
    for (uint32_t i = 0; i < code->unlinkedCode->functionExprCount; i++) {
        if (code->functionExprs[i])
            SlotVisitor_appendCell(v, code->functionExprs[i]);
    }
    for (uint32_t i = 0; i < code->unlinkedCode->functionDeclCount; i++) {
        if (code->functionDecls[i])
            SlotVisitor_appendCell(v, code->functionDecls[i]);
    }
    if (code->metadata) {
        uint32_t count;
        ObjectAllocationProfile *profiles = MetadataTable_records(code->metadata, op_new_object, &count);
        for (uint32_t i = 0; i < count; i++) {
            Structure *structure = ObjectAllocationProfile_structure(&profiles[i]);
            if (structure)
                SlotVisitor_appendCell(v, structure);
        }
    }
    if (code->jitCode && code->jitCode->vtable) {
        if (code->jitCode->vtable->forEachPropertyInlineCache)
            code->jitCode->vtable->forEachPropertyInlineCache(code->jitCode, code, visitCache, v);
        if (code->jitCode->vtable->visitChildren)
            code->jitCode->vtable->visitChildren(code->jitCode, code, v);
    }
    Lock_unlock(&code->lock);
    CodeBlockSet_didVisit(code->vm, code);
}

static void destroyLink(void *opaque, CallLinkInfo *info) { CallLinkInfo_destroy(opaque, info); }

void CodeBlock_destroy(VM *vm, JSCell *cell)
{
    CodeBlock *code = (CodeBlock *)cell;
    CodeBlockSet_remove(*VM_codeLife(vm), code);
    if (code->metadata) {
        UnlinkedMetadataTable *text = MetadataTable_unlinkedMetadata(code->metadata);
        if (text->didOptimize == TriState_Indeterminate)
            text->didOptimize = TriState_False;
    }
    CodeBlock_unlinkOrUpgradeIncomingCalls(vm, code, NULL);
    if (code->jitData)
        CodeBlock_destroyJITData(vm, code);
    if (code->llintGetByIdWatchpointMap)
        CodeBlock_destroyLLIntGetByIdWatchpointMap(code);
    if (code->jitCode)
        JITCode_deref(vm, code->jitCode);
    if (code->metadata) {
        if (atomic_load(&MetadataTable_linkingData(code->metadata)->refCount) == 1)
            MetadataTable_forEachCallLinkInfo(code->metadata, destroyLink, vm);
        MetadataTable_deref(code->metadata);
    }
    CodeBlock_destroyLazyValueProfiles(code);
    if (code->directEvalCodeCache)
        DirectEvalCodeCache_destroy(code->vm, code->directEvalCodeCache);
    free(code->constantRegisters);
    free(code->functionDecls);
    free(code->functionExprs);
    free(code->exceptionHandlers);
    free(code->argumentValueProfiles);
}

void CodeBlock_linkIncomingCall(CodeBlock *code, JSCell *caller, CallLinkInfoBase *base)
{
    (void)caller;
    SentinelLinkedList_push(&code->incomingCalls, &base->node);
}

void CodeBlock_unlinkOrUpgradeIncomingCalls(VM *vm, CodeBlock *code, CodeBlock *newCodeBlock)
{
    SentinelNode toBeRemoved;
    SentinelNode_init(&toBeRemoved);
    SentinelLinkedList_takeFrom(&toBeRemoved, &code->incomingCalls);
    while (SentinelNode_isOnList(&toBeRemoved))
        CallLinkInfo_unlinkOrUpgrade(vm, (CallLinkInfoBase *)toBeRemoved.next, code, newCodeBlock);
}

CodeBlock *CodeBlock_replacement(CodeBlock *code) { return FunctionExecutable_codeBlockFor(code->ownerExecutable, (CodeSpecializationKind)code->specializationKind); }

CodeBlock *CodeBlock_baselineVersion(CodeBlock *code)
{
    JITType type = CodeBlock_jitType(code);
    if (JITCode_isBaselineCode(type))
        return code;
    CodeBlock *result = CodeBlock_replacement(code);
    if (!result) {
        if (!JITCode_isOptimizingJIT(type))
            return code;
        result = code;
    }
    return CodeBlock_baselineAlternative(result);
}

CodeBlock *CodeBlock_newReplacement(CodeBlock *code)
{
    CodeBlock *replacement = CodeBlock_replacement(code);
    CodeBlock *baseline = CodeBlock_baselineVersion(replacement ? replacement : code);
    CodeBlock *result = CodeBlock_createCopy(code->vm, baseline);
    result->alternative = baseline;
    Heap_writeBarrierOwner(code->vm, &result->cell);
    return result;
}

bool CodeBlock_hasOptimizedReplacement(CodeBlock *code)
{
    CodeBlock *replacement = CodeBlock_replacement(code);
    return replacement && CodeBlock_jitType(replacement) > CodeBlock_jitType(code);
}

uint32_t CodeBlock_bytecodeCost(const CodeBlock *code) { return code->bytecodeCost; }

HandlerInfo *CodeBlock_handlerForIndex(CodeBlock *code, uint32_t index)
{
    for (uint32_t i = 0; i < code->exceptionHandlerCount; i++) {
        HandlerInfo *h = &code->exceptionHandlers[i];
        if (h->start <= index && index < h->end)
            return h;
    }
    return NULL;
}

void CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(CodeBlock *code, BytecodeIndex index)
{
    UnlinkedCodeBlock *u = code->unlinkedCode;
    JSInstruction i = JSInstructionStream_at(u->instructions, BytecodeIndex_offset(index));
    OpCatch_Metadata *m = MetadataTable_get(code->metadata, op_catch, (uint32_t)i.metadataID);
    if (atomic_load_explicit(&m->buffer, memory_order_acquire))
        return;
    BytecodeLivenessAnalysis *liveness = UnlinkedCodeBlock_livenessAnalysis(u);
    uint32_t words = liveness->graph.numWords, count = code->numParameters, at = 0;
    uint64_t *live = allocated(words + 1, sizeof *live);
    BytecodeLivenessPropagation_getLivenessInfoAtInstruction(u, &liveness->graph, BytecodeIndex_make(BytecodeIndex_offset(index) + i.size, 0), live);
    for (uint32_t k = 0; k < words; k++)
        count += (uint32_t)__builtin_popcountll(live[k]);
    ValueProfileAndVirtualRegisterBuffer *buffer = ValueProfileAndVirtualRegisterBuffer_create(count);
    if (!buffer)
        crashBecauseMemoryIsExhausted("the profile of a catch");
    for (uint32_t local = 0; local < words * 64; local++) {
        if (live[local / 64] >> local % 64 & 1)
            buffer->data[at++].operand = virtualRegisterForLocal(local);
    }
    for (uint32_t k = 0; k < code->numParameters; k++)
        buffer->data[at++].operand = virtualRegisterForArgumentIncludingThis(k);
    free(live);
    atomic_store_explicit(&m->buffer, buffer, memory_order_release);
}

void CodeBlock_notifyLexicalBindingUpdate(CodeBlock *code)
{
    if (!code->metadata)
        return;
    const UnlinkedCodeBlock *u = code->unlinkedCode;
    SymbolTable *table = JSGlobalObject_globalLexicalEnvironment(code->globalObject)->symbolTable;
    Lock_lock(&code->lock);
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        offset += i.size;
        if (i.opcodeID != op_resolve_scope)
            continue;
        OpResolveScope_Metadata *m = MetadataTable_get(code->metadata, op_resolve_scope, (uint32_t)i.metadataID);
        if (m->resolveType != GlobalProperty && m->resolveType != GlobalPropertyWithVarInjectionChecks)
            continue;
        Lock_lock(&table->lock);
        bool isShadowed = SymbolTable_get(table, u->identifiers[i.operands[2]]);
        Lock_unlock(&table->lock);
        m->globalLexicalBindingEpoch = isShadowed ? 0 : JSGlobalObject_globalLexicalBindingEpoch(code->globalObject);
    }
    Lock_unlock(&code->lock);
}
