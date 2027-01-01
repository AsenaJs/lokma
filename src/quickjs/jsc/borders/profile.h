/// Border of block 1: what the interpreter and Baseline write down, and DFG reads. From the behaviour of bytecode/ValueProfile.h (three-clause BSD), LazyValueProfile.h, ArrayProfile.h, ArithProfile.h,
/// ArrayAllocationProfile.h, ObjectAllocationProfile.h, GetByIdMetadata.h, IterationModeMetadata.h, EnumeratorMetadata.h, ToThisStatus.h, MetadataTable.h, UnlinkedMetadataTable.h,
/// BytecodeList.rb (two-clause BSD).
///
/// The program writes with plain stores, a compiler thread reads meanwhile. Each field is one load and one store. An old value is a wrong guess and no more, but only a value:
/// no compiler thread goes through a pointer out of a profile into something that the program may free or replace. A bucket may be turned into a kind, because the collector waits for
/// the compilers and the kind is read out of the cell's head. The butterfly of ArrayAllocationProfile's last array may not be touched.
#ifndef LOKMA_PROFILE_H
#define LOKMA_PROFILE_H
#include "call_link.h"

/// SpeculatedType: the bits are in speculation.h.
typedef uint64_t SpeculatedType;
SpeculatedType speculationFromValueForProfiling(JSValue v);

/// The last value that came by. computeUpdatedPrediction() turns it into kinds, adds them to `prediction` and empties the bucket: when a counter of the code trips, when DFG's parser
/// asks, and at the end of a collection before the sweep. The collector does not visit the bucket.
typedef struct ValueProfile { EncodedJSValue buckets[1]; SpeculatedType prediction; } ValueProfile;
/// The second bucket is for the value with which an exit has failed.
typedef struct ArgumentValueProfile { EncodedJSValue buckets[2]; SpeculatedType prediction; } ArgumentValueProfile;
SpeculatedType ValueProfile_computeUpdatedPrediction(ValueProfile *p);
SpeculatedType ArgumentValueProfile_computeUpdatedPrediction(ArgumentValueProfile *p);
/// The value in `*bucket` goes into `prediction` and the bucket is emptied: computeUpdatedPredictionForExtraValue(), for the buckets that an exit fills.
void ValueProfile_computeUpdatedPredictionForExtraValue(ValueProfile *p, EncodedJSValue *bucket);
static inline bool ValueProfile_isSampledBefore(const ValueProfile *p) { return __atomic_load_n(&p->prediction, __ATOMIC_RELAXED) != 0; }
/// Buckets that hold a value now, and with what is in the prediction already.
uint32_t ValueProfile_numberOfSamples(const ValueProfile *p), ValueProfile_totalNumberOfSamples(const ValueProfile *p);
/// The profile of an earlier CodeBlock of the same text, in the UnlinkedCodeBlock.
typedef struct UnlinkedValueProfile { _Atomic SpeculatedType prediction; } UnlinkedValueProfile;
/// update(): each side learns what the other one knows.
void UnlinkedValueProfile_update(UnlinkedValueProfile *u, ValueProfile *p), UnlinkedValueProfile_updateArgument(UnlinkedValueProfile *u, ArgumentValueProfile *p);

/// Made by the first exit that blames this place. Two lists in CodeBlock, one by bytecode index and register (operands), one for speculation failures of values.
typedef struct LazyValueProfileKey { BytecodeIndex bytecodeIndex; VirtualRegister operand; } LazyValueProfileKey;
typedef struct LazyValueProfile { struct LazyValueProfile *_Atomic next; LazyValueProfileKey key; EncodedJSValue specFailBucket; SpeculatedType prediction; } LazyValueProfile;
/// CompressedLazyValueProfileHolder. A list only grows, at its end and on the thread of the runtime; each struct keeps its address until the CodeBlock dies, for exits have it in their code.
/// CodeBlock_lazyOperandValueProfile (code_block.h) finds or makes one of the first list.
EncodedJSValue *CodeBlock_addSpeculationFailureValueProfile(CodeBlock *code, BytecodeIndex index);
/// The bucket if there is one, else NULL. Any thread.
EncodedJSValue *CodeBlock_speculationFailureValueProfileBucket(const CodeBlock *code, BytecodeIndex index);
/// LazyOperandValueProfileParser::prediction(): 0 without a profile. Any thread that holds the lock of the CodeBlock.
SpeculatedType CodeBlock_lazyOperandValueProfilePrediction(CodeBlock *code, LazyValueProfileKey key);
void CodeBlock_updateLazyValueProfilePredictions(CodeBlock *code), CodeBlock_destroyLazyValueProfiles(CodeBlock *code);
/// tryGetValueProfileForBytecodeIndex(): the checkpoint of the index says which one. NULL if the instruction has none.
ValueProfile *CodeBlock_valueProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex index);

/// Which kinds of lists and typed arrays a place has seen: bit `1 << indexingMode` for the kinds of IndexingType.h (1 to 13 and the three that are copied on write), and a bit of its own
/// for each typed array. This is not DFGArrayMode (dfg_array_mode.h), which says what a node does with it.
typedef uint32_t ArrayModes;
static inline ArrayModes asArrayModesIgnoringTypedArrays(uint8_t indexingMode) { return UINT32_C(1) << indexingMode; }
#define Int8ArrayMode (UINT32_C(1) << 16)
#define Int16ArrayMode (UINT32_C(1) << 17)
#define Int32ArrayMode (UINT32_C(1) << 18)
#define Uint8ArrayMode (UINT32_C(1) << 19)
#define Uint8ClampedArrayMode (UINT32_C(1) << 20)
#define CopyOnWriteArrayWithInt32ArrayMode (UINT32_C(1) << 21)
#define Float16ArrayMode (UINT32_C(1) << 22)
#define CopyOnWriteArrayWithDoubleArrayMode (UINT32_C(1) << 23)
#define CopyOnWriteArrayWithContiguousArrayMode (UINT32_C(1) << 25)
#define Uint16ArrayMode (UINT32_C(1) << 26)
#define Uint32ArrayMode (UINT32_C(1) << 27)
#define Float32ArrayMode (UINT32_C(1) << 28)
#define Float64ArrayMode (UINT32_C(1) << 29)
#define BigInt64ArrayMode (UINT32_C(1) << 30)
#define BigUint64ArrayMode (UINT32_C(1) << 31)
#define ALL_TYPED_ARRAY_MODES UINT32_C(0xfc5f0000)
#define ALL_COPY_ON_WRITE_ARRAY_MODES UINT32_C(0x02a00000)
#define ALL_WRITABLE_ARRAY_ARRAY_MODES UINT32_C(0x00002aaa)
#define ALL_ARRAY_ARRAY_MODES (ALL_WRITABLE_ARRAY_ARRAY_MODES | ALL_COPY_ON_WRITE_ARRAY_MODES)
#define ALL_NON_ARRAY_ARRAY_MODES (UINT32_C(0x00001551) | ALL_TYPED_ARRAY_MODES)
#define ALL_ARRAY_MODES (ALL_NON_ARRAY_ARRAY_MODES | ALL_ARRAY_ARRAY_MODES)
ArrayModes arrayModesFromStructure(const Structure *structure);
enum {
    ArrayProfileFlag_MayStoreHole = 1 << 0, ArrayProfileFlag_OutOfBounds = 1 << 1, ArrayProfileFlag_MayBeLargeTypedArray = 1 << 2, ArrayProfileFlag_MayInterceptIndexedAccesses = 1 << 3,
    ArrayProfileFlag_UsesNonOriginalArrayStructures = 1 << 4, ArrayProfileFlag_MayBeResizableOrGrowableSharedTypedArray = 1 << 5, ArrayProfileFlag_DidPerformFirstRunPruning = 1 << 6,
    ArrayProfileFlag_MayBeRegExpMatchesArray = 1 << 7, ArrayProfileFlag_MayBeFrozenCopyOnWrite = 1 << 8,
};
typedef struct ArrayProfile { StructureID lastSeenStructureID, speculationFailureStructureID; uint32_t arrayProfileFlags; ArrayModes observedArrayModes; } ArrayProfile;
_Static_assert(sizeof(ArrayProfile) == 16, "as in JavaScriptCore");
typedef struct UnlinkedArrayProfile { _Atomic ArrayModes observedArrayModes; _Atomic uint32_t arrayProfileFlags; } UnlinkedArrayProfile;
void UnlinkedArrayProfile_update(UnlinkedArrayProfile *u, ArrayProfile *p);
/// mergeArrayModes() and arrayModesAlreadyChecked() are in dfg_array_mode.h.
static inline bool arrayModesAreClearOrTop(ArrayModes modes) { return !modes || modes == ALL_ARRAY_MODES; }
/// `shape` is one of IndexingType.h: lists and others of that shape, and those that are copied on write.
static inline bool arrayModesIncludeIgnoringTypedArrays(ArrayModes modes, uint8_t shape)
{
    ArrayModes wanted = asArrayModesIgnoringTypedArrays(shape) | asArrayModesIgnoringTypedArrays(IsArray | shape);
    if (shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape)
        wanted |= asArrayModesIgnoringTypedArrays(IsArray | shape | CopyOnWrite);
    return modes & wanted;
}
static inline bool shouldUseSlowPutArrayStorage(ArrayModes modes) { return arrayModesIncludeIgnoringTypedArrays(modes, SlowPutArrayStorageShape); }
static inline bool shouldUseFastArrayStorage(ArrayModes modes) { return arrayModesIncludeIgnoringTypedArrays(modes, ArrayStorageShape); }
static inline bool shouldUseContiguous(ArrayModes modes) { return arrayModesIncludeIgnoringTypedArrays(modes, ContiguousShape); }
static inline bool shouldUseDouble(ArrayModes modes) { return arrayModesIncludeIgnoringTypedArrays(modes, DoubleShape); }
static inline bool shouldUseInt32(ArrayModes modes) { return arrayModesIncludeIgnoringTypedArrays(modes, Int32Shape); }
static inline bool hasSeenArray(ArrayModes modes) { return modes & ALL_ARRAY_ARRAY_MODES; }
static inline bool hasSeenNonArray(ArrayModes modes) { return modes & ALL_NON_ARRAY_ARRAY_MODES; }
static inline bool hasSeenWritableArray(ArrayModes modes) { return modes & ALL_WRITABLE_ARRAY_ARRAY_MODES; }
static inline bool hasSeenCopyOnWriteArray(ArrayModes modes) { return modes & ALL_COPY_ON_WRITE_ARRAY_MODES; }
/// The three that a compiler thread may ask, and the one that sets a flag.
static inline ArrayModes ArrayProfile_observedArrayModes(const ArrayProfile *p) { return __atomic_load_n(&p->observedArrayModes, __ATOMIC_RELAXED); }
static inline bool ArrayProfile_hasFlag(const ArrayProfile *p, uint32_t flag) { return __atomic_load_n(&p->arrayProfileFlags, __ATOMIC_RELAXED) & flag; }
static inline bool ArrayProfile_usesOriginalArrayStructures(const ArrayProfile *p) { return !ArrayProfile_hasFlag(p, ArrayProfileFlag_UsesNonOriginalArrayStructures); }
static inline void ArrayProfile_setFlag(ArrayProfile *p, uint32_t flag) { __atomic_store_n(&p->arrayProfileFlags, __atomic_load_n(&p->arrayProfileFlags, __ATOMIC_RELAXED) | flag, __ATOMIC_RELAXED); }
static inline void ArrayProfile_observeStructureID(ArrayProfile *p, StructureID id) { __atomic_store_n(&p->lastSeenStructureID, id, __ATOMIC_RELAXED); }
static inline void ArrayProfile_observeArrayMode(ArrayProfile *p, ArrayModes modes) { __atomic_store_n(&p->observedArrayModes, ArrayProfile_observedArrayModes(p) | modes, __ATOMIC_RELAXED); }
void ArrayProfile_observeIndexedRead(ArrayProfile *p, JSCell *cell, uint32_t index);
/// Adds the modes of the last structure, notes whether that structure intercepts or is not one of the realm's own, empties lastSeenStructureID. The first time modes that only the
/// very first run saw are taken back (DidPerformFirstRunPruning).
void ArrayProfile_computeUpdatedPrediction(ArrayProfile *p, CodeBlock *code);

/// BinaryArithProfile and UnaryArithProfile: ObservedResults in bits 0 to 5, then three bits of ObservedType for the RIGHT side and three for the left one. With one operand its kind is
/// in bits 6 to 8.
typedef uint16_t ArithProfile;
enum {
    ObservedResults_NonNegZeroDouble = 1 << 0, ObservedResults_NegZeroDouble = 1 << 1, ObservedResults_NonNumeric = 1 << 2, ObservedResults_Int32Overflow = 1 << 3,
    ObservedResults_Int52Overflow = 1 << 4, ObservedResults_HeapBigInt = 1 << 5, ArithProfile_argObservedTypeShift = 6, ArithProfile_rhsObservedTypeShift = 6, ArithProfile_lhsObservedTypeShift = 9,
};
enum { ObservedType_TypeInt32 = 1, ObservedType_TypeNumber = 2, ObservedType_TypeNonNumber = 4 };
void ArithProfile_observeResult(ArithProfile *p, JSValue v), ArithProfile_observeLHSAndRHS(ArithProfile *p, JSValue lhs, JSValue rhs);
void ArithProfile_observeLHS(ArithProfile *p, JSValue lhs), ArithProfile_observeArg(ArithProfile *p, JSValue arg);
/// A number whose absolute value is 2^51 or more, except for -2^51; NaN too.
bool ObservedResults_isInt52Overflow(double value);
static inline uint32_t ArithProfile_bits(const ArithProfile *p) { return __atomic_load_n(p, __ATOMIC_RELAXED); }
/// One or more of ObservedResults_*.
static inline bool ArithProfile_didObserve(const ArithProfile *p, uint32_t results) { return ArithProfile_bits(p) & results; }
static inline bool ArithProfile_didObserveNonInt32(const ArithProfile *p) { return ArithProfile_didObserve(p, ObservedResults_NonNegZeroDouble | ObservedResults_NegZeroDouble | ObservedResults_NonNumeric | ObservedResults_HeapBigInt); }
static inline bool ArithProfile_didObserveDouble(const ArithProfile *p) { return ArithProfile_didObserve(p, ObservedResults_NonNegZeroDouble | ObservedResults_NegZeroDouble); }
static inline void ArithProfile_setObserved(ArithProfile *p, uint32_t results) { __atomic_store_n(p, (ArithProfile)(ArithProfile_bits(p) | results), __ATOMIC_RELAXED); }
/// ObservedType_* of a side.
static inline uint32_t ArithProfile_lhsObservedType(const ArithProfile *p) { return ArithProfile_bits(p) >> ArithProfile_lhsObservedTypeShift & 7; }
static inline uint32_t ArithProfile_rhsObservedType(const ArithProfile *p) { return ArithProfile_bits(p) >> ArithProfile_rhsObservedTypeShift & 7; }
static inline uint32_t ArithProfile_argObservedType(const ArithProfile *p) { return ArithProfile_bits(p) >> ArithProfile_argObservedTypeShift & 7; }

/// Which kind of array a place makes, learned from the last one that it made. One word (CompactPointerTuple): bits 0 to 47 the last array, 48 to 55 the longest vector seen, at most
/// BASE_CONTIGUOUS_VECTOR_LEN_MAX, 56 to 63 the IndexingType. One store changes all three.
/// A compiler thread calls the two functions with `Concurrently` in the name and nothing else: they read the word and never go through the pointer, because the program may give the list a
/// new butterfly at any time. updateProfile() and the hints without that word belong to the thread of the runtime.
typedef struct ArrayAllocationProfile { uint64_t storage; } ArrayAllocationProfile;
enum { ArrayAllocationProfile_vectorLengthShift = 48, ArrayAllocationProfile_indexingTypeShift = 56 };
static inline JSObject *ArrayAllocationProfile_lastArray(const ArrayAllocationProfile *p) { return (JSObject *)(uintptr_t)(__atomic_load_n(&p->storage, __ATOMIC_RELAXED) & ((UINT64_C(1) << 48) - 1)); }
static inline uint8_t ArrayAllocationProfile_selectIndexingTypeConcurrently(const ArrayAllocationProfile *p) { return (uint8_t)(__atomic_load_n(&p->storage, __ATOMIC_RELAXED) >> 56); }
static inline uint32_t ArrayAllocationProfile_vectorLengthHintConcurrently(const ArrayAllocationProfile *p) { return (uint8_t)(__atomic_load_n(&p->storage, __ATOMIC_RELAXED) >> 48); }
uint8_t ArrayAllocationProfile_selectIndexingType(ArrayAllocationProfile *p);
uint32_t ArrayAllocationProfile_vectorLengthHint(ArrayAllocationProfile *p);
JSObject *ArrayAllocationProfile_updateLastAllocation(ArrayAllocationProfile *p, JSObject *lastArray);
void ArrayAllocationProfile_initializeIndexingMode(ArrayAllocationProfile *p, uint8_t recommendedIndexingMode);
void ArrayAllocationProfile_updateProfile(ArrayAllocationProfile *p);
/// What new_object makes. `allocator` first, as in FunctionRareData.objectAllocationProfile (layout.h), which has a prototype behind it: the same machine code serves both.
/// A reader on another thread reads `structure` and then depends on it; it is written last, behind a fence.
typedef struct ObjectAllocationProfile { LocalAllocator *allocator; Structure *structure; } ObjectAllocationProfile;
/// initializeProfile() for new_object, whose owner is its CodeBlock, and for `new` of a function: there the profile of its FunctionRareData. `inferredInlineCapacity`: names that the parser counted.
void ObjectAllocationProfile_initializeProfile(VM *vm, JSGlobalObject *ctx, ObjectAllocationProfile *p, const JSCell *owner, JSObject *prototype, uint32_t inferredInlineCapacity);
void FunctionRareData_initializeObjectAllocationProfile(VM *vm, JSGlobalObject *ctx, FunctionRareData *rareData, JSObject *prototype, uint32_t inferredInlineCapacity, JSFunction *constructor);
static inline Structure *ObjectAllocationProfile_structure(const ObjectAllocationProfile *p) { return __atomic_load_n(&p->structure, __ATOMIC_ACQUIRE); }
/// InternalFunctionAllocationProfile::createAllocationStructureFromBase(): what `new` of a derived class of a built-in one makes.
Structure *FunctionRareData_createInternalFunctionAllocationStructureFromBase(VM *vm, JSGlobalObject *baseRealm, FunctionRareData *rareData, JSObject *prototype, Structure *base);

/// The metadata of the instructions, by the names in FOR_EACH_BYTECODE_ID.
typedef enum GetByIdMode { GetByIdMode_ProtoLoad, GetByIdMode_Default, GetByIdMode_Unset, GetByIdMode_ArrayLength } GetByIdMode;
/// The cache of the interpreter. For ProtoLoad and Unset the way through the prototypes is watched (LLIntPrototypeLoadAdaptiveStructureWatchpoint), so the structure is the only question.
/// `hitCountForLLIntCaching` counts down from Options.prototypeHitCountForLLIntCaching before a prototype is remembered.
/// `mode` and the count ARE the two highest bytes of `cachedSlot`. An address has zeros there, so the one store of the pointer also sets ProtoLoad and the count 0. A record that is made
/// new, or emptied, has Default.
typedef union GetByIdModeMetadata {
    struct { uint32_t padding1, padding2, padding3; uint16_t padding4; uint8_t mode, hitCountForLLIntCaching; };
    struct { StructureID structureID; PropertyOffset cachedOffset; uint32_t padding1; } defaultMode;
    struct { StructureID structureID; uint32_t padding1, padding2; } unsetMode;
    struct { uint32_t padding1, padding2, padding3; } arrayLengthMode;
    struct { StructureID structureID; PropertyOffset cachedOffset; uint64_t cachedSlot; } protoLoadMode;
} GetByIdModeMetadata;
void GetByIdModeMetadata_initialize(GetByIdModeMetadata *m), GetByIdModeMetadata_clearToDefaultModeWithoutCache(GetByIdModeMetadata *m), GetByIdModeMetadata_setArrayLengthMode(GetByIdModeMetadata *m);
void GetByIdModeMetadata_setUnsetMode(GetByIdModeMetadata *m, const Structure *structure);
void GetByIdModeMetadata_setProtoLoadMode(GetByIdModeMetadata *m, const Structure *structure, PropertyOffset offset, JSObject *cachedSlot);
typedef GetByIdModeMetadata OpGetById_Metadata;
typedef struct OpGetLength_Metadata { GetByIdModeMetadata modeMetadata; ArrayProfile arrayProfile; } OpGetLength_Metadata;
typedef struct OpGetByIdDirect_Metadata { StructureID structureID; PropertyOffset offset; } OpGetByIdDirect_Metadata;
typedef struct OpPutById_Metadata { StructureID oldStructureID; PropertyOffset offset; StructureID newStructureID; bool sawReplace; struct StructureChain *structureChain; } OpPutById_Metadata;
typedef struct OpInstanceof_Metadata { GetByIdModeMetadata hasInstanceModeMetadata, prototypeModeMetadata; } OpInstanceof_Metadata;
typedef struct OpSetPrivateBrand_Metadata { StructureID oldStructureID, newStructureID; JSCell *brand; } OpSetPrivateBrand_Metadata;
typedef struct OpCheckPrivateBrand_Metadata { StructureID structureID; JSCell *brand; } OpCheckPrivateBrand_Metadata;
typedef struct OpPutPrivateName_Metadata { JSCell *property; StructureID oldStructureID; PropertyOffset offset; StructureID newStructureID; } OpPutPrivateName_Metadata;
typedef struct OpGetPrivateName_Metadata { StructureID structureID; PropertyOffset offset; JSCell *property; } OpGetPrivateName_Metadata;
/// call, call_ignore_result, tail_call. The other calls have no ArrayProfile.
typedef struct OpCall_Metadata { CallLinkInfo callLinkInfo; ArrayProfile arrayProfile; } OpCall_Metadata;
typedef struct OpCallVarargs_Metadata { CallLinkInfo callLinkInfo; } OpCallVarargs_Metadata;
/// The callee of the last `new` here, or seenMultipleCalleeObjects (1).
typedef struct CachedCallee_Metadata { JSCell *cachedCallee; } CachedCallee_Metadata;
#define JSCell_seenMultipleCalleeObjects ((JSCell *)(uintptr_t)1)
typedef struct OpSuperConstruct_Metadata { CallLinkInfo callLinkInfo; JSCell *cachedCallee; } OpSuperConstruct_Metadata;
/// 16 bits: the interpreter loads and stores a half word. Only iterator_close_check has a byte, for FastArray to FastString.
enum {
    IterationMode_Generic = 1 << 0, IterationMode_FastArray = 1 << 1, IterationMode_FastMap = 1 << 2, IterationMode_FastSet = 1 << 3, IterationMode_FastString = 1 << 4,
    IterationMode_FastArrayValues = 1 << 5, IterationMode_FastArrayKeys = 1 << 6, IterationMode_FastArrayEntries = 1 << 7, IterationMode_FastMapKeys = 1 << 8,
    IterationMode_FastMapValues = 1 << 9, IterationMode_FastMapEntries = 1 << 10, IterationMode_FastSetValues = 1 << 11, IterationMode_FastSetEntries = 1 << 12,
    IterationMode_FastAsyncGenerator = 1 << 13, IterationMode_AsyncFromSync = 1 << 14, numberOfIterationModes = 15,
    /// A place takes two fast modes at most. A third kind is noted and handled as Generic.
    maxNumberOfFastIterationModes = 2
};
static inline bool canUseFastIterationMode(uint16_t seenModes, uint16_t mode)
{
    uint32_t seenFastModes = seenModes & ~(uint32_t)IterationMode_Generic;
    return (seenFastModes & mode) || __builtin_popcount(seenFastModes) < maxNumberOfFastIterationModes;
}
typedef struct IterationModeMetadata { uint16_t seenModes; } IterationModeMetadata;
typedef struct OpIteratorOpen_Metadata { CallLinkInfo callLinkInfo; GetByIdModeMetadata modeMetadata; ArrayProfile arrayProfile; IterationModeMetadata iterationMetadata; } OpIteratorOpen_Metadata;
typedef struct OpAsyncIteratorOpen_Metadata { CallLinkInfo callLinkInfo; GetByIdModeMetadata modeMetadata; IterationModeMetadata iterationMetadata; } OpAsyncIteratorOpen_Metadata;
typedef struct OpIteratorNext_Metadata { CallLinkInfo callLinkInfo; GetByIdModeMetadata doneModeMetadata, valueModeMetadata; ArrayProfile iterableProfile; IterationModeMetadata iterationMetadata; } OpIteratorNext_Metadata;
typedef struct OpAsyncIteratorNext_Metadata { CallLinkInfo callLinkInfo; IterationModeMetadata iterationMetadata; } OpAsyncIteratorNext_Metadata;
typedef struct OpIteratorCloseCheck_Metadata { uint8_t seenModes; } OpIteratorCloseCheck_Metadata;
typedef struct OpEnumerator_Metadata { ArrayProfile arrayProfile; uint8_t enumeratorMetadata; } OpEnumerator_Metadata;
typedef struct OpNewArrayWithSpecies_Metadata { ArrayAllocationProfile arrayAllocationProfile; ArrayProfile arrayProfile; } OpNewArrayWithSpecies_Metadata;
typedef struct ValueProfileAndVirtualRegister { ValueProfile profile; VirtualRegister operand; } ValueProfileAndVirtualRegister;
typedef struct OpCatch_Metadata { struct ValueProfileAndVirtualRegisterBuffer { uint32_t size; ValueProfileAndVirtualRegister data[]; } *_Atomic buffer; } OpCatch_Metadata;
typedef struct ValueProfileAndVirtualRegisterBuffer ValueProfileAndVirtualRegisterBuffer;
/// Everything zero but `size`. The registers are written before `buffer` is, and that store is a release. The table frees the buffer when it dies.
ValueProfileAndVirtualRegisterBuffer *ValueProfileAndVirtualRegisterBuffer_create(uint32_t size);
void ValueProfileAndVirtualRegisterBuffer_destroy(ValueProfileAndVirtualRegisterBuffer *buffer);
typedef enum ResolveType {
    GlobalProperty, GlobalVar, GlobalLexicalVar, ClosureVar, ResolvedClosureVar, ModuleVar, GlobalPropertyWithVarInjectionChecks, GlobalVarWithVarInjectionChecks,
    GlobalLexicalVarWithVarInjectionChecks, ClosureVarWithVarInjectionChecks, UnresolvedProperty, UnresolvedPropertyWithVarInjectionChecks, Dynamic
} ResolveType;
typedef enum InitializationMode { InitializationMode_Initialization, InitializationMode_ConstInitialization, InitializationMode_NotInitialization, InitializationMode_ScopedArgumentInitialization } InitializationMode;
/// GetPutInfo: ResolveType in bits 0 to 9, InitializationMode in 10 to 19, ResolveMode in 20 to 29, strict code in bit 30.
typedef uint32_t GetPutInfo;
typedef enum ResolveMode { ThrowIfNotFound, DoNotThrowIfNotFound } ResolveMode;
enum { GetPutInfo_typeBits = 0x3ff, GetPutInfo_initializationShift = 10, GetPutInfo_initializationBits = 0xffc00, GetPutInfo_modeShift = 20, GetPutInfo_modeBits = 0x3ff00000, GetPutInfo_isStrictBit = 0x40000000 };
typedef struct OpResolveScope_Metadata {
    /// ResolveType, loaded as 32 bits.
    uint32_t resolveType;
    union { uint32_t localScopeDepth, globalLexicalBindingEpoch; };
    union { JSCell *lexicalEnvironment; SymbolTable *symbolTable; JSScope *constantScope; JSObject *globalLexicalEnvironment, *globalObject; };
} OpResolveScope_Metadata;
/// `operand`: the ScopeOffset, the address of the variable, or the PropertyOffset in the global object.
typedef struct OpGetFromScope_Metadata { GetPutInfo getPutInfo; union { InlineWatchpointSet *watchpointSet; StructureID structureID; }; uintptr_t operand; } OpGetFromScope_Metadata;
typedef OpGetFromScope_Metadata OpPutToScope_Metadata;
typedef enum ToThisStatus { ToThisOK, ToThisConflicted, ToThisClearedByGC } ToThisStatus;
ToThisStatus ToThisStatus_merge(ToThisStatus a, ToThisStatus b);
typedef struct OpToThis_Metadata { StructureID cachedStructureID; uint8_t toThisStatus; } OpToThis_Metadata;
typedef struct OpJneqPtr_Metadata { bool hasJumped; } OpJneqPtr_Metadata;

/// MetadataTable: all records of one CodeBlock in one block of memory. The register metadataTableRegister points at `offsetTable`:
///
///     ValueProfile n .. ValueProfile 1 | LinkingData | offsetTable: 16 bits for each OpcodeID with metadata and one for the end | records, by OpcodeID
///
/// If the end does not fit in 16 bits, all of these are 0 and a table with 32 bits follows. Record `id` of an OpcodeID: table + offset, rounded up to the alignment of its struct, +
/// id * size. Value profile n: n structs below LinkingData.
///
/// The table with 16 bits is rounded up to 4 bytes, the one with 32 bits to 8, and the offsets in the second count the first one too. The first link() uses the block of the
/// UnlinkedMetadataTable itself (isLinked), a later one copies the offsets. Neither profiles nor records are cleared before link().
typedef uint16_t MetadataTable;
typedef struct MetadataTableLinkingData { struct UnlinkedMetadataTable *unlinkedMetadata; _Atomic uint32_t refCount; } MetadataTableLinkingData;
typedef struct UnlinkedMetadataTable {
    _Atomic uint32_t refCount;
    bool hasMetadata, isFinalized, isLinked, is32Bit;
    /// link() was here: rawBuffer has the value profiles and the records, until then the offsets alone. JavaScriptCore makes this table at the first call, our parser for each function that it reads.
    bool hasRecords;
    /// TriState, at the beginning Indeterminate. True: this text got to DFG before, half the first threshold. False: it did not, four times. Indeterminate: the threshold as it is.
    uint8_t didOptimize;
    uint32_t numValueProfiles;
    /// Until finalize() a count for each OpcodeID, 32 bits each. Then the block of the table, from its last value profile on.
    uint8_t *rawBuffer;
} UnlinkedMetadataTable;
/// With one reference; NULL without memory. empty(): for a text without metadata, finalized already.
UnlinkedMetadataTable *UnlinkedMetadataTable_create(void), *UnlinkedMetadataTable_empty(void);
void UnlinkedMetadataTable_ref(UnlinkedMetadataTable *m), UnlinkedMetadataTable_deref(UnlinkedMetadataTable *m);
/// Before finalize(): how many records an OpcodeID has.
uint32_t UnlinkedMetadataTable_numEntries(const UnlinkedMetadataTable *m, OpcodeID opcode);
/// What the collector is told: the offsets belong to the UnlinkedCodeBlock, all else to the CodeBlock.
size_t UnlinkedMetadataTable_sizeInBytesForGC(const UnlinkedMetadataTable *m), MetadataTable_sizeInBytesForGC(const MetadataTable *t);
uint32_t UnlinkedMetadataTable_addEntry(UnlinkedMetadataTable *m, OpcodeID opcode);
uint32_t UnlinkedMetadataTable_addValueProfile(UnlinkedMetadataTable *m);
/// Turns the counts into offsets. False, and the table is empty: no room in 32 bits, or no memory.
bool UnlinkedMetadataTable_finalize(UnlinkedMetadataTable *m);
/// A new table with everything zero and one reference. NULL if `hasMetadata` is false, or without memory. Then, for each instruction, MetadataTable_initializeRecord().
MetadataTable *UnlinkedMetadataTable_link(UnlinkedMetadataTable *m);
/// The constructor of Op::Metadata: Default in each GetByIdModeMetadata, ArrayWithUndecided in each ArrayAllocationProfile, getPutInfo and operand of get_from_scope and put_to_scope. All else
/// stays zero; a CallLinkInfo is CallLinkInfo_initialize()'s. An instruction without metadata: nothing.
void MetadataTable_initializeRecord(MetadataTable *t, const JSInstruction *i);
void MetadataTable_ref(MetadataTable *t), MetadataTable_deref(MetadataTable *t);
void *MetadataTable_get(MetadataTable *t, OpcodeID opcode, uint32_t metadataID);
/// forEach<Op>(): the first record and how many there are.
void *MetadataTable_records(MetadataTable *t, OpcodeID opcode, uint32_t *count);
static inline MetadataTableLinkingData *MetadataTable_linkingData(const MetadataTable *t) { return (MetadataTableLinkingData *)(uintptr_t)t - 1; }
static inline UnlinkedMetadataTable *MetadataTable_unlinkedMetadata(const MetadataTable *t) { return MetadataTable_linkingData(t)->unlinkedMetadata; }
static inline uint32_t MetadataTable_numValueProfiles(const MetadataTable *t) { return MetadataTable_unlinkedMetadata(t)->numValueProfiles; }
/// Each CallLinkInfo of the table, in the order of the records.
void MetadataTable_forEachCallLinkInfo(MetadataTable *t, void (*each)(void *opaque, CallLinkInfo *info), void *opaque);
uint32_t MetadataTable_offsetInTable(const UnlinkedMetadataTable *m, OpcodeID opcode, uint32_t metadataID);
static inline ValueProfile *MetadataTable_valueProfileForOffset(MetadataTable *t, uint32_t profileOffset)
{
    return (ValueProfile *)(void *)((char *)t - sizeof(MetadataTableLinkingData)) - profileOffset;
}
static inline int32_t valueProfileOffsetFor(uint32_t profileOffset) { int64_t bytes = sizeof(MetadataTableLinkingData) + (int64_t)profileOffset * sizeof(ValueProfile); if (bytes > -(int64_t)INT32_MIN) __builtin_trap(); return (int32_t)-bytes; }
#endif
