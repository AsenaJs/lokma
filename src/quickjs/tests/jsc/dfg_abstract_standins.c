#include "dfg/DFGAbstractState.h"
#include "interpreter/Interpreter.h"
#include "runtime/JSObjectElements.h"
#include <stdio.h>

const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH = minArrayStorageConstructionLength;

static _Noreturn void unavailable(const char *name)
{
    fprintf(stderr, "stand-in: %s has no body in this unit\n", name);
    abort();
}

#define MISSING(result, name, ...) result name(__VA_ARGS__) { unavailable(#name); }
MISSING(bool, DFGGraph_tryWatchArrayIteratorProtocol, DFGGraph *, DFGNode *, const DFGAbstractValue *)
MISSING(bool, DFGGraph_tryWatchSetIteratorProtocol, DFGGraph *, DFGNode *, const DFGAbstractValue *)
MISSING(void, DesiredWatchpoints_addLazilyInlineSet, Arena *, DesiredWatchpoints *, InlineWatchpointSet *)
MISSING(WatchpointState, InlineWatchpointSet_state, const InlineWatchpointSet *)
MISSING(bool, JSBoundFunction_canSkipNameAndLengthMaterialization, JSGlobalObject *, Structure *)
MISSING(Structure *, JSFunction_selectStructureForNewFuncExp, JSGlobalObject *, JSCell *)
MISSING(JSCell *, JSGlobalObject_cell, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation, JSGlobalObject *, uint8_t)
MISSING(Structure *, JSGlobalObject_originalArrayStructureForIndexingType, JSGlobalObject *, uint8_t)
MISSING(Structure *, JSGlobalObject_emptyObjectStructureConcurrently, JSGlobalObject *, JSObject *, uint32_t)
MISSING(Structure *, JSGlobalObject_typedArrayStructureConcurrently, JSGlobalObject *, uint8_t, bool)
MISSING(JSValue, JSObject_getConstantOfSparseMapConcurrently, JSObject *, StructureID, uint32_t)
MISSING(StructureRareData *, Structure_tryRareData, const Structure *)
MISSING(Structure *, VM_cellButterflyOnlyAtomStringsStructure, VM *)
MISSING(Structure *, VM_cellButterflyStructure, VM *, uint8_t)
MISSING(CallData, getConstructData, JSValue)
MISSING(Structure *, JSGlobalObject_activationStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_asyncFunctionStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_asyncGeneratorFunctionStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_boundFunctionStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_clonedArgumentsStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_directArgumentsStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_generatorFunctionStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_nullPrototypeObjectStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_promiseStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_regExpMatchesArrayStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_regExpMatchesArrayWithIndicesStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_regExpStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_restParameterStructure, JSGlobalObject *)
MISSING(Structure *, JSGlobalObject_scopedArgumentsStructure, JSGlobalObject *)
MISSING(bool, DFGGraph_hasExitSite, DFGGraph *, CodeOrigin, uint8_t)
MISSING(JSValue, DFGGraph_tryGetConstantClosureVar, DFGGraph *, JSValue, uint32_t)
MISSING(JSValue, DFGGraph_tryGetConstantProperty, DFGGraph *, JSValue, const StructureSet *, PropertyOffset)
MISSING(JSArrayBufferView *, DFGGraph_tryGetFoldableView, DFGGraph *, JSValue)
MISSING(bool, DFGGraph_tryWatchAbsence, DFGGraph *, JSGlobalObject *, Structure *, JSAtom)
MISSING(bool, DFGGraph_watchCondition, DFGGraph *, const ObjectPropertyCondition *)
MISSING(void, DFGGraph_watchFunctionExecutable, DFGGraph *, struct FunctionExecutable *)
MISSING(GetByStatus, GetByStatus_computeForStructures, Arena *, JSGlobalObject *, const StructureSet *, CacheableIdentifier, bool)
MISSING(void *, InferredValue_inferredValue, const InferredValue *)
MISSING(JSObject *, JSGlobalObject_arrayConstructor, JSGlobalObject *)
MISSING(JSObject *, JSGlobalObject_objectConstructor, JSGlobalObject *)
MISSING(JSObject *, JSGlobalObject_promiseConstructor, JSGlobalObject *)
MISSING(ObjectPropertyCondition, ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier, const ObjectPropertyCondition *)
MISSING(PutByStatus, PutByStatus_computeForStructures, Arena *, JSGlobalObject *, const StructureSet *, CacheableIdentifier, bool, uint8_t)
MISSING(const CommonIdentifiers *, VM_propertyNames, VM *)
MISSING(VMStructures *, VM_structures, VM *)
MISSING(bool, WatchpointSet_isStillValid, const WatchpointSet *)
MISSING(bool, isResizableOrGrowableSharedTypedArrayIncludingDataView, const ClassInfo *)
