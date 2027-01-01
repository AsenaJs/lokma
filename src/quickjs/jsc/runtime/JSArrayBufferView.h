/// Typed arrays and DataView: births, length and bounds, elements with their conversions, and how the classes answer questions about properties. After runtime/JSArrayBufferView.h and .cpp,
/// JSArrayBufferViewInlines.h, JSGenericTypedArrayView*.h, JSDataView.cpp, TypedArrayAdaptors.h, ToNativeFromValue.h (BSD, two clauses). The struct and the modes are in borders/layout.h.
#ifndef LOKMA_JS_ARRAY_BUFFER_VIEW_H
#define LOKMA_JS_ARRAY_BUFFER_VIEW_H
#include "ArrayBuffer.h"
#include "PropertyMethods.h"
#include "JSString.h"

/// V(name, C type, log2 of its size), in the order of JSType.
#define FOR_EACH_TYPED_ARRAY_TYPE_EXCLUDING_DATA_VIEW(V) \
    V(Int8, int8_t, 0) V(Uint8, uint8_t, 0) V(Uint8Clamped, uint8_t, 0) V(Int16, int16_t, 1) V(Uint16, uint16_t, 1) V(Int32, int32_t, 2) V(Uint32, uint32_t, 2) \
    V(Float16, uint16_t, 1) V(Float32, float, 2) V(Float64, double, 3) V(BigInt64, int64_t, 3) V(BigUint64, uint64_t, 3)
enum { numberOfTypedArrayTypes = LastTypedArrayType - FirstTypedArrayType + 1 };
/// 0 for a DataView.
unsigned logElementSize(uint8_t type);
static inline bool isBigIntTypedArrayType(uint8_t type) { return type == BigInt64ArrayType || type == BigUint64ArrayType; }

/// The big numbers's (JSBigInt.h).
JSBigInt *JSBigInt_createFromInt64(JSGlobalObject *ctx, int64_t value), *JSBigInt_createFromUInt64(JSGlobalObject *ctx, uint64_t value);

/// Of one realm, behind JSGlobalObject_typedArrays(); all zero at first, and visited with the realm. Each kind has two structures, because views over a buffer that can change its size have a ClassInfo of
/// their own. They are made at the first question by the thread of the runtime and may be read by a compiler thread.
typedef struct GlobalTypedArrays {
    Structure *_Atomic structures[numberOfTypedArrayTypes][2];
    JSObject *prototypes[numberOfTypedArrayTypes];
    Structure *arrayBufferStructure, *sharedArrayBufferStructure;
} GlobalTypedArrays;
GlobalTypedArrays *JSGlobalObject_typedArrays(JSGlobalObject *ctx);
void GlobalTypedArrays_visit(GlobalTypedArrays *g, SlotVisitor *v);
/// The prototypes are there already: `prototypes` by JSType from FirstTypedArrayType on, DataView last.
/// `sharedInfo` is the class of SharedArrayBuffer, a HEIR in classes.def.
void GlobalTypedArrays_initialize(VM *vm, JSGlobalObject *ctx, JSObject *const *prototypes, JSObject *arrayBufferPrototype, JSObject *sharedArrayBufferPrototype, const ClassInfo *sharedInfo);
Structure *JSGlobalObject_typedArrayStructure(JSGlobalObject *ctx, uint8_t type, bool isResizableOrGrowableShared);
Structure *JSGlobalObject_typedArrayStructureConcurrently(JSGlobalObject *ctx, uint8_t type, bool isResizableOrGrowableShared);
/// The structure for `new` with another prototype: the class is the one that the buffer asks for.
Structure *JSArrayBufferView_createStructure(VM *vm, JSGlobalObject *ctx, JSValue prototype, uint8_t type, bool isResizableOrGrowableShared);
/// The same out of the realm's cache: all heirs of one kind with one prototype share a structure.
Structure *JSArrayBufferView_structureFor(VM *vm, JSGlobalObject *ctx, JSObject *prototype, uint8_t type, bool isResizableOrGrowableShared);
const ClassInfo *typedArrayClassInfo(uint8_t type, bool isResizableOrGrowableShared);
bool isResizableOrGrowableSharedTypedArrayIncludingDataView(const ClassInfo *info);

/// Births. Makes a view with memory of its own. NULL: an exception is there.
JSArrayBufferView *JSArrayBufferView_create(JSGlobalObject *ctx, Structure *structure, size_t length, bool zeroFill);
/// `vector` is auxiliary memory of the heap with `length` elements, no more than JSArrayBufferView_fastSizeLimit, that nobody else has.
JSArrayBufferView *JSArrayBufferView_createWithFastVector(VM *vm, Structure *structure, size_t length, void *vector);
/// Names a buffer (`length` NULL: it follows the length of the buffer, which can change its size). The caller holds the buffer. NULL: an exception is there.
JSArrayBufferView *JSArrayBufferView_createWithBuffer(JSGlobalObject *ctx, Structure *structure, ArrayBuffer *buffer, size_t byteOffset, const size_t *length);

static inline bool JSArrayBufferView_hasArrayBuffer(const JSArrayBufferView *a) { return a->mode & isHavingArrayBufferMode; }
static inline bool JSArrayBufferView_isResizableOrGrowableShared(const JSArrayBufferView *a) { return a->mode & isResizableOrGrowableSharedMode; }
static inline bool JSArrayBufferView_isAutoLength(const JSArrayBufferView *a) { return a->mode & isAutoLengthMode; }
static inline bool JSArrayBufferView_isDetached(const JSArrayBufferView *a) { return JSArrayBufferView_hasArrayBuffer(a) && !a->vector; }
/// The buffer that is there, NULL if the view has memory of its own. Any thread.
ArrayBuffer *JSArrayBufferView_existingBuffer(const JSArrayBufferView *a);
/// Detached, or it reaches over the end of its buffer now.
bool JSArrayBufferView_isOutOfBounds(const JSArrayBufferView *a);
/// Elements, bytes and first byte as a script sees them; 0 while the view is out of bounds. Any thread.
size_t JSArrayBufferView_length(const JSArrayBufferView *a), JSArrayBufferView_byteLength(const JSArrayBufferView *a), JSArrayBufferView_byteOffset(const JSArrayBufferView *a);
bool JSArrayBufferView_inBounds(const JSArrayBufferView *a, uint64_t index);
/// A door (jsc/doors/buffers.c), today's is in engine/doors_today.h: out of bounds, or over a buffer that can change its size. Object.freeze refuses such a view.
bool js_view_may_change_length(const JSObject *p);
/// `view.buffer`. NULL: an exception is there.
JSArrayBuffer *JSArrayBufferView_possiblySharedJSBuffer(JSGlobalObject *ctx, JSArrayBufferView *a);
void JSArrayBufferView_detachFromArrayBuffer(VM *vm, JSArrayBufferView *a);
void JSArrayBufferView_visitChildren(JSCell *cell, SlotVisitor *v);

/// One element, whatever its kind.
typedef union NativeElement {
    uint8_t bytes[8];
#define LOKMA_ONE(name, type, log) type as##name;
    FOR_EACH_TYPED_ARRAY_TYPE_EXCLUDING_DATA_VIEW(LOKMA_ONE)
#undef LOKMA_ONE
} NativeElement;
/// ValueException for a big number without memory. NaN comes out in its one pure form.
JSValue NativeElement_toJS(JSGlobalObject *ctx, uint8_t type, const NativeElement *e);
/// ToNumber or ToBigInt and the wrapping of the kind. May run a script, which may detach, shrink or grow any buffer: whoever stores the result asks for the bounds afterwards. False: it threw.
bool NativeElement_fromValue(JSGlobalObject *ctx, uint8_t type, JSValue value, NativeElement *e);
void NativeElement_fromNumber(uint8_t type, double number, NativeElement *e);
static inline double numberOf(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
/// `index` is in bounds.
JSValue JSArrayBufferView_getIndex(JSGlobalObject *ctx, const JSArrayBufferView *a, size_t index);
/// JSGenericTypedArrayView::setIndex: converts first, then stores if the index is in bounds still. False: an exception.
bool JSArrayBufferView_setIndex(JSGlobalObject *ctx, JSArrayBufferView *a, uint64_t index, JSValue value);
/// setFromTypedArray: `length` elements, both ranges in bounds, kinds of the same content (numbers or big numbers). The memory may overlap. False: no memory for a copy, an exception is there.
bool JSArrayBufferView_setFromTypedArray(JSGlobalObject *ctx, JSArrayBufferView *to, size_t offset, const JSArrayBufferView *from, size_t fromOffset, size_t length);

/// DataView.prototype.get... and set...: `type` is that of the typed array with this kind of element. ToIndex of the position is the caller's. False or ValueException: it threw.
JSValue JSDataView_getValue(JSGlobalObject *ctx, JSDataView *view, uint64_t byteIndex, uint8_t type, bool isLittleEndian);
bool JSDataView_setValue(JSGlobalObject *ctx, JSDataView *view, uint64_t byteIndex, uint8_t type, JSValue value, bool isLittleEndian);
#endif
