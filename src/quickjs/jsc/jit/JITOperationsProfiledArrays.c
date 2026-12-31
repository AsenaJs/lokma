/// Baseline array allocation after jit/JITOperations.cpp of JavaScriptCore (two-clause BSD).
/// Compiled with frame pointers, and with r12 to r15 left alone: a header names them.
#include "BirthsForCode.h"
#include "JSFunction.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include "JSValueProperties.h"
#include "baseline.h"
#include "operations.h"

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define RETURN_CELL_VALUE(cell) \
    do { \
        JSValue operationResult = JSValue_fromCell(cell); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(__VA_ARGS__)

/// constructArrayNegativeIndexed: the values lie downwards from `values`.
static JSObject *constructArrayNegativeIndexed(JSGlobalObject *ctx, ArrayAllocationProfile *profile, const JSValue *values, uint32_t length)
{
    Structure *structure = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, ArrayAllocationProfile_selectIndexingType(profile));
    JSObject *array = JSArray_tryCreateWithValues(ctx, structure, values, -1, length);
    if (!array) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    return ArrayAllocationProfile_updateLastAllocation(profile, array);
}
VALUE_OPERATION(NewArrayWithProfile, JSGlobalObject *ctx, ArrayAllocationProfile *profile, const JSValue *values, int32_t size)
{
    PROLOGUE();
    RETURN_CELL_VALUE(constructArrayNegativeIndexed(ctx, profile, values, (uint32_t)size));
}
/// constructArrayWithSizeQuirk
VALUE_OPERATION(NewArrayWithSizeAndProfile, JSGlobalObject *ctx, ArrayAllocationProfile *profile, EncodedJSValue size)
{
    PROLOGUE();
    if (!JSValue_isNumber(size))
        RETURN_CELL_VALUE(constructArrayNegativeIndexed(ctx, profile, &size, 1));
    double number = JSValue_isInt32(size) ? JSValue_asInt32(size) : JSValue_asDouble(size);
    if (!(number >= 0 && number <= UINT32_MAX) || number != (uint32_t)number) {
        throwInvalidArrayLengthError(ctx);
        OPERATION_RETURN(vm, ValueEmpty);
    }
    RETURN_CELL_VALUE(constructEmptyArray(ctx, profile, (uint32_t)number));
}
