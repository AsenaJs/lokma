/// Border of block 3: how an operation reaches the elements of a list, a text or a typed array. JavaScriptCore: dfg/DFGArrayMode.h and .cpp (two-clause BSD).
#ifndef DFG_ARRAY_MODE_H
#define DFG_ARRAY_MODE_H
#include "speculation.h"

/// `Select...` and `Unprofiled` never reach a generator: refine() turns them into one of the others while Fixup runs. ForceExit leaves, Generic calls C.
typedef enum DFGArrayType {
    Array_SelectUsingPredictions, Array_SelectUsingArguments, Array_Unprofiled, Array_ForceExit, Array_Generic, Array_String,
    Array_Undecided, Array_Int32, Array_Double, Array_Contiguous, Array_ArrayStorage, Array_SlowPutArrayStorage,
    Array_DirectArguments, Array_ScopedArguments,
    Array_Int8Array, Array_Int16Array, Array_Int32Array, Array_Uint8Array, Array_Uint8ClampedArray, Array_Uint16Array, Array_Uint32Array,
    Array_Float16Array, Array_Float32Array, Array_Float64Array, Array_BigInt64Array, Array_BigUint64Array, Array_AnyTypedArray
} DFGArrayType;
typedef enum DFGArrayClass {
    Array_NonArray, Array_OriginalNonArray, Array_IsArray, Array_OriginalArray, Array_OriginalNonCopyOnWriteArray, Array_OriginalCopyOnWriteArray, Array_PossiblyArray
} DFGArrayClass;
/// SaneChain: nobody has put a number among the names of Array.prototype and Object.prototype (arrayPrototypeChainIsSaneWatchpointSet), so a hole is undefined.
typedef enum DFGArraySpeculation { Array_InBoundsSaneChain, Array_InBounds, Array_ToHole, Array_OutOfBoundsSaneChain, Array_OutOfBounds } DFGArraySpeculation;
typedef enum DFGArrayConversion { Array_AsIs, Array_Convert } DFGArrayConversion;
typedef enum DFGArrayAction { Array_Read, Array_Write } DFGArrayAction;
typedef union DFGArrayMode {
    struct { uint8_t type, arrayClass, speculation, conversion : 4, action : 1, mayBeLargeTypedArray : 1, mayBeResizable : 1; };
    uint32_t word;
} DFGArrayMode;
_Static_assert(sizeof(DFGArrayMode) == 4, "goes into one opInfo");

struct DFGGraph;
struct DFGNode;
struct DFGAbstractValue;
/// The modes of a profile, as sets (ArrayProfile.h).
static inline bool mergeArrayModes(ArrayModes *left, ArrayModes right)
{
    ArrayModes was = *left;
    return (*left = was | right) != was;
}
/// Whether `proven` is a subset of `expected`.
static inline bool arrayModesAlreadyChecked(ArrayModes proven, ArrayModes expected) { return (expected | proven) == expected; }

static inline DFGArrayMode DFGArrayMode_make(DFGArrayType type, DFGArrayClass arrayClass, DFGArraySpeculation speculation, DFGArrayConversion conversion, DFGArrayAction action)
{
    return (DFGArrayMode){ { .type = type, .arrayClass = arrayClass, .speculation = speculation, .conversion = conversion, .action = action } };
}
static inline DFGArrayMode DFGArrayMode_withType(DFGArrayMode m, DFGArrayType type) { m.type = type; return m; }
static inline DFGArrayMode DFGArrayMode_withAction(DFGArrayMode m, DFGArrayAction action) { m.action = action; return m; }
static inline DFGArrayMode DFGArrayMode_withSpeculation(DFGArrayMode m, DFGArraySpeculation speculation) { m.speculation = speculation; return m; }
static inline DFGArrayMode DFGArrayMode_withConversion(DFGArrayMode m, DFGArrayConversion conversion) { m.conversion = conversion; return m; }
static inline DFGArrayMode DFGArrayMode_withTypeAndConversion(DFGArrayMode m, DFGArrayType type, DFGArrayConversion conversion) { m.type = type; m.conversion = conversion; return m; }
static inline DFGArrayMode DFGArrayMode_withArrayClass(DFGArrayMode m, DFGArrayClass arrayClass) { m.arrayClass = arrayClass; return m; }
/// As in JavaScriptCore without the action: a mode for reading equals one for writing.
static inline bool DFGArrayMode_equals(DFGArrayMode a, DFGArrayMode b) { return a.type == b.type && a.arrayClass == b.arrayClass && a.speculation == b.speculation && a.conversion == b.conversion && a.mayBeLargeTypedArray == b.mayBeLargeTypedArray && a.mayBeResizable == b.mayBeResizable; }

/// From a copy of the profile, taken under the lock of the code block that has recorded. `makeSafe`: a failure was seen, so out of bounds is taken for granted.
DFGArrayMode DFGArrayMode_fromObserved(const ArrayProfile *profile, DFGArrayAction action, bool makeSafe);
DFGArrayMode DFGArrayMode_withSpeculationFromProfile(DFGArrayMode mode, const ArrayProfile *profile, bool makeSafe), DFGArrayMode_withProfile(DFGArrayMode mode, const ArrayProfile *profile, bool makeSafe);
/// The table of rules of ArrayMode::refine: kinds of base, index and value, and exits at this place, make one mode out of an undecided one. SpecNone as value: there is none, or nothing is known of it.
DFGArrayMode DFGArrayMode_refine(DFGArrayMode mode, struct DFGGraph *g, struct DFGNode *node, SpeculatedType base, SpeculatedType index, SpeculatedType value);
/// The structures of the realm for lists of this mode: how many, in `structures`. 0: the mode asks for none.
uint32_t DFGArrayMode_originalArrayStructures(DFGArrayMode mode, struct DFGGraph *g, CodeOrigin origin, Structure *structures[2]);
/// The modes that pass a check for this one.
ArrayModes DFGArrayMode_arrayModesThatPassFiltering(DFGArrayMode mode), DFGArrayMode_arrayModesWithIndexingShapes(DFGArrayMode mode, uint8_t shape);
bool DFGArrayMode_structureWouldPassArrayModeFiltering(DFGArrayMode mode, const Structure *structure);
bool DFGArrayMode_alreadyChecked(DFGArrayMode mode, struct DFGGraph *g, const struct DFGNode *node, const struct DFGAbstractValue *value);
/// What a store has to do: a text and `arguments` take none, so they are Generic.
DFGArrayMode DFGArrayMode_modeForPut(DFGArrayMode mode);

bool DFGArrayMode_usesButterfly(DFGArrayMode mode), DFGArrayMode_isJSArray(DFGArrayMode mode), DFGArrayMode_isJSArrayWithOriginalStructure(DFGArrayMode mode), DFGArrayMode_canCSEStorage(DFGArrayMode mode),
    DFGArrayMode_lengthNeedsStorage(DFGArrayMode mode), DFGArrayMode_isSpecific(DFGArrayMode mode), DFGArrayMode_supportsSelfLength(DFGArrayMode mode), DFGArrayMode_benefitsFromOriginalArray(DFGArrayMode mode);
bool DFG_permitsBoundsCheckLowering(DFGArrayType type);
static inline bool DFGArrayMode_isSomeTypedArrayView(DFGArrayMode m) { return m.type >= Array_Int8Array; }
static inline bool DFGArrayMode_isInBounds(DFGArrayMode m) { return m.speculation == Array_InBounds || m.speculation == Array_InBoundsSaneChain; }
static inline bool DFGArrayMode_permitsBoundsCheckLowering(DFGArrayMode m) { return DFG_permitsBoundsCheckLowering(m.type) && DFGArrayMode_isInBounds(m); }
static inline bool DFGArrayMode_mayStoreToHole(DFGArrayMode m) { return !DFGArrayMode_isInBounds(m); }
static inline bool DFGArrayMode_isInBoundsSaneChain(DFGArrayMode m) { return m.speculation == Array_InBoundsSaneChain; }
static inline bool DFGArrayMode_isOutOfBoundsSaneChain(DFGArrayMode m) { return m.speculation == Array_OutOfBoundsSaneChain; }
static inline bool DFGArrayMode_isSaneChain(DFGArrayMode m) { return DFGArrayMode_isInBoundsSaneChain(m) || DFGArrayMode_isOutOfBoundsSaneChain(m); }
static inline bool DFGArrayMode_isOutOfBounds(DFGArrayMode m) { return m.speculation == Array_OutOfBounds || m.speculation == Array_OutOfBoundsSaneChain; }
static inline bool DFGArrayMode_isEffectfulOutOfBounds(DFGArrayMode m) { return m.speculation == Array_OutOfBounds; }
static inline bool DFGArrayMode_isSlowPut(DFGArrayMode m) { return m.type == Array_SlowPutArrayStorage; }
static inline bool DFGArrayMode_doesConversion(DFGArrayMode m) { return m.conversion != Array_AsIs; }
static inline bool DFGArrayMode_getIndexedPropertyStorageMayTriggerGC(DFGArrayMode m) { return m.type == Array_String; }
/// Only ArrayStorage can have a length that is read-only.
static inline bool DFG_arrayModeImpliesWritableLength(DFGArrayType type) { return type == Array_Int32 || type == Array_Double || type == Array_Contiguous; }

/// Between the four ways to name a kind of list: the shape of IndexingType.h, the JSType of a typed array (CellType is none), the ArrayType. AnyTypedArray has no JSType: asking stops the process.
uint8_t DFG_toIndexingShape(DFGArrayType type), DFG_toTypedArrayType(DFGArrayType type);
DFGArrayType DFG_toArrayType(uint8_t typedArrayType), DFG_refineTypedArrayType(DFGArrayType oldType, uint8_t newType);

/// By the part that writes views (4.G18.1): the structure of the realm for a kind of view, NULL if nobody has made it yet; whether a class is one of the views over a buffer that can grow or shrink.
Structure *JSGlobalObject_typedArrayStructureConcurrently(JSGlobalObject *ctx, uint8_t typedArrayType, bool isResizableOrGrowableShared);
bool isResizableOrGrowableSharedTypedArrayIncludingDataView(const ClassInfo *classInfo);
#endif
