/// How an operation reaches the elements of a list, a text or a typed array. After JavaScriptCore's dfg/DFGArrayMode.h and .cpp and bytecode/ArrayProfile.h (two-clause BSD).
#include "dfg_abstract_value.h"
#include "osr.h"
#include <stdlib.h>

/// The numbers of the names that quickjs-ng is born with.
enum {
    NoAtom,
#define DEF(name, letters) Atom_##name,
#include "engine/quickjs-atom.h"
#undef DEF
};

typedef struct TypedArrayRow { uint8_t arrayType, jsType; ArrayModes mode; } TypedArrayRow;
static const TypedArrayRow typedArrays[] = {
    { Array_Int8Array, Int8ArrayType, Int8ArrayMode }, { Array_Int16Array, Int16ArrayType, Int16ArrayMode }, { Array_Int32Array, Int32ArrayType, Int32ArrayMode },
    { Array_Uint8Array, Uint8ArrayType, Uint8ArrayMode }, { Array_Uint8ClampedArray, Uint8ClampedArrayType, Uint8ClampedArrayMode }, { Array_Uint16Array, Uint16ArrayType, Uint16ArrayMode },
    { Array_Uint32Array, Uint32ArrayType, Uint32ArrayMode }, { Array_Float16Array, Float16ArrayType, Float16ArrayMode }, { Array_Float32Array, Float32ArrayType, Float32ArrayMode },
    { Array_Float64Array, Float64ArrayType, Float64ArrayMode }, { Array_BigInt64Array, BigInt64ArrayType, BigInt64ArrayMode }, { Array_BigUint64Array, BigUint64ArrayType, BigUint64ArrayMode },
};
enum { typedArrayCount = sizeof typedArrays / sizeof *typedArrays };

#define PLAIN_TYPED_ARRAYS \
    Array_Int8Array: \
    case Array_Int16Array: \
    case Array_Int32Array: \
    case Array_Uint8Array: \
    case Array_Uint8ClampedArray: \
    case Array_Uint16Array: \
    case Array_Uint32Array: \
    case Array_Float16Array: \
    case Array_Float32Array: \
    case Array_Float64Array: \
    case Array_BigInt64Array: \
    case Array_BigUint64Array
#define UNDECIDED_MODES \
    Array_SelectUsingPredictions: \
    case Array_SelectUsingArguments: \
    case Array_Unprofiled

static bool hasFlag(const ArrayProfile *p, uint32_t flag) { return p->arrayProfileFlags & flag; }
static bool usesOriginalArrayStructures(const ArrayProfile *p) { return !hasFlag(p, ArrayProfileFlag_UsesNonOriginalArrayStructures); }
static bool mayInterceptIndexedAccesses(const ArrayProfile *p) { return hasFlag(p, ArrayProfileFlag_MayInterceptIndexedAccesses); }
static ArrayModes modeOf(uint8_t indexingMode) { return asArrayModesIgnoringTypedArrays(indexingMode); }
/// Int32, fractions and contiguous: the shapes that exist copied on write too.
static bool canBeCopyOnWrite(uint8_t shape) { return shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape; }
/// All modes of a shape, list or not.
static ArrayModes modesOfShape(uint8_t shape) { return modeOf(shape) | modeOf(shape | IsArray) | (canBeCopyOnWrite(shape) ? modeOf(shape | IsArray | CopyOnWrite) : 0); }

bool DFGArrayMode_usesButterfly(DFGArrayMode m) { return m.type >= Array_Undecided && m.type <= Array_SlowPutArrayStorage; }
bool DFGArrayMode_lengthNeedsStorage(DFGArrayMode m) { return DFGArrayMode_usesButterfly(m); }
bool DFGArrayMode_isJSArrayWithOriginalStructure(DFGArrayMode m) { return m.arrayClass == Array_OriginalArray || m.arrayClass == Array_OriginalNonCopyOnWriteArray || m.arrayClass == Array_OriginalCopyOnWriteArray; }
bool DFGArrayMode_isJSArray(DFGArrayMode m) { return m.arrayClass == Array_IsArray || DFGArrayMode_isJSArrayWithOriginalStructure(m); }
bool DFGArrayMode_benefitsFromOriginalArray(DFGArrayMode m) { return m.type >= Array_Undecided && m.type <= Array_ArrayStorage; }
bool DFGArrayMode_isSpecific(DFGArrayMode m) { return m.type >= Array_String; }

bool DFGArrayMode_canCSEStorage(DFGArrayMode m)
{
    switch ((DFGArrayType)m.type) {
    case UNDECIDED_MODES:
    case Array_Undecided:
    case Array_ForceExit:
    case Array_Generic:
    case Array_DirectArguments:
    case Array_ScopedArguments:
        return false;
    case Array_String:
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous:
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
    case PLAIN_TYPED_ARRAYS:
    case Array_AnyTypedArray:
        return true;
    }
    abort();
}

/// The length of a typed array is a getter of its prototype. SelectUsingArguments, Undecided and AnyTypedArray say yes, as in JavaScriptCore.
bool DFGArrayMode_supportsSelfLength(DFGArrayMode m)
{
    switch ((DFGArrayType)m.type) {
    case Array_SelectUsingPredictions:
    case Array_Unprofiled:
    case Array_ForceExit:
    case Array_Generic:
    case PLAIN_TYPED_ARRAYS:
        return false;
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous:
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
        return DFGArrayMode_isJSArray(m);
    case Array_SelectUsingArguments:
    case Array_String:
    case Array_Undecided:
    case Array_DirectArguments:
    case Array_ScopedArguments:
    case Array_AnyTypedArray:
        return true;
    }
    abort();
}

bool DFG_permitsBoundsCheckLowering(DFGArrayType type)
{
    switch (type) {
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous:
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
    case PLAIN_TYPED_ARRAYS:
    case Array_AnyTypedArray:
        return true;
    case UNDECIDED_MODES:
    case Array_ForceExit:
    case Array_Generic:
    case Array_String:
    case Array_Undecided:
    case Array_DirectArguments:
    case Array_ScopedArguments:
        return false;
    }
    abort();
}

/// JavaScriptCore makes a mode out of its number alone here: InBoundsSaneChain and Read, whatever was asked for.
static DFGArrayMode modeFromTypeAlone(DFGArrayType type) { return (DFGArrayMode){ .word = type }; }

DFGArrayMode DFGArrayMode_modeForPut(DFGArrayMode m) { return m.type == Array_String || m.type == Array_DirectArguments || m.type == Array_ScopedArguments ? modeFromTypeAlone(Array_Generic) : m; }

static DFGArraySpeculation speculationFromProfile(const ArrayProfile *p, bool makeSafe) { return makeSafe ? Array_OutOfBounds : hasFlag(p, ArrayProfileFlag_MayStoreHole) ? Array_ToHole : Array_InBounds; }
DFGArrayMode DFGArrayMode_withSpeculationFromProfile(DFGArrayMode m, const ArrayProfile *p, bool makeSafe) { return DFGArrayMode_withSpeculation(m, speculationFromProfile(p, makeSafe)); }

DFGArrayMode DFGArrayMode_withProfile(DFGArrayMode m, const ArrayProfile *p, bool makeSafe)
{
    if (DFGArrayMode_isJSArray(m)) {
        m.arrayClass = Array_IsArray;
        if (usesOriginalArrayStructures(p) && DFGArrayMode_benefitsFromOriginalArray(m)) {
            bool copied = p->observedArrayModes & ALL_COPY_ON_WRITE_ARRAY_MODES, writable = p->observedArrayModes & ALL_WRITABLE_ARRAY_ARRAY_MODES;
            m.arrayClass = Array_OriginalArray;
            if (canBeCopyOnWrite(DFG_toIndexingShape(m.type)) && copied != writable)
                m.arrayClass = copied ? Array_OriginalCopyOnWriteArray : Array_OriginalNonCopyOnWriteArray;
        }
    }
    m.speculation = speculationFromProfile(p, makeSafe);
    m.mayBeLargeTypedArray = hasFlag(p, ArrayProfileFlag_MayBeLargeTypedArray);
    m.mayBeResizable = hasFlag(p, ArrayProfileFlag_MayBeResizableOrGrowableSharedTypedArray);
    return m;
}

static DFGArrayMode fromObservedArrayModes(const ArrayProfile *p, DFGArrayAction action, bool makeSafe)
{
    const DFGArrayClass nonArray = usesOriginalArrayStructures(p) ? Array_OriginalNonArray : Array_NonArray;
    const ArrayModes observed = p->observedArrayModes, none = modeOf(NoIndexingShape), undecided = modeOf(IsArray | UndecidedShape);

    if (!observed)
        return modeFromTypeAlone(Array_Unprofiled);
    if (observed == none) {
        if (action == Array_Write && !mayInterceptIndexedAccesses(p))
            return DFGArrayMode_make(Array_SelectUsingArguments, nonArray, Array_OutOfBounds, Array_Convert, action);
        return DFGArrayMode_withSpeculationFromProfile(DFGArrayMode_make(Array_SelectUsingPredictions, nonArray, Array_InBounds, Array_AsIs, action), p, makeSafe);
    }
    if (observed == undecided) {
        if (action == Array_Write)
            return DFGArrayMode_make(Array_SelectUsingArguments, Array_IsArray, Array_OutOfBounds, Array_Convert, action);
        return DFGArrayMode_withProfile(DFGArrayMode_make(Array_Undecided, Array_IsArray, Array_OutOfBounds, Array_AsIs, action), p, makeSafe);
    }
    if (observed == (none | undecided)) {
        if (action == Array_Write && !mayInterceptIndexedAccesses(p))
            return DFGArrayMode_make(Array_SelectUsingArguments, Array_PossiblyArray, Array_OutOfBounds, Array_Convert, action);
        return DFGArrayMode_withSpeculationFromProfile(DFGArrayMode_make(Array_SelectUsingPredictions, Array_NonArray, Array_InBounds, Array_AsIs, action), p, makeSafe);
    }

    static const uint8_t contiguousTypes[] = { Array_Int32, Array_Double, Array_Contiguous };
    for (int i = 0; i < 3; i++) {
        uint8_t shape = DFG_toIndexingShape(contiguousTypes[i]);
        if (observed & ~modesOfShape(shape))
            continue;
        DFGArrayClass arrayClass = !(observed & modeOf(shape)) ? Array_IsArray : observed == modeOf(shape) ? nonArray : Array_PossiblyArray;
        bool converts = action == Array_Write && (observed & modeOf(shape | IsArray | CopyOnWrite));
        return DFGArrayMode_withProfile(DFGArrayMode_make(contiguousTypes[i], arrayClass, Array_InBounds, converts ? Array_Convert : Array_AsIs, action), p, makeSafe);
    }

    const ArrayModes storage = modeOf(ArrayStorageShape), slowPut = modeOf(SlowPutArrayStorageShape), arrayStorage = modeOf(IsArray | ArrayStorageShape), arraySlowPut = modeOf(IsArray | SlowPutArrayStorageShape);
    DFGArrayType storageType = Array_SelectUsingPredictions;
    DFGArrayClass storageClass = Array_PossiblyArray;
    if (observed == storage || observed == arrayStorage || observed == (storage | arrayStorage))
        storageType = Array_ArrayStorage;
    else if (observed == slowPut || observed == (storage | slowPut) || observed == arraySlowPut || observed == (arrayStorage | arraySlowPut) || observed == (slowPut | arraySlowPut)
        || observed == (storage | arrayStorage | slowPut | arraySlowPut))
        storageType = Array_SlowPutArrayStorage;
    if (storageType != Array_SelectUsingPredictions) {
        if (!(observed & (arrayStorage | arraySlowPut)))
            storageClass = nonArray;
        else if (!(observed & (storage | slowPut)))
            storageClass = Array_IsArray;
        return DFGArrayMode_withProfile(DFGArrayMode_make(storageType, storageClass, Array_InBounds, Array_AsIs, action), p, makeSafe);
    }

    for (int i = 0; i < typedArrayCount; i++) {
        if (observed == typedArrays[i].mode)
            return DFGArrayMode_withProfile(DFGArrayMode_make(typedArrays[i].arrayType, nonArray, Array_InBounds, Array_AsIs, action), p, makeSafe);
    }
    if (observed & ALL_TYPED_ARRAY_MODES)
        return DFGArrayMode_withProfile(DFGArrayMode_make(Array_Generic, nonArray, Array_InBounds, Array_AsIs, action), p, makeSafe);
    if ((observed & none) && mayInterceptIndexedAccesses(p))
        return DFGArrayMode_withSpeculationFromProfile(modeFromTypeAlone(Array_SelectUsingPredictions), p, makeSafe);

    static const uint8_t strongestFirst[] = { Array_SlowPutArrayStorage, Array_ArrayStorage, Array_Contiguous, Array_Double, Array_Int32 };
    DFGArrayType type = Array_SelectUsingArguments;
    for (int i = 0; i < 5 && type == Array_SelectUsingArguments; i++) {
        if (observed & modesOfShape(DFG_toIndexingShape(strongestFirst[i])))
            type = strongestFirst[i];
    }
    bool array = observed & ALL_ARRAY_ARRAY_MODES, other = observed & ALL_NON_ARRAY_ARRAY_MODES;
    return DFGArrayMode_withProfile(DFGArrayMode_make(type, array == other ? Array_PossiblyArray : array ? Array_IsArray : nonArray, Array_InBounds, Array_Convert, action), p, makeSafe);
}

/// A frozen list cannot be made writable, so it becomes SlowPutArrayStorage, which its read-only elements need.
DFGArrayMode DFGArrayMode_fromObserved(const ArrayProfile *p, DFGArrayAction action, bool makeSafe)
{
    DFGArrayMode m = fromObservedArrayModes(p, action, makeSafe);
    if (m.conversion == Array_Convert && hasFlag(p, ArrayProfileFlag_MayBeFrozenCopyOnWrite))
        return DFGArrayMode_withProfile(DFGArrayMode_make(Array_SlowPutArrayStorage, m.arrayClass, Array_InBounds, Array_Convert, action), p, makeSafe);
    return m;
}

static JSGlobalObject *globalObjectFor(DFGGraph *g, CodeOrigin origin) { return DFGGraph_baselineCodeBlockFor(g, origin.inlineCallFrame)->globalObject; }

static bool canBecomeGetArrayLength(const DFGNode *node)
{
    return node->op == DFG_GetArrayLength || (node->op == DFG_GetById && CacheableIdentifier_uid(DFGNode_cacheableIdentifier(node)) == Atom_length);
}

static DFGArrayMode forgetAllBut(DFGArrayMode m, DFGArrayType type) { return DFGArrayMode_make(type, Array_NonArray, Array_InBounds, Array_AsIs, m.action); }

/// PutByValDirect defines a property that can be configured. An element of a typed array never can, so that is no plain store.
static DFGArrayMode typedArrayResult(DFGArrayMode m, DFGGraph *g, const DFGNode *node)
{
    if (node->op == DFG_PutByValDirect)
        return forgetAllBut(m, Array_Generic);
    if (DFGGraph_hasExitSite(g, node->origin.semantic, ExitKind_UnexpectedResizableArrayBufferView))
        m.mayBeResizable = true;
    return m;
}

DFGArrayMode DFGArrayMode_refine(DFGArrayMode m, DFGGraph *g, DFGNode *node, SpeculatedType base, SpeculatedType index, SpeculatedType value)
{
    const CodeOrigin origin = node->origin.semantic;
    if (!base || !index)
        return forgetAllBut(m, Array_ForceExit);

    if (!isInt32Speculation(index) && !m.mayBeLargeTypedArray) {
        if (!isInt32Speculation(index & ~SpecOther) || m.type == Array_Unprofiled || m.type == Array_Generic || m.type == Array_ForceExit || DFGGraph_hasExitSite(g, origin, ExitKind_BadType))
            return forgetAllBut(m, Array_Generic);
    }
    if ((!DFGArrayMode_isJSArray(m) && DFGGraph_hasExitSite(g, origin, ExitKind_ExoticObjectMode)) || DFGGraph_hasExitSite(g, origin, ExitKind_SparseIndex))
        return forgetAllBut(m, Array_Generic);
    if (DFGArrayMode_isInBounds(m) && DFGGraph_hasExitSite(g, origin, ExitKind_LoadFromHole))
        return DFGArrayMode_refine(DFGArrayMode_withSpeculation(m, Array_OutOfBounds), g, node, base, index, value);

    const bool isByVal = node->op == DFG_PutByVal || node->op == DFG_GetByVal;
    switch ((DFGArrayType)m.type) {
    case Array_SelectUsingArguments:
        if (!value)
            return DFGArrayMode_withType(m, Array_ForceExit);
        return DFGArrayMode_withTypeAndConversion(m, isInt32Speculation(value) ? Array_Int32 : isFullNumberSpeculation(value) ? Array_Double : Array_Contiguous, Array_Convert);

    case Array_Undecided: {
        if (canBecomeGetArrayLength(node) && DFGArrayMode_isJSArray(m))
            return m;
        if (node->op == DFG_GetByVal && DFGArrayMode_isJSArrayWithOriginalStructure(m) && !DFGGraph_hasExitSite(g, origin, ExitKind_OutOfBounds)) {
            JSGlobalObject *realm = globalObjectFor(g, origin);
            if (DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &JSGlobalObject_watchpoints(realm)->arrayPrototypeChainIsSaneWatchpointSet))
                return DFGArrayMode_withSpeculation(m, Array_InBoundsSaneChain);
        }
        return forgetAllBut(m, Array_Generic);
    }

    case Array_Int32:
        if (!value || isInt32Speculation(value))
            return m;
        return DFGArrayMode_withTypeAndConversion(m, isFullNumberSpeculation(value) ? Array_Double : Array_Contiguous, Array_Convert);
    case Array_Double:
        if (!value || isFullNumberSpeculation(value))
            return m;
        return DFGArrayMode_withTypeAndConversion(m, Array_Contiguous, Array_Convert);

    case PLAIN_TYPED_ARRAYS:
        if (isByVal && (DFGGraph_hasExitSite(g, origin, ExitKind_OutOfBounds) || !DFGArrayMode_isInBounds(m)))
            return typedArrayResult(DFGArrayMode_withSpeculation(m, Array_OutOfBounds), g, node);
        return typedArrayResult(DFGArrayMode_withSpeculation(m, Array_InBounds), g, node);

    case Array_Unprofiled:
    case Array_SelectUsingPredictions: {
        base &= ~SpecOther;
        if (isStringSpeculation(base))
            return DFGArrayMode_withType(m, Array_String);
        bool leavesTheBounds = !DFGArrayMode_isInBounds(m) || DFGGraph_hasExitSite(g, origin, ExitKind_OutOfBounds);
        if (isDirectArgumentsSpeculation(base) || isScopedArgumentsSpeculation(base)) {
            DFGArrayType type = isDirectArgumentsSpeculation(base) ? Array_DirectArguments : Array_ScopedArguments;
            if (!leavesTheBounds)
                return DFGArrayMode_withType(m, type);
            if (type == Array_DirectArguments)
                return DFGArrayMode_make(type, Array_NonArray, Array_OutOfBounds, Array_AsIs, m.action);
            return forgetAllBut(m, Array_Generic);
        }
        uint8_t typedArray = typedArrayTypeFromSpeculation(base);
        if (typedArray != CellType) {
            m = DFGArrayMode_withSpeculation(m, isByVal && leavesTheBounds ? Array_OutOfBounds : Array_InBounds);
            return typedArrayResult(DFGArrayMode_withType(m, DFG_toArrayType(typedArray)), g, node);
        }
        return forgetAllBut(m, m.type == Array_Unprofiled ? Array_ForceExit : Array_Generic);
    }

    case Array_ForceExit:
    case Array_Generic:
    case Array_String:
    case Array_Contiguous:
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
    case Array_DirectArguments:
    case Array_ScopedArguments:
    case Array_AnyTypedArray:
        return m;
    }
    abort();
}

uint32_t DFGArrayMode_originalArrayStructures(DFGArrayMode m, DFGGraph *g, CodeOrigin origin, Structure *structures[2])
{
    JSGlobalObject *realm = globalObjectFor(g, origin);
    uint8_t shape = DFG_toIndexingShape(m.type);
    uint32_t count = 0;
    bool copied = false, writable = false;
    switch ((DFGArrayClass)m.arrayClass) {
    case Array_OriginalArray:
        copied = m.conversion == Array_AsIs && m.action == Array_Read;
        writable = true;
        break;
    case Array_OriginalCopyOnWriteArray:
        copied = m.conversion == Array_AsIs && m.action == Array_Read;
        writable = !copied;
        break;
    case Array_OriginalNonCopyOnWriteArray:
        writable = true;
        break;
    case Array_OriginalNonArray: {
        uint8_t type = DFG_toTypedArrayType(m.type);
        if (type == CellType)
            return 0;
        structures[0] = JSGlobalObject_typedArrayStructureConcurrently(realm, type, false);
        return structures[0] != NULL;
    }
    case Array_NonArray:
    case Array_IsArray:
    case Array_PossiblyArray:
        return 0;
    }
    if (copied && canBeCopyOnWrite(shape))
        structures[count++] = JSGlobalObject_originalArrayStructureForIndexingType(realm, IsArray | shape | CopyOnWrite);
    if (writable) {
        if (!DFGArrayMode_benefitsFromOriginalArray(m))
            abort();
        structures[count++] = JSGlobalObject_originalArrayStructureForIndexingType(realm, IsArray | shape);
    }
    return count;
}

ArrayModes DFGArrayMode_arrayModesWithIndexingShapes(DFGArrayMode m, uint8_t shape)
{
    ArrayModes copied = canBeCopyOnWrite(shape) ? modeOf(shape | IsArray | CopyOnWrite) : 0;
    switch ((DFGArrayClass)m.arrayClass) {
    case Array_NonArray:
    case Array_OriginalNonArray:
        return modeOf(shape);
    case Array_OriginalCopyOnWriteArray:
    case Array_OriginalArray:
    case Array_IsArray:
        return modeOf(shape | IsArray) | copied;
    case Array_OriginalNonCopyOnWriteArray:
        return modeOf(shape | IsArray);
    case Array_PossiblyArray:
        return modeOf(shape) | modeOf(shape | IsArray) | copied;
    }
    abort();
}

ArrayModes DFGArrayMode_arrayModesThatPassFiltering(DFGArrayMode m)
{
    switch ((DFGArrayType)m.type) {
    case Array_Generic:
        return ALL_ARRAY_MODES;
    case Array_Undecided:
    case Array_ArrayStorage:
        return DFGArrayMode_arrayModesWithIndexingShapes(m, DFG_toIndexingShape(m.type));
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous: {
        ArrayModes result = DFGArrayMode_arrayModesWithIndexingShapes(m, DFG_toIndexingShape(m.type));
        return m.action == Array_Write ? result & ~ALL_COPY_ON_WRITE_ARRAY_MODES : result;
    }
    case Array_SlowPutArrayStorage:
        return DFGArrayMode_arrayModesWithIndexingShapes(m, SlowPutArrayStorageShape) | DFGArrayMode_arrayModesWithIndexingShapes(m, ArrayStorageShape);
    case Array_DirectArguments:
    case Array_ScopedArguments:
        return DFGArrayMode_arrayModesWithIndexingShapes(m, ArrayStorageShape) | DFGArrayMode_arrayModesWithIndexingShapes(m, SlowPutArrayStorageShape)
            | DFGArrayMode_arrayModesWithIndexingShapes(m, NoIndexingShape);
    case PLAIN_TYPED_ARRAYS:
        for (int i = 0; i < typedArrayCount; i++) {
            if (typedArrays[i].arrayType == m.type)
                return typedArrays[i].mode;
        }
        abort();
    case Array_AnyTypedArray:
        return ALL_TYPED_ARRAY_MODES;
    case UNDECIDED_MODES:
    case Array_ForceExit:
    case Array_String:
        return modeOf(NoIndexingShape);
    }
    abort();
}

bool DFGArrayMode_structureWouldPassArrayModeFiltering(DFGArrayMode m, const Structure *s)
{
    uint8_t type = (uint8_t)(s->typeInfoBlob >> 8);
    if (DFGArrayMode_isSomeTypedArrayView(m) && !m.mayBeResizable && isResizableOrGrowableSharedTypedArrayIncludingDataView(s->classInfo))
        return false;
    if (m.type == Array_DirectArguments)
        return type == DirectArgumentsType;
    if (m.type == Array_ScopedArguments)
        return type == ScopedArgumentsType;
    return arrayModesAlreadyChecked(arrayModesFromStructure(s), DFGArrayMode_arrayModesThatPassFiltering(m));
}

static uint8_t indexingTypeOf(const Structure *s) { return (uint8_t)s->typeInfoBlob; }

/// The check by the class of a list: CheckArray for the first four, CheckStructure for the originals.
static bool alreadyCheckedShape(DFGArrayMode m, DFGGraph *g, const DFGNode *node, const DFGAbstractValue *v, uint8_t shape)
{
    const DFGStructureAbstractValue *set = &v->structure;
    uint8_t mask = IsArray | IndexingShapeMask | (m.action == Array_Write ? CopyOnWrite : 0), expected = shape;
    ArrayModes modes = modeOf(shape);
    switch ((DFGArrayClass)m.arrayClass) {
    case Array_IsArray:
        expected |= IsArray;
        modes = modeOf(shape | IsArray);
        break;
    case Array_OriginalNonArray:
    case Array_NonArray:
        break;
    case Array_PossiblyArray:
        mask &= (uint8_t)~IsArray;
        modes |= modeOf(shape | IsArray);
        break;
    case Array_OriginalArray:
    case Array_OriginalNonCopyOnWriteArray:
    case Array_OriginalCopyOnWriteArray: {
        if (!DFGStructureAbstractValue_isFinite(set) || !DFGStructureAbstractValue_size(set))
            return false;
        Structure *originals[2];
        StructureSet all = { DFGArrayMode_originalArrayStructures(m, g, node->origin.semantic, originals), 2, originals };
        return DFGStructureAbstractValue_isSubsetOfSet(set, &all);
    }
    }
    if (arrayModesAlreadyChecked(v->arrayModes, modes))
        return true;
    if (!DFGStructureAbstractValue_isFinite(set))
        return false;
    for (uint32_t i = DFGStructureAbstractValue_size(set); i--;) {
        if ((indexingTypeOf(DFGStructureAbstractValue_at(set, i)) & IndexingModeMask & mask) != expected)
            return false;
    }
    return true;
}

static bool alreadyCheckedSlowPut(DFGArrayMode m, const DFGAbstractValue *v)
{
    const DFGStructureAbstractValue *set = &v->structure;
    const ArrayModes other = modeOf(ArrayStorageShape) | modeOf(SlowPutArrayStorageShape), array = modeOf(IsArray | ArrayStorageShape) | modeOf(IsArray | SlowPutArrayStorageShape);
    bool takesArray = m.arrayClass == Array_IsArray || m.arrayClass == Array_PossiblyArray, takesOther = m.arrayClass != Array_IsArray;
    if (DFGArrayMode_isJSArrayWithOriginalStructure(m))
        abort();
    if (arrayModesAlreadyChecked(v->arrayModes, (takesArray ? array : 0) | (takesOther ? other : 0)))
        return true;
    if (DFGStructureAbstractValue_isInfinite(set))
        return false;
    for (uint32_t i = DFGStructureAbstractValue_size(set); i--;) {
        uint8_t type = indexingTypeOf(DFGStructureAbstractValue_at(set, i));
        if ((type & IndexingShapeMask) < ArrayStorageShape || !(type & IsArray ? takesArray : takesOther))
            return false;
    }
    return true;
}

static bool isNeverResizable(const DFGAbstractValue *v)
{
    if (!DFGStructureAbstractValue_isFinite(&v->structure) || DFGStructureAbstractValue_isClear(&v->structure))
        return false;
    for (uint32_t i = DFGStructureAbstractValue_size(&v->structure); i--;) {
        if (isResizableOrGrowableSharedTypedArrayIncludingDataView(DFGStructureAbstractValue_at(&v->structure, i)->classInfo))
            return false;
    }
    return true;
}

bool DFGArrayMode_alreadyChecked(DFGArrayMode m, DFGGraph *g, const DFGNode *node, const DFGAbstractValue *v)
{
    switch ((DFGArrayType)m.type) {
    case Array_Generic:
        return true;
    case Array_ForceExit:
        return false;
    case Array_String:
        return speculationChecked(v->type, SpecString);
    case Array_Undecided:
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous:
    case Array_ArrayStorage:
        return alreadyCheckedShape(m, g, node, v, DFG_toIndexingShape(m.type));
    case Array_SlowPutArrayStorage:
        return alreadyCheckedSlowPut(m, v);
    case Array_DirectArguments:
        return speculationChecked(v->type, SpecDirectArguments);
    case Array_ScopedArguments:
        return speculationChecked(v->type, SpecScopedArguments);
    case PLAIN_TYPED_ARRAYS:
        return speculationChecked(v->type, speculationFromTypedArrayType(DFG_toTypedArrayType(m.type))) && (m.mayBeResizable || isNeverResizable(v));
    case Array_AnyTypedArray:
        return speculationChecked(v->type, SpecTypedArrayView) && (m.mayBeResizable || isNeverResizable(v));
    case UNDECIDED_MODES:
        break;
    }
    abort();
}

uint8_t DFG_toIndexingShape(DFGArrayType type)
{
    return type >= Array_Undecided && type <= Array_SlowPutArrayStorage ? (uint8_t)(UndecidedShape + 2 * (type - Array_Undecided)) : NoIndexingShape;
}
uint8_t DFG_toTypedArrayType(DFGArrayType type)
{
    if (type == Array_AnyTypedArray)
        abort();
    for (int i = 0; i < typedArrayCount; i++) {
        if (typedArrays[i].arrayType == type)
            return typedArrays[i].jsType;
    }
    return CellType;
}
DFGArrayType DFG_toArrayType(uint8_t typedArrayType)
{
    for (int i = 0; i < typedArrayCount; i++) {
        if (typedArrays[i].jsType == typedArrayType)
            return typedArrays[i].arrayType;
    }
    return Array_Generic;
}
DFGArrayType DFG_refineTypedArrayType(DFGArrayType oldType, uint8_t newType)
{
    DFGArrayType type = DFG_toArrayType(newType);
    if (oldType == Array_Generic || type == Array_Generic)
        return Array_Generic;
    return oldType == type ? type : Array_AnyTypedArray;
}
