/// Objects with internal fields: wrappers of plain values, iterators, proxies. After runtime/JSInternalFieldObjectImpl.h and the files of the single classes (two-clause BSD); JSWrapperObject.h and the
/// objects of numbers, booleans, texts and symbols are LGPL and were not read: our own description. Numbers and first values of the fields: borders/layout.h.
#ifndef LOKMA_JS_INTERNAL_FIELD_OBJECT_H
#define LOKMA_JS_INTERNAL_FIELD_OBJECT_H
#include "JSObjectProperties.h"

/// From staticClassSize, so for every class of this kind and every heir of one.
static inline uint32_t JSInternalFieldObject_numberOfFields(const JSCell *cell) { return (uint32_t)((JSCell_structure(cell)->classInfo->staticClassSize - sizeof(JSObject)) / sizeof(JSValue)); }
static inline JSValue JSInternalFieldObject_get(const JSInternalFieldObject *o, uint32_t field) { return __atomic_load_n(&o->internalFields[field], __ATOMIC_RELAXED); }
static inline void JSInternalFieldObject_put(VM *vm, JSInternalFieldObject *o, uint32_t field, JSValue v) { WriteBarrier_setSlot(vm, &o->internalFields[field], &o->object.cell, v); }
/// The fields as given. Nothing is asked and nothing thrown. The object is not protected.
JSInternalFieldObject *JSInternalFieldObject_create(VM *vm, Structure *structure, uint32_t count, const JSValue *fields);

/// `value` is of the class's own kind already.
JSObject *JSWrapperObject_create(VM *vm, Structure *structure, JSValue value);
static inline JSValue JSWrapperObject_internalValue(const JSObject *o) { return JSInternalFieldObject_get((const JSInternalFieldObject *)(const void *)o, JSWrapperObject_WrappedValue); }
typedef enum IterationKind { IterationKind_Keys, IterationKind_Values, IterationKind_Entries } IterationKind;
JSObject *JSArrayIterator_create(VM *vm, Structure *structure, JSObject *iterated, IterationKind kind);
JSObject *JSStringIterator_create(VM *vm, Structure *structure, JSString *iterated);
/// `storage`: where the iterator begins, ValueEmpty until the first step.
JSObject *JSMapIterator_create(VM *vm, Structure *structure, JSObject *map, JSValue storage, IterationKind kind), *JSSetIterator_create(VM *vm, Structure *structure, JSObject *set, JSValue storage, IterationKind kind);
JSObject *JSRegExpStringIterator_create(VM *vm, Structure *structure, JSObject *regExp, JSString *string, bool global, bool fullUnicode);
JSObject *JSWrapForValidIterator_create(VM *vm, Structure *structure, JSObject *iterator, JSValue nextMethod);
JSObject *JSIteratorHelper_create(VM *vm, Structure *structure, JSObject *generator, JSValue underlyingIterator);
/// `mode`: IterationMode of profile.h.
JSAsyncFromSyncIterator *JSAsyncFromSyncIterator_create(VM *vm, Structure *structure, JSObject *syncIterator, JSValue nextMethod, uint16_t mode);
/// Which promise the next step settles, and whether a rejection closes the iterator.
void JSAsyncFromSyncIterator_setTarget(VM *vm, JSAsyncFromSyncIterator *o, JSCell *target, bool closeOnRejection);

/// One step over a list: false at the end, for good. `*index` is the place; the reading of the value is the caller's, since a getter may run. `length` is the one of now.
bool JSArrayIterator_step(VM *vm, JSObject *iterator, uint64_t length, uint64_t *index);
/// One step over a text: a whole code point. `*length` is 1 or 2 units, `*first` the first of them. False at the end, for good.
bool JSStringIterator_step(VM *vm, JSObject *iterator, uint32_t length, uint16_t (*unitAt)(JSString *s, uint32_t index), uint32_t *first, uint32_t *units);
#endif
