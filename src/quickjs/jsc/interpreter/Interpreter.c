/// Calls from C. After interpreter/Interpreter.cpp and .h, InterpreterInlines.h, CachedCall.cpp, MicrotaskCall.cpp, runtime/CallData.cpp and handleHostCall of bytecode/RepatchInlines.h (two-clause and three-clause
/// BSD). The machine code of the two entries is in llint/LLIntStubs.c.
#include "Interpreter.h"
#include "JSBoundFunction.h"
#include "HeapInternals.h"
#include "InternalFunction.h"
#include "ExceptionsWanted.h"
#include "doors.h"

/// What `new` of a function in C enters that is no constructor (NativeExecutable.h).
NativeFunction callHostFunctionAsConstructor;
extern EncodedJSValue llint_vm_entry_to_native(const void *function, VM *vm, const ProtoCallFrame *protoCallFrame) __attribute__((visibility("hidden")));

static JSClassCall *classCallOf(const JSCell *cell)
{
    const ClassTableEntry *entry = ClassTable_entry(&HeapCell_vm(cell)->classes, JSCell_classID(cell));
    return entry ? entry->call : NULL;
}
/// The callee of a class that quickjs-ng calls through JSClassDef.call. `this` is new.target for `new`.
static JSValue callClass(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv, int flags)
{
    JSValue callee = VM_fields(JSGlobalObject_vm(ctx))->topCallFrame->callee;
    return classCallOf(JSValue_asCell(callee))(ctx, callee, thisValue, argc, (JSValue *)(uintptr_t)argv, flags);
}
static JSValue callObjectOfClass(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv) { return callClass(ctx, thisValue, argc, argv, 0); }
static JSValue constructObjectOfClass(JSGlobalObject *ctx, JSValue newTarget, int argc, const JSValue *argv) { return callClass(ctx, newTarget, argc, argv, JS_CALL_FLAG_CONSTRUCTOR); }

static CallData callDataOf(JSValue value, CodeSpecializationKind kind)
{
    const CallData none = { .type = CallData_None };
    if (!JSValue_isCell(value))
        return none;
    JSCell *cell = JSValue_asCell(value);
    if (cell->type == JSFunctionType) {
        const JSFunction *function = (const JSFunction *)(const void *)cell;
        JSCell *executable = JSFunction_executable(function);
        if (kind == CodeForConstruct && JSBoundFunction_is(cell) && !JSBoundFunction_canConstruct((JSBoundFunction *)(void *)cell))
            return none;
        if (executable->type == NativeExecutableType) {
            const NativeExecutable *e = (const NativeExecutable *)(const void *)executable;
            NativeFunction *native = kind == CodeForCall ? e->function : e->constructor;
            return native && native != callHostFunctionAsConstructor ? (CallData){ .type = CallData_Native, .native = native, .readsArguments = e->readsArguments } : none;
        }
        FunctionExecutable *e = (FunctionExecutable *)(void *)executable;
        if (kind == CodeForConstruct && e->unlinkedExecutable->constructAbility == ConstructAbility_CannotConstruct)
            return none;
        return (CallData){ .type = CallData_JS, .functionExecutable = e, .scope = function->scopeChain };
    }
    if (cell->type == InternalFunctionType || cell->type == NullSetterFunctionType) {
        const InternalFunction *function = (const InternalFunction *)(const void *)cell;
        NativeFunction *native = kind == CodeForCall ? function->functionForCall : function->functionForConstruct;
        return native ? (CallData){ .type = CallData_Native, .native = native } : none;
    }
    if (cell->type < ObjectType || !(cell->flags & OverridesGetCallData))
        return none;
    if (!classCallOf(cell) || (kind == CodeForConstruct && !js_has_flag((const JSObject *)(const void *)cell, JSObjectFlag_constructor)))
        return none;
    return (CallData){ .type = CallData_Native, .native = kind == CodeForCall ? callObjectOfClass : constructObjectOfClass };
}
CallData getCallData(JSValue value) { return callDataOf(value, CodeForCall); }
CallData getConstructData(JSValue value) { return callDataOf(value, CodeForConstruct); }

/// Fills up what is missing for `parameters`, both with `this`, so the code is entered behind its check of the number of arguments.
static void ProtoCallFrame_init(ProtoCallFrame *p, CodeBlock *codeBlock, JSCell *callee, JSValue thisValue, JSCell *context, uint32_t argumentCountIncludingThis, uint32_t parameters, const JSValue *args)
{
    uint32_t padded = argumentCountIncludingThis > parameters ? argumentCountIncludingThis : parameters;
    *p = (ProtoCallFrame){
        .codeBlock = codeBlock, .callee = JSValue_fromCell(callee), .argumentCountIncludingThis = argumentCountIncludingThis, .thisArgument = thisValue, .paddedArgCount = padded | 1, .args = args, .context = context,
    };
}

/// What the interpreter gives is not protected, and the stack holds it until here.
static JSValue protectedResult(VM *vm, JSValue result)
{
    if (JSValue_isCell(result))
        Heap_protectCell(vm, JSValue_asCell(result));
    return result;
}
/// For a function in C, that ran without a prologue: loops of C that call one again and again are stopped here.
static bool mayEnterNative(VM *vm, JSGlobalObject *ctx)
{
    if (!VMTraps_needHandling(vm, VMTraps_AsyncEvents))
        return true;
    VMTraps_handleTraps(ctx, VM_fields(vm)->topCallFrame);
    return !VM_fields(vm)->exception;
}

static JSValue execute(JSObject *function, const CallData *data, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args, CodeSpecializationKind kind)
{
    VM *vm = HeapCell_vm(function);
    JSGlobalObject *ctx = data->type == CallData_JS ? data->functionExecutable->realm : JSCell_structure(&function->cell)->realm;
    ASSERT(!VM_fields(vm)->exception);
    ASSERT(data->type != CallData_None);
    VM_ENTRY_SCOPE(vm);
    if (!VM_isSafeToRecurseSoft(vm) || argc > Interpreter_maxArguments) {
        throwStackOverflowError(ctx);
        return ValueException;
    }
    ProtoCallFrame proto;
    if (data->type == CallData_Native) {
        if (!mayEnterNative(vm, ctx))
            return ValueException;
        ProtoCallFrame_init(&proto, NULL, &function->cell, thisValue, context, argc + 1, data->readsArguments + 1, args);
        JSValue result = llint_vm_entry_to_native((const void *)data->native, vm, &proto);
        if (!VM_fields(vm)->exception)
            return result;
        Heap_unprotect(vm, result);
        return ValueException;
    }
    CodeBlock *codeBlock = FunctionExecutable_prepareForExecution(ctx, data->functionExecutable, (JSFunction *)(void *)function, data->scope, kind);
    if (!codeBlock) {
        RELEASE_ASSERT(VM_fields(vm)->exception);
        return ValueException;
    }
    ProtoCallFrame_init(&proto, codeBlock, &function->cell, thisValue, context, argc + 1, codeBlock->numParameters, args);
    return protectedResult(vm, vmEntryToJavaScript(codeBlock->jitCode->entry.addressForCall, vm, &proto));
}

JSValue Interpreter_executeCall(JSObject *function, const CallData *callData, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args)
{
    return execute(function, callData, thisValue, context, argc, args, CodeForCall);
}
/// A frame of `new` has new.target in the place of `this`; op_create_this makes the object.
JSValue Interpreter_executeConstruct(JSObject *constructor, const CallData *constructData, uint32_t argc, const JSValue *args, JSValue newTarget)
{
    return execute(constructor, constructData, newTarget, NULL, argc, args, CodeForConstruct);
}

JSValue Interpreter_executeCode(FunctionExecutable *executable, JSCallee *callee, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args)
{
    CallData data = { .type = CallData_JS, .functionExecutable = executable, .scope = callee->scopeChain };
    return execute(&callee->object, &data, thisValue, context, argc, args, CodeForCall);
}

JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args)
{
    CallData data = getCallData(function);
    if (data.type != CallData_None)
        return Interpreter_executeCall((JSObject *)(void *)JSValue_asCell(function), &data, thisValue, NULL, argc, args);
    throwNotAFunctionError(ctx, function);
    return ValueException;
}
JSValue JSC_construct(JSGlobalObject *ctx, JSValue constructor, uint32_t argc, const JSValue *args, JSValue newTarget)
{
    CallData data = getConstructData(constructor);
    if (data.type != CallData_None)
        return Interpreter_executeConstruct((JSObject *)(void *)JSValue_asCell(constructor), &data, argc, args, newTarget);
    throwNotAConstructorError(ctx, constructor);
    return ValueException;
}

/// toThis() for a callee that is no JSFunction: a script sees no environment, not as `this` of a trap either.
static JSValue hideScopeAsThis(JSValue value)
{
    if (!JSValue_isCell(value) || value == ValueEmpty)
        return value;
    uint8_t type = JSValue_asCell(value)->type;
    return type > GlobalObjectType && type <= LastScopeType ? ValueUndefined : value;
}
bool Interpreter_callHost(VM *vm, CallFrame *calleeFrame, CodeSpecializationKind kind, bool *isCallable)
{
    VMFields *fields = VM_fields(vm);
    JSValue callee = calleeFrame->callee;
    CallData data = callDataOf(callee, kind);
    calleeFrame->codeBlock = NULL;
    ASSERT(data.type != CallData_JS);
    *isCallable = data.type == CallData_Native;
    if (!*isCallable) {
        struct EntryFrame *entryFrame = fields->topEntryFrame;
        const CallFrame *caller = CallFrame_callerFrame(calleeFrame, &entryFrame);
        calleeFrame->callee = JSValue_fromCell(JSGlobalObject_zombieFrameCallee(caller->codeBlock->globalObject));
        return false;
    }
    fields->topCallFrame = calleeFrame;
    JSValue result = data.native(JSCell_structure(JSValue_asCell(callee))->realm, kind == CodeForCall ? hideScopeAsThis(calleeFrame->thisArgument) : calleeFrame->thisArgument, (int)calleeFrame->argumentCountIncludingThis - 1, calleeFrame->arguments);
    Heap_unprotect(vm, result);
    fields->topCallFrame = calleeFrame;
    fields->encodedHostCallReturnValue = result;
    return !fields->exception;
}

JSCallee *JSCallee_create(VM *vm, JSGlobalObject *ctx, JSScope *scope)
{
    JSCallee *callee = Heap_allocate(vm, sizeof *callee, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    callee->object.butterfly = NULL;
    callee->scopeChain = scope;
    JSCell_initialize(&callee->object.cell, JSGlobalObject_calleeStructure(ctx));
    ensureStillAlive(scope);
    return JSCell_finishCreation(vm, callee);
}
void JSCallee_setScope(VM *vm, JSCallee *callee, JSScope *scope)
{
    callee->scopeChain = scope;
    Heap_writeBarrierOwner(vm, &callee->object.cell);
}

static bool CachedCall_relink(CachedCall *c)
{
    CodeBlock *codeBlock = FunctionExecutable_prepareForExecution(c->functionExecutable->realm, c->functionExecutable, c->function, c->function->scopeChain, CodeForCall);
    if (!codeBlock)
        return false;
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    c->codeBlock = codeBlock;
    c->numParameters = codeBlock->numParameters;
    c->addressForCall = codeBlock->jitCode->entry.addressForCall;
    CodeBlock_linkIncomingCall(codeBlock, NULL, &c->base);
    return true;
}
bool CachedCall_begin(CachedCall *c, JSGlobalObject *ctx, JSFunction *function, uint32_t argumentCount)
{
    VM *vm = JSGlobalObject_vm(ctx);
    ASSERT(!VM_fields(vm)->exception);
    *c = (CachedCall){ .base.callSiteType = CallSiteType_CachedCall, .vm = vm, .function = function, .functionExecutable = (FunctionExecutable *)(void *)JSFunction_executable(function), .argumentCount = argumentCount };
    c->entryScope = VMEntryScope_enter(vm, __builtin_frame_address(0));
    if (!VM_isSafeToRecurseSoft(vm) || argumentCount > Interpreter_maxArguments)
        throwStackOverflowError(ctx);
    else if (CachedCall_relink(c))
        return true;
    VMEntryScope_exit(&c->entryScope);
    return false;
}
JSValue CachedCall_call(CachedCall *c, JSValue thisValue, const JSValue *args)
{
    if (__builtin_expect(!c->addressForCall, 0) && !CachedCall_relink(c))
        return ValueException;
    ProtoCallFrame proto;
    ProtoCallFrame_init(&proto, c->codeBlock, &c->function->object.cell, thisValue, NULL, c->argumentCount + 1, c->numParameters, args);
    return protectedResult(c->vm, vmEntryToJavaScript(c->addressForCall, c->vm, &proto));
}
void CachedCall_end(CachedCall *c)
{
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    c->addressForCall = NULL;
    VMEntryScope_exit(&c->entryScope);
}
void CachedCall_unlinkOrUpgrade(CachedCall *c, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    c->addressForCall = NULL;
    if (!newCodeBlock || c->codeBlock != oldCodeBlock)
        return;
    c->codeBlock = newCodeBlock;
    c->addressForCall = newCodeBlock->jitCode->entry.addressForCall;
    CodeBlock_linkIncomingCall(newCodeBlock, NULL, &c->base);
}

static bool MicrotaskCall_relink(MicrotaskCall *c, JSFunction *function)
{
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    CodeBlock *codeBlock = FunctionExecutable_prepareForExecution(c->functionExecutable->realm, c->functionExecutable, function, function->scopeChain, CodeForCall);
    if (!codeBlock)
        return false;
    c->codeBlock = codeBlock;
    c->numParameters = codeBlock->numParameters;
    c->addressForCall = codeBlock->jitCode->entry.addressForCall;
    CodeBlock_linkIncomingCall(codeBlock, NULL, &c->base);
    return true;
}
static void MicrotaskCall_clear(MicrotaskCall *c)
{
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    *c = (MicrotaskCall){ .base.callSiteType = CallSiteType_MicrotaskCall };
}
void MicrotaskCall_unlinkOrUpgrade(MicrotaskCall *c, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    if (SentinelNode_isOnList(&c->base.node))
        SentinelNode_remove(&c->base.node);
    c->addressForCall = NULL;
    if (!newCodeBlock || c->codeBlock != oldCodeBlock)
        return;
    c->codeBlock = newCodeBlock;
    c->numParameters = newCodeBlock->numParameters;
    c->addressForCall = newCodeBlock->jitCode->entry.addressForCall;
    CodeBlock_linkIncomingCall(newCodeBlock, NULL, &c->base);
}

/// The last hit first: a drain runs many jobs of one callback behind each other.
static MicrotaskCall *MicrotaskCallCache_find(MicrotaskCallCache *cache, const JSCell *executable)
{
    if (cache->entries[cache->lastHit].functionExecutable == (const void *)executable)
        return &cache->entries[cache->lastHit];
    for (uint32_t i = 0; i < VM_microtaskCallCacheSize; i++) {
        if (cache->entries[i].functionExecutable == (const void *)executable) {
            cache->lastHit = i;
            return &cache->entries[i];
        }
    }
    return NULL;
}
static MicrotaskCall *MicrotaskCallCache_nextEntryToReplace(MicrotaskCallCache *cache)
{
    MicrotaskCall *result = &cache->entries[cache->nextEntryIndex];
    cache->lastHit = cache->nextEntryIndex;
    cache->nextEntryIndex = (cache->nextEntryIndex + 1) & (VM_microtaskCallCacheSize - 1);
    return result;
}
JSValue MicrotaskCallCache_call(MicrotaskCallCache *cache, JSGlobalObject *ctx, JSValue function, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args)
{
    CallData data = getCallData(function);
    if (data.type == CallData_None) {
        throwNotAFunctionError(ctx, function);
        return ValueException;
    }
    JSObject *object = (JSObject *)(void *)JSValue_asCell(function);
    if (data.type == CallData_Native)
        return Interpreter_executeCall(object, &data, thisValue, context, argc, args);
    VM *vm = JSGlobalObject_vm(ctx);
    ASSERT(!VM_fields(vm)->exception);
    VM_ENTRY_SCOPE(vm);
    MicrotaskCall *c = MicrotaskCallCache_find(cache, &data.functionExecutable->cell);
    if (!c) {
        c = MicrotaskCallCache_nextEntryToReplace(cache);
        MicrotaskCall_clear(c);
        c->functionExecutable = data.functionExecutable;
    }
    if (!c->addressForCall && !MicrotaskCall_relink(c, (JSFunction *)(void *)object))
        return ValueException;
    ProtoCallFrame proto;
    ProtoCallFrame_init(&proto, c->codeBlock, &object->cell, thisValue, context, argc + 1, c->numParameters, args);
    return protectedResult(vm, vmEntryToJavaScript(c->addressForCall, vm, &proto));
}
void MicrotaskCallCache_clear(MicrotaskCallCache *cache)
{
    for (uint32_t i = 0; i < VM_microtaskCallCacheSize; i++)
        MicrotaskCall_clear(&cache->entries[i]);
}
void MicrotaskCallCache_reconcileWeakReferencesAtGCEnd(MicrotaskCallCache *cache)
{
    for (uint32_t i = 0; i < VM_microtaskCallCacheSize; i++) {
        MicrotaskCall *c = &cache->entries[i];
        if ((c->functionExecutable && !Heap_isMarked(c->functionExecutable)) || (c->codeBlock && !Heap_isMarked(c->codeBlock)))
            MicrotaskCall_clear(c);
    }
}
