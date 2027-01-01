/// Border of block 1: the pieces of code of inline caches that are made once and shared (CommonJITThunkID of jit/JITThunks.h, two-clause BSD; the names are those). thunks.h of block 5
/// takes the list and has the table. A generator writes one handler: comparison with InlineCacheHandler, access, return, or a jump to the next one.
///
/// Left out: handlers "ViaGlobalProxy", because quickjs-ng has no object in front of the global object; the getter `exports` of WebAssembly, which quickjs-ng has as an ordinary getter.
#ifndef LOKMA_IC_THUNKS_H
#define LOKMA_IC_THUNKS_H
/// Three lists, in the order of CommonJITThunkID. A handler of the process holds no address of a runtime. Those of a runtime allocate, call into C with its address or ask its MegamorphicCache.
#define INLINE_CACHE_SHARED_EAGER_THUNKS(X) \
    X(GetByIdLoadOwnPropertyHandler, getByIdLoadOwnPropertyHandler) X(GetByIdLoadPrototypePropertyHandler, getByIdLoadPrototypePropertyHandler) \
    X(GetByIdMissHandler, getByIdMissHandler) X(GetByIdGetterHandler, getByIdGetterHandler) X(GetByIdProxyObjectLoadHandler, getByIdProxyObjectLoadHandler) \
    X(GetByIdModuleNamespaceLoadHandler, getByIdModuleNamespaceLoadHandler) X(PutByIdReplaceHandler, putByIdReplaceHandler) \
    X(PutByIdStrictSetterHandler, putByIdStrictSetterHandler) X(PutByIdSloppySetterHandler, putByIdSloppySetterHandler) X(InByIdHitHandler, inByIdHitHandler) \
    X(InByIdMissHandler, inByIdMissHandler) X(DeleteByIdDeleteHandler, deleteByIdDeleteHandler) X(DeleteByIdDeleteNonConfigurableHandler, deleteByIdDeleteNonConfigurableHandler) \
    X(DeleteByIdDeleteMissHandler, deleteByIdDeleteMissHandler) X(InstanceOfHitHandler, instanceOfHitHandler) X(InstanceOfMissHandler, instanceOfMissHandler) \
    X(GetByValWithStringLoadOwnPropertyHandler, getByValWithStringLoadOwnPropertyHandler) \
    X(GetByValWithStringLoadPrototypePropertyHandler, getByValWithStringLoadPrototypePropertyHandler) X(GetByValWithStringMissHandler, getByValWithStringMissHandler) \
    X(GetByValWithStringGetterHandler, getByValWithStringGetterHandler) X(GetByValWithSymbolLoadOwnPropertyHandler, getByValWithSymbolLoadOwnPropertyHandler) \
    X(GetByValWithSymbolLoadPrototypePropertyHandler, getByValWithSymbolLoadPrototypePropertyHandler) X(GetByValWithSymbolMissHandler, getByValWithSymbolMissHandler) \
    X(GetByValWithSymbolGetterHandler, getByValWithSymbolGetterHandler) X(PutByValWithStringReplaceHandler, putByValWithStringReplaceHandler) \
    X(PutByValWithStringStrictSetterHandler, putByValWithStringStrictSetterHandler) X(PutByValWithStringSloppySetterHandler, putByValWithStringSloppySetterHandler) \
    X(PutByValWithSymbolReplaceHandler, putByValWithSymbolReplaceHandler) X(PutByValWithSymbolStrictSetterHandler, putByValWithSymbolStrictSetterHandler) \
    X(PutByValWithSymbolSloppySetterHandler, putByValWithSymbolSloppySetterHandler) X(InByValWithStringHitHandler, inByValWithStringHitHandler) \
    X(InByValWithStringMissHandler, inByValWithStringMissHandler) X(InByValWithSymbolHitHandler, inByValWithSymbolHitHandler) \
    X(InByValWithSymbolMissHandler, inByValWithSymbolMissHandler) X(DeleteByValWithStringDeleteHandler, deleteByValWithStringDeleteHandler) \
    X(DeleteByValWithStringDeleteNonConfigurableHandler, deleteByValWithStringDeleteNonConfigurableHandler) \
    X(DeleteByValWithStringDeleteMissHandler, deleteByValWithStringDeleteMissHandler) X(DeleteByValWithSymbolDeleteHandler, deleteByValWithSymbolDeleteHandler) \
    X(DeleteByValWithSymbolDeleteNonConfigurableHandler, deleteByValWithSymbolDeleteNonConfigurableHandler) \
    X(DeleteByValWithSymbolDeleteMissHandler, deleteByValWithSymbolDeleteMissHandler) X(CheckPrivateBrandHandler, checkPrivateBrandHandler) \
    X(SetPrivateBrandHandler, setPrivateBrandHandler) X(GetByValWithUndefinedKeyLoadOwnPropertyHandler, getByValWithUndefinedKeyLoadOwnPropertyHandler) \
    X(GetByValWithUndefinedKeyLoadPrototypePropertyHandler, getByValWithUndefinedKeyLoadPrototypePropertyHandler) \
    X(GetByValWithUndefinedKeyMissHandler, getByValWithUndefinedKeyMissHandler) X(GetByValWithNullKeyLoadOwnPropertyHandler, getByValWithNullKeyLoadOwnPropertyHandler) \
    X(GetByValWithNullKeyLoadPrototypePropertyHandler, getByValWithNullKeyLoadPrototypePropertyHandler) X(GetByValWithNullKeyMissHandler, getByValWithNullKeyMissHandler) \
    X(GetByValWithTrueKeyLoadOwnPropertyHandler, getByValWithTrueKeyLoadOwnPropertyHandler) \
    X(GetByValWithTrueKeyLoadPrototypePropertyHandler, getByValWithTrueKeyLoadPrototypePropertyHandler) X(GetByValWithTrueKeyMissHandler, getByValWithTrueKeyMissHandler) \
    X(GetByValWithFalseKeyLoadOwnPropertyHandler, getByValWithFalseKeyLoadOwnPropertyHandler) \
    X(GetByValWithFalseKeyLoadPrototypePropertyHandler, getByValWithFalseKeyLoadPrototypePropertyHandler) X(GetByValWithFalseKeyMissHandler, getByValWithFalseKeyMissHandler) \
    X(PutByValWithUndefinedKeyReplaceHandler, putByValWithUndefinedKeyReplaceHandler) X(PutByValWithNullKeyReplaceHandler, putByValWithNullKeyReplaceHandler) \
    X(PutByValWithTrueKeyReplaceHandler, putByValWithTrueKeyReplaceHandler) X(PutByValWithFalseKeyReplaceHandler, putByValWithFalseKeyReplaceHandler)
#define INLINE_CACHE_SHARED_LAZY_THUNKS(X) \
    X(GetByValIndexedInt32LoadHandler, getByValIndexedInt32LoadHandler) X(GetByValIndexedDoubleLoadHandler, getByValIndexedDoubleLoadHandler) \
    X(GetByValIndexedContiguousLoadHandler, getByValIndexedContiguousLoadHandler) X(GetByValIndexedArrayStorageLoadHandler, getByValIndexedArrayStorageLoadHandler) \
    X(GetByValIndexedScopedArgumentsLoadHandler, getByValIndexedScopedArgumentsLoadHandler) \
    X(GetByValIndexedDirectArgumentsLoadHandler, getByValIndexedDirectArgumentsLoadHandler) X(GetByValIndexedTypedArrayInt8LoadHandler, getByValIndexedTypedArrayInt8LoadHandler) \
    X(GetByValIndexedTypedArrayUint8LoadHandler, getByValIndexedTypedArrayUint8LoadHandler) \
    X(GetByValIndexedTypedArrayUint8ClampedLoadHandler, getByValIndexedTypedArrayUint8ClampedLoadHandler) \
    X(GetByValIndexedTypedArrayInt16LoadHandler, getByValIndexedTypedArrayInt16LoadHandler) \
    X(GetByValIndexedTypedArrayUint16LoadHandler, getByValIndexedTypedArrayUint16LoadHandler) \
    X(GetByValIndexedTypedArrayInt32LoadHandler, getByValIndexedTypedArrayInt32LoadHandler) \
    X(GetByValIndexedTypedArrayUint32LoadHandler, getByValIndexedTypedArrayUint32LoadHandler) \
    X(GetByValIndexedTypedArrayFloat16LoadHandler, getByValIndexedTypedArrayFloat16LoadHandler) \
    X(GetByValIndexedTypedArrayFloat32LoadHandler, getByValIndexedTypedArrayFloat32LoadHandler) \
    X(GetByValIndexedTypedArrayFloat64LoadHandler, getByValIndexedTypedArrayFloat64LoadHandler) \
    X(GetByValIndexedResizableTypedArrayInt8LoadHandler, getByValIndexedResizableTypedArrayInt8LoadHandler) \
    X(GetByValIndexedResizableTypedArrayUint8LoadHandler, getByValIndexedResizableTypedArrayUint8LoadHandler) \
    X(GetByValIndexedResizableTypedArrayUint8ClampedLoadHandler, getByValIndexedResizableTypedArrayUint8ClampedLoadHandler) \
    X(GetByValIndexedResizableTypedArrayInt16LoadHandler, getByValIndexedResizableTypedArrayInt16LoadHandler) \
    X(GetByValIndexedResizableTypedArrayUint16LoadHandler, getByValIndexedResizableTypedArrayUint16LoadHandler) \
    X(GetByValIndexedResizableTypedArrayInt32LoadHandler, getByValIndexedResizableTypedArrayInt32LoadHandler) \
    X(GetByValIndexedResizableTypedArrayUint32LoadHandler, getByValIndexedResizableTypedArrayUint32LoadHandler) \
    X(GetByValIndexedResizableTypedArrayFloat16LoadHandler, getByValIndexedResizableTypedArrayFloat16LoadHandler) \
    X(GetByValIndexedResizableTypedArrayFloat32LoadHandler, getByValIndexedResizableTypedArrayFloat32LoadHandler) \
    X(GetByValIndexedResizableTypedArrayFloat64LoadHandler, getByValIndexedResizableTypedArrayFloat64LoadHandler) \
    X(InByValIndexedInt32InHitHandler, inByValIndexedInt32InHitHandler) X(InByValIndexedDoubleInHitHandler, inByValIndexedDoubleInHitHandler) \
    X(InByValIndexedContiguousInHitHandler, inByValIndexedContiguousInHitHandler) X(InByValIndexedArrayStorageInHitHandler, inByValIndexedArrayStorageInHitHandler) \
    X(InByValIndexedScopedArgumentsInHitHandler, inByValIndexedScopedArgumentsInHitHandler) \
    X(InByValIndexedDirectArgumentsInHitHandler, inByValIndexedDirectArgumentsInHitHandler) X(InByValIndexedStringInHitHandler, inByValIndexedStringInHitHandler) \
    X(InByValIndexedTypedArrayInt8InHandler, inByValIndexedTypedArrayInt8InHandler) X(InByValIndexedTypedArrayUint8InHandler, inByValIndexedTypedArrayUint8InHandler) \
    X(InByValIndexedTypedArrayUint8ClampedInHandler, inByValIndexedTypedArrayUint8ClampedInHandler) \
    X(InByValIndexedTypedArrayInt16InHandler, inByValIndexedTypedArrayInt16InHandler) X(InByValIndexedTypedArrayUint16InHandler, inByValIndexedTypedArrayUint16InHandler) \
    X(InByValIndexedTypedArrayInt32InHandler, inByValIndexedTypedArrayInt32InHandler) X(InByValIndexedTypedArrayUint32InHandler, inByValIndexedTypedArrayUint32InHandler) \
    X(InByValIndexedTypedArrayFloat16InHandler, inByValIndexedTypedArrayFloat16InHandler) X(InByValIndexedTypedArrayFloat32InHandler, inByValIndexedTypedArrayFloat32InHandler) \
    X(InByValIndexedTypedArrayFloat64InHandler, inByValIndexedTypedArrayFloat64InHandler) \
    X(InByValIndexedResizableTypedArrayInt8InHandler, inByValIndexedResizableTypedArrayInt8InHandler) \
    X(InByValIndexedResizableTypedArrayUint8InHandler, inByValIndexedResizableTypedArrayUint8InHandler) \
    X(InByValIndexedResizableTypedArrayUint8ClampedInHandler, inByValIndexedResizableTypedArrayUint8ClampedInHandler) \
    X(InByValIndexedResizableTypedArrayInt16InHandler, inByValIndexedResizableTypedArrayInt16InHandler) \
    X(InByValIndexedResizableTypedArrayUint16InHandler, inByValIndexedResizableTypedArrayUint16InHandler) \
    X(InByValIndexedResizableTypedArrayInt32InHandler, inByValIndexedResizableTypedArrayInt32InHandler) \
    X(InByValIndexedResizableTypedArrayUint32InHandler, inByValIndexedResizableTypedArrayUint32InHandler) \
    X(InByValIndexedResizableTypedArrayFloat16InHandler, inByValIndexedResizableTypedArrayFloat16InHandler) \
    X(InByValIndexedResizableTypedArrayFloat32InHandler, inByValIndexedResizableTypedArrayFloat32InHandler) \
    X(InByValIndexedResizableTypedArrayFloat64InHandler, inByValIndexedResizableTypedArrayFloat64InHandler) X(PutByValIndexedInt32StoreHandler, putByValIndexedInt32StoreHandler) \
    X(PutByValIndexedDoubleStoreHandler, putByValIndexedDoubleStoreHandler) X(PutByValIndexedContiguousStoreHandler, putByValIndexedContiguousStoreHandler) \
    X(PutByValIndexedArrayStorageStoreHandler, putByValIndexedArrayStorageStoreHandler) X(PutByValIndexedTypedArrayInt8StoreHandler, putByValIndexedTypedArrayInt8StoreHandler) \
    X(PutByValIndexedTypedArrayUint8StoreHandler, putByValIndexedTypedArrayUint8StoreHandler) \
    X(PutByValIndexedTypedArrayUint8ClampedStoreHandler, putByValIndexedTypedArrayUint8ClampedStoreHandler) \
    X(PutByValIndexedTypedArrayInt16StoreHandler, putByValIndexedTypedArrayInt16StoreHandler) \
    X(PutByValIndexedTypedArrayUint16StoreHandler, putByValIndexedTypedArrayUint16StoreHandler) \
    X(PutByValIndexedTypedArrayInt32StoreHandler, putByValIndexedTypedArrayInt32StoreHandler) \
    X(PutByValIndexedTypedArrayUint32StoreHandler, putByValIndexedTypedArrayUint32StoreHandler) \
    X(PutByValIndexedTypedArrayFloat16StoreHandler, putByValIndexedTypedArrayFloat16StoreHandler) \
    X(PutByValIndexedTypedArrayFloat32StoreHandler, putByValIndexedTypedArrayFloat32StoreHandler) \
    X(PutByValIndexedTypedArrayFloat64StoreHandler, putByValIndexedTypedArrayFloat64StoreHandler) \
    X(PutByValIndexedResizableTypedArrayInt8StoreHandler, putByValIndexedResizableTypedArrayInt8StoreHandler) \
    X(PutByValIndexedResizableTypedArrayUint8StoreHandler, putByValIndexedResizableTypedArrayUint8StoreHandler) \
    X(PutByValIndexedResizableTypedArrayUint8ClampedStoreHandler, putByValIndexedResizableTypedArrayUint8ClampedStoreHandler) \
    X(PutByValIndexedResizableTypedArrayInt16StoreHandler, putByValIndexedResizableTypedArrayInt16StoreHandler) \
    X(PutByValIndexedResizableTypedArrayUint16StoreHandler, putByValIndexedResizableTypedArrayUint16StoreHandler) \
    X(PutByValIndexedResizableTypedArrayInt32StoreHandler, putByValIndexedResizableTypedArrayInt32StoreHandler) \
    X(PutByValIndexedResizableTypedArrayUint32StoreHandler, putByValIndexedResizableTypedArrayUint32StoreHandler) \
    X(PutByValIndexedResizableTypedArrayFloat16StoreHandler, putByValIndexedResizableTypedArrayFloat16StoreHandler) \
    X(PutByValIndexedResizableTypedArrayFloat32StoreHandler, putByValIndexedResizableTypedArrayFloat32StoreHandler) \
    X(PutByValIndexedResizableTypedArrayFloat64StoreHandler, putByValIndexedResizableTypedArrayFloat64StoreHandler) \
    X(PutByValDirectIndexedTypedArrayInt8StoreHandler, putByValDirectIndexedTypedArrayInt8StoreHandler) \
    X(PutByValDirectIndexedTypedArrayUint8StoreHandler, putByValDirectIndexedTypedArrayUint8StoreHandler) \
    X(PutByValDirectIndexedTypedArrayUint8ClampedStoreHandler, putByValDirectIndexedTypedArrayUint8ClampedStoreHandler) \
    X(PutByValDirectIndexedTypedArrayInt16StoreHandler, putByValDirectIndexedTypedArrayInt16StoreHandler) \
    X(PutByValDirectIndexedTypedArrayUint16StoreHandler, putByValDirectIndexedTypedArrayUint16StoreHandler) \
    X(PutByValDirectIndexedTypedArrayInt32StoreHandler, putByValDirectIndexedTypedArrayInt32StoreHandler) \
    X(PutByValDirectIndexedTypedArrayUint32StoreHandler, putByValDirectIndexedTypedArrayUint32StoreHandler) \
    X(PutByValDirectIndexedTypedArrayFloat16StoreHandler, putByValDirectIndexedTypedArrayFloat16StoreHandler) \
    X(PutByValDirectIndexedTypedArrayFloat32StoreHandler, putByValDirectIndexedTypedArrayFloat32StoreHandler) \
    X(PutByValDirectIndexedTypedArrayFloat64StoreHandler, putByValDirectIndexedTypedArrayFloat64StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayInt8StoreHandler, putByValDirectIndexedResizableTypedArrayInt8StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayUint8StoreHandler, putByValDirectIndexedResizableTypedArrayUint8StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayUint8ClampedStoreHandler, putByValDirectIndexedResizableTypedArrayUint8ClampedStoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayInt16StoreHandler, putByValDirectIndexedResizableTypedArrayInt16StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayUint16StoreHandler, putByValDirectIndexedResizableTypedArrayUint16StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayInt32StoreHandler, putByValDirectIndexedResizableTypedArrayInt32StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayUint32StoreHandler, putByValDirectIndexedResizableTypedArrayUint32StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayFloat16StoreHandler, putByValDirectIndexedResizableTypedArrayFloat16StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayFloat32StoreHandler, putByValDirectIndexedResizableTypedArrayFloat32StoreHandler) \
    X(PutByValDirectIndexedResizableTypedArrayFloat64StoreHandler, putByValDirectIndexedResizableTypedArrayFloat64StoreHandler) \
    X(DeleteByValIndexedInt32DeleteHandler, deleteByValIndexedInt32DeleteHandler) X(DeleteByValIndexedDoubleDeleteHandler, deleteByValIndexedDoubleDeleteHandler) \
    X(DeleteByValIndexedContiguousDeleteHandler, deleteByValIndexedContiguousDeleteHandler) X(GetByIdArrayLengthHandler, getByIdArrayLengthHandler) \
    X(GetByIdStringLengthHandler, getByIdStringLengthHandler) X(GetByIdDirectArgumentsLengthHandler, getByIdDirectArgumentsLengthHandler) \
    X(GetByIdScopedArgumentsLengthHandler, getByIdScopedArgumentsLengthHandler) X(GetByIdRegExpLastIndexLoadHandler, getByIdRegExpLastIndexLoadHandler) \
    X(PutByIdArrayLengthStoreHandler, putByIdArrayLengthStoreHandler) X(PutByIdRegExpLastIndexStoreHandler, putByIdRegExpLastIndexStoreHandler) \
    X(GetByValIndexedProxyObjectLoadHandler, getByValIndexedProxyObjectLoadHandler) X(InByValIndexedProxyObjectInHandler, inByValIndexedProxyObjectInHandler) \
    X(PutByValIndexedProxyObjectStrictStoreHandler, putByValIndexedProxyObjectStrictStoreHandler) \
    X(PutByValIndexedProxyObjectSloppyStoreHandler, putByValIndexedProxyObjectSloppyStoreHandler) X(InstanceOfMegamorphicHandler, instanceOfMegamorphicHandler) \
    X(GetByIdLoadPolyProtoHandler, getByIdLoadPolyProtoHandler) X(GetByIdMissPolyProtoHandler, getByIdMissPolyProtoHandler) \
    X(GetByIdGetterPolyProtoHandler, getByIdGetterPolyProtoHandler) X(PutByIdStrictSetterPolyProtoHandler, putByIdStrictSetterPolyProtoHandler) \
    X(PutByIdSloppySetterPolyProtoHandler, putByIdSloppySetterPolyProtoHandler) X(InByIdHitPolyProtoHandler, inByIdHitPolyProtoHandler) \
    X(InByIdMissPolyProtoHandler, inByIdMissPolyProtoHandler) X(GetByValWithStringLoadPolyProtoHandler, getByValWithStringLoadPolyProtoHandler) \
    X(GetByValWithStringMissPolyProtoHandler, getByValWithStringMissPolyProtoHandler) X(GetByValWithStringGetterPolyProtoHandler, getByValWithStringGetterPolyProtoHandler) \
    X(GetByValWithSymbolLoadPolyProtoHandler, getByValWithSymbolLoadPolyProtoHandler) X(GetByValWithSymbolMissPolyProtoHandler, getByValWithSymbolMissPolyProtoHandler) \
    X(GetByValWithSymbolGetterPolyProtoHandler, getByValWithSymbolGetterPolyProtoHandler) X(InByValWithStringHitPolyProtoHandler, inByValWithStringHitPolyProtoHandler) \
    X(InByValWithStringMissPolyProtoHandler, inByValWithStringMissPolyProtoHandler) X(InByValWithSymbolHitPolyProtoHandler, inByValWithSymbolHitPolyProtoHandler) \
    X(InByValWithSymbolMissPolyProtoHandler, inByValWithSymbolMissPolyProtoHandler) X(GetByValIndexedNoIndexingMissHandler, getByValIndexedNoIndexingMissHandler) \
    X(InByValIndexedNoIndexingInMissHandler, inByValIndexedNoIndexingInMissHandler) X(InByIdProxyObjectInHandler, inByIdProxyObjectInHandler) \
    X(PutByIdProxyObjectStrictStoreHandler, putByIdProxyObjectStrictStoreHandler) X(PutByIdProxyObjectSloppyStoreHandler, putByIdProxyObjectSloppyStoreHandler) \
    X(GetByIdWithThisLoadOwnPropertyHandler, getByIdWithThisLoadOwnPropertyHandler) X(GetByIdWithThisLoadPrototypePropertyHandler, getByIdWithThisLoadPrototypePropertyHandler) \
    X(GetByIdWithThisMissHandler, getByIdWithThisMissHandler) X(GetByIdWithThisGetterHandler, getByIdWithThisGetterHandler) \
    X(GetByIdWithThisProxyObjectLoadHandler, getByIdWithThisProxyObjectLoadHandler) X(GetByIdWithThisLoadPolyProtoHandler, getByIdWithThisLoadPolyProtoHandler) \
    X(GetByIdWithThisMissPolyProtoHandler, getByIdWithThisMissPolyProtoHandler) X(GetByIdWithThisGetterPolyProtoHandler, getByIdWithThisGetterPolyProtoHandler) \
    X(GetByIdWithThisArrayLengthHandler, getByIdWithThisArrayLengthHandler) X(GetByIdWithThisStringLengthHandler, getByIdWithThisStringLengthHandler) \
    X(GetByValWithThisWithStringLoadOwnPropertyHandler, getByValWithThisWithStringLoadOwnPropertyHandler) \
    X(GetByValWithThisWithStringLoadPrototypePropertyHandler, getByValWithThisWithStringLoadPrototypePropertyHandler) \
    X(GetByValWithThisWithSymbolLoadOwnPropertyHandler, getByValWithThisWithSymbolLoadOwnPropertyHandler) \
    X(GetByValWithThisWithSymbolLoadPrototypePropertyHandler, getByValWithThisWithSymbolLoadPrototypePropertyHandler) \
    X(GetByValWithThisWithStringMissHandler, getByValWithThisWithStringMissHandler) X(GetByValWithThisWithSymbolMissHandler, getByValWithThisWithSymbolMissHandler) \
    X(GetByValWithThisWithStringGetterHandler, getByValWithThisWithStringGetterHandler) X(GetByValWithThisWithSymbolGetterHandler, getByValWithThisWithSymbolGetterHandler) \
    X(GetByValWithThisIndexedNoIndexingMissHandler, getByValWithThisIndexedNoIndexingMissHandler) X(GetByValArrayLengthHandler, getByValArrayLengthHandler) \
    X(GetByValStringLengthHandler, getByValStringLengthHandler) X(GetByValDirectArgumentsLengthHandler, getByValDirectArgumentsLengthHandler) \
    X(GetByValScopedArgumentsLengthHandler, getByValScopedArgumentsLengthHandler) X(GetByValRegExpLastIndexLoadHandler, getByValRegExpLastIndexLoadHandler) \
    X(GetByValWithThisArrayLengthHandler, getByValWithThisArrayLengthHandler) X(GetByValWithThisStringLengthHandler, getByValWithThisStringLengthHandler) \
    X(GetByValWithThisDirectArgumentsLengthHandler, getByValWithThisDirectArgumentsLengthHandler) \
    X(GetByValWithThisScopedArgumentsLengthHandler, getByValWithThisScopedArgumentsLengthHandler) \
    X(GetByValWithThisRegExpLastIndexLoadHandler, getByValWithThisRegExpLastIndexLoadHandler) X(GetByIdIntrinsicTypedArrayLengthHandler, getByIdIntrinsicTypedArrayLengthHandler) \
    X(GetByIdIntrinsicTypedArrayByteLengthShift1Handler, getByIdIntrinsicTypedArrayByteLengthShift1Handler) \
    X(GetByIdIntrinsicTypedArrayByteLengthShift2Handler, getByIdIntrinsicTypedArrayByteLengthShift2Handler) \
    X(GetByIdIntrinsicTypedArrayByteLengthShift3Handler, getByIdIntrinsicTypedArrayByteLengthShift3Handler) \
    X(GetByIdIntrinsicDataViewByteLengthHandler, getByIdIntrinsicDataViewByteLengthHandler) \
    X(GetByIdIntrinsicTypedArrayByteOffsetHandler, getByIdIntrinsicTypedArrayByteOffsetHandler) X(GetByIdIntrinsicUnderscoreProtoHandler, getByIdIntrinsicUnderscoreProtoHandler) \
    X(GetByIdIntrinsicSpeciesGetterHandler, getByIdIntrinsicSpeciesGetterHandler) X(GetByIdIntrinsicOrderedHashTableSizeHandler, getByIdIntrinsicOrderedHashTableSizeHandler) \
    X(GetByIdIntrinsicRegExpFlagHandler, getByIdIntrinsicRegExpFlagHandler) X(PutByIdTransitionNonAllocatingHandler, putByIdTransitionNonAllocatingHandler) \
    X(PutByIdTransitionNonAllocatingPolyProtoHandler, putByIdTransitionNonAllocatingPolyProtoHandler) \
    X(PutByValWithStringTransitionNonAllocatingHandler, putByValWithStringTransitionNonAllocatingHandler) \
    X(PutByValWithSymbolTransitionNonAllocatingHandler, putByValWithSymbolTransitionNonAllocatingHandler) \
    X(PutByValWithStringTransitionNonAllocatingPolyProtoHandler, putByValWithStringTransitionNonAllocatingPolyProtoHandler) \
    X(PutByValWithSymbolTransitionNonAllocatingPolyProtoHandler, putByValWithSymbolTransitionNonAllocatingPolyProtoHandler) \
    X(PutByValWithUndefinedKeyTransitionNonAllocatingHandler, putByValWithUndefinedKeyTransitionNonAllocatingHandler) \
    X(PutByValWithNullKeyTransitionNonAllocatingHandler, putByValWithNullKeyTransitionNonAllocatingHandler) \
    X(PutByValWithTrueKeyTransitionNonAllocatingHandler, putByValWithTrueKeyTransitionNonAllocatingHandler) \
    X(PutByValWithFalseKeyTransitionNonAllocatingHandler, putByValWithFalseKeyTransitionNonAllocatingHandler)
#define INLINE_CACHE_RUNTIME_LAZY_THUNKS(X) \
    X(GetByIdCustomAccessorHandler, getByIdCustomAccessorHandler) X(GetByIdCustomValueHandler, getByIdCustomValueHandler) \
    X(GetByIdMegamorphicGetterHandler, getByIdMegamorphicGetterHandler) X(PutByIdTransitionNewlyAllocatingHandler, putByIdTransitionNewlyAllocatingHandler) \
    X(PutByIdTransitionReallocatingHandler, putByIdTransitionReallocatingHandler) X(PutByIdTransitionReallocatingOutOfLineHandler, putByIdTransitionReallocatingOutOfLineHandler) \
    X(PutByIdCustomAccessorHandler, putByIdCustomAccessorHandler) X(PutByIdCustomValueHandler, putByIdCustomValueHandler) \
    X(GetByValWithStringCustomAccessorHandler, getByValWithStringCustomAccessorHandler) X(GetByValWithStringCustomValueHandler, getByValWithStringCustomValueHandler) \
    X(GetByValWithSymbolCustomAccessorHandler, getByValWithSymbolCustomAccessorHandler) X(GetByValWithSymbolCustomValueHandler, getByValWithSymbolCustomValueHandler) \
    X(PutByValWithStringTransitionNewlyAllocatingHandler, putByValWithStringTransitionNewlyAllocatingHandler) \
    X(PutByValWithStringTransitionReallocatingHandler, putByValWithStringTransitionReallocatingHandler) \
    X(PutByValWithStringTransitionReallocatingOutOfLineHandler, putByValWithStringTransitionReallocatingOutOfLineHandler) \
    X(PutByValWithStringCustomAccessorHandler, putByValWithStringCustomAccessorHandler) X(PutByValWithStringCustomValueHandler, putByValWithStringCustomValueHandler) \
    X(PutByValWithSymbolTransitionNewlyAllocatingHandler, putByValWithSymbolTransitionNewlyAllocatingHandler) \
    X(PutByValWithSymbolTransitionReallocatingHandler, putByValWithSymbolTransitionReallocatingHandler) \
    X(PutByValWithSymbolTransitionReallocatingOutOfLineHandler, putByValWithSymbolTransitionReallocatingOutOfLineHandler) \
    X(PutByValWithSymbolCustomAccessorHandler, putByValWithSymbolCustomAccessorHandler) X(PutByValWithSymbolCustomValueHandler, putByValWithSymbolCustomValueHandler) \
    X(PutByValWithUndefinedKeyTransitionNewlyAllocatingHandler, putByValWithUndefinedKeyTransitionNewlyAllocatingHandler) \
    X(PutByValWithUndefinedKeyTransitionReallocatingHandler, putByValWithUndefinedKeyTransitionReallocatingHandler) \
    X(PutByValWithUndefinedKeyTransitionReallocatingOutOfLineHandler, putByValWithUndefinedKeyTransitionReallocatingOutOfLineHandler) \
    X(PutByValWithNullKeyTransitionNewlyAllocatingHandler, putByValWithNullKeyTransitionNewlyAllocatingHandler) \
    X(PutByValWithNullKeyTransitionReallocatingHandler, putByValWithNullKeyTransitionReallocatingHandler) \
    X(PutByValWithNullKeyTransitionReallocatingOutOfLineHandler, putByValWithNullKeyTransitionReallocatingOutOfLineHandler) \
    X(PutByValWithTrueKeyTransitionNewlyAllocatingHandler, putByValWithTrueKeyTransitionNewlyAllocatingHandler) \
    X(PutByValWithTrueKeyTransitionReallocatingHandler, putByValWithTrueKeyTransitionReallocatingHandler) \
    X(PutByValWithTrueKeyTransitionReallocatingOutOfLineHandler, putByValWithTrueKeyTransitionReallocatingOutOfLineHandler) \
    X(PutByValWithFalseKeyTransitionNewlyAllocatingHandler, putByValWithFalseKeyTransitionNewlyAllocatingHandler) \
    X(PutByValWithFalseKeyTransitionReallocatingHandler, putByValWithFalseKeyTransitionReallocatingHandler) \
    X(PutByValWithFalseKeyTransitionReallocatingOutOfLineHandler, putByValWithFalseKeyTransitionReallocatingOutOfLineHandler) \
    X(GetByValIndexedStringLoadHandler, getByValIndexedStringLoadHandler) X(GetByIdLoadMegamorphicHandler, getByIdLoadMegamorphicHandler) \
    X(GetPrivateNameByIdLoadMegamorphicHandler, getPrivateNameByIdLoadMegamorphicHandler) X(PutByIdStoreMegamorphicHandler, putByIdStoreMegamorphicHandler) \
    X(InByIdMegamorphicHandler, inByIdMegamorphicHandler) X(GetByValIndexedMegamorphicLoadHandler, getByValIndexedMegamorphicLoadHandler) \
    X(GetPrivateNameIndexedMegamorphicLoadHandler, getPrivateNameIndexedMegamorphicLoadHandler) X(InByValIndexedMegamorphicInHandler, inByValIndexedMegamorphicInHandler) \
    X(PutByValIndexedMegamorphicStoreHandler, putByValIndexedMegamorphicStoreHandler) \
    X(PutByIdTransitionNewlyAllocatingPolyProtoHandler, putByIdTransitionNewlyAllocatingPolyProtoHandler) \
    X(PutByIdTransitionReallocatingPolyProtoHandler, putByIdTransitionReallocatingPolyProtoHandler) \
    X(PutByIdTransitionReallocatingOutOfLinePolyProtoHandler, putByIdTransitionReallocatingOutOfLinePolyProtoHandler) \
    X(GetByIdWithThisLoadMegamorphicHandler, getByIdWithThisLoadMegamorphicHandler) \
    X(GetByValWithThisIndexedMegamorphicLoadHandler, getByValWithThisIndexedMegamorphicLoadHandler) \
    X(GetByIdIntrinsicTypedArrayBufferHandler, getByIdIntrinsicTypedArrayBufferHandler) \
    X(PutByValWithStringTransitionNewlyAllocatingPolyProtoHandler, putByValWithStringTransitionNewlyAllocatingPolyProtoHandler) \
    X(PutByValWithStringTransitionReallocatingPolyProtoHandler, putByValWithStringTransitionReallocatingPolyProtoHandler) \
    X(PutByValWithStringTransitionReallocatingOutOfLinePolyProtoHandler, putByValWithStringTransitionReallocatingOutOfLinePolyProtoHandler) \
    X(PutByValWithSymbolTransitionNewlyAllocatingPolyProtoHandler, putByValWithSymbolTransitionNewlyAllocatingPolyProtoHandler) \
    X(PutByValWithSymbolTransitionReallocatingPolyProtoHandler, putByValWithSymbolTransitionReallocatingPolyProtoHandler) \
    X(PutByValWithSymbolTransitionReallocatingOutOfLinePolyProtoHandler, putByValWithSymbolTransitionReallocatingOutOfLinePolyProtoHandler)
#define INLINE_CACHE_HANDLER_THUNKS(X) INLINE_CACHE_SHARED_EAGER_THUNKS(X) INLINE_CACHE_SHARED_LAZY_THUNKS(X) INLINE_CACHE_RUNTIME_LAZY_THUNKS(X)
#define LOKMA_COUNT(name, generator) + 1
_Static_assert(0 INLINE_CACHE_SHARED_EAGER_THUNKS(LOKMA_COUNT) == 58 && 0 INLINE_CACHE_SHARED_LAZY_THUNKS(LOKMA_COUNT) == 183 && 0 INLINE_CACHE_RUNTIME_LAZY_THUNKS(LOKMA_COUNT) == 55, "jit/JITThunks.h, without the handlers of the global proxy");
#undef LOKMA_COUNT
#endif
