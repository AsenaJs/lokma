/// Functions, their rare data and what `new` makes of them. JSFunction from our own description (JSFunction.* is LGPL and was not read), and by the answers of today's engine; the rest after
/// runtime/FunctionRareData.cpp (two-clause BSD). The profiles themselves are the profiles's, in Profiles.c.
#include "ScopeInternals.h"
#include "JSBoundFunction.h"
#include "JSString.h"

typedef struct AllocationProfileClearingWatchpoint { Watchpoint base; FunctionRareData *rareData; } AllocationProfileClearingWatchpoint;
enum { maxSuperDepth = 32, lazyNames = 3 };
static const JSAtom lazyName[lazyNames] = { ScopeAtom_length, ScopeAtom_name, ScopeAtom_prototype };

FunctionRareData *JSFunction_rareData(const JSFunction *f)
{
    uintptr_t word = __atomic_load_n(&f->executableOrRareData, __ATOMIC_ACQUIRE);
    return word & 1 ? (FunctionRareData *)(word - 1) : NULL;
}
JSCell *JSFunction_executable(const JSFunction *f)
{
    uintptr_t word = __atomic_load_n(&f->executableOrRareData, __ATOMIC_ACQUIRE);
    return word & 1 ? ((FunctionRareData *)(word - 1))->executable : (JSCell *)word;
}
static FunctionExecutable *jsExecutable(const JSFunction *f)
{
    JSCell *e = JSFunction_executable(f);
    return e && e->type == FunctionExecutableType ? (FunctionExecutable *)e : NULL;
}
void JSFunction_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSFunction *f = (JSFunction *)cell;
    JSObject_visitChildren(cell, v);
    if (f->scopeChain)
        SlotVisitor_appendCell(v, f->scopeChain);
    uintptr_t word = __atomic_load_n(&f->executableOrRareData, __ATOMIC_ACQUIRE);
    if (word)
        SlotVisitor_appendCell(v, (void *)(word & ~(uintptr_t)1));
}

FunctionStructureKind FunctionExecutable_structureKind(const FunctionExecutable *e)
{
    const UnlinkedFunctionExecutable *u = e->unlinkedExecutable;
    if (!u)
        return FunctionStructure_Sloppy;
    switch ((SourceParseMode)u->parseMode) {
    case SourceParseMode_GeneratorWrapperFunctionMode:
    case SourceParseMode_GeneratorWrapperMethodMode:
        return FunctionStructure_Generator;
    case SourceParseMode_AsyncFunctionMode:
    case SourceParseMode_AsyncMethodMode:
    case SourceParseMode_AsyncArrowFunctionMode:
        return FunctionStructure_Async;
    case SourceParseMode_AsyncGeneratorWrapperFunctionMode:
    case SourceParseMode_AsyncGeneratorWrapperMethodMode:
        return FunctionStructure_AsyncGenerator;
    case SourceParseMode_ArrowFunctionMode:
        return FunctionStructure_Arrow;
    case SourceParseMode_NormalFunctionMode:
    case SourceParseMode_GeneratorBodyMode:
    case SourceParseMode_GetterMode:
    case SourceParseMode_SetterMode:
    case SourceParseMode_MethodMode:
    case SourceParseMode_AsyncFunctionBodyMode:
    case SourceParseMode_AsyncArrowFunctionBodyMode:
    case SourceParseMode_ProgramMode:
    case SourceParseMode_ModuleAnalyzeMode:
    case SourceParseMode_ModuleEvaluateMode:
    case SourceParseMode_AsyncGeneratorBodyMode:
    case SourceParseMode_ClassFieldInitializerMode:
    case SourceParseMode_ClassStaticBlockMode:
        break;
    }
    return u->isStrict ? FunctionStructure_Strict : FunctionStructure_Sloppy;
}
JSFunction *JSFunction_createWithInvalidatedReallocationWatchpoint(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope)
{
    Structure *structure = JSGlobalObject_scopeStructures(ctx)->functions[FunctionExecutable_structureKind(executable)];
    JSFunction *f = Cell_allocate(vm, sizeof *f);
    Cell_initialize(&f->object.cell, structure);
    f->object.butterfly = NULL;
    f->scopeChain = scope;
    f->executableOrRareData = (uintptr_t)executable;
    return JSCell_finishCreation(vm, f);
}
JSFunction *JSFunction_create(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope)
{
    static const FireDetail another = { "Allocating a function", NULL, true, NULL };
    JSFunction *f = JSFunction_createWithInvalidatedReallocationWatchpoint(vm, ctx, executable, scope);
    InferredValue_notifyWrite(vm, &executable->cell, &executable->singleton, f, &another);
    ensureStillAlive(f);
    return f;
}

/// FunctionRareData.
void FunctionRareData_visitChildren(JSCell *cell, SlotVisitor *v)
{
    FunctionRareData *r = (FunctionRareData *)cell;
    const void *cells[] = { JSCell_structure(cell), r->objectAllocationProfile.structure, r->objectAllocationProfile.prototype, r->executable, r->generatorBodyFunction };
    for (size_t i = 0; i < sizeof cells / sizeof *cells; i++) {
        if (cells[i])
            SlotVisitor_appendCell(v, cells[i]);
    }
    if (r->internalFunctionAllocationProfile.structureID)
        SlotVisitor_appendCell(v, StructureID_decode(r->internalFunctionAllocationProfile.structureID));
    if (r->boundFunctionStructureID)
        SlotVisitor_appendCell(v, StructureID_decode(r->boundFunctionStructureID));
}
void FunctionRareData_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    FunctionRareData *r = (FunctionRareData *)cell;
    if (r->allocationProfileClearingWatchpoint) {
        Watchpoint_destroy(&r->allocationProfileClearingWatchpoint->base);
        free(r->allocationProfileClearingWatchpoint);
        r->allocationProfileClearingWatchpoint = NULL;
    }
    if (atomic_load_explicit(&r->allocationProfileWatchpointSet.data, memory_order_relaxed)) {
        InlineWatchpointSet_destroy(&r->allocationProfileWatchpointSet);
        InlineWatchpointSet_init(&r->allocationProfileWatchpointSet, IsInvalidated);
    }
}
FunctionRareData *FunctionRareData_create(VM *vm, JSCell *executable)
{
    ScopeSpaces *s = ScopeSpaces_of(vm);
    LocalAllocator *allocator = &s->functionRareData.localAllocator;
    FunctionRareData *r = LocalAllocator_allocate(vm, allocator, allocator->freeList.cellSize, AllocationFailureMode_Assert);
    memset(r, 0, sizeof *r);
    Cell_initialize(&r->cell, s->functionRareDataStructure);
    InlineWatchpointSet_init(&r->allocationProfileWatchpointSet, ClearWatchpoint);
    r->executable = executable;
    return JSCell_finishCreation(vm, r);
}
FunctionRareData *JSFunction_ensureRareData(VM *vm, JSFunction *f)
{
    FunctionRareData *r = JSFunction_rareData(f);
    if (r)
        return r;
    r = FunctionRareData_create(vm, JSFunction_executable(f));
    __atomic_store_n(&f->executableOrRareData, (uintptr_t)r | 1, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &f->object.cell);
    return r;
}
static void clearObjectAllocationProfile(FunctionRareData *r)
{
    r->objectAllocationProfile.allocator = NULL;
    r->objectAllocationProfile.structure = NULL;
    r->objectAllocationProfile.prototype = NULL;
}
void FunctionRareData_clear(VM *vm, FunctionRareData *r, const char *reason)
{
    FireDetail detail = { reason, r, false, NULL };
    clearObjectAllocationProfile(r);
    r->internalFunctionAllocationProfile.structureID = 0;
    InlineWatchpointSet_fireAll(vm, &r->allocationProfileWatchpointSet, &detail);
}
void FunctionRareData_clearInternalFunctionAllocationProfile(VM *vm, FunctionRareData *r, const char *reason)
{
    FireDetail detail = { reason, r, false, NULL };
    r->internalFunctionAllocationProfile.structureID = 0;
    InlineWatchpointSet_fireAll(vm, &r->allocationProfileWatchpointSet, &detail);
}
void FunctionRareData_setBoundFunctionStructure(VM *vm, FunctionRareData *r, Structure *s)
{
    __atomic_store_n(&r->boundFunctionStructureID, StructureID_encode(s), __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &r->cell);
}
void FunctionRareData_setGeneratorBodyFunction(VM *vm, FunctionRareData *r, JSFunction *body)
{
    __atomic_store_n(&r->generatorBodyFunction, body, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &r->cell);
}
Watchpoint *FunctionRareData_createAllocationProfileClearingWatchpoint(FunctionRareData *r)
{
    assert(!r->allocationProfileClearingWatchpoint);
    AllocationProfileClearingWatchpoint *w = zeroedMalloc(sizeof *w);
    Watchpoint_init(&w->base, Watchpoint_FunctionRareDataAllocationProfileClearing);
    w->rareData = r;
    r->allocationProfileClearingWatchpoint = w;
    return &w->base;
}
void AllocationProfileClearingWatchpoint_fireInternal(VM *vm, AllocationProfileClearingWatchpoint *w, const FireDetail *detail)
{
    (void)detail;
    FunctionRareData_clear(vm, w->rareData, "AllocationProfileClearingWatchpoint fired.");
}
static void initializeAllocationProfileWatchpointSet(FunctionRareData *r)
{
    if (InlineWatchpointSet_isStillValid(&r->allocationProfileWatchpointSet))
        InlineWatchpointSet_startWatching(&r->allocationProfileWatchpointSet);
}

/// The half of FunctionRareData::initializeObjectAllocationProfile that knows classes. The other half is in Profiles.c (the profiles).
static void initializeObjectAllocationProfile(VM *vm, JSGlobalObject *ctx, FunctionRareData *r, JSObject *prototype, uint32_t inlineCapacity, JSFunction *constructor)
{
    initializeAllocationProfileWatchpointSet(r);
    uint32_t fields = 0;
    JSObject *current = constructor ? &constructor->object : NULL;
    for (uint32_t depth = 0; current && depth < maxSuperDepth && current->cell.type == JSFunctionType; depth++) {
        FunctionExecutable *executable = jsExecutable((JSFunction *)current);
        if (!executable || !FunctionExecutable_isClassConstructorFunction(executable))
            break;
        fields += FunctionExecutable_numberOfClassElementDefinitions(executable);
        JSValue next = Structure_storedPrototype(JSCell_structure(&current->cell), current);
        current = next == ValueNull ? NULL : (JSObject *)JSValue_asCell(next);
    }
    FunctionRareData_initializeObjectAllocationProfile(vm, ctx, r, prototype, fields > inlineCapacity ? fields : inlineCapacity, constructor);
}
Structure *FunctionRareData_internalFunctionAllocationStructure(VM *vm, JSGlobalObject *baseRealm, FunctionRareData *r, JSObject *prototype, Structure *base)
{
    initializeAllocationProfileWatchpointSet(r);
    return FunctionRareData_createInternalFunctionAllocationStructureFromBase(vm, baseRealm, r, prototype, base);
}

/// The three properties that are made late.
static bool hasPrototypeProperty(const FunctionExecutable *e)
{
    FunctionStructureKind kind = FunctionExecutable_structureKind(e);
    return kind == FunctionStructure_Generator || kind == FunctionStructure_AsyncGenerator || e->unlinkedExecutable->constructAbility == ConstructAbility_CanConstruct;
}
extern const ClassInfo JSFunctionWithFields_info;
static bool hasLazyNames(const JSFunction *f) { return jsExecutable(f) || JSBoundFunction_is(&f->object.cell) || JSCell_structure(&f->object.cell)->classInfo == &JSFunctionWithFields_info; }
static JSValue valueOfLazyName(JSGlobalObject *ctx, JSFunction *f, JSAtom name)
{
    if (!JSBoundFunction_is(&f->object.cell))
        return name == ScopeAtom_length ? JSValue_fromInt32((int32_t)JSFunction_originalLength(f)) : JSFunction_originalName(ctx, f);
    if (name == ScopeAtom_length) {
        double length = JSBoundFunction_length((JSBoundFunction *)f);
        return length <= INT32_MAX && length == (int32_t)length ? JSValue_fromInt32((int32_t)length) : JSValue_fromDouble(length);
    }
    JSString *text = JSBoundFunction_name(ctx, (JSBoundFunction *)f);
    text = text ? JSBoundFunction_withPrefix(ctx, text) : NULL;
    return text ? JSValue_fromCell(text) : ValueException;
}
bool JSFunction_reifyLazyProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name)
{
    FunctionExecutable *e = jsExecutable(f);
    if (!hasLazyNames(f) || (name != ScopeAtom_length && name != ScopeAtom_name && name != ScopeAtom_prototype))
        return true;
    VM *vm = VM_ofCell(f);
    if (name == ScopeAtom_prototype) {
        if (!e || !hasPrototypeProperty(e) || Structure_get(vm, JSCell_structure(&f->object.cell), name, NULL) != invalidOffset)
            return true;
        FunctionStructureKind kind = FunctionExecutable_structureKind(e);
        JSGlobalObject *realm = JSCell_structure(&f->object.cell)->realm;
        bool isGenerator = kind == FunctionStructure_Generator || kind == FunctionStructure_AsyncGenerator;
        JSObject *parent = !isGenerator ? JSGlobalObject_objectPrototype(realm) : kind == FunctionStructure_Generator ? JSGlobalObject_generatorPrototype(realm) : JSGlobalObject_asyncGeneratorPrototype(realm);
        JSObject *prototype = constructEmptyObject(realm, parent);
        if (!prototype)
            return false;
        if (!isGenerator)
            JSObject_putDirect(vm, prototype, ScopeAtom_constructor, JSValue_fromCell(f), DontEnum, NULL);
        JSObject_putDirect(vm, &f->object, name, JSValue_fromCell(prototype), DontEnum | DontDelete, NULL);
        ensureStillAlive(prototype);
        return true;
    }
    uint8_t bit = name == ScopeAtom_length ? FunctionRareData_hasReifiedLength : FunctionRareData_hasReifiedName;
    FunctionRareData *r = JSFunction_rareData(f);
    if (r && r->reifiedBits & bit)
        return true;
    if (Structure_get(vm, JSCell_structure(&f->object.cell), name, NULL) == invalidOffset) {
        JSValue value = valueOfLazyName(ctx, f, name);
        if (value == ValueException)
            return false;
        JSObject_putDirect(vm, &f->object, name, value, ReadOnly | DontEnum, NULL);
    }
    JSFunction_ensureRareData(vm, f)->reifiedBits |= bit;
    return true;
}
static void noteChange(VM *vm, JSFunction *f, JSAtom name, uint8_t more)
{
    if (!hasLazyNames(f))
        return;
    if (name == ScopeAtom_prototype) {
        FunctionRareData *r = JSFunction_rareData(f);
        if (r)
            FunctionRareData_clear(vm, r, "Store to prototype property of a function");
    } else if (name == ScopeAtom_length || name == ScopeAtom_name)
        JSFunction_ensureRareData(vm, f)->reifiedBits |= more | (name == ScopeAtom_length ? FunctionRareData_hasModifiedLength : FunctionRareData_hasModifiedName);
}
int JSFunction_getOwnPropertySlot(JSGlobalObject *ctx, JSFunction *f, JSAtom name) { return JSFunction_reifyLazyProperty(ctx, f, name) ? 0 : -1; }
int JSFunction_put(JSGlobalObject *ctx, JSFunction *f, JSAtom name) { return JSFunction_defineOwnProperty(ctx, f, name); }
int JSFunction_defineOwnProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name)
{
    if (!JSFunction_reifyLazyProperty(ctx, f, name))
        return -1;
    noteChange(VM_ofCell(f), f, name, 0);
    return 0;
}
int JSFunction_deleteProperty(JSGlobalObject *ctx, JSFunction *f, JSAtom name)
{
    if (!JSFunction_reifyLazyProperty(ctx, f, name))
        return -1;
    if (name != ScopeAtom_prototype)
        noteChange(VM_ofCell(f), f, name, name == ScopeAtom_length ? FunctionRareData_hasDeletedLength : FunctionRareData_hasDeletedName);
    return 0;
}
typedef struct OwnNames { OwnNameFunctor *functor; void *opaque; bool isInFront[lazyNames]; } OwnNames;
static bool standsInFront(const OwnNames *n, JSAtom name)
{
    for (int i = 0; i < lazyNames; i++) {
        if (name == lazyName[i])
            return n->isInFront[i];
    }
    return false;
}
static bool nameOfFunction(void *opaque, const PropertyTableEntry *entry)
{
    const OwnNames *n = opaque;
    if (!standsInFront(n, entry->key))
        n->functor(n->opaque, entry->key, entry->attributes);
    return true;
}
bool JSFunction_forEachOwnName(JSGlobalObject *ctx, JSFunction *f, OwnNameFunctor *functor, void *opaque_)
{
    for (int i = 0; i < lazyNames; i++) {
        if (!JSFunction_reifyLazyProperty(ctx, f, lazyName[i]))
            return false;
    }
    VM *vm = VM_ofCell(f);
    FunctionRareData *r = JSFunction_rareData(f);
    uint8_t bits = r ? r->reifiedBits : 0;
    bool isLazy = hasLazyNames(f);
    OwnNames names = { functor, opaque_, { isLazy && !(bits & FunctionRareData_hasDeletedLength), isLazy && !(bits & FunctionRareData_hasDeletedName), isLazy } };
    Structure *s = JSCell_structure(&f->object.cell);
    for (int i = 0; i < lazyNames; i++) {
        uint32_t attributes;
        if (names.isInFront[i] && Structure_get(vm, s, lazyName[i], &attributes) != invalidOffset)
            functor(opaque_, lazyName[i], attributes);
    }
    Structure_forEachProperty(vm, s, nameOfFunction, &names);
    return true;
}
bool JSFunction_hasLazyPrototype(const JSFunction *f)
{
    const FunctionExecutable *e = jsExecutable(f);
    return e && hasPrototypeProperty(e);
}
bool JSFunction_canAssumeNameAndLengthAreOriginal(const JSFunction *f)
{
    const FunctionRareData *r = JSFunction_rareData(f);
    return jsExecutable(f) && !(r && r->reifiedBits & (FunctionRareData_hasModifiedLength | FunctionRareData_hasModifiedName));
}
JSFunction *JSFunction_createGeneratorBody(VM *vm, JSGlobalObject *ctx, FunctionExecutable *executable, JSScope *scope, JSFunction *generator)
{
    FunctionRareData *r = JSFunction_ensureRareData(vm, generator);
    JSFunction *body = r->generatorBodyFunction;
    if (body && body->scopeChain == scope && JSFunction_executable(body) == &executable->cell)
        return body;
    body = JSFunction_create(vm, ctx, executable, scope);
    FunctionRareData_setGeneratorBodyFunction(vm, r, body);
    return body;
}
bool JSFunction_canUseAllocationProfiles(JSFunction *f)
{
    FunctionExecutable *e = jsExecutable(f);
    if (!e || e->unlinkedExecutable->constructAbility != ConstructAbility_CanConstruct)
        return false;
    uint32_t attributes = 0;
    Structure_get(VM_ofCell(f), JSCell_structure(&f->object.cell), ScopeAtom_prototype, &attributes);
    return !(attributes & (Accessor | CustomAccessor));
}
FunctionRareData *JSFunction_ensureRareDataAndObjectAllocationProfile(JSGlobalObject *ctx, JSFunction *f, uint32_t inlineCapacity)
{
    assert(JSFunction_canUseAllocationProfiles(f));
    VM *vm = VM_ofCell(f);
    FunctionRareData *r = JSFunction_ensureRareData(vm, f);
    if (r->objectAllocationProfile.structure)
        return r;
    if (!JSFunction_reifyLazyProperty(ctx, f, ScopeAtom_prototype))
        return NULL;
    JSGlobalObject *realm = JSCell_structure(&f->object.cell)->realm;
    JSValue value = JSObject_getDirect(vm, &f->object, ScopeAtom_prototype, NULL);
    bool isObject = JSValue_isCell(value) && value != ValueEmpty && JSValue_asCell(value)->type >= FirstObjectType;
    initializeObjectAllocationProfile(vm, realm, r, isObject ? (JSObject *)JSValue_asCell(value) : JSGlobalObject_objectPrototype(realm), inlineCapacity, f);
    return r;
}

/// The realm's side.
static Structure *clonedArgumentsStructure(VM *vm, JSGlobalObject *ctx, JSValue prototype, uint8_t indexingType)
{
    Structure *s = Structure_create(vm, ctx, prototype, ClonedArguments_typeInfo, &ClonedArguments_info, indexingType, 0);
    PropertyOffset offset = Structure_addPropertyWithoutTransition(vm, s, ScopeAtom_length, DontEnum, NULL, NULL);
    assert(offset == clonedArgumentsLengthPropertyOffset);
    (void)offset;
    return s;
}
static void setRealmStructure(VM *vm, JSGlobalObject *ctx, Structure **field, Structure *s)
{
    *field = s;
    Heap_writeBarrierOwner(vm, JSGlobalObject_cell(ctx));
}
void RealmScopeStructures_initialize(VM *vm, JSGlobalObject *ctx, JSObject *const functionPrototypes[numberOfFunctionStructures], JSObject *objectPrototype)
{
    RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    ScopeSpaces_of(vm);
    for (int i = 0; i < numberOfFunctionStructures; i++)
        setRealmStructure(vm, ctx, &r->functions[i], Structure_create(vm, ctx, JSValue_fromCell(functionPrototypes[i]), JSFunction_typeInfo, &JSFunction_info, 0, 0));
#define LOKMA_ONE(field, name, prototype) setRealmStructure(vm, ctx, &r->field, Structure_create(vm, ctx, prototype, name##_typeInfo, &name##_info, 0, 0));
    LOKMA_ONE(activation, JSLexicalEnvironment, ValueNull) LOKMA_ONE(moduleEnvironment, JSModuleEnvironment, ValueNull)
    LOKMA_ONE(withScope, JSWithScope, ValueNull) LOKMA_ONE(strictEvalActivation, StrictEvalActivation, ValueNull)
    LOKMA_ONE(directArguments, DirectArguments, JSValue_fromCell(objectPrototype)) LOKMA_ONE(scopedArguments, ScopedArguments, JSValue_fromCell(objectPrototype))
#undef LOKMA_ONE
    setRealmStructure(vm, ctx, &r->boundFunction, Structure_create(vm, ctx, JSValue_fromCell(functionPrototypes[FunctionStructure_Sloppy]), JSBoundFunction_typeInfo, &JSBoundFunction_info, 0, 0));
    setRealmStructure(vm, ctx, &r->clonedArguments, clonedArgumentsStructure(vm, ctx, JSValue_fromCell(objectPrototype), ContiguousShape));
}
void RealmScopeStructures_initializeGenerators(VM *vm, JSGlobalObject *ctx, JSObject *generatorPrototype, JSObject *asyncGeneratorPrototype)
{
    RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    setRealmStructure(vm, ctx, &r->generator, Structure_create(vm, ctx, JSValue_fromCell(generatorPrototype), JSGenerator_typeInfo, &JSGenerator_info, 0, 0));
    setRealmStructure(vm, ctx, &r->asyncFunctionGenerator, Structure_create(vm, ctx, JSValue_fromCell(generatorPrototype), JSAsyncFunctionGenerator_typeInfo, &JSAsyncFunctionGenerator_info, 0, 0));
    setRealmStructure(vm, ctx, &r->asyncGenerator, Structure_create(vm, ctx, JSValue_fromCell(asyncGeneratorPrototype), JSAsyncGenerator_typeInfo, &JSAsyncGenerator_info, 0, 0));
}
void RealmScopeStructures_haveABadTime(VM *vm, JSGlobalObject *ctx)
{
    RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    setRealmStructure(vm, ctx, &r->clonedArguments, clonedArgumentsStructure(vm, ctx, r->clonedArguments->prototype, SlowPutArrayStorageShape));
}
void RealmScopeStructures_visit(JSGlobalObject *ctx, SlotVisitor *v)
{
    RealmScopeStructures *r = JSGlobalObject_scopeStructures(ctx);
    const void *cells[] = { r->activation, r->moduleEnvironment, r->withScope, r->strictEvalActivation, r->directArguments, r->scopedArguments, r->clonedArguments, r->arrayProtoValuesFunction,
        r->throwTypeErrorArgumentsCalleeGetterSetter, r->boundFunction, r->generator, r->asyncGenerator, r->asyncFunctionGenerator };
    for (size_t i = 0; i < sizeof cells / sizeof *cells + numberOfFunctionStructures; i++) {
        const void *cell = i < numberOfFunctionStructures ? r->functions[i] : cells[i - numberOfFunctionStructures];
        if (cell)
            SlotVisitor_appendCell(v, cell);
    }
}

/// The two of quickjs.h, which know every kind of function.
bool JS_IsFunction(JSContext *ctx, JSValue value), JS_IsConstructor(JSContext *ctx, JSValue value);
bool JSValue_isCallable(JSValue v)
{
    return v != ValueEmpty && JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType && JS_IsFunction(NULL, v);
}
bool JSValue_isConstructor(JSValue v)
{
    return v != ValueEmpty && JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType && JS_IsConstructor(NULL, v);
}
