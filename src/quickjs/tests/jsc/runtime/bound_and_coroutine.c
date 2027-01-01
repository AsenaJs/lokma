#include "Interpreter.h"
#include "JSBoundFunction.h"
#include "JSCoroutine.h"
#include "JSGenerator.h"
#include "JSInternalFieldObject.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include "MicrotaskCall.h"
#include "ScopeInternals.h"
#include "VMTraps.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uintptr_t structureIDBase;

void JSBoundFunction_visitChildren(JSCell *cell, SlotVisitor *v);
void JSInternalFieldObjectWithFrameSlots_visitChildren(JSCell *cell, SlotVisitor *v);

struct JSContext {
    JSCell cell;
    VM *vm;
    RealmScopeStructures scopeStructures;
    RealmWatchpointSets watchpoints;
    Structure *promiseStructure;
    JSObject *objectPrototype;
};

typedef struct MockString {
    JSString cell;
    StringImpl impl;
    char text[128];
} MockString;

typedef struct MockFunctionData {
    JSFunction fn;
    FunctionRareData rareData;
    bool hasRareData;
    bool assumeOriginal;
    bool hasLazyPrototype;
    bool canConstruct;
    bool isCallable;
    bool hasOwnLength;
    bool throwOnGetPrototype;
    JSValue mutatePrototypeOnLengthRead;
    int hasOwnLengthChecks;
    int ownLengthReads;
    int ownNameReads;
    JSValue ownLength;
    JSValue ownName;
    JSValue ownPrototype;
    double originalLength;
    MockString *originalName;
    JSValue customPrototype;
} MockFunctionData;

typedef struct MockObject {
    JSObject object;
    JSValue inlineSlots[6];
} MockObject;

typedef struct MockSyncIterator {
    JSObject object;
    JSValue nextMethod;
    JSValue returnMethod;
    JSValue throwMethod;
    int returnCalls;
} MockSyncIterator;

typedef struct RecordedCall {
    bool isConstruct;
    JSObject *callee;
    JSValue thisOrNewTarget;
    uint32_t argc;
    JSValue args[64];
} RecordedCall;

typedef struct QueuedMicrotask {
    JSGlobalObject *ctx;
    InternalMicrotask task;
    uint8_t payload;
    JSValue args[4];
} QueuedMicrotask;

typedef struct PendingAwait {
    JSGlobalObject *ctx;
    JSValue resolution;
    InternalMicrotask task;
    JSValue context;
} PendingAwait;

static VM g_vm;
static JSGlobalObject g_ctx;
static JSGlobalObject g_otherCtx;
static Structure *g_stringStructure;
static Structure *g_objectStructure;
static Structure *g_proxyStructure;
static Structure *g_asyncFromSyncStructure;
static Structure *g_cellButterflyStructure;
static Structure *g_slimReactionStructure;
static Structure *g_nativeExecutableStructure;
static Structure *g_functionExecutableStructure;
static Structure *g_exceptionStructure;

static void *g_allocs[1024];
static uint32_t g_allocCount;
static uint32_t g_structureCursor;
static int g_protectBalance;
static int g_typeErrorCount;
static int g_notAConstructorCount;
static int g_notAFunctionCount;
static int g_stackOverflowCount;
static int g_oomCount;
static const char *g_lastTypeError;

static const void *g_visited[256];
static uint32_t g_visitedCount;

static RecordedCall g_calls[32];
static uint32_t g_callCount;

static QueuedMicrotask g_microtasks[64];
static uint32_t g_microtaskCount;

static PendingAwait g_awaits[64];
static uint32_t g_awaitCount;

static JSValue (*g_bodyHandler)(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode);
static JSValue (*g_syncNextHandler)(JSGlobalObject *ctx, JSValue thisVal, uint32_t argc, const JSValue *args);
static JSValue (*g_syncReturnHandler)(JSGlobalObject *ctx, JSValue thisVal, uint32_t argc, const JSValue *args);
static JSValue (*g_syncThrowHandler)(JSGlobalObject *ctx, JSValue thisVal, uint32_t argc, const JSValue *args);

static bool g_failNextButterflyAlloc;
static bool g_pendingTermination;
static bool g_objectPrototypeNonThenable = true;
static JSValue g_asyncContext;
static JSCell g_sentinelCells[numberOfFastSentinels];

const ClassInfo JSBoundFunction_info = { .className = "Function" };
const ClassInfo JSFinalObject_info = { .className = "Object" };
const TypeInfo JSFinalObject_typeInfo = { FinalObjectType, 0 };
static const ClassInfo g_functionInfo = { .className = "Function" };
static const ClassInfo g_objectInfo = { .className = "Object" };
static const ClassInfo g_syncIteratorInfo = { .className = "SyncIterator" };
static const ClassInfo g_arrayInfo = { .className = "Array" };
static const ClassInfo g_generatorInfo = { .className = "Generator" };
static const ClassInfo g_asyncGeneratorInfo = { .className = "AsyncGenerator" };
static const ClassInfo g_asyncFunctionGeneratorInfo = { .className = "AsyncFunctionGenerator" };
static const ClassInfo g_promiseInfo = { .className = "Promise" };
static const ClassInfo g_proxyInfo = { .className = "Proxy" };
static const ClassInfo g_stringInfo = { .className = "String" };
static const ClassInfo g_asyncFromSyncInfo = { .className = "AsyncFromSyncIterator" };
static const ClassInfo g_reactionInfo = { .className = "SlimPromiseReaction" };

typedef struct MockArenaBlock {
    MarkedBlockHeader header;
    uint8_t data[blockSize - sizeof(MarkedBlockHeader)];
} MockArenaBlock;

static _Alignas(blockSize) uint8_t g_cellPool[4 * 1024 * 1024];
static _Alignas(blockSize) MockArenaBlock g_structBlock;
static size_t g_cellOffset;

static void *arenaAllocCell(size_t size)
{
    size = (size + 15) & ~(size_t)15;
    assert(g_cellOffset + size <= sizeof g_cellPool);
    void *p = g_cellPool + g_cellOffset;
    g_cellOffset += size;
    memset(p, 0, size);
    return p;
}

static Structure *arenaAllocStructure(void)
{
    size_t step = (sizeof(Structure) + 15) & ~(size_t)15;
    size_t offset = (size_t)g_structureCursor * step;
    assert(offset + step <= sizeof g_structBlock.data);
    Structure *s = (Structure *)(void *)(g_structBlock.data + offset);
    g_structureCursor++;
    memset(s, 0, sizeof *s);
    return s;
}

static MockString *makeString(const char *s)
{
    MockString *ms = arenaAllocCell(sizeof *ms);
    JSCell_initialize(&ms->cell.cell, g_stringStructure);
    size_t len = strlen(s);
    assert(len < sizeof ms->text);
    memcpy(ms->text, s, len + 1);
    ms->impl.length = (uint32_t)len;
    ms->impl.data = ms->text;
    ms->impl.hashAndFlags = StringImpl_flagIs8Bit;
    ms->cell.fiber = (uintptr_t)&ms->impl;
    return ms;
}

static const char *stringText(JSString *s)
{
    assert(s);
    return (const char *)((const StringImpl *)s->fiber)->data;
}

static bool wasVisited(const void *cell)
{
    for (uint32_t i = 0; i < g_visitedCount; i++) {
        if (g_visited[i] == cell)
            return true;
    }
    return false;
}

static void resetErrors(void)
{
    g_vm.fields.exception = NULL;
    g_pendingTermination = false;
    g_typeErrorCount = 0;
    g_notAConstructorCount = 0;
    g_notAFunctionCount = 0;
    g_stackOverflowCount = 0;
    g_oomCount = 0;
    g_lastTypeError = NULL;
}

static void raiseException(JSValue v)
{
    Exception *ex = arenaAllocCell(sizeof *ex);
    JSCell_initialize(&ex->cell, g_exceptionStructure);
    ex->value = v;
    g_vm.fields.exception = &ex->cell;
}

VM *HeapCell_vm(const void *cell)
{
    (void)cell;
    return &g_vm;
}

VMFields *VM_fields(VM *vm) { return &vm->fields; }
HeapBarrierState *Heap_barrierState(VM *vm) { return &vm->barrierState; }
VMArrays *VM_arrays(VM *vm) { return &vm->arrays; }
VMPromises *VM_promises(VM *vm) { return &vm->promises; }
JSValue *VM_asyncContext(VM *vm) { (void)vm; return &g_asyncContext; }
MicrotaskCallCache *VM_microtaskCallCache(VM *vm) { return &vm->microtaskCallCache; }
JSCell *VM_fastSentinel(VM *vm, FastSentinel which) { (void)vm; return &g_sentinelCells[which]; }
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return &ctx->cell; }
RealmScopeStructures *JSGlobalObject_scopeStructures(JSGlobalObject *ctx) { return &ctx->scopeStructures; }
RealmWatchpointSets *JSGlobalObject_watchpoints(JSGlobalObject *ctx) { return &ctx->watchpoints; }
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx) { return ctx->promiseStructure; }
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx) { return ctx->objectPrototype; }

ScopeSpaces *ScopeSpaces_of(VM *vm)
{
    if (!vm->scopeSpaces) {
        vm->scopeSpaces = calloc(1, sizeof *vm->scopeSpaces);
        assert(vm->scopeSpaces);
        g_allocs[g_allocCount++] = vm->scopeSpaces;
    }
    return vm->scopeSpaces;
}

void *Heap_allocate(VM *vm, size_t size, CellAttributes attributes, AllocationFailureMode mode)
{
    (void)vm;
    if (attributes.cellKind == HeapCell_JSCellWithIndexingHeader && g_failNextButterflyAlloc) {
        g_failNextButterflyAlloc = false;
        assert(mode == AllocationFailureMode_ReturnNull);
        return NULL;
    }
    return arenaAllocCell(size);
}

void Heap_protectCell(VM *vm, JSCell *cell)
{
    (void)vm;
    assert(cell);
    g_protectBalance++;
}

void Heap_unprotectCell(VM *vm, JSCell *cell)
{
    (void)vm;
    assert(cell);
    g_protectBalance--;
    assert(g_protectBalance >= 0);
}

void Heap_writeBarrierSlowPath(VM *vm, const JSCell *from)
{
    (void)vm;
    (void)from;
}

void SlotVisitor_append(SlotVisitor *v, JSValue value)
{
    (void)v;
    if (JSValue_isCell(value))
        SlotVisitor_appendCell(v, JSValue_asCell(value));
}

void SlotVisitor_appendCell(SlotVisitor *v, const void *cell)
{
    (void)v;
    assert(cell);
    assert(g_visitedCount < sizeof g_visited / sizeof *g_visited);
    g_visited[g_visitedCount++] = cell;
}

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    SlotVisitor_appendCell(v, JSCell_structure(cell));
}

void JSFunction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSFunction *f = (JSFunction *)cell;
    JSObject_visitChildren(cell, v);
    if (f->scopeChain)
        SlotVisitor_appendCell(v, f->scopeChain);
    uintptr_t word = f->executableOrRareData;
    if (word)
        SlotVisitor_appendCell(v, (void *)(word & ~(uintptr_t)1));
}

bool WatchpointSet_isStillValid(const WatchpointSet *s)
{
    return WatchpointSet_state(s) != IsInvalidated;
}

Structure *Structure_create(VM *vm, JSGlobalObject *realm, JSValue prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingModeIncludingHistory, uint32_t inlineCapacity)
{
    (void)vm;
    Structure *s = arenaAllocStructure();
    s->realm = realm;
    s->prototype = prototype;
    s->typeInfoBlob = TypeInfoBlob_make(indexingModeIncludingHistory, typeInfo.type, (uint8_t)typeInfo.flags);
    s->outOfLineTypeFlags = (uint16_t)(typeInfo.flags >> numberOfInlineBits);
    s->inlineCapacity = (uint8_t)inlineCapacity;
    s->classInfo = classInfo;
    return s;
}

Structure *StructureCache_emptyStructureForPrototypeFromBaseStructure(JSGlobalObject *ctx, JSObject *prototype, Structure *base, bool shouldCacheStructure)
{
    (void)shouldCacheStructure;
    return Structure_create(&g_vm, ctx, JSValue_fromCell(prototype), Structure_typeInfo(base), base->classInfo, Structure_indexingModeIncludingHistory(base), base->inlineCapacity);
}

PropertyOffset Structure_addPropertyWithoutTransition(VM *vm, Structure *s, JSAtom name, uint32_t attributes, StructureChangeFunc *func, void *opaque_)
{
    (void)vm;
    (void)s;
    (void)attributes;
    (void)func;
    (void)opaque_;
    if (name == ScopeAtom_value)
        return 0;
    if (name == ScopeAtom_done)
        return 1;
    abort();
}

bool isDefinitelyNonThenable(JSObject *o, JSGlobalObject *ctx)
{
    assert(o == JSGlobalObject_objectPrototype(ctx));
    return g_objectPrototypeNonThenable;
}

ExecutableMemoryHandle *boundFunctionCallGenerator(VM *vm)
{
    (void)vm;
    return NULL;
}

ThunkGenerator *VM_thunkGeneratorForIntrinsic(Intrinsic intrinsic)
{
    return intrinsic == BoundFunctionCallIntrinsic ? boundFunctionCallGenerator : NULL;
}

NativeExecutable *VM_getHostFunction(JSGlobalObject *ctx, const HostFunctionKey *key, ThunkGenerator *thunk, Intrinsic intrinsic, const struct DOMJITSignature *signature, uint8_t readsArguments)
{
    (void)ctx;
    (void)thunk;
    (void)signature;
    NativeExecutable *e = arenaAllocCell(sizeof *e);
    JSCell_initialize(&e->cell, g_nativeExecutableStructure);
    e->function = key->function;
    e->constructor = key->constructor;
    e->intrinsic = (uint8_t)intrinsic;
    e->implementationVisibility = key->implementationVisibility;
    e->readsArguments = readsArguments;
    return e;
}

StringImpl *JSString_value(JSGlobalObject *ctx, JSString *s)
{
    (void)ctx;
    return (StringImpl *)s->fiber;
}

JSValue JSString_fromAtom(JSGlobalObject *ctx, JSAtom name)
{
    (void)ctx;
    assert(name == ScopeAtom_empty_string);
    return JSValue_fromCell(makeString(""));
}

JSString *JSBoundFunction_withPrefix(JSGlobalObject *ctx, JSString *name)
{
    (void)ctx;
    char buf[128];
    int n = snprintf(buf, sizeof buf, "bound %s", stringText(name));
    assert(n > 0 && (size_t)n < sizeof buf);
    return &makeString(buf)->cell;
}

static MockFunctionData *mockFnOf(const JSFunction *f)
{
    return (MockFunctionData *)(void *)f;
}

bool JSFunction_canAssumeNameAndLengthAreOriginal(const JSFunction *f)
{
    if (JSBoundFunction_is(&f->object.cell))
        return false;
    return mockFnOf(f)->assumeOriginal;
}

bool JSFunction_hasLazyPrototype(const JSFunction *f)
{
    if (JSBoundFunction_is(&f->object.cell))
        return false;
    return mockFnOf(f)->hasLazyPrototype;
}

JSCell *JSFunction_executable(const JSFunction *f)
{
    uintptr_t word = f->executableOrRareData;
    return word & 1 ? ((FunctionRareData *)(word - 1))->executable : (JSCell *)word;
}

FunctionRareData *JSFunction_rareData(const JSFunction *f)
{
    if (JSBoundFunction_is(&f->object.cell)) {
        uintptr_t word = f->executableOrRareData;
        return word & 1 ? (FunctionRareData *)(word - 1) : NULL;
    }
    MockFunctionData *m = mockFnOf(f);
    return m->hasRareData ? &m->rareData : NULL;
}

FunctionRareData *JSFunction_ensureRareData(VM *vm, JSFunction *f)
{
    (void)vm;
    if (JSBoundFunction_is(&f->object.cell)) {
        FunctionRareData *r = JSFunction_rareData(f);
        if (r)
            return r;
        r = arenaAllocCell(sizeof *r);
        r->executable = (JSCell *)f->executableOrRareData;
        f->executableOrRareData = (uintptr_t)r | 1;
        return r;
    }
    MockFunctionData *m = mockFnOf(f);
    m->hasRareData = true;
    return &m->rareData;
}

void FunctionRareData_setBoundFunctionStructure(VM *vm, FunctionRareData *r, Structure *s)
{
    (void)vm;
    r->boundFunctionStructureID = StructureID_encode(s);
}

Structure *FunctionRareData_internalFunctionAllocationStructure(VM *vm, JSGlobalObject *baseRealm, FunctionRareData *r, JSObject *prototype, Structure *base)
{
    Structure *s = base->prototype == JSValue_fromCell(prototype) ? base : StructureCache_emptyStructureForPrototypeFromBaseStructure(baseRealm, prototype, base, true);
    (void)vm;
    r->internalFunctionAllocationProfile.structureID = StructureID_encode(s);
    return s;
}

bool JSFunction_reifyLazyProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name)
{
    (void)ctx;
    (void)f;
    assert(name == ScopeAtom_prototype);
    return true;
}

JSValue JSFunction_originalName(JSGlobalObject *ctx, const JSFunction *f)
{
    (void)ctx;
    return JSValue_fromCell(&mockFnOf(f)->originalName->cell);
}

double JSFunction_originalLength(const JSFunction *f)
{
    return mockFnOf(f)->originalLength;
}

JSValue JSObject_getPrototype(JSGlobalObject *ctx, JSObject *o)
{
    if (o->cell.type == JSFunctionType && !JSBoundFunction_is(&o->cell)) {
        MockFunctionData *m = mockFnOf((JSFunction *)o);
        if (m->throwOnGetPrototype) {
            JSGlobalObject_throwTypeError(ctx, "getPrototypeOf trap failed");
            return ValueException;
        }
        if (m->customPrototype != ValueEmpty)
            return m->customPrototype;
    }
    return JSCell_structure(&o->cell)->prototype;
}

JSValue JSObject_getDirect(VM *vm, JSObject *o, JSAtom name, uint32_t *attributes)
{
    (void)vm;
    (void)attributes;
    if (o->cell.type == JSFunctionType && !JSBoundFunction_is(&o->cell) && name == ScopeAtom_prototype)
        return mockFnOf((JSFunction *)o)->ownPrototype;
    return ValueUndefined;
}

void PropertySlot_init(PropertySlot *slot)
{
    memset(slot, 0, sizeof *slot);
}

bool JSObject_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    (void)ctx;
    (void)slot;
    if (name == ScopeAtom_length && o->cell.type == JSFunctionType) {
        if (JSBoundFunction_is(&o->cell))
            return true;
        MockFunctionData *m = mockFnOf((JSFunction *)o);
        m->hasOwnLengthChecks++;
        return m->hasOwnLength;
    }
    return false;
}

JSValue JSValue_get(JSGlobalObject *ctx, JSValue base, JSAtom uid, JSValue thisValue, PropertySlot *slot)
{
    (void)ctx;
    (void)thisValue;
    (void)slot;
    assert(JSValue_isCell(base));
    JSObject *o = (JSObject *)JSValue_asCell(base);
    if (JSBoundFunction_is(&o->cell)) {
        JSBoundFunction *bf = (JSBoundFunction *)o;
        if (uid == ScopeAtom_length) {
            double len = JSBoundFunction_length(bf);
            return len <= INT32_MAX && len == (int32_t)len ? JSValue_fromInt32((int32_t)len) : JSValue_fromDouble(len);
        }
        if (uid == ScopeAtom_name) {
            JSString *s = JSBoundFunction_name(ctx, bf);
            return s ? JSValue_fromCell(JSBoundFunction_withPrefix(ctx, s)) : ValueException;
        }
        if (uid == ScopeAtom_prototype)
            return ValueUndefined;
    }
    if (o->cell.type == JSFunctionType) {
        MockFunctionData *m = mockFnOf((JSFunction *)o);
        if (uid == ScopeAtom_length) {
            m->ownLengthReads++;
            if (m->mutatePrototypeOnLengthRead != ValueEmpty)
                m->customPrototype = m->mutatePrototypeOnLengthRead;
            return m->ownLength;
        }
        if (uid == ScopeAtom_name) {
            m->ownNameReads++;
            return m->ownName;
        }
        if (uid == ScopeAtom_prototype)
            return m->ownPrototype;
    }
    if (JSCell_structure(&o->cell)->classInfo == &g_syncIteratorInfo) {
        MockSyncIterator *it = (MockSyncIterator *)o;
        if (uid == ScopeAtom_next)
            return it->nextMethod;
        if (uid == ScopeAtom_return)
            return it->returnMethod;
        if (uid == ScopeAtom_throw)
            return it->throwMethod;
    }
    if (o->cell.type == ObjectType || JSCell_structure(&o->cell)->classInfo == &JSFinalObject_info) {
        JSValue *slots = JSObject_inlineStorage(o);
        if (uid == ScopeAtom_value)
            return slots[0];
        if (uid == ScopeAtom_done)
            return slots[1];
    }
    return ValueUndefined;
}

JSObject *constructEmptyObject(JSGlobalObject *ctx, JSObject *prototype)
{
    (void)ctx;
    (void)prototype;
    MockObject *mo = arenaAllocCell(sizeof *mo);
    JSCell_initialize(&mo->object.cell, g_objectStructure);
    return &mo->object;
}

int JSValue_toBoolean(JSGlobalObject *ctx, JSValue v)
{
    (void)ctx;
    if (v == ValueTrue)
        return 1;
    if (v == ValueFalse || v == ValueUndefined || v == ValueNull)
        return 0;
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v) != 0;
    return 1;
}

void JSGlobalObject_throwTypeError(JSGlobalObject *ctx, const char *message)
{
    (void)ctx;
    g_typeErrorCount++;
    g_lastTypeError = message;
    raiseException(JSValue_fromCell(&makeString(message)->cell));
}

JSValue JSGlobalObject_createTypeError(JSGlobalObject *ctx, const char *message)
{
    (void)ctx;
    g_lastTypeError = message;
    return JSValue_fromCell(&makeString(message)->cell);
}

void throwNotAConstructorError(JSGlobalObject *ctx, JSValue value)
{
    (void)ctx;
    (void)value;
    g_notAConstructorCount++;
    raiseException(JSValue_fromInt32(1001));
}

void throwNotAFunctionError(JSGlobalObject *ctx, JSValue value)
{
    (void)ctx;
    (void)value;
    g_notAFunctionCount++;
    raiseException(JSValue_fromInt32(1002));
}

void throwStackOverflowError(JSGlobalObject *ctx)
{
    (void)ctx;
    g_stackOverflowCount++;
    raiseException(JSValue_fromInt32(1003));
}

void throwOutOfMemoryError(JSGlobalObject *ctx)
{
    (void)ctx;
    g_oomCount++;
    raiseException(JSValue_fromInt32(1004));
}

Exception *VM_throwException(JSGlobalObject *ctx, JSValue value)
{
    (void)ctx;
    raiseException(value);
    return (Exception *)g_vm.fields.exception;
}

bool VM_hasPendingTerminationException(VM *vm)
{
    (void)vm;
    return g_pendingTermination;
}

bool VM_catchException(VM *vm, JSValue *value)
{
    if (!vm->fields.exception || g_pendingTermination)
        return false;
    *value = ((Exception *)vm->fields.exception)->value;
    vm->fields.exception = NULL;
    return true;
}

JSPromise *JSPromise_create(VM *vm, Structure *structure)
{
    (void)vm;
    JSPromise *p = arenaAllocCell(sizeof *p);
    JSCell_initialize(&p->object.cell, structure);
    p->packed = (uint64_t)JSPromise_Pending << JSPromise_flagsShift;
    p->slot = ValueUndefined;
    return p;
}

void JSPromise_resolve(JSGlobalObject *ctx, JSPromise *p, JSValue value)
{
    (void)ctx;
    if (JSPromise_status(p) != JSPromise_Pending)
        return;
    p->packed = (uint64_t)JSPromise_Fulfilled << JSPromise_flagsShift;
    p->slot = value;
}

void JSPromise_reject(VM *vm, JSPromise *p, JSValue reason)
{
    (void)vm;
    if (JSPromise_status(p) != JSPromise_Pending)
        return;
    p->packed = (uint64_t)JSPromise_Rejected << JSPromise_flagsShift;
    p->slot = reason;
}

void JSGlobalObject_queueMicrotask(JSGlobalObject *ctx, InternalMicrotask task, uint8_t payload, JSValue a0, JSValue a1, JSValue a2, JSValue a3)
{
    assert(g_microtaskCount < sizeof g_microtasks / sizeof *g_microtasks);
    g_microtasks[g_microtaskCount++] = (QueuedMicrotask){
        .ctx = ctx, .task = task, .payload = payload, .args = { a0, a1, a2, a3 },
    };
}

void JSPromise_resolveWithInternalMicrotaskForAsyncAwait(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context)
{
    assert(g_awaitCount < sizeof g_awaits / sizeof *g_awaits);
    g_awaits[g_awaitCount++] = (PendingAwait){ .ctx = ctx, .resolution = resolution, .task = task, .context = context };
}

void JSPromise_resolveWithInternalMicrotask(JSGlobalObject *ctx, JSValue resolution, InternalMicrotask task, JSValue context, JSValue asyncContext)
{
    (void)asyncContext;
    JSPromise_resolveWithInternalMicrotaskForAsyncAwait(ctx, resolution, task, context);
}

void JSAsyncFromSyncIterator_setTarget(VM *vm, JSAsyncFromSyncIterator *o, JSCell *target, bool closeOnRejection)
{
    (void)vm;
    o->targetAndCloseOnRejection = (uint64_t)(uintptr_t)target | ((uint64_t)(closeOnRejection ? 1 : 0) << JSPromise_flagsShift);
}

bool driveFastSyncIterator(JSGlobalObject *ctx, JSObject *syncIterator, uint16_t mode, JSValue *value)
{
    (void)ctx;
    (void)syncIterator;
    (void)mode;
    *value = JSValue_fromInt32(777);
    return false;
}

CallData getCallData(JSValue value)
{
    CallData none = { .type = CallData_None };
    if (!JSValue_isCell(value))
        return none;
    JSCell *cell = JSValue_asCell(value);
    if (JSBoundFunction_is(cell)) {
        NativeExecutable *e = (NativeExecutable *)JSFunction_executable((JSFunction *)cell);
        return (CallData){ .type = CallData_Native, .native = e->function };
    }
    if (cell->type == JSFunctionType) {
        MockFunctionData *m = mockFnOf((JSFunction *)cell);
        if (!m->isCallable)
            return none;
        return (CallData){ .type = CallData_JS };
    }
    return none;
}

CallData getConstructData(JSValue value)
{
    CallData none = { .type = CallData_None };
    if (!JSValue_isCell(value))
        return none;
    JSCell *cell = JSValue_asCell(value);
    if (JSBoundFunction_is(cell)) {
        if (!JSBoundFunction_canConstruct((JSBoundFunction *)cell))
            return none;
        NativeExecutable *e = (NativeExecutable *)JSFunction_executable((JSFunction *)cell);
        return (CallData){ .type = CallData_Native, .native = e->constructor };
    }
    if (cell->type == JSFunctionType) {
        MockFunctionData *m = mockFnOf((JSFunction *)cell);
        if (!m->canConstruct)
            return none;
        return (CallData){ .type = CallData_JS };
    }
    return none;
}

static JSValue dispatchCallOrConstruct(JSObject *fn, const CallData *data, JSValue thisOrNewTarget, uint32_t argc, const JSValue *args, bool isConstruct)
{
    if (data->type == CallData_Native) {
        CallFrame frame = { 0 };
        frame.callee = JSValue_fromCell(fn);
        CallFrame *prev = g_vm.fields.topCallFrame;
        g_vm.fields.topCallFrame = &frame;
        JSValue r = data->native(&g_ctx, thisOrNewTarget, (int)argc, args);
        g_vm.fields.topCallFrame = prev;
        return r;
    }
    assert(g_callCount < sizeof g_calls / sizeof *g_calls);
    RecordedCall *rec = &g_calls[g_callCount++];
    rec->isConstruct = isConstruct;
    rec->callee = fn;
    rec->thisOrNewTarget = thisOrNewTarget;
    rec->argc = argc;
    uint32_t n = argc < 64 ? argc : 64;
    if (n)
        memcpy(rec->args, args, n * sizeof(JSValue));
    return JSValue_fromInt32((int32_t)(100 + argc));
}

JSValue Interpreter_executeCall(JSObject *function, const CallData *callData, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args)
{
    (void)context;
    return dispatchCallOrConstruct(function, callData, thisValue, argc, args, false);
}

JSValue Interpreter_executeConstruct(JSObject *constructor, const CallData *constructData, uint32_t argc, const JSValue *args, JSValue newTarget)
{
    return dispatchCallOrConstruct(constructor, constructData, newTarget, argc, args, true);
}

JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args)
{
    assert(JSValue_isCell(thisValue));
    MockSyncIterator *it = (MockSyncIterator *)JSValue_asCell(thisValue);
    if (function == it->nextMethod && g_syncNextHandler)
        return g_syncNextHandler(ctx, thisValue, argc, args);
    if (function == it->returnMethod) {
        it->returnCalls++;
        if (g_syncReturnHandler)
            return g_syncReturnHandler(ctx, thisValue, argc, args);
        JSObject *res = createIteratorResultObject(ctx, ValueUndefined, true);
        Heap_protect(&g_vm, JSValue_fromCell(res));
        return JSValue_fromCell(res);
    }
    if (function == it->throwMethod && g_syncThrowHandler)
        return g_syncThrowHandler(ctx, thisValue, argc, args);
    abort();
}

JSValue MicrotaskCallCache_call(MicrotaskCallCache *cache, JSGlobalObject *ctx, JSValue function, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args)
{
    assert(cache == VM_microtaskCallCache(&g_vm));
    assert(argc == 4);
    assert(g_bodyHandler);
    JSObject *gen = (JSObject *)JSValue_asCell(args[0]);
    assert(ctx == JSCell_structure(&gen->cell)->realm);
    assert(context == &gen->cell);
    assert(getCallData(function).type != CallData_None);
    assert(function == JSInternalFieldObject_get((JSInternalFieldObject *)gen, JSGenerator_Next));
    assert(thisValue == JSInternalFieldObject_get((JSInternalFieldObject *)gen, JSGenerator_This));
    int32_t state = JSValue_asInt32(args[1]);
    JSValue val = args[2];
    int32_t mode = JSValue_asInt32(args[3]);
    JSValue res = g_bodyHandler(ctx, gen, state, val, mode);
    if (res != ValueException)
        Heap_protect(&g_vm, res);
    return res;
}

static MockFunctionData *makeMockFunction(JSGlobalObject *realm, Structure *structure, const char *name, double length, bool assumeOriginal, bool canConstruct)
{
    MockFunctionData *m = arenaAllocCell(sizeof *m);
    JSCell_initialize(&m->fn.object.cell, structure);
    m->fn.scopeChain = (JSScope *)(void *)realm;
    m->fn.executableOrRareData = (uintptr_t)arenaAllocCell(sizeof(JSCell));
    JSCell_initialize((JSCell *)m->fn.executableOrRareData, g_functionExecutableStructure);
    m->assumeOriginal = assumeOriginal;
    m->hasLazyPrototype = canConstruct;
    m->canConstruct = canConstruct;
    m->isCallable = true;
    m->hasOwnLength = true;
    m->mutatePrototypeOnLengthRead = ValueEmpty;
    m->originalLength = length;
    m->originalName = makeString(name);
    m->ownLength = JSValue_fromDouble(length);
    m->ownName = JSValue_fromCell(&m->originalName->cell);
    m->ownPrototype = ValueUndefined;
    m->customPrototype = ValueEmpty;
    return m;
}

static void setupGeneratorCallable(JSObject *gen)
{
    MockFunctionData *bodyFn = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "body", 4.0, true, false);
    JSObject *receiver = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_Next, JSValue_fromCell(&bodyFn->fn.object.cell));
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_This, JSValue_fromCell(receiver));
}

static void initWorld(void)
{
    memset(&g_vm, 0, sizeof g_vm);
    memset(&g_ctx, 0, sizeof g_ctx);
    memset(&g_otherCtx, 0, sizeof g_otherCtx);
    g_structBlock.header.vm = &g_vm;
    g_cellOffset = 0;
    g_structureCursor = 0;
    g_allocCount = 0;
    g_protectBalance = 0;
    g_objectPrototypeNonThenable = true;

    structureIDBase = (uintptr_t)&g_structBlock - StructureID_encode((const Structure *)(const void *)&g_structBlock);

    g_ctx.vm = &g_vm;
    g_otherCtx.vm = &g_vm;
    g_asyncContext = ValueUndefined;
    for (int i = 0; i < numberOfFastSentinels; i++)
        g_sentinelCells[i].type = SentinelType;

    g_objectStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ ObjectType, 0 }, &g_objectInfo, 0, 6);
    g_ctx.objectPrototype = constructEmptyObject(&g_ctx, NULL);
    g_otherCtx.objectPrototype = constructEmptyObject(&g_otherCtx, NULL);

    Structure *funcProtoStruct = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ ObjectType, 0 }, &g_objectInfo, 0, 0);
    JSObject *funcProto = arenaAllocCell(sizeof *funcProto);
    JSCell_initialize(&funcProto->cell, funcProtoStruct);

    for (int i = 0; i < numberOfFunctionStructures; i++)
        g_ctx.scopeStructures.functions[i] = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(funcProto), (TypeInfo){ JSFunctionType, 0 }, &g_functionInfo, 0, 0);
    g_otherCtx.scopeStructures.functions[FunctionStructure_Sloppy] = Structure_create(&g_vm, &g_otherCtx, JSValue_fromCell(funcProto), (TypeInfo){ JSFunctionType, 0 }, &g_functionInfo, 0, 0);

    g_ctx.scopeStructures.boundFunction = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(funcProto), (TypeInfo){ JSFunctionType, 0 }, &JSBoundFunction_info, 0, 0);
    g_ctx.scopeStructures.generator = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ JSGeneratorType, 0 }, &g_generatorInfo, 0, 0);
    g_ctx.scopeStructures.asyncGenerator = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ JSAsyncGeneratorType, 0 }, &g_asyncGeneratorInfo, 0, 0);
    g_ctx.scopeStructures.asyncFunctionGenerator = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ JSAsyncFunctionGeneratorType, 0 }, &g_asyncFunctionGeneratorInfo, 0, 0);
    g_ctx.promiseStructure = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ JSPromiseType, 0 }, &g_promiseInfo, 0, 0);

    g_stringStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ StringType, 0 }, &g_stringInfo, 0, 0);
    g_proxyStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ ProxyObjectType, 0 }, &g_proxyInfo, 0, 0);
    g_asyncFromSyncStructure = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ JSAsyncFromSyncIteratorType, 0 }, &g_asyncFromSyncInfo, 0, 0);
    g_cellButterflyStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ JSCellButterflyType, 0 }, &g_objectInfo, ContiguousShape, 0);
    g_slimReactionStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ JSSlimPromiseReactionType, 0 }, &g_reactionInfo, 0, 0);
    g_nativeExecutableStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ NativeExecutableType, 0 }, &g_objectInfo, 0, 0);
    g_functionExecutableStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ FunctionExecutableType, 0 }, &g_objectInfo, 0, 0);
    g_exceptionStructure = Structure_create(&g_vm, &g_ctx, ValueNull, (TypeInfo){ CellType, 0 }, &g_objectInfo, 0, 0);

    g_vm.arrays.cellButterflyStructures[(ContiguousShape - Int32Shape) / 2] = g_cellButterflyStructure;
    g_vm.promises.slimReactionStructure = g_slimReactionStructure;

    atomic_init(&g_ctx.watchpoints.promiseThenWatchpointSet.state, IsWatched);
    atomic_init(&g_ctx.watchpoints.promiseSpeciesWatchpointSet.state, IsWatched);
}

static JSValue invokeBoundCall(JSBoundFunction *bf, JSValue callerThis, int argc, const JSValue *argv)
{
    CallFrame frame = { 0 };
    frame.callee = JSValue_fromCell(&bf->function.object.cell);
    g_vm.fields.topCallFrame = &frame;
    JSValue res = boundFunctionCall(&g_ctx, callerThis, argc, argv);
    g_vm.fields.topCallFrame = NULL;
    return res;
}

static JSValue invokeBoundConstruct(JSBoundFunction *bf, JSValue newTarget, int argc, const JSValue *argv)
{
    CallFrame frame = { 0 };
    frame.callee = JSValue_fromCell(&bf->function.object.cell);
    g_vm.fields.topCallFrame = &frame;
    JSValue res = boundFunctionConstruct(&g_ctx, newTarget, argc, argv);
    g_vm.fields.topCallFrame = NULL;
    return res;
}

static void testBoundFunctions(void)
{
    resetErrors();
    g_callCount = 0;

    NativeExecutable *fast1 = VM_getBoundFunction(&g_vm, &g_ctx, true);
    NativeExecutable *fast2 = VM_getBoundFunction(&g_vm, &g_ctx, true);
    NativeExecutable *slow1 = VM_getBoundFunction(&g_vm, &g_ctx, false);
    NativeExecutable *slow2 = VM_getBoundFunction(&g_vm, &g_ctx, false);
    assert(fast1 && fast1 == fast2 && slow1 && slow1 == slow2 && fast1 != slow1);
    assert(fast1->function == boundThisNoArgsFunctionCall && fast1->constructor == boundFunctionConstruct);
    assert(slow1->function == boundFunctionCall && slow1->constructor == boundFunctionConstruct);

    MockFunctionData *target = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "greet", 4.0, true, true);
    JSValue this1 = JSValue_fromCell(constructEmptyObject(&g_ctx, g_ctx.objectPrototype));
    JSValue this2 = JSValue_fromCell(constructEmptyObject(&g_ctx, g_ctx.objectPrototype));

    JSBoundFunction *b0 = JSBoundFunction_bind(&g_ctx, &target->fn.object, this1, NULL, 0);
    assert(b0 && JSBoundFunction_is(&b0->function.object.cell));
    assert(b0->nameMayBeNull == NULL && b0->length != b0->length);
    assert(JSBoundFunction_length(b0) == 4.0);
    assert(strcmp(stringText(JSBoundFunction_name(&g_ctx, b0)), "greet") == 0);
    assert(b0->nameMayBeNull != NULL);

    JSValue callArgs0[2] = { JSValue_fromInt32(10), JSValue_fromInt32(20) };
    JSValue r = invokeBoundCall(b0, this2, 2, callArgs0);
    assert(r == JSValue_fromInt32(102) && g_callCount == 1);
    assert(!g_calls[0].isConstruct && g_calls[0].callee == &target->fn.object);
    assert(g_calls[0].thisOrNewTarget == this1 && g_calls[0].argc == 2);
    assert(g_calls[0].args[0] == JSValue_fromInt32(10) && g_calls[0].args[1] == JSValue_fromInt32(20));

    JSValue embArgs[2] = { JSValue_fromInt32(1), JSValue_fromInt32(2) };
    JSBoundFunction *b2 = JSBoundFunction_bind(&g_ctx, &target->fn.object, this1, embArgs, 2);
    assert(b2 && b2->boundArgsLength == 2);
    assert(JSBoundFunction_boundArg(b2, 0) == JSValue_fromInt32(1));
    assert(JSBoundFunction_boundArg(b2, 1) == JSValue_fromInt32(2));
    assert(JSBoundFunction_length(b2) == 2.0);

    g_callCount = 0;
    r = invokeBoundCall(b2, this2, 0, NULL);
    assert(r == JSValue_fromInt32(102) && g_callCount == 1);
    assert(g_calls[0].thisOrNewTarget == this1 && g_calls[0].argc == 2);
    assert(g_calls[0].args[0] == JSValue_fromInt32(1) && g_calls[0].args[1] == JSValue_fromInt32(2));

    JSValue manyArgs[5] = {
        JSValue_fromInt32(10), JSValue_fromInt32(20), JSValue_fromInt32(30), JSValue_fromInt32(40), JSValue_fromInt32(50),
    };
    g_failNextButterflyAlloc = true;
    assert(JSBoundFunction_create(&g_vm, &g_ctx, &target->fn.object, this1, manyArgs, 5, 0, NULL) == NULL);
    assert(g_oomCount == 1);
    resetErrors();

    JSBoundFunction *b5 = JSBoundFunction_bind(&g_ctx, &target->fn.object, this1, manyArgs, 5);
    assert(b5 && b5->boundArgsLength == 5);
    for (uint32_t i = 0; i < 5; i++)
        assert(JSBoundFunction_boundArg(b5, i) == manyArgs[i]);
    assert(JSBoundFunction_length(b5) == 0.0);

    JSValue extra20[20];
    for (int i = 0; i < 20; i++)
        extra20[i] = JSValue_fromInt32(1000 + i);
    g_callCount = 0;
    r = invokeBoundCall(b5, this2, 20, extra20);
    assert(r == JSValue_fromInt32(125) && g_callCount == 1 && g_calls[0].argc == 25);
    for (int i = 0; i < 5; i++)
        assert(g_calls[0].args[i] == manyArgs[i]);
    for (int i = 0; i < 20; i++)
        assert(g_calls[0].args[5 + i] == extra20[i]);

    JSBoundFunction *overflowFn = JSBoundFunction_createRaw(&g_vm, &g_ctx, &target->fn, Interpreter_maxArguments, this1, ValueUndefined, ValueUndefined, ValueUndefined);
    JSValue oneArg = JSValue_fromInt32(1);
    assert(invokeBoundCall(overflowFn, this2, 1, &oneArg) == ValueException);
    assert(g_stackOverflowCount == 1);
    resetErrors();

    MockFunctionData *nonCallable = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "nc", 0.0, true, false);
    nonCallable->isCallable = false;
    JSBoundFunction *bNonCallable = JSBoundFunction_createRaw(&g_vm, &g_ctx, &nonCallable->fn, 0, this1, ValueEmpty, ValueEmpty, ValueEmpty);
    assert(invokeBoundCall(bNonCallable, this2, 0, NULL) == ValueException);
    assert(g_notAFunctionCount == 1);
    resetErrors();

    JSValue cArg = JSValue_fromInt32(3);
    JSBoundFunction *nested1 = JSBoundFunction_bind(&g_ctx, &b2->function.object, this2, &cArg, 1);
    assert(nested1 && JSBoundFunction_length(nested1) == 1.0);
    assert(strcmp(stringText(JSBoundFunction_name(&g_ctx, nested1)), "bound greet") == 0);

    JSValue dArg = JSValue_fromInt32(4);
    g_callCount = 0;
    r = invokeBoundCall(nested1, ValueUndefined, 1, &dArg);
    assert(r == JSValue_fromInt32(104) && g_callCount == 1);
    assert(!g_calls[0].isConstruct && g_calls[0].callee == &target->fn.object);
    assert(g_calls[0].thisOrNewTarget == this1 && g_calls[0].argc == 4);
    assert(g_calls[0].args[0] == JSValue_fromInt32(1) && g_calls[0].args[1] == JSValue_fromInt32(2));
    assert(g_calls[0].args[2] == JSValue_fromInt32(3) && g_calls[0].args[3] == JSValue_fromInt32(4));

    JSBoundFunction *raw1 = JSBoundFunction_createRaw(&g_vm, &g_ctx, &target->fn, 1, this1, JSValue_fromInt32(7), ValueEmpty, ValueEmpty);
    JSBoundFunction *raw2 = JSBoundFunction_createRaw(&g_vm, &g_ctx, &raw1->function, 2, this2, JSValue_fromInt32(8), JSValue_fromInt32(9), ValueEmpty);
    assert(JSBoundFunction_length(raw2) == 1.0);
    assert(strcmp(stringText(JSBoundFunction_name(&g_ctx, raw2)), "bound greet") == 0);

    assert(JSBoundFunction_canConstruct(nested1));
    g_callCount = 0;
    r = invokeBoundConstruct(nested1, JSValue_fromCell(&nested1->function.object.cell), 1, &dArg);
    assert(r == JSValue_fromInt32(104) && g_callCount == 1 && g_calls[0].isConstruct);
    assert(g_calls[0].callee == &target->fn.object);
    assert(g_calls[0].thisOrNewTarget == JSValue_fromCell(&target->fn.object.cell));
    assert(g_calls[0].argc == 4 && g_calls[0].args[0] == JSValue_fromInt32(1) && g_calls[0].args[3] == JSValue_fromInt32(4));

    JSValue customNewTarget = JSValue_fromCell(constructEmptyObject(&g_ctx, g_ctx.objectPrototype));
    g_callCount = 0;
    r = invokeBoundConstruct(nested1, customNewTarget, 1, &dArg);
    assert(r == JSValue_fromInt32(104) && g_callCount == 1 && g_calls[0].isConstruct);
    assert(g_calls[0].thisOrNewTarget == customNewTarget);

    MockFunctionData *arrow = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Arrow], "arrow", 2.0, true, false);
    JSBoundFunction *bArrow = JSBoundFunction_bind(&g_ctx, &arrow->fn.object, this1, NULL, 0);
    JSBoundFunction *bArrowNested = JSBoundFunction_bind(&g_ctx, &bArrow->function.object, this2, NULL, 0);
    assert(!JSBoundFunction_canConstruct(bArrow));
    assert(!JSBoundFunction_canConstruct(bArrowNested));
    assert(invokeBoundConstruct(bArrowNested, JSValue_fromCell(&bArrowNested->function.object.cell), 0, NULL) == ValueException);
    assert(g_notAConstructorCount == 1);
    resetErrors();

    MockFunctionData *custom = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Strict], "orig", 1.0, false, true);
    custom->ownLength = JSValue_fromDouble(3.9);
    custom->ownName = JSValue_fromInt32(99);
    JSBoundFunction *bCustom = JSBoundFunction_bind(&g_ctx, &custom->fn.object, this1, &cArg, 1);
    assert(bCustom && JSBoundFunction_length(bCustom) == 2.0);
    assert(strcmp(stringText(JSBoundFunction_name(&g_ctx, bCustom)), "") == 0);

    custom->ownLength = JSValue_fromDouble(INFINITY);
    JSBoundFunction *bInf = JSBoundFunction_bind(&g_ctx, &custom->fn.object, this1, embArgs, 2);
    assert(isinf(JSBoundFunction_length(bInf)) && JSBoundFunction_length(bInf) > 0);

    custom->ownLength = JSValue_fromDouble(-INFINITY);
    JSBoundFunction *bNegInf = JSBoundFunction_bind(&g_ctx, &custom->fn.object, this1, embArgs, 2);
    assert(JSBoundFunction_length(bNegInf) == 0.0);

    custom->ownLength = JSValue_fromDouble(NAN);
    JSBoundFunction *bNan = JSBoundFunction_bind(&g_ctx, &custom->fn.object, this1, NULL, 0);
    assert(JSBoundFunction_length(bNan) == 0.0);

    custom->ownLength = JSValue_fromInt32(7);
    custom->hasOwnLength = false;
    JSBoundFunction *bNoLen = JSBoundFunction_bind(&g_ctx, &custom->fn.object, this1, NULL, 0);
    assert(JSBoundFunction_length(bNoLen) == 0.0);

    JSObject *protoBefore = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    JSObject *protoAfter = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    Structure *customProtoFnStruct = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(protoBefore), (TypeInfo){ JSFunctionType, 0 }, &g_functionInfo, 0, 0);

    MockFunctionData *protoFail = makeMockFunction(&g_ctx, customProtoFnStruct, "pf", 2.0, false, true);
    protoFail->throwOnGetPrototype = true;
    assert(JSBoundFunction_bind(&g_ctx, &protoFail->fn.object, this1, NULL, 0) == NULL);
    assert(g_typeErrorCount == 1);
    assert(protoFail->hasOwnLengthChecks == 0 && protoFail->ownLengthReads == 0 && protoFail->ownNameReads == 0);
    resetErrors();

    MockFunctionData *protoOrder = makeMockFunction(&g_ctx, customProtoFnStruct, "po", 2.0, false, true);
    protoOrder->customPrototype = JSValue_fromCell(protoBefore);
    protoOrder->mutatePrototypeOnLengthRead = JSValue_fromCell(protoAfter);
    JSBoundFunction *bProtoOrder = JSBoundFunction_bind(&g_ctx, &protoOrder->fn.object, this1, NULL, 0);
    assert(bProtoOrder && protoOrder->ownLengthReads == 1 && protoOrder->ownNameReads == 1);
    assert(JSCell_structure(&bProtoOrder->function.object.cell)->prototype == JSValue_fromCell(protoBefore));

    assert(JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy]));
    assert(JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Strict]));
    assert(JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Arrow]));
    assert(!JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_ctx.scopeStructures.boundFunction));
    assert(!JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_otherCtx.scopeStructures.functions[FunctionStructure_Sloppy]));
    assert(!JSBoundFunction_canSkipNameAndLengthMaterialization(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Generator]));

    JSObject *argCell0 = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    JSObject *argCell1 = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    JSValue gcArgs[2] = { JSValue_fromCell(argCell0), JSValue_fromCell(argCell1) };
    JSBoundFunction *bGc = JSBoundFunction_bind(&g_ctx, &target->fn.object, this1, gcArgs, 2);
    JSString *resolvedName = JSBoundFunction_name(&g_ctx, bGc);
    assert(resolvedName);
    g_visitedCount = 0;
    JSBoundFunction_visitChildren(&bGc->function.object.cell, NULL);
    assert(wasVisited(&target->fn.object.cell));
    assert(wasVisited(JSValue_asCell(this1)));
    assert(wasVisited(&argCell0->cell));
    assert(wasVisited(&argCell1->cell));
    assert(wasVisited(&resolvedName->cell));
    assert(wasVisited(&g_ctx.cell));
    assert(wasVisited((const void *)bGc->function.executableOrRareData));

    g_visitedCount = 0;
    JSBoundFunction_visitChildren(&b5->function.object.cell, NULL);
    assert(wasVisited(JSValue_asCell(b5->boundArgs[0])));
    assert(wasVisited(&target->fn.object.cell));

    assert(g_protectBalance == 0);
}

static void testGeneratorsAndSubclassAndRealm(void)
{
    resetErrors();

    JSObject *gen = JSGenerator_create(&g_vm, JSGlobalObject_generatorStructure(&g_ctx), 16);
    assert(gen->cell.type == JSGeneratorType);
    assert(JSGenerator_state(gen) == JSGenerator_Init);
    JSValue *genSlots = JSGenerator_frameSlots(gen);
    for (uint32_t i = 0; i < 16; i++)
        assert(genSlots[i] == ValueUndefined);

    JSObject *afGen = JSAsyncFunctionGenerator_create(&g_vm, JSGlobalObject_asyncFunctionGeneratorStructure(&g_ctx), 16);
    assert(afGen->cell.type == JSAsyncFunctionGeneratorType);
    assert(JSGenerator_state(afGen) == JSGenerator_Init);
    assert(JSGenerator_frameSlots(afGen) == ((JSInternalFieldObject *)afGen)->internalFields + JSAsyncFunctionGenerator_numberOfInternalFields + 1);

    JSObject *aGen = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 16);
    assert(aGen->cell.type == JSAsyncGeneratorType);
    assert(JSGenerator_state(aGen) == JSGenerator_Init);
    assert(JSAsyncGenerator_isQueueEmpty(aGen));
    assert(JSGenerator_frameSlots(aGen) == ((JSInternalFieldObject *)aGen)->internalFields + JSAsyncGenerator_numberOfInternalFields + 1);

    JSObject *allGens[3] = { gen, afGen, aGen };
    for (int k = 0; k < 3; k++) {
        JSObject *g = allGens[k];
        JSObject *nextObj = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
        JSObject *thisObj = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
        JSObject *slotObj0 = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
        JSObject *slotObj15 = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)g, JSGenerator_Next, JSValue_fromCell(nextObj));
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)g, JSGenerator_This, JSValue_fromCell(thisObj));
        JSGenerator_frameSlots(g)[0] = JSValue_fromCell(slotObj0);
        JSGenerator_frameSlots(g)[15] = JSValue_fromCell(slotObj15);

        g_visitedCount = 0;
        JSInternalFieldObjectWithFrameSlots_visitChildren(&g->cell, NULL);
        assert(wasVisited(&nextObj->cell));
        assert(wasVisited(&thisObj->cell));
        assert(wasVisited(&slotObj0->cell));
        assert(wasVisited(&slotObj15->cell));
        assert(!wasVisited((const void *)(uintptr_t)16));
    }

    Structure *baseArrUndecided = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ ArrayType, 0 }, &g_arrayInfo, UndecidedShape, 0);
    Structure *baseArrSlowPut = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ ArrayType, 0 }, &g_arrayInfo, SlowPutArrayStorageShape, 0);
    Structure *baseArrInline4 = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ ArrayType, 0 }, &g_arrayInfo, SlowPutArrayStorageShape, 4);

    MockFunctionData *subCtor = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "Sub", 0.0, true, true);
    JSObject *subProto = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    subCtor->ownPrototype = JSValue_fromCell(subProto);

    Structure *s1 = InternalFunction_createSubclassStructure(&g_ctx, &subCtor->fn.object, baseArrUndecided);
    assert(s1 && s1->prototype == JSValue_fromCell(subProto) && Structure_indexingModeIncludingHistory(s1) == UndecidedShape);
    Structure *s1Cached = InternalFunction_createSubclassStructure(&g_ctx, &subCtor->fn.object, baseArrUndecided);
    assert(s1Cached == s1);

    Structure *s2 = InternalFunction_createSubclassStructure(&g_ctx, &subCtor->fn.object, baseArrSlowPut);
    assert(s2 && s2 != s1 && Structure_indexingModeIncludingHistory(s2) == SlowPutArrayStorageShape && s2->prototype == JSValue_fromCell(subProto));

    Structure *s3 = InternalFunction_createSubclassStructure(&g_ctx, &subCtor->fn.object, baseArrInline4);
    assert(s3 && s3 != s2 && s3->inlineCapacity == 4 && s3->prototype == JSValue_fromCell(subProto));

    subCtor->ownPrototype = JSValue_fromInt32(42);
    subCtor->rareData.internalFunctionAllocationProfile.structureID = 0;
    assert(InternalFunction_createSubclassStructure(&g_ctx, &subCtor->fn.object, baseArrUndecided) == baseArrUndecided);

    MockFunctionData *otherFn = makeMockFunction(&g_otherCtx, g_otherCtx.scopeStructures.functions[FunctionStructure_Sloppy], "other", 0.0, true, true);
    JSBoundFunction *boundOther = JSBoundFunction_bind(&g_ctx, &otherFn->fn.object, ValueUndefined, NULL, 0);
    ProxyObject *liveProxy = arenaAllocCell(sizeof *liveProxy);
    JSCell_initialize(&liveProxy->object.cell, g_proxyStructure);
    liveProxy->internalFields[ProxyObject_Target] = JSValue_fromCell(&boundOther->function.object.cell);
    liveProxy->internalFields[ProxyObject_Handler] = JSValue_fromCell(constructEmptyObject(&g_ctx, g_ctx.objectPrototype));
    assert(getFunctionRealm(&g_ctx, &liveProxy->object) == &g_otherCtx);

    ProxyObject *revokedProxy = arenaAllocCell(sizeof *revokedProxy);
    JSCell_initialize(&revokedProxy->object.cell, g_proxyStructure);
    revokedProxy->internalFields[ProxyObject_Target] = JSValue_fromCell(&otherFn->fn.object.cell);
    revokedProxy->internalFields[ProxyObject_Handler] = ValueNull;
    assert(getFunctionRealm(&g_ctx, &revokedProxy->object) == NULL);
    assert(g_typeErrorCount == 1);
    resetErrors();

    Structure *noRealmStruct = Structure_create(&g_vm, NULL, ValueNull, (TypeInfo){ ObjectType, 0 }, &g_objectInfo, 0, 0);
    JSObject *noRealmObj = arenaAllocCell(sizeof *noRealmObj);
    JSCell_initialize(&noRealmObj->cell, noRealmStruct);
    assert(getFunctionRealm(&g_ctx, noRealmObj) == &g_ctx);
    assert(g_protectBalance == 0);
}

static int g_syncBodyCalls;
static int32_t g_lastBodyState;
static int32_t g_lastBodyMode;
static JSValue g_lastBodyVal;

static JSValue syncBodyScript(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode)
{
    g_syncBodyCalls++;
    g_lastBodyState = state;
    g_lastBodyMode = mode;
    g_lastBodyVal = val;
    assert(JSGenerator_state(gen) == JSGenerator_Executing);

    if (state == 0 && mode == JSGenerator_NormalMode) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32(1));
        return JSValue_fromInt32(11);
    }
    if (state == 1 && mode == JSGenerator_ThrowMode) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32(2));
        return val;
    }
    if (state == 2 && mode == JSGenerator_ReturnMode)
        return val;
    if (state == 0 && mode == JSGenerator_ThrowMode) {
        VM_throwException(ctx, val);
        return ValueException;
    }
    return JSValue_fromInt32(99);
}

static JSValue terminatingBodyScript(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode)
{
    (void)gen;
    (void)state;
    (void)val;
    (void)mode;
    g_pendingTermination = true;
    VM_throwException(ctx, JSValue_fromInt32(555));
    return ValueException;
}

static void testSyncGeneratorResume(void)
{
    resetErrors();
    g_bodyHandler = syncBodyScript;
    g_syncBodyCalls = 0;

    bool done = false;
    assert(JSGenerator_resume(&g_ctx, ValueUndefined, ValueUndefined, JSGenerator_NormalMode, &done) == ValueException);
    assert(done && g_typeErrorCount == 1);
    resetErrors();

    JSObject *gen = JSGenerator_create(&g_vm, JSGlobalObject_generatorStructure(&g_ctx), 2);
    setupGeneratorCallable(gen);
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32(JSGenerator_Executing));
    done = false;
    assert(JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), ValueUndefined, JSGenerator_NormalMode, &done) == ValueException);
    assert(done && g_typeErrorCount == 1 && strcmp(g_lastTypeError, "Generator is executing") == 0);
    resetErrors();

    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32(JSGenerator_Init));
    JSValue out = JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromInt32(5), JSGenerator_NormalMode, &done);
    assert(out == JSValue_fromInt32(11) && !done && JSGenerator_state(gen) == 1);
    assert(g_syncBodyCalls == 1 && g_lastBodyState == 0 && g_lastBodyMode == JSGenerator_NormalMode && g_lastBodyVal == JSValue_fromInt32(5));

    JSObject *caughtObj = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    out = JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromCell(caughtObj), JSGenerator_ThrowMode, &done);
    assert(out == JSValue_fromCell(caughtObj) && !done && JSGenerator_state(gen) == 2);
    Heap_unprotect(&g_vm, out);

    JSObject *retObj = constructEmptyObject(&g_ctx, g_ctx.objectPrototype);
    out = JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromCell(retObj), JSGenerator_ReturnMode, &done);
    assert(out == JSValue_fromCell(retObj) && done && JSGenerator_state(gen) == JSGenerator_Completed);
    Heap_unprotect(&g_vm, out);

    int callsBefore = g_syncBodyCalls;
    out = JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromInt32(7), JSGenerator_NormalMode, &done);
    assert(out == ValueUndefined && done && g_syncBodyCalls == callsBefore);

    out = JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromCell(retObj), JSGenerator_ReturnMode, &done);
    assert(out == JSValue_fromCell(retObj) && done && g_syncBodyCalls == callsBefore);
    Heap_unprotect(&g_vm, out);

    assert(JSGenerator_resume(&g_ctx, JSValue_fromCell(gen), JSValue_fromInt32(88), JSGenerator_ThrowMode, &done) == ValueException);
    assert(done && g_syncBodyCalls == callsBefore);
    JSValue caught = ValueEmpty;
    assert(VM_catchException(&g_vm, &caught) && caught == JSValue_fromInt32(88));

    JSObject *genInitRet = JSGenerator_create(&g_vm, JSGlobalObject_generatorStructure(&g_ctx), 0);
    setupGeneratorCallable(genInitRet);
    callsBefore = g_syncBodyCalls;
    out = JSGenerator_resume(&g_ctx, JSValue_fromCell(genInitRet), JSValue_fromCell(retObj), JSGenerator_ReturnMode, &done);
    assert(out == JSValue_fromCell(retObj) && done && JSGenerator_state(genInitRet) == JSGenerator_Completed && g_syncBodyCalls == callsBefore);
    Heap_unprotect(&g_vm, out);

    JSObject *genThrow = JSGenerator_create(&g_vm, JSGlobalObject_generatorStructure(&g_ctx), 0);
    setupGeneratorCallable(genThrow);
    callsBefore = g_syncBodyCalls;
    assert(JSGenerator_resume(&g_ctx, JSValue_fromCell(genThrow), JSValue_fromInt32(77), JSGenerator_ThrowMode, &done) == ValueException);
    assert(done && JSGenerator_state(genThrow) == JSGenerator_Completed && g_syncBodyCalls == callsBefore);
    assert(VM_catchException(&g_vm, &caught) && caught == JSValue_fromInt32(77));

    JSObject *genTerm = JSGenerator_create(&g_vm, JSGlobalObject_generatorStructure(&g_ctx), 0);
    setupGeneratorCallable(genTerm);
    g_bodyHandler = terminatingBodyScript;
    assert(JSGenerator_resume(&g_ctx, JSValue_fromCell(genTerm), ValueUndefined, JSGenerator_NormalMode, &done) == ValueException);
    assert(JSGenerator_state(genTerm) == JSGenerator_Executing);
    resetErrors();

    assert(g_protectBalance == 0);
}

static JSValue asyncGenBodyScript(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode)
{
    (void)ctx;
    g_lastBodyState = state;
    g_lastBodyMode = mode;
    g_lastBodyVal = val;
    if (state == 0) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32((1 << JSAsyncGenerator_reasonShift) | JSAsyncGenerator_YieldNoAwait));
        return JSValue_fromInt32(101);
    }
    if (state == 1) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32((2 << JSAsyncGenerator_reasonShift) | JSAsyncGenerator_Yield));
        return JSValue_fromInt32(202);
    }
    return JSValue_fromInt32(303);
}

static JSValue asyncFnBodyScript(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode)
{
    (void)state;
    if (mode == JSGenerator_ThrowMode) {
        VM_throwException(ctx, val);
        return ValueException;
    }
    if (JSValue_asInt32(val) == 1) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32(2));
        return JSValue_fromInt32(2);
    }
    return JSValue_fromInt32(42);
}

static int g_deepStepsRemaining;
static int g_deepStepValue;

static JSValue deepYieldNoAwaitScript(JSGlobalObject *ctx, JSObject *gen, int32_t state, JSValue val, int32_t mode)
{
    (void)ctx;
    (void)val;
    (void)mode;
    if (state == 0) {
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32((1 << JSAsyncGenerator_reasonShift) | JSAsyncGenerator_Yield));
        return JSValue_fromInt32(-1);
    }
    if (g_deepStepsRemaining > 0) {
        g_deepStepsRemaining--;
        int v = g_deepStepValue++;
        JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)gen, JSGenerator_State, JSValue_fromInt32((1 << JSAsyncGenerator_reasonShift) | JSAsyncGenerator_YieldNoAwait));
        return JSValue_fromInt32(v);
    }
    return JSValue_fromInt32(g_deepStepValue++);
}

static int g_syncNextCounter;

static JSValue syncNextOk(JSGlobalObject *ctx, JSValue thisVal, uint32_t argc, const JSValue *args)
{
    (void)thisVal;
    (void)argc;
    (void)args;
    JSObject *res = createIteratorResultObject(ctx, JSValue_fromInt32(55 + g_syncNextCounter++), false);
    Heap_protect(&g_vm, JSValue_fromCell(res));
    return JSValue_fromCell(res);
}

static void testAsyncCoroutinesAndQueue(void)
{
    resetErrors();
    g_microtaskCount = 0;
    g_awaitCount = 0;

    JSObject *ir1 = createIteratorResultObject(&g_ctx, JSValue_fromInt32(12), false);
    JSObject *ir2 = createIteratorResultObject(&g_ctx, JSValue_fromInt32(34), true);
    assert(g_ctx.scopeStructures.iteratorResult != NULL);
    assert(JSCell_structure(&ir1->cell) == g_ctx.scopeStructures.iteratorResult);
    assert(JSCell_structure(&ir2->cell) == g_ctx.scopeStructures.iteratorResult);
    assert(g_ctx.scopeStructures.iteratorResult->inlineCapacity == 2);
    assert(JSObject_inlineStorage(ir1)[0] == JSValue_fromInt32(12) && JSObject_inlineStorage(ir1)[1] == ValueFalse);
    assert(JSObject_inlineStorage(ir2)[0] == JSValue_fromInt32(34) && JSObject_inlineStorage(ir2)[1] == ValueTrue);

    JSObject *qGen = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 1);
    JSPromise *targets[4];
    int32_t modes[4] = { JSGenerator_NormalMode, JSGenerator_ReturnMode, JSGenerator_ThrowMode, JSGenerator_NormalMode };
    for (int i = 0; i < 4; i++) {
        targets[i] = JSPromise_create(&g_vm, g_ctx.promiseStructure);
        JSAsyncGenerator_enqueue(&g_vm, qGen, JSValue_fromInt32(10 + i), modes[i], &targets[i]->object);
    }
    assert(!JSAsyncGenerator_isQueueEmpty(qGen));
    for (int i = 0; i < 4; i++) {
        assert(JSValue_asInt32(JSInternalFieldObject_get((JSInternalFieldObject *)qGen, JSAsyncGenerator_ResumeValue)) == 10 + i);
        assert(JSValue_asInt32(JSInternalFieldObject_get((JSInternalFieldObject *)qGen, JSAsyncGenerator_ResumeMode)) == modes[i]);
        JSObject *deq = JSAsyncGenerator_dequeue(&g_vm, qGen);
        assert(deq == &targets[i]->object);
    }
    assert(JSAsyncGenerator_isQueueEmpty(qGen));

    JSValue badP = asyncGeneratorNext(&g_ctx, ValueNull, ValueUndefined);
    JSPromise *badPromise = (JSPromise *)JSValue_asCell(badP);
    assert(JSPromise_status(badPromise) == JSPromise_Rejected);
    Heap_unprotect(&g_vm, badP);

    JSObject *agThrow = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 0);
    JSValue pt = asyncGeneratorThrow(&g_ctx, JSValue_fromCell(agThrow), JSValue_fromInt32(909));
    assert(JSGenerator_state(agThrow) == JSGenerator_Completed);
    assert(JSPromise_status((JSPromise *)JSValue_asCell(pt)) == JSPromise_Rejected);
    assert(JSPromise_result((JSPromise *)JSValue_asCell(pt)) == JSValue_fromInt32(909));
    Heap_unprotect(&g_vm, pt);

    JSObject *agRet = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 0);
    g_awaitCount = 0;
    JSValue pr = asyncGeneratorReturn(&g_ctx, JSValue_fromCell(agRet), JSValue_fromInt32(808));
    assert(JSGenerator_state(agRet) == JSAsyncGenerator_DrainingQueue && g_awaitCount == 1);
    assert(g_awaits[0].task == InternalMicrotask_AsyncGeneratorAwaitReturn);
    assert(g_awaits[0].resolution == JSValue_fromInt32(808) && g_awaits[0].context == JSValue_fromCell(agRet));
    JSValue microArgs[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, JSValue_fromInt32(123) };
    g_asyncContext = JSValue_fromInt32(7);
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, microArgs));
    assert(g_asyncContext == JSValue_fromInt32(7));
    assert(JSGenerator_state(agRet) == JSGenerator_Completed);
    JSPromise *retPromise = (JSPromise *)JSValue_asCell(pr);
    assert(JSPromise_status(retPromise) == JSPromise_Fulfilled);
    JSObject *retIter = (JSObject *)JSValue_asCell(JSPromise_result(retPromise));
    assert(JSObject_inlineStorage(retIter)[0] == JSValue_fromInt32(808) && JSObject_inlineStorage(retIter)[1] == ValueTrue);
    Heap_unprotect(&g_vm, pr);

    g_bodyHandler = asyncGenBodyScript;
    g_awaitCount = 0;
    JSObject *ag = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 0);
    setupGeneratorCallable(ag);
    JSValue p1 = asyncGeneratorNext(&g_ctx, JSValue_fromCell(ag), JSValue_fromInt32(1));
    JSPromise *pr1 = (JSPromise *)JSValue_asCell(p1);
    assert(JSPromise_status(pr1) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result(pr1)))[0] == JSValue_fromInt32(101));
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result(pr1)))[1] == ValueFalse);
    assert(JSAsyncGenerator_isSuspendedYieldState(JSGenerator_state(ag)));
    Heap_unprotect(&g_vm, p1);

    JSValue p2 = asyncGeneratorNext(&g_ctx, JSValue_fromCell(ag), JSValue_fromInt32(2));
    assert(g_awaitCount == 1 && g_awaits[0].task == InternalMicrotask_AsyncGeneratorYieldAwaited);
    assert(g_awaits[0].resolution == JSValue_fromInt32(202) && g_awaits[0].context == JSValue_fromCell(ag));
    JSValue p3 = asyncGeneratorNext(&g_ctx, JSValue_fromCell(ag), JSValue_fromInt32(3));
    JSValue p4 = asyncGeneratorNext(&g_ctx, JSValue_fromCell(ag), JSValue_fromInt32(4));
    JSValue yieldArgs[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, yieldArgs));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(p2)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(p2))))[0] == JSValue_fromInt32(202));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(p3)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(p3))))[0] == JSValue_fromInt32(303));
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(p3))))[1] == ValueTrue);
    assert(JSPromise_status((JSPromise *)JSValue_asCell(p4)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(p4))))[0] == ValueUndefined);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(p4))))[1] == ValueTrue);
    assert(JSGenerator_state(ag) == JSGenerator_Completed);
    Heap_unprotect(&g_vm, p2);
    Heap_unprotect(&g_vm, p3);
    Heap_unprotect(&g_vm, p4);

    enum { deepQueueCount = 5000 };
    JSValue *deepPromises = malloc((deepQueueCount + 2) * sizeof *deepPromises);
    assert(deepPromises);
    g_bodyHandler = deepYieldNoAwaitScript;
    g_deepStepsRemaining = deepQueueCount;
    g_deepStepValue = 0;
    g_awaitCount = 0;
    JSObject *deepAg = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 0);
    setupGeneratorCallable(deepAg);
    deepPromises[0] = asyncGeneratorNext(&g_ctx, JSValue_fromCell(deepAg), ValueUndefined);
    assert(g_awaitCount == 1 && g_awaits[0].task == InternalMicrotask_AsyncGeneratorYieldAwaited);
    assert(g_awaits[0].resolution == JSValue_fromInt32(-1) && g_awaits[0].context == JSValue_fromCell(deepAg));
    for (int i = 1; i <= deepQueueCount + 1; i++)
        deepPromises[i] = asyncGeneratorNext(&g_ctx, JSValue_fromCell(deepAg), ValueUndefined);
    JSValue deepYieldArgs[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, deepYieldArgs));
    assert(JSGenerator_state(deepAg) == JSGenerator_Completed);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(deepPromises[0]))))[0] == JSValue_fromInt32(-1));
    for (int i = 1; i <= deepQueueCount; i++) {
        JSPromise *dp = (JSPromise *)JSValue_asCell(deepPromises[i]);
        assert(JSPromise_status(dp) == JSPromise_Fulfilled);
        JSObject *iter = (JSObject *)JSValue_asCell(JSPromise_result(dp));
        assert(JSObject_inlineStorage(iter)[0] == JSValue_fromInt32(i - 1));
        assert(JSObject_inlineStorage(iter)[1] == ValueFalse);
    }
    JSPromise *lastDeep = (JSPromise *)JSValue_asCell(deepPromises[deepQueueCount + 1]);
    assert(JSPromise_status(lastDeep) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result(lastDeep)))[0] == JSValue_fromInt32(deepQueueCount));
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result(lastDeep)))[1] == ValueTrue);
    for (int i = 0; i <= deepQueueCount + 1; i++)
        Heap_unprotect(&g_vm, deepPromises[i]);
    free(deepPromises);

    g_bodyHandler = asyncFnBodyScript;
    g_awaitCount = 0;
    JSObject *af = JSAsyncFunctionGenerator_create(&g_vm, JSGlobalObject_asyncFunctionGeneratorStructure(&g_ctx), 0);
    setupGeneratorCallable(af);
    JSPromise *afPromise = JSPromise_create(&g_vm, g_ctx.promiseStructure);
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)af, JSAsyncFunctionGenerator_Context, JSValue_fromCell(afPromise));
    asyncFunctionDrive(&g_ctx, af, JSValue_fromCell(VM_fastSentinel(&g_vm, fastAsyncGeneratorSentinel)));
    assert(g_awaitCount == 0);
    asyncFunctionDrive(&g_ctx, af, JSValue_fromInt32(1));
    assert(g_awaitCount == 1 && g_awaits[0].task == InternalMicrotask_AsyncFunctionResume);
    assert(g_awaits[0].resolution == JSValue_fromInt32(1) && g_awaits[0].context == JSValue_fromCell(af));
    JSValue afArgs1[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, afArgs1));
    assert(g_awaitCount == 2 && g_awaits[1].task == InternalMicrotask_AsyncFunctionResume);
    assert(g_awaits[1].resolution == JSValue_fromInt32(2) && g_awaits[1].context == JSValue_fromCell(af));
    JSValue afArgs2[4] = { ValueUndefined, g_awaits[1].resolution, g_awaits[1].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[1].task, JSPromise_Fulfilled, afArgs2));
    assert(JSPromise_status(afPromise) == JSPromise_Fulfilled && JSPromise_result(afPromise) == JSValue_fromInt32(42));

    JSObject *afReject = JSAsyncFunctionGenerator_create(&g_vm, JSGlobalObject_asyncFunctionGeneratorStructure(&g_ctx), 0);
    setupGeneratorCallable(afReject);
    JSPromise *afRejectPromise = JSPromise_create(&g_vm, g_ctx.promiseStructure);
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)afReject, JSAsyncFunctionGenerator_Context, JSValue_fromCell(afRejectPromise));
    JSValue afRejArgs[4] = { ValueUndefined, JSValue_fromInt32(666), JSValue_fromCell(afReject), ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, InternalMicrotask_AsyncFunctionResume, JSPromise_Rejected, afRejArgs));
    assert(JSPromise_status(afRejectPromise) == JSPromise_Rejected && JSPromise_result(afRejectPromise) == JSValue_fromInt32(666));

    Structure *syncItStruct = Structure_create(&g_vm, &g_ctx, JSValue_fromCell(g_ctx.objectPrototype), (TypeInfo){ FinalObjectType, 0 }, &g_syncIteratorInfo, 0, 0);
    MockSyncIterator *syncIt = arenaAllocCell(sizeof *syncIt);
    JSCell_initialize(&syncIt->object.cell, syncItStruct);
    MockFunctionData *nextFn = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "next", 0.0, true, false);
    MockFunctionData *retFn = makeMockFunction(&g_ctx, g_ctx.scopeStructures.functions[FunctionStructure_Sloppy], "return", 0.0, true, false);
    syncIt->nextMethod = JSValue_fromCell(&nextFn->fn.object.cell);
    syncIt->returnMethod = JSValue_fromCell(&retFn->fn.object.cell);
    syncIt->throwMethod = ValueUndefined;
    g_syncNextCounter = 0;
    g_syncNextHandler = syncNextOk;
    g_syncReturnHandler = NULL;
    g_syncThrowHandler = NULL;

    JSAsyncFromSyncIterator *afsi = arenaAllocCell(sizeof *afsi);
    JSCell_initialize(&afsi->object.cell, g_asyncFromSyncStructure);
    afsi->syncIteratorAndMode = (uint64_t)(uintptr_t)&syncIt->object | ((uint64_t)IterationMode_Generic << JSPromise_flagsShift);
    afsi->nextMethod = syncIt->nextMethod;

    g_awaitCount = 0;
    JSValue np = asyncFromSyncIteratorNext(&g_ctx, afsi, ValueEmpty);
    assert(g_awaitCount == 1 && g_awaits[0].task == InternalMicrotask_AsyncFromSyncIteratorContinue);
    assert(g_awaits[0].resolution == JSValue_fromInt32(55) && g_awaits[0].context == JSValue_fromCell(afsi));
    JSValue contRej[4] = { ValueUndefined, JSValue_fromInt32(404), g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Rejected, contRej));
    assert(syncIt->returnCalls == 1);
    assert(JSPromise_status((JSPromise *)JSValue_asCell(np)) == JSPromise_Rejected && JSPromise_result((JSPromise *)JSValue_asCell(np)) == JSValue_fromInt32(404));
    Heap_unprotect(&g_vm, np);

    g_awaitCount = 0;
    JSValue ov1 = asyncFromSyncIteratorNext(&g_ctx, afsi, ValueEmpty);
    JSValue ov2 = asyncFromSyncIteratorNext(&g_ctx, afsi, ValueEmpty);
    assert(g_awaitCount == 2);
    assert(g_awaits[0].task == InternalMicrotask_AsyncFromSyncIteratorContinue && g_awaits[0].context == JSValue_fromCell(afsi));
    assert(g_awaits[1].task == InternalMicrotask_AsyncFromSyncIteratorContinue && JSValue_asCell(g_awaits[1].context)->type == JSSlimPromiseReactionType);
    JSValue ov2Args[4] = { ValueUndefined, g_awaits[1].resolution, g_awaits[1].context, ValueUndefined };
    JSValue ov1Args[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[1].task, JSPromise_Fulfilled, ov2Args));
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, ov1Args));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(ov1)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(ov1))))[0] == JSValue_fromInt32(56));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(ov2)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(ov2))))[0] == JSValue_fromInt32(57));
    Heap_unprotect(&g_vm, ov1);
    Heap_unprotect(&g_vm, ov2);

    g_awaitCount = 0;
    JSValue ovRej1 = asyncFromSyncIteratorNext(&g_ctx, afsi, ValueEmpty);
    JSValue ovRej2 = asyncFromSyncIteratorNext(&g_ctx, afsi, ValueEmpty);
    assert(g_awaitCount == 2 && JSValue_asCell(g_awaits[1].context)->type == JSSlimPromiseReactionType);
    int returnCallsBefore = syncIt->returnCalls;
    JSValue ovRej2Args[4] = { ValueUndefined, JSValue_fromInt32(502), g_awaits[1].context, ValueUndefined };
    JSValue ovRej1Args[4] = { ValueUndefined, g_awaits[0].resolution, g_awaits[0].context, ValueUndefined };
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[1].task, JSPromise_Rejected, ovRej2Args));
    assert(syncIt->returnCalls == returnCallsBefore + 1);
    assert(JSPromise_status((JSPromise *)JSValue_asCell(ovRej2)) == JSPromise_Rejected && JSPromise_result((JSPromise *)JSValue_asCell(ovRej2)) == JSValue_fromInt32(502));
    assert(runInternalMicrotaskOfCoroutines(&g_ctx, g_awaits[0].task, JSPromise_Fulfilled, ovRej1Args));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(ovRej1)) == JSPromise_Fulfilled);
    Heap_unprotect(&g_vm, ovRej1);
    Heap_unprotect(&g_vm, ovRej2);

    JSValue tp = asyncFromSyncIteratorThrow(&g_ctx, afsi, JSValue_fromInt32(1));
    assert(syncIt->returnCalls == returnCallsBefore + 2);
    assert(JSPromise_status((JSPromise *)JSValue_asCell(tp)) == JSPromise_Rejected);
    Heap_unprotect(&g_vm, tp);

    syncIt->returnMethod = ValueUndefined;
    JSValue rp = asyncFromSyncIteratorReturn(&g_ctx, afsi, JSValue_fromInt32(99));
    assert(JSPromise_status((JSPromise *)JSValue_asCell(rp)) == JSPromise_Fulfilled);
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(rp))))[0] == JSValue_fromInt32(99));
    assert(JSObject_inlineStorage((JSObject *)JSValue_asCell(JSPromise_result((JSPromise *)JSValue_asCell(rp))))[1] == ValueTrue);
    Heap_unprotect(&g_vm, rp);

    g_microtaskCount = 0;
    g_awaitCount = 0;
    JSObject *driver = JSAsyncFunctionGenerator_create(&g_vm, JSGlobalObject_asyncFunctionGeneratorStructure(&g_ctx), 0);
    JSObject *doneAg = JSAsyncGenerator_create(&g_vm, JSGlobalObject_asyncGeneratorStructure(&g_ctx), 0);
    JSInternalFieldObject_put(&g_vm, (JSInternalFieldObject *)doneAg, JSGenerator_State, JSValue_fromInt32(JSGenerator_Completed));
    JSValue sentinel = asyncIteratorNextWithDriver(&g_ctx, doneAg, driver, ValueEmpty);
    assert(sentinel == JSValue_fromCell(VM_fastSentinel(&g_vm, fastAsyncGeneratorSentinel)));
    assert(g_microtaskCount == 1 && g_microtasks[0].task == InternalMicrotask_AsyncGeneratorDriverResume);
    JSValue cachedObj1 = g_microtasks[0].args[1];
    sentinel = asyncIteratorNextWithDriver(&g_ctx, doneAg, driver, ValueEmpty);
    assert(sentinel == JSValue_fromCell(VM_fastSentinel(&g_vm, fastAsyncGeneratorSentinel)));
    assert(g_microtaskCount == 2 && g_microtasks[1].args[1] == cachedObj1);

    g_objectPrototypeNonThenable = false;
    sentinel = asyncIteratorNextWithDriver(&g_ctx, doneAg, driver, ValueEmpty);
    assert(sentinel == JSValue_fromCell(VM_fastSentinel(&g_vm, fastAsyncGeneratorSentinel)));
    assert(g_microtaskCount == 2 && g_awaitCount == 1 && g_awaits[0].task == InternalMicrotask_AsyncGeneratorDriverResume && g_awaits[0].context == JSValue_fromCell(driver));
    g_objectPrototypeNonThenable = true;

    JSValue nonObjArgs[4] = { ValueUndefined, ValueUndefined, ValueUndefined, ValueUndefined };
    assert(!runInternalMicrotaskOfCoroutines(&g_ctx, InternalMicrotask_AsyncFunctionResume, JSPromise_Fulfilled, nonObjArgs));
    JSValue wrongTaskArgs[4] = { ValueUndefined, ValueUndefined, JSValue_fromCell(af), ValueUndefined };
    assert(!runInternalMicrotaskOfCoroutines(&g_ctx, InternalMicrotask_PromiseReactionJob, JSPromise_Fulfilled, wrongTaskArgs));

    assert(g_protectBalance == 0);
}

static void cleanupWorld(void)
{
    for (uint32_t i = 0; i < g_allocCount; i++)
        free(g_allocs[i]);
    g_allocCount = 0;
}

int main(void)
{
    initWorld();
    testBoundFunctions();
    testGeneratorsAndSubclassAndRealm();
    testSyncGeneratorResume();
    testAsyncCoroutinesAndQueue();
    cleanupWorld();
    printf("bound_and_coroutine ok\n");
    return 0;
}
