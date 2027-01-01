/// Promises. After runtime/JSPromise.cpp, JSPromiseReaction.cpp and JSFunctionWithFields.cpp of JavaScriptCore in Bun's version (two-clause BSD).
#include "JSPromise.h"
#include "frame.h"
#include <stdlib.h>

static VM *vmOf(const JSPromise *p) { return MarkedBlock_blockFor(JSCell_structure(&p->object.cell))->vm; }
static JSGlobalObject *realmOf(const JSPromise *p) { return JSCell_structure(&p->object.cell)->realm; }
static JSPromise *asPromise(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == JSPromiseType ? (JSPromise *)(void *)JSValue_asCell(v) : NULL; }
static JSObject *asObject(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType ? (JSObject *)(void *)JSValue_asCell(v) : NULL; }
static JSValue valueOf(const void *cell) { return cell ? JSValue_fromCell(cell) : ValueUndefined; }
static bool isNone(JSValue v) { return v == ValueEmpty || v == ValueUndefined; }

static uint64_t packed(const void *cell, uint64_t above) { return (uint64_t)(uintptr_t)cell | above << JSPromise_flagsShift; }
static void setPacked(VM *vm, JSPromise *p, uint16_t flags, const void *cell)
{
    __atomic_store_n(&p->packed, packed(cell, flags), __ATOMIC_RELEASE);
    if (cell)
        Heap_writeBarrierOwner(vm, &p->object.cell);
}
static void setSlot(VM *vm, JSPromise *p, JSValue v) { WriteBarrier_setSlot(vm, &p->slot, &p->object.cell, v); }
static JSPromiseReaction *nextOf(const JSPromiseReaction *r) { return (JSPromiseReaction *)(uintptr_t)(r->next & ((UINT64_C(1) << JSPromise_flagsShift) - 1)); }
static InternalMicrotask taskOf(const JSPromiseReaction *r) { return (InternalMicrotask)(uint8_t)(r->next >> JSPromise_flagsShift); }
static InlineReactionKind kindOf(uint16_t flags) { return (InlineReactionKind)((flags & JSPromise_inlineReactionKindMask) >> JSPromise_inlineReactionKindShift); }

static void setHead(JSCell *cell, const Structure *s)
{
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __builtin_memcpy(cell, &head, sizeof head);
}
static void *allocate(VM *vm, Structure *s, size_t size)
{
    JSCell *cell = Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    __builtin_memset(cell, 0, size);
    setHead(cell, s);
    return cell;
}
JSPromise *JSPromise_create(VM *vm, Structure *structure)
{
    JSPromise *p = allocate(vm, structure, sizeof *p);
    p->slot = ValueEmpty;
    return JSCell_finishCreation(vm, p);
}
static JSPromiseReaction *slim(VM *vm, JSValue promise, InternalMicrotask task, JSValue handlerOrContext, bool bit, JSPromiseReaction *next)
{
    JSSlimPromiseReaction *r = allocate(vm, VM_promises(vm)->slimReactionStructure, sizeof *r);
    r->base.promise = promise;
    r->base.next = packed(next, task);
    r->handlerOrContext = handlerOrContext;
    if (bit)
        r->base.cell.flags |= TypeInfoPerCellBit;
    return JSCell_finishCreation(vm, &r->base);
}
static JSPromiseReaction *full(VM *vm, JSValue promise, JSValue onFulfilled, JSValue onRejected, JSValue context, JSPromiseReaction *next)
{
    JSFullPromiseReaction *r = allocate(vm, VM_promises(vm)->fullReactionStructure, sizeof *r);
    r->base.promise = promise;
    r->base.next = packed(next, 0);
    r->onFulfilled = onFulfilled;
    r->onRejected = onRejected;
    r->context = context;
    if (context != ValueUndefined)
        r->base.cell.flags |= TypeInfoPerCellBit;
    return JSCell_finishCreation(vm, &r->base);
}

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void JSPromise_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSPromise *p = (JSPromise *)(void *)cell;
    JSObject_visitChildren(cell, v);
    JSCell *pointer = JSPromise_pointer(&(JSPromise){ .packed = __atomic_load_n(&p->packed, __ATOMIC_ACQUIRE) });
    if (pointer)
        SlotVisitor_appendCell(v, pointer);
    SlotVisitor_append(v, __atomic_load_n(&p->slot, __ATOMIC_RELAXED));
}
void JSPromiseReaction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSPromiseReaction *r = (JSPromiseReaction *)(void *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    SlotVisitor_append(v, r->promise);
    if (nextOf(r))
        SlotVisitor_appendCell(v, nextOf(r));
}
void JSSlimPromiseReaction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSPromiseReaction_visitChildren(cell, v);
    SlotVisitor_append(v, ((JSSlimPromiseReaction *)(void *)cell)->handlerOrContext);
}
void JSFullPromiseReaction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSFullPromiseReaction *r = (JSFullPromiseReaction *)(void *)cell;
    JSPromiseReaction_visitChildren(cell, v);
    SlotVisitor_append(v, r->onFulfilled);
    SlotVisitor_append(v, r->onRejected);
    SlotVisitor_append(v, r->context);
}
void JSFunction_visitChildren(JSCell *cell, SlotVisitor *v);
void JSFunctionWithFields_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSFunction_visitChildren(cell, v);
    SlotVisitor_append(v, ((JSFunctionWithFields *)(void *)cell)->internalFields[0]);
    SlotVisitor_append(v, ((JSFunctionWithFields *)(void *)cell)->internalFields[1]);
}
extern const ClassInfo JSSlimPromiseReaction_info, JSFullPromiseReaction_info;
void VMPromises_initialize(VM *vm)
{
    VMPromises *all = VM_promises(vm);
    all->slimReactionStructure = Structure_create(vm, NULL, ValueNull, (TypeInfo){ JSSlimPromiseReactionType, 0 }, &JSSlimPromiseReaction_info, 0, 0);
    all->fullReactionStructure = Structure_create(vm, NULL, ValueNull, (TypeInfo){ JSFullPromiseReactionType, 0 }, &JSFullPromiseReaction_info, 0, 0);
}

void JSPromise_markAsHandled(JSPromise *p) { p->packed |= (uint64_t)JSPromise_isHandledFlag << JSPromise_flagsShift; }

static void setInline(VM *vm, JSPromise *p, InlineReactionKind kind, InternalMicrotask task, uint16_t extra, const void *cell, JSValue slot)
{
    setSlot(vm, p, slot);
    setPacked(vm, p, (uint16_t)(JSPromise_flags(p) | JSPromise_isHandledFlag | extra | kind << JSPromise_inlineReactionKindShift | task << JSPromise_inlineReactionMicrotaskShift), cell);
}
enum { inlineFlags = JSPromise_inlineReactionKindMask | JSPromise_inlineReactionMicrotaskMask | JSPromise_inlineReactionAsyncContextFlag };
static JSPromiseReaction *spillInlineReaction(VM *vm, JSPromise *p)
{
    uint16_t flags = JSPromise_flags(p);
    InlineReactionKind kind = kindOf(flags);
    InternalMicrotask task = kind == InlineReaction_InternalMicrotask ? (InternalMicrotask)((flags & JSPromise_inlineReactionMicrotaskMask) >> JSPromise_inlineReactionMicrotaskShift) : InternalMicrotask_None;
    bool bit = kind == InlineReaction_InternalMicrotask ? flags & JSPromise_inlineReactionAsyncContextFlag : kind == InlineReaction_FulfillHandler;
    JSPromiseReaction *r = slim(vm, valueOf(JSPromise_pointer(p)), task, p->slot, bit, NULL);
    p->slot = ValueEmpty;
    setPacked(vm, p, flags & (uint16_t)~inlineFlags, r);
    return r;
}
static JSPromiseReaction *reactionHead(VM *vm, JSPromise *p)
{
    return kindOf(JSPromise_flags(p)) != InlineReaction_None ? spillInlineReaction(vm, p) : (JSPromiseReaction *)(void *)JSPromise_pointer(p);
}
static bool hasNoReaction(const JSPromise *p) { return kindOf(JSPromise_flags(p)) == InlineReaction_None && !JSPromise_pointer(p); }
static void addReaction(VM *vm, JSPromise *p, JSPromiseReaction *r) { setPacked(vm, p, JSPromise_flags(p) | JSPromise_isHandledFlag, r); }

void JSPromise_performPromiseThen(JSGlobalObject *ctx, JSPromise *p, JSValue onFulfilled, JSValue onRejected, JSValue promiseOrCapability)
{
    VM *vm = vmOf(p);
    bool fulfilledCallable = JSValue_isCallable(onFulfilled), rejectedCallable = JSValue_isCallable(onRejected);
    JSValue asyncContext = *VM_asyncContext(vm);
    bool hasAsyncContext = asyncContext != ValueUndefined;
    uint8_t payloadFlags = hasAsyncContext ? promiseReactionJobAsyncContextFlag : 0;
    JSPromiseStatus status = JSPromise_status(p);
    if (status == JSPromise_Pending) {
        bool onlyFulfill = fulfilledCallable && !rejectedCallable, onlyReject = !fulfilledCallable && rejectedCallable;
        if (!hasAsyncContext && hasNoReaction(p) && (onlyFulfill || onlyReject) && asPromise(promiseOrCapability)) {
            setInline(vm, p, onlyFulfill ? InlineReaction_FulfillHandler : InlineReaction_RejectHandler, InternalMicrotask_None, 0, JSValue_asCell(promiseOrCapability), onlyFulfill ? onFulfilled : onRejected);
            return;
        }
        JSPromiseReaction *existing = reactionHead(vm, p);
        if (hasAsyncContext)
            addReaction(vm, p, full(vm, promiseOrCapability, fulfilledCallable ? onFulfilled : ValueUndefined, rejectedCallable ? onRejected : ValueUndefined, asyncContext, existing));
        else if (onlyFulfill || onlyReject)
            addReaction(vm, p, slim(vm, promiseOrCapability, InternalMicrotask_None, onlyFulfill ? onFulfilled : onRejected, onlyFulfill, existing));
        else if (fulfilledCallable)
            addReaction(vm, p, full(vm, promiseOrCapability, onFulfilled, onRejected, ValueUndefined, existing));
        else
            addReaction(vm, p, slim(vm, promiseOrCapability, InternalMicrotask_PromiseResolveWithoutHandlerJob, ValueUndefined, false, existing));
        return;
    }
    JSValue settled = p->slot;
    if (status == JSPromise_Rejected && !JSPromise_isHandled(p))
        JSGlobalObject_promiseRejectionTracker(ctx, p, true);
    if (status == JSPromise_Rejected ? rejectedCallable : fulfilledCallable)
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseReactionJob, (uint8_t)(status | payloadFlags), promiseOrCapability, status == JSPromise_Rejected ? onRejected : onFulfilled, settled, asyncContext);
    else
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveWithoutHandlerJob, (uint8_t)status, promiseOrCapability, settled, ValueUndefined, ValueUndefined);
    if (status == JSPromise_Rejected)
        JSPromise_markAsHandled(p);
}
void JSPromise_performPromiseThenWithInternalMicrotask(VM *vm, JSPromise *p, InternalMicrotask task, JSCell *cell, JSValue context, JSValue asyncContext)
{
    bool hasAsyncContext = !isNone(asyncContext);
    if (hasAsyncContext && cell)
        abort();
    JSPromiseStatus status = JSPromise_status(p);
    if (status == JSPromise_Pending) {
        if (hasNoReaction(p) && (!hasAsyncContext || JSValue_isCell(asyncContext))) {
            setInline(vm, p, InlineReaction_InternalMicrotask, task, hasAsyncContext ? JSPromise_inlineReactionAsyncContextFlag : 0, hasAsyncContext ? JSValue_asCell(asyncContext) : cell, context);
            return;
        }
        JSPromiseReaction *existing = reactionHead(vm, p);
        addReaction(vm, p, slim(vm, hasAsyncContext ? asyncContext : valueOf(cell), task, context, hasAsyncContext, existing));
        return;
    }
    JSGlobalObject *ctx = realmOf(p);
    if (status == JSPromise_Rejected && !JSPromise_isHandled(p))
        JSGlobalObject_promiseRejectionTracker(ctx, p, true);
    JSGlobalObject_queueMicrotask(ctx, task, (uint8_t)status, valueOf(cell), p->slot, context, asyncContext);
    if (status == JSPromise_Rejected)
        JSPromise_markAsHandled(p);
}

static void queueReaction(JSGlobalObject *ctx, JSPromiseStatus status, JSPromiseReaction *r, JSValue argument)
{
    if (r->cell.type == JSSlimPromiseReactionType) {
        JSValue handlerOrContext = ((JSSlimPromiseReaction *)r)->handlerOrContext;
        bool bit = r->cell.flags & TypeInfoPerCellBit;
        if (taskOf(r) != InternalMicrotask_None)
            JSGlobalObject_queueMicrotask(ctx, taskOf(r), (uint8_t)status, bit ? ValueUndefined : r->promise, argument, handlerOrContext, bit ? r->promise : ValueEmpty);
        else if (bit == (status == JSPromise_Fulfilled))
            JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseReactionJob, (uint8_t)status, r->promise, handlerOrContext, argument, ValueUndefined);
        else
            JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveWithoutHandlerJob, (uint8_t)status, r->promise, argument, ValueUndefined, ValueUndefined);
        return;
    }
    JSFullPromiseReaction *f = (JSFullPromiseReaction *)r;
    JSValue handler = status == JSPromise_Fulfilled ? f->onFulfilled : f->onRejected;
    bool bit = r->cell.flags & TypeInfoPerCellBit;
    if (handler == ValueUndefined)
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveWithoutHandlerJob, (uint8_t)status, r->promise, argument, ValueUndefined, ValueUndefined);
    else
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseReactionJob, (uint8_t)(status | (bit ? promiseReactionJobAsyncContextFlag : 0)), r->promise, handler, argument, f->context);
}
static void triggerPromiseReactions(VM *vm, JSGlobalObject *ctx, JSPromiseStatus status, JSPromiseReaction *head, JSValue argument)
{
    JSPromiseReaction *previous = NULL;
    for (JSPromiseReaction *r = head, *next; r; r = next) {
        next = nextOf(r);
        r->next = packed(previous, taskOf(r));
        Heap_writeBarrierOwner(vm, &r->cell);
        previous = r;
    }
    for (JSPromiseReaction *r = previous, *next; r; r = next) {
        next = nextOf(r);
        queueReaction(ctx, status, r, argument);
    }
}
static void settle(VM *vm, JSPromise *p, JSPromiseStatus status, JSValue argument)
{
    JSGlobalObject *ctx = realmOf(p);
    uint16_t flags = JSPromise_flags(p), settled = (uint16_t)((flags & (uint16_t)~inlineFlags) | status);
    JSCell *cell = JSPromise_pointer(p);
    JSValue slot = p->slot;
    InlineReactionKind kind = kindOf(flags);
    setSlot(vm, p, argument);
    setPacked(vm, p, settled, NULL);
    switch (kind) {
    case InlineReaction_InternalMicrotask: {
        bool isContext = flags & JSPromise_inlineReactionAsyncContextFlag;
        JSGlobalObject_queueMicrotask(ctx, (InternalMicrotask)((flags & JSPromise_inlineReactionMicrotaskMask) >> JSPromise_inlineReactionMicrotaskShift), (uint8_t)status, isContext ? ValueUndefined : valueOf(cell),
            argument, slot, isContext ? valueOf(cell) : ValueEmpty);
        return;
    }
    case InlineReaction_FulfillHandler:
    case InlineReaction_RejectHandler:
        if ((status == JSPromise_Fulfilled) == (kind == InlineReaction_FulfillHandler))
            JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseReactionJob, (uint8_t)status, valueOf(cell), slot, argument, ValueUndefined);
        else
            JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveWithoutHandlerJob, (uint8_t)status, valueOf(cell), argument, ValueUndefined, ValueUndefined);
        return;
    case InlineReaction_None:
        if (status == JSPromise_Rejected && !(flags & JSPromise_isHandledFlag))
            JSGlobalObject_promiseRejectionTracker(ctx, p, false);
        if (cell)
            triggerPromiseReactions(vm, ctx, status, (JSPromiseReaction *)(void *)cell, argument);
        return;
    }
}
void JSPromise_fulfillPromise(VM *vm, JSPromise *p, JSValue value) { settle(vm, p, JSPromise_Fulfilled, value); }
void JSPromise_rejectPromise(VM *vm, JSPromise *p, JSValue reason) { settle(vm, p, JSPromise_Rejected, reason); }

bool isDefinitelyNonThenable(JSObject *o, JSGlobalObject *ctx)
{
    enum { NotComputed, NonThenable, MaybeThenable, Uncacheable };
    const uint32_t mask = UINT32_C(3) << Structure_definitelyNonThenableStateShift;
    if (!WatchpointSet_isStillValid(&JSGlobalObject_watchpoints(ctx)->promiseThenWatchpointSet))
        return false;
    Structure *s = JSCell_structure(&o->cell);
    uint32_t state = (Structure_loadBitField(s) & mask) >> Structure_definitelyNonThenableStateShift;
    if (state == NonThenable && s->realm == ctx)
        return true;
    if (state == MaybeThenable)
        return false;
    bool result = true;
    for (Structure *at = s; at;) {
        if (Structure_hasAnyOfBitFieldFlags(at, Structure_hasSpecialProperties) || Structure_typeInfo(at).flags & (GetOwnPropertySlotIsImpureForPropertyAbsence | OverridesGetPrototype) || !Structure_hasMonoProto(at)) {
            result = false;
            break;
        }
        at = JSValue_isCell(at->prototype) ? JSCell_structure(JSValue_asCell(at->prototype)) : NULL;
    }
    if (state == NotComputed && !Structure_isDictionary(s)) {
        bool isShort = !JSValue_isCell(s->prototype) || (s->realm && JSValue_asCell(s->prototype) == &JSGlobalObject_objectPrototype(s->realm)->cell);
        uint32_t old = Structure_loadBitField(s), next = (uint32_t)(!result ? MaybeThenable : isShort ? NonThenable : Uncacheable) << Structure_definitelyNonThenableStateShift;
        while (!__atomic_compare_exchange_n(&s->bitField, &old, (old & ~mask) | next, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            ;
    }
    return result;
}
bool JSPromise_isThenFastAndNonObservable(JSPromise *p)
{
    JSGlobalObject *ctx = realmOf(p);
    Structure *s = JSCell_structure(&p->object.cell);
    if (!WatchpointSet_isStillValid(&JSGlobalObject_watchpoints(ctx)->promiseThenWatchpointSet))
        return false;
    if (s == JSGlobalObject_promiseStructure(ctx))
        return true;
    if (Structure_storedPrototype(s, &p->object) != JSValue_fromCell(JSGlobalObject_promisePrototype(ctx)))
        return false;
    VM *vm = vmOf(p);
    return JSObject_getDirect(vm, &p->object, VM_promiseName(vm, PromiseName_then), NULL) == ValueEmpty;
}
/// promiseSpeciesWatchpointIsValid: nobody has touched Promise.prototype.constructor and Promise[Symbol.species], and this promise has no `constructor` of its own.
bool promiseSpeciesConstructor_isUntouched(JSPromise *p)
{
    VM *vm = vmOf(p);
    JSGlobalObject *ctx = realmOf(p);
    Structure *s = JSCell_structure(&p->object.cell);
    if (WatchpointSet_state(&JSGlobalObject_watchpoints(ctx)->promiseSpeciesWatchpointSet) != IsWatched)
        return false;
    return s == JSGlobalObject_promiseStructure(ctx) || (Structure_storedPrototype(s, &p->object) == JSValue_fromCell(JSGlobalObject_promisePrototype(ctx))
        && JSObject_getDirect(vm, &p->object, VM_promiseName(vm, PromiseName_constructor), NULL) == ValueEmpty);
}
static JSValue get(JSGlobalObject *ctx, VM *vm, JSValue base, PromiseName name) { return JSValue_get(ctx, base, VM_promiseName(vm, name), base, NULL); }

void JSPromise_resolvePromise(JSGlobalObject *ctx, JSPromise *p, JSValue resolution)
{
    VM *vm = vmOf(p);
    JSObject *o = asObject(resolution);
    if (resolution == JSValue_fromCell(p)) {
        JSPromise_rejectPromise(vm, p, JSGlobalObject_createTypeError(ctx, "Cannot resolve a promise with itself"));
        return;
    }
    JSPromise *other = asPromise(resolution);
    if (other && JSPromise_isThenFastAndNonObservable(other)) {
        JSGlobalObject_queueMicrotask(realmOf(other), InternalMicrotask_PromiseResolveThenableJobFast, 0, resolution, JSValue_fromCell(p), *VM_asyncContext(vm), ValueUndefined);
        return;
    }
    if (!o || isDefinitelyNonThenable(o, ctx)) {
        JSPromise_fulfillPromise(vm, p, resolution);
        return;
    }
    JSValue then = get(ctx, vm, resolution, PromiseName_then), error;
    if (VM_fields(vm)->exception) {
        if (VM_catchException(vm, &error))
            JSPromise_rejectPromise(vm, p, error);
        return;
    }
    if (!JSValue_isCallable(then))
        JSPromise_fulfillPromise(vm, p, resolution);
    else
        JSGlobalObject_queueMicrotask(realmOf(p), InternalMicrotask_PromiseResolveThenableJob, 0, resolution, then, JSValue_fromCell(p), *VM_asyncContext(vm));
}
static bool isFirst(JSPromise *p)
{
    if (JSPromise_flags(p) & JSPromise_isFirstResolvingFunctionCalledFlag)
        return false;
    p->packed |= (uint64_t)JSPromise_isFirstResolvingFunctionCalledFlag << JSPromise_flagsShift;
    return true;
}
void JSPromise_resolve(JSGlobalObject *ctx, JSPromise *p, JSValue value) { if (isFirst(p)) JSPromise_resolvePromise(ctx, p, value); }
void JSPromise_reject(VM *vm, JSPromise *p, JSValue reason) { if (isFirst(p)) JSPromise_rejectPromise(vm, p, reason); }
void JSPromise_fulfill(VM *vm, JSPromise *p, JSValue value) { if (isFirst(p)) JSPromise_fulfillPromise(vm, p, value); }
void JSPromise_rejectAsHandled(VM *vm, JSPromise *p, JSValue reason) { if (!(JSPromise_flags(p) & JSPromise_isFirstResolvingFunctionCalledFlag)) JSPromise_markAsHandled(p), JSPromise_reject(vm, p, reason); }

void JSPromise_resolveWithInternalMicrotask(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context, JSValue asyncContext)
{
    VM *vm = MarkedBlock_blockFor(JSGlobalObject_promiseStructure(ctx))->vm;
    JSPromise *p = asPromise(resolution);
    if (p && realmOf(p) == ctx && JSPromise_isThenFastAndNonObservable(p)) {
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotaskFast, (uint8_t)task, resolution, context, asyncContext, ValueUndefined);
        return;
    }
    JSObject *o = asObject(resolution);
    JSValue then = ValueUndefined, error;
    if (o && !isDefinitelyNonThenable(o, ctx)) {
        then = get(ctx, vm, resolution, PromiseName_then);
        if (VM_fields(vm)->exception) {
            if (VM_catchException(vm, &error))
                JSGlobalObject_queueMicrotask(ctx, task, JSPromise_Rejected, ValueUndefined, error, context, asyncContext);
            return;
        }
    }
    if (!JSValue_isCallable(then))
        JSGlobalObject_queueMicrotask(ctx, task, JSPromise_Fulfilled, ValueUndefined, resolution, context, asyncContext);
    else
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_PromiseResolveThenableJobWithInternalMicrotask, (uint8_t)task, resolution, then, context, asyncContext);
}
void JSPromise_resolveWithInternalMicrotaskForAsyncAwait(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context)
{
    JSPromise *p = asPromise(resolution);
    if (p) {
        VM *vm = vmOf(p);
        JSValue asyncContext = *VM_asyncContext(vm), error;
        bool isOurs = realmOf(p) == ctx && promiseSpeciesConstructor_isUntouched(p);
        if (!isOurs) {
            JSValue constructor = get(ctx, vm, resolution, PromiseName_constructor);
            if (VM_fields(vm)->exception) {
                if (VM_catchException(vm, &error))
                    runInternalMicrotaskOfOthers(ctx, task, JSPromise_Rejected, (JSValue[]){ ValueUndefined, error, context, asyncContext });
                return;
            }
            isOurs = constructor == JSValue_fromCell(JSGlobalObject_promiseConstructor(ctx));
        }
        if (isOurs) {
            JSPromise_performPromiseThenWithInternalMicrotask(vm, p, task, NULL, context, asyncContext);
            return;
        }
    }
    JSPromise_resolveWithInternalMicrotask(ctx, resolution, task, context, *VM_asyncContext(MarkedBlock_blockFor(JSGlobalObject_promiseStructure(ctx))->vm));
}
JSObject *promiseSpeciesConstructor(JSGlobalObject *ctx, JSObject *o)
{
    VM *vm = MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm;
    JSPromise *p = asPromise(JSValue_fromCell(o));
    if (p && realmOf(p) == ctx && promiseSpeciesConstructor_isUntouched(p))
        return JSGlobalObject_promiseConstructor(ctx);
    JSValue c = get(ctx, vm, JSValue_fromCell(o), PromiseName_constructor);
    if (VM_fields(vm)->exception)
        return NULL;
    if (c == ValueUndefined)
        return JSGlobalObject_promiseConstructor(ctx);
    if (!asObject(c)) {
        JSGlobalObject_throwTypeError(ctx, "|this|.constructor is not an Object or undefined");
        return NULL;
    }
    c = get(ctx, vm, c, PromiseName_species);
    if (VM_fields(vm)->exception)
        return NULL;
    if (c == ValueUndefined || c == ValueNull)
        return JSGlobalObject_promiseConstructor(ctx);
    if (JSValue_isConstructor(c))
        return asObject(c);
    JSGlobalObject_throwTypeError(ctx, "|this|.constructor[Symbol.species] is not a constructor");
    return NULL;
}

JSFunctionWithFields *JSFunctionWithFields_create(VM *vm, JSGlobalObject *ctx, JSCell *nativeExecutable)
{
    JSFunctionWithFields *f = allocate(vm, JSGlobalObject_functionWithFieldsStructure(ctx), sizeof *f);
    f->function.scopeChain = (JSScope *)(void *)ctx;
    f->function.executableOrRareData = (uintptr_t)nativeExecutable;
    f->internalFields[0] = f->internalFields[1] = ValueUndefined;
    return JSCell_finishCreation(vm, f);
}
static JSFunctionWithFields *resolvingFunction(JSGlobalObject *ctx, VM *vm, const void *promiseOrContext, ResolvingFunctionKind kind)
{
    JSCell **executable = &VM_promises(vm)->resolvingFunctionExecutables[kind];
    if (!*executable)
        *executable = JSPromise_resolvingFunctionExecutable(ctx, kind);
    JSFunctionWithFields *f = JSFunctionWithFields_create(vm, ctx, *executable);
    WriteBarrier_setSlot(vm, &f->internalFields[FunctionField_ResolvingPromise], &f->function.object.cell, JSValue_fromCell(promiseOrContext));
    return f;
}
static ResolvingFunctions pair(JSGlobalObject *ctx, VM *vm, const void *promiseOrContext, ResolvingFunctionKind resolve, ResolvingFunctionKind reject)
{
    ResolvingFunctions both;
    both.resolve = resolvingFunction(ctx, vm, promiseOrContext, resolve);
    both.reject = resolvingFunction(ctx, vm, promiseOrContext, reject);
    WriteBarrier_setSlot(vm, &both.resolve->internalFields[FunctionField_ResolvingOther], &both.resolve->function.object.cell, JSValue_fromCell(both.reject));
    WriteBarrier_setSlot(vm, &both.reject->internalFields[FunctionField_ResolvingOther], &both.reject->function.object.cell, JSValue_fromCell(both.resolve));
    return both;
}
ResolvingFunctions JSPromise_createResolvingFunctions(JSGlobalObject *ctx, JSPromise *p) { return pair(ctx, vmOf(p), p, ResolvingFunction_Resolve, ResolvingFunction_Reject); }
ResolvingFunctions JSPromise_createResolvingFunctionsWithInternalMicrotask(VM *vm, JSGlobalObject *ctx, InternalMicrotask task, JSValue context, JSValue asyncContext)
{
    bool hasAsyncContext = !isNone(asyncContext);
    return pair(ctx, vm, slim(vm, hasAsyncContext ? asyncContext : ValueUndefined, task, context, hasAsyncContext, NULL), ResolvingFunction_ResolveWithInternalMicrotask, ResolvingFunction_RejectWithInternalMicrotask);
}
ResolvingFunctions JSPromise_createFirstResolvingFunctions(JSGlobalObject *ctx, JSPromise *p)
{
    VM *vm = vmOf(p);
    ResolvingFunctions both;
    both.resolve = resolvingFunction(ctx, vm, p, ResolvingFunction_FirstResolve);
    both.reject = resolvingFunction(ctx, vm, p, ResolvingFunction_FirstReject);
    return both;
}
void JSPromise_callResolvingFunction(JSGlobalObject *ctx, JSFunctionWithFields *callee, ResolvingFunctionKind kind, JSValue argument)
{
    JSValue first = callee->internalFields[FunctionField_ResolvingPromise];
    VM *vm = MarkedBlock_blockFor(JSCell_structure(&callee->function.object.cell))->vm;
    if (kind != ResolvingFunction_FirstResolve && kind != ResolvingFunction_FirstReject) {
        if (!JSValue_isCell(callee->internalFields[FunctionField_ResolvingOther]))
            return;
        JSFunctionWithFields *other = (JSFunctionWithFields *)(void *)JSValue_asCell(callee->internalFields[FunctionField_ResolvingOther]);
        callee->internalFields[FunctionField_ResolvingOther] = other->internalFields[FunctionField_ResolvingOther] = ValueNull;
    }
    switch (kind) {
    case ResolvingFunction_FirstResolve:
        JSPromise_resolve(ctx, asPromise(first), argument);
        return;
    case ResolvingFunction_FirstReject:
        JSPromise_reject(vm, asPromise(first), argument);
        return;
    case ResolvingFunction_Resolve:
        JSPromise_resolvePromise(ctx, asPromise(first), argument);
        return;
    case ResolvingFunction_Reject:
        JSPromise_rejectPromise(vm, asPromise(first), argument);
        return;
    case ResolvingFunction_ResolveWithInternalMicrotask:
    case ResolvingFunction_RejectWithInternalMicrotask: {
        JSSlimPromiseReaction *r = (JSSlimPromiseReaction *)(void *)JSValue_asCell(first);
        JSValue asyncContext = r->base.cell.flags & TypeInfoPerCellBit ? r->base.promise : ValueEmpty;
        if (kind == ResolvingFunction_ResolveWithInternalMicrotask)
            JSPromise_resolveWithInternalMicrotask(ctx, argument, taskOf(&r->base), r->handlerOrContext, asyncContext);
        else
            JSGlobalObject_queueMicrotask(ctx, taskOf(&r->base), JSPromise_Rejected, ValueUndefined, argument, r->handlerOrContext, asyncContext);
        return;
    }
    case numberOfResolvingFunctions:
        abort();
    }
}
