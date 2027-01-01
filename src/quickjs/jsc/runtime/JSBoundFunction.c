/// See JSBoundFunction.h for the port of runtime/JSBoundFunction.{h,cpp} (two-clause BSD).
#include "Interpreter.h"
#include "ScopeInternals.h"
#include "JSBoundFunction.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include <math.h>

void JSFunction_visitChildren(JSCell *cell, SlotVisitor *v);
enum { TriState_no, TriState_yes, TriState_unknown };

void JSBoundFunction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSBoundFunction *f = (JSBoundFunction *)cell;
    JSFunction_visitChildren(cell, v);
    SlotVisitor_appendCell(v, f->targetFunction);
    SlotVisitor_append(v, f->boundThis);
    for (int i = 0; i < JSBoundFunction_maxEmbeddedArgs; i++)
        SlotVisitor_append(v, f->boundArgs[i]);
    JSString *name = __atomic_load_n(&f->nameMayBeNull, __ATOMIC_ACQUIRE);
    if (name)
        SlotVisitor_appendCell(v, name);
}
Structure *JSGlobalObject_boundFunctionStructure(JSGlobalObject *ctx) { return JSGlobalObject_scopeStructures(ctx)->boundFunction; }

NativeExecutable *VM_getBoundFunction(VM *vm, JSGlobalObject *ctx, bool isJSFunction)
{
    NativeExecutable **slot = isJSFunction ? &ScopeSpaces_of(vm)->fastBoundExecutable : &ScopeSpaces_of(vm)->slowBoundExecutable;
    if (*slot)
        return *slot;
    HostFunctionKey key = {
        .function = isJSFunction ? boundThisNoArgsFunctionCall : boundFunctionCall, .constructor = boundFunctionConstruct, .implementationVisibility = ImplementationVisibility_Private,
    };
    return *slot = VM_getHostFunction(ctx, &key, isJSFunction ? VM_thunkGeneratorForIntrinsic(BoundFunctionCallIntrinsic) : NULL, isJSFunction ? BoundFunctionCallIntrinsic : NoIntrinsic, NULL, 0);
}

static JSBoundFunction *newBoundFunction(VM *vm, JSGlobalObject *ctx, NativeExecutable *executable, Structure *structure, JSObject *target, JSValue boundThis, uint32_t argc, const JSValue embedded[JSBoundFunction_maxEmbeddedArgs],
    double length, JSString *name)
{
    JSBoundFunction *f = Cell_allocate(vm, sizeof *f);
    Cell_initialize(&f->function.object.cell, structure);
    f->function.object.butterfly = NULL;
    f->function.scopeChain = (JSScope *)(void *)ctx;
    f->function.executableOrRareData = (uintptr_t)executable;
    f->targetFunction = target;
    f->boundThis = boundThis;
    memcpy(f->boundArgs, embedded, sizeof f->boundArgs);
    f->nameMayBeNull = name;
    f->length = length;
    f->boundArgsLength = argc;
    f->canConstruct = TriState_unknown;
    f->isTainted = false;
    ensureStillAlive(structure);
    ensureStillAlive(target);
    ensureStillAlive(name);
    return JSCell_finishCreation(vm, f);
}
static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= FirstObjectType; }
static Structure *getBoundFunctionStructure(VM *vm, JSGlobalObject *ctx, JSObject *target)
{
    Structure *base = JSGlobalObject_boundFunctionStructure(ctx);
    JSFunction *f = target->cell.type == JSFunctionType ? (JSFunction *)target : NULL;
    if (f && Structure_storedPrototype(JSCell_structure(&target->cell), target) == base->prototype)
        return base;
    JSValue prototype = JSObject_getPrototype(ctx, target);
    if (prototype == ValueException)
        return NULL;
    if (f) {
        StructureID id = JSFunction_ensureRareData(vm, f)->boundFunctionStructureID;
        Structure *known = id ? StructureID_decode(id) : NULL;
        if (known && Structure_storedPrototype(known, NULL) == prototype && known->realm == ctx)
            return known;
    }
    Structure *result = isObject(prototype) && JSCell_structure(JSValue_asCell(prototype))->realm == ctx
        ? StructureCache_emptyStructureForPrototypeFromBaseStructure(ctx, (JSObject *)JSValue_asCell(prototype), base, true)
        : Structure_create(vm, ctx, prototype, Structure_typeInfo(base), base->classInfo, 0, 0);
    if (f)
        FunctionRareData_setBoundFunctionStructure(vm, JSFunction_ensureRareData(vm, f), result);
    return result;
}
static JSBoundFunction *createWithStructure(VM *vm, JSGlobalObject *ctx, Structure *structure, JSObject *targetFunction, JSValue boundThis, const JSValue *args, uint32_t argc, double length, JSString *nameMayBeNull)
{
    JSValue embedded[JSBoundFunction_maxEmbeddedArgs] = { ValueEmpty, ValueEmpty, ValueEmpty };
    if (argc <= JSBoundFunction_maxEmbeddedArgs) {
        for (uint32_t i = 0; i < argc; i++)
            embedded[i] = args[i];
    } else {
        JSCellButterfly *many = Heap_allocate(vm, sizeof *many + argc * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCellWithIndexingHeader }, AllocationFailureMode_ReturnNull);
        if (!many) {
            throwOutOfMemoryError(ctx);
            return NULL;
        }
        many->header.publicLength = many->header.vectorLength = argc;
        memcpy(many->values, args, argc * sizeof(JSValue));
        Cell_initialize(&many->cell, VM_arrays(vm)->cellButterflyStructures[(ContiguousShape - Int32Shape) / 2]);
        embedded[0] = JSValue_fromCell(JSCell_finishCreation(vm, many));
    }
    NativeExecutable *executable = VM_getBoundFunction(vm, ctx, targetFunction->cell.type == JSFunctionType);
    return newBoundFunction(vm, ctx, executable, structure, targetFunction, boundThis, argc, embedded, length, nameMayBeNull);
}
JSBoundFunction *JSBoundFunction_create(VM *vm, JSGlobalObject *ctx, JSObject *targetFunction, JSValue boundThis, const JSValue *args, uint32_t argc, double length, JSString *nameMayBeNull)
{
    if (nameMayBeNull && !JSString_value(ctx, nameMayBeNull))
        return NULL;
    Structure *structure = getBoundFunctionStructure(vm, ctx, targetFunction);
    return structure ? createWithStructure(vm, ctx, structure, targetFunction, boundThis, args, argc, length, nameMayBeNull) : NULL;
}
JSBoundFunction *JSBoundFunction_createRaw(VM *vm, JSGlobalObject *ctx, JSFunction *targetFunction, uint32_t boundArgsLength, JSValue boundThis, JSValue arg0, JSValue arg1, JSValue arg2)
{
    const JSValue embedded[JSBoundFunction_maxEmbeddedArgs] = { arg0, arg1, arg2 };
    return newBoundFunction(vm, ctx, VM_getBoundFunction(vm, ctx, true), JSGlobalObject_boundFunctionStructure(ctx), &targetFunction->object, boundThis, boundArgsLength, embedded, NAN, NULL);
}
JSBoundFunction *JSBoundFunction_bind(JSGlobalObject *ctx, JSObject *targetFunction, JSValue boundThis, const JSValue *args, uint32_t argc)
{
    VM *vm = VM_ofCell(targetFunction);
    Structure *structure = getBoundFunctionStructure(vm, ctx, targetFunction);
    if (!structure)
        return NULL;
    if (targetFunction->cell.type == JSFunctionType && JSFunction_canAssumeNameAndLengthAreOriginal((JSFunction *)targetFunction))
        return createWithStructure(vm, ctx, structure, targetFunction, boundThis, args, argc, NAN, NULL);
    double length = 0;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    slot.thisValue = JSValue_fromCell(targetFunction);
    bool found = JSObject_getOwnPropertySlot(ctx, targetFunction, ScopeAtom_length, &slot);
    if (VM_fields(vm)->exception)
        return NULL;
    if (found) {
        JSValue value = JSValue_get(ctx, JSValue_fromCell(targetFunction), ScopeAtom_length, JSValue_fromCell(targetFunction), NULL);
        if (value == ValueException)
            return NULL;
        double number = !JSValue_isNumber(value) ? 0 : JSValue_isInt32(value) ? JSValue_asInt32(value) : trunc(JSValue_asDouble(value));
        length = number > argc ? number - argc : 0;
    }
    JSValue name = JSValue_get(ctx, JSValue_fromCell(targetFunction), ScopeAtom_name, JSValue_fromCell(targetFunction), NULL);
    if (name == ValueException)
        return NULL;
    if (!JSValue_isCell(name) || name == ValueEmpty || JSValue_asCell(name)->type != StringType)
        name = JSString_fromAtom(ctx, ScopeAtom_empty_string);
    if (name == ValueException)
        return NULL;
    JSString *text = (JSString *)JSValue_asCell(name);
    if (!JSString_value(ctx, text))
        return NULL;
    return createWithStructure(vm, ctx, structure, targetFunction, boundThis, args, argc, length, text);
}
JSValue JSBoundFunction_boundArg(const JSBoundFunction *f, uint32_t index)
{
    return f->boundArgsLength <= JSBoundFunction_maxEmbeddedArgs ? f->boundArgs[index] : ((const JSCellButterfly *)JSValue_asCell(f->boundArgs[0]))->values[index];
}

/// The bound arguments, then those of the call. All of them are held by the callee and by the frame, so the memory in between needs no eye of the collector.
typedef struct FinalArgs { const JSValue *values; uint32_t count; JSValue *allocated, few[16]; } FinalArgs;
static bool FinalArgs_init(FinalArgs *a, JSGlobalObject *ctx, const JSBoundFunction *f, int argc, const JSValue *argv)
{
    uint64_t total = (uint64_t)f->boundArgsLength + (uint32_t)argc;
    if (total > Interpreter_maxArguments) {
        throwStackOverflowError(ctx);
        return false;
    }
    a->count = (uint32_t)total;
    a->allocated = NULL;
    a->values = argv;
    if (!f->boundArgsLength)
        return true;
    JSValue *to = a->few;
    if (a->count > sizeof a->few / sizeof *a->few && !(to = a->allocated = malloc(a->count * sizeof *to))) {
        throwOutOfMemoryError(ctx);
        return false;
    }
    for (uint32_t i = 0; i < f->boundArgsLength; i++)
        to[i] = JSBoundFunction_boundArg(f, i);
    if (argc)
        memcpy(to + f->boundArgsLength, argv, (size_t)argc * sizeof *to);
    a->values = to;
    return true;
}
static JSBoundFunction *calleeOf(JSGlobalObject *ctx) { return (JSBoundFunction *)JSValue_asCell(VM_fields(HeapCell_vm(JSGlobalObject_cell(ctx)))->topCallFrame->callee); }
JSValue boundFunctionCall(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv)
{
    (void)thisValue;
    JSBoundFunction *f = calleeOf(ctx);
    CallData data = getCallData(JSValue_fromCell(f->targetFunction));
    if (data.type == CallData_None) {
        throwNotAFunctionError(ctx, JSValue_fromCell(f->targetFunction));
        return ValueException;
    }
    FinalArgs args;
    if (!FinalArgs_init(&args, ctx, f, argc, argv))
        return ValueException;
    JSValue result = Interpreter_executeCall(f->targetFunction, &data, f->boundThis, NULL, args.count, args.values);
    free(args.allocated);
    return result;
}
JSValue boundThisNoArgsFunctionCall(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv) { return boundFunctionCall(ctx, thisValue, argc, argv); }
JSValue boundFunctionConstruct(JSGlobalObject *ctx, JSValue newTarget, int argc, const JSValue *argv)
{
    JSBoundFunction *f = calleeOf(ctx);
    CallData data = getConstructData(JSValue_fromCell(f->targetFunction));
    if (data.type == CallData_None) {
        throwNotAConstructorError(ctx, JSValue_fromCell(f));
        return ValueException;
    }
    FinalArgs args;
    if (!FinalArgs_init(&args, ctx, f, argc, argv))
        return ValueException;
    JSValue result = Interpreter_executeConstruct(f->targetFunction, &data, args.count, args.values, newTarget == JSValue_fromCell(f) ? JSValue_fromCell(f->targetFunction) : newTarget);
    free(args.allocated);
    return result;
}

JSString *JSBoundFunction_name(JSGlobalObject *ctx, JSBoundFunction *f)
{
    if (f->nameMayBeNull)
        return f->nameMayBeNull;
    VM *vm = VM_ofCell(f);
    uint32_t nestingCount = 0;
    JSObject *cursor = f->targetFunction;
    JSString *terminal = NULL;
    while (JSBoundFunction_is(&cursor->cell)) {
        nestingCount++;
        terminal = ((JSBoundFunction *)cursor)->nameMayBeNull;
        if (terminal)
            break;
        cursor = ((JSBoundFunction *)cursor)->targetFunction;
    }
    if (!terminal) {
        JSValue text = JSFunction_originalName(ctx, (JSFunction *)cursor);
        if (text == ValueException)
            return NULL;
        terminal = (JSString *)JSValue_asCell(text);
    }
    for (; terminal && nestingCount; nestingCount--)
        terminal = JSBoundFunction_withPrefix(ctx, terminal);
    if (!terminal || !JSString_value(ctx, terminal))
        return NULL;
    __atomic_store_n(&f->nameMayBeNull, terminal, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &f->function.object.cell);
    return terminal;
}
double JSBoundFunction_length(JSBoundFunction *f)
{
    if (f->length == f->length)
        return f->length;
    uint64_t bound = f->boundArgsLength;
    JSObject *cursor = f->targetFunction;
    double length;
    while (true) {
        if (!JSBoundFunction_is(&cursor->cell)) {
            length = JSFunction_originalLength((JSFunction *)cursor);
            break;
        }
        const JSBoundFunction *next = (const JSBoundFunction *)cursor;
        if (next->length == next->length) {
            length = next->length;
            break;
        }
        bound += next->boundArgsLength;
        cursor = next->targetFunction;
    }
    return f->length = length > bound ? length - bound : 0;
}
bool JSBoundFunction_canConstruct(JSBoundFunction *f)
{
    JSObject *cursor = &f->function.object;
    while (JSBoundFunction_is(&cursor->cell)) {
        const JSBoundFunction *next = (const JSBoundFunction *)cursor;
        if (next->canConstruct != TriState_unknown)
            return f->canConstruct = next->canConstruct;
        cursor = next->targetFunction;
    }
    return f->canConstruct = getConstructData(JSValue_fromCell(cursor)).type != CallData_None;
}
bool JSBoundFunction_canSkipNameAndLengthMaterialization(JSGlobalObject *ctx, Structure *structure)
{
    if (Structure_type(structure) != JSFunctionType || Structure_hasAnyOfBitFieldFlags(structure, Structure_didTransition) || structure->realm != ctx || structure->classInfo == &JSBoundFunction_info)
        return false;
    const RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    return structure == r->functions[FunctionStructure_Sloppy] || structure == r->functions[FunctionStructure_Strict] || structure == r->functions[FunctionStructure_Arrow];
}
