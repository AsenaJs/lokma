/// Helpers of the lowering that ftl.h does not declare, for the lowering of control flow to the lowering of calls: property storage, butterflies, lists, and a lazy slow path that is one call. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp
/// (BSD, two clauses).
#ifndef LOKMA_FTL_LOWER_SUPPORT_H
#define LOKMA_FTL_LOWER_SUPPORT_H
#include "ftl.h"
#include "operations.h"

/// lazySlowPath() with createLazyCallGenerator(): one call of `operation`, whose code is made when it is taken for the first time. An argument is a value of the graph, which comes in a register, or a
/// number that stands in the code. The VM and a realm are numbers. The result is Int64, the bare value; an exception goes the way of the node.
typedef struct FTLLazyArgument { LValue value; int64_t immediate; } FTLLazyArgument;
static inline FTLLazyArgument FTL_lazyValue(LValue v) { return (FTLLazyArgument){ v, 0 }; }
static inline FTLLazyArgument FTL_lazyImmediate(int64_t x) { return (FTLLazyArgument){ NULL, x }; }
static inline FTLLazyArgument FTL_lazyPointer(const void *p) { return (FTLLazyArgument){ NULL, (int64_t)(intptr_t)p }; }
LValue FTLLowerDFGToB3_lazyCall(FTLLowerDFGToB3 *l, JITOperationID operation, uint32_t count, const FTLLazyArgument *args);
#define FTL_LAZY_CALL(l, operation, ...) \
    FTLLowerDFGToB3_lazyCall(l, operationID##operation, (uint32_t)(sizeof((FTLLazyArgument[]){ __VA_ARGS__ }) / sizeof(FTLLazyArgument)), (FTLLazyArgument[]){ __VA_ARGS__ })

/// Graph::globalObjectFor(m_origin.semantic): the realm of the function that the node comes from.
JSGlobalObject *FTLLowerDFGToB3_globalObject(FTLLowerDFGToB3 *l);
/// isExceptionOperationResult with a value behind it: operationExceptionCheck() and the bare value, for a call that the node has written itself (operationExceptionCheckAndExtractResultIfNeeded).
LValue FTLLowerDFGToB3_operationExceptionCheckAndExtractResultIfNeeded(FTLLowerDFGToB3 *l, JITOperationID operation, LValue result);
/// toOperationType(): the type of the call of an operation that is declared as throwing, whose value has the type `type`.
B3Type FTLLowerDFGToB3_typeForOperation(FTLLowerDFGToB3 *l, JITOperationID operation, B3Type type);

/// allocateObject<ClassType>(size, ...): a cell of `size` bytes. The fields of a class of its own (JSFunction, JSRopeString, ...) are the caller's, before anything can collect.
LValue FTLLowerDFGToB3_allocateObjectOfSize(FTLLowerDFGToB3 *l, size_t size, LValue structure, LValue butterfly, LBasicBlock slowPath);
/// `size` in bytes, Int64.
LValue FTLLowerDFGToB3_allocateVariableSizedObject(FTLLowerDFGToB3 *l, LValue size, Structure *structure, LValue butterfly, LBasicBlock slowPath);
LValue FTLLowerDFGToB3_allocateVariableSizedCell(FTLLowerDFGToB3 *l, LValue size, Structure *structure, LBasicBlock slowPath);

/// The storage that `object` has after a transition from `previous` to `next`, for a property at `offset`: the object itself, its butterfly, or a larger one that is already stored. The structure of the
/// object is nuked then, and the caller writes the new one behind the property.
LValue FTLLowerDFGToB3_storageForTransition(FTLLowerDFGToB3 *l, LValue object, PropertyOffset offset, Structure *previous, Structure *next);
/// AllocatePropertyStorage and ReallocatePropertyStorage. The new places are cleared; the object still has its old butterfly.
LValue FTLLowerDFGToB3_allocatePropertyStorage(FTLLowerDFGToB3 *l, LValue object, Structure *previous);
LValue FTLLowerDFGToB3_reallocatePropertyStorage(FTLLowerDFGToB3 *l, LValue object, LValue oldStorage, Structure *previous, Structure *next);

/// Holes from `begin` to `end` (Int32). `indexingType` Int32: a constant, or one that is only known at run time.
void FTLLowerDFGToB3_initializeArrayElements(FTLLowerDFGToB3 *l, LValue indexingType, LValue begin, LValue end, LValue butterfly);
/// A butterfly alone, with both lengths. All lengths are Int32. Without `shouldInitializeElements` the caller writes the elements up to `publicLength` before anything can collect.
LValue FTLLowerDFGToB3_allocateButterfly(FTLLowerDFGToB3 *l, LValue indexingType, LValue preCapacity, LValue publicLength, LValue vectorLength, bool shouldInitializeElements);
/// A list around a butterfly that is there.
LValue FTLLowerDFGToB3_allocateJSArrayWithButterfly(FTLLowerDFGToB3 *l, uint8_t indexingType, LValue publicLength, LValue butterfly);
/// A list with its butterfly.
typedef struct FTLArrayValues { LValue array, butterfly; } FTLArrayValues;
FTLArrayValues FTLLowerDFGToB3_allocateJSArray(FTLLowerDFGToB3 *l, LValue publicLength, LValue vectorLength, LValue structure, LValue indexingType, bool shouldInitializeElements,
    bool shouldLargeArraySizeCreateArrayStorage);
FTLArrayValues FTLLowerDFGToB3_allocateUninitializedContiguousJSArray(FTLLowerDFGToB3 *l, LValue publicLength, LValue vectorLength, Structure *structure);
#endif
