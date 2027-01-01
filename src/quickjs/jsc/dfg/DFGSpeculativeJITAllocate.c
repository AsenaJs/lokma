/// Births in the generator of the DFG: objects, lists, functions, scopes, arguments, texts. Each comes inline from the free list of a LocalAllocator, with a call of an operation as its rare way.
/// Follows the functions of the same names in dfg/DFGSpeculativeJIT.cpp, DFGSpeculativeJIT64.cpp and dfg/DFGCallArrayAllocatorSlowPathGenerator.h (two-clause BSD).
///
/// Every field of a cell is written before anything can collect: the values that a birth stores are brought into registers either before the first allocation or without a call behind it.
/// A kind of node of this family that has no body here stops with its name (DFGSpeculativeJITMissing.c).
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "executable.h"
#include "operations.h"
#include "osr.h"
#include "watch.h"

#define NODE(name) void DFGSpeculativeJIT_compile##name(DFGSpeculativeJIT *j, DFGNode *node)
#define MASM j->masm
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define IMM(x) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(x) })
#define PTR(p) IMM((intptr_t)(p))
#define ARGS(...) sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ }
#define CALL(operation, result, ...) DFGSpeculativeJIT_callOperation(j, (const void *)(operation), result, ARGS(__VA_ARGS__))
#define SLOW_CALL(slow, operation, result, ...) DFGSpeculativeJIT_addSlowPathGeneratorForCall(j, &(slow), (const void *)(operation), result, ARGS(__VA_ARGS__))
#define SLOW(slow, jump) JumpList_append(MASM, &(slow), jump)
#define AT(base, field) ((Address){ base, (int32_t)(field) })
#define CHILD(i) node->children.child[i]

Structure *JSGlobalObject_activationStructure(JSGlobalObject *ctx), *JSGlobalObject_generatorFunctionStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFunctionStructure(JSGlobalObject *ctx),
    *JSGlobalObject_asyncGeneratorFunctionStructure(JSGlobalObject *ctx), *JSGlobalObject_directArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_scopedArgumentsStructure(JSGlobalObject *ctx),
    *JSGlobalObject_clonedArgumentsStructure(JSGlobalObject *ctx), *JSFunction_selectStructureForNewFuncExp(JSGlobalObject *ctx, JSCell *executable);
Structure *JSGlobalObject_generatorStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncGeneratorStructure(JSGlobalObject *ctx), *JSGlobalObject_promiseStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx);
Structure *JSGlobalObject_boundFunctionStructure(JSGlobalObject *ctx);
unsigned logElementSize(uint8_t type);
LocalAllocator *VM_weakMapAllocator(VM *vm), *VM_weakSetAllocator(VM *vm);
Structure *VM_cellButterflyStructure(VM *vm, uint8_t indexingMode), *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingMode);
extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
enum {
    baseContiguousVectorLen = 3, baseContiguousVectorLenEmpty = 5, sizeStep = 16,
    maxStorageVectorLength = IndexingHeader_maximumLength - (int)(sizeof(ArrayStorage) / sizeof(JSValue)),
    publicLengthOffset = -8, vectorLengthOffset = -4,
    cellButterflyData = (int)offsetof(JSCellButterfly, values), cellButterflyPublicLength = (int)offsetof(JSCellButterfly, header), cellButterflyVectorLength = cellButterflyPublicLength + 4,
    ArrayWithContiguousMode = IsArray | ContiguousShape, ArrayWithArrayStorageMode = IsArray | ArrayStorageShape, CopyOnWriteArrayWithContiguousMode = IsArray | ContiguousShape | CopyOnWrite,
};
static const CellAttributes cellKind = { DoesNotNeedDestruction, HeapCell_JSCell }, auxiliaryKind = { DoesNotNeedDestruction, HeapCell_Auxiliary };

static JSGlobalObject *realmOf(DFGSpeculativeJIT *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static bool hasAnyArrayStorageShape(uint8_t indexing) { return (indexing & IndexingShapeMask) >= ArrayStorageShape; }
static bool hasIndexedShape(uint8_t indexing) { return (indexing & IndexingShapeMask) >= UndecidedShape; }
static bool hasDoubleShape(uint8_t indexing) { return (indexing & IndexingShapeMask) == DoubleShape; }
static Structure *arrayStructure(DFGSpeculativeJIT *j, DFGNode *node, uint8_t indexing) { return DFGGraph_registerStructure(j->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(realmOf(j, node), indexing)); }
static bool isWatchingHavingABadTime(DFGSpeculativeJIT *j, DFGNode *node)
{
    JSGlobalObject *ctx = realmOf(j, node);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(j->graph, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet);
}

/// emitAllocateJSObjectWithKnownSize. The allocator is asked without making one: the compiler thread may not. Then the birth always takes the rare way.
static void allocateObject(DFGSpeculativeJIT *j, Reg result, const Structure *structure, size_t size, Reg scratch1, Reg scratch2, JumpList *slow)
{
    LocalAllocator *allocator = Heap_allocatorFor(j->vm, size, cellKind, false);
    emitAllocateJSObject(MASM, result, (JITAllocator){ JITAllocator_Constant, allocator }, scratch1, structure, scratch2, slow, SlowAllocationResult_UndefinedBehavior);
}
static void allocateAuxiliary(DFGSpeculativeJIT *j, Reg result, size_t size, Reg scratch1, Reg scratch2, JumpList *slow)
{
    emitAllocate(MASM, result, (JITAllocator){ JITAllocator_Constant, Heap_allocatorFor(j->vm, size, auxiliaryKind, false) }, scratch1, scratch2, slow, SlowAllocationResult_ClearToNull);
}
/// emitAllocateVariableSizedJSObject.
static void allocateVariableSizedObject(DFGSpeculativeJIT *j, Reg result, const Structure *structure, Reg size, Reg scratch1, Reg scratch2, JumpList *slow)
{
    emitAllocateVariableSized(MASM, Heap_allocatorTable(j->vm, cellKind), size, result, scratch1, scratch2, slow);
    emitStoreStructureWithTypeInfo_i(MASM, structure, result);
    store64_im(MASM, TrustedImm(0), AT(result, offsetof(JSObject, butterfly)));
}
static void storeButterfly(DFGSpeculativeJIT *j, Reg storage, Reg object) { store64_rm(MASM, storage, AT(object, offsetof(JSObject, butterfly))); }

/// CallArrayAllocatorSlowPathGenerator and CallArrayAllocatorWithVariableSizeSlowPathGenerator: the operation makes the object, and its butterfly is loaded again into `storage`.
typedef struct SlowArrayBirth {
    JumpList from;
    Label to;
    const void *operation;
    Reg result, storage, size;
    Structure *structure, *structureForLarge;
    uint32_t count;
    EmitArg args[6];
    DFGSilentRegisterSavePlans plans;
} SlowArrayBirth;
static void generateSlowArrayBirth(DFGSpeculativeJIT *j, DFGSlowPathGenerator *self)
{
    SlowArrayBirth *b = self->data;
    JumpList_link(MASM, &b->from);
    DFGSpeculativeJIT_silentSpill(j, &b->plans);
    if (b->structureForLarge) {
        Reg which = regT0;
        for (Reg candidates[] = { regT0, regT1, regT2 }, *c = candidates; which == b->size || which == b->args[3].reg;)
            which = *++c;
        Jump isLarge = branch32_cri(MASM, AboveOrEqual, b->size, TrustedImm(MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH));
        move_ir(MASM, TrustedImm((intptr_t)b->structure), which);
        Jump chosen = MacroAssembler_jump(MASM);
        Jump_link(MASM, isLarge);
        move_ir(MASM, TrustedImm((intptr_t)b->structureForLarge), which);
        Jump_link(MASM, chosen);
        b->args[1] = REG(which);
    }
    DFGSpeculativeJIT_callOperationWithoutExceptionCheck(j, b->operation, b->result, b->count, b->args);
    DFGSpeculativeJIT_silentFill(j, &b->plans);
    DFGSpeculativeJIT_exceptionCheck(j, InvalidReg);
    if (b->storage != InvalidReg)
        load64_mr(MASM, AT(b->result, offsetof(JSObject, butterfly)), b->storage);
    Jump_linkTo(MASM, MacroAssembler_jump(MASM), b->to);
}
static SlowArrayBirth *addSlowArrayBirth(DFGSpeculativeJIT *j, const JumpList *slow, const void *operation, Reg result, Reg storage, uint32_t count, const EmitArg *args)
{
    SlowArrayBirth *b = Arena_allocate(j->graph->arena, sizeof *b);
    *b = (SlowArrayBirth){ .operation = operation, .result = result, .storage = storage, .size = InvalidReg, .count = count };
    memcpy(b->args, args, count * sizeof *args);
    DFGSpeculativeJIT_silentSavePlans(j, &b->plans, result);
    DFGSpeculativeJIT_addSlowPathGenerator(j, generateSlowArrayBirth, b);
    b->from = *slow;
    b->to = MacroAssembler_label(MASM);
    return b;
}

/// emitAllocateRawObject: the object with its butterfly. Everything behind `elements` is a hole, and so are the properties; the caller writes the elements before anything can collect.
static uint32_t optimalContiguousVectorLength(size_t properties, uint32_t vectorLength)
{
    vectorLength = !vectorLength ? baseContiguousVectorLenEmpty : vectorLength < baseContiguousVectorLen ? baseContiguousVectorLen : vectorLength;
    const size_t bytes = (properties + 1 + (size_t)vectorLength) * sizeof(JSValue);
    return (uint32_t)(((bytes + sizeStep - 1) & ~(size_t)(sizeStep - 1)) / sizeof(JSValue) - 1 - properties);
}
static void allocateRawObject(DFGSpeculativeJIT *j, Reg result, Structure *structure, Reg storage, uint32_t elements, uint32_t vectorLength)
{
    const uint8_t indexing = Structure_indexingType(structure);
    const bool hasHeader = hasIndexedShape(indexing);
    const uint32_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structure));
    DFG_ASSERT(vectorLength >= elements && !(Structure_indexingMode(structure) & CopyOnWrite));
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg scratch = DFG_reg(first), scratch2 = DFG_reg(second);
    vectorLength = optimalContiguousVectorLength(properties, vectorLength);
    JumpList slow = { 0 };
    const size_t size = (hasHeader ? vectorLength * sizeof(JSValue) + sizeof(IndexingHeader) : 0) + properties * sizeof(JSValue);
    move_ir(MASM, TrustedImm(0), storage);
    if (size) {
        allocateAuxiliary(j, storage, size, scratch, scratch2, &slow);
        add64_ir(MASM, TrustedImm(properties * sizeof(JSValue) + sizeof(IndexingHeader)), storage);
        if (hasHeader)
            store32_im(MASM, TrustedImm(vectorLength), AT(storage, vectorLengthOffset));
    }
    allocateObject(j, result, structure, sizeof(JSObject) + structure->inlineCapacity * sizeof(JSValue), scratch, scratch2, &slow);
    storeButterfly(j, storage, result);
    emitInitializeInlineStorage(MASM, result, structure->inlineCapacity, scratch);
    addSlowArrayBirth(j, &slow, operationNewRawObject, result, storage, ARGS(PTR(j->vm), PTR(structure), IMM(vectorLength), REG(storage)));
    if (hasHeader && elements < vectorLength)
        (hasDoubleShape(indexing) ? emitFillStorageWithDoubleEmpty : emitFillStorageWithJSEmpty)(MASM, storage, (int32_t)(elements * sizeof(JSValue)), vectorLength - elements, scratch);
    if (hasHeader)
        store32_im(MASM, TrustedImm(elements), AT(storage, publicLengthOffset));
    emitInitializeOutOfLineStorage(MASM, storage, properties, scratch);
}

NODE(NewObject)
{
    Structure *structure = DFGNode_structure(node);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSObject) + structure->inlineCapacity * sizeof(JSValue), scratch1, scratch2, &slow);
    emitInitializeInlineStorage(MASM, r, structure->inlineCapacity, scratch2);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewObject, r, PTR(j->vm), PTR(structure));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(MaterializeNewObject)
{
    Structure *structure = DFGNode_structureSet(node)->list[0];
    const DFGObjectMaterializationData *data = (const DFGObjectMaterializationData *)(uintptr_t)node->opInfo2;
    uint32_t publicLength = 0, vectorLength = 0;
    const bool hasHeader = hasIndexedShape(Structure_indexingType(structure));
    for (uint32_t i = 0; hasHeader && i < data->properties.size; i++) {
        const DFGNode *value = DFGEdge_node(*DFGGraph_varArgChild(j->graph, node, 1 + i));
        if (data->properties.data[i].kind == PublicLengthPLoc)
            publicLength = (uint32_t)JSValue_asInt32(DFGNode_constant(value)->value);
        else if (data->properties.data[i].kind == VectorLengthPLoc)
            vectorLength = (uint32_t)JSValue_asInt32(DFGNode_constant(value)->value);
    }
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(butterfly);
    const Reg r = DFG_reg(result), storage = DFG_reg(butterfly);
    allocateRawObject(j, r, structure, storage, 0, vectorLength);
    if (hasHeader)
        store32_im(MASM, TrustedImm(publicLength), AT(storage, publicLengthOffset));
    for (uint32_t i = 0; i < data->properties.size; i++) {
        const DFGPromotedLocationDescriptor at = data->properties.data[i];
        if (at.kind != IndexedPropertyPLoc && at.kind != NamedPropertyPLoc)
            continue;
        DFG_OPERAND(value, JSValue, *DFGGraph_varArgChild(j->graph, node, 1 + i));
        const Reg v = DFG_reg(value);
        if (at.kind == IndexedPropertyPLoc) {
            store64_rm(MASM, v, AT(storage, at.info * sizeof(JSValue)));
            continue;
        }
        const PropertyOffset offset = Structure_getConcurrently(structure, j->graph->identifiers.data[at.info], NULL);
        DFG_ASSERT(offset != invalidOffset);
        store64_rm(MASM, v, offset < firstOutOfLineOffset ? AT(r, sizeof(JSObject) + offset * 8) : AT(storage, -(int32_t)sizeof(IndexingHeader) - (offset - firstOutOfLineOffset + 1) * 8));
    }
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(CreateThis)
{
    enum { rareDataTag = 1, profile = (int32_t)offsetof(FunctionRareData, objectAllocationProfile) - rareDataTag };
    DFG_OPERAND(callee, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(allocatorOperand);
    DFG_GPR_TEMPORARY(structureOperand);
    DFG_GPR_TEMPORARY(scratchOperand);
    const Reg c = DFG_reg(callee), r = DFG_reg(result), allocator = DFG_reg(allocatorOperand), structure = DFG_reg(structureOperand), scratch = DFG_reg(scratchOperand);
    JumpList slow = { 0 };
    SLOW(slow, branchIfNotType(MASM, c, JSFunctionType, JSFunctionType));
    load64_mr(MASM, AT(c, offsetof(JSFunction, executableOrRareData)), structure);
    SLOW(slow, branchTest64_cri(MASM, Zero, structure, TrustedImm(rareDataTag)));
    load64_mr(MASM, AT(structure, profile), allocator);
    load64_mr(MASM, AT(structure, profile + (int32_t)sizeof(void *)), structure);
    emitAllocate(MASM, r, (JITAllocator){ JITAllocator_Variable, NULL }, allocator, scratch, &slow, SlowAllocationResult_UndefinedBehavior);
    emitStoreStructureWithTypeInfo_r(MASM, structure, r, scratch);
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSObject, butterfly)));
    load8_mr(MASM, AT(structure, offsetof(Structure, inlineCapacity)), scratch);
    Jump isDone = branchTest32_cri(MASM, Zero, scratch, TrustedImm(-1));
    Label loop = MacroAssembler_label(MASM);
    sub32_ir(MASM, TrustedImm(1), scratch);
    store64_ix(MASM, TrustedImm(0), (BaseIndex){ r, scratch, TimesEight, sizeof(JSObject), 0 });
    Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, scratch, TrustedImm(-1)), loop);
    Jump_link(MASM, isDone);
    Jump hasMonoProto = branchTest64_cmi(MASM, NonZero, AT(structure, offsetof(Structure, prototype)), TrustedImm(-1));
    load64_mr(MASM, AT(c, offsetof(JSFunction, executableOrRareData)), scratch);
    load64_mr(MASM, AT(scratch, profile + 2 * (int32_t)sizeof(void *)), scratch);
    store64_rm(MASM, scratch, AT(r, sizeof(JSObject) + knownPolyProtoOffset * sizeof(JSValue)));
    Jump_link(MASM, hasMonoProto);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationCreateThis, r, PTR(realmOf(j, node)), REG(c), IMM(node->opInfo));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(ObjectCreate)
{
    const DFGEdge e = CHILD(0);
    if (DFGEdge_useKind(e) == ObjectUse) {
        DFG_OPERAND(prototype, SpeculateCell, e);
        const Reg p = DFG_reg(prototype);
        DFGSpeculativeJIT_speculateCellKind(j, e, p, ObjectUse);
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationObjectCreateObject, DFG_reg(result), PTR(realmOf(j, node)), REG(p));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(e) == UntypedUse);
    DFG_OPERAND(prototype, JSValue, e);
    const Reg p = DFG_reg(prototype);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationObjectCreate, DFG_reg(result), PTR(realmOf(j, node)), REG(p));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}

static void compileNewFunctionOfKind(DFGSpeculativeJIT *j, DFGNode *node, Structure *structure, const void *operation, const void *operationWithInvalidatedWatchpoint)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    FunctionExecutable *executable = (FunctionExecutable *)JSValue_asCell(DFGNode_cellOperand(node)->value);
    if (InferredValue_isStillValid(&executable->singleton)) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operation, DFG_reg(result), PTR(realmOf(j, node)), REG(s), PTR(executable));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    allocateObject(j, r, DFGGraph_registerStructure(j->graph, structure), sizeof(JSFunction), scratch1, scratch2, &slow);
    store64_rm(MASM, s, AT(r, offsetof(JSFunction, scopeChain)));
    store64_im(MASM, TrustedImm((intptr_t)executable), AT(r, offsetof(JSFunction, executableOrRareData)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationWithInvalidatedWatchpoint, r, PTR(realmOf(j, node)), REG(s), PTR(executable));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
/// selectNewFunctionOperation: builtin, arrow, strict or sloppy.
typedef enum NewFunctionChoice { NewFunction_General, NewFunction_Arrow, NewFunction_Strict, NewFunction_Sloppy } NewFunctionChoice;
static NewFunctionChoice selectNewFunction(const UnlinkedFunctionExecutable *text)
{
    const uint8_t mode = text->parseMode;
    if (text->isBuiltinFunction)
        return NewFunction_General;
    if (mode == SourceParseMode_ArrowFunctionMode || mode == SourceParseMode_AsyncArrowFunctionMode || mode == SourceParseMode_AsyncArrowFunctionBodyMode)
        return NewFunction_Arrow;
    return text->isStrict ? NewFunction_Strict : NewFunction_Sloppy;
}
NODE(NewFunction)
{
    JSCell *cell = JSValue_asCell(DFGNode_cellOperand(node)->value);
    static ExceptionOperationResult (*const operations[][2])(JSGlobalObject *, JSScope *, JSCell *) = {
        [NewFunction_General] = { operationNewFunction, operationNewFunctionWithInvalidatedReallocationWatchpoint },
        [NewFunction_Arrow] = { operationNewArrowFunction, operationNewArrowFunctionWithInvalidatedReallocationWatchpoint },
        [NewFunction_Strict] = { operationNewStrictFunction, operationNewStrictFunctionWithInvalidatedReallocationWatchpoint },
        [NewFunction_Sloppy] = { operationNewSloppyFunction, operationNewSloppyFunctionWithInvalidatedReallocationWatchpoint },
    };
    const NewFunctionChoice choice = selectNewFunction(((const FunctionExecutable *)(const void *)cell)->unlinkedExecutable);
    compileNewFunctionOfKind(j, node, JSFunction_selectStructureForNewFuncExp(realmOf(j, node), cell), operations[choice][0], operations[choice][1]);
}
NODE(NewGeneratorFunction) { compileNewFunctionOfKind(j, node, JSGlobalObject_generatorFunctionStructure(realmOf(j, node)), operationNewGeneratorFunction, operationNewGeneratorFunctionWithInvalidatedReallocationWatchpoint); }
NODE(NewAsyncFunction) { compileNewFunctionOfKind(j, node, JSGlobalObject_asyncFunctionStructure(realmOf(j, node)), operationNewAsyncFunction, operationNewAsyncFunctionWithInvalidatedReallocationWatchpoint); }
NODE(NewAsyncGeneratorFunction) { compileNewFunctionOfKind(j, node, JSGlobalObject_asyncGeneratorFunctionStructure(realmOf(j, node)), operationNewAsyncGeneratorFunction, operationNewAsyncGeneratorFunctionWithInvalidatedReallocationWatchpoint); }

NODE(CreateActivation)
{
    SymbolTable *table = (SymbolTable *)JSValue_asCell(DFGNode_cellOperand(node)->value);
    Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_activationStructure(realmOf(j, node)));
    const JSValue initial = ((const DFGFrozenValue *)(uintptr_t)node->opInfo2)->value;
    DFG_ASSERT(initial == ValueUndefined || initial == ValueEmpty);
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    if (InferredValue_isStillValid(&table->singleton)) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationCreateActivationDirect, DFG_reg(result), PTR(j->vm), PTR(structure), REG(s), PTR(table), IMM(initial));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    const uint32_t variables = table->maxScopeOffset + 1;
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSLexicalEnvironment) + variables * sizeof(JSValue), scratch1, scratch2, &slow);
    store64_rm(MASM, s, AT(r, offsetof(JSScope, next)));
    store64_im(MASM, TrustedImm((intptr_t)table), AT(r, offsetof(JSLexicalEnvironment, symbolTable)));
    for (uint32_t i = 0; i < variables; i++)
        store64_im(MASM, TrustedImm(initial), AT(r, offsetof(JSLexicalEnvironment, variables) + i * sizeof(JSValue)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationCreateActivationDirect, r, PTR(j->vm), PTR(structure), REG(s), PTR(table), IMM(initial));
    DFGSpeculativeJIT_cellResult(j, r, node);
}

NODE(NewArray)
{
    const uint8_t indexing = DFGNode_indexingType(node);
    Structure *structure = arrayStructure(j, node, indexing);
    uint32_t count;
    DFGGraph_children(j->graph, node, &count);
    if (!hasAnyArrayStorageShape(Structure_indexingType(structure))) {
        for (uint32_t i = 0; i < count; i++)
            DFGSpeculativeJIT_speculate(j, *DFGGraph_varArgChild(j->graph, node, i));
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(butterfly);
        const Reg r = DFG_reg(result), storage = DFG_reg(butterfly);
        allocateRawObject(j, r, structure, storage, count, DFGNode_vectorLengthHint(node));
        for (uint32_t i = 0; i < count; i++) {
            const DFGEdge use = *DFGGraph_varArgChild(j->graph, node, i);
            if (hasDoubleShape(indexing)) {
                DFG_OPERAND(value, SpeculateDouble, use);
                storeDouble_fm(MASM, DFG_reg(value), AT(storage, i * sizeof(double)));
            } else {
                DFG_OPERAND_MANUAL(value, JSValue, use);
                store64_rm(MASM, DFG_reg(value), AT(storage, i * sizeof(JSValue)));
            }
        }
        mutatorFence(MASM, j->vm);
        DFGSpeculativeJIT_cellResult(j, r, node);
        return;
    }
    if (!count) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationNewEmptyArray, DFG_reg(result), PTR(j->vm), PTR(structure));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    EncodedJSValue *buffer = VM_scratchBufferForSize(j->vm, count * sizeof(EncodedJSValue))->values;
    for (uint32_t i = 0; i < count; i++)
        DFGSpeculativeJIT_speculate(j, *DFGGraph_varArgChild(j->graph, node, i));
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge use = *DFGGraph_varArgChild(j->graph, node, i);
        if (hasDoubleShape(indexing)) {
            DFG_OPERAND(value, SpeculateDouble, use);
            DFG_GPR_TEMPORARY(boxed);
            boxDouble(MASM, DFG_reg(value), DFG_reg(boxed));
            store64_ra(MASM, DFG_reg(boxed), (AbsoluteAddress){ buffer + i });
        } else {
            DFG_OPERAND_MANUAL(value, JSValue, use);
            store64_ra(MASM, DFG_reg(value), (AbsoluteAddress){ buffer + i });
        }
    }
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationNewArray, DFG_reg(result), PTR(realmOf(j, node)), PTR(structure), PTR(buffer), IMM(count));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
NODE(NewArrayBuffer)
{
    JSCellButterfly *array = (JSCellButterfly *)JSValue_asCell(DFGNode_cellOperand(node)->value);
    Structure *structure = arrayStructure(j, node, DFGNode_indexingMode(node));
    if (hasAnyArrayStorageShape(Structure_indexingType(structure))) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationNewArrayBuffer, DFG_reg(result), PTR(j->vm), PTR(structure), PTR(array));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSObject), scratch1, scratch2, &slow);
    move_ir(MASM, TrustedImm((intptr_t)array->values), scratch1);
    storeButterfly(j, scratch1, r);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewArrayBuffer, r, PTR(j->vm), PTR(structure), PTR(array));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
/// compileAllocateNewArrayWithSize with emitAllocateButterfly. `large`: the structure from MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH on, or NULL if the length was checked before.
static void allocateArrayWithSize(DFGSpeculativeJIT *j, DFGNode *node, Reg r, Reg size, Structure *structure, Structure *large)
{
    DFG_GPR_TEMPORARY(butterfly);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg storage = DFG_reg(butterfly), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    move_ir(MASM, TrustedImm(0), storage);
    SLOW(slow, branch32_cri(MASM, AboveOrEqual, size, TrustedImm(2 * (largeCutoff / sizeStep))));
    move_ir(MASM, TrustedImm(baseContiguousVectorLen), scratch1);
    moveConditionally32_crirrr(MASM, Below, size, TrustedImm(baseContiguousVectorLen), scratch1, size, r);
    move_ir(MASM, TrustedImm(baseContiguousVectorLenEmpty), scratch1);
    moveConditionally32_crirrr(MASM, Equal, size, TrustedImm(0), scratch1, r, r);
    lshift32_rir(MASM, r, TrustedImm(3), scratch1);
    add32_ir(MASM, TrustedImm(sizeof(IndexingHeader)), scratch1);
    emitAllocateVariableSized(MASM, Heap_allocatorTable(j->vm, auxiliaryKind), scratch1, storage, scratch1, scratch2, &slow);
    add64_ir(MASM, TrustedImm(sizeof(IndexingHeader)), storage);
    store32_rm(MASM, size, AT(storage, publicLengthOffset));
    store32_rm(MASM, r, AT(storage, vectorLengthOffset));
    move_ir(MASM, TrustedImm(hasDoubleShape(Structure_indexingType(structure)) ? (int64_t)PNaN_BITS : 0), scratch1);
    Label loop = MacroAssembler_label(MASM);
    sub32_ir(MASM, TrustedImm(1), r);
    store64_rx(MASM, scratch1, (BaseIndex){ storage, r, TimesEight, 0, 0 });
    Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, r, TrustedImm(-1)), loop);
    allocateObject(j, r, structure, sizeof(JSObject), scratch1, scratch2, &slow);
    storeButterfly(j, storage, r);
    mutatorFence(MASM, j->vm);
    SlowArrayBirth *b = addSlowArrayBirth(j, &slow, operationNewArrayWithSize, r, InvalidReg, ARGS(PTR(realmOf(j, node)), PTR(structure), REG(size), REG(storage)));
    b->size = size;
    b->structure = structure;
    b->structureForLarge = large;
}
NODE(NewArrayWithSize)
{
    Structure *structure = arrayStructure(j, node, DFGNode_indexingType(node)), *large = arrayStructure(j, node, ArrayWithArrayStorageMode);
    DFG_OPERAND(size, SpeculateStrictInt32, CHILD(0));
    if (!hasAnyArrayStorageShape(Structure_indexingType(structure))) {
        DFG_GPR_TEMPORARY(result);
        const Reg s = DFG_reg(size), r = DFG_reg(result);
        allocateArrayWithSize(j, node, r, s, structure, large);
        DFGSpeculativeJIT_cellResult(j, r, node);
        return;
    }
    const Reg s = DFG_reg(size);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    const Reg r = DFG_reg(result), which = s == regT1 ? regT2 : regT1;
    Jump isLarge = branch32_cri(MASM, AboveOrEqual, s, TrustedImm(MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH));
    move_ir(MASM, TrustedImm((intptr_t)structure), which);
    Jump chosen = MacroAssembler_jump(MASM);
    Jump_link(MASM, isLarge);
    move_ir(MASM, TrustedImm((intptr_t)large), which);
    Jump_link(MASM, chosen);
    CALL(operationNewArrayWithSize, r, PTR(realmOf(j, node)), REG(which), REG(s), IMM(0));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewArrayWithSizeAndStructure)
{
    DFG_OPERAND(size, SpeculateStrictInt32, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    const Reg s = DFG_reg(size), r = DFG_reg(result);
    DFGSpeculativeJIT_speculationCheckJump(j, ExitKind_OutOfBounds, InvalidReg, NULL, branch32_cri(MASM, AboveOrEqual, s, TrustedImm(MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH)));
    allocateArrayWithSize(j, node, r, s, DFGNode_structure(node), NULL);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewArrayWithSpecies)
{
    const bool isInt32 = DFGEdge_useKind(CHILD(0)) == Int32Use;
    DFG_SCOPED size = DFGRegisterOperand_begin(j, isInt32 ? DFG_SpeculateInt32 : DFG_JSValue, CHILD(0), false);
    DFG_OPERAND(array, SpeculateCell, CHILD(1));
    const Reg s = DFG_reg(size), a = DFG_reg(array);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(isInt32 ? (const void *)operationNewArrayWithSpeciesInt32 : (const void *)operationNewArrayWithSpecies, DFG_reg(result), PTR(realmOf(j, node)), REG(s), REG(a), IMM(DFGNode_indexingType(node)));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}

/// emitGetArgumentCount, emitGetCallee, emitGetArgumentStart: of the function that the node comes from, also of a merged one.
static bool isCountKnown(const DFGNode *node) { const InlineCallFrame *f = node->origin.semantic.inlineCallFrame; return f && !InlineCallFrame_isVarargs(f); }
static void getArgumentCount(DFGSpeculativeJIT *j, const DFGNode *node, Reg length, bool includeThis)
{
    const InlineCallFrame *f = node->origin.semantic.inlineCallFrame;
    if (isCountKnown(node)) {
        move_ir(MASM, TrustedImm(f->argumentCountIncludingThis - !includeThis), length);
        return;
    }
    load32_mr(MASM, AT(callFrameRegister, (f ? f->argumentCountRegister : CallFrameSlot_argumentCountIncludingThis) * (int32_t)sizeof(JSValue)), length);
    if (!includeThis)
        sub32_ir(MASM, TrustedImm(1), length);
}
static void getCallee(DFGSpeculativeJIT *j, const DFGNode *node, Reg callee)
{
    const InlineCallFrame *f = node->origin.semantic.inlineCallFrame;
    if (f && !f->isClosureCall)
        move_ir(MASM, TrustedImm((int64_t)f->calleeRecovery->source.constant), callee);
    else
        load64_mr(MASM, AT(callFrameRegister, (f ? f->calleeRecovery->source.virtualReg : CallFrameSlot_callee) * (int32_t)sizeof(JSValue)), callee);
}
static int32_t argumentsStart(DFGSpeculativeJIT *j, const DFGNode *node)
{
    const InlineCallFrame *f = node->origin.semantic.inlineCallFrame;
    if (!f)
        return CallFrameSlot_firstArgument * (int32_t)sizeof(JSValue);
    if (f->argumentsWithFixupCount <= 1)
        return -1 * (int32_t)sizeof(JSValue);
    const ValueRecovery *first = &f->argumentsWithFixup[1];
    DFG_ASSERT(first->technique == DisplacedInJSStack);
    return first->source.virtualReg * (int32_t)sizeof(JSValue);
}
static void getArgumentStart(DFGSpeculativeJIT *j, const DFGNode *node, Reg start) { add64_irr(MASM, TrustedImm(argumentsStart(j, node)), callFrameRegister, start); }

/// CallCreateDirectArgumentsSlowPathGenerator and the lambda in compileCreateClonedArguments.
typedef struct SlowArgumentsBirth {
    JumpList from;
    Label to;
    Structure *structure;
    DFGNode *node;
    uint32_t minCapacity;
    Reg result, length, storage;
    DFGSilentRegisterSavePlans plans;
} SlowArgumentsBirth;
static void addSlowArgumentsBirth(DFGSpeculativeJIT *j, void (*generate)(DFGSpeculativeJIT *, DFGSlowPathGenerator *), SlowArgumentsBirth birth)
{
    SlowArgumentsBirth *b = Arena_allocate(j->graph->arena, sizeof *b);
    *b = birth;
    DFGSpeculativeJIT_silentSavePlans(j, &b->plans, b->result);
    b->to = MacroAssembler_label(MASM);
    DFGSpeculativeJIT_addSlowPathGenerator(j, generate, b);
}
static void generateSlowDirectArguments(DFGSpeculativeJIT *j, DFGSlowPathGenerator *self)
{
    SlowArgumentsBirth *b = self->data;
    JumpList_link(MASM, &b->from);
    DFGSpeculativeJIT_callOperationWithSilentSpill(j, &b->plans, operationCreateDirectArguments, b->result, ARGS(PTR(j->vm), PTR(b->structure), REG(b->length), IMM(b->minCapacity)));
    load32_mr(MASM, AT(b->result, offsetof(DirectArguments, length)), b->length);
    Jump_linkTo(MASM, MacroAssembler_jump(MASM), b->to);
}
/// The six arguments of operationCreateClonedArguments and operationCreateScopedArguments, written straight into their registers: the last one first, it may lie in one of the others.
static void setupArgumentsOfFrame(DFGSpeculativeJIT *j, const DFGNode *node, Structure *structure, Reg last)
{
    if (last == InvalidReg)
        move_ir(MASM, TrustedImm(0), argumentGPR5);
    else
        move_rr(MASM, last, argumentGPR5);
    getCallee(j, node, argumentGPR4);
    getArgumentCount(j, node, argumentGPR3, false);
    getArgumentStart(j, node, argumentGPR2);
    move_ir(MASM, TrustedImm((intptr_t)structure), argumentGPR1);
    move_ir(MASM, TrustedImm((intptr_t)realmOf(j, node)), argumentGPR0);
}
#define ARGUMENTS_OF_FRAME ARGS(REG(argumentGPR0), REG(argumentGPR1), REG(argumentGPR2), REG(argumentGPR3), REG(argumentGPR4), REG(argumentGPR5))
static void generateSlowClonedArguments(DFGSpeculativeJIT *j, DFGSlowPathGenerator *self)
{
    SlowArgumentsBirth *b = self->data;
    JumpList_link(MASM, &b->from);
    DFGSpeculativeJIT_silentSpill(j, &b->plans);
    setupArgumentsOfFrame(j, b->node, b->structure, b->storage);
    DFGSpeculativeJIT_callOperationWithoutExceptionCheck(j, operationCreateClonedArguments, b->result, ARGUMENTS_OF_FRAME);
    DFGSpeculativeJIT_silentFill(j, &b->plans);
    DFGSpeculativeJIT_exceptionCheck(j, InvalidReg);
    Jump_linkTo(MASM, MacroAssembler_jump(MASM), b->to);
}
/// From `count` down to the first: count is a register that is used up.
static void copyArguments(DFGSpeculativeJIT *j, Reg count, BaseIndex from, BaseIndex to, Reg scratch)
{
    Label loop = MacroAssembler_label(MASM);
    sub32_ir(MASM, TrustedImm(1), count);
    from.index = to.index = count;
    from.scale = to.scale = TimesEight;
    load64_xr(MASM, from, scratch);
    store64_rx(MASM, scratch, to);
    Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, count, TrustedImm(-1)), loop);
}

NODE(CreateDirectArguments)
{
    const uint32_t minCapacity = DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->numParameters - 1;
    Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_directArgumentsStructure(realmOf(j, node)));
    const bool isKnown = isCountKnown(node);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(lengthOperand);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second), length = isKnown ? InvalidReg : DFG_reg(lengthOperand);
    const uint32_t known = isKnown ? node->origin.semantic.inlineCallFrame->argumentCountIncludingThis - 1 : 0, capacity = known > minCapacity ? known : minCapacity;
    JumpList slow = { 0 };
    if (isKnown) {
        allocateObject(j, r, structure, sizeof(DirectArguments) + capacity * sizeof(JSValue), scratch1, scratch2, &slow);
        store32_im(MASM, TrustedImm(known), AT(r, offsetof(DirectArguments, length)));
    } else {
        getArgumentCount(j, node, length, false);
        Jump tooFew;
        if (minCapacity)
            tooFew = branch32_cri(MASM, Below, length, TrustedImm(minCapacity));
        lshift32_rir(MASM, length, TrustedImm(3), scratch1);
        add32_ir(MASM, TrustedImm(sizeof(DirectArguments)), scratch1);
        if (minCapacity) {
            Jump done = MacroAssembler_jump(MASM);
            Jump_link(MASM, tooFew);
            move_ir(MASM, TrustedImm(sizeof(DirectArguments) + minCapacity * sizeof(JSValue)), scratch1);
            Jump_link(MASM, done);
        }
        allocateVariableSizedObject(j, r, structure, scratch1, scratch1, scratch2, &slow);
        store32_rm(MASM, length, AT(r, offsetof(DirectArguments, length)));
    }
    store32_im(MASM, TrustedImm(minCapacity), AT(r, offsetof(DirectArguments, minCapacity)));
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(DirectArguments, mappedArguments)));
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(DirectArguments, modifiedArgumentsDescriptor)));
    if (isKnown)
        SLOW_CALL(slow, operationCreateDirectArguments, r, PTR(j->vm), PTR(structure), IMM(known), IMM(minCapacity));
    else
        addSlowArgumentsBirth(j, generateSlowDirectArguments, (SlowArgumentsBirth){ .from = slow, .structure = structure, .minCapacity = minCapacity, .result = r, .length = length });
    getCallee(j, node, scratch1);
    store64_rm(MASM, scratch1, AT(r, offsetof(DirectArguments, callee)));
    const int32_t start = argumentsStart(j, node);
    if (isKnown) {
        for (uint32_t i = 0; i < capacity; i++) {
            load64_mr(MASM, AT(callFrameRegister, start + (int32_t)(i * sizeof(JSValue))), scratch1);
            store64_rm(MASM, scratch1, AT(r, offsetof(DirectArguments, storage) + i * sizeof(JSValue)));
        }
    } else {
        Jump edge;
        if (minCapacity) {
            edge = branch32_cri(MASM, AboveOrEqual, length, TrustedImm(minCapacity));
            move_ir(MASM, TrustedImm(minCapacity), length);
            Jump_link(MASM, edge);
        } else
            edge = branchTest32_cri(MASM, Zero, length, TrustedImm(-1));
        copyArguments(j, length, (BaseIndex){ .base = callFrameRegister, .offset = start }, (BaseIndex){ .base = r, .offset = offsetof(DirectArguments, storage) }, scratch1);
        if (!minCapacity)
            Jump_link(MASM, edge);
    }
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(CreateScopedArguments)
{
    DFG_OPERAND(scope, SpeculateCell, CHILD(0));
    const Reg s = DFG_reg(scope);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    setupArgumentsOfFrame(j, node, JSGlobalObject_scopedArgumentsStructure(realmOf(j, node)), s);
    DFGSpeculativeJIT_callOperation(j, operationCreateScopedArguments, DFG_reg(result), ARGUMENTS_OF_FRAME);
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
NODE(CreateClonedArguments)
{
    Structure *structure = JSGlobalObject_clonedArgumentsStructure(realmOf(j, node));
    if (!isWatchingHavingABadTime(j, node)) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        setupArgumentsOfFrame(j, node, structure, InvalidReg);
        DFGSpeculativeJIT_callOperation(j, operationCreateClonedArguments, DFG_reg(result), ARGUMENTS_OF_FRAME);
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(butterfly);
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(sizeOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg storage = DFG_reg(butterfly), r = DFG_reg(result), size = DFG_reg(sizeOperand), scratch = DFG_reg(first), scratch2 = DFG_reg(second);
    const uint32_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structure));
    const int32_t head = (int32_t)(sizeof(IndexingHeader) + properties * sizeof(JSValue));
    JumpList slow = { 0 };
    getArgumentCount(j, node, size, false);
    move_ir(MASM, TrustedImm(0), storage);
    SLOW(slow, branch32_cri(MASM, AboveOrEqual, size, TrustedImm(maxStorageVectorLength)));
    lshift32_rir(MASM, size, TrustedImm(3), scratch);
    add32_irr(MASM, TrustedImm(head), scratch, scratch2);
    emitAllocateVariableSized(MASM, Heap_allocatorTable(j->vm, auxiliaryKind), scratch2, storage, scratch, r, &slow);
    add64_ir(MASM, TrustedImm(head), storage);
    store32_rm(MASM, size, AT(storage, publicLengthOffset));
    store32_rm(MASM, size, AT(storage, vectorLengthOffset));
    emitInitializeOutOfLineStorage(MASM, storage, properties, scratch);
    allocateObject(j, r, DFGGraph_registerStructure(j->graph, structure), sizeof(ClonedArguments), scratch, scratch2, &slow);
    storeButterfly(j, storage, r);
    getCallee(j, node, scratch);
    store64_rm(MASM, scratch, AT(r, offsetof(ClonedArguments, callee)));
    boxInt32(MASM, size, scratch);
    store64_rm(MASM, scratch, AT(storage, -(int32_t)sizeof(IndexingHeader) - (clonedArgumentsLengthPropertyOffset - firstOutOfLineOffset + 1) * 8));
    getArgumentStart(j, node, scratch);
    Jump done = branchTest32_cri(MASM, Zero, size, TrustedImm(-1));
    copyArguments(j, size, (BaseIndex){ .base = scratch }, (BaseIndex){ .base = storage }, scratch2);
    Jump_link(MASM, done);
    mutatorFence(MASM, j->vm);
    addSlowArgumentsBirth(j, generateSlowClonedArguments, (SlowArgumentsBirth){ .from = slow, .structure = structure, .node = node, .result = r, .storage = storage });
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(CreateRest)
{
    const uint32_t skip = (uint32_t)node->opInfo;
    DFG_GPR_TEMPORARY(lengthOperand);
    const Reg length = DFG_reg(lengthOperand);
    int32_t known = 0;
    if (isCountKnown(node)) {
        known = (int32_t)node->origin.semantic.inlineCallFrame->argumentCountIncludingThis - 1 - (int32_t)skip;
        known = known < 0 ? 0 : known;
        move_ir(MASM, TrustedImm(known), length);
    } else {
        getArgumentCount(j, node, length, true);
        Jump hasRest = branch32_cri(MASM, Above, length, TrustedImm(skip + 1));
        move_ir(MASM, TrustedImm(0), length);
        Jump done = MacroAssembler_jump(MASM);
        Jump_link(MASM, hasRest);
        sub32_ir(MASM, TrustedImm(skip + 1), length);
        Jump_link(MASM, done);
    }
    if (!isWatchingHavingABadTime(j, node)) {
        DFG_GPR_TEMPORARY(startOperand);
        const Reg start = DFG_reg(startOperand);
        getArgumentStart(j, node, start);
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationCreateRest, DFG_reg(result), PTR(realmOf(j, node)), REG(start), IMM(skip), REG(length));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    allocateArrayWithSize(j, node, r, length, arrayStructure(j, node, ArrayWithContiguousMode), NULL);
    DFG_GPR_TEMPORARY(butterfly);
    DFG_GPR_TEMPORARY(valueOperand);
    const Reg storage = DFG_reg(butterfly), value = DFG_reg(valueOperand);
    load64_mr(MASM, AT(r, offsetof(JSObject, butterfly)), storage);
    if (isCountKnown(node))
        move_ir(MASM, TrustedImm(known), length);
    else
        load32_mr(MASM, AT(storage, publicLengthOffset), length);
    Jump isEmpty = branchTest32_cri(MASM, Zero, length, TrustedImm(-1));
    copyArguments(j, length, (BaseIndex){ .base = callFrameRegister, .offset = argumentsStart(j, node) + (int32_t)(skip * sizeof(JSValue)) }, (BaseIndex){ .base = storage }, value);
    Jump_link(MASM, isEmpty);
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}

/// emitAllocateVariableSizedCell<JSCellButterfly> with both lengths: the immutable list of a spread. `length` was compared with maxStorageVectorLength.
static void allocateCellButterfly(DFGSpeculativeJIT *j, Reg result, Reg length, Reg scratch1, Reg scratch2, JumpList *slow)
{
    const Structure *structure = DFGGraph_registerStructure(j->graph, VM_cellButterflyStructure(j->vm, CopyOnWriteArrayWithContiguousMode));
    lshift32_rir(MASM, length, TrustedImm(3), scratch1);
    add32_ir(MASM, TrustedImm(cellButterflyData), scratch1);
    emitAllocateVariableSized(MASM, Heap_allocatorTable(j->vm, cellKind), scratch1, result, scratch1, scratch2, slow);
    emitStoreStructureWithTypeInfo_i(MASM, structure, result);
    store32_rm(MASM, length, AT(result, cellButterflyPublicLength));
    store32_rm(MASM, length, AT(result, cellButterflyVectorLength));
}
/// From the last to the first; a hole becomes undefined.
static void spreadElements(DFGSpeculativeJIT *j, Reg elements, Reg length, Reg result, Reg item, Reg asDouble, JumpList *done)
{
    JumpList_append(MASM, done, branchTest32_cri(MASM, Zero, length, TrustedImm(-1)));
    Label loop = MacroAssembler_label(MASM);
    sub32_ir(MASM, TrustedImm(1), length);
    const BaseIndex from = { elements, length, TimesEight, 0, 0 };
    if (asDouble == InvalidReg) {
        load64_xr(MASM, from, item);
        Jump isValue = branchIfNotEmpty(MASM, item);
        move_ir(MASM, TrustedImm(ValueUndefined), item);
        Jump_link(MASM, isValue);
    } else {
        loadDouble_xf(MASM, from, asDouble);
        Jump isValue = branchIfNotNaN(MASM, asDouble);
        move_ir(MASM, TrustedImm(ValueUndefined), item);
        Jump store = MacroAssembler_jump(MASM);
        Jump_link(MASM, isValue);
        boxDouble(MASM, asDouble, item);
        Jump_link(MASM, store);
    }
    store64_rx(MASM, item, (BaseIndex){ result, length, TimesEight, cellButterflyData, 0 });
    Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, length, TrustedImm(-1)), loop);
    JumpList_append(MASM, done, MacroAssembler_jump(MASM));
}
static void spreadArray(DFGSpeculativeJIT *j, DFGNode *node, Reg argument)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(lengthOperand);
    DFG_FPR_TEMPORARY(doubleOperand);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second), length = DFG_reg(lengthOperand), asDouble = DFG_reg(doubleOperand);
    JumpList slow = { 0 }, done = { 0 };
    load8_mr(MASM, AT(argument, offsetof(JSCell, indexingTypeAndMisc)), scratch1);
    and32_ir(MASM, TrustedImm(IndexingModeMask), scratch1);
    Jump isOwn = branch32_cri(MASM, NotEqual, scratch1, TrustedImm(CopyOnWriteArrayWithContiguousMode));
    load64_mr(MASM, AT(argument, offsetof(JSObject, butterfly)), r);
    add64_ir(MASM, TrustedImm(-cellButterflyData), r);
    JumpList_append(MASM, &done, MacroAssembler_jump(MASM));
    Jump_link(MASM, isOwn);
    and32_ir(MASM, TrustedImm(IndexingShapeMask), scratch1);
    sub32_ir(MASM, TrustedImm(Int32Shape), scratch1);
    SLOW(slow, branch32_cri(MASM, Above, scratch1, TrustedImm(ContiguousShape - Int32Shape)));
    load64_mr(MASM, AT(argument, offsetof(JSObject, butterfly)), length);
    load32_mr(MASM, AT(length, publicLengthOffset), length);
    SLOW(slow, branch32_cri(MASM, Above, length, TrustedImm(maxStorageVectorLength)));
    allocateCellButterfly(j, r, length, scratch1, scratch2, &slow);
    load64_mr(MASM, AT(argument, offsetof(JSObject, butterfly)), scratch1);
    load8_mr(MASM, AT(argument, offsetof(JSCell, indexingTypeAndMisc)), scratch2);
    and32_ir(MASM, TrustedImm(IndexingShapeMask), scratch2);
    Jump isDouble = branch32_cri(MASM, Equal, scratch2, TrustedImm(DoubleShape));
    spreadElements(j, scratch1, length, r, scratch2, InvalidReg, &done);
    Jump_link(MASM, isDouble);
    spreadElements(j, scratch1, length, r, scratch2, asDouble, &done);
    SLOW_CALL(slow, operationSpreadFastArray, r, PTR(realmOf(j, node)), REG(argument));
    JumpList_link(MASM, &done);
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
static void spreadSet(DFGSpeculativeJIT *j, DFGNode *node, Reg argument)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    DFG_GPR_TEMPORARY(lengthOperand);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second), length = DFG_reg(lengthOperand);
    const int32_t storageOffset = offsetof(JSOrderedHashTable, storage);
    JumpList slow = { 0 };
    if (!DFGGraph_tryWatchSetIteratorProtocol(j->graph, DFGEdge_node(CHILD(0)), DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(CHILD(0))))))
        SLOW(slow, MacroAssembler_jump(MASM));
    load64_mr(MASM, AT(argument, storageOffset), scratch1);
    SLOW(slow, branchTest64_cri(MASM, Zero, scratch1, TrustedImm(-1)));
    add64_ir(MASM, TrustedImm(cellButterflyData), scratch1);
    load64_mr(MASM, AT(scratch1, JSOrderedHashTable_aliveEntryCountIndex * (int32_t)sizeof(JSValue)), length);
    SLOW(slow, branchIfNotInt32(MASM, length));
    zeroExtend32ToWord_rr(MASM, length, length);
    load32_mr(MASM, AT(scratch1, JSOrderedHashTable_deletedEntryCountIndex * (int32_t)sizeof(JSValue)), scratch2);
    SLOW(slow, branchTest32_cri(MASM, NonZero, scratch2, TrustedImm(-1)));
    SLOW(slow, branch32_cri(MASM, Above, length, TrustedImm(maxStorageVectorLength)));
    allocateCellButterfly(j, r, length, scratch1, scratch2, &slow);
    load64_mr(MASM, AT(argument, storageOffset), scratch1);
    add64_ir(MASM, TrustedImm(cellButterflyData), scratch1);
    load32_mr(MASM, AT(scratch1, JSOrderedHashTable_capacityIndex * (int32_t)sizeof(JSValue)), scratch2);
    add32_ir(MASM, TrustedImm(JSOrderedHashTable_hashTableStartIndex), scratch2);
    lshift64_ir(MASM, TrustedImm(3), scratch2);
    add64_rr(MASM, scratch2, scratch1);
    static_assert(JSSet_EntrySize == 2, "key and chain");
    Jump done = branchTest32_cri(MASM, Zero, length, TrustedImm(-1));
    Label loop = MacroAssembler_label(MASM);
    sub32_ir(MASM, TrustedImm(1), length);
    add32_rrr(MASM, length, length, scratch2);
    load64_xr(MASM, (BaseIndex){ scratch1, scratch2, TimesEight, 0, 0 }, scratch2);
    store64_rx(MASM, scratch2, (BaseIndex){ r, length, TimesEight, cellButterflyData, 0 });
    Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, length, TrustedImm(-1)), loop);
    SLOW_CALL(slow, operationSpreadSet, r, PTR(realmOf(j, node)), REG(argument));
    Jump_link(MASM, done);
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(Spread)
{
    const DFGEdge e = CHILD(0);
    DFG_OPERAND(operand, SpeculateCell, e);
    const Reg argument = DFG_reg(operand);
    if (DFGEdge_useKind(e) == ArrayUse || DFGEdge_useKind(e) == SetObjectUse)
        DFGSpeculativeJIT_speculateCellKind(j, e, argument, DFGEdge_useKind(e));
    if (DFGEdge_useKind(e) == SetObjectUse) {
        spreadSet(j, node, argument);
        return;
    }
    if (DFGEdge_useKind(e) == ArrayUse && DFGGraph_tryWatchArrayIteratorProtocol(j->graph, DFGEdge_node(e), DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e))))) {
        spreadArray(j, node, argument);
        return;
    }
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationSpreadGeneric, DFG_reg(result), PTR(realmOf(j, node)), REG(argument));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}

static void newArrayOfOneSpread(DFGSpeculativeJIT *j, DFGNode *node)
{
    DFG_OPERAND(immutable, SpeculateCell, *DFGGraph_varArgChild(j->graph, node, 0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(butterflyOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg list = DFG_reg(immutable), r = DFG_reg(result), butterfly = DFG_reg(butterflyOperand), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_originalArrayStructureForIndexingType(realmOf(j, node), CopyOnWriteArrayWithContiguousMode));
    JumpList slow = { 0 };
    add64_irr(MASM, TrustedImm(cellButterflyData), list, butterfly);
    allocateObject(j, r, structure, sizeof(JSObject), scratch1, scratch2, &slow);
    storeButterfly(j, butterfly, r);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewArrayBuffer, r, PTR(j->vm), PTR(structure), REG(list));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewArrayWithSpread)
{
    const BitVector *isSpread = (const BitVector *)(uintptr_t)node->opInfo;
    uint32_t count;
    DFGGraph_children(j->graph, node, &count);
    if (!isWatchingHavingABadTime(j, node)) {
        DFG_ASSERT(count);
        EncodedJSValue *buffer = VM_scratchBufferForSize(j->vm, count * sizeof(EncodedJSValue))->values;
        for (uint32_t i = 0; i < count; i++) {
            DFG_SCOPED input = DFGRegisterOperand_begin(j, BitVector_get(isSpread, i) ? DFG_SpeculateCell : DFG_JSValue, *DFGGraph_varArgChild(j->graph, node, i), false);
            store64_ra(MASM, DFG_reg(input), (AbsoluteAddress){ buffer + i });
        }
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationNewArrayWithSpreadSlow, DFG_reg(result), PTR(realmOf(j, node)), PTR(buffer), IMM(count));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    if (count == 1 && BitVector_get(isSpread, 0)) {
        newArrayOfOneSpread(j, node);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    const Reg r = DFG_reg(result);
    {
        uint32_t startLength = 0;
        for (uint32_t i = 0; i < count; i++)
            startLength += !BitVector_get(isSpread, i);
        DFG_GPR_TEMPORARY(lengthOperand);
        const Reg length = DFG_reg(lengthOperand);
        move_ir(MASM, TrustedImm(startLength), length);
        for (uint32_t i = 0; i < count; i++) {
            if (!BitVector_get(isSpread, i))
                continue;
            DFG_OPERAND(immutable, SpeculateCell, *DFGGraph_varArgChild(j->graph, node, i));
            const Reg list = DFG_reg(immutable);
            DFGSpeculativeJIT_speculationCheckJump(j, ExitKind_Overflow, InvalidReg, NULL, branchAdd32_cmr(MASM, Overflow, AT(list, cellButterflyPublicLength), length));
        }
        DFGSpeculativeJIT_speculationCheckJump(j, ExitKind_Overflow, InvalidReg, NULL, branch32_cri(MASM, AboveOrEqual, length, TrustedImm(MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH)));
        allocateArrayWithSize(j, node, r, length, arrayStructure(j, node, ArrayWithContiguousMode), NULL);
    }
    DFG_GPR_TEMPORARY(indexOperand);
    DFG_GPR_TEMPORARY(storageOperand);
    const Reg index = DFG_reg(indexOperand), storage = DFG_reg(storageOperand);
    move_ir(MASM, TrustedImm(0), index);
    load64_mr(MASM, AT(r, offsetof(JSObject, butterfly)), storage);
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge use = *DFGGraph_varArgChild(j->graph, node, i);
        if (!BitVector_get(isSpread, i)) {
            DFG_OPERAND(item, JSValue, use);
            store64_rx(MASM, DFG_reg(item), (BaseIndex){ storage, index, TimesEight, 0, 0 });
            add64_ir(MASM, TrustedImm(1), index);
            continue;
        }
        DFG_OPERAND(immutable, SpeculateCell, use);
        const Reg list = DFG_reg(immutable);
        DFG_GPR_TEMPORARY(fromOperand);
        DFG_GPR_TEMPORARY(itemOperand);
        DFG_GPR_TEMPORARY(lengthOperand);
        const Reg from = DFG_reg(fromOperand), item = DFG_reg(itemOperand), length = DFG_reg(lengthOperand);
        load32_mr(MASM, AT(list, cellButterflyPublicLength), length);
        move_ir(MASM, TrustedImm(0), from);
        Jump done = branch64_crr(MASM, AboveOrEqual, from, length);
        Label loop = MacroAssembler_label(MASM);
        load64_xr(MASM, (BaseIndex){ list, from, TimesEight, cellButterflyData, 0 }, item);
        store64_rx(MASM, item, (BaseIndex){ storage, index, TimesEight, 0, 0 });
        add64_ir(MASM, TrustedImm(1), from);
        add64_ir(MASM, TrustedImm(1), index);
        Jump_linkTo(MASM, branch64_crr(MASM, Below, from, length), loop);
        Jump_link(MASM, done);
    }
    mutatorFence(MASM, j->vm);
    DFGSpeculativeJIT_cellResult(j, r, node);
}

NODE(NewSymbol)
{
    const DFGEdge e = CHILD(0);
    if (!DFGEdge_node(e)) {
        DFGSpeculativeJIT_flushRegisters(j);
        DFG_GPR_FLUSHED_CALL_RESULT(result);
        CALL(operationNewSymbol, DFG_reg(result), PTR(j->vm));
        DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
        return;
    }
    const bool isString = DFGEdge_useKind(e) == StringUse;
    DFG_SCOPED description = DFGRegisterOperand_begin(j, isString ? DFG_SpeculateCell : DFG_JSValue, e, false);
    const Reg d = DFG_reg(description);
    if (isString)
        DFGSpeculativeJIT_speculateCellKind(j, e, d, StringUse);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(isString ? (const void *)operationNewSymbolWithStringDescription : (const void *)operationNewSymbolWithDescription, DFG_reg(result), PTR(realmOf(j, node)), REG(d));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
NODE(NewStringObject)
{
    DFG_OPERAND(text, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg t = DFG_reg(text), r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    Structure *structure = DFGNode_structure(node);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSInternalFieldObject) + JSWrapperObject_numberOfInternalFields * sizeof(JSValue), scratch1, scratch2, &slow);
    store64_rm(MASM, t, AT(r, offsetof(JSInternalFieldObject, internalFields) + JSWrapperObject_WrappedValue * sizeof(JSValue)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewStringObject, r, PTR(j->vm), REG(t), PTR(structure));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewPromise)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    Structure *structure = DFGNode_structure(node);
    DFGGraph_freezeStrong(j->graph, (JSValue)(uintptr_t)structure);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSPromise), scratch1, scratch2, &slow);
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSPromise, packed)));
    store64_im(MASM, TrustedImm(ValueEmpty), AT(r, offsetof(JSPromise, slot)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewPromise, r, PTR(j->vm), PTR(structure));
    DFGSpeculativeJIT_cellResult(j, r, node);
}

/// compileNewResolvedPromise. The value is no object, or known to have no `then`: the promise is born fulfilled. Else the operation asks the value.
NODE(NewResolvedPromise)
{
    DFG_OPERAND(argument, JSValue, CHILD(0));
    if (node->opInfo || !(DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(CHILD(0))))->type & SpecObject)) {
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(first);
        DFG_GPR_TEMPORARY(second);
        const Reg v = DFG_reg(argument), r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
        Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_promiseStructure(realmOf(j, node)));
        JumpList slow = { 0 };
        allocateObject(j, r, structure, sizeof(JSPromise), scratch1, scratch2, &slow);
        store64_im(MASM, TrustedImm((int64_t)((uint64_t)(JSPromise_Fulfilled | JSPromise_isFirstResolvingFunctionCalledFlag) << JSPromise_flagsShift)), AT(r, offsetof(JSPromise, packed)));
        store64_rm(MASM, v, AT(r, offsetof(JSPromise, slot)));
        mutatorFence(MASM, j->vm);
        SLOW_CALL(slow, operationNewResolvedPromise, r, PTR(realmOf(j, node)), REG(v));
        DFGSpeculativeJIT_cellResult(j, r, node);
        return;
    }
    const Reg v = DFG_reg(argument);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationNewResolvedPromise, DFG_reg(result), PTR(realmOf(j, node)), REG(v));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
NODE(NewRejectedPromise)
{
    DFG_OPERAND(argument, JSValue, CHILD(0));
    const Reg v = DFG_reg(argument);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationNewRejectedPromise, DFG_reg(result), PTR(realmOf(j, node)), REG(v));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}

/// compileNewMap, compileNewSet: without a table until the first entry.
static void newOrderedHashTable(DFGSpeculativeJIT *j, DFGNode *node, const void *operation)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    Structure *structure = DFGNode_structure(node);
    DFGGraph_freezeStrong(j->graph, (JSValue)(uintptr_t)structure);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSOrderedHashTable), scratch1, scratch2, &slow);
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSOrderedHashTable, storage)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operation, r, PTR(j->vm), PTR(structure));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewMap) { newOrderedHashTable(j, node, operationNewMap); }
NODE(NewSet) { newOrderedHashTable(j, node, operationNewSet); }

/// compileNewWeakMap, compileNewWeakSet: a space of their own, whose cells have destructors, and the empty buffer that all share.
static void newWeakMapImpl(DFGSpeculativeJIT *j, DFGNode *node, LocalAllocator *allocator, const void *operation)
{
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    Structure *structure = DFGNode_structure(node);
    DFGGraph_freezeStrong(j->graph, (JSValue)(uintptr_t)structure);
    JumpList slow = { 0 };
    emitAllocateJSObject(MASM, r, (JITAllocator){ JITAllocator_Constant, allocator }, scratch1, structure, scratch2, &slow, SlowAllocationResult_UndefinedBehavior);
    store64_im(MASM, TrustedImm((intptr_t)emptyWeakMapBuffer), AT(r, offsetof(WeakMapImpl, buffer)));
    store32_im(MASM, TrustedImm(WeakMapImpl_emptyCapacity), AT(r, offsetof(WeakMapImpl, capacity)));
    store32_im(MASM, TrustedImm(0), AT(r, offsetof(WeakMapImpl, keyCount)));
    store32_im(MASM, TrustedImm(0), AT(r, offsetof(WeakMapImpl, deleteCount)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operation, r, PTR(j->vm), PTR(structure));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewWeakMap) { newWeakMapImpl(j, node, VM_weakMapAllocator(j->vm), operationNewWeakMap); }
NODE(NewWeakSet) { newWeakMapImpl(j, node, VM_weakSetAllocator(j->vm), operationNewWeakSet); }

/// Objects with internal fields: the first values of each class (initialValues()), and for the three kinds of generators their slots behind them.
enum { maxInternalFields = JSAsyncGenerator_numberOfInternalFields };
typedef struct FieldsBirth { const void *operation; uint32_t count; bool hasFrameSlots; JSValue values[maxInternalFields]; } FieldsBirth;
static bool fieldsBirthOf(JSType type, FieldsBirth *b)
{
    const JSValue zero = JSValue_fromInt32(0), start = JSValue_fromInt32(JSGenerator_Init), u = ValueUndefined, null = ValueNull;
#define BIRTH(name, type, slots, ...) \
    case type##Type: \
        *b = (FieldsBirth){ (const void *)operationNew##name, type##_numberOfInternalFields, slots, { __VA_ARGS__ } }; \
        return true;
    switch ((int)type) {
    BIRTH(ArrayIterator, JSArrayIterator, false, zero, null, zero)
    BIRTH(MapIterator, JSMapIterator, false, zero, null, ValueEmpty, zero)
    BIRTH(SetIterator, JSSetIterator, false, zero, null, ValueEmpty, zero)
    BIRTH(StringIterator, JSStringIterator, false, zero, null)
    BIRTH(IteratorHelper, JSIteratorHelper, false, null, null)
    BIRTH(WrapForValidIterator, JSWrapForValidIterator, false, null, null)
    BIRTH(RegExpStringIterator, JSRegExpStringIterator, false, null, null, zero)
    BIRTH(Generator, JSGenerator, true, start, u, u)
    BIRTH(AsyncFunctionGenerator, JSAsyncFunctionGenerator, true, start, u, u, u)
    BIRTH(AsyncGenerator, JSAsyncGenerator, true, start, u, u, null, u, JSValue_fromInt32(JSAsyncGenerator_EmptyMode), u, u, u)
    }
#undef BIRTH
    return false;
}
static size_t sizeOfFields(const FieldsBirth *b, uint32_t slots) { return sizeof(JSInternalFieldObject) + (b->count + (b->hasFrameSlots ? 1 + slots : 0)) * sizeof(JSValue); }
static void storeFirstValues(DFGSpeculativeJIT *j, Reg object, const FieldsBirth *b, uint32_t slots)
{
    const int32_t fields = offsetof(JSInternalFieldObject, internalFields);
    for (uint32_t i = 0; i < b->count; i++)
        store64_im(MASM, TrustedImm((int64_t)b->values[i]), AT(object, fields + (int32_t)i * 8));
    if (!b->hasFrameSlots)
        return;
    store64_im(MASM, TrustedImm(slots), AT(object, fields + (int32_t)b->count * 8));
    for (uint32_t i = 0; i < slots; i++)
        store64_im(MASM, TrustedImm(ValueUndefined), AT(object, fields + (int32_t)(b->count + 1 + i) * 8));
}
NODE(NewInternalFieldObject)
{
    Structure *structure = DFGNode_structure(node);
    FieldsBirth birth;
    DFG_ASSERT(fieldsBirthOf(Structure_typeInfo(structure).type, &birth));
    const uint32_t slots = birth.hasFrameSlots ? (uint32_t)node->opInfo2 : 0;
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    DFGGraph_freezeStrong(j->graph, (JSValue)(uintptr_t)structure);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeOfFields(&birth, slots), scratch1, scratch2, &slow);
    storeFirstValues(j, r, &birth, slots);
    mutatorFence(MASM, j->vm);
    const EmitArg arguments[] = { PTR(j->vm), PTR(structure), IMM(slots) };
    DFGSpeculativeJIT_addSlowPathGeneratorForCall(j, &slow, birth.operation, r, birth.hasFrameSlots ? 3 : 2, arguments);
    DFGSpeculativeJIT_cellResult(j, r, node);
}
/// From the callee of a constructor to the structure that its `new.target` gives: out of the profile of a derived class, checked for class and realm.
static void loadStructureOfDerivedClass(DFGSpeculativeJIT *j, DFGNode *node, Reg callee, const ClassInfo *info, Reg structure, Reg scratch, JumpList *slow)
{
    enum { rareDataTag = 1, profile = (int32_t)offsetof(FunctionRareData, internalFunctionAllocationProfile) - rareDataTag };
    JumpList_append(MASM, slow, branchIfNotType(MASM, callee, JSFunctionType, JSFunctionType));
    load64_mr(MASM, AT(callee, offsetof(JSFunction, executableOrRareData)), structure);
    JumpList_append(MASM, slow, branchTest64_cri(MASM, Zero, structure, TrustedImm(rareDataTag)));
    load32_mr(MASM, AT(structure, profile), structure);
    JumpList_append(MASM, slow, branchTest32_cri(MASM, Zero, structure, TrustedImm(-1)));
    emitNonNullDecodeZeroExtendedStructureID(MASM, structure, structure);
    move_ir(MASM, TrustedImm((intptr_t)info), scratch);
    JumpList_append(MASM, slow, branch64_crm(MASM, NotEqual, scratch, AT(structure, offsetof(Structure, classInfo))));
    move_ir(MASM, TrustedImm((intptr_t)realmOf(j, node)), scratch);
    JumpList_append(MASM, slow, branch64_crm(MASM, NotEqual, scratch, AT(structure, offsetof(Structure, realm))));
}
static void allocateObjectOfStructure(DFGSpeculativeJIT *j, Reg result, Reg structure, size_t size, Reg scratch1, Reg scratch2, JumpList *slow)
{
    emitAllocate(MASM, result, (JITAllocator){ JITAllocator_Constant, Heap_allocatorFor(j->vm, size, cellKind, false) }, scratch1, scratch2, slow, SlowAllocationResult_UndefinedBehavior);
    emitStoreStructureWithTypeInfo_r(MASM, structure, result, scratch1);
    store64_im(MASM, TrustedImm(0), AT(result, offsetof(JSObject, butterfly)));
}
static void createInternalFieldObject(DFGSpeculativeJIT *j, DFGNode *node, const Structure *base, const void *operation)
{
    FieldsBirth birth;
    DFG_ASSERT(fieldsBirthOf(Structure_typeInfo(base).type, &birth));
    const uint32_t slots = (uint32_t)node->opInfo;
    DFG_OPERAND(callee, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(structureOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg c = DFG_reg(callee), r = DFG_reg(result), structure = DFG_reg(structureOperand), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    loadStructureOfDerivedClass(j, node, c, base->classInfo, structure, scratch1, &slow);
    allocateObjectOfStructure(j, r, structure, sizeOfFields(&birth, slots), scratch1, scratch2, &slow);
    storeFirstValues(j, r, &birth, slots);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operation, r, PTR(realmOf(j, node)), REG(c), IMM(slots));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(CreateGenerator) { createInternalFieldObject(j, node, JSGlobalObject_generatorStructure(realmOf(j, node)), operationCreateGenerator); }
NODE(CreateAsyncGenerator) { createInternalFieldObject(j, node, JSGlobalObject_asyncGeneratorStructure(realmOf(j, node)), operationCreateAsyncGenerator); }
NODE(CreatePromise)
{
    Structure *base = DFGGraph_registerStructure(j->graph, JSGlobalObject_promiseStructure(realmOf(j, node)));
    DFG_OPERAND(callee, SpeculateCell, CHILD(0));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(structureOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg c = DFG_reg(callee), r = DFG_reg(result), structure = DFG_reg(structureOperand), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    move_ir(MASM, TrustedImm((intptr_t)JSGlobalObject_promiseConstructor(realmOf(j, node))), scratch1);
    move_ir(MASM, TrustedImm((intptr_t)base), structure);
    Jump isPromise = branch64_crr(MASM, Equal, c, scratch1);
    loadStructureOfDerivedClass(j, node, c, base->classInfo, structure, scratch1, &slow);
    Jump_link(MASM, isPromise);
    allocateObjectOfStructure(j, r, structure, sizeof(JSPromise), scratch1, scratch2, &slow);
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSPromise, packed)));
    store64_im(MASM, TrustedImm(ValueEmpty), AT(r, offsetof(JSPromise, slot)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationCreatePromise, r, PTR(realmOf(j, node)), REG(c));
    DFGSpeculativeJIT_cellResult(j, r, node);
}

NODE(NewButterflyWithSize)
{
    const uint8_t indexing = DFGNode_indexingMode(node);
    const uint32_t publicLength = (uint32_t)JSValue_asInt32(DFGNode_constant(DFGEdge_node(CHILD(0)))->value), hint = DFGNode_vectorLengthHint(node), vectorLength = publicLength > hint ? publicLength : hint;
    DFG_ASSERT(!hasAnyArrayStorageShape(indexing) && !(indexing & CopyOnWrite) && vectorLength < MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH);
    const size_t size = sizeof(IndexingHeader) + vectorLength * sizeof(JSValue);
    DFG_GPR_TEMPORARY(storageOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg storage = DFG_reg(storageOperand), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    emitAllocate(MASM, storage, (JITAllocator){ JITAllocator_Constant, Heap_allocatorFor(j->vm, size, auxiliaryKind, false) }, scratch1, scratch2, &slow, SlowAllocationResult_UndefinedBehavior);
    SLOW_CALL(slow, operationAllocateUnitializedAuxiliaryBase, storage, PTR(realmOf(j, node)), IMM(size));
    add64_ir(MASM, TrustedImm(sizeof(IndexingHeader)), storage);
    store32_im(MASM, TrustedImm(publicLength), AT(storage, publicLengthOffset));
    store32_im(MASM, TrustedImm(vectorLength), AT(storage, vectorLengthOffset));
    enum { zeroFillUnrollLimit = 16 };
    if (vectorLength <= zeroFillUnrollLimit)
        (hasDoubleShape(indexing) ? emitFillStorageWithDoubleEmpty : emitFillStorageWithJSEmpty)(MASM, storage, 0, vectorLength, scratch1);
    else {
        move_ir(MASM, TrustedImm(vectorLength), scratch2);
        move_ir(MASM, TrustedImm(hasDoubleShape(indexing) ? (int64_t)PNaN_BITS : 0), scratch1);
        Label loop = MacroAssembler_label(MASM);
        sub32_ir(MASM, TrustedImm(1), scratch2);
        store64_rx(MASM, scratch1, (BaseIndex){ storage, scratch2, TimesEight, 0, 0 });
        Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, scratch2, TrustedImm(-1)), loop);
    }
    DFGSpeculativeJIT_storageResult(j, storage, node);
}
NODE(NewArrayWithButterfly)
{
    const uint8_t indexing = DFGNode_indexingMode(node);
    DFG_ASSERT(isWatchingHavingABadTime(j, node) && !hasAnyArrayStorageShape(indexing) && !(indexing & CopyOnWrite) && indexing & IsArray);
    Structure *structure = arrayStructure(j, node, indexing);
    DFG_OPERAND(storageOperand, Storage, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg storage = DFG_reg(storageOperand), r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSObject), scratch1, scratch2, &slow);
    storeButterfly(j, storage, r);
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewArrayWithSize, r, PTR(realmOf(j, node)), PTR(structure), IMM(JSValue_asInt32(DFGNode_constant(DFGEdge_node(CHILD(0)))->value)), REG(storage));
    DFGSpeculativeJIT_cellResult(j, r, node);
}

/// operationNewTypedArrayWithSizeForType and operationNewTypedArrayWithOneArgumentForType.
#define TYPED_ARRAYS(X) X(Int8) X(Uint8) X(Uint8Clamped) X(Int16) X(Uint16) X(Int32) X(Uint32) X(Float16) X(Float32) X(Float64) X(BigInt64) X(BigUint64)
static const void *operationNewTypedArrayForType(uint8_t type, bool hasSize)
{
    switch ((int)type) {
#define ONE(name) case name##ArrayType: return hasSize ? (const void *)operationNew##name##ArrayWithSize : (const void *)operationNew##name##ArrayWithOneArgument;
    TYPED_ARRAYS(ONE)
#undef ONE
    }
    return NULL;
}
static void newTypedArrayWithSizeInRegister(DFGSpeculativeJIT *j, DFGNode *node, Reg size)
{
    const uint8_t type = (uint8_t)node->opInfo;
    const uint32_t shift = logElementSize(type);
    Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_typedArrayStructureConcurrently(realmOf(j, node), type, false));
    const DFGNode *length = DFGEdge_node(CHILD(0));
    const int32_t known = DFGNode_isConstant(length) && JSValue_isInt32(DFGNode_constant(length)->value) ? JSValue_asInt32(DFGNode_constant(length)->value) : -1;
    const bool isKnown = known >= 0 && known <= JSArrayBufferView_fastSizeLimit;
    const uint32_t knownWords = isKnown ? (((uint32_t)known << shift) + 7) / 8 : 0;
    enum { zeroFillUnrollWordLimit = 16 };
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(storageOperand);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg r = DFG_reg(result), storage = DFG_reg(storageOperand), scratch = DFG_reg(first), scratch2 = DFG_reg(second);
    JumpList slow = { 0 };
    move_ir(MASM, TrustedImm(0), storage);
    if (isKnown)
        move_ir(MASM, TrustedImm(knownWords * 8), scratch);
    else {
        SLOW(slow, branch64_cri(MASM, Above, size, TrustedImm(JSArrayBufferView_fastSizeLimit)));
        lshift32_rir(MASM, size, TrustedImm(shift), scratch);
        if (shift < 3) {
            add32_ir(MASM, TrustedImm(7), scratch);
            and32_ir(MASM, TrustedImm(~7), scratch);
        }
    }
    emitAllocateVariableSized(MASM, Heap_allocatorTable(j->vm, auxiliaryKind), scratch, storage, scratch, scratch2, &slow);
    if (isKnown && knownWords <= zeroFillUnrollWordLimit)
        emitFillStorageWithJSEmpty(MASM, storage, 0, knownWords, scratch);
    else {
        Jump done = branchTest32_cri(MASM, Zero, size, TrustedImm(-1));
        move_rr(MASM, size, scratch);
        if (shift != 3) {
            if (shift)
                lshift32_ir(MASM, TrustedImm(shift), scratch);
            add32_ir(MASM, TrustedImm(7), scratch);
            urshift32_ir(MASM, TrustedImm(3), scratch);
        }
        Label loop = MacroAssembler_label(MASM);
        sub32_ir(MASM, TrustedImm(1), scratch);
        store64_ix(MASM, TrustedImm(0), (BaseIndex){ storage, scratch, TimesEight, 0, 0 });
        Jump_linkTo(MASM, branchTest32_cri(MASM, NonZero, scratch, TrustedImm(-1)), loop);
        Jump_link(MASM, done);
    }
    allocateObject(j, r, structure, sizeof(JSArrayBufferView), scratch, scratch2, &slow);
    store64_rm(MASM, storage, AT(r, offsetof(JSArrayBufferView, vector)));
    store64_rm(MASM, size, AT(r, offsetof(JSArrayBufferView, length)));
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSArrayBufferView, byteOffset)));
    store8_im(MASM, TrustedImm(FastTypedArray), AT(r, offsetof(JSArrayBufferView, mode)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewTypedArrayForType(type, true), r, PTR(realmOf(j, node)), PTR(structure), REG(size), REG(storage));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewTypedArray)
{
    const DFGEdge e = CHILD(0);
    if (DFGEdge_useKind(e) == Int32Use) {
        DFG_OPERAND(size, SpeculateInt32, e);
        DFG_GPR_TEMPORARY(wide);
        signExtend32To64_rr(MASM, DFG_reg(size), DFG_reg(wide));
        newTypedArrayWithSizeInRegister(j, node, DFG_reg(wide));
        return;
    }
    if (DFGEdge_useKind(e) == Int52RepUse) {
        DFG_OPERAND(size, SpeculateStrictInt52, e);
        newTypedArrayWithSizeInRegister(j, node, DFG_reg(size));
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(e) == UntypedUse);
    DFG_OPERAND(argument, JSValue, e);
    const Reg a = DFG_reg(argument);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationNewTypedArrayForType((uint8_t)node->opInfo, false), DFG_reg(result), PTR(realmOf(j, node)), REG(a));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
NODE(NewTypedArrayBuffer)
{
    const DFGEdge e = CHILD(0);
    const DFGUseKind use = DFGEdge_useKind(e);
    DFG_ASSERT(use == Int32Use || use == Int52RepUse || use == UntypedUse);
    DFG_SCOPED argument = DFGRegisterOperand_begin(j, use == Int32Use ? DFG_SpeculateInt32 : use == Int52RepUse ? DFG_SpeculateStrictInt52 : DFG_JSValue, e, false);
    DFG_GPR_TEMPORARY(wide);
    Reg a = DFG_reg(argument);
    if (use == Int32Use) {
        signExtend32To64_rr(MASM, a, DFG_reg(wide));
        a = DFG_reg(wide);
    }
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(use == UntypedUse ? (const void *)operationNewTypedArrayBuffer : (const void *)operationNewTypedArrayBufferWithSize, DFG_reg(result), PTR(realmOf(j, node)), PTR(DFGNode_structure(node)), REG(a));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}

NODE(FunctionBind)
{
    DFG_OPERAND(target, SpeculateCell, *DFGGraph_varArgChild(j->graph, node, 0));
    DFG_OPERAND(boundThis, JSValue, *DFGGraph_varArgChild(j->graph, node, 1));
    DFG_OPERAND(argument0, JSValue, *DFGGraph_varArgChild(j->graph, node, 2));
    DFG_OPERAND(argument1, JSValue, *DFGGraph_varArgChild(j->graph, node, 3));
    DFG_OPERAND(argument2, JSValue, *DFGGraph_varArgChild(j->graph, node, 4));
    const Reg t = DFG_reg(target), self = DFG_reg(boundThis), a0 = DFG_reg(argument0), a1 = DFG_reg(argument1), a2 = DFG_reg(argument2);
    DFGSpeculativeJIT_speculateCellKind(j, *DFGGraph_varArgChild(j->graph, node, 0), t, ObjectUse);
    DFGSpeculativeJIT_flushRegisters(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    CALL(operationFunctionBind, DFG_reg(result), PTR(realmOf(j, node)), REG(t), REG(self), REG(a0), REG(a1), REG(a2));
    DFGSpeculativeJIT_cellResult(j, DFG_reg(result), node);
}
/// `isTainted` is written with `canConstruct`: JavaScriptCore's code leaves the byte as it was.
NODE(NewBoundFunction)
{
    DFG_OPERAND(target, SpeculateCell, *DFGGraph_varArgChild(j->graph, node, 0));
    DFG_OPERAND(boundThis, JSValue, *DFGGraph_varArgChild(j->graph, node, 1));
    DFG_OPERAND(argument0, JSValue, *DFGGraph_varArgChild(j->graph, node, 2));
    DFG_OPERAND(argument1, JSValue, *DFGGraph_varArgChild(j->graph, node, 3));
    DFG_OPERAND(argument2, JSValue, *DFGGraph_varArgChild(j->graph, node, 4));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg t = DFG_reg(target), self = DFG_reg(boundThis), a0 = DFG_reg(argument0), a1 = DFG_reg(argument1), a2 = DFG_reg(argument2), r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    DFGSpeculativeJIT_speculateCellKind(j, *DFGGraph_varArgChild(j->graph, node, 0), t, ObjectUse);
    const JSCell *executable = JSValue_asCell(DFGNode_cellOperand(node)->value);
    Structure *structure = DFGGraph_registerStructure(j->graph, JSGlobalObject_boundFunctionStructure(realmOf(j, node)));
    JumpList slow = { 0 };
    allocateObject(j, r, structure, sizeof(JSBoundFunction), scratch1, scratch2, &slow);
    store64_im(MASM, TrustedImm((intptr_t)realmOf(j, node)), AT(r, offsetof(JSFunction, scopeChain)));
    store64_im(MASM, TrustedImm((intptr_t)executable), AT(r, offsetof(JSFunction, executableOrRareData)));
    store64_rm(MASM, t, AT(r, offsetof(JSBoundFunction, targetFunction)));
    store64_rm(MASM, self, AT(r, offsetof(JSBoundFunction, boundThis)));
    store64_rm(MASM, a0, AT(r, offsetof(JSBoundFunction, boundArgs)));
    store64_rm(MASM, a1, AT(r, offsetof(JSBoundFunction, boundArgs) + 8));
    store64_rm(MASM, a2, AT(r, offsetof(JSBoundFunction, boundArgs) + 16));
    store64_im(MASM, TrustedImm(0), AT(r, offsetof(JSBoundFunction, nameMayBeNull)));
    store64_im(MASM, TrustedImm((int64_t)PNaN_BITS), AT(r, offsetof(JSBoundFunction, length)));
    store32_im(MASM, TrustedImm((uint32_t)node->opInfo2), AT(r, offsetof(JSBoundFunction, boundArgsLength)));
    static_assert(offsetof(JSBoundFunction, isTainted) == offsetof(JSBoundFunction, canConstruct) + 1, "one store for both");
    store16_im(MASM, TrustedImm(TriState_Indeterminate), AT(r, offsetof(JSBoundFunction, canConstruct)));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewBoundFunction, r, PTR(realmOf(j, node)), REG(t), REG(self), REG(a0), REG(a1), REG(a2));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
NODE(NewProxyObject)
{
    DFG_OPERAND(target, SpeculateCell, CHILD(0));
    DFG_OPERAND(handler, SpeculateCell, CHILD(1));
    DFG_GPR_TEMPORARY(result);
    DFG_GPR_TEMPORARY(first);
    DFG_GPR_TEMPORARY(second);
    const Reg t = DFG_reg(target), h = DFG_reg(handler), r = DFG_reg(result), scratch1 = DFG_reg(first), scratch2 = DFG_reg(second);
    DFGSpeculativeJIT_speculateCellKind(j, CHILD(0), t, ObjectUse);
    DFGSpeculativeJIT_speculateCellKind(j, CHILD(1), h, ObjectUse);
    Structure *structure = DFGNode_structure(node);
    JumpList slow = { 0 };
    Jump isPlain = branchIfType(MASM, t, FinalObjectType, FinalObjectType);
    SLOW(slow, branchIfNotType(MASM, t, ArrayType, ArrayType));
    Jump_link(MASM, isPlain);
    allocateObject(j, r, structure, sizeof(ProxyObject), scratch1, scratch2, &slow);
    store64_rm(MASM, t, AT(r, offsetof(ProxyObject, internalFields) + ProxyObject_Target * sizeof(JSValue)));
    store64_rm(MASM, h, AT(r, offsetof(ProxyObject, internalFields) + ProxyObject_Handler * sizeof(JSValue)));
    store32_im(MASM, TrustedImm(0), AT(r, offsetof(ProxyObject, handlerStructureID)));
    store32_im(MASM, TrustedImm(0), AT(r, offsetof(ProxyObject, handlerPrototypeStructureID)));
    static_assert(offsetof(ProxyObject, handlerTrapsOffsetsCache) % 8 == 0 && ProxyHandlerOffset_needsFullLookup == 255, "whole words of ones");
    for (size_t offset = offsetof(ProxyObject, handlerTrapsOffsetsCache); offset < sizeof(ProxyObject); offset += 8)
        store64_im(MASM, TrustedImm(-1), AT(r, offset));
    mutatorFence(MASM, j->vm);
    SLOW_CALL(slow, operationNewProxyObject, r, PTR(structure->realm), REG(t), REG(h));
    DFGSpeculativeJIT_cellResult(j, r, node);
}
