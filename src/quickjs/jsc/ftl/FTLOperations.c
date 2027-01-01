/// Objects that FTL never made, made at an exit: first all of them without their fields, then the fields, so that they may hold each other. After ftl/FTLOperations.cpp of JavaScriptCore (two-clause BSD).
///
/// Nothing collects in here and nothing between two of these calls: their results lie in a scratch buffer that is not marked yet. That is why the deferral ends without a collection.
#include "DFGOperationsCommon.h"
#include "DFGOSRExitCompilerCommon.h"
#include "DFGPlan.h"
#include "FTLOSRExit.h"
#include "JSCell.h"
#include "JSGenerator.h"
#include "ScopeStructures.h"
#include "yarr.h"

typedef FTLExitTimeObjectMaterialization Materialization;
static bool isPlace(const Materialization *m, uint32_t i, DFGPromotedLocationKind kind) { return m->properties.data[i].location == kind; }
static uint32_t numberOfPlace(const Materialization *m, uint32_t i) { return m->properties.data[i].info; }
/// The field of an object that there is once, or the empty value.
static JSValue only(const Materialization *m, const EncodedJSValue *values, DFGPromotedLocationKind kind)
{
    for (uint32_t i = m->properties.size; i--;)
        if (isPlace(m, i, kind))
            return values[i];
    return ValueEmpty;
}
static void *cellOf(const Materialization *m, const EncodedJSValue *values, DFGPromotedLocationKind kind)
{
    const JSValue v = only(m, values, kind);
    FTL_REQUIRE(v != ValueEmpty && JSValue_isCell(v));
    return JSValue_asCell(v);
}
static CodeBlock *baselineOf(const Materialization *m, const CallFrame *frame) { return baselineCodeBlockForOriginAndBaselineCodeBlock(m->origin, CodeBlock_baselineAlternative(frame->codeBlock)); }

/// CodeBlock::identifier of optimized code: the function's own, behind them those of merged functions.
static JSAtom identifierOf(const CodeBlock *code, uint32_t number)
{
    const uint32_t own = code->unlinkedCode->identifierCount;
    return number < own ? code->unlinkedCode->identifiers[number] : ((const FTLJITCode *)(const void *)code->jitCode)->dfgCommon->dfgIdentifiers[number - own];
}

typedef struct Fields { JSObject *object; const CodeBlock *code; const Materialization *from; const EncodedJSValue *values; } Fields;
static bool putNumber(void *data, const PropertyTableEntry *entry)
{
    const Fields *f = data;
    return *JSObject_locationForOffset(f->object, entry->offset) = JSValue_fromInt32(19723), true;
}
static bool putField(void *data, const PropertyTableEntry *entry)
{
    const Fields *f = data;
    for (uint32_t i = f->from->properties.size; i--;)
        if (isPlace(f->from, i, NamedPropertyPLoc) && identifierOf(f->code, numberOfPlace(f->from, i)) == entry->key)
            *JSObject_locationForOffset(f->object, entry->offset) = f->values[i];
    return true;
}

static void putElement(JSGlobalObject *ctx, JSObject *array, uint32_t index, JSValue value, bool wasDouble)
{
    const bool isHole = wasDouble ? JSValue_isDouble(value) && JSValue_asDouble(value) != JSValue_asDouble(value) : value == ValueEmpty;
    if (!isHole) {
        JSObject_putDirectIndex(ctx, array, index, value, 0);
        return;
    }
    const uint8_t shape = JSObject_indexingShape(array);
    if (shape >= ArrayStorageShape) {
        ArrayStorage *storage = Butterfly_arrayStorage(array->butterfly);
        storage->vector[index] = ValueEmpty;
        storage->numValuesInVector--;
    } else
        array->butterfly->contiguous[index] = shape == DoubleShape ? PNaN_BITS : ValueEmpty;
}
static void populateArray(JSGlobalObject *ctx, VM *vm, JSObject *array, const Materialization *m, const EncodedJSValue *values)
{
    __typeof__(VM_fields(vm)->exception) thrown = VM_fields(vm)->exception;
    VM_fields(vm)->exception = NULL;
    for (uint32_t i = m->properties.size; i--;) {
        if (!isPlace(m, i, ArrayIndexedPropertyPLoc))
            continue;
        putElement(ctx, array, numberOfPlace(m, i), values[i], (m->indexing & IndexingShapeMask) == DoubleShape);
        FTL_REQUIRE(!VM_fields(vm)->exception);
    }
    VM_fields(vm)->exception = thrown;
}

static bool hasFrameSlots(const JSCell *cell) { return cell->type == JSGeneratorType || cell->type == JSAsyncFunctionGeneratorType || cell->type == JSAsyncGeneratorType; }
static void populateInternalFields(JSObject *target, const Materialization *m, const EncodedJSValue *values)
{
    const uint32_t firstFrameSlot = hasFrameSlots(&target->cell) ? JSGenerator_numberOfFieldsOf(&target->cell) : UINT32_MAX;
    for (uint32_t i = m->properties.size; i--;) {
        if (!isPlace(m, i, InternalFieldObjectPLoc))
            continue;
        const uint32_t index = numberOfPlace(m, i);
        if (index >= firstFrameSlot)
            JSGenerator_frameSlots(target)[index - firstFrameSlot] = values[i];
        else
            ((JSInternalFieldObject *)(void *)target)->internalFields[index] = values[i];
    }
}

JIT_OPERATION_ATTRIBUTES void operationPopulateObjectInOSR(JSGlobalObject *ctx, Materialization *m, EncodedJSValue *encodedValue, EncodedJSValue *values)
{
    VM *vm = JS_GetRuntime(ctx);
    const CallFrame *frame = JIT_OPERATION_PROLOGUE(vm);
    Heap_incrementDeferralDepth(vm);
    JSObject *object = (JSObject *)(void *)JSValue_asCell(*encodedValue);
    switch ((int)m->kind) {
    case DFG_PhantomNewArrayWithButterfly:
        populateArray(ctx, vm, object, m, values);
        Heap_writeBarrierOwner(vm, &object->cell);
        break;
    case DFG_PhantomNewObject: {
        Fields f = { object, frame->codeBlock, m, values };
        Structure_forEachProperty(vm, JSCell_structure(&object->cell), putField, &f);
        Heap_writeBarrierOwner(vm, &object->cell);
        break;
    }
    case DFG_PhantomCreateActivation:
        for (uint32_t i = m->properties.size; i--;)
            if (isPlace(m, i, ClosureVarPLoc))
                *JSLexicalEnvironment_variableAt((JSLexicalEnvironment *)(void *)object, numberOfPlace(m, i)) = values[i];
        Heap_writeBarrierOwner(vm, &object->cell);
        break;
    case DFG_PhantomNewInternalFieldObject:
        populateInternalFields(object, m, values);
        Heap_writeBarrierOwner(vm, &object->cell);
        break;
    case DFG_PhantomNewRegExp: {
        const JSValue lastIndex = only(m, values, RegExpObjectLastIndexPLoc);
        if (lastIndex != ValueEmpty && RegExpObject_lastIndexIsWritable((RegExpObject *)(void *)object))
            ((RegExpObject *)(void *)object)->lastIndex = lastIndex;
        Heap_writeBarrierOwner(vm, &object->cell);
        break;
    }
    case DFG_PhantomNewButterflyWithSize:
    case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncFunction:
    case DFG_PhantomNewAsyncGeneratorFunction:
    case DFG_PhantomDirectArguments:
    case DFG_PhantomClonedArguments:
    case DFG_PhantomCreateRest:
    case DFG_PhantomSpread:
    case DFG_PhantomNewArrayWithSpread:
    case DFG_PhantomNewArrayBuffer:
    case DFG_PhantomNewPromise: break;
    default: FTL_REQUIRE(!"an object that an exit cannot fill");
    }
    Heap_decrementDeferralDepth(vm);
}

static JSObject *required(JSObject *made)
{
    FTL_REQUIRE(made);
    return made;
}
static JSCell *materializeArguments(const Materialization *m, const EncodedJSValue *values, VM *vm, const CallFrame *frame)
{
    CodeBlock *code = baselineOf(m, frame);
    JSGlobalObject *ctx = code->globalObject;
    const InlineCallFrame *inlined = m->origin.inlineCallFrame;
    uint32_t count = frame->argumentCountIncludingThis;
    JSFunction *callee = (JSFunction *)(void *)frame->callee;
    EncodedJSValue *collected = NULL;
    const JSValue *start = (const JSValue *)(const void *)frame + CallFrame_thisArgumentOffset + 1;
    if (inlined) {
        count = InlineCallFrame_isVarargs(inlined) ? (uint32_t)JSValue_asInt32(only(m, values, ArgumentCountPLoc)) : inlined->argumentCountIncludingThis;
        FTL_REQUIRE(count);
        callee = inlined->isClosureCall ? cellOf(m, values, ArgumentsCalleePLoc) : (JSFunction *)(void *)JSValue_asCell(inlined->calleeRecovery->source.constant);
    }
    const uint32_t length = count - 1, parameters = code->numParameters - 1, capacity = length > parameters ? length : parameters;
    if (inlined) {
        start = collected = FTL_newZeroed((capacity + 1) * sizeof *collected);
        for (uint32_t i = 0; i < capacity; i++)
            collected[i] = ValueUndefined;
        for (uint32_t i = m->properties.size; i--;)
            if (isPlace(m, i, ArgumentPLoc) && numberOfPlace(m, i) < capacity)
                collected[numberOfPlace(m, i)] = values[i];
    }
    JSObject *result;
    if (m->kind == DFG_PhantomDirectArguments)
        result = DirectArguments_asObject(DirectArguments_createByCopying(vm, JSGlobalObject_scopeStructures(ctx)->directArguments, start, length, capacity, callee));
    else if (m->kind == DFG_PhantomClonedArguments)
        result = (JSObject *)(void *)ClonedArguments_createByCopying(ctx, JSGlobalObject_scopeStructures(ctx)->clonedArguments, start, length, callee, NULL);
    else {
        const uint32_t skip = code->numberOfArgumentsToSkip;
        result = JSArray_tryCreateWithValues(ctx, JSGlobalObject_restParameterStructure(ctx), start + skip, 1, length > skip ? length - skip : 0);
    }
    free(collected);
    return &required(result)->cell;
}

static JSCell *materializeInternalFieldObject(const Materialization *m, const EncodedJSValue *values, VM *vm)
{
    enum { most = 64 };
    Structure *structure = cellOf(m, values, StructurePLoc);
    const uint32_t count = m->properties.size - 1;
    JSObject *result = NULL;
    switch (Structure_type(structure)) {
    case JSGeneratorType: result = JSGenerator_create(vm, structure, count - JSGenerator_numberOfInternalFields); break;
    case JSAsyncFunctionGeneratorType: result = JSAsyncFunctionGenerator_create(vm, structure, count - JSAsyncFunctionGenerator_numberOfInternalFields); break;
    case JSAsyncGeneratorType: result = JSAsyncGenerator_create(vm, structure, count - JSAsyncGenerator_numberOfInternalFields); break;
    }
    if (result)
        return &result->cell;
    JSValue fields[most];
    FTL_REQUIRE(count <= most);
    for (uint32_t i = 0; i < count; i++)
        fields[i] = ValueUndefined;
    return &JSInternalFieldObject_create(vm, structure, count, fields)->object.cell;
}

Structure *VM_cellButterflyStructure(VM *vm, uint8_t indexingMode);
static bool isSpread(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == JSCellButterflyType; }
static JSCell *materializeArrayWithSpread(const Materialization *m, const EncodedJSValue *values, VM *vm, JSGlobalObject *ctx)
{
    uint64_t size = 0;
    uint32_t parts = 0;
    for (uint32_t i = 0; i < m->properties.size; i++)
        if (isPlace(m, i, NewArrayWithSpreadArgumentPLoc))
            parts++, size += isSpread(values[i]) ? ((const JSCellButterfly *)(const void *)JSValue_asCell(values[i]))->header.publicLength : 1;
    FTL_REQUIRE(size <= UINT32_MAX);
    JSObject *result = required(JSArray_tryCreate(vm, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, ContiguousShape | IsArray), (uint32_t)size));
    uint32_t to = 0;
    for (uint32_t part = 0; part < parts; part++) {
        uint32_t i = 0;
        while (!isPlace(m, i, NewArrayWithSpreadArgumentPLoc) || numberOfPlace(m, i) != part)
            FTL_REQUIRE(++i < m->properties.size);
        if (!isSpread(values[i])) {
            JSObject_putDirectIndex(ctx, result, to++, values[i], 0);
            continue;
        }
        const JSCellButterfly *list = (const JSCellButterfly *)(const void *)JSValue_asCell(values[i]);
        for (uint32_t k = 0; k < list->header.publicLength; k++)
            JSObject_putDirectIndex(ctx, result, to++, list->values[k], 0);
    }
    return &result->cell;
}

/// The storage of a list comes before the list. It is that of a list that nobody keeps: with holes, and room for at least `size` elements.
static void *materializeButterfly(JSGlobalObject *ctx, VM *vm, const Materialization *m, const EncodedJSValue *values)
{
    const JSValue size = only(m, values, ArrayButterflyPublicLengthPLoc);
    FTL_REQUIRE(size != ValueEmpty && JSValue_isInt32(size));
    JSObject *carrier = JSArray_tryCreateWithHint(vm, JSGlobalObject_originalArrayStructureForIndexingType(ctx, m->indexing), (uint32_t)JSValue_asInt32(size), JSValue_asInt32(size) ? (uint32_t)JSValue_asInt32(size) : 1);
    if (!carrier) {
        operationThrowOutOfMemoryError(vm);
        return NULL;
    }
    return carrier->butterfly;
}
static JSCell *materializeArray(JSGlobalObject *ctx, VM *vm, const Materialization *m, const EncodedJSValue *values)
{
    Butterfly *butterfly = (Butterfly *)(uintptr_t)only(m, values, ArrayButterflyPLoc);
    FTL_REQUIRE(butterfly);
    JSObject *result = createWithButterfly(vm, JSGlobalObject_originalArrayStructureForIndexingType(ctx, m->indexing), butterfly);
    enum { sentinel = 0xD3137E };
    for (uint32_t i = 0; i < m->properties.size; i++) {
        if (!isPlace(m, i, ArrayIndexedPropertyPLoc))
            continue;
        if ((m->indexing & IndexingShapeMask) == DoubleShape)
            butterfly->contiguousDouble[numberOfPlace(m, i)] = sentinel;
        else
            butterfly->contiguous[numberOfPlace(m, i)] = JSValue_fromInt32(sentinel);
    }
    if (WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet))
        JSObject_switchToSlowPutArrayStorage(vm, result);
    return &result->cell;
}

static void *materialize(JSGlobalObject *ctx, VM *vm, const CallFrame *frame, const Materialization *m, const EncodedJSValue *values)
{
    switch ((int)m->kind) {
    case DFG_PhantomNewButterflyWithSize: return materializeButterfly(ctx, vm, m, values);
    case DFG_PhantomNewArrayWithButterfly: return materializeArray(ctx, vm, m, values);
    case DFG_PhantomNewObject: {
        Structure *structure = cellOf(m, values, StructurePLoc);
        Fields f = { .object = JSFinalObject_createWithStructure(vm, structure) };
        Structure_forEachProperty(vm, structure, putNumber, &f);
        return &f.object->cell;
    }
    case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncGeneratorFunction:
    case DFG_PhantomNewAsyncFunction:
        return (JSCell *)(void *)JSFunction_createWithInvalidatedReallocationWatchpoint(vm, baselineOf(m, frame)->globalObject, cellOf(m, values, FunctionExecutablePLoc), cellOf(m, values, FunctionActivationPLoc));
    case DFG_PhantomCreateActivation: {
        JSGlobalObject *realm = baselineOf(m, frame)->globalObject;
        return (JSCell *)(void *)JSLexicalEnvironment_create(vm, JSGlobalObject_scopeStructures(realm)->activation, cellOf(m, values, ActivationScopePLoc), cellOf(m, values, ActivationSymbolTablePLoc), ValueUndefined);
    }
    case DFG_PhantomNewInternalFieldObject: return materializeInternalFieldObject(m, values, vm);
    case DFG_PhantomNewPromise: return (JSCell *)(void *)JSPromise_create(vm, cellOf(m, values, StructurePLoc));
    case DFG_PhantomDirectArguments:
    case DFG_PhantomClonedArguments:
    case DFG_PhantomCreateRest: return materializeArguments(m, values, vm, frame);
    case DFG_PhantomSpread: {
        const JSObject *array = cellOf(m, values, SpreadPLoc);
        const uint32_t length = JSArray_length(array);
        JSCellButterfly *result = Heap_allocate(vm, sizeof *result + (size_t)length * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCellWithIndexingHeader }, AllocationFailureMode_ReturnNull);
        FTL_REQUIRE(result);
        result->header.publicLength = result->header.vectorLength = length;
        for (uint32_t i = 0; i < length; i++) {
            const JSValue value = JSObject_indexingShape(array) >= ArrayStorageShape ? Butterfly_arrayStorage(array->butterfly)->vector[i] : Butterfly_valueOfSlot(JSObject_indexingShape(array), array->butterfly->contiguous[i]);
            result->values[i] = value == ValueEmpty ? ValueUndefined : value;
        }
        JSCell_initialize(&result->cell, VM_cellButterflyStructure(vm, IsArray | ContiguousShape | CopyOnWrite));
        return (JSCell *)(void *)result;
    }
    case DFG_PhantomNewArrayBuffer: {
        JSCellButterfly *literal = cellOf(m, values, NewArrayBufferPLoc);
        return &JSArray_createWithCellButterfly(vm, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, ((JSCell *)(void *)literal)->indexingTypeAndMisc & IndexingModeMask), literal)->cell;
    }
    case DFG_PhantomNewArrayWithSpread: return materializeArrayWithSpread(m, values, vm, baselineOf(m, frame)->globalObject);
    case DFG_PhantomNewRegExp: return &JSRegExpObject_create(vm, JSGlobalObject_regExpStructure(baselineOf(m, frame)->globalObject), cellOf(m, values, RegExpObjectRegExpPLoc), true)->cell;
    default: FTL_REQUIRE(!"an object that an exit cannot make"); return NULL;
    }
}

JIT_OPERATION_ATTRIBUTES void *operationMaterializeObjectInOSR(JSGlobalObject *ctx, Materialization *m, EncodedJSValue *values)
{
    VM *vm = JS_GetRuntime(ctx);
    const CallFrame *frame = JIT_OPERATION_PROLOGUE(vm);
    VMTraps_deferTermination(vm);
    Heap_incrementDeferralDepth(vm);
    void *result = materialize(ctx, vm, frame, m, values);
    Heap_decrementDeferralDepth(vm);
    VMTraps_undoDeferTermination(vm, true);
    return result;
}
