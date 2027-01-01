/// One executable for each function in C, and the adapters. After runtime/NativeExecutable.cpp, JSNativeStdFunction.cpp, VM.cpp and jit/JITThunks.cpp (two-clause and three-clause BSD).
#include "options.h"
#include "JSGlobalObject.h"
#include "NativeExecutable.h"
#include "JSFunction.h"
#include "ScopeInternals.h"
#include "StructureCache.h"

extern const ClassInfo NativeExecutable_info;
extern const TypeInfo NativeExecutable_typeInfo;
void llint_native_call_trampoline(void), llint_native_construct_trampoline(void);
JSValue JS_ConcatString3(JSContext *ctx, const char *before, JSValue text, const char *behind);

/// The set has the weak handle and the hash, so a search looks only at executables with the same hash. An empty place has no handle, a removed one `removed`.
typedef struct NativeExecutableSlot { WeakImpl *weak; uint32_t hash; } NativeExecutableSlot;
struct NativeFunctions {
    IsoSubspace executables, closures;
    Structure *executableStructure;
    NativeExecutableSlot *slots;
    uint32_t capacity, count, used;
};
static WeakImpl removed;
static const HeapCellType executableCells = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .destroy = NativeExecutable_destroy }, closureCells = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .destroy = JSNativeClosure_destroy };

static NativeFunctions *NativeFunctions_of(VM *vm)
{
    NativeFunctions **at = VM_nativeFunctions(vm);
    if (*at)
        return *at;
    NativeFunctions *n = zeroedMalloc(sizeof *n);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&n->executables, space, "NativeExecutable", &executableCells, sizeof(NativeExecutable), &space->defaultAllocator);
    IsoSubspace_initialize(&n->closures, space, "JSNativeClosure", &closureCells, sizeof(JSNativeClosure), &space->defaultAllocator);
    *at = n;
    n->executableStructure = Structure_create(vm, NULL, ValueNull, NativeExecutable_typeInfo, &NativeExecutable_info, 0, 0);
    return n;
}
void NativeFunctions_visit(VM *vm, SlotVisitor *v)
{
    const NativeFunctions *n = *VM_nativeFunctions(vm);
    if (n && n->executableStructure)
        SlotVisitor_appendCell(v, n->executableStructure);
}
void NativeFunctions_end(VM *vm)
{
    NativeFunctions *n = *VM_nativeFunctions(vm);
    if (!n)
        return;
    free(n->slots);
    free(n);
    *VM_nativeFunctions(vm) = NULL;
}
uint32_t NativeFunctions_count(VM *vm) { return NativeFunctions_of(vm)->count; }

static HostFunctionKey keyOf(const NativeExecutable *e)
{
    return (HostFunctionKey){ .function = e->function, .constructor = e->constructor, .target = e->target.any, .name = e->name, .magic = e->magic, .cproto = e->cproto, .length = e->length, .implementationVisibility = e->implementationVisibility };
}
static bool isEqual(const HostFunctionKey *a, const HostFunctionKey *b)
{
    return a->function == b->function && a->constructor == b->constructor && a->target == b->target && a->name == b->name && a->magic == b->magic && a->cproto == b->cproto && a->length == b->length
        && a->implementationVisibility == b->implementationVisibility;
}
static uint32_t hashOf(const HostFunctionKey *key)
{
    const uint64_t words[] = { (uintptr_t)key->function, (uintptr_t)key->constructor, (uintptr_t)key->target, key->name | (uint64_t)(uint16_t)key->magic << 32 | (uint64_t)key->cproto << 48 | (uint64_t)key->length << 56, key->implementationVisibility };
    uint64_t h = 0;
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        h = (h ^ words[i]) * 0x9e3779b97f4a7c15;
        h ^= h >> 32;
    }
    return (uint32_t)h;
}
/// A handle may be dead and not finalized yet; its cell can still be read, as in getMayBeDyingNativeExecutable().
static NativeExecutable *executableOfHandle(WeakImpl *weak) { return (NativeExecutable *)(void *)JSValue_asCell(weak->jsValue); }
static NativeExecutableSlot *findSlot(const NativeFunctions *n, const HostFunctionKey *key, uint32_t hash)
{
    for (uint32_t i = hash; n->capacity; i++) {
        NativeExecutableSlot *slot = &n->slots[i & (n->capacity - 1)];
        if (!slot->weak)
            return NULL;
        if (slot->weak == &removed || slot->hash != hash)
            continue;
        const HostFunctionKey other = keyOf(executableOfHandle(slot->weak));
        if (isEqual(key, &other))
            return slot;
    }
    return NULL;
}
static void insert(NativeFunctions *n, WeakImpl *weak, uint32_t hash)
{
    uint32_t i = hash & (n->capacity - 1);
    while (n->slots[i].weak && n->slots[i].weak != &removed)
        i = (i + 1) & (n->capacity - 1);
    n->used += !n->slots[i].weak;
    n->count++;
    n->slots[i] = (NativeExecutableSlot){ weak, hash };
}
static void makeRoom(NativeFunctions *n)
{
    if ((n->used + 1) * 4 <= n->capacity * 3)
        return;
    const uint32_t oldCapacity = n->capacity;
    NativeExecutableSlot *old = n->slots;
    n->capacity = oldCapacity ? n->count * 2 >= oldCapacity ? oldCapacity * 2 : oldCapacity : 64;
    n->slots = zeroedMalloc(n->capacity * sizeof *n->slots);
    n->count = n->used = 0;
    for (uint32_t i = 0; i < oldCapacity; i++) {
        if (old[i].weak && old[i].weak != &removed)
            insert(n, old[i].weak, old[i].hash);
    }
    free(old);
}
/// JITThunks::finalize. If a new one with the same key has taken the place already, the handle is another one and nothing is left to do.
static void finalizeExecutable(VM *vm, JSCell *cell, void *context)
{
    (void)context;
    NativeFunctions *n = *VM_nativeFunctions(vm);
    const HostFunctionKey key = keyOf((NativeExecutable *)(void *)cell);
    NativeExecutableSlot *slot = findSlot(n, &key, hashOf(&key));
    if (!slot || executableOfHandle(slot->weak) != (void *)cell)
        return;
    Weak_clear(slot->weak);
    slot->weak = &removed;
    n->count--;
}
static const WeakHandleOwner executableOwner = { .finalize = finalizeExecutable };

/// jitCodeForCallTrampoline and jitCodeForConstructTrampoline: of the process, they never go.
static JITCode callCode = { .refCount = 1, .jitType = JITType_HostCallThunk, .entry = { (void *)llint_native_call_trampoline, (void *)llint_native_call_trampoline } };
static JITCode constructCode = { .refCount = 1, .jitType = JITType_HostCallThunk, .entry = { (void *)llint_native_construct_trampoline, (void *)llint_native_construct_trampoline } };

#if defined(LOKMA_JIT)
/// NativeJITCode: the entry is a thunk, which stays until the runtime ends.
static void destroyNativeCode(VM *vm, JITCode *code)
{
    (void)vm;
    free(code);
}
static const JITCodeMethods nativeCodeMethods = { .destroy = destroyNativeCode };
static JITCode *newNativeCode(const void *entry)
{
    JITCode *code = calloc(1, sizeof *code);
    RELEASE_ASSERT(code);
    *code = (JITCode){ .vtable = &nativeCodeMethods, .refCount = 1, .jitType = JITType_HostCallThunk, .entry = { (void *)(uintptr_t)entry, (void *)(uintptr_t)entry } };
    return code;
}
#endif
/// JITThunks::hostFunctionStub(). Without machine code every executable has the two trampolines of the interpreter, and `thunk` is not used: so does JavaScriptCore with useJIT off.
NativeExecutable *VM_getHostFunction(JSGlobalObject *ctx, const HostFunctionKey *key, ThunkGenerator *thunk, Intrinsic intrinsic, const struct DOMJITSignature *signature, uint8_t readsArguments)
{
    (void)thunk;
    VM *vm = ctx->rt;
    NativeFunctions *n = NativeFunctions_of(vm);
    ASSERT(key->function && key->constructor);
    const uint32_t hash = hashOf(key);
    NativeExecutableSlot *slot = findSlot(n, key, hash);
    if (slot) {
        JSCell *live = Weak_get(slot->weak);
        if (live)
            return (NativeExecutable *)(void *)live;
    }
    NativeExecutable *e = LocalAllocator_allocate(vm, &n->executables.localAllocator, n->executables.localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    const uint8_t reads = NativeFunction_argumentsRead((JSCFunctionEnum)key->cproto);
    *e = (NativeExecutable){
        .jitCodeForCall = &callCode, .jitCodeForConstruct = &constructCode, .jitCodeForCallWithArityCheck = callCode.entry.addressForCallWithArityCheck,
        .jitCodeForConstructWithArityCheck = constructCode.entry.addressForCallWithArityCheck, .function = key->function, .constructor = key->constructor, .target.any = key->target,
        .name = JS_DupAtomRT(vm, key->name), .magic = key->magic, .cproto = key->cproto, .length = key->length, .intrinsic = (uint8_t)intrinsic, .implementationVisibility = key->implementationVisibility,
        .readsArguments = readsArguments > reads ? readsArguments : reads, .signature = signature,
    };
#if defined(LOKMA_JIT)
    if (Options.useJIT) {
        e->jitCodeForCall = newNativeCode(thunk ? JITThunks_getByGenerator(vm, thunk) : JITThunks_get(vm, ThunkID_NativeCall));
        e->jitCodeForConstruct = newNativeCode(JITThunks_get(vm, ThunkID_NativeConstruct));
        e->jitCodeForCallWithArityCheck = e->jitCodeForCall->entry.addressForCallWithArityCheck;
        e->jitCodeForConstructWithArityCheck = e->jitCodeForConstruct->entry.addressForCallWithArityCheck;
    } else
#endif
    {
        JITCode_ref(&callCode);
        JITCode_ref(&constructCode);
    }
    Cell_initialize(&e->cell, n->executableStructure);
    WeakImpl *weak = Weak_new(ctx, &e->cell, &executableOwner, NULL);
    slot = findSlot(n, key, hash);
    if (slot) {
        ASSERT(!Weak_get(slot->weak));
        Weak_clear(slot->weak);
        slot->weak = weak;
        return JSCell_finishCreation(vm, e);
    }
    makeRoom(n);
    insert(n, weak, hash);
    return JSCell_finishCreation(vm, e);
}

void NativeExecutable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    SlotVisitor_appendCell(v, ((NativeExecutable *)(void *)cell)->asString);
}
void NativeExecutable_destroy(VM *vm, JSCell *cell)
{
    NativeExecutable *e = (NativeExecutable *)(void *)cell;
    JITCode_deref(vm, e->jitCodeForCall);
    JITCode_deref(vm, e->jitCodeForConstruct);
    JS_FreeAtomRT(vm, e->name);
}
JSString *NativeExecutable_toString(JSGlobalObject *ctx, NativeExecutable *e)
{
    if (e->asString)
        return e->asString;
    JSValue name = js_get_function_name(ctx, e->name);
    if (name == ValueException)
        return NULL;
    JSValue text = JS_ConcatString3(ctx, "function ", name, "() {\n    [native code]\n}");
    if (text == ValueException)
        return NULL;
    atomic_thread_fence(memory_order_release);
    e->asString = (JSString *)(void *)JSValue_asCell(text);
    Heap_writeBarrierOwner(ctx->rt, &e->cell);
    Heap_unprotect(ctx->rt, text);
    return e->asString;
}

/// The adapters. Each asks for its callee before it runs anything: a script that it calls has frames of its own.
static JSFunction *callee(JSGlobalObject *ctx) { return (JSFunction *)(void *)JSValue_asCell(VM_fields(ctx->rt)->topCallFrame->callee); }
static const NativeExecutable *executable(JSGlobalObject *ctx) { return (const NativeExecutable *)(const void *)JSFunction_executable(callee(ctx)); }
static JSCFunctionType target(const NativeExecutable *e) { return (JSCFunctionType){ .generic = (JSCFunction *)e->target.any }; }
#define ADAPTER(name) static JSValue name(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv)
#define ARGUMENTS (JSValueConst *)(uintptr_t)argv

JSValue callHostFunctionAsConstructor(JSGlobalObject *ctx, JSValue newTarget, int argc, const JSValue *argv)
{
    (void)newTarget, (void)argc, (void)argv;
    throwNotAConstructorError(ctx, JSValue_fromCell(callee(ctx)));
    return ValueException;
}
ADAPTER(callGeneric)
{
    return target(executable(ctx)).generic(ctx, thisValue, argc, ARGUMENTS);
}
ADAPTER(callConstructorWithoutNew)
{
    (void)thisValue, (void)argc, (void)argv;
    return js_throw_without_new(ctx);
}
ADAPTER(callConstructorAsFunction)
{
    (void)thisValue;
    return target(executable(ctx)).constructor_or_func(ctx, ValueUndefined, argc, ARGUMENTS);
}
ADAPTER(callConstructorWithMagicAsFunction)
{
    (void)thisValue;
    const NativeExecutable *e = executable(ctx);
    return target(e).generic_magic(ctx, ValueUndefined, argc, ARGUMENTS, e->magic);
}
ADAPTER(callWithMagic)
{
    const NativeExecutable *e = executable(ctx);
    return target(e).generic_magic(ctx, thisValue, argc, ARGUMENTS, e->magic);
}
ADAPTER(callOnDoubles)
{
    (void)thisValue, (void)argc;
    const NativeExecutable *e = executable(ctx);
    double a, b;
    if (JS_ToFloat64(ctx, &a, argv[0]))
        return ValueException;
    if (e->cproto == JS_CFUNC_f_f)
        return JS_NewNumber(ctx, e->target.f_f(a));
    if (JS_ToFloat64(ctx, &b, argv[1]))
        return ValueException;
    return JS_NewNumber(ctx, e->target.f_f_f(a, b));
}
ADAPTER(callGetter)
{
    (void)argc, (void)argv;
    return target(executable(ctx)).getter(ctx, thisValue);
}
ADAPTER(callSetter)
{
    (void)argc;
    return target(executable(ctx)).setter(ctx, thisValue, argv[0]);
}
ADAPTER(callGetterWithMagic)
{
    (void)argc, (void)argv;
    const NativeExecutable *e = executable(ctx);
    return target(e).getter_magic(ctx, thisValue, e->magic);
}
ADAPTER(callSetterWithMagic)
{
    (void)argc;
    const NativeExecutable *e = executable(ctx);
    return target(e).setter_magic(ctx, thisValue, argv[0], e->magic);
}
/// `done` 2: the function gave the result object itself.
ADAPTER(callIteratorNext)
{
    const NativeExecutable *e = executable(ctx);
    int done = 0;
    JSValue value = target(e).iterator_next(ctx, thisValue, argc, ARGUMENTS, &done, e->magic);
    return value == ValueException || done == 2 ? value : js_create_iterator_result(ctx, value, done);
}

uint8_t NativeFunction_argumentsRead(JSCFunctionEnum cproto)
{
    switch (cproto) {
    case JS_CFUNC_f_f_f: return 2;
    case JS_CFUNC_f_f: case JS_CFUNC_setter: case JS_CFUNC_setter_magic: return 1;
    case JS_CFUNC_generic: case JS_CFUNC_generic_magic: case JS_CFUNC_constructor: case JS_CFUNC_constructor_magic: case JS_CFUNC_constructor_or_func: case JS_CFUNC_constructor_or_func_magic:
    case JS_CFUNC_getter: case JS_CFUNC_getter_magic: case JS_CFUNC_iterator_next: return 0;
    }
    RELEASE_ASSERT(false);
    return 0;
}
HostFunctionKey HostFunctionKey_forCFunction(void *target, JSAtom name, int length, JSCFunctionEnum cproto, int magic)
{
    NativeFunction *itself = callGeneric, *function = NULL, *constructor = callHostFunctionAsConstructor;
    switch (cproto) {
    case JS_CFUNC_generic: function = itself; break;
    case JS_CFUNC_generic_magic: function = callWithMagic; break;
    case JS_CFUNC_constructor: function = callConstructorWithoutNew, constructor = itself; break;
    case JS_CFUNC_constructor_magic: function = callConstructorWithoutNew, constructor = callWithMagic; break;
    case JS_CFUNC_constructor_or_func: function = callConstructorAsFunction, constructor = itself; break;
    case JS_CFUNC_constructor_or_func_magic: function = callConstructorWithMagicAsFunction, constructor = callWithMagic; break;
    case JS_CFUNC_f_f: case JS_CFUNC_f_f_f: function = callOnDoubles; break;
    case JS_CFUNC_getter: function = callGetter; break;
    case JS_CFUNC_setter: function = callSetter; break;
    case JS_CFUNC_getter_magic: function = callGetterWithMagic; break;
    case JS_CFUNC_setter_magic: function = callSetterWithMagic; break;
    case JS_CFUNC_iterator_next: function = callIteratorNext; break;
    }
    RELEASE_ASSERT(function);
    return (HostFunctionKey){ .function = function, .constructor = constructor, .target = target, .name = name, .magic = (int16_t)magic, .cproto = (uint8_t)cproto, .length = (uint8_t)length, .implementationVisibility = ImplementationVisibility_Public };
}

static void replaceExecutable(VM *vm, JSFunction *f, NativeExecutable *e)
{
    FunctionRareData *r = JSFunction_rareData(f);
    if (r) {
        r->executable = &e->cell;
        Heap_writeBarrierOwner(vm, &r->cell);
        return;
    }
    f->executableOrRareData = (uintptr_t)e;
    Heap_writeBarrierOwner(vm, &f->object.cell);
}
void js_replace_c_function(JSRuntime *rt, JSValueConst object, JSCFunction *func)
{
    JSFunction *f = (JSFunction *)(void *)JSValue_asCell(object);
    const NativeExecutable *old = (const NativeExecutable *)(const void *)JSFunction_executable(f);
    ASSERT(old->cell.type == NativeExecutableType);
    HostFunctionKey key = keyOf(old);
    key.target = (void *)func;
    replaceExecutable(rt, f, VM_getHostFunction((JSGlobalObject *)(void *)f->scopeChain, &key, NULL, NoIntrinsic, NULL, old->readsArguments));
}
static NativeFunction *constructorFor(const HostFunctionKey *key)
{
    switch (key->cproto) {
    case JS_CFUNC_constructor: case JS_CFUNC_constructor_or_func:
        return callGeneric;
    case JS_CFUNC_constructor_magic: case JS_CFUNC_constructor_or_func_magic:
        return callWithMagic;
    default:
        return key->function;
    }
}
void JSFunction_setNativeConstructor(JSGlobalObject *ctx, JSFunction *f, bool constructs)
{
    const NativeExecutable *old = (const NativeExecutable *)(const void *)JSFunction_executable(f);
    ASSERT(old->cell.type == NativeExecutableType);
    if (NativeExecutable_isConstructor(old) == constructs)
        return;
    HostFunctionKey key = keyOf(old);
    key.constructor = constructs ? constructorFor(&key) : callHostFunctionAsConstructor;
    Intrinsic intrinsic = NativeExecutable_intrinsic(old);
    ThunkGenerator *thunk = NULL;
#if defined(LOKMA_JIT)
    thunk = VM_thunkGeneratorForIntrinsic(intrinsic);
#endif
    replaceExecutable(ctx->rt, f, VM_getHostFunction(ctx, &key, thunk, intrinsic, old->signature, old->readsArguments));
}

/// runStdFunction: the function in C lies in the object, not in the executable.
ADAPTER(runStdFunction)
{
    JSNativeStdFunction *f = (JSNativeStdFunction *)(void *)callee(ctx);
    return f->target(ctx, thisValue, argc, ARGUMENTS, f->magic, f->captures);
}
ADAPTER(runClosure)
{
    JSNativeClosure *f = (JSNativeClosure *)(void *)callee(ctx);
    if (f->length <= UINT8_MAX || argc >= f->length)
        return f->target(ctx, thisValue, argc, ARGUMENTS, f->magic, f->opaque);
    JSValue *args = js_malloc(ctx, f->length * sizeof *args);
    if (!args)
        return ValueException;
    for (int i = 0; i < f->length; i++)
        args[i] = i < argc ? argv[i] : ValueUndefined;
    JSValue result = f->target(ctx, thisValue, argc, args, f->magic, f->opaque);
    js_free(ctx, args);
    return result;
}
void JSNativeStdFunction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSNativeStdFunction *f = (JSNativeStdFunction *)(void *)cell;
    JSFunction_visitChildren(cell, v);
    for (uint32_t i = 0; i < f->captureCount; i++)
        SlotVisitor_append(v, f->captures[i]);
}
void JSNativeClosure_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    JSNativeClosure *f = (JSNativeClosure *)(void *)cell;
    if (f->finalize)
        f->finalize(f->opaque);
}
static void beginFunction(JSGlobalObject *ctx, JSFunction *f, NativeExecutable *e, const Structure *s)
{
    f->scopeChain = (JSScope *)(void *)ctx;
    f->executableOrRareData = (uintptr_t)e;
    Cell_initialize(&f->object.cell, s);
}
static NativeExecutable *executableForStdFunction(JSGlobalObject *ctx, NativeFunction *run, JSAtom name, int length)
{
    const HostFunctionKey key = { .function = run, .constructor = callHostFunctionAsConstructor, .name = name, .length = (uint8_t)length, .implementationVisibility = ImplementationVisibility_Private };
    return VM_getHostFunction(ctx, &key, NULL, NoIntrinsic, NULL, (uint8_t)length);
}
static Structure *structureOf(JSGlobalObject *ctx, JSClassID id)
{
    const ClassTableEntry *entry = ClassTable_entry(&ctx->rt->classes, id);
    return StructureCache_structureFor(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(ctx->function_proto), entry->typeInfo, entry->info, 0, 0, NULL);
}
/// `name` is a count that goes here. The object is protected already.
static JSValue finishFunction(JSContext *ctx, JSFunction *f, JSAtom name, int length)
{
    VM *vm = ctx->rt;
    JSValue text = js_get_function_name(ctx, name);
    JS_FreeAtomRT(vm, name);
    if (text == ValueException) {
        Heap_unprotectCell(vm, &f->object.cell);
        return ValueException;
    }
    JSObject_putDirect(vm, &f->object, ScopeAtom_length, JSValue_fromInt32(length), ReadOnly | DontEnum, NULL);
    JSObject_putDirect(vm, &f->object, ScopeAtom_name, text, ReadOnly | DontEnum, NULL);
    Heap_unprotect(vm, text);
    return JSValue_fromCell(f);
}
static JSAtom atomOfName(JSContext *ctx, const char *name) { return name && *name ? JS_NewAtom(ctx, name) : ScopeAtom_empty_string; }
JSValue JS_NewCFunctionData2(JSContext *ctx, JSCFunctionData *func, const char *name, int length, int magic, int data_len, JSValueConst *data)
{
    if (data_len < 0 || (size_t)data_len > (SIZE_MAX - sizeof(JSNativeStdFunction)) / sizeof(JSValue))
        return JS_ThrowOutOfMemory(ctx);
    JSAtom atom = atomOfName(ctx, name);
    if (!atom)
        return ValueException;
    NativeExecutable *e = executableForStdFunction(ctx, runStdFunction, atom, length);
    const Structure *s = structureOf(ctx, JS_CLASS_C_FUNCTION_DATA);
    const size_t size = sizeof(JSNativeStdFunction) + (size_t)data_len * sizeof(JSValue);
    JSNativeStdFunction *f = Cell_allocate(ctx->rt, size);
    memset((void *)f, 0, size);
    f->target = func;
    f->magic = (uint16_t)magic;
    f->captureCount = (uint32_t)data_len;
    for (int i = 0; i < data_len; i++)
        f->captures[i] = data[i];
    beginFunction(ctx, &f->function, e, s);
    JSCell_finishCreation(ctx->rt, f);
    Heap_protectCell(ctx->rt, &f->function.object.cell);
    return finishFunction(ctx, &f->function, atom, length);
}
JSValue JS_NewCFunctionData(JSContext *ctx, JSCFunctionData *func, int length, int magic, int data_len, JSValueConst *data) { return JS_NewCFunctionData2(ctx, func, NULL, length, magic, data_len, data); }
/// If it throws, `opaque_finalize` has not run and never will, unless the object was born: as today.
JSValue JS_NewCClosure(JSContext *ctx, JSCClosure *func, const char *name, JSCClosureFinalizerFunc *opaque_finalize, int length, int magic, void *opaque)
{
    JSAtom atom = atomOfName(ctx, name);
    if (!atom)
        return ValueException;
    NativeExecutable *e = executableForStdFunction(ctx, runClosure, atom, length);
    const Structure *s = structureOf(ctx, JS_CLASS_C_CLOSURE);
    LocalAllocator *allocator = &NativeFunctions_of(ctx->rt)->closures.localAllocator;
    JSNativeClosure *f = LocalAllocator_allocate(ctx->rt, allocator, allocator->freeList.cellSize, AllocationFailureMode_Assert);
    *f = (JSNativeClosure){ .target = func, .opaque = opaque, .finalize = opaque_finalize, .magic = (uint16_t)magic, .length = (uint16_t)length };
    beginFunction(ctx, &f->function, e, s);
    JSCell_finishCreation(ctx->rt, f);
    Heap_protectCell(ctx->rt, &f->function.object.cell);
    return finishFunction(ctx, &f->function, atom, length);
}
