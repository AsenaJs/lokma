/// The arguments of a call out of a list, an `arguments`, a spread or anything with a length, after interpreter/Interpreter.cpp (three-clause BSD).
#include "Varargs.h"
#include "ScopeStructures.h"
#include "ExceptionHelpers.h"
#include "Interpreter.h"
#include "JSFunction.h"
#include "JSObjectElements.h"
#include "PropertyMethods.h"
#include "VMTraps.h"
#include "JSValueProperties.h"

int JS_ToFloat64(JSContext *ctx, double *result, JSValue value);
enum {
    JS_ATOM_nothing,
#define DEF(name, text) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};

CallFrame *calleeFrameForVarargs(CallFrame *callFrame, uint32_t numUsedStackSlots, uint32_t argumentCountIncludingThis)
{
    uint64_t slots = (uint64_t)numUsedStackSlots + argumentCountIncludingThis + CallFrame_headerSizeInRegisters;
    return (CallFrame *)(void *)((EncodedJSValue *)(void *)callFrame - ((slots + 1) & ~UINT64_C(1)));
}
static bool ensureStackCapacityFor(VM *vm, const CallFrame *frame) { return (uintptr_t)frame > (uintptr_t)VM_fields(vm)->softStackLimit; }

static uint32_t clampedLength(JSGlobalObject *ctx, JSObject *object)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    JSValue length = JSValue_get(ctx, JSValue_fromCell(object), JS_ATOM_length, JSValue_fromCell(object), &slot);
    double number;
    if (VM_fields(JS_GetRuntime(ctx))->exception || JS_ToFloat64(ctx, &number, length))
        return 0;
    return !(number > 0) ? 0 : number >= UINT32_MAX ? UINT32_MAX : (uint32_t)number;
}

uint32_t sizeOfVarargs(JSGlobalObject *ctx, JSValue arguments, uint32_t firstVarArgOffset)
{
    static const char noList[] = "second argument to Function.prototype.apply must be an Array-like object";
    if (JSValue_isUndefinedOrNull(arguments))
        return 0;
    if (!JSValue_isCell(arguments) || (JSValue_asCell(arguments)->type < FirstObjectType && JSValue_asCell(arguments)->type != JSCellButterflyType)) {
        throwTypeErrorWithSource(ctx, noList, Appender_default);
        return 0;
    }
    JSCell *cell = JSValue_asCell(arguments);
    uint32_t length;
    if (cell->type == JSCellButterflyType)
        length = ((const JSCellButterfly *)(const void *)cell)->header.publicLength;
    else {
        int64_t plain = cell->type == DirectArgumentsType || cell->type == ScopedArgumentsType || cell->type == ClonedArgumentsType ? Arguments_lengthIfPlain((const JSObject *)cell) : -1;
        length = plain >= 0 ? (uint32_t)plain : clampedLength(ctx, (JSObject *)cell);
    }
    if (VM_fields(JS_GetRuntime(ctx))->exception)
        return 0;
    if (length > Interpreter_maxArguments)
        throwStackOverflowError(ctx);
    return length >= firstVarArgOffset ? length - firstVarArgOffset : 0;
}

uint32_t sizeFrameForVarargs(JSGlobalObject *ctx, CallFrame *callFrame, VM *vm, JSValue arguments, uint32_t numUsedStackSlots, uint32_t firstVarArgOffset)
{
    uint32_t length = sizeOfVarargs(ctx, arguments, firstVarArgOffset);
    if (VM_fields(vm)->exception)
        return 0;
    if (length > Interpreter_maxArguments || !ensureStackCapacityFor(vm, calleeFrameForVarargs(callFrame, numUsedStackSlots, length + 1))) {
        throwStackOverflowError(ctx);
        return 0;
    }
    return length;
}

uint32_t sizeFrameForVarargsWithSpread(JSGlobalObject *ctx, CallFrame *callFrame, VM *vm, const JSValue *values, uint32_t argc, const BitVector *bits, uint32_t numUsedStackSlots)
{
    uint64_t length = 0;
    for (uint32_t i = 0; i < argc; i++)
        length += BitVector_get(bits, i) ? ((const JSCellButterfly *)(const void *)JSValue_asCell(values[-(ptrdiff_t)i]))->header.publicLength : 1;
    if (length > Interpreter_maxArguments || !ensureStackCapacityFor(vm, calleeFrameForVarargs(callFrame, numUsedStackSlots, (uint32_t)length + 1))) {
        throwStackOverflowError(ctx);
        return 0;
    }
    return (uint32_t)length;
}

static JSValue quickly(const JSObject *object, uint32_t index)
{
    uint8_t shape = object->cell.indexingTypeAndMisc & IndexingShapeMask;
    if ((shape != Int32Shape && shape != DoubleShape && shape != ContiguousShape) || index >= ((const IndexingHeader *)(const void *)object->butterfly - 1)->publicLength)
        return ValueEmpty;
    return Butterfly_valueOfSlot(shape, ((const JSValue *)(const void *)object->butterfly)[index]);
}
static JSValue holeless(JSValue value) { return value == ValueEmpty ? ValueUndefined : value; }
/// JSCellButterfly::get. One that was made of a literal may hold plain doubles, with a NaN for a hole.
static JSValue valueOfButterfly(const JSCellButterfly *from, uint32_t index)
{
    return holeless(Butterfly_valueOfSlot(from->cell.indexingTypeAndMisc & IndexingShapeMask, from->values[index]));
}
void loadVarargs(JSGlobalObject *ctx, JSValue *firstElementDest, JSValue arguments, uint32_t offset, uint32_t length)
{
    if (!JSValue_isCell(arguments) || !length)
        return;
    JSCell *cell = JSValue_asCell(arguments);
    if (cell->type == JSCellButterflyType) {
        const JSCellButterfly *from = (const JSCellButterfly *)(const void *)cell;
        for (uint32_t i = 0; i < length; i++)
            firstElementDest[i] = i + offset < from->header.publicLength ? valueOfButterfly(from, i + offset) : ValueUndefined;
        return;
    }
    JSObject *object = (JSObject *)cell;
    if (cell->type == DirectArgumentsType || cell->type == ScopedArgumentsType || cell->type == ClonedArgumentsType) {
        Arguments_copyToArguments(ctx, object, firstElementDest, offset, length);
        return;
    }
    VM *vm = JS_GetRuntime(ctx);
    for (uint32_t i = 0; i < length; i++) {
        JSValue value = quickly(object, i + offset);
        if (value == ValueEmpty) {
            value = JSObject_getIndex(ctx, object, i + offset);
            if (VM_fields(vm)->exception)
                return;
        }
        firstElementDest[i] = value;
    }
}

static JSValue *firstArgument(CallFrame *frame) { return &frame->thisArgument + 1; }
void setupVarargsFrameAndSetThis(JSGlobalObject *ctx, CallFrame *newCallFrame, JSValue thisValue, JSValue arguments, uint32_t firstVarArgOffset, uint32_t length)
{
    loadVarargs(ctx, firstArgument(newCallFrame), arguments, firstVarArgOffset, length);
    newCallFrame->argumentCountIncludingThis = length + 1;
    newCallFrame->thisArgument = thisValue;
}
void loadVarargsWithSpread(JSValue *dest, const JSValue *values, uint32_t argc, const BitVector *bits)
{
    for (uint32_t i = 0; i < argc; i++) {
        JSValue value = values[-(ptrdiff_t)i];
        if (!BitVector_get(bits, i)) {
            *dest++ = value;
            continue;
        }
        const JSCellButterfly *from = (const JSCellButterfly *)(const void *)JSValue_asCell(value);
        for (uint32_t k = 0; k < from->header.publicLength; k++)
            *dest++ = valueOfButterfly(from, k);
    }
}
void setupVarargsFrameWithSpreadAndSetThis(CallFrame *newCallFrame, JSValue thisValue, const JSValue *values, uint32_t argc, const BitVector *bits, uint32_t length)
{
    loadVarargsWithSpread(firstArgument(newCallFrame), values, argc, bits);
    newCallFrame->argumentCountIncludingThis = length + 1;
    newCallFrame->thisArgument = thisValue;
}
