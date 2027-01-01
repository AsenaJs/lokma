/// The abstract values: kinds of values and use kinds. The numbers were typed after the bits of SpeculatedType.h and the rows of DFGUseKind.h of JavaScriptCore, not taken from speculation.h.
#include "testing.h"
#include "dfg_use.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK_EQ(a, b) ((uint64_t)(a) == (uint64_t)(b) ? (void)0 : (fprintf(stderr, "%s: 0x%llx, expected 0x%llx\n", #a, (unsigned long long)(a), (unsigned long long)(b)), Test_fail(__FILE__, __LINE__, #a " is " #b)))
#define B(n) (UINT64_C(1) << (n))

static void sums(void *x, void *y)
{
    CHECK_EQ(SpecTypedArrayView, 0xfff0);
    CHECK_EQ(SpecObject, 0x20000fffffff7);
    CHECK_EQ(SpecString, 0x700000000);
    CHECK_EQ(SpecStringVar, 0x600000000);
    CHECK_EQ(SpecStringResolved, 0x300000000);
    CHECK_EQ(SpecCell, 0x3001ffffffff7);
    CHECK_EQ(SpecInt32Only, 0x6000000000);
    CHECK_EQ(SpecInt52Any, 0x18000000000);
    CHECK_EQ(SpecDoubleReal, 0x60000000000);
    CHECK_EQ(SpecBytecodeDouble, 0xe0000000000);
    CHECK_EQ(SpecFullDouble, 0x1e0000000000);
    CHECK_EQ(SpecBytecodeRealNumber, 0x66000000000);
    CHECK_EQ(SpecBytecodeNumber, 0xe6000000000);
    CHECK_EQ(SpecIntAnyFormat, 0x3e000000000);
    CHECK_EQ(SpecFullRealNumber, 0x7e000000000);
    CHECK_EQ(SpecFullNumber, 0x1fe000000000);
    CHECK_EQ(SpecMisc, 0x600000000000);
    CHECK_EQ(SpecPrimitive, 0x16e6f00000000);
    CHECK_EQ(SpecHeapTop, 0x36e7ffffffff7);
    CHECK_EQ(SpecBytecodeTop, 0x3ee7ffffffff7);
    CHECK_EQ(SpecFullTop, 0x3fffffffffff7);
    CHECK_EQ(SpecCellCheck, 0x3801ffffffff7);
    CHECK_EQ(SpecTypeofMightBeFunction, 0x90000004);
}

typedef struct Example { const char *name; JSValue value; int bit, bit2; } Example;
static struct { _Alignas(16) JSString s; } atomText, plainText, markedText, rope;
static StringImpl atomLetters = { .refCount = 2, .hashAndFlags = 0x14 }, plainLetters = { .refCount = 2, .hashAndFlags = 0x04 };
static struct { _Alignas(16) JSCell c; } cells[256];
enum { sampleStructureID = 0x10000 };
static JSValue cellOf(uint8_t type)
{
    cells[type].c = (JSCell){ .structureID = sampleStructureID, .type = type };
    return (JSValue)(uintptr_t)&cells[type];
}
static JSValue bits(uint64_t word) { return word + (UINT64_C(1) << 49); }
static Example examples[70];
static int exampleCount;
static void example(const char *name, JSValue value, int bit, int bit2) { examples[exampleCount++] = (Example){ name, value, bit, bit2 }; }
static void fillExamples(void)
{
    static const struct { const char *name; uint8_t type, bit; } rows[] = {
        { "structure", StructureType, 36 }, { "getter", GetterSetterType, 36 }, { "code", CodeBlockType, 36 }, { "sentinel", SentinelType, 36 }, { "big", HeapBigIntType, 48 }, { "symbol", SymbolType, 35 },
        { "other object", ObjectType, 31 }, { "final", FinalObjectType, 0 }, { "callee", JSCalleeType, 31 }, { "function", JSFunctionType, 2 }, { "internal function", InternalFunctionType, 31 },
        { "error", ErrorInstanceType, 31 }, { "direct arguments", DirectArgumentsType, 16 }, { "scoped arguments", ScopedArgumentsType, 17 }, { "cloned arguments", ClonedArgumentsType, 31 },
        { "array", ArrayType, 1 }, { "derived array", DerivedArrayType, 30 }, { "buffer", ArrayBufferType, 31 }, { "i8", Int8ArrayType, 4 }, { "u8", Uint8ArrayType, 7 },
        { "u8c", Uint8ClampedArrayType, 8 }, { "i16", Int16ArrayType, 5 }, { "u16", Uint16ArrayType, 9 }, { "i32", Int32ArrayType, 6 }, { "u32", Uint32ArrayType, 10 }, { "f16", Float16ArrayType, 11 },
        { "f32", Float32ArrayType, 12 }, { "f64", Float64ArrayType, 13 }, { "b64", BigInt64ArrayType, 14 }, { "ub64", BigUint64ArrayType, 15 }, { "view", DataViewType, 49 },
        { "scope", LexicalEnvironmentType, 31 }, { "regexp", RegExpObjectType, 19 }, { "date", JSDateType, 20 }, { "proxy", ProxyObjectType, 28 }, { "map iterator", JSMapIteratorType, 24 },
        { "set iterator", JSSetIteratorType, 25 }, { "promise", JSPromiseType, 21 }, { "map", JSMapType, 22 }, { "set", JSSetType, 23 }, { "weak map", JSWeakMapType, 26 }, { "weak set", JSWeakSetType, 27 },
        { "string object", StringObjectType, 18 }, { "String.prototype", DerivedStringObjectType, 31 }, { "host", 0xe0, 31 }, { "last", 0xff, 31 },
    };
    atomText.s = (JSString){ { .structureID = sampleStructureID, .type = StringType }, (uintptr_t)&atomLetters };
    plainText.s = (JSString){ { .structureID = sampleStructureID, .type = StringType }, (uintptr_t)&plainLetters };
    markedText.s = (JSString){ { .structureID = sampleStructureID, .type = StringType, .flags = 0x80 }, (uintptr_t)&atomLetters };
    rope.s = (JSString){ { .structureID = sampleStructureID, .type = StringType }, (uintptr_t)&atomText | 1 };
    example("empty", 0, 47, 47);
    example("0", UINT64_C(0xfffe000000000000), 37, 37);
    example("1", UINT64_C(0xfffe000000000001), 37, 37);
    example("2", UINT64_C(0xfffe000000000002), 38, 38);
    example("-1", UINT64_C(0xfffe0000ffffffff), 38, 38);
    example("1.0", bits(0x3ff0000000000000), 41, 41);
    example("-0", bits(0x8000000000000000), 42, 42);
    example("0.5", bits(0x3fe0000000000000), 42, 42);
    example("2^51", bits(0x4320000000000000), 42, 42);
    example("2^51-1", bits(0x431ffffffffffffc), 41, 41);
    example("-2^51", bits(0xc320000000000000), 41, 41);
    example("Infinity", bits(0x7ff0000000000000), 42, 42);
    example("NaN", bits(0x7ff8000000000000), 43, 43);
    example("null", 2, 46, 46);
    example("undefined", 10, 46, 46);
    example("false", 6, 45, 45);
    example("true", 7, 45, 45);
    example("atom", (uintptr_t)&atomText, 32, 32);
    example("text", (uintptr_t)&plainText, 32, 33);
    example("rope", (uintptr_t)&rope, 32, 34);
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++)
        example(rows[i].name, cellOf(rows[i].type), rows[i].bit, rows[i].bit);
}
static void ofAValue(void *example_, void *y)
{
    const Example *e = example_;
    uint64_t expected = 0;
    for (int bit = e->bit; bit <= e->bit2; bit++)
        expected |= B(bit);
    CHECK_EQ(speculationFromValue(e->value), expected);
    if (e->value != (uintptr_t)&atomText)
        CHECK_EQ(speculationFromValueForProfiling(e->value), expected);
    CHECK_EQ(int52AwareSpeculationFromValue(e->value), !strcmp(e->name, "2^51-1") || !strcmp(e->name, "-2^51") ? B(40) : e->bit == 37 || e->bit == 38 || e->bit == 41 ? B(39) : expected);
    CHECK(validateSpeculation(expected, e->value) && !validateSpeculation(~expected, e->value));
}
static void ofACell(void *x, void *y)
{
    _Alignas(16) JSString unpublishedText = markedText.s;
    unpublishedText.cell.structureID = 0;
    _Alignas(16) JSCell unpublishedObject = { .type = FinalObjectType };
    CHECK_EQ(speculationFromValueForProfiling((uintptr_t)&unpublishedText), SpecNone);
    CHECK_EQ(speculationFromValueForProfiling((uintptr_t)&unpublishedObject), SpecNone);
    CHECK_EQ(speculationFromValueForProfiling((uintptr_t)&atomText), B(32) | B(33));
    CHECK_EQ(speculationFromValueForProfiling((uintptr_t)&markedText), B(32));
    CHECK_EQ(speculationFromCell((JSCell *)(UINT64_C(1) << 48 | (uintptr_t)&atomText)), 0);
    CHECK_EQ(speculationFromCell((JSCell *)16), 0);
    Structure s = { .typeInfoBlob = (uint32_t)DerivedArrayType << 8 | 0x01080009 };
    CHECK_EQ(speculationFromStructure(&s), B(30));
    s.typeInfoBlob = (uint32_t)StringType << 8;
    CHECK_EQ(speculationFromStructure(&s), B(32) | B(33) | B(34));
    for (int type = 0; type < 256; type++) {
        s.typeInfoBlob = (uint32_t)type << 8;
        SpeculatedType all = speculationFromStructure(&s), one = speculationFromJSType((uint8_t)type);
        CHECK(all && (all == SpecString || !(all & (all - 1))));
        CHECK(isObjectSpeculation(all) == (type >= ObjectType));
        CHECK(one == all || (!one && (all & (B(0) | B(2) | B(16) | B(17) | B(18) | B(31) | B(36)))));
    }
    CHECK_EQ(speculationFromJSType(JSFunctionType), 0);
    CHECK_EQ(speculationFromJSTypeRange(ArrayType, DerivedArrayType), B(1) | B(30));
    CHECK_EQ(speculationFromJSTypeRange(JSMapType, JSSetType), B(22) | B(23));
    CHECK_EQ(speculationFromJSTypeRange(JSFunctionType, InternalFunctionType), 0);
    CHECK_EQ(speculationFromTypedArrayType(Uint8ArrayType), B(7));
    CHECK_EQ(typedArrayTypeFromSpeculation(B(5)), Int16ArrayType);
    CHECK_EQ(typedArrayTypeFromSpeculation(B(5) | B(6)), CellType);
    CHECK_EQ(typedArrayTypeFromSpeculation(B(49)), CellType);
    CHECK_EQ(JSValue_asAnyInt(bits(0xc320000000000000)), -(INT64_C(1) << 51));
}

static void text(SpeculatedType value, const char *expected)
{
    char room[1024];
    dumpSpeculation(value, room, sizeof room);
    if (strcmp(room, expected))
        fprintf(stderr, "0x%llx is %s, expected %s\n", (unsigned long long)value, room, expected);
    CHECK(!strcmp(room, expected));
}
static void names(void *x, void *y)
{
    text(0, "None");
    text(B(0), "Final");
    text(B(0) | B(1) | B(46), "Final|Array|Other");
    text(B(37) | B(38), "Int32");
    text(B(37) | B(38) | B(46), "BoolInt32|NonBoolInt32|Other");
    text(B(41) | B(42) | B(43), "BytecodeDouble");
    text(0x1e0000000000, "BytecodeDouble|DoubleImpureNaN");
    text(B(32) | B(33), "StringResolved");
    text(B(33) | B(34), "StringVar");
    text(B(34), "StringUnresolvedVar");
    text(0x700000000, "String");
    text(0x20000fffffff7, "Object");
    text(0x3001ffffffff7, "Cell");
    text(0x36e7ffffffff7, "HeapTop");
    text(0x3ee7ffffffff7, "BytecodeTop");
    text(0x3fffffffffff7, "FullTop");
    text(0x3fffffffffff7 & ~B(44), "Top");
    text(B(39) | B(40), "Int52Any");
    text(B(31) | B(36), "OtherCell|OtherObj");
    text(B(24), "");
    text(B(11) | B(12) | B(13), "Float16array|Float32array|Float64Array");
    char small[8];
    dumpSpeculation(B(0) | B(1) | B(46), small, sizeof small);
    CHECK(!strcmp(small, "Final|A"));
    CHECK(!strcmp(speculationToAbbreviatedString(B(37) | B(38)), "<Int32>"));
    CHECK(!strcmp(speculationToAbbreviatedString(B(33)), "<String>"));
    CHECK(!strcmp(speculationToAbbreviatedString(B(8)), "<Object>"));
    CHECK(!strcmp(speculationToAbbreviatedString(B(18) | B(32)), "<StringOrStringObject>"));
    CHECK(!strcmp(speculationToAbbreviatedString(B(1) | B(46)), ""));
    SpeculatedType found = 1;
    CHECK(speculationFromString("SpecNone", &found) && !found);
    CHECK(speculationFromString("SpecBytecodeRealNumber", &found) && found == 0x66000000000);
    CHECK(speculationFromString("SpecDataViewObject", &found) && found == B(49));
    CHECK(!speculationFromString("Int32Only", &found));
}

static uint64_t seed = 88172645463325252u;
static uint64_t next(void)
{
    seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
    return seed;
}

/// The check that a generator writes, as it asks the bits of a value and the head of a cell. Only for a value that is not empty.
static bool passes(DFGUseKind use, JSValue v)
{
    bool cell = !(v & UINT64_C(0xfffe000000000003)), int32 = v >= UINT64_C(0xfffe000000000000), number = v >> 49, real = number && (int32 || v != UINT64_C(0x7ffa000000000000));
    int type = cell ? ((JSCell *)(uintptr_t)v)->type : -1;
    bool text = type == StringType, atom = v == (uintptr_t)&atomText, object = type >= ObjectType, other = v == 2 || v == 10, boolean = v == 6 || v == 7;
    double d = 0;
    uint64_t raw = v - (UINT64_C(1) << 49);
    if (number && !int32)
        memcpy(&d, &raw, 8);
    switch (use) {
    case UntypedUse: return true;
    case Int32Use: case KnownInt32Use: return int32;
    case AnyIntUse: return int32 || (number && fabs(d) <= 0x1p51 && d != 0x1p51 && d == trunc(d) && !(d == 0 && signbit(d)));
    case NumberUse: return number;
    case RealNumberUse: return real;
    case BooleanUse: case KnownBooleanUse: return boolean;
    case CellUse: case KnownCellUse: case KnownStorageUse: return cell;
    case CellOrOtherUse: return cell || other;
    case ObjectUse: return object;
    case ArrayUse: return type == ArrayType;
    case FunctionUse: return type == JSFunctionType;
    case FinalObjectUse: return type == FinalObjectType;
    case PromiseObjectUse: return type == JSPromiseType;
    case RegExpObjectUse: return type == RegExpObjectType;
    case ProxyObjectUse: return type == ProxyObjectType;
    case DerivedArrayUse: return type == DerivedArrayType;
    case ObjectOrOtherUse: return object || other;
    case StringIdentUse: return atom;
    case StringUse: case KnownStringUse: return text;
    case StringOrOtherUse: return text || other;
    case KnownPrimitiveUse: return !object && !(cell && type != StringType && type != SymbolType && type != HeapBigIntType && type >= ObjectType);
    case SymbolUse: return type == SymbolType;
    case HeapBigIntUse: return type == HeapBigIntType;
    case DateObjectUse: return type == JSDateType;
    case MapObjectUse: return type == JSMapType;
    case SetObjectUse: return type == JSSetType;
    case MapIteratorObjectUse: return type == JSMapIteratorType;
    case SetIteratorObjectUse: return type == JSSetIteratorType;
    case WeakMapObjectUse: return type == JSWeakMapType;
    case WeakSetObjectUse: return type == JSWeakSetType;
    case DataViewObjectUse: return type == DataViewType;
    case StringObjectUse: return type == StringObjectType;
    case StringOrStringObjectUse: return text || type == StringObjectType;
    case NotStringVarUse: return !text || atom;
    case NotSymbolUse: return type != SymbolType;
    case NotCellUse: case NotCellNorBigIntUse: return !cell;
    case NotDoubleUse: return !number || int32;
    case NeitherDoubleNorHeapBigIntUse: return (!number || int32) && type != HeapBigIntType;
    case NeitherDoubleNorHeapBigIntNorStringUse: return (!number || int32) && type != HeapBigIntType && !text;
    case KnownOtherUse: case OtherUse: return other;
    case MiscUse: return other || boolean;
    case DoubleRepUse: return number && !int32;
    case DoubleRepRealUse: return real && !int32;
    case DoubleRepAnyIntUse: return !int32 && passes(AnyIntUse, v);
    case Int52RepUse: return false;
    case DFG_USE_KIND_COUNT: break;
    }
    abort();
}
static void useKinds(void *x, void *y)
{
    static const char cells52[] = "Cell KnownCell Object Array Function FinalObject RegExpObject PromiseObject ProxyObject DerivedArray StringIdent String KnownString Symbol HeapBigInt StringObject StringOrStringObject"
        " DateObject MapObject SetObject MapIteratorObject SetIteratorObject WeakMapObject WeakSetObject DataViewObject KnownStorage ";
    static const char unchecked[] = "Untyped KnownInt32 KnownCell KnownStorage KnownString KnownPrimitive KnownBoolean KnownOther Int52Rep DoubleRep ";
    static const char mayBeEmpty[] = "Untyped Int32 KnownInt32 AnyInt Number Boolean KnownBoolean Cell KnownCell KnownStorage CellOrOther KnownOther Other Misc NotCell NotCellNorBigInt NotDouble"
        " NeitherDoubleNorHeapBigInt NeitherDoubleNorHeapBigIntNorString ";
    CHECK_EQ(DFG_USE_KIND_COUNT, 52);
    for (int use = 0; use < DFG_USE_KIND_COUNT; use++) {
        char word[64];
        snprintf(word, sizeof word, " %s ", DFG_useKindNames[use]);
        char list[600];
        snprintf(list, sizeof list, " %s", cells52);
        CHECK_EQ(DFG_isCell(use), strstr(list, word) != NULL);
        snprintf(list, sizeof list, " %s", unchecked);
        CHECK_EQ(DFG_shouldNotHaveTypeCheck(use), strstr(list, word) != NULL);
        CHECK_EQ(DFG_mayHaveTypeCheck(use), strstr(list, word) == NULL);
        snprintf(list, sizeof list, " %s", mayBeEmpty);
        CHECK_EQ(DFG_checkMayCrashIfInputIsEmpty(use), strstr(list, word) == NULL);
        CHECK_EQ(DFG_isDouble(use), !strncmp(DFG_useKindNames[use], "DoubleRep", 9));
        for (int i = 1; i < exampleCount; i++) {
            SpeculatedType is = speculationFromValue(examples[i].value);
            bool passed = passes(use, examples[i].value), proved = DFG_alreadyChecked(use, is);
            if ((passed && !(is & DFG_typeFilterFor(use))) || (proved && !passed)) {
                fprintf(stderr, "%s with %s: check %d, proved %d\n", DFG_useKindNames[use], examples[i].name, passed, proved);
                Test_fail(__FILE__, __LINE__, "check and filter say the same");
            }
        }
    }
    CHECK(DFG_isInt32(Int32Use) && DFG_isInt32(KnownInt32Use) && !DFG_isInt32(AnyIntUse));
    CHECK(!DFG_alreadyChecked(ObjectUse, SpecEmpty) && DFG_alreadyChecked(CellUse, SpecEmpty) && DFG_alreadyChecked(FunctionUse, 0));
}

static double pool(void)
{
    static const uint64_t words[] = { 0, 0x8000000000000000, 0x3ff0000000000000, 0xbff0000000000000, 0x3fe0000000000000, 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0xffff000000000001,
        0x431ffffffffffffc, 0xc320000000000000, 0x4320000000000000, 0x7fefffffffffffff, 1, 0x4000000000000000, 0xc008000000000000, 0xfffe000000000000 };
    uint64_t word = words[next() % (sizeof words / sizeof *words)];
    if (next() % 3 == 0)
        word = next();
    double d;
    memcpy(&d, &word, 8);
    if (d != d && !isImpureNaN(word))
        d = NAN;
    return d;
}
static SpeculatedType kindOf(double d)
{
    uint64_t word;
    memcpy(&word, &d, 8);
    if (d != d)
        return word + (UINT64_C(1) << 49) < (UINT64_C(1) << 49) || word + (UINT64_C(1) << 49) >= UINT64_C(0xfffe000000000000) ? B(44) : B(43);
    return d == trunc(d) && d >= -0x1p51 && d < 0x1p51 && word != UINT64_C(0x8000000000000000) ? B(41) : B(42);
}
static double powOfJS(double a, double b) { return b != b || (fabs(a) == 1 && isinf(b)) ? NAN : pow(a, b); }
static void lies(const char *what, SpeculatedType said, double result, double a, double b)
{
    if (kindOf(result) & ~said) {
        fprintf(stderr, "%s of %a and %a is %a, which 0x%llx does not say\n", what, a, b, result, (unsigned long long)said);
        Test_fail(__FILE__, __LINE__, what);
    }
}
static void arithmetic(void *x, void *y)
{
    for (int i = 0; i < 400000; i++) {
        double a = pool(), b = pool();
        SpeculatedType ka = kindOf(a), kb = kindOf(b), more = next() & SpecFullDouble;
        if (next() & 1)
            ka |= more;
        lies("sum", typeOfDoubleSum(ka, kb), a + b, a, b);
        lies("difference", typeOfDoubleDifference(ka, kb), a - b, a, b);
        lies("product", typeOfDoubleProduct(ka, kb), a * b, a, b);
        lies("quotient", typeOfDoubleQuotient(ka, kb), a / b, a, b);
        lies("pow", typeOfDoublePow(ka, kb), powOfJS(a, b), a, b);
        lies("inc", typeOfDoubleIncOrDec(ka), a + 1, a, 1);
        lies("dec", typeOfDoubleIncOrDec(ka), a - 1, a, 1);
        lies("negation", typeOfDoubleNegation(ka), a != a ? a : -a, a, 0);
        lies("abs", typeOfDoubleAbs(ka), a != a ? a : fabs(a), a, 0);
        lies("sign", typeOfDoubleSign(ka), a != a || !a ? a : copysign(1, a), a, 0);
        lies("rounding", typeOfDoubleRounding(ka), a != a ? a : (double[]){ floor(a), ceil(a), trunc(a), rint(a) }[i & 3], a, 0);
        lies("min", typeOfDoubleMinMax(ka, kb), a != a ? a : b != b ? b : fmin(a, b), a, b);
        lies("unary", typeOfDoubleUnaryOp(ka), sqrt(a), a, 0);
        SpeculatedType one = next() & SpecFullDouble, two = next() & SpecFullDouble;
        CHECK(typeOfDoubleSum(one, two) == typeOfDoubleSum(two, one));
        CHECK(!(one & ~typeOfDoubleBinaryOp(one, two)) && !(typeOfDoubleSum(one, two) & ~typeOfDoubleSum(one | more, two)));
    }
    CHECK_EQ(typeOfDoubleSum(B(41), B(41)), B(41) | B(42));
    CHECK_EQ(typeOfDoubleSum(B(42), 0), B(41) | B(42) | B(43));
    CHECK_EQ(typeOfDoubleQuotient(B(41), B(41)), B(41) | B(42) | B(43));
    CHECK_EQ(typeOfDoubleMinMax(B(41), B(44)), B(41) | B(43) | B(44));
    CHECK_EQ(typeOfDoubleIncOrDec(B(42)), B(41) | B(42));
    CHECK_EQ(typeOfDoubleRounding(B(41)), B(41));
    CHECK_EQ(typeOfDoubleRounding(B(42)), B(41) | B(42));
    CHECK_EQ(typeOfDoubleSign(B(41) | B(44)), B(41) | B(42) | B(43) | B(44));
    CHECK_EQ(typeOfDoublePow(B(41), B(43)), 0x1e0000000000);
    CHECK_EQ(typeOfDoubleNegation(B(43)), B(43));
}

static void equality(void *x, void *y)
{
    CHECK_EQ(leastUpperBoundOfStrictlyEquivalentSpeculations(B(37)), 0x7e000000000);
    CHECK_EQ(leastUpperBoundOfStrictlyEquivalentSpeculations(B(43) | B(33)), B(43) | 0x700000000);
    CHECK_EQ(leastUpperBoundOfStrictlyEquivalentSpeculations(B(45)), B(45));
    CHECK(valuesCouldBeEqual(B(45), B(37)) && valuesCouldBeEqual(B(48), B(42)) && valuesCouldBeEqual(B(32), B(46)) && valuesCouldBeEqual(B(0), B(37)));
    CHECK(!valuesCouldBeEqual(B(0), B(1)) && valuesCouldBeEqual(B(0) | B(1), B(1)) && !valuesCouldBeEqual(B(46), B(45)) && !valuesCouldBeEqual(B(35), B(37)) && valuesCouldBeEqual(B(0) | B(46), B(1)));
    CHECK(isInt32SpeculationForArithmetic(0) && isInt32SpeculationForArithmetic(B(46) | B(39)) && !isInt32SpeculationForArithmetic(B(40)) && !isInt32SpeculationForArithmetic(B(48)));
    CHECK(!isInt32Speculation(0) && isInt32Speculation(B(37)) && !isNotCellSpeculation(0) && !isNotCellSpeculation(B(47)) && isNotStringVarSpeculation(0) && isOtherOrEmptySpeculation(0) && !isOtherOrEmptySpeculation(B(47)));
    CHECK(isInt32OrBooleanSpeculationExpectingDefined(B(45) | B(46)) && !isInt32OrBooleanSpeculationExpectingDefined(B(46)) && isUntypedSpeculationForArithmetic(B(46)) && !isUntypedSpeculationForBitOps(B(46)));
    CHECK(isProvenValidTypeForIndexingShapeStorage(5, B(37)) && !isProvenValidTypeForIndexingShapeStorage(5, B(41)) && isProvenValidTypeForIndexingShapeStorage(7, B(37) | B(42)));
    CHECK(!isProvenValidTypeForIndexingShapeStorage(7, B(43)) && isProvenValidTypeForIndexingShapeStorage(9, B(47)) && !isProvenValidTypeForIndexingShapeStorage(9, B(39)) && !isProvenValidTypeForIndexingShapeStorage(1, B(37)));
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(1, B(37)), 5);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(3, B(43)), 7);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(0x15, B(46)), 0x19);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(7, B(37)), 7);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(7, B(0)), 9);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(0x0c, B(0)), 0x0c);
    CHECK_EQ(leastUpperBoundOfIndexingTypeAndTypeForSpeculation(5, 0), 5);
}

static void addAll(void)
{
    fillExamples();
    Test_add("sums", sums, NULL, NULL);
    for (int i = 0; i < exampleCount; i++)
        Test_add(examples[i].name, ofAValue, &examples[i], NULL);
    Test_add("cells", ofACell, NULL, NULL);
    Test_add("names", names, NULL, NULL);
    Test_add("use kinds", useKinds, NULL, NULL);
    Test_add("arithmetic", arithmetic, NULL, NULL);
    Test_add("equality", equality, NULL, NULL);
}
int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
