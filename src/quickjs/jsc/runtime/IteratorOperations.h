/// How a loop goes over a value without calling its iterator, after runtime/IteratorOperations.h and .cpp (two-clause BSD). For interpreter, Baseline and the operations.
#ifndef LOKMA_ITERATOR_OPERATIONS_H
#define LOKMA_ITERATOR_OPERATIONS_H
#include "layout.h"
#include "profile.h"
#include "watch.h"

/// What the realm knows of iteration: a member of JSContext, `iteration`. A function that is NULL is no function of a script, so its kind of value takes the ordinary way.
typedef struct RealmIteration {
    JSObject *mapProtoEntriesFunction, *setProtoValuesFunction, *stringProtoSymbolIteratorFunction, *iteratorProtoSymbolIteratorFunction, *functionProtoHasInstanceSymbolFunction;
    JSObject *asyncIteratorPrototypeSymbolAsyncIterator, *asyncGeneratorPrototypeNext, *asyncFromSyncIteratorPrototypeNextFunction;
    Structure *mapIteratorStructure, *setIteratorStructure;
    /// Of an empty map or set, for a loop that takes its first step at once: nobody sees it.
    JSObject *exhaustedMapIterator, *exhaustedSetIterator;
} RealmIteration;
RealmIteration *JSGlobalObject_iteration(JSGlobalObject *ctx);
/// Once, when the prototypes have their functions (JSGlobalObject_intrinsics) and before the first script. `functionPrototype` has Symbol.hasInstance.
void RealmIteration_initialize(VM *vm, JSGlobalObject *ctx, JSObject *functionPrototype);
void RealmIteration_visit(const RealmIteration *of, SlotVisitor *v);

/// `symbolIterator` is what iterable[Symbol.iterator] gave. An IterationMode.
uint16_t getIterationMode(JSGlobalObject *ctx, JSValue iterable, JSValue symbolIterator);
/// Throws if `symbolIterator` cannot be called.
bool validateIterable(JSGlobalObject *ctx, JSValue iterable, JSValue symbolIterator);
/// A place in a list, or -1.
static inline JSValue JSValue_fromIndex(int64_t index) { return index == (int32_t)index ? JSValue_fromInt32((int32_t)index) : JSValue_fromDouble((double)index); }
/// The place of the next element, from `*index` on, which moves on; false at the end, and from then on for good (-1).
bool JSArrayIterator_nextWithAdvance(const JSObject *array, int64_t *index);
/// The code point at `*index`, which moves on. ValueEmpty at the end and after an exception.
JSValue JSStringIterator_advance(JSGlobalObject *ctx, JSString *string, int32_t *index);
/// One step of an iterator over a list, a map or a set, by its own fields and without its `next`. True at its end; false with a value, and after an exception. `mode`: FastArrayValues to FastSetEntries.
bool driveFastSyncIterator(JSGlobalObject *ctx, JSObject *syncIterator, uint16_t mode, JSValue *value);
/// What `for await` goes over when the value has no Symbol.asyncIterator. `knownMode`: the IterationMode of the iterator, or 0. NULL after an exception.
JSAsyncFromSyncIterator *createAsyncFromSyncIterator(JSGlobalObject *ctx, JSObject *syncIterator, uint16_t knownMode), *createAsyncFromSyncIteratorForIterable(JSGlobalObject *ctx, JSValue iterable);
/// [a, b]; NULL after an exception.
JSObject *constructArrayPair(JSGlobalObject *ctx, JSValue a, JSValue b);

/// Places in the runtime and the realm that an instruction reads without a call.
extern const uint32_t LLInt_fastSentinelsOffset, LLInt_singleCharacterStringsOffset, LLInt_realmWatchpointsOffset, LLInt_realmIterationOffset;
#endif
