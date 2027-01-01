/// The functions of Array.prototype over the elements of the lists. `o` is what `this` became by ToObject. ValueException: it threw.
#ifndef LOKMA_ARRAY_PROTOTYPE_H
#define LOKMA_ARRAY_PROTOTYPE_H
#include "JSObjectElements.h"

typedef JSValue ArrayFunction(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv);
ArrayFunction ArrayPrototype_push, ArrayPrototype_pop, ArrayPrototype_shift, ArrayPrototype_unshift, ArrayPrototype_splice, ArrayPrototype_slice, ArrayPrototype_indexOf, ArrayPrototype_lastIndexOf, ArrayPrototype_includes,
    ArrayPrototype_fill, ArrayPrototype_reverse, ArrayPrototype_concat, ArrayPrototype_join, ArrayPrototype_sort;
/// `sort` looks at its comparator before it looks at `this`: whoever makes an object of `this` asks this first. False: a TypeError.
/// concat() where it asks no property of anybody. ValueEmpty: no such way fits, nothing was done.
JSValue ArrayPrototype_tryFastConcat(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv);
bool ArrayPrototype_checkComparator(JSGlobalObject *ctx, JSValue comparator);

/// For the other files of Array.prototype. ValueEmpty: neither the object nor a prototype has it. False: it threw.
JSValue ArrayPrototype_getProperty(JSGlobalObject *ctx, JSObject *o, uint64_t index);
bool ArrayPrototype_put(JSGlobalObject *ctx, JSObject *o, uint64_t index, JSValue v), ArrayPrototype_delete(JSGlobalObject *ctx, JSObject *o, uint64_t index), ArrayPrototype_toLength(JSGlobalObject *ctx, JSObject *o, uint64_t *length);
/// Int32, Double or Contiguous, if the places below `length` lie side by side and no hole among them asks a prototype; otherwise 0.
uint8_t ArrayPrototype_shapeOfPlainElements(const JSObject *o, uint64_t length);

/// CreatedObject: `*result` is what the species of `o` made. FastPath: a plain list of this realm. new_array_with_species asks too.
typedef enum SpeciesConstructResult { Species_FastPath, Species_Exception, Species_CreatedObject } SpeciesConstructResult;
SpeciesConstructResult speciesConstructArray(JSGlobalObject *ctx, JSObject *o, uint64_t length, JSObject **result);
/// toString and toLocaleString ask it too, before anything else. False: `o` is being asked already, the answer is the empty text and there is no end to call.
struct StringRecursionChecker { JSObject *object; StringRecursionChecker *previous, **first; };
bool StringRecursionChecker_begin(StringRecursionChecker *c, JSObject *o);
void StringRecursionChecker_end(StringRecursionChecker *c);
/// Asked of the frames (VMTraps.h).
void throwStackOverflowError(JSGlobalObject *ctx);
/// Asked of the texts: the name of a number, counted; one above MAX_ARRAY_INDEX is an ordinary name.
JSAtom VM_atomForIndex(VM *vm, uint64_t index);
#endif
