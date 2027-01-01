/// A text in a realm: birth, the first call, installing code, template objects, marking. After runtime/ScriptExecutable.cpp, FunctionExecutable.cpp and bytecode/UnlinkedFunctionExecutable.cpp
/// (two-clause BSD).
#include "jsc/bytecode/CodeBlockWanted.h"
#include "EvalExecutable.h"
#include "jsc/bytecode/InlineCacheInternals.h"
#include "jsc/heap/HeapInternals.h"
#include "heap.h"
#include "jsc/runtime/JSCell.h"
#include <stdlib.h>
#include <string.h>

struct TemplateObjectMap { uint32_t size, capacity; struct { uint64_t key; JSObject *object; } *entries; };

static FunctionExecutable *create(JSGlobalObject *ctx, JSType type, CodeType codeType)
{
    VM *vm = JSGlobalObject_vm(ctx);
    Structure *structure = VM_structureForCellType(vm, type);
    FunctionExecutable *e = VM_allocateCellFor(vm, structure);
    memset((char *)e + sizeof e->cell, 0, sizeof *e - sizeof e->cell);
    JSCell_initialize(&e->cell, structure);
    e->codeType = codeType;
    e->canUseOSRExitFuzzing = true;
    e->realm = ctx;
    InferredValue_init(&e->singleton);
    return e;
}

FunctionExecutable *FunctionExecutable_create(JSGlobalObject *ctx, UnlinkedFunctionExecutable *unlinked, FunctionExecutable *topLevelExecutable)
{
    FunctionExecutable *e = create(ctx, FunctionExecutableType, FunctionCode);
    e->unlinkedExecutable = unlinked;
    e->topLevelExecutable = topLevelExecutable;
    if (isGeneratorOrAsyncFunctionBodyParseMode(unlinked->parseMode))
        InferredValue_invalidate(JSGlobalObject_vm(ctx), &e->singleton, &(FireDetail){ .what = "Each generator or async function wrapper creates its own body" });
    Heap_writeBarrierOwner(JSGlobalObject_vm(ctx), &e->cell);
    return JSCell_finishCreation(JSGlobalObject_vm(ctx), e);
}

FunctionExecutable *ScriptExecutable_create(JSGlobalObject *ctx, CodeType codeType, UnlinkedCodeBlock *unlinkedCodeBlock)
{
    FunctionExecutable *e = create(ctx, codeType == GlobalCode ? ProgramExecutableType : codeType == EvalCode ? EvalExecutableType : ModuleProgramExecutableType, codeType);
    e->unlinkedCodeBlock = unlinkedCodeBlock;
    e->topLevelExecutable = e;
    Heap_writeBarrierOwner(JSGlobalObject_vm(ctx), &e->cell);
    return JSCell_finishCreation(JSGlobalObject_vm(ctx), e);
}

FunctionExecutableRareData *FunctionExecutable_ensureRareData(FunctionExecutable *e)
{
    if (!e->rareData && !(e->rareData = calloc(1, sizeof *e->rareData)))
        crashBecauseMemoryIsExhausted("a function");
    return e->rareData;
}

JSObject *ScriptExecutable_createTemplateObject(JSGlobalObject *ctx, FunctionExecutable *e, JSCell *descriptor, uint32_t startOffset, uint32_t endOffset)
{
    VM *vm = JSGlobalObject_vm(ctx);
    FunctionExecutableRareData *rareData = FunctionExecutable_ensureRareData(e);
    struct TemplateObjectMap **slot = &rareData->templateObjectMap;
    if (!*slot && !(*slot = calloc(1, sizeof **slot)))
        crashBecauseMemoryIsExhausted("a template object");
    struct TemplateObjectMap *map = *slot;
    uint64_t key = (uint64_t)startOffset << 32 | endOffset;
    for (uint32_t i = 0; i < map->size; i++) {
        if (map->entries[i].key == key)
            return map->entries[i].object;
    }
    JSObject *object = JSTemplateObjectDescriptor_createTemplateObject(ctx, descriptor);
    if (!object)
        return NULL;
    if (map->size == map->capacity) {
        uint32_t capacity = map->capacity ? 2 * map->capacity : 4;
        void *grown = realloc(map->entries, capacity * sizeof *map->entries);
        if (!grown)
            crashBecauseMemoryIsExhausted("a template object");
        map->entries = grown;
        map->capacity = capacity;
    }
    map->entries[map->size].key = key;
    map->entries[map->size++].object = object;
    Heap_writeBarrier(vm, &e->cell, JSValue_fromCell(object));
    return object;
}

/// ExecutableBase::entrypointFor. The four fields lie at the same places in a NativeExecutable. The address behind the question for missing arguments is kept: a virtual call reads it.
const void *Executable_entrypointFor(const JSCell *executable, CodeSpecializationKind kind, bool mustCheckArity)
{
    FunctionExecutable *e = (FunctionExecutable *)(uintptr_t)executable;
    const void **kept = kind == CodeForCall ? &e->jitCodeForCallWithArityCheck : &e->jitCodeForConstructWithArityCheck;
    const JITCode *code = kind == CodeForCall ? e->jitCodeForCall : e->jitCodeForConstruct;
    if (!mustCheckArity)
        return code->entry.addressForCall;
    if (!*kept)
        *kept = code->entry.addressForCallWithArityCheck;
    return *kept;
}

bool FunctionExecutable_usesNonSimpleParameterList(const FunctionExecutable *e) { return e->unlinkedExecutable->usesNonSimpleParameterList; }
bool FunctionExecutable_isClassConstructorFunction(const FunctionExecutable *e) { return e->unlinkedExecutable->constructorKind != ConstructorKind_None; }
/// JavaScriptCore counts the fields of the class for the room of an object. Our parser writes them as a function of their own and keeps no count, so the room is too small there and grows.
uint32_t FunctionExecutable_numberOfClassElementDefinitions(const FunctionExecutable *e) { (void)e; return 0; }

CodeBlock *FunctionExecutable_codeBlockFor(const FunctionExecutable *e, CodeSpecializationKind kind) { return __atomic_load_n(kind == CodeForCall ? &e->codeBlockForCall : &e->codeBlockForConstruct, __ATOMIC_ACQUIRE); }

static void install(VM *vm, FunctionExecutable *e, CodeBlock *code, CodeSpecializationKind kind)
{
    CodeBlock **slot = kind == CodeForCall ? &e->codeBlockForCall : &e->codeBlockForConstruct, *old = *slot;
    __atomic_store_n(slot, code, __ATOMIC_RELEASE);
    if (kind == CodeForCall) {
        e->jitCodeForCall = code ? code->jitCode : NULL;
        e->jitCodeForCallWithArityCheck = NULL;
    } else {
        e->jitCodeForConstruct = code ? code->jitCode : NULL;
        e->jitCodeForConstructWithArityCheck = NULL;
    }
    if (code)
        code->isJettisoned = false;
    if (old)
        CodeBlock_unlinkOrUpgradeIncomingCalls(vm, old, code);
    Heap_writeBarrierOwner(vm, &e->cell);
}

void ScriptExecutable_installCode(CodeBlock *code) { install(code->vm, code->ownerExecutable, code, (CodeSpecializationKind)code->specializationKind); }
void ScriptExecutable_removeCode(VM *vm, FunctionExecutable *e, CodeSpecializationKind kind) { install(vm, e, NULL, kind); }

void ScriptExecutable_clearCode(FunctionExecutable *e)
{
    e->jitCodeForCall = e->jitCodeForConstruct = NULL;
    e->jitCodeForCallWithArityCheck = e->jitCodeForConstructWithArityCheck = NULL;
    e->codeBlockForCall = e->codeBlockForConstruct = NULL;
}

/// The bytecode of the text: of a program it is there, of a function it comes at the first call out of the image. What `new` runs is made at the first `new`. NULL: an exception.
static UnlinkedCodeBlock *unlinkedCodeBlockFor(JSGlobalObject *ctx, FunctionExecutable *e, JSScope *scope, CodeSpecializationKind kind)
{
    UnlinkedFunctionExecutable *u = e->unlinkedExecutable;
    if (!u)
        return e->unlinkedCodeBlock;
    UnlinkedCodeBlock **slot = kind == CodeForConstruct ? &u->unlinkedCodeBlockForConstruct : &u->unlinkedCodeBlockForCall;
    if (!*slot && u->isInImage) {
        UnlinkedCodeBlock *made = CodeImage_unlinkedCodeBlockFor(ctx, u, kind);
        if (made) {
            *slot = made;
            Heap_writeBarrier(JSGlobalObject_vm(ctx), &u->cell, JSValue_fromCell(made));
        }
    }
    if (!*slot && !VM_fields(JSGlobalObject_vm(ctx))->exception) {
        UnlinkedCodeBlock *made = UnlinkedFunctionExecutable_generate(ctx, u, scope, kind);
        if (made) {
            *slot = made;
            Heap_writeBarrier(JSGlobalObject_vm(ctx), &u->cell, JSValue_fromCell(made));
            Heap_unprotectCell(JSGlobalObject_vm(ctx), &made->cell);
        }
    }
    return *slot;
}

CodeBlock *FunctionExecutable_prepareForExecution(JSGlobalObject *ctx, FunctionExecutable *e, JSFunction *function, JSScope *scope, CodeSpecializationKind kind)
{
    CodeBlock *code = FunctionExecutable_codeBlockFor(e, kind);
    if (code)
        return code;
    VM *vm = JSGlobalObject_vm(ctx);
    (void)function;
    Heap_incrementDeferralDepth(vm);
    UnlinkedCodeBlock *u = unlinkedCodeBlockFor(e->realm, e, scope, kind);
    code = u ? CodeBlock_create(e->realm, e, u, scope, kind) : NULL;
    if (code) {
        if (u->unlinkedBaselineCode)
            CodeBlock_setupWithUnlinkedBaselineCode(code, u->unlinkedBaselineCode);
        else
            LLInt_setEntrypoint(code);
        ScriptExecutable_installCode(code);
    }
    Heap_decrementDeferralDepth(vm);
    return code;
}

/// SuppressGCVerifierScope: the second mark of verifyGC leaves these edges out. A collection of the young does not visit old code again; what it did not reach is taken out of the caches at its end.
static void propagateTransition(StructureID oldID, StructureID newID, SlotVisitor *v)
{
    if (oldID && newID && Heap_isMarked(StructureID_decode(oldID)))
        SlotVisitor_appendCell(v, StructureID_decode(newID));
}
static void propagateTransitionsOfInterpreter(MetadataTable *table, SlotVisitor *v)
{
    uint32_t count;
    OpPutById_Metadata *byId = MetadataTable_records(table, op_put_by_id, &count);
    for (uint32_t i = 0; i < count; i++)
        propagateTransition(byId[i].oldStructureID, byId[i].newStructureID, v);
    OpPutPrivateName_Metadata *byName = MetadataTable_records(table, op_put_private_name, &count);
    for (uint32_t i = 0; i < count; i++)
        if (byName[i].oldStructureID && byName[i].newStructureID && Heap_isMarked(byName[i].property))
            propagateTransition(byName[i].oldStructureID, byName[i].newStructureID, v);
    OpSetPrivateBrand_Metadata *byBrand = MetadataTable_records(table, op_set_private_brand, &count);
    for (uint32_t i = 0; i < count; i++)
        if (byBrand[i].oldStructureID && byBrand[i].newStructureID && Heap_isMarked(byBrand[i].brand))
            propagateTransition(byBrand[i].oldStructureID, byBrand[i].newStructureID, v);
}
static void propagateTransitionsOfCache(void *v, PropertyInlineCache *cache) { PropertyInlineCache_propagateTransitions(cache, v); }

static void runConstraint(CodeBlock *code, SlotVisitor *v)
{
    JITCode *jit = code->jitCode;
    const bool isCounted = !v->verifier;
    if (isCounted && CodeBlock_jitType(code) == JITType_InterpreterThunk && code->metadata)
        propagateTransitionsOfInterpreter(code->metadata, v);
    if (isCounted && jit && jit->vtable && jit->vtable->forEachPropertyInlineCache)
        jit->vtable->forEachPropertyInlineCache(jit, code, propagateTransitionsOfCache, v);
    if (!jit || !JITCode_isOptimizingJIT((JITType)jit->jitType))
        return;
    if (jit->vtable->propagateTransitions)
        jit->vtable->propagateTransitions(jit, v);
    if (!Heap_isMarked(code) && !code->visitChildrenSkippedDueToOldAge && !jit->vtable->hasDeadWeakReference(jit))
        SlotVisitor_appendCell(v, code);
}

static void visitCodeBlockEdge(CodeBlock *code, SlotVisitor *v)
{
    if (!code)
        return;
    Lock_lock(&code->lock);
    if (CodeBlock_shouldVisitStrongly(code, v))
        SlotVisitor_appendCell(v, code);
    if (JITCode_isOptimizingJIT(CodeBlock_jitType(code)) && code->alternative)
        SlotVisitor_appendCell(v, code->alternative);
    SlotVisitor_appendCell(v, JSGlobalObject_cell(code->globalObject));
    runConstraint(code, v);
    Lock_unlock(&code->lock);
}

void FunctionExecutable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    FunctionExecutable *e = (FunctionExecutable *)cell;
    JSCell_visitChildren(cell, v);
    SlotVisitor_appendCell(v, JSGlobalObject_cell(e->realm));
    SlotVisitor_appendCell(v, e->topLevelExecutable);
    if (e->unlinkedExecutable)
        SlotVisitor_appendCell(v, e->unlinkedExecutable);
    if (e->unlinkedCodeBlock)
        SlotVisitor_appendCell(v, e->unlinkedCodeBlock);
    if (e->moduleEnvironmentSymbolTable)
        SlotVisitor_appendCell(v, e->moduleEnvironmentSymbolTable);
    if (e->rareData) {
        if (e->rareData->asString)
            SlotVisitor_appendCell(v, e->rareData->asString);
        if (e->rareData->cachedPolyProtoStructureID)
            SlotVisitor_appendCell(v, StructureID_decode(e->rareData->cachedPolyProtoStructureID));
        struct TemplateObjectMap *map = e->rareData->templateObjectMap;
        for (uint32_t i = 0; map && i < map->size; i++)
            SlotVisitor_appendCell(v, map->entries[i].object);
    }
    visitCodeBlockEdge(e->codeBlockForCall, v);
    visitCodeBlockEdge(e->codeBlockForConstruct, v);
}

void FunctionExecutable_visitOutputConstraints(JSCell *cell, SlotVisitor *v)
{
    FunctionExecutable *e = (FunctionExecutable *)cell;
    if (e->codeBlockForCall && !Heap_isMarked(e->codeBlockForCall))
        runConstraint(e->codeBlockForCall, v);
    if (e->codeBlockForConstruct && !Heap_isMarked(e->codeBlockForConstruct))
        runConstraint(e->codeBlockForConstruct, v);
}

static void jettisonCodeBlockEdgeIfDead(CodeBlock **edge)
{
    for (CodeBlock *code; (code = *edge) && !Heap_isMarked(code);) {
        CodeBlock_jettison(code, JITCode_isOptimizingJIT(CodeBlock_jitType(code)) ? JettisonDueToWeakReference : JettisonDueToOldAge, DontCountReoptimization, NULL);
        if (code == *edge) {
            *edge = NULL;
            return;
        }
    }
}

void FunctionExecutable_reconcileWeakReferencesAtGCEnd(VM *vm, FunctionExecutable *e)
{
    jettisonCodeBlockEdgeIfDead(&e->codeBlockForCall);
    jettisonCodeBlockEdgeIfDead(&e->codeBlockForConstruct);
    if (!e->codeBlockForCall)
        e->jitCodeForCall = NULL, e->jitCodeForCallWithArityCheck = NULL;
    if (!e->codeBlockForConstruct)
        e->jitCodeForConstruct = NULL, e->jitCodeForConstructWithArityCheck = NULL;
    InferredValue_reconcileWeakReferencesAtGCEnd(vm, &e->singleton);
}

void FunctionExecutable_destroy(VM *vm, JSCell *cell)
{
    FunctionExecutable *e = (FunctionExecutable *)cell;
    (void)vm;
    InferredValue_destroy(&e->singleton);
    if (e->polyProtoWatchpoint)
        SharedPolyProtoWatchpoint_deref((SharedPolyProtoWatchpoint *)e->polyProtoWatchpoint);
    if (!e->rareData)
        return;
    struct TemplateObjectMap *map = e->rareData->templateObjectMap;
    if (map)
        free(map->entries);
    free(map);
    free(e->rareData);
}

void UnlinkedFunctionExecutable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    UnlinkedFunctionExecutable *u = (UnlinkedFunctionExecutable *)cell;
    JSCell_visitChildren(cell, v);
    if (u->unlinkedCodeBlockForCall)
        SlotVisitor_appendCell(v, u->unlinkedCodeBlockForCall);
    if (u->unlinkedCodeBlockForConstruct)
        SlotVisitor_appendCell(v, u->unlinkedCodeBlockForConstruct);
}

void UnlinkedFunctionExecutable_destroy(VM *vm, JSCell *cell) { UnlinkedFunctionExecutable_releaseSource(vm, (UnlinkedFunctionExecutable *)cell); }
