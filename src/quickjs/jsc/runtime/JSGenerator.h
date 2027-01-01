/// The objects of generators, what `new` of a derived class of a built-in one makes, and the realm of a function. After runtime/JSGenerator, JSAsyncGenerator, JSAsyncFunctionGenerator and
/// JSInternalFieldObjectImpl.h (two-clause BSD). InternalFunction.* is LGPL and was not read: from FunctionRareData and the behaviour of the stock bun.
#ifndef LOKMA_JS_GENERATOR_H
#define LOKMA_JS_GENERATOR_H
#include "JSFunction.h"

/// JSInternalFieldObjectWithFrameSlotsImpl: behind the internal fields one word, the number of slots in its lower half, then the slots. So slot k is the internal field number of fields + 1 + k.
static inline uint32_t JSGenerator_numberOfFieldsOf(const JSCell *cell)
{
    return cell->type == JSAsyncGeneratorType ? JSAsyncGenerator_numberOfInternalFields : cell->type == JSAsyncFunctionGeneratorType ? JSAsyncFunctionGenerator_numberOfInternalFields : JSGenerator_numberOfInternalFields;
}
static inline JSValue *JSGenerator_frameSlots(JSObject *generator) { return ((JSInternalFieldObject *)generator)->internalFields + JSGenerator_numberOfFieldsOf(&generator->cell) + 1; }
static inline int32_t JSGenerator_state(const JSObject *generator) { return JSValue_asInt32(((const JSInternalFieldObject *)generator)->internalFields[JSGenerator_State]); }
/// The fields have their first values, every slot is undefined. Never NULL.
JSObject *JSGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots), *JSAsyncGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots),
    *JSAsyncFunctionGenerator_create(VM *vm, Structure *structure, uint32_t numberOfFrameSlots);
Structure *JSGlobalObject_generatorStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncGeneratorStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFunctionGeneratorStructure(JSGlobalObject *ctx);
static inline bool JSAsyncGenerator_isSuspendedYieldState(int32_t state) { return state > 0 && (state & JSAsyncGenerator_reasonMask) == JSAsyncGenerator_Yield; }
static inline bool JSAsyncGenerator_isExecutingState(int32_t state)
{
    return state == JSGenerator_Executing || (state > 0 && (state & JSAsyncGenerator_reasonMask) == JSAsyncGenerator_Await);
}
static inline bool JSAsyncGenerator_isQueueEmpty(const JSObject *generator)
{
    return ((const JSInternalFieldObject *)generator)->internalFields[JSAsyncGenerator_ResumeMode] == JSValue_fromInt32(JSAsyncGenerator_EmptyMode);
}

/// InternalFunction::createSubclassStructure: `base` with the prototype that `newTarget.prototype` names, or `base` itself if that is no object. NULL: an exception.
Structure *InternalFunction_createSubclassStructure(JSGlobalObject *ctx, JSObject *newTarget, Structure *base);
/// GetFunctionRealm of the standard: through bound functions and proxies. NULL: a proxy that was revoked, and an exception.
JSGlobalObject *getFunctionRealm(JSGlobalObject *ctx, JSObject *object);

/// A TypeError with this text (JSCoroutine.c).
void throwTypeErrorWithText(JSGlobalObject *ctx, const char *text);
#endif
