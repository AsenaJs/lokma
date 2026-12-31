/// The set of kinds that a value may have. After JavaScriptCore's bytecode/SpeculatedType.h and .cpp (three-clause BSD); the last two functions after runtime/IndexingType.cpp (two-clause BSD).
#include "speculation.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct SpeculationPrinter { char *to; size_t size, length; } SpeculationPrinter;
static void SpeculatedType_print(SpeculationPrinter *out, const char *name)
{
    int written = snprintf(out->to + out->length, out->size - out->length, "%s%s", out->length ? "|" : "", name);
    out->length += (size_t)written < out->size - out->length ? (size_t)written : out->size - out->length - 1;
}
typedef struct SpeculationName { SpeculatedType bit; const char *name; } SpeculationName;
/// Prints the names of those that are in the set, and says whether all are.
static bool SpeculatedType_printNames(SpeculationPrinter *out, SpeculatedType value, const SpeculationName *names, size_t count)
{
    bool all = true;
    for (size_t i = 0; i < count; i++) {
        if (value & names[i].bit)
            SpeculatedType_print(out, names[i].name);
        else
            all = false;
    }
    return all;
}
#define PRINT_NAMES(out, value, names) SpeculatedType_printNames((out), (value), (names), sizeof(names) / sizeof *(names))

static const SpeculationName SpeculatedType_objectNames[] = {
    { SpecCellOther, "OtherCell" }, { SpecObjectOther, "OtherObj" }, { SpecFinalObject, "Final" }, { SpecArray, "Array" }, { SpecInt8Array, "Int8Array" }, { SpecInt16Array, "Int16Array" },
    { SpecInt32Array, "Int32Array" }, { SpecUint8Array, "Uint8Array" }, { SpecUint8ClampedArray, "Uint8ClampedArray" }, { SpecUint16Array, "Uint16Array" }, { SpecUint32Array, "Uint32Array" },
    { SpecFloat16Array, "Float16array" }, { SpecFloat32Array, "Float32array" }, { SpecFloat64Array, "Float64Array" }, { SpecBigInt64Array, "BigInt64Array" }, { SpecBigUint64Array, "BigUint64Array" },
    { SpecFunction, "Function" }, { SpecDirectArguments, "DirectArguments" }, { SpecScopedArguments, "ScopedArguments" }, { SpecStringObject, "StringObject" }, { SpecRegExpObject, "RegExpObject" },
    { SpecDateObject, "DateObject" }, { SpecPromiseObject, "PromiseObject" }, { SpecMapObject, "MapObject" }, { SpecSetObject, "SetObject" }, { SpecWeakMapObject, "WeakMapObject" },
    { SpecWeakSetObject, "WeakSetObject" }, { SpecProxyObject, "ProxyObject" }, { SpecGlobalProxy, "GlobalProxy" }, { SpecDerivedArray, "DerivedArray" }, { SpecDataViewObject, "DataView" },
};
static const SpeculationName SpeculatedType_symbolNames[] = { { SpecSymbol, "Symbol" }, { SpecHeapBigInt, "HeapBigInt" } };
static const SpeculationName SpeculatedType_int32Names[] = { { SpecBoolInt32, "BoolInt32" }, { SpecNonBoolInt32, "NonBoolInt32" } };
static const SpeculationName SpeculatedType_doubleNames[] = { { SpecAnyIntAsDouble, "AnyIntAsDouble" }, { SpecNonIntAsDouble, "NonIntAsDouble" }, { SpecDoublePureNaN, "DoublePureNaN" } };
static const SpeculationName SpeculatedType_miscNames[] = { { SpecBoolean, "Bool" }, { SpecOther, "Other" }, { SpecEmpty, "Empty" } };

static bool SpeculatedType_printStrings(SpeculationPrinter *out, SpeculatedType value)
{
    static const SpeculationName varNames[] = { { SpecStringResolvedVar, "StringResolvedVar" }, { SpecStringUnresolvedVar, "StringUnresolvedVar" } };
    if ((value & SpecString) == SpecString) {
        SpeculatedType_print(out, "String");
        return true;
    }
    if ((value & SpecStringResolved) == SpecStringResolved) {
        SpeculatedType_print(out, "StringResolved");
        return true;
    }
    bool isTop = value & SpecStringIdent;
    if (isTop)
        SpeculatedType_print(out, "StringIdent");
    if ((value & SpecStringVar) == SpecStringVar) {
        SpeculatedType_print(out, "StringVar");
        return isTop;
    }
    PRINT_NAMES(out, value, varNames);
    return false;
}

void dumpSpeculation(SpeculatedType value, char *to, size_t size)
{
    if (!size)
        return;
    SpeculationPrinter out = { to, size, 0 };
    to[0] = 0;
    if (value == SpecNone) {
        SpeculatedType_print(&out, "None");
        return;
    }
    bool isTop = true;
    if ((value & SpecCell) == SpecCell)
        SpeculatedType_print(&out, "Cell");
    else {
        if ((value & SpecObject) == SpecObject)
            SpeculatedType_print(&out, "Object");
        else
            isTop &= PRINT_NAMES(&out, value, SpeculatedType_objectNames);
        isTop &= SpeculatedType_printStrings(&out, value);
        isTop &= PRINT_NAMES(&out, value, SpeculatedType_symbolNames);
    }
    if (value == SpecInt32Only)
        SpeculatedType_print(&out, "Int32");
    else
        isTop &= PRINT_NAMES(&out, value, SpeculatedType_int32Names);
    if ((value & SpecBytecodeDouble) == SpecBytecodeDouble)
        SpeculatedType_print(&out, "BytecodeDouble");
    else
        isTop &= PRINT_NAMES(&out, value, SpeculatedType_doubleNames);
    if (value & SpecDoubleImpureNaN)
        SpeculatedType_print(&out, "DoubleImpureNaN");
    isTop &= PRINT_NAMES(&out, value, SpeculatedType_miscNames);
    if ((value & SpecInt52Any) == SpecInt52Any)
        SpeculatedType_print(&out, "Int52Any");
    else if (value & SpecInt32AsInt52)
        SpeculatedType_print(&out, "Int32AsInt52");
    else if (value & SpecNonInt32AsInt52)
        SpeculatedType_print(&out, "NonInt32AsInt52");
    else
        isTop = false;

    const char *whole = value == SpecBytecodeTop ? "BytecodeTop" : value == SpecHeapTop ? "HeapTop" : value == SpecFullTop ? "FullTop" : isTop ? "Top" : NULL;
    if (whole)
        snprintf(to, size, "%s", whole);
}

const char *speculationToAbbreviatedString(SpeculatedType value)
{
    static const struct { SpeculatedType category; const char *name; } names[] = {
        { SpecFinalObject, "<Final>" }, { SpecArray, "<Array>" }, { SpecStringIdent, "<StringIdent>" }, { SpecString, "<String>" }, { SpecFunction, "<Function>" }, { SpecInt8Array, "<Int8array>" },
        { SpecInt16Array, "<Int16array>" }, { SpecInt32Array, "<Int32array>" }, { SpecUint8Array, "<Uint8array>" }, { SpecUint16Array, "<Uint16array>" }, { SpecUint32Array, "<Uint32array>" },
        { SpecFloat16Array, "<Float16array>" }, { SpecFloat32Array, "<Float32array>" }, { SpecFloat64Array, "<Float64array>" }, { SpecBigInt64Array, "<BigInt64array>" },
        { SpecBigUint64Array, "<BigUint64array>" }, { SpecDirectArguments, "<DirectArguments>" }, { SpecScopedArguments, "<ScopedArguments>" }, { SpecStringObject, "<StringObject>" },
        { SpecRegExpObject, "<RegExpObject>" }, { SpecString | SpecStringObject, "<StringOrStringObject>" }, { SpecObject, "<Object>" }, { SpecCell, "<Cell>" }, { SpecBoolInt32, "<BoolInt32>" },
        { SpecInt32Only, "<Int32>" }, { SpecAnyIntAsDouble, "<AnyIntAsDouble>" }, { SpecNonInt32AsInt52, "<NonInt32AsInt52>" }, { SpecInt32AsInt52, "<Int32AsInt52>" }, { SpecInt52Any, "<Int52Any>" },
        { SpecFullDouble, "<Double>" }, { SpecFullNumber, "<Number>" }, { SpecBoolean, "<Boolean>" }, { SpecOther, "<Other>" }, { SpecMisc, "<Misc>" },
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (isSubtypeSpeculation(value, names[i].category))
            return names[i].name;
    }
    return "";
}

bool speculationFromString(const char *name, SpeculatedType *result)
{
#define ROW(category) { "Spec" #category, Spec##category },
    static const struct { const char *name; SpeculatedType value; } rows[] = {
#define LOKMA_ONE(category, bit, what) ROW(category)
        FOR_EACH_SPECULATED_TYPE(LOKMA_ONE)
#undef LOKMA_ONE
        ROW(None) ROW(BigInt) ROW(BytecodeDouble) ROW(BytecodeNumber) ROW(BytecodeRealNumber) ROW(BytecodeTop) ROW(Cell) ROW(CellCheck) ROW(DoubleNaN) ROW(DoubleReal) ROW(FullDouble) ROW(FullNumber)
        ROW(FullRealNumber) ROW(FullTop) ROW(HeapTop) ROW(Int32Only) ROW(Int52Any) ROW(IntAnyFormat) ROW(Misc) ROW(Object) ROW(Primitive) ROW(String) ROW(StringResolved) ROW(StringVar)
        ROW(TypedArrayView) ROW(TypeofMightBeFunction)
    };
#undef ROW
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        if (!strcmp(rows[i].name, name)) {
            *result = rows[i].value;
            return true;
        }
    }
    return false;
}

/// By JSType. The numbers of the host, from 0xe0 on, are objects of any kind.
static const SpeculatedType SpeculatedType_speculatedTypeMapping[256] = {
    [CellType ... StructureType] = SpecCellOther,
    [StringType] = SpecString,
    [HeapBigIntType] = SpecHeapBigInt,
    [SymbolType] = SpecSymbol,
    [GetterSetterType ... CompiledEnvironmentType] = SpecCellOther,
    [ObjectType] = SpecObjectOther,
    [FinalObjectType] = SpecFinalObject,
    [JSCalleeType] = SpecObjectOther,
    [JSFunctionType] = SpecFunction,
    [CompiledClosureType ... ErrorInstanceType] = SpecObjectOther,
    [GlobalProxyType] = SpecGlobalProxy,
    [DirectArgumentsType] = SpecDirectArguments,
    [ScopedArgumentsType] = SpecScopedArguments,
    [ClonedArgumentsType] = SpecObjectOther,
    [ArrayType] = SpecArray,
    [DerivedArrayType] = SpecDerivedArray,
    [ArrayBufferType] = SpecObjectOther,
    [Int8ArrayType] = SpecInt8Array,
    [Uint8ArrayType] = SpecUint8Array,
    [Uint8ClampedArrayType] = SpecUint8ClampedArray,
    [Int16ArrayType] = SpecInt16Array,
    [Uint16ArrayType] = SpecUint16Array,
    [Int32ArrayType] = SpecInt32Array,
    [Uint32ArrayType] = SpecUint32Array,
    [Float16ArrayType] = SpecFloat16Array,
    [Float32ArrayType] = SpecFloat32Array,
    [Float64ArrayType] = SpecFloat64Array,
    [BigInt64ArrayType] = SpecBigInt64Array,
    [BigUint64ArrayType] = SpecBigUint64Array,
    [DataViewType] = SpecDataViewObject,
    [GlobalObjectType ... ShadowRealmType] = SpecObjectOther,
    [RegExpObjectType] = SpecRegExpObject,
    [JSDateType] = SpecDateObject,
    [ProxyObjectType] = SpecProxyObject,
    [JSGeneratorType ... JSIteratorHelperType] = SpecObjectOther,
    [JSMapIteratorType] = SpecMapIteratorObject,
    [JSSetIteratorType] = SpecSetIteratorObject,
    [JSStringIteratorType ... JSAsyncFromSyncIteratorType] = SpecObjectOther,
    [JSPromiseType] = SpecPromiseObject,
    [JSMapType] = SpecMapObject,
    [JSSetType] = SpecSetObject,
    [JSWeakMapType] = SpecWeakMapObject,
    [JSWeakSetType] = SpecWeakSetObject,
    [WebAssemblyModuleType ... SlimClosureWithPropertiesType] = SpecObjectOther,
    [StringObjectType] = SpecStringObject,
    [DerivedStringObjectType ... 255] = SpecObjectOther,
};

SpeculatedType speculationFromStructure(Structure *s) { return SpeculatedType_speculatedTypeMapping[(uint8_t)(s->typeInfoBlob >> 8)]; }

/// Integrity::SpeculatedType_isSanePointer: an address that the processor accepts and that is not on the first page.
static bool SpeculatedType_isSanePointer(const void *pointer, size_t alignment)
{
    uintptr_t address = (uintptr_t)pointer;
#ifdef __aarch64__
    address &= UINTPTR_MAX >> 8;
#endif
    return address >= 4096 && !(address >> 48) && !(address & (alignment - 1));
}

static SpeculatedType SpeculatedType_speculationFromText(const JSString *string, bool avoidStringDereference)
{
    uintptr_t fiber = __atomic_load_n(&string->fiber, __ATOMIC_ACQUIRE);
    if (avoidStringDereference && (__atomic_load_n(&string->cell.flags, __ATOMIC_RELAXED) & TypeInfoPerCellBit))
        return SpecStringIdent;
    if (fiber & isRopeInPointer)
        return SpecString;
    if (avoidStringDereference)
        return SpecStringResolved;
    const StringImpl *impl = (const StringImpl *)fiber;
    if (!SpeculatedType_isSanePointer(impl, _Alignof(StringImpl)))
        return SpecNone;
    return __atomic_load_n(&impl->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsAtom ? SpecStringIdent : SpecStringResolved;
}

/// A thread that compiles can see the cell in a bucket before what stands in it: without a structure it is not a sample yet.
static SpeculatedType SpeculatedType_speculationFromCellImpl(JSCell *cell, bool avoidStringDereference)
{
    if (!SpeculatedType_isSanePointer(cell, _Alignof(JSString)))
        return SpecNone;
    if (avoidStringDereference && !__atomic_load_n(&cell->structureID, __ATOMIC_ACQUIRE))
        return SpecNone;
    uint8_t type = __atomic_load_n(&cell->type, __ATOMIC_RELAXED);
    return type == StringType ? SpeculatedType_speculationFromText((const JSString *)(const void *)cell, avoidStringDereference) : SpeculatedType_speculatedTypeMapping[type];
}
SpeculatedType speculationFromCell(JSCell *cell) { return SpeculatedType_speculationFromCellImpl(cell, false); }

static bool SpeculatedType_tryConvertToInt52(double number, int64_t *result)
{
    if (!(number >= -0x1p51 && number < 0x1p51))
        return false;
    *result = (int64_t)number;
    return (double)*result == number && (*result || !signbit(number));
}
bool JSValue_isAnyInt(JSValue v)
{
    int64_t unused;
    return JSValue_isInt32(v) || (JSValue_isDouble(v) && SpeculatedType_tryConvertToInt52(JSValue_asDouble(v), &unused));
}
int64_t JSValue_asAnyInt(JSValue v)
{
    int64_t result;
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v);
    if (!JSValue_isDouble(v) || !SpeculatedType_tryConvertToInt52(JSValue_asDouble(v), &result))
        abort();
    return result;
}

static SpeculatedType SpeculatedType_speculationFromValueImpl(JSValue v, bool avoidStringDereference)
{
    if (v == ValueEmpty)
        return SpecEmpty;
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v) & ~1 ? SpecNonBoolInt32 : SpecBoolInt32;
    if (JSValue_isDouble(v)) {
        double number = JSValue_asDouble(v);
        if (number != number)
            return SpecDoublePureNaN;
        return JSValue_isAnyInt(v) ? SpecAnyIntAsDouble : SpecNonIntAsDouble;
    }
    if (JSValue_isCell(v))
        return SpeculatedType_speculationFromCellImpl(JSValue_asCell(v), avoidStringDereference);
    if (JSValue_isBoolean(v))
        return SpecBoolean;
    if (!JSValue_isUndefinedOrNull(v))
        abort();
    return SpecOther;
}
SpeculatedType speculationFromValue(JSValue v) { return SpeculatedType_speculationFromValueImpl(v, false); }
SpeculatedType speculationFromValueForProfiling(JSValue v) { return SpeculatedType_speculationFromValueImpl(v, true); }
SpeculatedType int52AwareSpeculationFromValue(JSValue v)
{
    if (!JSValue_isAnyInt(v))
        return speculationFromValue(v);
    int64_t number = JSValue_asAnyInt(v);
    return number == (int32_t)number ? SpecInt32AsInt52 : SpecNonInt32AsInt52;
}
bool validateSpeculation(SpeculatedType value, JSValue v) { return speculationChecked(speculationFromValue(v), value); }

SpeculatedType speculationFromTypedArrayType(uint8_t type)
{
    if (type < FirstTypedArrayType || type > LastTypedArrayTypeExcludingDataView)
        abort();
    return SpeculatedType_speculatedTypeMapping[type];
}
uint8_t typedArrayTypeFromSpeculation(SpeculatedType value)
{
    for (uint8_t type = FirstTypedArrayType; type <= LastTypedArrayTypeExcludingDataView; type++) {
        if (value == SpeculatedType_speculatedTypeMapping[type])
            return type;
    }
    return CellType;
}

SpeculatedType speculationFromJSType(uint8_t type)
{
    const SpeculatedType exact = SpecString | SpecSymbol | SpecHeapBigInt | SpecArray | SpecDerivedArray | SpecRegExpObject | SpecDateObject | SpecProxyObject | SpecGlobalProxy | SpecPromiseObject
        | SpecMapObject | SpecSetObject | SpecWeakMapObject | SpecWeakSetObject | SpecDataViewObject | SpecMapIteratorObject | SpecSetIteratorObject | SpecTypedArrayView;
    return SpeculatedType_speculatedTypeMapping[type] & exact;
}
SpeculatedType speculationFromJSTypeRange(uint8_t first, uint8_t last)
{
    SpeculatedType result = SpecNone;
    for (uint32_t type = first; type <= last; type++) {
        SpeculatedType one = speculationFromJSType((uint8_t)type);
        if (!one)
            return SpecNone;
        result |= one;
    }
    return result;
}

/// NonIntAsDouble has -0 in it, which equals 0.
SpeculatedType leastUpperBoundOfStrictlyEquivalentSpeculations(SpeculatedType type)
{
    const SpeculatedType numbers = SpecIntAnyFormat | SpecNonIntAsDouble;
    if (type & numbers)
        type |= numbers;
    if (type & SpecString)
        type |= SpecString;
    if (type & SpecBigInt)
        type |= SpecBigInt;
    return type;
}
/// A truth value and a BigInt become numbers for `==`.
static SpeculatedType SpeculatedType_leastUpperBoundOfEquivalentSpeculations(SpeculatedType type)
{
    const SpeculatedType numbers = SpecIntAnyFormat | SpecNonIntAsDouble | SpecBoolean | SpecBigInt;
    type = leastUpperBoundOfStrictlyEquivalentSpeculations(type);
    return type & numbers ? type | numbers : type;
}
/// Anything can equal a text, and an object that is made plain can become anything. Two objects are only equal if they are the same one.
bool valuesCouldBeEqual(SpeculatedType a, SpeculatedType b)
{
    a = SpeculatedType_leastUpperBoundOfEquivalentSpeculations(a);
    b = SpeculatedType_leastUpperBoundOfEquivalentSpeculations(b);
    if ((a | b) & SpecString)
        return true;
    if (isObjectSpeculation(a) && isObjectSpeculation(b))
        return a & b;
    if ((a | b) & SpecObject)
        return true;
    return a & b;
}

/// An impure NaN can lose the bits that make it impure in every operation.
static SpeculatedType SpeculatedType_withPureNaN(SpeculatedType value) { return value & SpecDoubleImpureNaN ? value | SpecDoubleNaN : value; }
/// What grows too large is no whole number any more, and a fraction can become one.
static SpeculatedType SpeculatedType_withAnyReal(SpeculatedType value) { return value & SpecDoubleReal ? value | SpecDoubleReal : value; }
/// Infinity - Infinity and Infinity * 0 give NaN; only NonIntAsDouble has Infinity in it.
static SpeculatedType SpeculatedType_typeOfDoubleSumOrDifferenceOrProduct(SpeculatedType a, SpeculatedType b)
{
    SpeculatedType result = a | b;
    if (result & SpecNonIntAsDouble)
        result |= SpecDoublePureNaN;
    return SpeculatedType_withAnyReal(SpeculatedType_withPureNaN(result));
}
static SpeculatedType SpeculatedType_polluteDouble(SpeculatedType value)
{
    value = SpeculatedType_withPureNaN(value);
    return value & SpecDoubleReal ? value | SpecDoubleReal | SpecDoublePureNaN : value;
}
SpeculatedType typeOfDoubleSum(SpeculatedType a, SpeculatedType b) { return SpeculatedType_typeOfDoubleSumOrDifferenceOrProduct(a, b); }
SpeculatedType typeOfDoubleDifference(SpeculatedType a, SpeculatedType b) { return SpeculatedType_typeOfDoubleSumOrDifferenceOrProduct(a, b); }
SpeculatedType typeOfDoubleProduct(SpeculatedType a, SpeculatedType b) { return SpeculatedType_typeOfDoubleSumOrDifferenceOrProduct(a, b); }
SpeculatedType typeOfDoubleIncOrDec(SpeculatedType v) { return SpeculatedType_withAnyReal(SpeculatedType_withPureNaN(v)); }
SpeculatedType typeOfDoubleQuotient(SpeculatedType a, SpeculatedType b) { return SpeculatedType_polluteDouble(a | b); }
SpeculatedType typeOfDoubleMinMax(SpeculatedType a, SpeculatedType b) { return SpeculatedType_withPureNaN(a | b); }
SpeculatedType typeOfDoubleNegation(SpeculatedType v) { return SpeculatedType_withAnyReal(SpeculatedType_withPureNaN(v)); }
SpeculatedType typeOfDoubleAbs(SpeculatedType v) { return typeOfDoubleNegation(v); }
/// 1, -1, 0 or -0, and -0 is no whole number here.
SpeculatedType typeOfDoubleSign(SpeculatedType v)
{
    SpeculatedType result = SpeculatedType_withPureNaN(v & SpecDoubleNaN);
    return v & SpecDoubleReal ? result | SpecDoubleReal : result;
}
SpeculatedType typeOfDoubleRounding(SpeculatedType v)
{
    v = SpeculatedType_withPureNaN(v);
    return v & SpecNonIntAsDouble ? v | SpecAnyIntAsDouble : v;
}
/// With NaN as exponent the result is NaN; NaN to the power 0 is 1.
SpeculatedType typeOfDoublePow(SpeculatedType a, SpeculatedType b)
{
    if (b & SpecDoubleNaN)
        a |= SpecDoublePureNaN;
    if (a & SpecDoubleNaN)
        a |= SpecFullDouble;
    return SpeculatedType_polluteDouble(a);
}
SpeculatedType typeOfDoubleBinaryOp(SpeculatedType a, SpeculatedType b) { return SpeculatedType_polluteDouble(a | b); }
SpeculatedType typeOfDoubleUnaryOp(SpeculatedType v) { return SpeculatedType_polluteDouble(v); }

bool isProvenValidTypeForIndexingShapeStorage(uint8_t indexingType, SpeculatedType type)
{
    switch (indexingType) {
    case Int32Shape:
    case IsArray | Int32Shape:
    case IsArray | Int32Shape | CopyOnWrite:
        return isInt32Speculation(type);
    case DoubleShape:
    case IsArray | DoubleShape:
    case IsArray | DoubleShape | CopyOnWrite:
        return isBytecodeRealNumberSpeculation(type);
    case ContiguousShape:
    case IsArray | ContiguousShape:
    case IsArray | ContiguousShape | CopyOnWrite:
    case ArrayStorageShape:
    case IsArray | ArrayStorageShape:
    case SlowPutArrayStorageShape:
    case IsArray | SlowPutArrayStorageShape:
        return isSubtypeSpeculation(type, SpecBytecodeTop);
    }
    return false;
}
/// NaN has no place in a list of fractions, but many nodes say that they could give one: such a list is wanted all the same.
uint8_t leastUpperBoundOfIndexingTypeAndTypeForSpeculation(uint8_t indexingType, SpeculatedType type)
{
    if (!type)
        return indexingType;
    uint8_t rest = indexingType & (uint8_t)~IndexingShapeMask;
    switch (indexingType) {
    case NoIndexingShape:
    case IsArray:
    case IsArray | UndecidedShape:
    case Int32Shape:
    case IsArray | Int32Shape:
    case IsArray | Int32Shape | CopyOnWrite:
        return rest | (isInt32Speculation(type) ? Int32Shape : isFullNumberSpeculation(type) ? DoubleShape : ContiguousShape);
    case DoubleShape:
    case IsArray | DoubleShape:
    case IsArray | DoubleShape | CopyOnWrite:
        return isFullNumberSpeculation(type) ? indexingType : rest | ContiguousShape;
    case ContiguousShape:
    case IsArray | ContiguousShape:
    case IsArray | ContiguousShape | CopyOnWrite:
    case ArrayStorageShape:
    case IsArray | ArrayStorageShape:
    case SlowPutArrayStorageShape:
    case IsArray | SlowPutArrayStorageShape:
        return indexingType;
    }
    abort();
}
