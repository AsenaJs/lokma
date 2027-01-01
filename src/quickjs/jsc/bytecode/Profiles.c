/// What the lower tiers write down and the compilers read. After JavaScriptCore's bytecode/ValueProfile.h (three-clause BSD), LazyValueProfile.h and .cpp, LazyOperandValueProfile.h,
/// ArrayProfile.h and .cpp, ArithProfile.h, ArrayAllocationProfile.h and .cpp, ObjectAllocationProfile.h, ObjectAllocationProfileInlines.h, InternalFunctionAllocationProfile.h,
/// GetByIdMetadata.h, ToThisStatus.cpp, DFGExitProfile.cpp, InlineCallFrame.h, BytecodeOperandsForCheckpoint.h (two-clause BSD).
///
/// Every field that a compiler thread reads is loaded and stored whole and relaxed. Two threads that add to one word may lose an addition: a guess that comes later.
#include "ProfilesWanted.h"
#include "code_block.h"
#include "dfg_array_mode.h"
#include "options.h"
#include <assert.h>
#include <stdlib.h>

#define LOAD(place) __atomic_load_n((place), __ATOMIC_RELAXED)
#define STORE(place, value) __atomic_store_n((place), (value), __ATOMIC_RELAXED)

/// std::exchange(): a load and a store, not one step.
static EncodedJSValue takeBucket(EncodedJSValue *bucket)
{
    EncodedJSValue value = LOAD(bucket);
    if (value != ValueEmpty)
        STORE(bucket, ValueEmpty);
    return value;
}
static SpeculatedType computeUpdatedPrediction(EncodedJSValue *buckets, uint32_t count, SpeculatedType *prediction)
{
    SpeculatedType merged = 0;
    for (uint32_t i = 0; i < count; i++) {
        EncodedJSValue value = takeBucket(&buckets[i]);
        if (value != ValueEmpty)
            merged |= speculationFromValueForProfiling(value);
    }
    merged |= LOAD(prediction);
    STORE(prediction, merged);
    return merged;
}

SpeculatedType ValueProfile_computeUpdatedPrediction(ValueProfile *p) { return computeUpdatedPrediction(p->buckets, 1, &p->prediction); }
SpeculatedType ArgumentValueProfile_computeUpdatedPrediction(ArgumentValueProfile *p) { return computeUpdatedPrediction(p->buckets, 2, &p->prediction); }
void ValueProfile_computeUpdatedPredictionForExtraValue(ValueProfile *p, EncodedJSValue *bucket) { computeUpdatedPrediction(bucket, 1, &p->prediction); }
uint32_t ValueProfile_numberOfSamples(const ValueProfile *p) { return LOAD(&p->buckets[0]) != ValueEmpty; }
uint32_t ValueProfile_totalNumberOfSamples(const ValueProfile *p) { return ValueProfile_numberOfSamples(p) + ValueProfile_isSampledBefore(p); }

/// atomicExchangeOrIfNeeded(): gives what was there.
static uint64_t exchangeOr64(_Atomic uint64_t *place, uint64_t bits)
{
    uint64_t old = atomic_load_explicit(place, memory_order_relaxed);
    return (old | bits) == old ? old : atomic_fetch_or_explicit(place, bits, memory_order_relaxed);
}
static uint32_t exchangeOr32(_Atomic uint32_t *place, uint32_t bits)
{
    uint32_t old = atomic_load_explicit(place, memory_order_relaxed);
    return (old | bits) == old ? old : atomic_fetch_or_explicit(place, bits, memory_order_relaxed);
}
static void updateUnlinkedPrediction(UnlinkedValueProfile *u, SpeculatedType *prediction)
{
    SpeculatedType mine = LOAD(prediction);
    STORE(prediction, mine | exchangeOr64(&u->prediction, mine));
}
void UnlinkedValueProfile_update(UnlinkedValueProfile *u, ValueProfile *p) { updateUnlinkedPrediction(u, &p->prediction); }
void UnlinkedValueProfile_updateArgument(UnlinkedValueProfile *u, ArgumentValueProfile *p) { updateUnlinkedPrediction(u, &p->prediction); }

ValueProfileAndVirtualRegisterBuffer *ValueProfileAndVirtualRegisterBuffer_create(uint32_t size)
{
    ValueProfileAndVirtualRegisterBuffer *buffer = calloc(1, sizeof *buffer + (size_t)size * sizeof buffer->data[0]);
    if (!buffer)
        crashBecauseMemoryIsExhausted("the profile of a catch");
    buffer->size = size;
    return buffer;
}
void ValueProfileAndVirtualRegisterBuffer_destroy(ValueProfileAndVirtualRegisterBuffer *buffer) { free(buffer); }

static bool keysAreEqual(LazyValueProfileKey a, LazyValueProfileKey b) { return a.bytecodeIndex == b.bytecodeIndex && a.operand == b.operand; }
static LazyValueProfile *findLazyValueProfile(LazyValueProfile *const _Atomic *list, LazyValueProfileKey key)
{
    LazyValueProfile *p = atomic_load_explicit(list, memory_order_acquire);
    while (p && !keysAreEqual(p->key, key))
        p = atomic_load_explicit(&p->next, memory_order_acquire);
    return p;
}
static LazyValueProfile *findOrAppendLazyValueProfile(LazyValueProfile *_Atomic *list, LazyValueProfileKey key)
{
    LazyValueProfile *found;
    while ((found = atomic_load_explicit(list, memory_order_relaxed))) {
        if (keysAreEqual(found->key, key))
            return found;
        list = &found->next;
    }
    LazyValueProfile *p = calloc(1, sizeof *p);
    if (!p)
        crashBecauseMemoryIsExhausted("the profile of an exit");
    p->key = key;
    atomic_store_explicit(list, p, memory_order_release);
    return p;
}
LazyValueProfile *CodeBlock_lazyOperandValueProfile(CodeBlock *code, LazyValueProfileKey key, bool create)
{
    if (create)
        return findOrAppendLazyValueProfile(&code->lazyValueProfiles.operandValueProfiles, key);
    return findLazyValueProfile(&code->lazyValueProfiles.operandValueProfiles, key);
}
EncodedJSValue *CodeBlock_addSpeculationFailureValueProfile(CodeBlock *code, BytecodeIndex index)
{
    return &findOrAppendLazyValueProfile(&code->lazyValueProfiles.speculationFailureValueProfiles, (LazyValueProfileKey){ .bytecodeIndex = index })->specFailBucket;
}
EncodedJSValue *CodeBlock_speculationFailureValueProfileBucket(const CodeBlock *code, BytecodeIndex index)
{
    LazyValueProfile *p = findLazyValueProfile(&code->lazyValueProfiles.speculationFailureValueProfiles, (LazyValueProfileKey){ .bytecodeIndex = index });
    return p ? &p->specFailBucket : NULL;
}
SpeculatedType CodeBlock_lazyOperandValueProfilePrediction(CodeBlock *code, LazyValueProfileKey key)
{
    LazyValueProfile *p = CodeBlock_lazyOperandValueProfile(code, key, false);
    return p ? computeUpdatedPrediction(&p->specFailBucket, 1, &p->prediction) : 0;
}

/// valueProfileOffsetFor(): which of the operands with the letter `v`.
static uint32_t valueProfileNumberFor(uint8_t opcode, uint32_t checkpoint)
{
    if (opcode == op_iterator_open || opcode == op_async_iterator_open) {
        assert(checkpoint < 2);
        return checkpoint + 1;
    }
    return opcode == op_iterator_next || opcode == op_instanceof ? checkpoint : 0;
}
ValueProfile *CodeBlock_valueProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex index)
{
    JSInstruction i = JSInstructionStream_at(code->instructionsRawPointer, BytecodeIndex_offset(index));
    uint32_t wanted = valueProfileNumberFor(i.opcodeID, BytecodeIndex_checkpoint(index));
    const char *letters = opcodeTraits[i.opcodeID].operands;
    for (uint32_t operand = 0; letters[operand]; operand++) {
        if (letters[operand] == 'v' && !wanted--)
            return MetadataTable_valueProfileForOffset(code->metadata, (uint32_t)i.operands[operand]);
    }
    return NULL;
}

void CodeBlock_updateLazyValueProfilePredictions(CodeBlock *code)
{
    for (LazyValueProfile *p = atomic_load_explicit(&code->lazyValueProfiles.operandValueProfiles, memory_order_acquire); p; p = atomic_load_explicit(&p->next, memory_order_acquire))
        computeUpdatedPrediction(&p->specFailBucket, 1, &p->prediction);
    for (LazyValueProfile *p = atomic_load_explicit(&code->lazyValueProfiles.speculationFailureValueProfiles, memory_order_acquire); p; p = atomic_load_explicit(&p->next, memory_order_acquire)) {
        ValueProfile *profile = CodeBlock_valueProfileForBytecodeIndex(code, p->key.bytecodeIndex);
        assert(profile);
        ValueProfile_computeUpdatedPredictionForExtraValue(profile, &p->specFailBucket);
    }
}
static void destroyLazyValueProfiles(LazyValueProfile *_Atomic *list)
{
    LazyValueProfile *p = atomic_exchange_explicit(list, NULL, memory_order_relaxed);
    while (p) {
        LazyValueProfile *next = atomic_load_explicit(&p->next, memory_order_relaxed);
        free(p);
        p = next;
    }
}
void CodeBlock_destroyLazyValueProfiles(CodeBlock *code)
{
    destroyLazyValueProfiles(&code->lazyValueProfiles.operandValueProfiles);
    destroyLazyValueProfiles(&code->lazyValueProfiles.speculationFailureValueProfiles);
}

static bool isTypedArrayTypeIncludingDataView(uint8_t type) { return type >= FirstTypedArrayType && type <= LastTypedArrayType; }
static uint8_t Structure_jsType(const Structure *s) { return (uint8_t)(s->typeInfoBlob >> 8); }
ArrayModes arrayModesFromStructure(const Structure *structure)
{
    static const ArrayModes typedArrayModes[] = {
        Int8ArrayMode, Uint8ArrayMode, Uint8ClampedArrayMode, Int16ArrayMode, Uint16ArrayMode, Int32ArrayMode, Uint32ArrayMode, Float16ArrayMode, Float32ArrayMode, Float64ArrayMode,
        BigInt64ArrayMode, BigUint64ArrayMode,
    };
    _Static_assert(sizeof typedArrayModes / sizeof *typedArrayModes == LastTypedArrayTypeExcludingDataView - FirstTypedArrayType + 1, "a mode for each kind");
    uint8_t type = Structure_jsType(structure);
    if (type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView)
        return typedArrayModes[type - FirstTypedArrayType];
    return asArrayModesIgnoringTypedArrays(Structure_indexingMode(structure));
}
static bool isOriginalTypedArrayStructure(JSGlobalObject *ctx, const Structure *structure, bool isResizableOrGrowableShared)
{
    uint8_t type = Structure_jsType(structure);
    return isTypedArrayTypeIncludingDataView(type) && JSGlobalObject_typedArrayStructureConcurrently(ctx, type, isResizableOrGrowableShared) == structure;
}
static bool hasTwoOrMoreBitsSet(ArrayModes modes) { return modes & (modes - 1); }
static void computeUpdatedPredictionWithStructure(ArrayProfile *p, CodeBlock *code, const Structure *lastSeenStructure)
{
    ArrayModes seen = arrayModesFromStructure(lastSeenStructure), modes = LOAD(&p->observedArrayModes) | seen;
    uint32_t flags = 0;
    if (!ArrayProfile_hasFlag(p, ArrayProfileFlag_DidPerformFirstRunPruning) && hasTwoOrMoreBitsSet(modes)) {
        modes = seen;
        flags |= ArrayProfileFlag_DidPerformFirstRunPruning;
    }
    STORE(&p->observedArrayModes, modes);

    if ((uint32_t)lastSeenStructure->outOfLineTypeFlags << numberOfInlineBits & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero)
        flags |= ArrayProfileFlag_MayInterceptIndexedAccesses;
    if (Structure_indexingMode(lastSeenStructure) & CopyOnWrite && !Structure_isStructureExtensible(lastSeenStructure))
        flags |= ArrayProfileFlag_MayBeFrozenCopyOnWrite;
    JSGlobalObject *ctx = code->globalObject;
    bool resizable = isTypedArrayTypeIncludingDataView(Structure_jsType(lastSeenStructure)) && isResizableOrGrowableSharedTypedArrayIncludingDataView(lastSeenStructure->classInfo);
    if (!JSGlobalObject_isOriginalArrayStructure(ctx, lastSeenStructure) && !isOriginalTypedArrayStructure(ctx, lastSeenStructure, resizable)) {
        flags |= ArrayProfileFlag_UsesNonOriginalArrayStructures;
        if (lastSeenStructure == JSGlobalObject_regExpMatchesArrayStructure(ctx) || lastSeenStructure == JSGlobalObject_regExpMatchesArrayWithIndicesStructure(ctx))
            flags |= ArrayProfileFlag_MayBeRegExpMatchesArray;
    }
    if (resizable)
        flags |= ArrayProfileFlag_MayBeResizableOrGrowableSharedTypedArray;
    if (flags)
        ArrayProfile_setFlag(p, flags);
}
void ArrayProfile_computeUpdatedPrediction(ArrayProfile *p, CodeBlock *code)
{
    StructureID *const places[] = { &p->lastSeenStructureID, &p->speculationFailureStructureID };
    for (int i = 0; i < 2; i++) {
        StructureID id = LOAD(places[i]);
        if (!id)
            continue;
        STORE(places[i], 0);
        computeUpdatedPredictionWithStructure(p, code, StructureID_decode(id));
    }
}
void UnlinkedArrayProfile_update(UnlinkedArrayProfile *u, ArrayProfile *p)
{
    ArrayModes modes = LOAD(&p->observedArrayModes);
    STORE(&p->observedArrayModes, modes | exchangeOr32(&u->observedArrayModes, modes));
    uint32_t flags = LOAD(&p->arrayProfileFlags);
    ArrayProfile_setFlag(p, exchangeOr32(&u->arrayProfileFlags, flags & ~(uint32_t)ArrayProfileFlag_DidPerformFirstRunPruning));
}

/// JSObject::indexingType(): without CopyOnWrite.
static uint8_t indexingTypeOf(const JSObject *o) { return o->cell.indexingTypeAndMisc & (IndexingShapeMask | IsArray); }
static bool hasIndexedProperties(uint8_t indexingType) { return (indexingType & IndexingShapeMask) != NoIndexingShape; }
static uint32_t vectorLengthOf(const JSObject *o) { return hasIndexedProperties(indexingTypeOf(o)) ? Butterfly_indexingHeader(o->butterfly)->vectorLength : 0; }
static uint32_t arrayLengthOf(const JSObject *o) { return hasIndexedProperties(indexingTypeOf(o)) ? Butterfly_indexingHeader(o->butterfly)->publicLength : 0; }
void ArrayProfile_observeIndexedRead(ArrayProfile *p, JSCell *cell, uint32_t index)
{
    ArrayProfile_observeStructureID(p, cell->structureID);
    if (cell->type >= FirstTypedArrayType && cell->type <= LastTypedArrayTypeExcludingDataView) {
        if (!JSArrayBufferView_inBounds((const JSArrayBufferView *)cell, index))
            ArrayProfile_setFlag(p, ArrayProfileFlag_OutOfBounds);
    } else if (cell->type >= FirstObjectType) {
        const JSObject *o = (const JSObject *)cell;
        bool hasAnyArrayStorage = (indexingTypeOf(o) & IndexingShapeMask) >= ArrayStorageShape;
        if ((hasAnyArrayStorage && index >= vectorLengthOf(o)) || index >= arrayLengthOf(o))
            ArrayProfile_setFlag(p, ArrayProfileFlag_OutOfBounds);
    } else if (cell->type == StringType && index >= JSString_length((const JSString *)cell))
        ArrayProfile_setFlag(p, ArrayProfileFlag_OutOfBounds);
}

bool ObservedResults_isInt52Overflow(double value)
{
    static const double overflowPoint = 0x1p51;
    uint64_t bits, point, negativePoint;
    double negative = -overflowPoint;
    memcpy(&bits, &value, 8), memcpy(&point, &overflowPoint, 8), memcpy(&negativePoint, &negative, 8);
    return bits != negativePoint && bits << 1 >= point << 1;
}
void ArithProfile_observeResult(ArithProfile *p, JSValue v)
{
    if (JSValue_isInt32(v))
        return;
    uint32_t results = ObservedResults_NonNumeric;
    if (JSValue_isNumber(v)) {
        results = ObservedResults_Int32Overflow | ObservedResults_NonNegZeroDouble | ObservedResults_NegZeroDouble;
        if (ObservedResults_isInt52Overflow(JSValue_asDouble(v)))
            results |= ObservedResults_Int52Overflow;
    } else if (v != ValueEmpty && JSValue_isCell(v) && JSValue_asCell(v)->type == HeapBigIntType)
        results = ObservedResults_HeapBigInt;
    ArithProfile_setObserved(p, results);
}
static uint32_t observedTypeOf(JSValue v) { return JSValue_isInt32(v) ? ObservedType_TypeInt32 : JSValue_isNumber(v) ? ObservedType_TypeNumber : ObservedType_TypeNonNumber; }
void ArithProfile_observeArg(ArithProfile *p, JSValue arg) { ArithProfile_setObserved(p, observedTypeOf(arg) << ArithProfile_argObservedTypeShift); }
void ArithProfile_observeLHS(ArithProfile *p, JSValue lhs) { ArithProfile_setObserved(p, observedTypeOf(lhs) << ArithProfile_lhsObservedTypeShift); }
void ArithProfile_observeLHSAndRHS(ArithProfile *p, JSValue lhs, JSValue rhs)
{
    ArithProfile_observeLHS(p, lhs);
    ArithProfile_setObserved(p, observedTypeOf(rhs) << ArithProfile_rhsObservedTypeShift);
}

enum { BASE_CONTIGUOUS_VECTOR_LEN_MAX = 25 };
#define ArrayAllocationProfile_pointerMask ((UINT64_C(1) << ArrayAllocationProfile_vectorLengthShift) - 1)
static uint64_t packedType(uint8_t indexingType, uint32_t vectorLength) { return (uint64_t)indexingType << ArrayAllocationProfile_indexingTypeShift | (uint64_t)vectorLength << ArrayAllocationProfile_vectorLengthShift; }
/// leastUpperBoundOfIndexingTypes(): both are lists.
static uint8_t leastUpperBoundOfIndexingTypes(uint8_t a, uint8_t b)
{
    assert((a & IsArray) == (b & IsArray));
    return a > b ? a : b;
}
void ArrayAllocationProfile_updateProfile(ArrayAllocationProfile *p)
{
    uint64_t storage = LOAD(&p->storage), type = storage & ~ArrayAllocationProfile_pointerMask;
    const JSObject *lastArray = ArrayAllocationProfile_lastArray(p);
    STORE(&p->storage, type);
    if (!lastArray || !Options.useArrayAllocationProfiling)
        return;
    uint8_t current = (uint8_t)(storage >> ArrayAllocationProfile_indexingTypeShift);
    uint8_t indexingType = leastUpperBoundOfIndexingTypes(current & (IndexingShapeMask | IsArray), indexingTypeOf(lastArray));
    if (current & CopyOnWrite) {
        if (indexingType > (IsArray | ContiguousShape))
            indexingType = IsArray | ContiguousShape;
        indexingType |= CopyOnWrite;
    }
    uint32_t largest = (uint8_t)(storage >> ArrayAllocationProfile_vectorLengthShift), length = vectorLengthOf(lastArray);
    if (length > largest)
        largest = length;
    if (largest > BASE_CONTIGUOUS_VECTOR_LEN_MAX)
        largest = BASE_CONTIGUOUS_VECTOR_LEN_MAX;
    STORE(&p->storage, packedType(indexingType, largest));
}
uint8_t ArrayAllocationProfile_selectIndexingType(ArrayAllocationProfile *p)
{
    const JSObject *lastArray = ArrayAllocationProfile_lastArray(p);
    if (lastArray && indexingTypeOf(lastArray) != ArrayAllocationProfile_selectIndexingTypeConcurrently(p))
        ArrayAllocationProfile_updateProfile(p);
    return ArrayAllocationProfile_selectIndexingTypeConcurrently(p);
}
uint32_t ArrayAllocationProfile_vectorLengthHint(ArrayAllocationProfile *p)
{
    const JSObject *lastArray = ArrayAllocationProfile_lastArray(p);
    uint32_t largest = ArrayAllocationProfile_vectorLengthHintConcurrently(p);
    if (lastArray && largest != BASE_CONTIGUOUS_VECTOR_LEN_MAX && vectorLengthOf(lastArray) > largest)
        ArrayAllocationProfile_updateProfile(p);
    return ArrayAllocationProfile_vectorLengthHintConcurrently(p);
}
JSObject *ArrayAllocationProfile_updateLastAllocation(ArrayAllocationProfile *p, JSObject *lastArray)
{
    STORE(&p->storage, (p->storage & ~ArrayAllocationProfile_pointerMask) | (uint64_t)(uintptr_t)lastArray);
    return lastArray;
}
void ArrayAllocationProfile_initializeIndexingMode(ArrayAllocationProfile *p, uint8_t recommendedIndexingMode)
{
    STORE(&p->storage, (p->storage & (UINT64_MAX >> 8)) | (uint64_t)recommendedIndexingMode << ArrayAllocationProfile_indexingTypeShift);
}

typedef struct DefaultProperties { VM *vm; JSObject *prototype; uint32_t count; } DefaultProperties;
static bool countDefaultProperty(void *opaque, const PropertyTableEntry *entry)
{
    DefaultProperties *d = opaque;
    JSValue value = *JSObject_locationForOffset(d->prototype, entry->offset);
    bool isFunction = value != ValueEmpty && JSValue_isCell(value) && JSValue_asCell(value)->type == JSFunctionType;
    if (!isFunction && !(entry->attributes & (ReadOnly | Accessor | CustomAccessor)))
        d->count++;
    return true;
}
static uint32_t possibleDefaultPropertyCount(VM *vm, JSObject *prototype)
{
    Structure *structure = JSCell_structure(&prototype->cell);
    if (!structure->realm || prototype == JSGlobalObject_objectPrototype(structure->realm))
        return 0;
    DefaultProperties d = { vm, prototype, 0 };
    Structure_forEachProperty(vm, structure, countDefaultProperty, &d);
    return d.count;
}
static LocalAllocator *allocatorForFinalObject(VM *vm, uint32_t inlineCapacity) { return Heap_allocatorFor(vm, sizeof(JSObject) + inlineCapacity * sizeof(JSValue), (CellAttributes){ false, HeapCell_JSCell }, true); }
static uint32_t inlineCapacityFor(VM *vm, JSObject *prototype, uint32_t inferred)
{
    if (inferred >= defaultInlineCapacity)
        return inferred > maxInlineCapacity ? maxInlineCapacity : inferred;
    inferred += possibleDefaultPropertyCount(vm, prototype);
    return !inferred || inferred > defaultInlineCapacity ? defaultInlineCapacity : inferred;
}
/// Takes the room that the size class has left over.
static LocalAllocator *allocatorWithSlop(VM *vm, uint32_t *inlineCapacity)
{
    LocalAllocator *allocator = allocatorForFinalObject(vm, *inlineCapacity);
    if (allocator) {
        *inlineCapacity += (uint32_t)((allocator->freeList.cellSize - (sizeof(JSObject) + *inlineCapacity * sizeof(JSValue))) / sizeof(JSValue));
        if (*inlineCapacity > maxInlineCapacity)
            *inlineCapacity = maxInlineCapacity;
    }
    return allocator;
}
static void setStructure(VM *vm, Structure **slot, const JSCell *owner, Structure *structure)
{
    __atomic_store_n(slot, structure, __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, owner, JSValue_fromCell(structure));
}

void ObjectAllocationProfile_initializeProfile(VM *vm, JSGlobalObject *ctx, ObjectAllocationProfile *p, const JSCell *owner, JSObject *prototype, uint32_t inferredInlineCapacity)
{
    assert(!p->allocator && !p->structure);
    uint32_t inlineCapacity = inlineCapacityFor(vm, prototype, inferredInlineCapacity);
    LocalAllocator *allocator = allocatorWithSlop(vm, &inlineCapacity);
    Structure *structure = StructureCache_emptyObjectStructureForPrototype(ctx, prototype, inlineCapacity, false, NULL);
    p->allocator = allocator;
    setStructure(vm, &p->structure, owner, structure);
}

static InlineWatchpointSet *ensurePolyProtoWatchpoint(FunctionExecutable *executable)
{
    if (!executable->polyProtoWatchpoint)
        executable->polyProtoWatchpoint = &SharedPolyProtoWatchpoint_create()->set;
    return executable->polyProtoWatchpoint;
}
static void setPrototypeAndStructure(VM *vm, FunctionRareData *rareData, Structure *structure, JSObject *prototype)
{
    __atomic_store_n(&rareData->objectAllocationProfile.prototype, prototype, __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, &rareData->cell, JSValue_fromCell(prototype));
    setStructure(vm, &rareData->objectAllocationProfile.structure, &rareData->cell, structure);
}
void FunctionRareData_initializeObjectAllocationProfile(VM *vm, JSGlobalObject *ctx, FunctionRareData *rareData, JSObject *prototype, uint32_t inferredInlineCapacity, JSFunction *constructor)
{
    static const FireDetail changed = { .what = "Clearing to be safe because structure has changed" };
    assert(!rareData->objectAllocationProfile.allocator && !rareData->objectAllocationProfile.structure);
    FunctionExecutable *executable = (FunctionExecutable *)JSFunction_executable(constructor);
    StructureID cached = executable->rareData ? executable->rareData->cachedPolyProtoStructureID : 0;
    if (cached) {
        Structure *structure = StructureID_decode(cached);
        JSObject_didBecomePrototype(vm, prototype);
        rareData->objectAllocationProfile.allocator = allocatorForFinalObject(vm, structure->inlineCapacity);
        setPrototypeAndStructure(vm, rareData, structure, prototype);
        return;
    }
    InlineWatchpointSet *polyProtoWatchpoint = ensurePolyProtoWatchpoint(executable);
    bool isPolyProto = InlineWatchpointSet_hasBeenInvalidated(polyProtoWatchpoint) && InferredValue_hasBeenInvalidated(&executable->singleton);
    uint32_t inlineCapacity = inlineCapacityFor(vm, prototype, inferredInlineCapacity);
    if (isPolyProto && inlineCapacity < maxInlineCapacity)
        inlineCapacity++;
    LocalAllocator *allocator = allocatorWithSlop(vm, &inlineCapacity);
    Structure *structure = StructureCache_emptyObjectStructureForPrototype(ctx, prototype, inlineCapacity, isPolyProto, executable);
    if (isPolyProto) {
        assert(Structure_hasPolyProto(structure));
        __atomic_store_n(&FunctionExecutable_ensureRareData(executable)->cachedPolyProtoStructureID, StructureID_encode(structure), __ATOMIC_RELEASE);
        Heap_writeBarrier(vm, &executable->cell, JSValue_fromCell(structure));
    } else {
        Structure_setSharedPolyProtoWatchpoint(vm, structure, (SharedPolyProtoWatchpoint *)(void *)polyProtoWatchpoint);
        if (InlineWatchpointSet_isStillValid(polyProtoWatchpoint) && !rareData->allocationProfileClearingWatchpoint)
            InlineWatchpointSet_add(polyProtoWatchpoint, FunctionRareData_createAllocationProfileClearingWatchpoint(rareData));
    }
    rareData->objectAllocationProfile.allocator = allocator;
    Structure *before = rareData->objectAllocationProfile.structure;
    if (before && before != structure)
        InlineWatchpointSet_fireAll(vm, &rareData->allocationProfileWatchpointSet, &changed);
    setPrototypeAndStructure(vm, rareData, structure, prototype);
}
_Static_assert(offsetof(SharedPolyProtoWatchpoint, set) == 0, "FunctionExecutable.polyProtoWatchpoint is the address of its set");

Structure *FunctionRareData_createInternalFunctionAllocationStructureFromBase(VM *vm, JSGlobalObject *baseRealm, FunctionRareData *rareData, JSObject *prototype, Structure *base)
{
    static const FireDetail rotated = { .what = "InternalFunctionAllocationProfile rotated to a new structure" };
    assert(Structure_hasMonoProto(base));
    StructureID *place = &rareData->internalFunctionAllocationProfile.structureID, before = *place;
    Structure *structure = base->prototype == JSValue_fromCell(prototype) ? base : StructureCache_emptyStructureForPrototypeFromBaseStructure(baseRealm, prototype, base, before);
    if (before && before != StructureID_encode(structure))
        InlineWatchpointSet_fireAll(vm, &rareData->allocationProfileWatchpointSet, &rotated);
    __atomic_store_n(place, StructureID_encode(structure), __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, &rareData->cell, JSValue_fromCell(structure));
    return structure;
}

void GetByIdModeMetadata_initialize(GetByIdModeMetadata *m)
{
    m->defaultMode.structureID = 0;
    m->defaultMode.cachedOffset = 0;
    m->defaultMode.padding1 = 0;
    m->padding4 = 0;
    m->mode = GetByIdMode_Default;
    m->hitCountForLLIntCaching = (uint8_t)Options.prototypeHitCountForLLIntCaching;
}
static void setModeAndStructure(GetByIdModeMetadata *m, GetByIdMode mode, StructureID structureID)
{
    STORE(&m->mode, (uint8_t)mode);
    STORE(&m->defaultMode.structureID, structureID);
    STORE(&m->defaultMode.cachedOffset, 0);
}
void GetByIdModeMetadata_clearToDefaultModeWithoutCache(GetByIdModeMetadata *m) { setModeAndStructure(m, GetByIdMode_Default, 0); }
void GetByIdModeMetadata_setUnsetMode(GetByIdModeMetadata *m, const Structure *structure) { setModeAndStructure(m, GetByIdMode_Unset, StructureID_encode(structure)); }
void GetByIdModeMetadata_setArrayLengthMode(GetByIdModeMetadata *m)
{
    setModeAndStructure(m, GetByIdMode_ArrayLength, 0);
    STORE(&m->hitCountForLLIntCaching, 0);
}
void GetByIdModeMetadata_setProtoLoadMode(GetByIdModeMetadata *m, const Structure *structure, PropertyOffset offset, JSObject *cachedSlot)
{
    _Static_assert(GetByIdMode_ProtoLoad == 0, "the address writes the mode");
    STORE(&m->protoLoadMode.structureID, StructureID_encode(structure));
    STORE(&m->protoLoadMode.cachedOffset, offset);
    STORE(&m->protoLoadMode.cachedSlot, (uint64_t)(uintptr_t)cachedSlot);
    assert(m->mode == GetByIdMode_ProtoLoad && !m->hitCountForLLIntCaching);
}

ToThisStatus ToThisStatus_merge(ToThisStatus a, ToThisStatus b)
{
    switch (a) {
    case ToThisOK:
        return b;
    case ToThisConflicted:
        return ToThisConflicted;
    case ToThisClearedByGC:
        return b == ToThisConflicted ? ToThisConflicted : ToThisClearedByGC;
    }
    __builtin_unreachable();
}

/// FrequentExitSite::subsumes(): `site` may leave tier and kind of place open.
static bool subsumes(FrequentExitSite site, FrequentExitSite other)
{
    return site.bytecodeIndex == other.bytecodeIndex && site.kind == other.kind && (site.jitType == ExitFromAnything || site.jitType == other.jitType)
        && (site.inlineKind == ExitFromAnyInlineKind || site.inlineKind == other.inlineKind);
}
bool UnlinkedCodeBlock_hasExitSite(UnlinkedCodeBlock *u, FrequentExitSite site)
{
    bool found = false;
    Lock_lock(&u->lock);
    for (uint32_t i = u->exitProfileCount; i-- && !found;)
        found = subsumes(site, u->exitProfile[i]);
    Lock_unlock(&u->lock);
    return found;
}
bool CodeBlock_hasExitSite(CodeBlock *code, FrequentExitSite site) { return UnlinkedCodeBlock_hasExitSite(code->unlinkedCode, site); }
bool UnlinkedCodeBlock_addExitSite(UnlinkedCodeBlock *u, FrequentExitSite site)
{
    assert(site.jitType != ExitFromAnything && site.inlineKind != ExitFromAnyInlineKind);
    Lock_lock(&u->lock);
    bool isNew = true;
    for (uint32_t i = 0; i < u->exitProfileCount && isNew; i++)
        isNew = !subsumes(site, u->exitProfile[i]);
    if (isNew) {
        FrequentExitSite *sites = realloc(u->exitProfile, (u->exitProfileCount + 1) * sizeof *sites);
        if (!sites)
            crashBecauseMemoryIsExhausted("the list of exits");
        sites[u->exitProfileCount++] = site;
        u->exitProfile = sites;
    }
    Lock_unlock(&u->lock);
    return isNew;
}

CodeOrigin *InlineCallFrame_getCallerSkippingTailCalls(InlineCallFrame *frame, InlineCallFrameKind *callerCallKind)
{
    CodeOrigin *origin;
    bool tailCallee;
    uint8_t kind;
    do {
        tailCallee = InlineCallFrame_isTail(frame);
        kind = frame->kind;
        origin = &frame->directCaller;
        frame = origin->inlineCallFrame;
    } while (frame && tailCallee);
    if (tailCallee)
        return NULL;
    if (callerCallKind)
        *callerCallKind = (InlineCallFrameKind)kind;
    return origin;
}
