/// Border 1: JSValue, JSCell. From the behaviour of runtime/JSCJSValue.h, JSCell.h, JSType.h (LGPL: write from this description, not from the source), JSTypeInfo.h,
/// JSCJSValueInlines.h, PureNaN.h (BSD).
///
/// A value has the bits of JavaScriptCore. LkValue of the Rust side is the same, so core.c converts nothing any more.
///
///     cell       0000 PPPP PPPP PPPP   address of a JSCell, a multiple of 16, or of 16 plus 8 in a PreciseAllocation
///     double     0002 .... to FFFC ....   its bits plus 2^49
///     int32      FFFE 0000 IIII IIII
///     short BigInt of quickjs-ng   0000 IIII IIII 0012, only until repair R11: JavaScriptCore has every BigInt in a cell (JSBigInt), and compiled code never meets this form
#ifndef LOKMA_VALUE_H
#define LOKMA_VALUE_H
#include "wtf.h"

typedef uint64_t JSValue;
typedef uint64_t EncodedJSValue;

#define NumberTag UINT64_C(0xfffe000000000000)
#define DoubleEncodeOffset UINT64_C(0x0002000000000000)
#define OtherTag UINT64_C(0x2)
#define BoolTag UINT64_C(0x4)
#define UndefinedTag UINT64_C(0x8)
#define NotCellMask (NumberTag | OtherTag | 1)
#define ValueEmpty UINT64_C(0x0)
#define ValueNull OtherTag
#define ValueFalse (OtherTag | BoolTag)
#define ValueTrue (OtherTag | BoolTag | 1)
#define ValueUndefined (OtherTag | UndefinedTag)
#define ValueDeleted UINT64_C(0x4)
#define ShortBigIntTag UINT64_C(0x12)
/// What a C function of quickjs-ng gives back after an exception, JS_EXCEPTION. No JavaScriptCore has it and compiled code never sees it.
#define ValueException (OtherTag | BoolTag | UndefinedTag)
#define PNaN_BITS UINT64_C(0x7ff8000000000000)

/// As compiled code asks, with NotCellMask in a register: yes for ValueEmpty too.
static inline bool JSValue_isCellOrEmpty(JSValue v) { return !(v & NotCellMask); }
static inline bool JSValue_isCell(JSValue v) { return !(v & NotCellMask) && v > ValueDeleted; }
static inline bool JSValue_isInt32(JSValue v) { return v >= NumberTag; }
static inline bool JSValue_isNumber(JSValue v) { return (v & NumberTag) != 0; }
static inline bool JSValue_isDouble(JSValue v) { return JSValue_isNumber(v) && !JSValue_isInt32(v); }
static inline bool JSValue_isBoolean(JSValue v) { return (v & ~UINT64_C(1)) == ValueFalse; }
static inline bool JSValue_isUndefinedOrNull(JSValue v) { return (v & ~UndefinedTag) == ValueNull; }
static inline int32_t JSValue_asInt32(JSValue v) { return (int32_t)v; }
static inline JSValue JSValue_fromInt32(int32_t i) { return NumberTag | (uint32_t)i; }
static inline double JSValue_asDouble(JSValue v)
{
    double d;
    v -= DoubleEncodeOffset;
    memcpy(&d, &v, sizeof d);
    return d;
}
/// `d` is purified: a NaN has the bits PNaN_BITS.
static inline JSValue JSValue_fromDouble(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return bits + DoubleEncodeOffset;
}

/// isImpureNaN: moved up by the offset these bits would no longer read as a double.
static inline bool isImpureNaN(uint64_t bits) { return !((bits + DoubleEncodeOffset) & NumberTag) || ((bits + DoubleEncodeOffset) & NumberTag) == NumberTag; }

/// purifyNaN: every NaN that comes from outside goes through here before it becomes a value: out of a typed array, a DataView, an image, native code. What the processor makes itself is pure.
static inline double purifyNaN(double value)
{
    if (value != value) {
        uint64_t bits = PNaN_BITS;
        memcpy(&value, &bits, sizeof value);
    }
    return value;
}

/// The kinds that quickjs-ng uses inside of itself and that JavaScriptCore has not got. They live until their last reader is gone (table in port-4-ground.md, 4.1). None is a cell for
/// JSValue_isCell(), none reaches a script, a cell that the new collector visits, or compiled code.
#define CatchOffsetTag UINT64_C(0x22)
static inline bool JSValue_isShortBigInt(JSValue v) { return (v & UINT64_C(0xffff0000000000ff)) == ShortBigIntTag; }
static inline bool JSValue_isCatchOffset(JSValue v) { return (v & UINT64_C(0xffff0000000000ff)) == CatchOffsetTag; }
static inline JSValue JSValue_fromShortBigInt(int32_t i) { return (uint64_t)(uint32_t)i << 16 | ShortBigIntTag; }
static inline JSValue JSValue_fromCatchOffset(uint32_t offset) { return (uint64_t)offset << 16 | CatchOffsetTag; }
/// The number in a value of the forms with a payload; 0 for ValueEmpty.
static inline int32_t JSValue_payload(JSValue v) { return (int32_t)(uint32_t)(v >> 16); }
/// On today's core alone: the next index of a `for (of)` over a plain array, where the iterator would lie (JS_TAG_UNINITIALIZED with a payload). Goes with the old interpreter.
#define IterationIndexTag UINT64_C(0x32)
static inline JSValue JSValue_fromIterationIndex(uint32_t index) { return (uint64_t)index << 16 | IterationIndexTag; }

typedef uint32_t StructureID;
/// The first 8 bytes of everything in the heap that a value can point to. One 64-bit store at a birth: StructureID, then TypeInfoBlob.
typedef struct JSCell {
    StructureID structureID;
    uint8_t indexingTypeAndMisc;
    uint8_t type;
    uint8_t flags;
    uint8_t cellState;
} JSCell;
_Static_assert(sizeof(JSCell) == 8, "as in JavaScriptCore");
static inline JSCell *JSValue_asCell(JSValue v) { return (JSCell *)(uintptr_t)v; }
static inline JSValue JSValue_fromCell(const void *c) { return (JSValue)(uintptr_t)c; }

enum { PossiblyBlack = 0, DefinitelyWhite = 1, PossiblyGrey = 2, blackThreshold = 0, tautologicalThreshold = 100 };

/// JSType.h: the same names in the same order. The numbers are those of Bun's fork, because `src/jsc/JSType.rs` reads them out of the head of a cell; so the six kinds that only the fork has
/// (CompiledEnvironment, CompiledClosure, ShadowRealm, CompiledObject, SlimClosure, SlimClosureWithProperties) have a place. `tests/jsc/runtime/jstype.py` compares both lists.
/// The order is a contract: compiled code asks for ranges. Kinds that quickjs-ng has not got keep their number.
/// Cells that JavaScriptCore leaves at CellType stay there (PropertyTable, StructureRareData, StructureChain, SymbolTable, ScopedArgumentsTable, SparseArrayValueMap, FunctionRareData,
/// JSPropertyNameEnumerator, Exception): who they are is said by Structure.classInfo. So for the objects at ObjectType: a module record (JSModuleRecord), WeakRef, the wrappers of a symbol and a
/// BigInt. A bound function is a JSFunctionType, String.prototype a DerivedStringObjectType.
typedef enum JSType {
    CellType, StructureType, StringType, HeapBigIntType, SymbolType, GetterSetterType, CustomGetterSetterType, APIValueWrapperType, NativeExecutableType, ProgramExecutableType,
    ModuleProgramExecutableType, EvalExecutableType, FunctionExecutableType, UnlinkedFunctionExecutableType, UnlinkedProgramCodeBlockType, UnlinkedModuleProgramCodeBlockType,
    UnlinkedEvalCodeBlockType, UnlinkedFunctionCodeBlockType, CodeBlockType, JSCellButterflyType, JSSourceCodeType, JSSlimPromiseReactionType, JSFullPromiseReactionType,
    JSPromiseCombinatorsContextType, JSPromiseCombinatorsGlobalContextType, JSWebAssemblyStreamingContextType, JSMicrotaskDispatcherType, ModuleRegistryEntryType, ModuleLoadingContextType,
    ModuleLoaderPayloadType, ModuleGraphLoadingStateType, JSModuleLoaderType, SentinelType, CompiledEnvironmentType,
    ObjectType, FinalObjectType, JSCalleeType, JSFunctionType, CompiledClosureType, InternalFunctionType, NullSetterFunctionType, BooleanObjectType, NumberObjectType, ErrorInstanceType, GlobalProxyType,
    DirectArgumentsType, ScopedArgumentsType, ClonedArgumentsType, ArrayType, DerivedArrayType, ArrayBufferType,
    Int8ArrayType, Uint8ArrayType, Uint8ClampedArrayType, Int16ArrayType, Uint16ArrayType, Int32ArrayType, Uint32ArrayType, Float16ArrayType, Float32ArrayType, Float64ArrayType,
    BigInt64ArrayType, BigUint64ArrayType, DataViewType,
    GlobalObjectType, GlobalLexicalEnvironmentType, LexicalEnvironmentType, ModuleEnvironmentType, StrictEvalActivationType, WithScopeType,
    AsyncDisposableStackType, DisposableStackType, ModuleNamespaceObjectType, ShadowRealmType, RegExpObjectType, JSDateType, ProxyObjectType, JSGeneratorType, JSAsyncFunctionGeneratorType,
    JSAsyncGeneratorType, JSArrayIteratorType, JSIteratorType, JSIteratorHelperType, JSMapIteratorType, JSSetIteratorType, JSStringIteratorType, JSWrapForValidIteratorType,
    JSRegExpStringIteratorType, JSAsyncFromSyncIteratorType, JSPromiseType, JSMapType, JSSetType, JSWeakMapType, JSWeakSetType, WebAssemblyModuleType, WebAssemblyInstanceType,
    WebAssemblyGCObjectType, CompiledObjectType, SlimClosureType, SlimClosureWithPropertiesType, StringObjectType, DerivedStringObjectType,
    LastJSCObjectType = DerivedStringObjectType,
    /// From 0xe0 on JavaScriptCore leaves the numbers to its host. Classes that the host of quickjs-ng makes at run time have this one.
    HostObjectType = 0xe0,
    MaxJSType = 0xff,
} JSType;
enum {
    LastValueCompareCellType = HeapBigIntType, FirstObjectType = ObjectType, LastObjectType = MaxJSType, FirstTypedArrayType = Int8ArrayType, LastTypedArrayType = DataViewType,
    LastTypedArrayTypeExcludingDataView = BigUint64ArrayType, FirstScopeType = GlobalObjectType, LastScopeType = WithScopeType,
};

/// TypeInfo. One number of 24 bits: the lower 8 are JSCell.flags, the upper 16 Structure.outOfLineTypeFlags, there shifted down by 8.
/// Inline: compiled code reads them in the cell. MasqueradesAsUndefined and OverridesGetCallData are asked together. Bit 6 is free.
enum {
    MasqueradesAsUndefined = 1 << 0, OverridesGetCallData = 1 << 1, ImplementsDefaultHasInstance = 1 << 2, OverridesGetOwnPropertySlot = 1 << 3, OverridesGetPrototype = 1 << 4,
    HasStaticPropertyTable = 1 << 5,
    /// Belongs to the cell alone, the Structure never has it: the sign of a JSBigInt, the kind of a slim promise reaction.
    TypeInfoPerCellBit = 1 << 7,
};
/// Out of line, as numbers of the whole: an object with its own way to write is found in the Structure and not in the cell.
enum {
    ImplementsHasInstance = 1 << 8, OverridesGetOwnPropertyNames = 1 << 9, OverridesGetOwnSpecialPropertyNames = 1 << 10, ProhibitsPropertyCaching = 1 << 11,
    GetOwnPropertySlotIsImpure = 1 << 12, NewImpurePropertyFiresWatchpoints = 1 << 13, IsImmutablePrototypeExoticObject = 1 << 14, GetOwnPropertySlotIsImpureForPropertyAbsence = 1 << 15,
    InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero = 1 << 16, StructureIsImmortal = 1 << 17, OverridesPut = 1 << 18, GetOwnPropertySlotMayBeWrongAboutDontEnum = 1 << 20,
    OverridesIsExtensible = 1 << 21, numberOfInlineBits = 8,
};
/// Whoever gives a cell another Structure takes the flags from it and keeps the bit of the cell.
static inline uint8_t TypeInfo_mergeInlineTypeFlags(uint8_t structureFlags, uint8_t oldCellFlags) { return structureFlags | (oldCellFlags & TypeInfoPerCellBit); }
/// TypeInfoBlob: the second word of a new cell. Whole words are compared and stored, so the places are a contract.
static inline uint32_t TypeInfoBlob_make(uint8_t indexingModeIncludingHistory, uint8_t type, uint8_t inlineTypeFlags)
{
    return (uint32_t)indexingModeIncludingHistory | (uint32_t)type << 8 | (uint32_t)inlineTypeFlags << 16 | (uint32_t)DefinitelyWhite << 24;
}
#endif
