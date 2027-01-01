/// The place of a call: which callee it knows, how it learns one and how it forgets it. After bytecode/CallLinkInfo.cpp, CallLinkInfo.h, CallLinkInfoBase.cpp, CallLinkInfoBase.h, CallVariant.cpp,
/// linkMonomorphicCall of bytecode/Repatch.cpp and linkFor, virtualForWithFunction and handleHostCall of bytecode/RepatchInlines.h (two-clause BSD). What writes machine code is in
/// CallLinkInfoJIT.c.
///
/// A compiler thread reads `stub`, `lastSeenCallee` and the four flags while the program runs, with a lock that the program does not take: each of them is written as a whole.
#include "CallLinkWanted.h"
#include "CallLinks.h"

CallMode CallLinkInfoBase_callModeFor(CallType type)
{
    switch (type) {
    case CallType_Call: case CallType_CallVarargs: case CallType_DirectCall: return CallMode_Regular;
    case CallType_TailCall: case CallType_TailCallVarargs: case CallType_DirectTailCall: return CallMode_Tail;
    case CallType_Construct: case CallType_ConstructVarargs: case CallType_DirectConstruct: return CallMode_Construct;
    case CallType_None: break;
    }
    __builtin_trap();
}
static CodeSpecializationKind specializationKind(const CallLinkInfo *info) { return CallLinkInfo_specializationKindFor((CallType)info->callType); }

static const void *virtualCallFor(VM *vm, CallMode mode)
{
    switch (mode) {
    case CallMode_Regular: return Options.useJIT ? JITThunks_get(vm, ThunkID_VirtualThunkForRegularCall) : LLInt_thunk(LLIntThunk_virtualCall);
    case CallMode_Tail: return Options.useJIT ? JITThunks_get(vm, ThunkID_VirtualThunkForTailCall) : LLInt_thunk(LLIntThunk_virtualTailCall);
    case CallMode_Construct: return Options.useJIT ? JITThunks_get(vm, ThunkID_VirtualThunkForConstruct) : LLInt_thunk(LLIntThunk_virtualConstruct);
    }
    __builtin_trap();
}

static void clearStub(VM *vm, CallLinkInfo *info)
{
    PolymorphicCallStubRoutine *stub = info->stub;
    if (!stub)
        return;
    PolymorphicCallStubRoutine_unlinkForcefully(stub);
    __atomic_store_n(&info->stub, NULL, __ATOMIC_RELAXED);
    GCAwareJITStubRoutine_deref(vm, &stub->base);
}
static void removeFromList(CallLinkInfoBase *base)
{
    if (SentinelNode_isOnList(&base->node))
        SentinelNode_remove(&base->node);
}
static void reset(VM *vm, CallLinkInfo *info)
{
    info->callee = 0;
    info->codeBlock = NULL;
    info->monomorphicCallDestination = NULL;
    info->hasSeenShouldRepatch = false;
    clearStub(vm, info);
    removeFromList(&info->base);
    info->mode = CallLinkInfo_Init;
}
static void revertCall(VM *vm, CallLinkInfo *info)
{
    if (__builtin_expect(!Options.useLLIntICs && !info->isOptimizing, 0))
        CallLinkInfo_setVirtualCall(vm, info);
    else
        reset(vm, info);
}
void CallLinkInfo_reset(VM *vm, CallLinkInfo *info) { reset(vm, info); }

void CallLinkInfo_initialize(CallLinkInfo *info, VM *vm, CodeBlock *owner, CallType type, CodeOrigin origin)
{
    *info = (CallLinkInfo){ .base.callSiteType = CallSiteType_CallLinkInfo, .mode = CallLinkInfo_Init, .callType = (uint8_t)type, .owner = &owner->cell, .codeOrigin = origin };
    if (__builtin_expect(!Options.useLLIntICs, 0))
        CallLinkInfo_setVirtualCall(vm, info);
}
void CallLinkInfo_destroy(VM *vm, CallLinkInfo *info)
{
    clearStub(vm, info);
    removeFromList(&info->base);
}

void CallLinkInfo_setVirtualCall(VM *vm, CallLinkInfo *info)
{
    reset(vm, info);
    info->callee = CallLinkInfo_polymorphicCalleeMask;
    info->monomorphicCallDestination = virtualCallFor(vm, CallLinkInfoBase_callModeFor((CallType)info->callType));
    __atomic_store_n(&info->clearedByVirtual, true, __ATOMIC_RELAXED);
    info->mode = CallLinkInfo_Virtual;
}
void CallLinkInfo_setStub(VM *vm, CallLinkInfo *info, PolymorphicCallStubRoutine *stub, const void *thunk)
{
    clearStub(vm, info);
    __atomic_store_n(&info->stub, stub, __ATOMIC_RELEASE);
    info->callee = CallLinkInfo_polymorphicCalleeMask;
    info->codeBlock = NULL;
    info->monomorphicCallDestination = thunk;
    removeFromList(&info->base);
    info->mode = CallLinkInfo_Polymorphic;
}

ArityCheckMode CallLinkInfo_arityCheckOf(const CodeBlock *codeBlock, const void *target) { return codeBlock->jitCode->entry.addressForCall == target ? ArityCheckNotRequired : MustCheckArity; }
const void *CallLinkInfo_addressForCall(const CodeBlock *codeBlock, ArityCheckMode arity)
{
    const JITEntryPoints *entry = &codeBlock->jitCode->entry;
    return arity == MustCheckArity ? entry->addressForCallWithArityCheck : entry->addressForCall;
}

static void unlinkOrUpgradeImpl(VM *vm, CallLinkInfo *info, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    removeFromList(&info->base);
    switch ((CallLinkInfoMode)info->mode) {
    case CallLinkInfo_Monomorphic:
        if (newCodeBlock && oldCodeBlock == info->codeBlock) {
            const void *target = CallLinkInfo_addressForCall(newCodeBlock, CallLinkInfo_arityCheckOf(oldCodeBlock, info->monomorphicCallDestination));
            info->codeBlock = newCodeBlock;
            info->monomorphicCallDestination = target;
            CodeBlock_linkIncomingCall(newCodeBlock, NULL, &info->base);
            return;
        }
        revertCall(vm, info);
        break;
    case CallLinkInfo_Polymorphic:
        revertCall(vm, info);
        break;
    case CallLinkInfo_Init: case CallLinkInfo_Virtual:
        break;
    }
    ASSERT(!SentinelNode_isOnList(&info->base.node));
}
void CallLinkInfo_unlinkOrUpgrade(VM *vm, CallLinkInfoBase *base, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    switch ((CallSiteType)base->callSiteType) {
    case CallSiteType_CallLinkInfo: unlinkOrUpgradeImpl(vm, (CallLinkInfo *)(void *)base, oldCodeBlock, newCodeBlock); return;
    case CallSiteType_PolymorphicCallNode: PolymorphicCallNode_unlinkOrUpgrade(vm, (PolymorphicCallNode *)(void *)base, oldCodeBlock, newCodeBlock); return;
    case CallSiteType_DirectCall: DirectCallLinkInfo_unlinkOrUpgrade(vm, (DirectCallLinkInfo *)(void *)base, oldCodeBlock, newCodeBlock); return;
    case CallSiteType_CachedCall: CachedCall_unlinkOrUpgrade((CachedCall *)(void *)base, oldCodeBlock, newCodeBlock); return;
    case CallSiteType_MicrotaskCall: MicrotaskCall_unlinkOrUpgrade((MicrotaskCall *)(void *)base, oldCodeBlock, newCodeBlock); return;
    }
    __builtin_trap();
}

static void forgetCallee(CallLinkInfo *info, const JSCell *callee)
{
    if (callee->type == JSFunctionType && Heap_isMarked(JSFunction_executable((const JSFunction *)(const void *)callee)))
        __atomic_store_n(&info->hasSeenClosure, true, __ATOMIC_RELAXED);
    else
        __atomic_store_n(&info->clearedByGC, true, __ATOMIC_RELAXED);
}
void CallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, CallLinkInfo *info)
{
    switch ((CallLinkInfoMode)info->mode) {
    case CallLinkInfo_Init: case CallLinkInfo_Virtual:
        break;
    case CallLinkInfo_Polymorphic:
        if (info->stub && !PolymorphicCallStubRoutine_reconcileWeakReferencesAtGCEnd(info->stub)) {
            unlinkOrUpgradeImpl(vm, info, NULL, NULL);
            __atomic_store_n(&info->clearedByGC, true, __ATOMIC_RELAXED);
        }
        break;
    case CallLinkInfo_Monomorphic: {
        const JSCell *callee = (const JSCell *)info->callee;
        if (callee && !Heap_isMarked(callee)) {
            forgetCallee(info, callee);
            unlinkOrUpgradeImpl(vm, info, NULL, NULL);
        }
        break;
    }
    }
    if (info->lastSeenCallee && !Heap_isMarked(info->lastSeenCallee)) {
        forgetCallee(info, &info->lastSeenCallee->cell);
        __atomic_store_n(&info->lastSeenCallee, NULL, __ATOMIC_RELAXED);
    }
}
bool CallLinkInfo_hasDeadWeakReferenceAtGCEnd(const CallLinkInfo *info)
{
    switch ((CallLinkInfoMode)info->mode) {
    case CallLinkInfo_Init: case CallLinkInfo_Virtual:
        break;
    case CallLinkInfo_Polymorphic:
        if (info->stub && PolymorphicCallStubRoutine_hasDeadWeakReferenceAtGCEnd(info->stub))
            return true;
        break;
    case CallLinkInfo_Monomorphic:
        if (info->callee && !Heap_isMarked((const void *)info->callee))
            return true;
        break;
    }
    return info->lastSeenCallee && !Heap_isMarked(info->lastSeenCallee);
}
void CallLinkInfo_forEachDependentCell(const CallLinkInfo *info, void (*each)(void *opaque, JSCell *cell), void *opaque)
{
    if (CallLinkInfo_isLinked(info)) {
        if (info->stub) {
            for (uint32_t i = 0; i < info->stub->nodeCount; i++)
                each(opaque, info->stub->slots[i].calleeOrExecutable);
        } else
            each(opaque, (JSCell *)info->callee);
    }
    if (info->lastSeenCallee)
        each(opaque, &info->lastSeenCallee->cell);
}
void CallLinkInfo_updateMaxArgumentCountIncludingThisForVarargs(CallLinkInfo *info, uint32_t argumentCountIncludingThis)
{
    if (info->maxArgumentCountIncludingThisForVarargs < argumentCountIncludingThis)
        __atomic_store_n(&info->maxArgumentCountIncludingThisForVarargs, (uint8_t)(argumentCountIncludingThis < UINT8_MAX ? argumentCountIncludingThis : UINT8_MAX), __ATOMIC_RELAXED);
}

JSFunction *CallVariant_function(CallVariant v) { return v.callee && v.callee->type == JSFunctionType ? (JSFunction *)(void *)v.callee : NULL; }
static bool isExecutable(const JSCell *cell) { return cell && cell->type >= NativeExecutableType && cell->type <= FunctionExecutableType; }
bool CallVariant_isClosureCall(CallVariant v) { return isExecutable(v.callee); }
JSCell *CallVariant_executable(CallVariant v)
{
    JSFunction *function = CallVariant_function(v);
    return function ? JSFunction_executable(function) : isExecutable(v.callee) ? v.callee : NULL;
}
FunctionExecutable *CallVariant_functionExecutable(CallVariant v)
{
    JSCell *executable = CallVariant_executable(v);
    return executable && executable->type == FunctionExecutableType ? (FunctionExecutable *)(void *)executable : NULL;
}
uint32_t CallVariant_intrinsicFor(CallVariant v, CodeSpecializationKind kind)
{
    JSCell *executable = CallVariant_executable(v);
    if (!executable || kind != CodeForCall)
        return NoIntrinsic;
    return executable->type == NativeExecutableType ? ((NativeExecutable *)(void *)executable)->intrinsic : ((FunctionExecutable *)(void *)executable)->intrinsic;
}
CallVariant CallVariant_despecifiedClosure(CallVariant v)
{
    JSFunction *function = CallVariant_function(v);
    return function ? (CallVariant){ JSFunction_executable(function) } : v;
}
bool CallVariant_merge(CallVariant *into, CallVariant other)
{
    if (into->callee == other.callee)
        return true;
    if (CallVariant_executable(*into) != CallVariant_executable(other))
        return false;
    *into = CallVariant_despecifiedClosure(*into);
    return true;
}
void CallVariant_filter(CallVariant *v, JSValue value)
{
    if (!v->callee)
        return;
    JSCell *cell = JSValue_isCell(value) ? JSValue_asCell(value) : NULL;
    if (!CallVariant_isClosureCall(*v)) {
        if (v->callee != cell)
            v->callee = NULL;
        return;
    }
    v->callee = cell && cell->type == JSFunctionType && JSFunction_executable((JSFunction *)(void *)cell) == v->callee ? cell : NULL;
}
bool CallVariant_isStillLive(CallVariant v) { return !v.callee || Heap_isMarked(v.callee); }

static CodeBlock *ownerForSlowPath(const CallLinkInfo *info, const CallFrame *calleeFrame) { return info->owner ? (CodeBlock *)(void *)info->owner : calleeFrame->callerFrame->codeBlock; }

static void linkMonomorphicCall(VM *vm, CodeBlock *owner, CallLinkInfo *info, CodeBlock *calleeCodeBlock, JSFunction *callee, const void *target)
{
    ASSERT(!info->stub);
    if (__builtin_expect(Options.forceICFailure, 0))
        return;
    ASSERT(!CallLinkInfo_isLinked(info));
    info->callee = (uintptr_t)callee;
    info->codeBlock = calleeCodeBlock;
    info->monomorphicCallDestination = target;
    info->mode = CallLinkInfo_Monomorphic;
    __atomic_store_n(&info->lastSeenCallee, &callee->object, __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, &owner->cell, JSValue_fromCell(callee));
    if (calleeCodeBlock)
        CodeBlock_linkIncomingCall(calleeCodeBlock, &owner->cell, &info->base);
    if (specializationKind(info) == CodeForConstruct && info->isOptimizing)
        CallLinkInfo_setVirtualCall(vm, info);
}

typedef struct Caller { CodeBlock *codeBlock; BytecodeIndex index; } Caller;
static Caller retrieveCaller(CodeBlock *owner, const CallLinkInfo *info)
{
    InlineCallFrame *merged = info->codeOrigin.inlineCallFrame;
    return (Caller){ merged ? merged->baselineCodeBlock : owner, info->codeOrigin.bytecodeIndex };
}
static const void *throwNotCallable(CodeBlock *owner, CallFrame *calleeFrame, const CallLinkInfo *info, JSValue callee)
{
    Caller caller = retrieveCaller(owner, info);
    JSGlobalObject *realm = caller.codeBlock->globalObject;
    calleeFrame->callee = JSValue_fromCell(JSGlobalObject_zombieFrameCallee(realm));
    if (specializationKind(info) == CodeForCall)
        throwNotAFunctionErrorAt(realm, callee, caller.codeBlock, caller.index);
    else
        throwNotAConstructorErrorAt(realm, callee, caller.codeBlock, caller.index);
    return NULL;
}
/// Behind the call `info` may be gone: the callee may have run a script that threw the code of the caller away.
static const void *handleHostCall(VM *vm, CodeBlock *owner, CallFrame *calleeFrame, const CallLinkInfo *info)
{
    CodeSpecializationKind kind = specializationKind(info);
    JSValue callee = calleeFrame->callee;
    CallData data = kind == CodeForCall ? getCallData(callee) : getConstructData(callee);
    ASSERT(data.type != CallData_JS);
    calleeFrame->codeBlock = NULL;
    if (data.type == CallData_None)
        return throwNotCallable(owner, calleeFrame, info, callee);
    bool isCallable;
    return Interpreter_callHost(vm, calleeFrame, kind, &isCallable) ? llint_get_host_call_return_value : NULL;
}

/// A callable proxy whose handler, as far as its cache knows, has no trap `apply`. Runs nothing.
static JSObject *callTargetIfKnownToHaveNoApplyTrap(const ProxyObject *proxy)
{
    JSValue handler = proxy->internalFields[ProxyObject_Handler];
    if (!(proxy->object.cell.flags & ImplementsDefaultHasInstance) || !JSValue_isCell(handler) || proxy->handlerTrapsOffsetsCache[HandlerTrap_Apply] != ProxyHandlerOffset_hasNoTrap)
        return NULL;
    const JSObject *object = (const JSObject *)(const void *)JSValue_asCell(handler);
    if (object->cell.structureID != proxy->handlerStructureID)
        return NULL;
    JSValue prototype = Structure_storedPrototype(JSCell_structure(&object->cell), object);
    if (!JSValue_isCell(prototype) || JSValue_asCell(prototype)->structureID != proxy->handlerPrototypeStructureID)
        return NULL;
    return (JSObject *)(void *)JSValue_asCell(proxy->internalFields[ProxyObject_Target]);
}
static bool forwardProxyCallToTarget(CallFrame *calleeFrame, CodeSpecializationKind kind)
{
    JSValue target = calleeFrame->callee;
    if (kind != CodeForCall)
        return false;
    while (JSValue_isCell(target) && JSValue_asCell(target)->type == ProxyObjectType) {
        JSObject *next = callTargetIfKnownToHaveNoApplyTrap((const ProxyObject *)(const void *)JSValue_asCell(target));
        if (!next)
            break;
        target = JSValue_fromCell(next);
    }
    if (target == calleeFrame->callee)
        return false;
    calleeFrame->callee = target;
    return true;
}
static JSFunction *functionOf(JSValue value) { return JSValue_isCell(value) && JSValue_asCell(value)->type == JSFunctionType ? (JSFunction *)(void *)JSValue_asCell(value) : NULL; }
/// False: an exception. The code of a script goes into the frame.
static bool prepareCallee(CodeBlock *owner, CallFrame *calleeFrame, const CallLinkInfo *info, JSFunction *callee, JSCell *executable, CodeSpecializationKind kind)
{
    if (executable->type == NativeExecutableType)
        return true;
    FunctionExecutable *function = (FunctionExecutable *)(void *)executable;
    if (kind == CodeForConstruct && function->unlinkedExecutable->constructAbility == ConstructAbility_CannotConstruct) {
        throwNotCallable(owner, calleeFrame, info, calleeFrame->callee);
        return false;
    }
    CodeBlock *codeBlock = FunctionExecutable_prepareForExecution(function->realm, function, callee, callee->scopeChain, kind);
    calleeFrame->codeBlock = codeBlock;
    return codeBlock;
}

const void *linkFor(CallFrame *calleeFrame, CallLinkInfo *info)
{
    CodeBlock *owner = ownerForSlowPath(info, calleeFrame), *codeBlock = NULL;
    VM *vm = owner->vm;
    CodeSpecializationKind kind = specializationKind(info);
    JSFunction *callee = functionOf(calleeFrame->callee);
    if (!callee)
        return forwardProxyCallToTarget(calleeFrame, kind) ? virtualForWithFunction(calleeFrame, info) : handleHostCall(vm, owner, calleeFrame, info);
    JSCell *executable = JSFunction_executable(callee);
    ArityCheckMode arity = MustCheckArity;
    if (!prepareCallee(owner, calleeFrame, info, callee, executable, kind))
        return NULL;
    if (executable->type != NativeExecutableType) {
        codeBlock = calleeFrame->codeBlock;
        if (calleeFrame->argumentCountIncludingThis >= codeBlock->numParameters && !CallLinkInfo_isVarargsCallType((CallType)info->callType))
            arity = ArityCheckNotRequired;
    }
    const void *target = Executable_entrypointFor(executable, kind, arity == MustCheckArity);
    switch ((CallLinkInfoMode)info->mode) {
    case CallLinkInfo_Init:
        if (!info->hasSeenShouldRepatch)
            info->hasSeenShouldRepatch = true;
        else
            linkMonomorphicCall(vm, owner, info, codeBlock, callee, target);
        break;
    case CallLinkInfo_Monomorphic: case CallLinkInfo_Polymorphic:
        if (kind == CodeForCall)
            linkPolymorphicCall(calleeFrame, info, (CallVariant){ &callee->object.cell });
        else
            CallLinkInfo_setVirtualCall(vm, info);
        break;
    case CallLinkInfo_Virtual:
        break;
    }
    return target;
}
const void *virtualForWithFunction(CallFrame *calleeFrame, CallLinkInfo *info)
{
    CodeBlock *owner = ownerForSlowPath(info, calleeFrame);
    CodeSpecializationKind kind = specializationKind(info);
    JSFunction *callee = functionOf(calleeFrame->callee);
    if (!callee && forwardProxyCallToTarget(calleeFrame, kind))
        callee = functionOf(calleeFrame->callee);
    if (!callee)
        return handleHostCall(owner->vm, owner, calleeFrame, info);
    JSCell *executable = JSFunction_executable(callee);
    return prepareCallee(owner, calleeFrame, info, callee, executable, kind) ? Executable_entrypointFor(executable, kind, true) : NULL;
}
