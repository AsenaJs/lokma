/// Border of block 3: the set of kinds that a value may have. JavaScriptCore: bytecode/SpeculatedType.h and .cpp (three-clause BSD). The bits have the numbers of JavaScriptCore.
///
/// Block 1 fills `ValueProfile.prediction` (profile.h) with it, block 2 asks for it in FTL's lowering. Everything else in block 3 stands on it.
#ifndef LOKMA_SPECULATION_H
#define LOKMA_SPECULATION_H
#include "profile.h"

/// X(name, bit, what it is in quickjs-ng). The kinds of objects come from JSCell.type alone (JSType), those of texts from the letters.
#define FOR_EACH_SPECULATED_TYPE(X) \
    X(FinalObject, 0, "FinalObjectType") \
    X(Array, 1, "ArrayType: made by the engine, not by a derived class") \
    X(Function, 2, "JSFunctionType, a bound function too. An InternalFunction is ObjectOther: the check of FunctionUse asks for JSFunctionType alone") \
    X(Int8Array, 4, "") X(Int16Array, 5, "") X(Int32Array, 6, "") X(Uint8Array, 7, "") X(Uint8ClampedArray, 8, "") X(Uint16Array, 9, "") X(Uint32Array, 10, "") \
    X(Float16Array, 11, "") X(Float32Array, 12, "") X(Float64Array, 13, "") X(BigInt64Array, 14, "") X(BigUint64Array, 15, "") \
    X(DirectArguments, 16, "DirectArgumentsType") \
    X(ScopedArguments, 17, "ScopedArgumentsType") \
    X(StringObject, 18, "StringObjectType") \
    X(RegExpObject, 19, "RegExpObjectType") X(DateObject, 20, "JSDateType") X(PromiseObject, 21, "JSPromiseType") X(MapObject, 22, "JSMapType") X(SetObject, 23, "JSSetType") \
    X(MapIteratorObject, 24, "JSMapIteratorType") X(SetIteratorObject, 25, "JSSetIteratorType") X(WeakMapObject, 26, "JSWeakMapType") X(WeakSetObject, 27, "JSWeakSetType") \
    X(ProxyObject, 28, "ProxyObjectType") \
    X(GlobalProxy, 29, "nothing: quickjs-ng has none, the bit is never set") \
    X(DerivedArray, 30, "DerivedArrayType") \
    X(ObjectOther, 31, "every other object, those of the host too") \
    X(StringIdent, 32, "a text whose letters are an atom") \
    X(StringResolvedVar, 33, "a text with letters that are no atom") \
    X(StringUnresolvedVar, 34, "a rope") \
    X(Symbol, 35, "SymbolType") \
    X(CellOther, 36, "a cell that is no object, text, symbol or big number: GetterSetterType, FunctionExecutableType, JSCellButterflyType, ... An environment is ObjectOther") \
    X(BoolInt32, 37, "a whole number that is 0 or 1") X(NonBoolInt32, 38, "every other whole number of 32 bits") \
    X(Int32AsInt52, 39, "") X(NonInt32AsInt52, 40, "") \
    X(AnyIntAsDouble, 41, "") X(NonIntAsDouble, 42, "") X(DoublePureNaN, 43, "") X(DoubleImpureNaN, 44, "a NaN whose bits would look like another value when it is boxed") \
    X(Boolean, 45, "") X(Other, 46, "null and undefined") \
    X(Empty, 47, "the empty value: a hole, a variable before its line") \
    X(HeapBigInt, 48, "HeapBigIntType") \
    X(DataViewObject, 49, "DataViewType")

#define SpecNone ((SpeculatedType)0)
enum : uint64_t {
#define LOKMA_ONE(name, bit, what) Spec##name = UINT64_C(1) << bit,
    FOR_EACH_SPECULATED_TYPE(LOKMA_ONE)
#undef LOKMA_ONE
    SpecTypedArrayView = 0xfff0,
    SpecStringVar = SpecStringUnresolvedVar | SpecStringResolvedVar,
    SpecStringResolved = SpecStringIdent | SpecStringResolvedVar,
    SpecString = SpecStringIdent | SpecStringVar,
    SpecInt32Only = SpecBoolInt32 | SpecNonBoolInt32,
    SpecInt52Any = SpecInt32AsInt52 | SpecNonInt32AsInt52,
    SpecDoubleReal = SpecNonIntAsDouble | SpecAnyIntAsDouble,
    SpecDoubleNaN = SpecDoublePureNaN | SpecDoubleImpureNaN,
    SpecBytecodeDouble = SpecDoubleReal | SpecDoublePureNaN,
    SpecFullDouble = SpecDoubleReal | SpecDoubleNaN,
    SpecBytecodeRealNumber = SpecInt32Only | SpecDoubleReal,
    SpecFullRealNumber = SpecInt32Only | SpecInt52Any | SpecDoubleReal,
    SpecBytecodeNumber = SpecInt32Only | SpecBytecodeDouble,
    SpecIntAnyFormat = SpecInt52Any | SpecInt32Only | SpecAnyIntAsDouble,
    SpecFullNumber = SpecIntAnyFormat | SpecFullDouble,
    SpecMisc = SpecBoolean | SpecOther,
    SpecBigInt = SpecHeapBigInt,
    SpecPrimitive = SpecString | SpecSymbol | SpecBytecodeNumber | SpecMisc | SpecBigInt,
    SpecObject = (((UINT64_C(1) << 32) - 1) & ~(UINT64_C(1) << 3)) | SpecDataViewObject,
    SpecCell = SpecObject | SpecString | SpecSymbol | SpecCellOther | SpecHeapBigInt,
    SpecHeapTop = SpecCell | SpecBytecodeNumber | SpecMisc,
    SpecBytecodeTop = SpecHeapTop | SpecEmpty,
    SpecFullTop = SpecBytecodeTop | SpecFullNumber,
    SpecTypeofMightBeFunction = SpecFunction | SpecObjectOther | SpecProxyObject,
    /// What goes through the test for a cell of compiled code: the empty value does too.
    SpecCellCheck = SpecCell | SpecEmpty,
};

static inline bool isSubtypeSpeculation(SpeculatedType value, SpeculatedType category) { return !(value & ~category) && value; }
static inline bool speculationContains(SpeculatedType value, SpeculatedType category) { return (value & category) != 0; }
/// Adds to a set and says whether that changed it.
static inline bool mergeSpeculation(SpeculatedType *left, SpeculatedType right)
{
    SpeculatedType was = *left;
    return (*left = was | right) != was;
}
/// X(name, category): name##Speculation(v) says whether `v` is not empty and lies inside of the category.
#define FOR_EACH_SUBTYPE_SPECULATION(X) \
    X(isCell, SpecCell) X(isCellOrOther, SpecCell | SpecOther) X(isObject, SpecObject) X(isObjectOrOther, SpecObject | SpecOther) X(isFinalObject, SpecFinalObject) X(isFinalObjectOrOther, SpecFinalObject | SpecOther) \
    X(isStringIdent, SpecStringIdent) X(isString, SpecString) X(isStringOrOther, SpecString | SpecOther) X(isSymbol, SpecSymbol) X(isHeapBigInt, SpecHeapBigInt) X(isBigInt, SpecBigInt) X(isArray, SpecArray) \
    X(isFunction, SpecFunction) X(isProxyObject, SpecProxyObject) X(isSetObject, SpecSetObject) X(isGlobalProxy, SpecGlobalProxy) X(isDerivedArray, SpecDerivedArray) X(isInt8Array, SpecInt8Array) \
    X(isInt16Array, SpecInt16Array) X(isInt32Array, SpecInt32Array) X(isUint8Array, SpecUint8Array) X(isUint8ClampedArray, SpecUint8ClampedArray) X(isUint16Array, SpecUint16Array) X(isUint32Array, SpecUint32Array) \
    X(isFloat16Array, SpecFloat16Array) X(isFloat32Array, SpecFloat32Array) X(isFloat64Array, SpecFloat64Array) X(isBigInt64Array, SpecBigInt64Array) X(isBigUint64Array, SpecBigUint64Array) \
    X(isDirectArguments, SpecDirectArguments) X(isScopedArguments, SpecScopedArguments) X(isArrayOrOther, SpecArray | SpecOther) X(isStringObject, SpecStringObject) X(isStringOrStringObject, SpecString | SpecStringObject) \
    X(isRegExpObject, SpecRegExpObject) X(isBoolInt32, SpecBoolInt32) X(isInt32, SpecInt32Only) X(isInt32OrBoolean, SpecBoolean | SpecInt32Only) X(isInt32OrOther, SpecInt32Only | SpecOther) X(isAnyInt52, SpecInt52Any) \
    X(isInt32OrInt52, SpecInt32Only | SpecInt52Any) X(isInt32OrInt52OrOther, SpecInt32Only | SpecInt52Any | SpecOther) X(isAnyIntAsDouble, SpecAnyIntAsDouble) X(isDoubleReal, SpecDoubleReal) X(isDouble, SpecFullDouble) \
    X(isBytecodeRealNumber, SpecBytecodeRealNumber) X(isFullRealNumber, SpecFullRealNumber) X(isBytecodeNumber, SpecBytecodeNumber) X(isFullNumber, SpecFullNumber) X(isFullNumberOrBoolean, SpecFullNumber | SpecBoolean) \
    X(isBoolean, SpecBoolean) X(isOther, SpecOther) X(isMisc, SpecMisc) X(isEmpty, SpecEmpty)
#define LOKMA_ONE(name, category) static inline bool name##Speculation(SpeculatedType value) { return isSubtypeSpeculation(value, category); }
FOR_EACH_SUBTYPE_SPECULATION(LOKMA_ONE)
#undef LOKMA_ONE
static inline bool isIntAnyFormat(SpeculatedType value) { return isSubtypeSpeculation(value, SpecIntAnyFormat); }
static inline bool isInt32OrBooleanSpeculationExpectingDefined(SpeculatedType value) { return isInt32OrBooleanSpeculation(value & ~SpecOther); }
static inline bool isFullNumberOrBooleanSpeculationExpectingDefined(SpeculatedType value) { return isFullNumberOrBooleanSpeculation(value & ~SpecOther); }
/// None of a kind, and not empty.
static inline bool isNotCellSpeculation(SpeculatedType value) { return !(value & SpecCellCheck) && value; }
static inline bool isNotCellNorBigIntSpeculation(SpeculatedType value) { return !(value & (SpecCellCheck | SpecBigInt)) && value; }
static inline bool isNotStringSpeculation(SpeculatedType value) { return !(value & SpecString) && value; }
static inline bool isNotInt32Speculation(SpeculatedType value) { return !(value & SpecInt32Only) && value; }
static inline bool isNotBooleanSpeculation(SpeculatedType value) { return !(value & SpecBoolean) && value; }
/// None of a kind; the empty set says yes.
static inline bool isNotStringVarSpeculation(SpeculatedType value) { return !(value & SpecStringVar); }
static inline bool isNotDoubleSpeculation(SpeculatedType value) { return !(value & SpecFullDouble); }
static inline bool isNeitherDoubleNorHeapBigIntSpeculation(SpeculatedType value) { return !(value & (SpecFullDouble | SpecHeapBigInt)); }
static inline bool isNeitherDoubleNorHeapBigIntNorStringSpeculation(SpeculatedType value) { return !(value & (SpecFullDouble | SpecHeapBigInt | SpecString)); }
static inline bool isInt32SpeculationForArithmetic(SpeculatedType value) { return !(value & (SpecFullDouble | SpecNonInt32AsInt52 | SpecBigInt)); }
static inline bool isInt32OrBooleanSpeculationForArithmetic(SpeculatedType value) { return !(value & (SpecFullDouble | SpecNonInt32AsInt52 | SpecBigInt)); }
/// JavaScriptCore's body asks for the empty set, not for SpecEmpty.
static inline bool isOtherOrEmptySpeculation(SpeculatedType value) { return !value || value == SpecOther; }
static inline bool isDoubleSpeculationForArithmetic(SpeculatedType value) { return (value & SpecFullDouble) != 0; }
static inline bool isUntypedSpeculationForArithmetic(SpeculatedType value) { return (value & ~(SpecFullNumber | SpecBoolean)) != 0; }
static inline bool isUntypedSpeculationForBitOps(SpeculatedType value) { return (value & ~(SpecFullNumber | SpecBoolean | SpecOther)) != 0; }
static inline bool speculationChecked(SpeculatedType actual, SpeculatedType desired) { return (actual | desired) == desired; }

/// A structure knows the kind of its cells, except for texts: those are SpecString here. A cell and a value are asked exactly, letters included; the letters are read, so only a cell that is
/// known to be complete may be asked. speculationFromValueForProfiling (profile.h) looks at the words of the cell alone and may answer more broadly.
SpeculatedType speculationFromStructure(Structure *s), speculationFromTypedArrayType(uint8_t type), speculationFromCell(JSCell *cell), speculationFromValue(JSValue v);
/// Numbers that fit into 52 bits are kinds of Int52, everything else as speculationFromValue().
SpeculatedType int52AwareSpeculationFromValue(JSValue v);
/// For a comparison of a cell's type (IsCellWithType). SpecNone where one type says nothing, as for JSFunctionType: std::nullopt in JavaScriptCore. A range is `first` to `last`, both in it.
SpeculatedType speculationFromJSType(uint8_t type), speculationFromJSTypeRange(uint8_t first, uint8_t last);
/// CellType if the set is not exactly one kind of typed array.
uint8_t typedArrayTypeFromSpeculation(SpeculatedType value);
/// Whether a number is one that Int52 holds: a whole number from -2^51 to 2^51 - 1, not -0.
bool JSValue_isAnyInt(JSValue v);
int64_t JSValue_asAnyInt(JSValue v);
SpeculatedType leastUpperBoundOfStrictlyEquivalentSpeculations(SpeculatedType value), typeOfDoubleRoundedFromInt(SpeculatedType value);
bool valuesCouldBeEqual(SpeculatedType a, SpeculatedType b);
/// Whether `v` is of one of the kinds.
bool validateSpeculation(SpeculatedType value, JSValue v);
SpeculatedType typeOfDoubleSum(SpeculatedType a, SpeculatedType b), typeOfDoubleDifference(SpeculatedType a, SpeculatedType b), typeOfDoubleIncOrDec(SpeculatedType v), typeOfDoubleProduct(SpeculatedType a, SpeculatedType b);
SpeculatedType typeOfDoubleQuotient(SpeculatedType a, SpeculatedType b), typeOfDoubleMinMax(SpeculatedType a, SpeculatedType b), typeOfDoubleNegation(SpeculatedType v), typeOfDoubleAbs(SpeculatedType v), typeOfDoubleSign(SpeculatedType v);
SpeculatedType typeOfDoubleRounding(SpeculatedType v), typeOfDoublePow(SpeculatedType a, SpeculatedType b), typeOfDoubleBinaryOp(SpeculatedType a, SpeculatedType b), typeOfDoubleUnaryOp(SpeculatedType v);
/// JavaScriptCore's text, "Final|Array|Other", cut if there is no room: 1,024 bytes hold every one. As there, the two iterators of maps and sets are not named.
enum { dumpSpeculation_maximumLength = 1024 };
void dumpSpeculation(SpeculatedType value, char *to, size_t size);
/// "<Int32>", or "" for what has no short name.
const char *speculationToAbbreviatedString(SpeculatedType value);
/// "SpecInt32Only" and so on, for tests. False if there is no such name.
bool speculationFromString(const char *name, SpeculatedType *result);
/// Which kind of list holds values of these kinds, and whether a list of that shape may hold them all (IndexingType.h).
bool isProvenValidTypeForIndexingShapeStorage(uint8_t indexingType, SpeculatedType type);
uint8_t leastUpperBoundOfIndexingTypeAndTypeForSpeculation(uint8_t indexingType, SpeculatedType type);
#endif
