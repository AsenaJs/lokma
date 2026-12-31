/// The independent check of the layouts and numbers that machine code relies on. Every number on the right was read in JavaScriptCore at 84806acd06f6 or worked out from the order of its fields,
/// and none was taken from our headers. A number that changes here changes a contract. See README.md for the checks and LICENSE-JavaScriptCore.md for the BSD notices.
#include "frame.h"
#include "assembler.h"
#define IS(what, number) static_assert((what) == (number), #what)
#define AT(type, field, number) static_assert(offsetof(type, field) == (number), #type "." #field)

IS(CellType, 0); IS(StructureType, 1); IS(StringType, 2); IS(HeapBigIntType, 3); IS(SymbolType, 4); IS(GetterSetterType, 5); IS(CustomGetterSetterType, 6); IS(APIValueWrapperType, 7);
IS(NativeExecutableType, 8); IS(FunctionExecutableType, 12); IS(UnlinkedFunctionExecutableType, 13); IS(CodeBlockType, 18); IS(JSCellButterflyType, 19); IS(JSSlimPromiseReactionType, 21);
IS(JSFullPromiseReactionType, 22); IS(SentinelType, 32); IS(ObjectType, 34); IS(FinalObjectType, 35); IS(JSCalleeType, 36); IS(JSFunctionType, 37); IS(InternalFunctionType, 39);
IS(NullSetterFunctionType, 40); IS(BooleanObjectType, 41); IS(NumberObjectType, 42); IS(ErrorInstanceType, 43); IS(GlobalProxyType, 44); IS(DirectArgumentsType, 45); IS(ScopedArgumentsType, 46);
IS(ClonedArgumentsType, 47); IS(ArrayType, 48); IS(DerivedArrayType, 49); IS(ArrayBufferType, 50); IS(Int8ArrayType, 51); IS(BigUint64ArrayType, 62); IS(DataViewType, 63);
IS(GlobalObjectType, 64); IS(WithScopeType, 69); IS(ModuleNamespaceObjectType, 72); IS(RegExpObjectType, 74); IS(JSDateType, 75); IS(ProxyObjectType, 76); IS(JSGeneratorType, 77);
IS(JSAsyncFunctionGeneratorType, 78); IS(JSAsyncGeneratorType, 79); IS(JSArrayIteratorType, 80); IS(JSAsyncFromSyncIteratorType, 88); IS(JSPromiseType, 89); IS(JSMapType, 90);
IS(JSSetType, 91); IS(JSWeakMapType, 92); IS(JSWeakSetType, 93); IS(StringObjectType, 100); IS(DerivedStringObjectType, 101); IS(LastJSCObjectType, 101); IS(MaxJSType, 255);

IS(MasqueradesAsUndefined, 0x1); IS(OverridesGetCallData, 0x2); IS(ImplementsDefaultHasInstance, 0x4); IS(OverridesGetOwnPropertySlot, 0x8); IS(OverridesGetPrototype, 0x10);
IS(HasStaticPropertyTable, 0x20); IS(TypeInfoPerCellBit, 0x80); IS(ImplementsHasInstance, 0x100); IS(StructureIsImmortal, 0x20000); IS(OverridesPut, 0x40000);
IS(GetOwnPropertySlotMayBeWrongAboutDontEnum, 0x100000); IS(OverridesIsExtensible, 0x200000);

IS(ValueNull, 0x2); IS(ValueDeleted, 0x4); IS(ValueFalse, 0x6); IS(ValueTrue, 0x7); IS(ValueUndefined, 0xa); IS(ValueException, 0xe); IS(NumberTag, 0xfffe000000000000);
IS(NotCellMask, 0xfffe000000000003); IS(DoubleEncodeOffset, 0x2000000000000);
AT(JSCell, structureID, 0); AT(JSCell, indexingTypeAndMisc, 4); AT(JSCell, type, 5); AT(JSCell, flags, 6); AT(JSCell, cellState, 7);

IS(ReadOnly, 2); IS(DontEnum, 4); IS(DontDelete, 8); IS(Accessor, 16); IS(CustomAccessor, 32); IS(CustomValue, 64);
IS(Structure_isWatchingReplacement, 0x20); IS(Structure_definitelyNonThenableStateShift, 8); IS(Structure_prototypeReflattenCountShift, 10); IS(Structure_grewPastTransitionLimitThroughPutById, 0x1000);
IS(Structure_transitionKindShift, 13); IS(Structure_isQuickPropertyAccessAllowedForEnumeration, 0x40000); IS(Structure_hasUnderscoreProtoPropertyExcludingOriginalProto, 0x10000000);
IS(Structure_hasNonConfigurableReadOnlyOrGetterSetterProperties, 0x40000000); IS(AddIndexedAccessors, 11); IS(BecomePrototype, 15); IS(SetBrand, 17);

IS(FastTypedArray, 0b00010000); IS(OversizeTypedArray, 0b00110000); IS(WastefulTypedArray, 0b01011000); IS(GrowableSharedWastefulTypedArray, 0b01011010);
IS(GrowableSharedAutoLengthWastefulTypedArray, 0b01011011); IS(ResizableNonSharedWastefulTypedArray, 0b01011100); IS(ResizableNonSharedAutoLengthWastefulTypedArray, 0b01011101);
IS(DataViewMode, 0b10001000); IS(GrowableSharedDataViewMode, 0b10001010); IS(GrowableSharedAutoLengthDataViewMode, 0b10001011); IS(ResizableNonSharedDataViewMode, 0b10001100);
IS(ResizableNonSharedAutoLengthDataViewMode, 0b10001101);
AT(JSArrayBufferView, vector, 16); AT(JSArrayBufferView, length, 24); AT(JSArrayBufferView, byteOffset, 32); AT(JSArrayBufferView, mode, 40); AT(JSDataView, buffer, 48);

AT(DirectArguments, modifiedArgumentsDescriptor, 16); AT(DirectArguments, callee, 24); AT(DirectArguments, length, 32); AT(DirectArguments, minCapacity, 36);
AT(DirectArguments, mappedArguments, 40); AT(DirectArguments, storage, 48);
AT(ScopedArguments, modifiedArgumentsDescriptor, 16); AT(ScopedArguments, overrodeThings, 24); AT(ScopedArguments, totalLength, 28); AT(ScopedArguments, callee, 32);
AT(ScopedArguments, table, 40); AT(ScopedArguments, scope, 48); AT(ScopedArguments, storage, 56);
AT(StringImpl, length, 4); AT(StringImpl, data, 8); AT(StringImpl, hashAndFlags, 16); AT(JSRopeString, length, 16); AT(JSRopeString, fiber1Lower, 20); AT(JSRopeString, fiber1Upper, 24);
AT(JSRopeString, fiber2Lower, 26); AT(JSRopeString, fiber2Upper, 28);
AT(WeakImpl, jsValue, 0); AT(WeakImpl, weakHandleOwner, 8); AT(WeakImpl, context, 16); AT(JSWeakMap, buffer, 16); AT(JSWeakMap, capacity, 24); AT(JSWeakMap, inlineStorage, 40);
IS(sizeof(JSWeakMap), 104); IS(sizeof(JSWeakSet), 72);
AT(JSPromise, packed, 16); AT(JSPromise, slot, 24); IS(sizeof(JSPromiseReaction), 24); IS(sizeof(JSSlimPromiseReaction), 32); IS(sizeof(JSFullPromiseReaction), 48);
IS(sizeof(JSBoundFunction), 96); AT(JSBoundFunction, targetFunction, 32); AT(JSBoundFunction, boundArgs, 48); AT(ProxyObject, handlerTrapsOffsetsCache, 40); IS(sizeof(ProxyObject), 56);
AT(ArrayStorage, vector, 16); AT(JSCellButterfly, values, 16); IS(sizeof(IndexingHeader), 8); AT(StructureRareData, cachedPropertyNames, 24);
AT(LocalAllocator, freeList, 8); AT(FreeList, intervalStart, 0); AT(FreeList, intervalEnd, 8); AT(FreeList, nextInterval, 16); AT(FreeList, secret, 24); AT(FreeList, cellSize, 36);
IS(largeCutoff, 8032); IS(blockSize, 16384);
AT(CallFrame, returnPC, 8); AT(CallFrame, codeBlock, 16); AT(CallFrame, callee, 24); AT(CallFrame, argumentCountIncludingThis, 32); AT(CallFrame, callSiteIndex, 36);
AT(CallFrame, thisArgument, 40); AT(CallFrame, arguments, 48);
IS(NeedTermination, 2); IS(NeedStopTheWorld, 16); IS(NeedExceptionHandling, 32); IS(sizeof(ExceptionOperationVoidResult), 8);
IS(JSAsyncGenerator_DrainingQueue, -3); IS(JSAsyncFunctionGenerator_numberOfInternalFields, 4); IS(JSPromise_inlineReactionAsyncContextFlag, 0x4000);
#if defined(__x86_64__) || defined(_M_X64)
IS(argumentGPR0, 7); IS(regT1, 6); IS(metadataTableRegister, 12); IS(jitDataRegister, 13); IS(numberTagRegister, 14); IS(notCellMaskRegister, 15); IS(handlerGPR, 0);
IS(sizeof(VMEntryRecord), 72);
#else
IS(metadataTableRegister, 25); IS(jitDataRegister, 26); IS(numberTagRegister, 27); IS(notCellMaskRegister, 28); IS(handlerGPR, 9); IS(sizeof(VMEntryRecord), 176);
#endif
