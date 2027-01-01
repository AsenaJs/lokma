/// Typed arrays and DataView. After runtime/JSArrayBufferView.cpp, JSArrayBufferViewInlines.h, JSGenericTypedArrayViewInlines.h, JSDataView.cpp, JSDataViewPrototype.cpp and TypedArrayAdaptors.h (BSD, two
/// clauses).
#include "JSArrayBufferView.h"
#include "JSCell.h"
#include "ClassID.h"
#include "HeapInternals.h"
#include "StructureCache.h"
#include "cutils.h"
#include <math.h>

static const char hasBeenDetached[] = "Underlying ArrayBuffer has been detached from the view or out-of-bounds";
static VM *vmOf(const JSArrayBufferView *a) { return MarkedBlock_blockFor(JSCell_structure(&a->object.cell))->vm; }

unsigned logElementSize(uint8_t type)
{
    static const uint8_t logs[numberOfTypedArrayTypes] = {
#define ONE(name, type, log) [name##ArrayType - FirstTypedArrayType] = log,
        FOR_EACH_TYPED_ARRAY_TYPE_EXCLUDING_DATA_VIEW(ONE)
#undef ONE
    };
    ASSERT(isTypedView(type));
    return logs[type - FirstTypedArrayType];
}

/// Classes. The first of each pair is a row of classes.def, the second is its heir here.
extern const ClassInfo JSDataView_info;
#define ONE(name, type, log) extern const ClassInfo JS##name##Array_info;
FOR_EACH_TYPED_ARRAY_TYPE_EXCLUDING_DATA_VIEW(ONE)
#undef ONE
static const ClassInfo *const fixedInfos[numberOfTypedArrayTypes] = {
#define ONE(name, type, log) [name##ArrayType - FirstTypedArrayType] = &JS##name##Array_info,
    FOR_EACH_TYPED_ARRAY_TYPE_EXCLUDING_DATA_VIEW(ONE)
#undef ONE
    [DataViewType - FirstTypedArrayType] = &JSDataView_info,
};
#define RESIZABLE(name, number, id, size, table) [number - FirstTypedArrayType] = { .className = #name, .parentClass = &JS##name##_info, .inheritsJSTypeRange = { 1, 0 }, .classID = id, .staticClassSize = size, \
    .methodTable = { .visitChildren = JSArrayBufferView_visitChildren, .properties = table } },
#define VIEW(name, id) RESIZABLE(name##Array, name##ArrayType, id, sizeof(JSArrayBufferView), &JSArrayBufferView_propertyMethods)
static const ClassInfo resizableInfos[numberOfTypedArrayTypes] = {
    VIEW(Int8, JS_CLASS_INT8_ARRAY) VIEW(Uint8, JS_CLASS_UINT8_ARRAY) VIEW(Uint8Clamped, JS_CLASS_UINT8C_ARRAY) VIEW(Int16, JS_CLASS_INT16_ARRAY) VIEW(Uint16, JS_CLASS_UINT16_ARRAY)
    VIEW(Int32, JS_CLASS_INT32_ARRAY) VIEW(Uint32, JS_CLASS_UINT32_ARRAY) VIEW(Float16, JS_CLASS_FLOAT16_ARRAY) VIEW(Float32, JS_CLASS_FLOAT32_ARRAY) VIEW(Float64, JS_CLASS_FLOAT64_ARRAY)
    VIEW(BigInt64, JS_CLASS_BIG_INT64_ARRAY) VIEW(BigUint64, JS_CLASS_BIG_UINT64_ARRAY)
    RESIZABLE(DataView, DataViewType, JS_CLASS_DATAVIEW, sizeof(JSDataView), NULL)
};
const ClassInfo *typedArrayClassInfo(uint8_t type, bool isResizable) { return isResizable ? &resizableInfos[type - FirstTypedArrayType] : fixedInfos[type - FirstTypedArrayType]; }
bool isResizableOrGrowableSharedTypedArrayIncludingDataView(const ClassInfo *info) { return (uintptr_t)info - (uintptr_t)resizableInfos < sizeof resizableInfos; }

static TypeInfo typeInfoOf(uint8_t type)
{
    return (TypeInfo){ type, type == DataViewType ? 0 : OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames | OverridesPut | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero };
}
Structure *JSArrayBufferView_createStructure(VM *vm, JSGlobalObject *ctx, JSValue prototype, uint8_t type, bool isResizable)
{
    return Structure_create(vm, ctx, prototype, typeInfoOf(type), typedArrayClassInfo(type, isResizable), 0, 0);
}
Structure *JSArrayBufferView_structureFor(VM *vm, JSGlobalObject *ctx, JSObject *prototype, uint8_t type, bool isResizable)
{
    return StructureCache_structureFor(vm, ctx, prototype, typeInfoOf(type), typedArrayClassInfo(type, isResizable), 0, 0, NULL);
}
void GlobalTypedArrays_initialize(VM *vm, JSGlobalObject *ctx, JSObject *const *prototypes, JSObject *bufferPrototype, JSObject *sharedPrototype, const ClassInfo *sharedInfo)
{
    extern const ClassInfo JSArrayBuffer_info;
    GlobalTypedArrays *g = JSGlobalObject_typedArrays(ctx);
    memcpy(g->prototypes, prototypes, sizeof g->prototypes);
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
    g->arrayBufferStructure = Structure_create(vm, ctx, JSValue_fromCell(bufferPrototype), (TypeInfo){ ArrayBufferType, 0 }, &JSArrayBuffer_info, 0, 0);
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
    g->sharedArrayBufferStructure = Structure_create(vm, ctx, JSValue_fromCell(sharedPrototype), (TypeInfo){ ArrayBufferType, 0 }, sharedInfo, 0, 0);
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
}
Structure *JSGlobalObject_typedArrayStructureConcurrently(JSGlobalObject *ctx, uint8_t type, bool isResizable)
{
    return atomic_load_explicit(&JSGlobalObject_typedArrays(ctx)->structures[type - FirstTypedArrayType][isResizable], memory_order_acquire);
}
Structure *JSGlobalObject_typedArrayStructure(JSGlobalObject *ctx, uint8_t type, bool isResizable)
{
    Structure *s = JSGlobalObject_typedArrayStructureConcurrently(ctx, type, isResizable);
    if (s)
        return s;
    GlobalTypedArrays *g = JSGlobalObject_typedArrays(ctx);
    VM *vm = MarkedBlock_blockFor(g->arrayBufferStructure)->vm;
    s = JSArrayBufferView_createStructure(vm, ctx, JSValue_fromCell(g->prototypes[type - FirstTypedArrayType]), type, isResizable);
    atomic_store_explicit(&g->structures[type - FirstTypedArrayType][isResizable], s, memory_order_release);
    Heap_writeBarrier(vm, JSGlobalObject_cell(ctx), JSValue_fromCell(s));
    if (type != DataViewType)
        JSGlobalObject_typedArrayStructure(ctx, type, !isResizable);
    return s;
}
void GlobalTypedArrays_visit(GlobalTypedArrays *g, SlotVisitor *v)
{
    for (int i = 0; i < numberOfTypedArrayTypes; i++) {
        if (g->prototypes[i])
            SlotVisitor_appendCell(v, g->prototypes[i]);
        for (int k = 0; k < 2; k++) {
            Structure *s = atomic_load_explicit(&g->structures[i][k], memory_order_acquire);
            if (s)
                SlotVisitor_appendCell(v, s);
        }
    }
    if (g->arrayBufferStructure)
        SlotVisitor_appendCell(v, g->arrayBufferStructure);
    if (g->sharedArrayBufferStructure)
        SlotVisitor_appendCell(v, g->sharedArrayBufferStructure);
}

/// Births.
static JSArrayBufferView *newView(VM *vm, Structure *s, Butterfly *butterfly, void *vector, size_t length, size_t byteOffset, uint8_t mode, ArrayBuffer *buffer)
{
    const bool isDataView = mode & isDataViewMode;
    JSArrayBufferView *a = Heap_allocate(vm, isDataView ? sizeof(JSDataView) : sizeof *a, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    *a = (JSArrayBufferView){ .object.butterfly = butterfly, .vector = vector, .length = length, .byteOffset = byteOffset, .mode = mode };
    if (isDataView)
        ((JSDataView *)a)->buffer = buffer;
    JSCell_initialize(&a->object.cell, s);
    return JSCell_finishCreation(vm, a);
}
/// A large view that never got a buffer frees its memory itself.
static void finalizeOversize(VM *vm, JSCell *cell, void *context)
{
    JSArrayBufferView *a = (JSArrayBufferView *)(void *)cell;
    (void)context;
    if (a->mode != OversizeTypedArray)
        return;
    VMArrayBuffers_didFree(vm, a->length << logElementSize(cell->type));
    free(a->vector);
}
static const WeakHandleOwner ownerOfOversize = { .finalize = finalizeOversize };

JSArrayBufferView *JSArrayBufferView_createWithFastVector(VM *vm, Structure *s, size_t length, void *vector)
{
    ASSERT(length <= JSArrayBufferView_fastSizeLimit);
    return newView(vm, s, NULL, vector, length, 0, FastTypedArray, NULL);
}

JSArrayBufferView *JSArrayBufferView_create(JSGlobalObject *ctx, Structure *s, size_t length, bool zeroFill)
{
    VM *vm = MarkedBlock_blockFor(s)->vm;
    const uint8_t type = Structure_type(s);
    ASSERT(type != DataViewType && !isResizableOrGrowableSharedTypedArrayIncludingDataView(s->classInfo));
    if (length <= JSArrayBufferView_fastSizeLimit) {
        size_t size = ((length << logElementSize(type)) + 7) & ~(size_t)7;
        void *vector = Heap_allocate(vm, size ? size : 8, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
        if (!vector) {
            throwOutOfMemoryError(ctx);
            return NULL;
        }
        if (zeroFill)
            memset(vector, 0, size);
        return newView(vm, s, NULL, vector, length, 0, FastTypedArray, NULL);
    }
    void *vector = length > ArrayBuffer_maximumByteLength >> logElementSize(type) ? NULL : ArrayBuffer_tryAllocateMemory(vm, length << logElementSize(type), zeroFill);
    if (!vector) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    JSArrayBufferView *a = newView(vm, s, NULL, vector, length, 0, OversizeTypedArray, NULL);
    Weak_new(ctx, &a->object.cell, &ownerOfOversize, NULL);
    VMArrayBuffers_didAllocate(vm, length << logElementSize(type));
    ensureStillAlive(a);
    return a;
}
JSArrayBufferView *JSArrayBufferView_createWithBuffer(JSGlobalObject *ctx, Structure *s, ArrayBuffer *buffer, size_t byteOffset, const size_t *length)
{
    VM *vm = MarkedBlock_blockFor(s)->vm;
    const uint8_t type = Structure_type(s);
    const bool isResizable = ArrayBuffer_isResizableOrGrowableShared(buffer), isDataView = type == DataViewType;
    if (ArrayBuffer_isDetached(buffer)) {
        JS_ThrowTypeError(ctx, "%s", hasBeenDetached);
        return NULL;
    }
    RELEASE_ASSERT((length || isResizable) && isResizable == isResizableOrGrowableSharedTypedArrayIncludingDataView(s->classInfo));
    size_t byteLength = ArrayBuffer_byteLength(buffer), size = length ? *length : 0;
    if (byteOffset > byteLength || size > (byteLength - byteOffset) >> logElementSize(type)) {
        JS_ThrowRangeError(ctx, "Length out of range of buffer");
        return NULL;
    }
    if (byteOffset & (((size_t)1 << logElementSize(type)) - 1)) {
        JS_ThrowRangeError(ctx, "Byte offset is not aligned");
        return NULL;
    }
    uint8_t mode = isDataView ? DataViewMode : WastefulTypedArray;
    if (isResizable)
        mode |= (ArrayBuffer_isGrowableShared(buffer) ? isGrowableSharedMode : isResizableNonSharedMode) | (length ? 0 : isAutoLengthMode);
    Butterfly *butterfly = NULL;
    ArrayBuffer_ref(buffer);
    if (!isDataView) {
        IndexingHeader *header = Heap_allocate(vm, sizeof *header, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_Assert);
        header->arrayBuffer = buffer;
        butterfly = (Butterfly *)(void *)(header + 1);
    }
    JSArrayBufferView *a = newView(vm, s, butterfly, (char *)buffer->data + byteOffset, size, byteOffset, mode, buffer);
    ArrayBuffer_addReference(vm, buffer, &a->object.cell);
    ArrayBuffer_deref(buffer);
    ensureStillAlive(a);
    return a;
}

ArrayBuffer *JSArrayBufferView_existingBuffer(const JSArrayBufferView *a)
{
    if (a->mode & isDataViewMode)
        return ((const JSDataView *)a)->buffer;
    return JSArrayBufferView_hasArrayBuffer(a) ? Butterfly_indexingHeader(a->object.butterfly)->arrayBuffer : NULL;
}
static ArrayBuffer *slowDownAndWasteMemory(JSGlobalObject *ctx, JSArrayBufferView *a)
{
    VM *vm = vmOf(a);
    const size_t byteLength = a->length << logElementSize(a->object.cell.type);
    const bool isOversize = a->mode == OversizeTypedArray;
    Heap_incrementDeferralDepth(vm);
    ArrayBuffer *buffer;
    if (isOversize)
        buffer = ArrayBuffer_tryCreateFromBytes(a->vector, byteLength, NULL, NULL);
    else if ((buffer = ArrayBuffer_tryCreate(vm, byteLength, NULL, false)))
        memcpy(buffer->data, a->vector, byteLength);
    if (buffer) {
        size_t capacity = Structure_outOfLineCapacity(Structure_maxOffset(JSCell_structure(&a->object.cell)));
        Butterfly *b = JSObject_allocateMoreOutOfLineStorage(ctx, &a->object, capacity, capacity);
        Butterfly_indexingHeader(b)->arrayBuffer = buffer;
        JSCell_lock(&a->object.cell);
        __atomic_store_n(&a->object.butterfly, b, __ATOMIC_RELAXED);
        __atomic_store_n(&a->vector, buffer->data, __ATOMIC_RELAXED);
        __atomic_store_n(&a->mode, (uint8_t)WastefulTypedArray, __ATOMIC_RELEASE);
        JSCell_unlock(&a->object.cell);
        Heap_writeBarrierOwner(vm, &a->object.cell);
        if (isOversize)
            VMArrayBuffers_didFree(vm, byteLength);
        ArrayBuffer_addReference(vm, buffer, &a->object.cell);
        ArrayBuffer_deref(buffer);
    }
    Heap_decrementDeferralDepth(vm);
    return buffer;
}
ArrayBuffer *JSArrayBufferView_possiblySharedBuffer(JSGlobalObject *ctx, JSArrayBufferView *a)
{
    return JSArrayBufferView_hasArrayBuffer(a) ? JSArrayBufferView_existingBuffer(a) : slowDownAndWasteMemory(ctx, a);
}
JSArrayBuffer *JSArrayBufferView_possiblySharedJSBuffer(JSGlobalObject *ctx, JSArrayBufferView *a)
{
    ArrayBuffer *buffer = JSArrayBufferView_possiblySharedBuffer(ctx, a);
    if (!buffer) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    JSArrayBuffer *o = ArrayBuffer_toJS(JSCell_structure(&a->object.cell)->realm, buffer);
    ensureStillAlive(a);
    return o;
}
void JSArrayBufferView_detachFromArrayBuffer(VM *vm, JSArrayBufferView *a)
{
    RELEASE_ASSERT(JSArrayBufferView_hasArrayBuffer(a));
    JSCell_lock(&a->object.cell);
    __atomic_store_n(&a->length, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&a->byteOffset, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&a->vector, NULL, __ATOMIC_RELAXED);
    JSCell_unlock(&a->object.cell);
    JSGlobalObject *realm = JSCell_structure(&a->object.cell)->realm;
    if (realm)
        WatchpointSet_fireAll(vm, &JSGlobalObject_watchpoints(realm)->arrayBufferDetachWatchpointSet, &(FireDetail){ .what = "An array buffer was detached" });
}
void JSArrayBufferView_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSArrayBufferView *a = (JSArrayBufferView *)(void *)cell;
    JSObject_visitChildren(cell, v);
    JSCell_lock(cell);
    uint8_t mode = a->mode;
    void *vector = a->vector;
    size_t bytes = a->length << logElementSize(cell->type);
    ArrayBuffer *buffer = JSArrayBufferView_existingBuffer(a);
    JSCell_unlock(cell);
    if (buffer)
        SlotVisitor_addOpaqueRoot(v, buffer);
    else if (mode == OversizeTypedArray)
        SlotVisitor_reportExtraMemoryVisited(v, bytes);
    else
        SlotVisitor_markAuxiliary(v, vector);
}

/// Length and bounds.
bool JSArrayBufferView_isOutOfBounds(const JSArrayBufferView *a)
{
    if (JSArrayBufferView_isDetached(a))
        return true;
    if (canUseArrayBufferViewRawFieldsDirectly(a->mode) && !JSArrayBufferView_isResizableOrGrowableShared(a))
        return false;
    size_t byteLength = ArrayBuffer_byteLength(JSArrayBufferView_existingBuffer(a)), start = a->byteOffset;
    return start > byteLength || (!JSArrayBufferView_isAutoLength(a) && start + (a->length << logElementSize(a->object.cell.type)) > byteLength);
}
size_t JSArrayBufferView_length(const JSArrayBufferView *a)
{
    if (canUseArrayBufferViewRawFieldsDirectly(a->mode))
        return a->length;
    if (JSArrayBufferView_isOutOfBounds(a))
        return 0;
    return JSArrayBufferView_isAutoLength(a) ? (ArrayBuffer_byteLength(JSArrayBufferView_existingBuffer(a)) - a->byteOffset) >> logElementSize(a->object.cell.type) : a->length;
}
size_t JSArrayBufferView_byteLength(const JSArrayBufferView *a) { return JSArrayBufferView_length(a) << logElementSize(a->object.cell.type); }
size_t JSArrayBufferView_byteOffset(const JSArrayBufferView *a) { return JSArrayBufferView_isOutOfBounds(a) ? 0 : a->byteOffset; }
bool JSArrayBufferView_inBounds(const JSArrayBufferView *a, uint64_t index) { return index < JSArrayBufferView_length(a); }

/// Elements.
JSValue NativeElement_toJS(JSGlobalObject *ctx, uint8_t type, const NativeElement *e)
{
    JSBigInt *big;
    switch (type) {
    case Int8ArrayType: return JSValue_fromInt32(e->asInt8);
    case Uint8ArrayType: case Uint8ClampedArrayType: return JSValue_fromInt32(e->asUint8);
    case Int16ArrayType: return JSValue_fromInt32(e->asInt16);
    case Uint16ArrayType: return JSValue_fromInt32(e->asUint16);
    case Int32ArrayType: return JSValue_fromInt32(e->asInt32);
    case Uint32ArrayType: return e->asUint32 <= INT32_MAX ? JSValue_fromInt32((int32_t)e->asUint32) : JSValue_fromDouble(e->asUint32);
    case Float16ArrayType: return JSValue_fromDouble(purifyNaN(fromfp16(e->asFloat16)));
    case Float32ArrayType: return JSValue_fromDouble(purifyNaN((double)e->asFloat32));
    case Float64ArrayType: return JSValue_fromDouble(purifyNaN(e->asFloat64));
    case BigInt64ArrayType: big = JSBigInt_createFromInt64(ctx, e->asBigInt64); break;
    case BigUint64ArrayType: big = JSBigInt_createFromUInt64(ctx, e->asBigUint64); break;
    default: RELEASE_ASSERT(false); return ValueException;
    }
    return big ? JSValue_fromCell(big) : ValueException;
}
static uint32_t wrapped(double d)
{
    if (d >= INT32_MIN && d <= INT32_MAX)
        return (uint32_t)(int32_t)d;
    if (!isfinite(d))
        return 0;
    d = fmod(trunc(d), 4294967296.0);
    return (uint32_t)(d < 0 ? d + 4294967296.0 : d);
}
void NativeElement_fromNumber(uint8_t type, double d, NativeElement *e)
{
    switch (type) {
    case Int8ArrayType: case Uint8ArrayType: e->asUint8 = (uint8_t)wrapped(d); return;
    case Uint8ClampedArrayType: e->asUint8 = !(d > 0) ? 0 : d > 255 ? 255 : (uint8_t)lrint(d); return;
    case Int16ArrayType: case Uint16ArrayType: e->asUint16 = (uint16_t)wrapped(d); return;
    case Int32ArrayType: case Uint32ArrayType: e->asUint32 = wrapped(d); return;
    case Float16ArrayType: e->asFloat16 = isnan(d) ? 0x7e00 : tofp16(d); return;
    case Float32ArrayType: e->asFloat32 = (float)d; return;
    case Float64ArrayType: e->asFloat64 = d; return;
    default: RELEASE_ASSERT(false);
    }
}
bool NativeElement_fromValue(JSGlobalObject *ctx, uint8_t type, JSValue value, NativeElement *e)
{
    if (isBigIntTypedArrayType(type))
        return !JS_ToBigInt64(ctx, &e->asBigInt64, value);
    double d;
    if (JSValue_isInt32(value))
        d = JSValue_asInt32(value);
    else if (JSValue_isDouble(value))
        d = JSValue_asDouble(value);
    else if (JS_ToFloat64(ctx, &d, value))
        return false;
    NativeElement_fromNumber(type, d, e);
    return true;
}
static char *addressOf(const JSArrayBufferView *a, size_t index) { return (char *)a->vector + (index << logElementSize(a->object.cell.type)); }
/// One access for each element, as another thread may write a shared one.
static void load(NativeElement *e, const void *from, unsigned log)
{
    switch (log) {
    case 0: e->asUint8 = __atomic_load_n((const uint8_t *)from, __ATOMIC_RELAXED); return;
    case 1: e->asUint16 = __atomic_load_n((const uint16_t *)from, __ATOMIC_RELAXED); return;
    case 2: e->asUint32 = __atomic_load_n((const uint32_t *)from, __ATOMIC_RELAXED); return;
    case 3: e->asBigUint64 = __atomic_load_n((const uint64_t *)from, __ATOMIC_RELAXED); return;
    }
}
static void store(void *to, const NativeElement *e, unsigned log)
{
    switch (log) {
    case 0: __atomic_store_n((uint8_t *)to, e->asUint8, __ATOMIC_RELAXED); return;
    case 1: __atomic_store_n((uint16_t *)to, e->asUint16, __ATOMIC_RELAXED); return;
    case 2: __atomic_store_n((uint32_t *)to, e->asUint32, __ATOMIC_RELAXED); return;
    case 3: __atomic_store_n((uint64_t *)to, e->asBigUint64, __ATOMIC_RELAXED); return;
    }
}
JSValue JSArrayBufferView_getIndex(JSGlobalObject *ctx, const JSArrayBufferView *a, size_t index)
{
    const uint8_t type = a->object.cell.type;
    NativeElement e;
    ASSERT(JSArrayBufferView_inBounds(a, index));
    load(&e, addressOf(a, index), logElementSize(type));
    return NativeElement_toJS(ctx, type, &e);
}
bool JSArrayBufferView_setIndex(JSGlobalObject *ctx, JSArrayBufferView *a, uint64_t index, JSValue value)
{
    const uint8_t type = a->object.cell.type;
    NativeElement e;
    if (!NativeElement_fromValue(ctx, type, value, &e))
        return false;
    if (JSArrayBufferView_inBounds(a, index))
        store(addressOf(a, (size_t)index), &e, logElementSize(type));
    ensureStillAlive(a);
    return true;
}
bool JSArrayBufferView_setFromTypedArray(JSGlobalObject *ctx, JSArrayBufferView *to, size_t offset, const JSArrayBufferView *from, size_t fromOffset, size_t length)
{
    const uint8_t type = to->object.cell.type, fromType = from->object.cell.type;
    const unsigned log = logElementSize(type), fromLog = logElementSize(fromType);
    RELEASE_ASSERT(isBigIntTypedArrayType(type) == isBigIntTypedArrayType(fromType));
    RELEASE_ASSERT(offset <= JSArrayBufferView_length(to) && length <= JSArrayBufferView_length(to) - offset);
    RELEASE_ASSERT(fromOffset <= JSArrayBufferView_length(from) && length <= JSArrayBufferView_length(from) - fromOffset);
    if (!length)
        return true;
    char *dst = addressOf(to, offset), *src = addressOf(from, fromOffset), *copy = NULL;
    const bool sameBits = type == fromType || isBigIntTypedArrayType(type) || (log == fromLog && type < Float16ArrayType && fromType < Float16ArrayType && (type != Uint8ClampedArrayType || fromType == Uint8ArrayType));
    if (sameBits) {
        memmove(dst, src, length << log);
        return true;
    }
    if (dst < src + (length << fromLog) && src < dst + (length << log)) {
        copy = malloc(length << fromLog);
        if (!copy) {
            throwOutOfMemoryError(ctx);
            return false;
        }
        src = memcpy(copy, src, length << fromLog);
    }
    for (size_t i = 0; i < length; i++) {
        NativeElement e, f;
        load(&e, src + (i << fromLog), fromLog);
        NativeElement_fromNumber(type, numberOf(NativeElement_toJS(ctx, fromType, &e)), &f);
        store(dst + (i << log), &f, log);
    }
    free(copy);
    return true;
}

/// DataView. Its bounds are asked behind every conversion.
static void turn(NativeElement *e, unsigned log)
{
    for (unsigned i = 0, n = 1u << log; i < n / 2; i++) {
        uint8_t byte = e->bytes[i];
        e->bytes[i] = e->bytes[n - 1 - i];
        e->bytes[n - 1 - i] = byte;
    }
}
static char *placeIn(JSGlobalObject *ctx, JSDataView *d, uint64_t at, unsigned log)
{
    if (JSArrayBufferView_isOutOfBounds(&d->view)) {
        JS_ThrowTypeError(ctx, "%s", hasBeenDetached);
        return NULL;
    }
    size_t length = JSArrayBufferView_length(&d->view), size = (size_t)1 << log;
    if (size > length || at > length - size) {
        JS_ThrowRangeError(ctx, "Out of bounds access");
        return NULL;
    }
    return (char *)d->view.vector + at;
}
JSValue JSDataView_getValue(JSGlobalObject *ctx, JSDataView *d, uint64_t at, uint8_t type, bool isLittleEndian)
{
    const unsigned log = logElementSize(type);
    char *place = placeIn(ctx, d, at, log);
    if (!place)
        return ValueException;
    NativeElement e;
    memcpy(e.bytes, place, (size_t)1 << log);
    if (!isLittleEndian)
        turn(&e, log);
    ensureStillAlive(d);
    return NativeElement_toJS(ctx, type, &e);
}
bool JSDataView_setValue(JSGlobalObject *ctx, JSDataView *d, uint64_t at, uint8_t type, JSValue value, bool isLittleEndian)
{
    const unsigned log = logElementSize(type);
    NativeElement e;
    if (!NativeElement_fromValue(ctx, type, value, &e))
        return false;
    char *place = placeIn(ctx, d, at, log);
    if (!place)
        return false;
    if (!isLittleEndian)
        turn(&e, log);
    memcpy(place, e.bytes, (size_t)1 << log);
    ensureStillAlive(d);
    return true;
}

/// The table for the switch over classes. A name that is a canonical numeric string never reaches the ordinary object. If it is no index below 2^32 - 1 it is no element either, because no view is that
/// long (ArrayBuffer_maximumByteLength).
static JSArrayBufferView *viewOf(JSObject *o) { return (JSArrayBufferView *)o; }
static bool isNumeric(JSObject *o, JSAtom name) { return JSAtom_isCanonicalNumericIndexString(vmOf(viewOf(o)), name); }
static bool getOwnByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    if (!JSArrayBufferView_inBounds(viewOf(o), index))
        return false;
    JSValue value = JSArrayBufferView_getIndex(ctx, viewOf(o), index);
    if (value == ValueException)
        return false;
    PropertySlot_setSlot(slot, o, 0, value, invalidOffset);
    PropertySlot_disableCaching(slot);
    return true;
}
static bool getOwn(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot) { return !isNumeric(o, name) && JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot); }
/// Behind the view the receiver is somebody else, who gets the value if the index is one of the view: OrdinarySet.
static PropertyRefusal putElsewhere(JSGlobalObject *ctx, const JSArrayBufferView *view, uint32_t index, JSValue value, JSValue receiver)
{
    if (!JSValue_isCell(receiver) || !JSCell_isObject(JSValue_asCell(receiver)))
        return PropertyRefusal_ReadOnly;
    JSObject *o = (JSObject *)(void *)JSValue_asCell(receiver);
    PropertySlot own;
    PropertySlot_init(&own);
    const bool exists = JSObject_getOwnPropertySlotByIndex(ctx, o, index, &own);
    if (VM_fields(vmOf(view))->exception)
        return PropertyRefusal_Threw;
    if (exists && own.attributes & (Accessor | CustomAccessor))
        return PropertyRefusal_NoSetter;
    if (exists && own.attributes & ReadOnly)
        return PropertyRefusal_ReadOnly;
    return JSObject_defineOwnIndexedProperty(ctx, o, index, &(PropertyDescriptor){ value, ValueUndefined, ValueUndefined, 0, exists ? Descriptor_hasValue : Descriptor_hasValue | Descriptor_hasWritable | Descriptor_hasEnumerable | Descriptor_hasConfigurable });
}
static PropertyRefusal putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode)
{
    (void)isStrictMode;
    if (receiver == JSValue_fromCell(o))
        return JSArrayBufferView_setIndex(ctx, viewOf(o), index, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
    return JSArrayBufferView_inBounds(viewOf(o), index) ? putElsewhere(ctx, viewOf(o), index, value, receiver) : PropertyRefusal_None;
}
static PropertyRefusal put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    if (!isNumeric(o, name))
        return JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
    NativeElement e;
    return receiver != JSValue_fromCell(o) || NativeElement_fromValue(ctx, o->cell.type, value, &e) ? PropertyRefusal_None : PropertyRefusal_Threw;
}
static PropertyRefusal defineByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    if (!JSArrayBufferView_inBounds(viewOf(o), index))
        return PropertyRefusal_NotExtensible;
    if (d->present & (Descriptor_hasGet | Descriptor_hasSet))
        return PropertyRefusal_ChangeAccessMechanism;
    if (d->present & Descriptor_hasConfigurable && d->attributes & DontDelete)
        return PropertyRefusal_ChangeConfigurable;
    if (d->present & Descriptor_hasEnumerable && d->attributes & DontEnum)
        return PropertyRefusal_ChangeEnumerable;
    if (d->present & Descriptor_hasWritable && d->attributes & ReadOnly)
        return PropertyRefusal_ChangeWritable;
    return !(d->present & Descriptor_hasValue) || JSArrayBufferView_setIndex(ctx, viewOf(o), index, d->value) ? PropertyRefusal_None : PropertyRefusal_Threw;
}
static PropertyRefusal define(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *d)
{
    return isNumeric(o, name) ? PropertyRefusal_NotExtensible : JSObject_defineOwnPropertyOrdinary(ctx, o, name, d);
}
static bool deleteByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { return (void)ctx, !JSArrayBufferView_inBounds(viewOf(o), index); }
static bool deleteNamed(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    if (!isNumeric(o, name))
        return JSObject_deletePropertyOrdinary(ctx, o, name, slot);
    if (slot)
        *slot = (DeletePropertySlot){ invalidOffset, DeletePropertySlot_ConfigurableMiss, false };
    return true;
}
static bool ownNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    for (size_t i = 0, n = JSArrayBufferView_length(viewOf(o)); i < n; i++)
        names->index(names->opaque, (uint32_t)i, 0);
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return true;
}
const PropertyMethods JSArrayBufferView_propertyMethods = {
    .getOwnPropertySlot = getOwn, .getOwnPropertySlotByIndex = getOwnByIndex, .put = put, .putByIndex = putByIndex, .defineOwnProperty = define, .defineOwnIndexedProperty = defineByIndex,
    .deleteProperty = deleteNamed, .deletePropertyByIndex = deleteByIndex, .getOwnPropertyNames = ownNames,
};
