/// Elements of an object: the butterfly with its kinds, its growth and its sparse map; reads, writes, definitions, deletions by number, and `length`. From our own description, and from what the
/// stock bun shows of its lists (describeArray); JSObject.*, JSArray.* and ArrayConventions.h (LGPL) were not read. Butterfly*, ArrayStorage*, SparseArrayValueMap.*, IndexingType* (BSD) were.
#ifndef LOKMA_JS_OBJECT_ELEMENTS_H
#define LOKMA_JS_OBJECT_ELEMENTS_H
#include "JSObjectProperties.h"

/// Measured on the stock bun, not read. minArrayStorageConstructionLength lies above 100,000,000 and is at most this number.
enum {
    baseContiguousVectorLength = 3, baseContiguousVectorLengthEmpty = 5, baseArrayStorageVectorLength = 4, minBeyondLengthSparseIndex = 1000, minSparseArrayIndex = 100000,
    minDensityMultiplier = 8, maxLengthForContiguousShift = 128, minArrayStorageConstructionLength = 0x8000000,
    maxStorageVectorLength = IndexingHeader_maximumLength - (int)(sizeof(ArrayStorage) / sizeof(JSValue)),
};
/// The highest index: 2^32 - 2.
#define MAX_ARRAY_INDEX UINT32_C(0xfffffffe)

typedef struct SparseArrayEntry { uint32_t attributes, index; JSValue value; } SparseArrayEntry;
struct SparseArrayValueMap { JSCell cell; SparseArrayEntry *table; uint32_t capacity, size, deleted; bool sparseMode, lengthIsReadOnly, hasAnyKindOfGetterSetterProperties; };
SparseArrayValueMap *SparseArrayValueMap_create(VM *vm);
void SparseArrayValueMap_visitChildren(JSCell *cell, SlotVisitor *v), SparseArrayValueMap_destroy(VM *vm, JSCell *cell);
SparseArrayEntry *SparseArrayValueMap_find(const SparseArrayValueMap *m, uint32_t index);
/// The entry of `index`, a new one with ValueUndefined if there is none. Good until the next call.
SparseArrayEntry *SparseArrayValueMap_add(VM *vm, JSObject *array, SparseArrayValueMap *m, uint32_t index, bool *isNew);
void SparseArrayValueMap_remove(SparseArrayValueMap *m, uint32_t index);
/// NULL behind the last one; `*cursor` is 0 at first. The order means nothing.
SparseArrayEntry *SparseArrayValueMap_next(const SparseArrayValueMap *m, uint32_t *cursor);

/// What the VM keeps for lists. VM_arrays belongs to whoever lays out the VM; VMArrays_visit is for its constraint, VMArrays_end stands behind Heap_destroy().
typedef struct StringRecursionChecker StringRecursionChecker;
typedef struct VMArrays { Structure *sparseArrayValueMapStructure, *cellButterflyStructures[3], *cellButterflyOnlyAtomStringsStructure; JSBigInt *heapBigIntConstantOne; struct ArraySpaces *spaces; StringRecursionChecker *stringRecursion; } VMArrays;
VMArrays *VM_arrays(VM *vm);
void VMArrays_initialize(VM *vm), VMArrays_visit(VM *vm, SlotVisitor *v), VMArrays_end(VM *vm);

/// What a realm keeps for lists. JSGlobalObject_arrays belongs to whoever lays out the realm; RealmArrays_visit is for its visitChildren.
enum { NumberOfArrayIndexingModes = 10 };
typedef struct RealmArrays { Structure *originalArrayStructureForIndexingShape[NumberOfArrayIndexingModes], *arrayStructureForIndexingShapeDuringAllocation[NumberOfArrayIndexingModes]; } RealmArrays;
RealmArrays *JSGlobalObject_arrays(JSGlobalObject *ctx);
/// Once, behind the birth of Array.prototype; the type and the class are those of a list.
void JSGlobalObject_initializeArrayStructures(VM *vm, JSGlobalObject *ctx, JSObject *arrayPrototype, TypeInfo typeInfo, const ClassInfo *classInfo);
void RealmArrays_visit(RealmArrays *a, SlotVisitor *v);
/// An element of a prototype may refuse a write or run a script: every list of the realm, and of all realms that lead to it, asks from now on.
void JSGlobalObject_haveABadTime(VM *vm, JSGlobalObject *ctx);
void JSObject_switchToSlowPutArrayStorage(VM *vm, JSObject *o);
/// Behind every change of the prototype of `o`: the objects whose elements the new chain may answer for ask it from now on.
void JSObject_didChangePrototype(VM *vm, JSObject *o);
/// Structure::holesMustForwardToPrototype: does any prototype have elements, or answer by itself?
bool JSObject_holesMustForwardToPrototype(const JSObject *o);

static inline ArrayStorage *Butterfly_arrayStorage(Butterfly *b) { return (ArrayStorage *)(void *)b; }
static inline JSCellButterfly *JSCellButterfly_fromButterfly(Butterfly *b) { return (JSCellButterfly *)(void *)((char *)b - offsetof(JSCellButterfly, values)); }
static inline Butterfly *JSCellButterfly_toButterfly(JSCellButterfly *c) { return (Butterfly *)(void *)c->values; }
/// What lies in a slot of a vector of this shape, ValueEmpty for a hole. A Double that is an integer comes out as a double all the same.
static inline JSValue Butterfly_valueOfSlot(uint8_t shape, JSValue bits)
{
    if (shape != DoubleShape)
        return bits;
    double d;
    memcpy(&d, &bits, sizeof d);
    return d != d ? ValueEmpty : JSValue_fromDouble(d);
}
/// Shared elements of a literal. Int32, Double or Contiguous follows from the values, which are no holes. NULL: no memory.
JSCellButterfly *JSCellButterfly_tryCreate(VM *vm, const JSValue *values, uint32_t length);

static inline uint8_t JSObject_indexingShape(const JSObject *o) { return o->cell.indexingTypeAndMisc & IndexingShapeMask; }
static inline bool JSObject_isJSArray(const JSObject *o) { return o->cell.indexingTypeAndMisc & IsArray; }
/// The length of a list.
static inline uint32_t JSArray_length(const JSObject *a) { return a->butterfly && JSObject_indexingShape(a) ? Butterfly_indexingHeader(a->butterfly)->publicLength : 0; }

/// The first room of a list that had none, all holes. False: an exception.
bool JSObject_createInitialUndecided(JSGlobalObject *ctx, JSObject *o, uint32_t length);
/// A list; `structure` is one of the realm for lists, Undecided or ArrayStorage, or of a class under it. NULL: no memory.
JSObject *JSArray_tryCreate(VM *vm, Structure *structure, uint32_t length);
/// The same with room for `vectorLengthHint` elements, if that is more.
JSObject *JSArray_tryCreateWithHint(VM *vm, Structure *structure, uint32_t length, uint32_t vectorLengthHint);
/// A list of these values, as the instruction for a literal makes it, `stride` 1 or -1 places from one to the next: `structure` is one of the realm for lists, and the list goes on to the kind that the values need. NULL: no memory.
JSObject *JSArray_tryCreateWithValues(JSGlobalObject *ctx, Structure *structure, const JSValue *values, ptrdiff_t stride, uint32_t length);
/// `structure` has the copy-on-write kind of `elements`, or is one of a bad time; then the values are copied.
JSObject *JSArray_createWithCellButterfly(VM *vm, Structure *structure, JSCellButterfly *elements);

/// The object itself; the answer is never one to be kept in a cache of names.
bool JSObject_getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot);
bool JSObject_getPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot);
/// The value, through the prototypes, a getter runs. ValueException: it threw.
JSValue JSObject_getIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index);
/// o[index] = value with `o` as receiver.
PropertyRefusal JSObject_putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value);
/// Makes or replaces the element with these attributes and asks no prototype.
PropertyRefusal JSObject_putDirectIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, uint32_t attributes);
/// Object.defineProperty for a number, with all questions; for a list also whether its `length` may grow.
PropertyRefusal JSObject_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
bool JSObject_deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index);
/// In rising order; `functor` changes nothing and makes no cell.
void JSObject_forEachOwnIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index, uint32_t attributes), void *opaque_);
/// ReadOnly: the length may not change. NotConfigurable: an element that may not go stopped it, the length is then one behind that element.
PropertyRefusal JSArray_setLength(JSGlobalObject *ctx, JSObject *a, uint32_t length);
bool JSArray_isLengthWritable(const JSObject *a);
void JSArray_setLengthReadOnly(JSGlobalObject *ctx, JSObject *a);
/// Take `count` elements out at `start`, or make so many holes there, with the length. 1: done; 0: nothing was done, the elements have to be asked one by one; -1: it threw. The range lies in the list.
int JSArray_shiftCount(JSGlobalObject *ctx, JSObject *a, uint32_t start, uint32_t count, bool isShift), JSArray_unshiftCount(JSGlobalObject *ctx, JSObject *a, uint32_t start, uint32_t count);
/// ValueEmpty and NULL: not in one go. ValueException: it threw.
JSValue JSArray_tryFastPop(JSGlobalObject *ctx, JSObject *a);
JSObject *JSArray_tryFastSlice(JSGlobalObject *ctx, JSObject *o, uint32_t start, uint32_t count);
/// Before the transition PreventExtensions, Seal or Freeze of an object: its elements go into the map, each with its attributes.
void JSObject_prepareElementsFor(JSGlobalObject *ctx, JSObject *o, TransitionKind kind);
void JSObject_convertToArrayStorage(VM *vm, JSObject *o);
/// A block of its own for a list with shared elements. False: no memory, thrown.
bool JSObject_convertFromCopyOnWrite(JSGlobalObject *ctx, JSObject *o);
/// Int32Shape, DoubleShape or ContiguousShape, if the elements are not there already; shared elements become its own in any case. False: no memory, thrown.
bool JSObject_convertToIndexingType(JSGlobalObject *ctx, JSObject *o, uint8_t shape);
/// For the visitChildren of every object with a butterfly.
void JSObject_visitButterfly(JSObject *o, SlotVisitor *v);

/// Asked of others.
/// The scopes: IsArray, also through a proxy. -1: it threw.
int JSArray_isArraySlow(JSGlobalObject *ctx, JSValue v);
/// The frames: throws `RangeError: Out of memory`.
void throwOutOfMemoryError(JSGlobalObject *ctx);
/// The structures, StructureCache of a realm: thrown away, with structureCacheClearedWatchpointSet; its structures one after another, `*cursor` is 0 at first, NULL behind the last one.
void JSGlobalObject_clearStructureCache(VM *vm, JSGlobalObject *ctx);
Structure *JSGlobalObject_nextCachedStructure(JSGlobalObject *ctx, uint32_t *cursor);
/// Whoever has them (the scopes, the exceptions): from now on the lists that a match of a RegExp gives and cloned arguments are born as SlowPutArrayStorage. Before havingABadTimeWatchpointSet fires.
void JSGlobalObject_makeSpecialArrayStructuresSlowPut(VM *vm, JSGlobalObject *ctx);
/// The scopes.
void FunctionRareData_clearInternalFunctionAllocationProfile(VM *vm, FunctionRareData *r, const char *reason);
/// The forms without "Ordinary" ask the class first and are the objects's (JSObjectIndexedProperties.c); these are this part's: the elements that the object has itself. The last but one writes to an
/// object that is the receiver, after the prototypes were asked.
bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot), JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index);
PropertyRefusal JSObject_putByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value);
PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
#endif
