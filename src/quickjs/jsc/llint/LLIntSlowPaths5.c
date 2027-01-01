/// The slow ways of births, scopes and generators, after llint/LLIntSlowPaths.cpp and runtime/CommonSlowPathsInlines.h (two-clause BSD).
#include "../runtime/BirthsForCode.h"
#include "JSFunction.h"
#include "JSObjectElements.h"
#include "JSValueProperties.h"

#define METADATA(name, Type) ((Type *)LLInt_metadata(codeBlock->metadata, op_##name, (uint32_t)bytecode.metadataID, sizeof(Type), _Alignof(Type)))
#define SCOPE(index) ((JSScope *)(uintptr_t)OPERAND(index))
#define RETURN_CELL(cell) RETURN(JSValue_fromCell(cell))

SLOW_PATH(llint_slow_path_new_object)
{
    BEGIN();
    RETURN_CELL(JSFinalObject_createWithStructure(vm, METADATA(new_object, ObjectAllocationProfile)->structure));
}
/// constructArrayNegativeIndexed: the values lie downwards from `values`.
static JSObject *constructArrayNegativeIndexed(JSGlobalObject *globalObject, ArrayAllocationProfile *profile, const JSValue *values, uint32_t length)
{
    Structure *structure = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(globalObject, ArrayAllocationProfile_selectIndexingType(profile));
    JSObject *array = JSArray_tryCreateWithValues(globalObject, structure, values, -1, length);
    if (!array) {
        throwOutOfMemoryError(globalObject);
        return NULL;
    }
    return ArrayAllocationProfile_updateLastAllocation(profile, array);
}
SLOW_PATH(llint_slow_path_new_array)
{
    BEGIN();
    const JSValue *values = (const JSValue *)CallFrame_r(callFrame, bytecode.operands[1]);
    RETURN_CELL(constructArrayNegativeIndexed(globalObject, METADATA(new_array, ArrayAllocationProfile), values, (uint32_t)bytecode.operands[2]));
}
/// constructArrayWithSizeQuirk: `new Array(x)` where x is no number is a list of one.
SLOW_PATH(llint_slow_path_new_array_with_size)
{
    BEGIN();
    ArrayAllocationProfile *profile = METADATA(new_array_with_size, ArrayAllocationProfile);
    JSValue length = OPERAND(1);
    if (!JSValue_isNumber(length))
        RETURN_CELL(constructArrayNegativeIndexed(globalObject, profile, &length, 1));
    double number = JSValue_isInt32(length) ? JSValue_asInt32(length) : JSValue_asDouble(length);
    if (!(number >= 0 && number <= UINT32_MAX) || number != (uint32_t)number) {
        throwInvalidArrayLengthError(globalObject);
        THROW_IMPL();
    }
    RETURN_CELL(constructEmptyArray(globalObject, profile, (uint32_t)number));
}
SLOW_PATH(llint_slow_path_new_reg_exp) { BEGIN(); RETURN_CELL(JSRegExpObject_create(vm, JSGlobalObject_regExpStructure(globalObject), JSValue_asCell(OPERAND(1)), true)); }

SLOW_PATH(llint_slow_path_create_lexical_environment)
{
    BEGIN();
    RETURN_CELL(JSLexicalEnvironment_create(vm, JSGlobalObject_scopeStructures(globalObject)->activation, SCOPE(1), (SymbolTable *)(uintptr_t)OPERAND(2), OPERAND(3)));
}

/// createByCopying(globalObject, callFrame): the arguments that came, and room for those of the parameters.
static JSFunction *calleeOf(const CallFrame *callFrame) { return (JSFunction *)(uintptr_t)callFrame->callee; }
static const JSValue *argumentsOf(const CallFrame *callFrame) { return &callFrame->thisArgument + 1; }
SLOW_PATH(llint_slow_path_create_direct_arguments)
{
    BEGIN();
    uint32_t length = callFrame->argumentCountIncludingThis - 1, parameters = codeBlock->numParameters - 1;
    RETURN_CELL(DirectArguments_createByCopying(vm, JSGlobalObject_scopeStructures(globalObject)->directArguments, argumentsOf(callFrame), length, length > parameters ? length : parameters,
        calleeOf(callFrame)));
}
SLOW_PATH(llint_slow_path_create_scoped_arguments)
{
    BEGIN();
    JSLexicalEnvironment *scope = (JSLexicalEnvironment *)(uintptr_t)OPERAND(1);
    ScopedArgumentsTable *table = SymbolTable_arguments(scope->symbolTable);
    RETURN_CELL(ScopedArguments_createByCopying(vm, JSGlobalObject_scopeStructures(globalObject)->scopedArguments, argumentsOf(callFrame), callFrame->argumentCountIncludingThis - 1,
        calleeOf(callFrame), table, scope));
}
SLOW_PATH(llint_slow_path_create_cloned_arguments)
{
    BEGIN();
    RETURN_CELL(ClonedArguments_createByCopying(globalObject, JSGlobalObject_scopeStructures(globalObject)->clonedArguments, argumentsOf(callFrame), callFrame->argumentCountIncludingThis - 1,
        calleeOf(callFrame), NULL));
}

/// JSFunction_create() takes the kind, sloppy to async generator, from the executable.
#define NEW_FUNCTION(name, list) \
    SLOW_PATH(name) \
    { \
        BEGIN(); \
        RETURN_CELL(JSFunction_create(vm, globalObject, codeBlock->list[bytecode.operands[2]], SCOPE(1))); \
    }
NEW_FUNCTION(llint_slow_path_new_func, functionDecls)
NEW_FUNCTION(llint_slow_path_new_generator_func, functionDecls)
NEW_FUNCTION(llint_slow_path_new_async_func, functionDecls)
NEW_FUNCTION(llint_slow_path_new_async_generator_func, functionDecls)
NEW_FUNCTION(llint_slow_path_new_generator_func_exp, functionExprs)
NEW_FUNCTION(llint_slow_path_new_async_func_exp, functionExprs)
NEW_FUNCTION(llint_slow_path_new_async_generator_func_exp, functionExprs)
#undef NEW_FUNCTION
/// isGeneratorOrAsyncFunctionBodyParseMode
static bool isGeneratorOrAsyncFunctionBody(uint8_t parseMode)
{
    return parseMode == SourceParseMode_GeneratorBodyMode || parseMode == SourceParseMode_AsyncFunctionBodyMode || parseMode == SourceParseMode_AsyncArrowFunctionBodyMode
        || parseMode == SourceParseMode_AsyncGeneratorBodyMode;
}
SLOW_PATH(llint_slow_path_new_func_exp)
{
    BEGIN();
    FunctionExecutable *executable = codeBlock->functionExprs[bytecode.operands[2]];
    if (isGeneratorOrAsyncFunctionBody(executable->unlinkedExecutable->parseMode))
        RETURN_CELL(JSFunction_createGeneratorBody(vm, globalObject, executable, SCOPE(1), calleeOf(callFrame)));
    RETURN_CELL(JSFunction_create(vm, globalObject, executable, SCOPE(1)));
}
SLOW_PATH(llint_slow_path_set_function_name)
{
    BEGIN();
    JSFunction_setFunctionName(globalObject, (JSFunction *)(uintptr_t)OPERAND(0), OPERAND(1));
    CHECK_EXCEPTION();
    END();
}

/// The caches of a place that was linked before the name was there.
static GetPutInfo withResolveType(GetPutInfo info, ResolveType type) { return (info & ~(uint32_t)GetPutInfo_typeBits) | (uint32_t)type; }
static ResolveType resolveTypeOf(const OpGetFromScope_Metadata *metadata) { return (ResolveType)(metadata->getPutInfo & GetPutInfo_typeBits); }
static InitializationMode initializationModeOf(GetPutInfo info) { return (InitializationMode)((info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift); }
static ResolveMode resolveModeOf(GetPutInfo info) { return (ResolveMode)((info & GetPutInfo_modeBits) >> GetPutInfo_modeShift); }
static void cacheGlobalLexicalVar(CodeBlock *codeBlock, OpGetFromScope_Metadata *metadata, JSSymbolTableObject *environment, JSAtom ident)
{
    SymbolTable *table = environment->symbolTable;
    Lock_lock(&table->lock);
    SymbolTableEntry *entry = SymbolTable_get(table, ident);
    InlineWatchpointSet *set = entry ? entry->watchpointSet : NULL;
    uint32_t offset = entry ? entry->offset : 0;
    Lock_unlock(&table->lock);
    if (!entry)
        return;
    Lock_lock(&codeBlock->lock);
    metadata->getPutInfo = withResolveType(metadata->getPutInfo, ResolveType_make(GlobalLexicalVar, ResolveType_needsVarInjectionChecks(resolveTypeOf(metadata))));
    metadata->watchpointSet = set;
    metadata->operand = (uintptr_t)JSSegmentedVariableObject_variableAt(&environment->scope, offset);
    Lock_unlock(&codeBlock->lock);
}
/// The part that tryCacheGetFromScopeGlobal and tryCachePutToScopeGlobal share. True: a property of the global object may be cached.
static bool prepareGlobalCache(CodeBlock *codeBlock, OpGetFromScope_Metadata *metadata, JSObject *scope, JSAtom ident)
{
    ResolveType type = resolveTypeOf(metadata);
    switch (type) {
    case UnresolvedProperty:
    case UnresolvedPropertyWithVarInjectionChecks:
        if (scope->cell.type == GlobalObjectType) {
            Lock_lock(&codeBlock->lock);
            metadata->getPutInfo = withResolveType(metadata->getPutInfo, type == UnresolvedProperty ? GlobalProperty : GlobalPropertyWithVarInjectionChecks);
            Lock_unlock(&codeBlock->lock);
            break;
        }
        [[fallthrough]];
    case GlobalProperty:
    case GlobalPropertyWithVarInjectionChecks:
        if (scope->cell.type == GlobalLexicalEnvironmentType) {
            cacheGlobalLexicalVar(codeBlock, metadata, (JSSymbolTableObject *)(void *)scope, ident);
            return false;
        }
        break;
    case GlobalVar:
    case GlobalLexicalVar:
    case ClosureVar:
    case ResolvedClosureVar:
    case ModuleVar:
    case GlobalVarWithVarInjectionChecks:
    case GlobalLexicalVarWithVarInjectionChecks:
    case ClosureVarWithVarInjectionChecks:
    case Dynamic:
        return false;
    }
    type = resolveTypeOf(metadata);
    return (type == GlobalProperty || type == GlobalPropertyWithVarInjectionChecks) && scope == JSGlobalObject_scopeFields(codeBlock->globalObject)->globalObject
        && Structure_propertyAccessesAreCacheable(JSCell_structure(&scope->cell));
}
static void cacheGlobalProperty(VM *vm, CodeBlock *codeBlock, OpGetFromScope_Metadata *metadata, StructureID structureID, PropertyOffset offset)
{
    Lock_lock(&codeBlock->lock);
    metadata->structureID = structureID;
    metadata->operand = (uintptr_t)offset;
    Lock_unlock(&codeBlock->lock);
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
}

/// The lookup of a name in what resolve_scope gave. A Proxy behind the global object answers every read, so it is asked first whether it has the name (GetBindingValue).
bool JSScope_getPropertySlotForRead(JSGlobalObject *globalObject, JSObject *scope, JSAtom ident, PropertySlot *slot)
{
    JSValue prototype = scope->cell.type == GlobalObjectType ? Structure_storedPrototype(JSCell_structure(&scope->cell), scope) : ValueNull;
    while (JSValue_isCell(prototype) && JSValue_asCell(prototype)->type != ProxyObjectType)
        prototype = Structure_storedPrototype(JSCell_structure(JSValue_asCell(prototype)), (JSObject *)(void *)JSValue_asCell(prototype));
    if (JSValue_isCell(prototype)) {
        PropertySlot asked;
        PropertySlot_init(&asked);
        asked.internalMethodType = InternalMethodType_HasProperty;
        if (!JSObject_getPropertySlot(globalObject, scope, ident, &asked) || VM_fields(MarkedBlock_blockFor(scope)->vm)->exception)
            return false;
    }
    return JSObject_getPropertySlot(globalObject, scope, ident, slot);
}

/// shouldThrowForMissingVariable() of Bun's fork: the object of a `with` has no answer of its own in sloppy code.
static bool shouldThrowForMissingVariable(const JSObject *scope, uint32_t getPutInfo)
{
    return resolveModeOf(getPutInfo) == ThrowIfNotFound && ((getPutInfo & GetPutInfo_isStrictBit) || (scope->cell.type >= FirstScopeType && scope->cell.type <= LastScopeType));
}

SLOW_PATH(llint_slow_path_get_from_scope)
{
    BEGIN();
    OpGetFromScope_Metadata *metadata = METADATA(get_from_scope, OpGetFromScope_Metadata);
    JSAtom ident = codeBlock->unlinkedCode->identifiers[bytecode.operands[2]];
    JSObject *scope = (JSObject *)(uintptr_t)OPERAND(1);
    PropertySlot slot;
    PropertySlot_init(&slot);
    bool found = JSScope_getPropertySlotForRead(globalObject, scope, ident, &slot);
    CHECK_EXCEPTION();
    if (!found) {
        if (shouldThrowForMissingVariable(scope, metadata->getPutInfo)) {
            throwUndefinedVariableErrorForAtom(globalObject, ident);
            THROW_IMPL();
        }
        RETURN_PROFILED(6, ValueUndefined);
    }
    JSValue result = ValueEmpty;
    if (scope->cell.type == GlobalLexicalEnvironmentType) {
        result = PropertySlot_getValue(globalObject, &slot, ident, JSValue_fromCell(scope));
        if (result == ValueEmpty) {
            throwTDZErrorForAtom(globalObject, ident);
            THROW_IMPL();
        }
    }
    if (prepareGlobalCache(codeBlock, metadata, scope, ident) && slot.isCacheable && slot.propertyType == PropertySlot_Value && slot.slotBase == scope) {
        Structure *structure = JSCell_structure(&scope->cell);
        cacheGlobalProperty(vm, codeBlock, metadata, scope->cell.structureID, slot.cachedOffset);
        Structure_ensurePropertyReplacementWatchpointSet(vm, structure, slot.cachedOffset);
    }
    if (result == ValueEmpty)
        result = PropertySlot_getValue(globalObject, &slot, ident, JSValue_fromCell(scope));
    RETURN_PROFILED(6, result);
}

static bool hasProperty(JSGlobalObject *globalObject, JSObject *object, JSAtom ident)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_HasProperty;
    return JSObject_getPropertySlot(globalObject, object, ident, &slot);
}
SLOW_PATH(llint_slow_path_put_to_scope)
{
    BEGIN();
    OpPutToScope_Metadata *metadata = METADATA(put_to_scope, OpPutToScope_Metadata);
    JSAtom ident = codeBlock->unlinkedCode->identifiers[bytecode.operands[1]];
    JSObject *scope = (JSObject *)(uintptr_t)OPERAND(0);
    JSValue value = OPERAND(2);
    if (resolveTypeOf(metadata) == ResolvedClosureVar) {
        WriteBarrier_setSlot(vm, &((JSLexicalEnvironment *)(void *)scope)->variables[metadata->operand], &scope->cell, value);
        if (metadata->watchpointSet)
            InlineWatchpointSet_touch(vm, metadata->watchpointSet, &(FireDetail){ .what = "Executed op_put_scope<ResolvedClosureVar>" });
        END();
    }
    bool found = hasProperty(globalObject, scope, ident), isInitialization = initializationModeOf(metadata->getPutInfo) < InitializationMode_NotInitialization;
    CHECK_EXCEPTION();
    if (found && scope->cell.type == GlobalLexicalEnvironmentType && !isInitialization) {
        PropertySlot own;
        PropertySlot_init(&own);
        JSObject_getOwnPropertySlot(globalObject, scope, ident, &own);
        if (own.propertyType == PropertySlot_Value && own.value == ValueEmpty) {
            throwTDZErrorForAtom(globalObject, ident);
            THROW_IMPL();
        }
    }
    if (resolveModeOf(metadata->getPutInfo) == ThrowIfNotFound && !found) {
        throwUndefinedVariableErrorForAtom(globalObject, ident);
        THROW_IMPL();
    }
    bool isStrict = metadata->getPutInfo & GetPutInfo_isStrictBit;
    PutPropertySlot slot = { .base = scope, .offset = invalidOffset, .type = PutPropertySlot_Uncachable, .isStrictMode = isStrict, .isInitialization = isInitialization };
    PropertyRefusal refusal = JSObject_put(globalObject, scope, ident, value, JSValue_fromCell(scope), &slot);
    CHECK_EXCEPTION();
    bool isLexical = scope->cell.type == GlobalLexicalEnvironmentType || scope->cell.type == LexicalEnvironmentType || scope->cell.type == ModuleEnvironmentType;
    if (refusal != PropertyRefusal_None && (isStrict || isLexical)) {
        JSGlobalObject_throwPropertyRefusal(globalObject, refusal, JSValue_fromCell(scope), ident);
        THROW_IMPL();
    }
    if (prepareGlobalCache(codeBlock, metadata, scope, ident) && slot.type == PutPropertySlot_ExistingProperty && slot.base == scope) {
        Structure_firePropertyReplacementWatchpointSet(vm, JSCell_structure(&scope->cell), slot.offset, "Did cache property replacement");
        cacheGlobalProperty(vm, codeBlock, metadata, scope->cell.structureID, slot.offset);
    }
    END();
}

/// The value is stored. The owner is what the fast way has stored into.
SLOW_PATH(llint_slow_path_write_barrier)
{
    BEGIN();
    JSCell *owner = (JSCell *)(uintptr_t)OPERAND(0);
    if (bytecode.opcodeID == op_put_to_scope) {
        const RealmScopeFields *realm = JSGlobalObject_scopeFields(globalObject);
        ResolveType type = resolveTypeOf(METADATA(put_to_scope, OpPutToScope_Metadata));
        if (type == GlobalVar || type == GlobalVarWithVarInjectionChecks)
            owner = &realm->globalObject->cell;
        else if (type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)
            owner = &realm->globalLexicalEnvironment->scope.object.cell;
    }
    Heap_writeBarrierSlowPath(vm, owner);
    END();
}

/// generatorFrameSlot: a module keeps its variables in its environment.
static JSValue *generatorFrameSlots(const CodeBlock *codeBlock, JSCell *frame, uint32_t firstSlot, uint32_t count)
{
    if (codeBlock->unlinkedCode->codeType == ModuleCode)
        return ((JSLexicalEnvironment *)(void *)frame)->variables + firstSlot;
    JSValue *slots = ((JSInternalFieldObject *)(void *)frame)->internalFields + firstSlot;
    if (count > JSGenerator_numberOfFrameSlots(slots))
        __builtin_trap();
    return slots;
}
SLOW_PATH(llint_slow_path_save_generator_locals)
{
    BEGIN();
    JSCell *frame = (JSCell *)(uintptr_t)OPERAND(0);
    const BitVector *live = &codeBlock->unlinkedCode->bitVectors[bytecode.operands[1]];
    uint32_t count = (uint32_t)bytecode.operands[3], slot = 0;
    JSValue *slots = generatorFrameSlots(codeBlock, frame, (uint32_t)bytecode.operands[2], count);
    bool storedCell = false;
    for (uint32_t local = 0; local < live->bits; local++) {
        if (!BitVector_get(live, local))
            continue;
        JSValue value = *CallFrame_r(callFrame, virtualRegisterForLocal(local));
        storedCell |= value != ValueEmpty && JSValue_isCell(value);
        slots[slot++] = value;
    }
    while (slot < count)
        slots[slot++] = ValueUndefined;
    if (storedCell)
        Heap_writeBarrierOwner(vm, frame);
    END();
}
SLOW_PATH(llint_slow_path_restore_generator_locals)
{
    BEGIN();
    const BitVector *live = &codeBlock->unlinkedCode->bitVectors[bytecode.operands[1]];
    uint32_t count = 0, profile = (uint32_t)bytecode.operands[3], slot = 0;
    for (uint32_t local = 0; local < live->bits; local++)
        count += BitVector_get(live, local);
    const JSValue *slots = generatorFrameSlots(codeBlock, (JSCell *)(uintptr_t)OPERAND(0), (uint32_t)bytecode.operands[2], count);
    for (uint32_t local = 0; local < live->bits; local++) {
        if (!BitVector_get(live, local))
            continue;
        JSValue value = slots[slot++];
        *CallFrame_r(callFrame, virtualRegisterForLocal(local)) = value;
        LLInt_valueProfile(codeBlock->metadata, profile++, value);
    }
    END();
}

/// The end of marking, for each marked CodeBlock with metadata: the parts of reconcileLLIntMetadataAtGCEnd() (bytecode/CodeBlock.cpp) that belong to births and scopes. super_construct is here too,
/// because it remembers its callee as create_this does.
#define EACH(name, Type) for (struct { Type *at; uint32_t left; } each = { 0 }, *once = &each; once; once = NULL) for (each.at = MetadataTable_records(codeBlock->metadata, op_##name, &each.left); each.left; each.left--, each.at++)
static void clearCachedCalleeIfNecessary(JSCell **cachedCallee)
{
    if (*cachedCallee && *cachedCallee != JSCell_seenMultipleCalleeObjects && !Heap_isMarked(*cachedCallee))
        *cachedCallee = NULL;
}
static void clearDeadStructure(OpGetFromScope_Metadata *metadata)
{
    ResolveType type = resolveTypeOf(metadata);
    if (type == GlobalVar || type == GlobalVarWithVarInjectionChecks || type == ResolvedClosureVar || type == GlobalLexicalVar || type == GlobalLexicalVarWithVarInjectionChecks)
        return;
    if (metadata->structureID && !Heap_isMarked(StructureID_decode(metadata->structureID)))
        metadata->structureID = 0;
}
void CodeBlock_reconcileLLIntBirthsAndScopesAtGCEnd(VM *vm, CodeBlock *codeBlock)
{
    (void)vm;
    if (!codeBlock->metadata)
        return;
    EACH(create_this, CachedCallee_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(create_promise, CachedCallee_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(create_generator, CachedCallee_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(create_async_generator, CachedCallee_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(super_construct, OpSuperConstruct_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(super_construct_varargs, OpSuperConstruct_Metadata) clearCachedCalleeIfNecessary(&each.at->cachedCallee);
    EACH(resolve_scope, OpResolveScope_Metadata)
        if (each.at->symbolTable && !Heap_isMarked(each.at->symbolTable))
            each.at->symbolTable = NULL;
    EACH(get_from_scope, OpGetFromScope_Metadata) clearDeadStructure(each.at);
    EACH(put_to_scope, OpPutToScope_Metadata) clearDeadStructure(each.at);
}
void CodeBlock_updateAllArrayAllocationProfilePredictions(CodeBlock *codeBlock)
{
    if (!codeBlock->metadata)
        return;
    EACH(new_array, ArrayAllocationProfile) ArrayAllocationProfile_updateProfile(each.at);
    EACH(new_array_with_size, ArrayAllocationProfile) ArrayAllocationProfile_updateProfile(each.at);
    EACH(new_array_buffer, ArrayAllocationProfile) ArrayAllocationProfile_updateProfile(each.at);
    EACH(new_array_with_species, OpNewArrayWithSpecies_Metadata) ArrayAllocationProfile_updateProfile(&each.at->arrayAllocationProfile);
}
#undef EACH
