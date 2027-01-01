/// The watchpoints that fire the sets of the realm (RealmWatchpointSets of watch.h): each holds a statement about a built-in object, and the first program that breaks it ends the set. After
/// JSGlobalObject.cpp (three-clause BSD): init, tryInstallSpeciesWatchpoint, installSaneChainWatchpoints, ensureReferencedPropertyWatchpointSet.
#ifndef LOKMA_JS_GLOBAL_OBJECT_WATCH_H
#define LOKMA_JS_GLOBAL_OBJECT_WATCH_H
#include "JSObjectProperties.h"
#include "JSHostObject.h"

/// The built-in objects that the statements speak of. A field of JSContext; the realm fills it in and visits every one of them.
#define FOR_EACH_REALM_INTRINSIC(V) \
    V(objectPrototype) V(arrayPrototype) V(arrayConstructor) V(iteratorPrototype) V(arrayIteratorPrototype) V(mapPrototype) V(mapIteratorPrototype) V(setPrototype) V(setIteratorPrototype) \
    V(stringPrototype) V(stringIteratorPrototype) V(numberPrototype) V(booleanPrototype) V(symbolPrototype) V(bigIntPrototype) V(promisePrototype) V(promiseConstructor) \
    V(regExpPrototype) V(regExpConstructor)
enum { numberOfReadyStructures = 5 };
typedef struct RealmIntrinsics {
#define LOKMA_ONE(name) JSObject *name;
    FOR_EACH_REALM_INTRINSIC(LOKMA_ONE)
#undef LOKMA_ONE
    /// The accessors that Array[Symbol.species] and Promise[Symbol.species] are born with.
    GetterSetter *arraySpeciesGetterSetter, *promiseSpeciesGetterSetter;
    /// The two functions of Object.prototype that make "[object Object]" of a plain object.
    JSObject *objectProtoToStringFunction, *objectProtoValueOfFunction;
    /// The gate of the DFG: RealmForCode.c.
    JSObject *objectConstructor, *numberProtoToStringFunction, *functionProtoHasInstanceSymbolFunction;
    /// InternalFunction.h.
    RealmNullFunctions nullFunctions;
    /// JSReadyStructure of doors.h: structures that the library asks for by a name.
    Structure *ready[numberOfReadyStructures];
    /// JSGlobalObject_finishCreation() has run: before it no statement of the sets is true yet.
    bool isComplete;
} RealmIntrinsics;
RealmIntrinsics *JSGlobalObject_intrinsics(JSGlobalObject *ctx);
/// All cells of the struct.
void RealmIntrinsics_visit(const RealmIntrinsics *in, SlotVisitor *v);

/// What the realm owns for its sets: the watchpoints in blocks, and a set for each global name that compiled code relies on. A field of JSContext.
typedef struct RealmWatch { struct RealmWatchBlock *blocks; Arena arena; HashMap referencedPropertySets; Lock lock; } RealmWatch;
RealmWatch *JSGlobalObject_watch(JSGlobalObject *ctx);

/// The sets before anything else of the realm: all watched, but those of the species, which installWatchpoints() turns on.
void JSGlobalObject_initializeWatchpointSets(JSGlobalObject *ctx);
/// Once, when all intrinsics are there and no script has run. A statement that is not true then ends the process, as in JavaScriptCore; one about a species only invalidates its set.
void JSGlobalObject_installWatchpoints(VM *vm, JSGlobalObject *ctx);
/// The end of the birth: fills in RealmIntrinsics and calls the function above. JS_NewContext() calls it last; a realm that lacks a part of the library stays without watchpoints.
void JSGlobalObject_finishCreation(JSGlobalObject *ctx);
/// In the `destroy` of the realm. Touches no cell.
void JSGlobalObject_destroyWatchpoints(VM *vm, JSGlobalObject *ctx);

/// The set of a property of the global object, watched from the start. get: NULL if nobody asked for it yet, any thread. ensure: the thread of the runtime.
WatchpointSet *JSGlobalObject_getReferencedPropertyWatchpointSet(JSGlobalObject *ctx, JSAtom uid), *JSGlobalObject_ensureReferencedPropertyWatchpointSet(JSGlobalObject *ctx, JSAtom uid);
/// `type`: StringType, HeapBigIntType, SymbolType; NumberObjectType and BooleanObjectType for a number and a boolean, which have no cell.
JSObject *JSGlobalObject_prototypeForPrimitive(JSGlobalObject *ctx, uint8_t type);
#endif
