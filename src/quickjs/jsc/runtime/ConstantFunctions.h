/// Our own helper for the parser of the DFG, on any thread: which constructor of the library a function is, and the structures that its objects are born with.
/// JavaScriptCore asks the ClassInfo of the constructor; ours are functions in C, so the function in C and its magic say it (doors/constructors.c).
#ifndef LOKMA_CONSTANT_FUNCTIONS_H
#define LOKMA_CONSTANT_FUNCTIONS_H
#include "layout.h"

typedef enum ConstantFunction {
    ConstantFunction_None, ConstantFunction_Array, ConstantFunction_Number, ConstantFunction_Boolean, ConstantFunction_String, ConstantFunction_RegExp, ConstantFunction_Map, ConstantFunction_Set,
    ConstantFunction_WeakMap, ConstantFunction_WeakSet, ConstantFunction_Proxy, ConstantFunction_ArrayBuffer, ConstantFunction_SharedArrayBuffer, ConstantFunction_Symbol, ConstantFunction_Object,
    ConstantFunction_TypedArray
} ConstantFunction;
/// For ConstantFunction_TypedArray `*typedArrayType` is its TypedArrayType.
ConstantFunction JSObject_constantFunction(const JSObject *function, uint8_t *typedArrayType);

/// The field `classStructures` of the realm. NULL until the first object of the class is born, as with JavaScriptCore's LazyClassStructure; those of String and RegExp are there from the start.
typedef enum ClassStructure { ClassStructure_Map, ClassStructure_Set, ClassStructure_WeakMap, ClassStructure_WeakSet, ClassStructure_RegExp, ClassStructure_String, ClassStructure_IteratorResult, ClassStructure_Count } ClassStructure;
typedef struct RealmClassStructures { Structure *_Atomic of[ClassStructure_Count]; } RealmClassStructures;
/// On the thread of the runtime, at a birth with the class's own prototype.
void JSGlobalObject_noticeClassStructure(JSGlobalObject *ctx, uint32_t classID, Structure *s);
void JSGlobalObject_readyClassStructures(JSGlobalObject *ctx), RealmClassStructures_visit(RealmClassStructures *of, SlotVisitor *v);
/// NULL: not made yet.
Structure *JSGlobalObject_classStructureConcurrently(JSGlobalObject *ctx, ClassStructure which), *JSGlobalObject_arrayBufferStructureConcurrently(JSGlobalObject *ctx, bool isShared);
Structure *JSGlobalObject_proxyObjectStructureConcurrently(JSGlobalObject *ctx), *JSGlobalObject_arrayIteratorStructureConcurrently(JSGlobalObject *ctx),
    *JSGlobalObject_stringIteratorStructureConcurrently(JSGlobalObject *ctx), *JSGlobalObject_wrapForValidIteratorStructureConcurrently(JSGlobalObject *ctx),
    *JSGlobalObject_promiseStructureConcurrently(JSGlobalObject *ctx);
Structure *JSGlobalObject_stringObjectStructure(JSGlobalObject *ctx);
/// The listing of names (doors/regexp.c).
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
#endif
