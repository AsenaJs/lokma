/// Layout and opcode checks for the JavaScriptCore port. See README.md and LICENSE-JavaScriptCore.md for the BSD sources of the tables.
#include "baseline.h"
#include "executable.h"
#define X(n) ((n) + 1)
#include "error_type.h"
_Static_assert(X(ErrorType_SuppressedError) == ErrorType_OutOfMemoryError, "error type extension");
#undef X

#define SAME(a, b) _Static_assert((a) == (b), #a)

SAME(sizeof(StructureID), 4);
SAME(sizeof(GetByIdModeMetadata), 16);
SAME(offsetof(GetByIdModeMetadata, defaultMode.structureID), 0);
SAME(offsetof(GetByIdModeMetadata, defaultMode.cachedOffset), 4);
SAME(offsetof(GetByIdModeMetadata, protoLoadMode.cachedOffset), 4);
SAME(offsetof(GetByIdModeMetadata, protoLoadMode.cachedSlot), 8);
SAME(offsetof(GetByIdModeMetadata, mode), 14);
SAME(offsetof(GetByIdModeMetadata, hitCountForLLIntCaching), 15);
SAME(GetByIdMode_ProtoLoad, 0);
SAME(GetByIdMode_Default, 1);
SAME(GetByIdMode_Unset, 2);
SAME(GetByIdMode_ArrayLength, 3);

SAME(sizeof(IterationModeMetadata), 2);
SAME(IterationMode_FastString, 0x10);
SAME(IterationMode_FastArrayValues, 0x20);
SAME(IterationMode_FastArrayEntries, 0x80);
SAME(IterationMode_FastMapEntries, 0x400);
SAME(IterationMode_FastSetEntries, 0x1000);
SAME(IterationMode_FastAsyncGenerator, 0x2000);
SAME(IterationMode_AsyncFromSync, 0x4000);
SAME(sizeof(OpIteratorCloseCheck_Metadata), 1);

SAME(ArithProfile_rhsObservedTypeShift, 6);
SAME(ArithProfile_lhsObservedTypeShift, 9);
SAME(ObservedType_TypeInt32 << ArithProfile_lhsObservedTypeShift | ObservedType_TypeNumber << ArithProfile_rhsObservedTypeShift, 0x280);
SAME(ObservedResults_HeapBigInt, 0x20);

SAME(Float16ArrayMode, 0x400000u);
SAME(CopyOnWriteArrayWithInt32ArrayMode, 0x200000u);
SAME(CopyOnWriteArrayWithDoubleArrayMode, 0x800000u);
SAME(CopyOnWriteArrayWithContiguousArrayMode, 0x2000000u);
SAME(ALL_TYPED_ARRAY_MODES, Int8ArrayMode | Int16ArrayMode | Int32ArrayMode | Uint8ArrayMode | Uint8ClampedArrayMode | Float16ArrayMode | Uint16ArrayMode | Uint32ArrayMode | Float32ArrayMode | Float64ArrayMode | BigInt64ArrayMode | BigUint64ArrayMode);
SAME(ALL_ARRAY_MODES, 0xfeff3ffbu);

SAME(sizeof(ArrayProfile), 16);
SAME(offsetof(ArrayProfile, speculationFailureStructureID), 4);
SAME(offsetof(ArrayProfile, arrayProfileFlags), 8);
SAME(offsetof(ArrayProfile, observedArrayModes), 12);
SAME(ArrayProfileFlag_MayBeFrozenCopyOnWrite, 0x100);
SAME(sizeof(ArrayAllocationProfile), 8);
SAME(sizeof(ObjectAllocationProfile), 16);
SAME(offsetof(ObjectAllocationProfile, allocator), 0);
SAME(offsetof(ObjectAllocationProfile, structure), 8);
SAME(offsetof(FunctionRareData, objectAllocationProfile.structure) - offsetof(FunctionRareData, objectAllocationProfile.allocator), 8);
SAME(sizeof(ValueProfile), 16);
SAME(sizeof(ArgumentValueProfile), 24);
SAME(sizeof(ValueProfileAndVirtualRegister), 24);
SAME(offsetof(struct ValueProfileAndVirtualRegisterBuffer, data), 8);
SAME(sizeof(MetadataTableLinkingData), 16);

SAME(offsetof(OpPutById_Metadata, offset), 4);
SAME(offsetof(OpPutById_Metadata, newStructureID), 8);
SAME(offsetof(OpPutById_Metadata, sawReplace), 12);
SAME(offsetof(OpPutById_Metadata, structureChain), 16);
SAME(offsetof(OpResolveScope_Metadata, localScopeDepth), 4);
SAME(offsetof(OpResolveScope_Metadata, lexicalEnvironment), 8);
SAME(sizeof(((OpResolveScope_Metadata *)0)->resolveType), 4);
SAME(offsetof(OpGetFromScope_Metadata, watchpointSet), 8);
SAME(offsetof(OpGetFromScope_Metadata, operand), 16);
SAME(sizeof(OpCall_Metadata) - sizeof(OpCallVarargs_Metadata), 16);

SAME(GetPutInfo_typeBits, 0x3ff);
SAME(GetPutInfo_initializationBits, 0x3ff << 10);
SAME(GetPutInfo_modeBits, 0x3ff << 20);
SAME(GetPutInfo_isStrictBit, 1 << 30);
SAME(Dynamic, 12);

SAME(op_tail_call_varargs, 0);
SAME(op_instanceof, 8);
SAME(numberOfBytecodesWithCheckpoints, 9);
SAME(op_wide16, op_nop + 1);
SAME(op_wide32, op_nop + 2);
SAME(numOpcodeIDs, 188);
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) SAME((checkpoints) != 0, op_##name < numberOfBytecodesWithCheckpoints);
FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE
typedef struct { char bytes[4096]; } none;
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) SAME(sizeof(metadata) != 4096, op_##name < numberOfBytecodesWithMetadata); SAME(op_##name >= numberOfBytecodesWithMetadata || _Alignof(metadata) <= 8, true);
FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE

SAME(sizeof(CallSlot), 32);
SAME(offsetof(CallSlot, target), 16);
SAME(offsetof(CallSlot, codeBlock), 24);
SAME(CallSiteType_MicrotaskCall, 4);
SAME(sizeof(InferredValue), 8);
SAME(IsInvalidated, 2);

SAME(offsetof(InlineCacheHandler, structureID), 4);
SAME(offsetof(InlineCacheHandler, next), 8);
SAME(offsetof(InlineCacheHandler, callTarget), 16);
SAME(offsetof(InlineCacheHandler, jumpTarget), 24);
SAME(offsetof(InlineCacheHandler, encodedOffset), 32);
SAME(offsetof(InlineCacheHandler, uid), 40);
SAME(offsetof(InlineCacheHandler, u.s2.polyProtoAccessChainEnd) - offsetof(InlineCacheHandler, u), 16);
SAME(offsetof(InlineCacheHandlerWithJSCall, callLinkInfo), sizeof(InlineCacheHandler));
SAME(sizeof(MegamorphicLoadEntry), 24);

SAME(offsetof(ExecutionCounter, totalCount), 4);
SAME(offsetof(ExecutionCounter, activeThreshold), 8);
SAME(offsetof(BaselineJITData, stackOffset), 8);
SAME(offsetof(BaselineJITData, executeCounter), 16);
SAME(offsetof(CodeBlock, metadata) - offsetof(CodeBlock, jitData), 8);
SAME(JITType_FTLJIT, 5);
SAME(DataFormatJS, 16);
SAME(DataFormatDead, 33);
SAME(DontKnow, 17);
SAME(ExitKind_UnexpectedResizableArrayBufferView, 31);
SAME(maxNumCheckpointTmps, 4);
SAME(numberOfAccessTypes, 30);

SAME(operationDateNow_exception, ExceptionPlace_InVM);
SAME(operationSetupForwardArgumentsFrame_exception, ExceptionPlace_InSecond);
SAME(operationOptimize_exception, ExceptionPlace_InVM);
#if defined(__x86_64__) || defined(_M_X64)
SAME(operationArithAbs_exception, ExceptionPlace_InFirst);
#else
SAME(operationArithAbs_exception, ExceptionPlace_InVM);
#endif
