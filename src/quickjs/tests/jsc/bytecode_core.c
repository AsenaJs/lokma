/// Unit tests for BytecodeIntrinsicRegistry, SymbolTable, UnlinkedCodeBlock, CodeBlock, ExecutionCounter, CodeBlockTierUp, CodeBlockSetup and CodeBlockJettison.
#include "assembler.h"
#include "baseline.h"
#include "bytecode.h"
#include "call_link.h"
#include "code_block.h"
#include "executable.h"
#include "heap.h"
#include "inline_cache.h"
#include "layout.h"
#include "options.h"
#include "osr.h"
#include "plan.h"
#include "profile.h"
#include "watch.h"
#include "jsc/bytecode/BytecodeIntrinsicRegistry.h"
#include "jsc/bytecode/CodeBlockWanted.h"
#include "jsc/bytecode/CodeLife.h"
#include "jsc/runtime/JSCell.h"
#include "jsc/runtime/JSPromise.h"
#include "jsc/runtime/ScopeStructures.h"
#include "jsc/runtime/StringImpl.h"
#include "jsc/runtime/SymbolTable.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uintptr_t startOfStructureHeap, structureIDBase;
size_t sizeOfStructureHeap;

struct JSRuntime { Heap heap; HeapBarrierState barrier; CodeLife *codeLife; };
struct JSContext { JSCell cell; VM *vm; JSSymbolTableObject globalLexicalEnv; uint32_t lexicalEpoch; JSObject objectProto; };

static _Alignas(4096) Structure testStructures[16];
static Structure *symTableStructure = &testStructures[0];
static Structure *unlinkedFnStructure = &testStructures[1];
static Structure *unlinkedProgStructure = &testStructures[2];
static Structure *unlinkedEvalStructure = &testStructures[3];
static Structure *unlinkedModStructure = &testStructures[4];
static Structure *codeBlockStructure = &testStructures[5];
static Structure *fnExecStructure = &testStructures[6];
static Structure *templateDescStructure = &testStructures[7];
static Structure *templateObjStructure = &testStructures[8];
static Structure *objAllocStructure = &testStructures[9];
static Structure *scopeStruct = &testStructures[10];
static Structure *globalObjStructure = &testStructures[11];

static VM testVM;
static JSGlobalObject testGlobal;
static CodeLife testCodeLife;

enum { maxTrackedAtoms = 256, maxTrackedAllocs = 512, maxVisitedCells = 256 };
static int atomRefs[maxTrackedAtoms];
static void *trackedAllocs[maxTrackedAllocs];
static size_t trackedAllocCount;
static const void *visitedCells[maxVisitedCells];
static size_t visitedCellCount;
static size_t reportedExtraAlloc, reportedExtraVisited;
static int protectDepth, deferralDepth, writeBarrierCount;
static const JSCell *writeBarrierCells[maxVisitedCells];
static size_t writeBarrierCellCount;
static bool failScopedArgsCreate;
static bool failTemplateCreate;
static uint32_t templateCreateCalls;
static uint32_t lastTemplateStartOffset, lastTemplateEndOffset;
static FunctionExecutable *lastTemplateExecutable;
static bool sawOwnerBarrierBeforeTemplate;
static JSObject templateResultObject;
static JSCell templateDescriptorCell;
static uint32_t templateDescriptorStartOffset = 1010;
static uint32_t templateDescriptorEndOffset = 4242;
static int codeBlockSetAdded, codeBlockSetRemoved, codeBlockSetVisited;
static int unlinkedSourceRetained, unlinkedSourceReleased;
static int callLinkInitCount, callLinkUnlinkCount, callLinkDestroyCount;
static int jitDataCreated, jitDataDestroyed, dfgDataDestroyed;
static int icInitCount, icVisitedCount, icDerefCount;
static int jitCodeDestroyed;
static int watchpointsCleared, jitCodeInvalidated, exitTalliedCount;
static CodeBlock *installedCode;
static bool removedCode;
static int objectAllocProfileInitCount;
static int llintWatchpointMapDestroyed, directEvalVisited, directEvalDestroyed;

static SymbolTable *cachedOrigSymTable, *cachedCloneSymTable;
static JSObject fakeModuleEnvStorage;
static JSLexicalEnvironment fakeModuleLexEnv;
static InlineWatchpointSet globalVarWatchpoint;
static InlineWatchpointSet closureVarWatchpoint;
static JSAtom shadowedGlobalAtom = 10;
static JSAtom unshadowedGlobalAtom = 11;

static void *trackAlloc(size_t size)
{
    void *p = calloc(1, size);
    assert(p && trackedAllocCount < maxTrackedAllocs);
    trackedAllocs[trackedAllocCount++] = p;
    return p;
}

static void freeTrackedAllocs(void)
{
    for (size_t i = 0; i < trackedAllocCount; i++)
        free(trackedAllocs[i]);
    trackedAllocCount = 0;
}

static void initStructure(Structure *s, JSType type)
{
    memset(s, 0, sizeof *s);
    s->typeInfoBlob = (uint32_t)type;
}

static void resetCounters(void)
{
    visitedCellCount = 0;
    reportedExtraAlloc = 0;
    reportedExtraVisited = 0;
    writeBarrierCount = 0;
    writeBarrierCellCount = 0;
    templateCreateCalls = 0;
    lastTemplateStartOffset = 0;
    lastTemplateEndOffset = 0;
    lastTemplateExecutable = NULL;
    sawOwnerBarrierBeforeTemplate = false;
    failScopedArgsCreate = false;
    failTemplateCreate = false;
    codeBlockSetAdded = 0;
    codeBlockSetRemoved = 0;
    codeBlockSetVisited = 0;
    unlinkedSourceRetained = 0;
    unlinkedSourceReleased = 0;
    callLinkInitCount = 0;
    callLinkUnlinkCount = 0;
    callLinkDestroyCount = 0;
    jitDataCreated = 0;
    jitDataDestroyed = 0;
    dfgDataDestroyed = 0;
    icInitCount = 0;
    icVisitedCount = 0;
    icDerefCount = 0;
    jitCodeDestroyed = 0;
    watchpointsCleared = 0;
    jitCodeInvalidated = 0;
    exitTalliedCount = 0;
    installedCode = NULL;
    removedCode = false;
    objectAllocProfileInitCount = 0;
    llintWatchpointMapDestroyed = 0;
    directEvalVisited = 0;
    directEvalDestroyed = 0;
    cachedOrigSymTable = NULL;
    cachedCloneSymTable = NULL;
}

static void initWorld(void)
{
    structureIDBase = (uintptr_t)testStructures & ~(uintptr_t)UINT32_MAX;
    startOfStructureHeap = (uintptr_t)testStructures;
    sizeOfStructureHeap = sizeof testStructures;
    initStructure(symTableStructure, CellType);
    initStructure(unlinkedFnStructure, UnlinkedFunctionCodeBlockType);
    initStructure(unlinkedProgStructure, UnlinkedProgramCodeBlockType);
    initStructure(unlinkedEvalStructure, UnlinkedEvalCodeBlockType);
    initStructure(unlinkedModStructure, UnlinkedModuleProgramCodeBlockType);
    initStructure(codeBlockStructure, CodeBlockType);
    initStructure(fnExecStructure, FunctionExecutableType);
    initStructure(templateDescStructure, CellType);
    initStructure(templateObjStructure, FinalObjectType);
    initStructure(objAllocStructure, FinalObjectType);
    initStructure(scopeStruct, LexicalEnvironmentType);
    initStructure(globalObjStructure, GlobalObjectType);
    memset(&testVM, 0, sizeof testVM);
    memset(&testGlobal, 0, sizeof testGlobal);
    memset(&testCodeLife, 0, sizeof testCodeLife);
    testVM.codeLife = &testCodeLife;
    testGlobal.vm = &testVM;
    testGlobal.lexicalEpoch = 7;
    JSCell_initialize(&testGlobal.cell, globalObjStructure);
    JSCell_initialize(&templateDescriptorCell, templateDescStructure);
    JSCell_initialize(&templateResultObject.cell, templateObjStructure);
    JSCell_initialize(&fakeModuleLexEnv.scope.object.cell, scopeStruct);
    JSCell_initialize(&fakeModuleEnvStorage.cell, scopeStruct);
    InlineWatchpointSet_init(&globalVarWatchpoint, ClearWatchpoint);
    InlineWatchpointSet_init(&closureVarWatchpoint, ClearWatchpoint);
    memset(atomRefs, 0, sizeof atomRefs);
    protectDepth = 0;
    deferralDepth = 0;
    resetCounters();
}

_Noreturn void Heap_crash(const char *file, int line, const char *check)
{
    fprintf(stderr, "assert failed %s:%d: %s\n", file, line, check);
    abort();
}

void SentinelLinkedList_push(SentinelNode *list, SentinelNode *node)
{
    node->prev = list;
    node->next = list->next;
    list->next->prev = node;
    list->next = node;
}

void SentinelNode_remove(SentinelNode *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->prev = node->next = NULL;
}

void SentinelLinkedList_takeFrom(SentinelNode *list, SentinelNode *other)
{
    if (SentinelLinkedList_isEmpty(other))
        return;
    list->next = other->next;
    list->prev = other->prev;
    list->next->prev = list;
    list->prev->next = list;
    SentinelNode_init(other);
}

WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *set)
{
    uintptr_t word = atomic_load_explicit(&set->data, memory_order_acquire);
    assert(word & 1);
    return (WatchpointState)(word >> 1);
}
void InlineWatchpointSet_destroy(InlineWatchpointSet *set) { (void)set; }
void InlineWatchpointSet_invalidate(VM *vm, InlineWatchpointSet *set, const FireDetail *detail)
{
    (void)vm; (void)detail;
    atomic_store_explicit(&set->data, InlineWatchpointSet_encodeState(IsInvalidated), memory_order_release);
}
void InferredValue_destroy(InferredValue *v) { (void)v; }

bool exitKindMayJettison(ExitKind kind) { return kind != ExitKind_Unset; }
uint32_t numberOfGeneratorFrameSlots(const UnlinkedCodeBlock *u) { (void)u; return 0; }
ValueProfileAndVirtualRegisterBuffer *ValueProfileAndVirtualRegisterBuffer_create(uint32_t size)
{
    ValueProfileAndVirtualRegisterBuffer *b = calloc(1, sizeof *b + (size_t)size * sizeof b->data[0]);
    assert(b);
    b->size = size;
    return b;
}
void ValueProfileAndVirtualRegisterBuffer_destroy(ValueProfileAndVirtualRegisterBuffer *b) { free(b); }
void GetByIdModeMetadata_initialize(GetByIdModeMetadata *m) { memset(m, 0, sizeof *m); }
void CodeBlock_destroyLazyValueProfiles(CodeBlock *code) { (void)code; }
void CodeBlock_updateValueProfilePredictionsAndCountLiveness(CodeBlock *code, uint32_t *live, uint32_t *samples) { (void)code; *live = 0; *samples = 0; }
void CodeBlock_updateLazyValueProfilePredictions(CodeBlock *code) { (void)code; }
void CodeBlock_updateAllArrayProfilePredictions(CodeBlock *code) { (void)code; }

Heap *VM_heap(VM *vm) { return &vm->heap; }
HeapBarrierState *Heap_barrierState(VM *vm) { return &vm->barrier; }
VM *HeapCell_vm(const void *cell) { (void)cell; return &testVM; }
VM *JSGlobalObject_vm(const JSGlobalObject *ctx) { return ctx->vm; }
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return &ctx->cell; }
JSSymbolTableObject *JSGlobalObject_globalLexicalEnvironment(JSGlobalObject *ctx) { return &ctx->globalLexicalEnv; }
uint32_t JSGlobalObject_globalLexicalBindingEpoch(JSGlobalObject *ctx) { return ctx->lexicalEpoch; }
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx) { return &ctx->objectProto; }
JSValue JSGlobalObject_linkTimeConstant(JSGlobalObject *ctx, int32_t which) { (void)ctx; return JSValue_fromInt32(10000 + which); }
SymbolTable *JSGlobalObject_symbolTableCacheGet(JSGlobalObject *ctx, SymbolTable *original) { (void)ctx; return original == cachedOrigSymTable ? cachedCloneSymTable : NULL; }
void JSGlobalObject_symbolTableCacheSet(JSGlobalObject *ctx, SymbolTable *original, SymbolTable *clone) { (void)ctx; cachedOrigSymTable = original; cachedCloneSymTable = clone; }
CodeLife **VM_codeLife(VM *vm) { return &vm->codeLife; }
Structure *VM_symbolTableStructure(VM *vm) { (void)vm; return symTableStructure; }
SymbolTable *VM_allocateSymbolTable(VM *vm) { (void)vm; return trackAlloc(sizeof(SymbolTable)); }

Structure *VM_structureForCellType(VM *vm, JSType type)
{
    (void)vm;
    switch (type) {
    case UnlinkedFunctionCodeBlockType: return unlinkedFnStructure;
    case UnlinkedProgramCodeBlockType: return unlinkedProgStructure;
    case UnlinkedEvalCodeBlockType: return unlinkedEvalStructure;
    case UnlinkedModuleProgramCodeBlockType: return unlinkedModStructure;
    case CodeBlockType: return codeBlockStructure;
    case FunctionExecutableType: return fnExecStructure;
    default: abort();
    }
}

static CodeBlock *lastAllocatedCodeBlock;

void *VM_allocateCellFor(VM *vm, const Structure *structure)
{
    (void)vm;
    if (structure == codeBlockStructure) {
        lastAllocatedCodeBlock = trackAlloc(sizeof(CodeBlock));
        return lastAllocatedCodeBlock;
    }
    if (structure == fnExecStructure)
        return trackAlloc(sizeof(FunctionExecutable));
    return trackAlloc(sizeof(UnlinkedCodeBlock));
}

JSAtom JS_DupAtomRT(VM *vm, JSAtom name)
{
    (void)vm;
    assert(name < maxTrackedAtoms);
    atomRefs[name]++;
    return name;
}

void JS_FreeAtomRT(VM *vm, JSAtom name)
{
    (void)vm;
    assert(name < maxTrackedAtoms && atomRefs[name] > 0);
    atomRefs[name]--;
}

void Heap_protectCell(VM *vm, JSCell *cell) { (void)vm; (void)cell; protectDepth++; }
void Heap_unprotectCell(VM *vm, JSCell *cell) { (void)vm; (void)cell; assert(protectDepth > 0); protectDepth--; }
void Heap_incrementDeferralDepth(VM *vm) { (void)vm; deferralDepth++; }
void Heap_decrementDeferralDepth(VM *vm) { (void)vm; assert(deferralDepth > 0); deferralDepth--; }
void Heap_writeBarrierSlowPath(VM *vm, const JSCell *from)
{
    (void)vm;
    writeBarrierCount++;
    if (writeBarrierCellCount < maxVisitedCells)
        writeBarrierCells[writeBarrierCellCount++] = from;
}
static bool sawWriteBarrierFor(const void *cell)
{
    for (size_t i = 0; i < writeBarrierCellCount; i++) {
        if (writeBarrierCells[i] == cell)
            return true;
    }
    return false;
}
void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *cell, size_t bytes) { (void)vm; (void)cell; reportedExtraAlloc += bytes; }
bool Heap_isMarked(const void *cell) { return ((const JSCell *)cell)->cellState != 0; }

void JSCell_visitChildren(JSCell *cell, SlotVisitor *v) { SlotVisitor_appendCell(v, JSCell_structure(cell)); }

void SlotVisitor_appendCell(SlotVisitor *v, const void *cell)
{
    (void)v;
    if (cell && visitedCellCount < maxVisitedCells)
        visitedCells[visitedCellCount++] = cell;
}

void SlotVisitor_append(SlotVisitor *v, JSValue value)
{
    if (JSValue_isCell(value) && value != ValueEmpty)
        SlotVisitor_appendCell(v, JSValue_asCell(value));
}

void SlotVisitor_reportExtraMemoryVisited(SlotVisitor *v, size_t bytes) { (void)v; reportedExtraVisited += bytes; }

static bool wasVisited(const void *cell)
{
    for (size_t i = 0; i < visitedCellCount; i++) {
        if (visitedCells[i] == cell)
            return true;
    }
    return false;
}

ScopedArgumentsTable *ScopedArgumentsTable_tryCreate(VM *vm, uint32_t length)
{
    (void)vm;
    if (failScopedArgsCreate)
        return NULL;
    ScopedArgumentsTable *t = trackAlloc(sizeof *t);
    JSCell_initialize(&t->cell, scopeStruct);
    t->length = length;
    t->arguments = length ? trackAlloc(length * sizeof *t->arguments) : NULL;
    for (uint32_t i = 0; i < length; i++)
        t->arguments[i] = invalidScopeOffset;
    return t;
}

ScopedArgumentsTable *ScopedArgumentsTable_trySetLength(VM *vm, ScopedArgumentsTable *t, uint32_t length)
{
    ScopedArgumentsTable *next = ScopedArgumentsTable_tryCreate(vm, length);
    if (!next)
        return NULL;
    uint32_t copy = t->length < length ? t->length : length;
    for (uint32_t i = 0; i < copy; i++)
        next->arguments[i] = t->arguments[i];
    return next;
}

ScopedArgumentsTable *ScopedArgumentsTable_trySet(VM *vm, ScopedArgumentsTable *t, uint32_t index, ScopeOffset offset)
{
    (void)vm;
    if (!t || index >= t->length)
        return NULL;
    t->arguments[index] = offset;
    return t;
}

InlineWatchpointSet *SymbolTableEntry_prepareToWatch(SymbolTableEntry *e)
{
    if (!e->watchpointSet) {
        e->watchpointSet = malloc(sizeof *e->watchpointSet);
        assert(e->watchpointSet);
        InlineWatchpointSet_init(e->watchpointSet, ClearWatchpoint);
    }
    return e->watchpointSet;
}

InlineWatchpointSet *SymbolTable_prepareToWatchScopedArgument(SymbolTable *t, SymbolTableEntry *e, uint32_t argument)
{
    (void)t;
    (void)argument;
    return SymbolTableEntry_prepareToWatch(e);
}

void SymbolTable_destroyWatchpointSets(SymbolTable *t)
{
    for (uint32_t i = 0; i < t->size; i++) {
        if (t->entries[i].watchpointSet) {
            InlineWatchpointSet_destroy(t->entries[i].watchpointSet);
            free(t->entries[i].watchpointSet);
            t->entries[i].watchpointSet = NULL;
        }
    }
    InferredValue_destroy(&t->singleton);
}

SymbolTable *SymbolTable_cloneScopePart(VM *vm, SymbolTable *t, bool propagate)
{
    SymbolTable *clone = SymbolTable_create(vm, t->scopeType, t->usesSloppyEval);
    assert(clone);
    for (uint32_t i = 0; i < t->size; i++) {
        if (t->entries[i].varKind == VarKind_Scope)
            assert(SymbolTable_set(clone, t->entries[i].uid, t->entries[i].varKind, t->entries[i].offset, t->entries[i].attributes));
    }
    if (propagate)
        clone->clonedFrom = t;
    SymbolTable_release(vm, clone);
    return clone;
}

int StringView_compare(StringView a, StringView b)
{
    uint32_t n = a.length < b.length ? a.length : b.length;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t ca = a.is8Bit ? ((const uint8_t *)a.data)[i] : ((const uint16_t *)a.data)[i];
        uint16_t cb = b.is8Bit ? ((const uint8_t *)b.data)[i] : ((const uint16_t *)b.data)[i];
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    return a.length < b.length ? -1 : a.length > b.length ? 1 : 0;
}

void StringImpl_destroy(VM *vm, StringImpl *s) { (void)vm; s->refCount = 0; }
void UnlinkedCodeBlock_retainSource(VM *vm, UnlinkedCodeBlock *u)
{
    if (u->sourceURL)
        JS_DupAtomRT(vm, u->sourceURL);
    if (u->sourceText)
        (*(int *)u->sourceText)++;
    unlinkedSourceRetained++;
}
void UnlinkedCodeBlock_releaseSource(VM *vm, UnlinkedCodeBlock *u)
{
    if (u->sourceURL)
        JS_FreeAtomRT(vm, u->sourceURL);
    if (u->sourceText) {
        int *refs = (int *)u->sourceText;
        assert(*refs > 0);
        (*refs)--;
    }
    u->sourceURL = 0;
    u->sourceText = NULL;
    unlinkedSourceReleased++;
}

void CodeBlockSet_add(CodeLife *life, CodeBlock *code) { (void)life; (void)code; codeBlockSetAdded++; }
void CodeBlockSet_remove(CodeLife *life, CodeBlock *code) { (void)life; (void)code; codeBlockSetRemoved++; }
void CodeBlockSet_didVisit(VM *vm, CodeBlock *code) { (void)vm; (void)code; codeBlockSetVisited++; }
size_t CodeBlock_predictedMachineCodeSize(CodeBlock *code) { return (size_t)code->bytecodeCost * 16; }

bool JSCell_isTemplateObjectDescriptor(const JSCell *cell) { return cell == &templateDescriptorCell; }
uint32_t JSTemplateObjectDescriptor_startOffset(const JSCell *descriptor) { assert(descriptor == &templateDescriptorCell); return templateDescriptorStartOffset; }
uint32_t JSTemplateObjectDescriptor_endOffset(const JSCell *descriptor) { assert(descriptor == &templateDescriptorCell); return templateDescriptorEndOffset; }

JSObject *ScriptExecutable_createTemplateObject(JSGlobalObject *ctx, FunctionExecutable *executable, JSCell *descriptor, uint32_t startOffset, uint32_t endOffset)
{
    (void)ctx;
    assert(descriptor == &templateDescriptorCell);
    templateCreateCalls++;
    sawOwnerBarrierBeforeTemplate = sawWriteBarrierFor(&lastAllocatedCodeBlock->cell);
    lastTemplateExecutable = executable;
    lastTemplateStartOffset = startOffset;
    lastTemplateEndOffset = endOffset;
    return failTemplateCreate ? NULL : &templateResultObject;
}

FunctionExecutable *FunctionExecutable_create(JSGlobalObject *ctx, UnlinkedFunctionExecutable *unlinked, FunctionExecutable *topLevelExecutable)
{
    FunctionExecutable *e = VM_allocateCellFor(ctx->vm, fnExecStructure);
    JSCell_initialize(&e->cell, fnExecStructure);
    e->unlinkedExecutable = unlinked;
    e->topLevelExecutable = topLevelExecutable;
    e->realm = ctx;
    return e;
}

CodeBlock *FunctionExecutable_codeBlockFor(const FunctionExecutable *e, CodeSpecializationKind kind)
{
    return kind == CodeForCall ? e->codeBlockForCall : e->codeBlockForConstruct;
}

void ScriptExecutable_installCode(CodeBlock *code)
{
    installedCode = code;
    if (code->specializationKind == CodeForCall)
        code->ownerExecutable->codeBlockForCall = code;
    else
        code->ownerExecutable->codeBlockForConstruct = code;
}

void ScriptExecutable_removeCode(VM *vm, FunctionExecutable *e, CodeSpecializationKind kind)
{
    (void)vm;
    removedCode = true;
    if (kind == CodeForCall)
        e->codeBlockForCall = NULL;
    else
        e->codeBlockForConstruct = NULL;
}

JSCell *JSFunction_executable(const JSFunction *f) { (void)f; return NULL; }
JSValue *JSLexicalEnvironment_variableAt(JSLexicalEnvironment *e, uint32_t scopeOffset) { (void)e; (void)scopeOffset; return NULL; }

ResolveOp JSScope_abstractResolve(JSGlobalObject *ctx, uint32_t depthOffset, JSScope *scope, JSAtom ident, bool isPut, ResolveType unlinkedType, InitializationMode mode)
{
    (void)ctx; (void)depthOffset; (void)scope; (void)mode;
    if (ident == shadowedGlobalAtom || ident == unshadowedGlobalAtom)
        return (ResolveOp){ .type = GlobalProperty, .depth = 0, .operand = ident };
    if (ident == 12)
        return (ResolveOp){ .type = ModuleVar, .depth = 1, .lexicalEnvironment = &fakeModuleLexEnv, .operand = 3 };
    if (ident == 13)
        return (ResolveOp){ .type = GlobalVar, .depth = 0, .watchpointSet = &globalVarWatchpoint, .operand = 99 };
    if (ident == 14 && isPut)
        return (ResolveOp){ .type = ClosureVar, .depth = 2, .watchpointSet = &closureVarWatchpoint, .operand = 5 };
    return (ResolveOp){ .type = unlinkedType, .depth = depthOffset, .operand = 1 };
}

JSScope *JSScope_constantScopeForCodeBlock(ResolveType type, CodeBlock *code)
{
    (void)type;
    return (JSScope *)&code->globalObject->globalLexicalEnv;
}

const void *LLInt_handleCatch(uint8_t width) { return (const void *)(uintptr_t)(0x1000u + width); }
void ObjectAllocationProfile_initializeProfile(VM *vm, JSGlobalObject *ctx, ObjectAllocationProfile *p, const JSCell *owner, JSObject *proto, uint32_t inlineCapacity)
{
    (void)vm; (void)ctx; (void)owner; (void)proto; (void)inlineCapacity;
    p->structure = objAllocStructure;
    objectAllocProfileInitCount++;
}
void ArrayAllocationProfile_initializeIndexingMode(ArrayAllocationProfile *p, uint8_t indexingMode)
{
    __atomic_store_n(&p->storage, (uint64_t)indexingMode << ArrayAllocationProfile_indexingTypeShift, __ATOMIC_RELAXED);
}

void SymbolTable_destroy(VM *vm, JSCell *cell);

void CallLinkInfo_initialize(CallLinkInfo *info, VM *vm, CodeBlock *owner, CallType type, CodeOrigin origin)
{
    (void)vm;
    memset(info, 0, sizeof *info);
    info->callType = (uint8_t)type;
    info->owner = &owner->cell;
    info->codeOrigin = origin;
    callLinkInitCount++;
}
void CallLinkInfo_destroy(VM *vm, CallLinkInfo *info) { (void)vm; (void)info; callLinkDestroyCount++; }
void CallLinkInfo_unlinkOrUpgrade(VM *vm, CallLinkInfoBase *base, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    (void)vm; (void)oldCodeBlock; (void)newCodeBlock;
    SentinelNode_remove(&base->node);
    callLinkUnlinkCount++;
}
bool CallLinkInfo_hasDeadWeakReferenceAtGCEnd(const CallLinkInfo *info) { (void)info; return false; }
void CallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, CallLinkInfo *info) { (void)vm; (void)info; }
void DirectCallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, DirectCallLinkInfo *info) { (void)vm; (void)info; }
void PropertyInlineCache_visitAggregate(PropertyInlineCache *cache, SlotVisitor *v) { (void)cache; (void)v; icVisitedCount++; }
void PropertyInlineCache_reconcileWeakReferencesAtGCEnd(CodeBlock *code, PropertyInlineCache *cache) { (void)code; (void)cache; }
void PropertyInlineCache_deref(PropertyInlineCache *cache) { (void)cache; icDerefCount++; }
void CodeBlock_destroyLLIntGetByIdWatchpointMap(CodeBlock *code) { code->llintGetByIdWatchpointMap = NULL; llintWatchpointMapDestroyed++; }
void CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(VM *vm, CodeBlock *code) { (void)vm; (void)code; }
void CodeBlock_reconcileLLIntBirthsAndScopesAtGCEnd(VM *vm, CodeBlock *code) { (void)vm; (void)code; }
void CodeBlock_updateAllArrayAllocationProfilePredictions(CodeBlock *code) { (void)code; }
void DirectEvalCodeCache_visitAggregate(struct DirectEvalCodeCache *cache, SlotVisitor *v) { (void)cache; (void)v; directEvalVisited++; }
void DirectEvalCodeCache_destroy(VM *vm, struct DirectEvalCodeCache *cache) { (void)vm; (void)cache; directEvalDestroyed++; }
void ArrayProfile_computeUpdatedPrediction(ArrayProfile *profile, CodeBlock *code) { (void)profile; (void)code; }
void UnlinkedArrayProfile_update(UnlinkedArrayProfile *unlinked, ArrayProfile *profile) { (void)unlinked; (void)profile; }

static void *lastBaselineRaw;
static BaselineJITData *lastBaselineData;

BaselineJITData *BaselineJITData_create(CodeBlock *codeBlock, uint32_t propertyCacheCount, uint32_t constantCount)
{
    size_t prefix = (size_t)propertyCacheCount * sizeof(HandlerPropertyInlineCache);
    size_t total = prefix + sizeof(BaselineJITData) + (size_t)constantCount * sizeof(void *);
    char *raw = calloc(1, total);
    assert(raw);
    BaselineJITData *data = (BaselineJITData *)(void *)(raw + prefix);
    data->globalObject = codeBlock->globalObject;
    data->propertyCacheCount = propertyCacheCount;
    data->constantCount = constantCount;
    lastBaselineRaw = raw;
    lastBaselineData = data;
    jitDataCreated++;
    return data;
}

void BaselineJITData_destroy(BaselineJITData *data)
{
    assert(data && data == lastBaselineData && lastBaselineRaw);
    free(lastBaselineRaw);
    lastBaselineRaw = NULL;
    lastBaselineData = NULL;
    jitDataDestroyed++;
}

void DFGJITData_destroy(VM *vm, void *data) { (void)vm; free(data); dfgDataDestroyed++; }
const void *JITCodeMap_find(const JITCodeMap *m, const uint8_t *codeStart, BytecodeIndex index)
{
    assert(m && m->size > 0 && m->bytecodeIndices && m->codeOffsets);
    for (uint32_t i = 0; i < m->size; i++) {
        if (m->bytecodeIndices[i] == index)
            return codeStart + m->codeOffsets[i];
    }
    assert(0);
    return NULL;
}
void HandlerPropertyInlineCache_initializeFromUnlinked(HandlerPropertyInlineCache *cache, VM *vm, CodeBlock *code, const BaselineUnlinkedPropertyInlineCache *unlinked)
{
    (void)vm; (void)code;
    memset(cache, 0, sizeof *cache);
    cache->slowOperation = unlinked->slowOperation;
    icInitCount++;
}

void OSRExitBase_considerAddingAsFrequentExitSite(const OSRExitBase *e, CodeBlock *profiledCodeBlock, ExitingJITType jitType)
{
    (void)e; (void)profiledCodeBlock; (void)jitType;
    exitTalliedCount++;
}

static void testBytecodeIntrinsicRegistry(void)
{
    BytecodeIntrinsicRegistry reg;
    BytecodeIntrinsicRegistry_initialize(&reg);
    BytecodeIntrinsicEntry entry;

    assert(BytecodeIntrinsicRegistry_lookup(&reg, "argument", 8, &entry));
    assert(entry.type == BytecodeIntrinsicType_Function && entry.index == BytecodeIntrinsic_argument);
    assert(!strcmp(BytecodeIntrinsicEntry_name(entry), "argument"));

    assert(BytecodeIntrinsicRegistry_lookup(&reg, "isConstructor", 13, &entry));
    assert(entry.type == BytecodeIntrinsicType_Function && entry.index == BytecodeIntrinsic_isConstructor);

    assert(BytecodeIntrinsicRegistry_lookup(&reg, "MAX_ARRAY_INDEX", 15, &entry));
    assert(entry.type == BytecodeIntrinsicType_Constant && entry.index == BytecodeIntrinsicConstant_MAX_ARRAY_INDEX);
    assert(!strcmp(BytecodeIntrinsicEntry_name(entry), "MAX_ARRAY_INDEX"));

    assert(BytecodeIntrinsicRegistry_lookup(&reg, "Array", 5, &entry));
    assert(entry.type == BytecodeIntrinsicType_LinkTimeConstant && entry.index == LinkTimeConstant_Array);
    assert(!strcmp(BytecodeIntrinsicEntry_name(entry), "Array"));
    assert(!strcmp(LinkTimeConstant_name(LinkTimeConstant_Array), "Array"));

    assert(!BytecodeIntrinsicRegistry_lookup(&reg, "", 0, &entry));
    assert(!BytecodeIntrinsicRegistry_lookup(&reg, NULL, 0, &entry));
    assert(!BytecodeIntrinsicRegistry_lookup(&reg, "argumen", 7, &entry));
    assert(!BytecodeIntrinsicRegistry_lookup(&reg, "argumentExtra", 13, &entry));
    assert(!BytecodeIntrinsicRegistry_lookup(&reg, "nonexistentIntrinsic", 20, &entry));

    BytecodeIntrinsicValue v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_undefined);
    assert(v.kind == BytecodeIntrinsicValue_Undefined);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_Infinity);
    assert(v.kind == BytecodeIntrinsicValue_Number && isinf(v.number) && v.number > 0);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_iterationKindEntries);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == IterationKind_Entries);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_MAX_ARRAY_INDEX);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == 0xfffffffeu);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_MAX_STRING_LENGTH);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == (double)((1 << 30) - 1));
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_MAX_SAFE_INTEGER);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == 9007199254740991.0);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_proxyFieldHandler);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == ProxyObject_Handler);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_GeneratorStateCompleted);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == JSGenerator_Completed);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_orderedHashTableSentinel);
    assert(v.kind == BytecodeIntrinsicValue_OrderedHashTableSentinel);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_ModuleFetch);
    assert(v.kind == BytecodeIntrinsicValue_NotLaidOut);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_DisposableStackStatePending);
    assert(v.kind == BytecodeIntrinsicValue_NotLaidOut);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_disposableStackFieldState);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == JSDisposableStack_State);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_disposableStackFieldCapability);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == JSDisposableStack_Capability);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_asyncDisposableStackFieldState);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == JSDisposableStack_State);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_asyncDisposableStackFieldCapability);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == JSDisposableStack_Capability);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_InternalMicrotaskAsyncFromSyncIteratorContinue);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == InternalMicrotask_AsyncFromSyncIteratorContinue);
    v = BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant_InternalMicrotaskAsyncFromSyncIteratorDone);
    assert(v.kind == BytecodeIntrinsicValue_Number && v.number == InternalMicrotask_AsyncFromSyncIteratorDone);
}

static void testSymbolTable(void)
{
    initWorld();
    SymbolTable *t = SymbolTable_create(&testVM, SymbolTable_LexicalScope, true);
    assert(t && protectDepth == 1);
    assert(t->scopeType == SymbolTable_LexicalScope && t->usesSloppyEval);
    assert(SymbolTable_scopeSize(t) == 0 && t->maxScopeOffset == invalidScopeOffset);
    assert(!SymbolTable_get(t, 1));
    uint8_t vk = 0;
    uint32_t off = 0;
    assert(!SymbolTable_find(t, 1, &vk, &off));

    assert(!SymbolTable_trySetArgumentOffset(&testVM, t, 0, 0));
    failScopedArgsCreate = true;
    assert(!SymbolTable_trySetArgumentsLength(&testVM, t, 3));
    assert(!t->arguments);
    failScopedArgsCreate = false;
    assert(SymbolTable_trySetArgumentsLength(&testVM, t, 2));
    assert(t->arguments && t->arguments->length == 2);
    assert(SymbolTable_trySetArgumentOffset(&testVM, t, 1, 5));
    assert(t->arguments->arguments[1] == 5);
    assert(SymbolTable_trySetArgumentsLength(&testVM, t, 4));
    assert(t->arguments->length == 4 && t->arguments->arguments[1] == 5 && t->arguments->arguments[3] == invalidScopeOffset);

    assert(SymbolTable_takeNextScopeOffset(t) == 0);
    assert(SymbolTable_takeNextScopeOffset(t) == 1);
    assert(SymbolTable_scopeSize(t) == 2);

    for (uint32_t i = 1; i <= 25; i++) {
        uint32_t offset = i + 1;
        assert(SymbolTable_set(t, i, VarKind_Scope, offset, SymbolTableEntry_Lexical));
        assert(atomRefs[i] == 1);
    }
    assert(t->capacity >= 32 && t->size == 25);
    assert(SymbolTable_scopeSize(t) == 27);
    assert(reportedExtraAlloc == (size_t)t->capacity * (sizeof(SymbolTableEntry) + 2 * sizeof(uint32_t)));

    for (uint32_t i = 1; i <= 25; i++) {
        assert(SymbolTable_find(t, i, &vk, &off));
        assert(vk == VarKind_Scope && off == i + 1);
    }

    SymbolTableEntry *entry5 = SymbolTable_get(t, 5);
    assert(entry5);
    InlineWatchpointSet *wp = SymbolTableEntry_prepareToWatch(entry5);
    assert(wp);
    assert(SymbolTable_set(t, 5, VarKind_Stack, 999, SymbolTableEntry_ReadOnly));
    assert(atomRefs[5] == 1);
    entry5 = SymbolTable_get(t, 5);
    assert(entry5->varKind == VarKind_Stack && entry5->offset == 999 && entry5->watchpointSet == wp);
    assert(SymbolTable_scopeSize(t) == 27);

    SymbolTable_markIsNestedLexicalScope(t);
    assert(t->nestedLexicalScope);

    SymbolTable *origin = SymbolTable_create(&testVM, SymbolTable_VarScope, false);
    t->clonedFrom = origin;
    visitedCellCount = 0;
    reportedExtraVisited = 0;
    SymbolTable_visitChildren(&t->cell, NULL);
    assert(wasVisited(symTableStructure) && wasVisited(t->arguments) && wasVisited(origin));
    assert(reportedExtraVisited == (size_t)t->capacity * (sizeof(SymbolTableEntry) + 2 * sizeof(uint32_t)));

    SymbolTable_release(&testVM, origin);
    SymbolTable_release(&testVM, t);
    assert(protectDepth == 0);
    SymbolTable_destroy(&testVM, &t->cell);
    SymbolTable_destroy(&testVM, &origin->cell);
    for (uint32_t i = 1; i <= 25; i++)
        assert(atomRefs[i] == 0);
    freeTrackedAllocs();
}

static void testUnlinkedCodeBlock(void)
{
    initWorld();
    StringImpl strZ = { .refCount = StringImpl_refCountIncrement, .length = 1, .data = (void *)"z", .hashAndFlags = StringImpl_flagIs8Bit };
    StringImpl strA = { .refCount = StringImpl_refCountIncrement, .length = 1, .data = (void *)"a", .hashAndFlags = StringImpl_flagIs8Bit };
    StringImpl strM = { .refCount = StringImpl_refCountIncrement, .length = 1, .data = (void *)"m", .hashAndFlags = StringImpl_flagIs8Bit };

    JSValue rawConsts[2] = { JSValue_fromInt32(77), JSValue_fromInt32(LinkTimeConstant_Array) };
    uint8_t rawRepr[2] = { SourceCodeRepresentation_Integer, SourceCodeRepresentation_LinkTimeConstant };
    JSAtom rawIdents[2] = { 20, 21 };
    UnlinkedDeclaration rawDecls[1] = { { .name = 22, .isLexical = true, .isConst = true } };
    JSAtom restNames[2] = { 23, 24 };
    __typeof__(*(((UnlinkedCodeBlock *)0)->constantIdentifierSets)) rawIdentSets[1] = { { restNames, 2 } };
    int32_t switchOffsets[2] = { 4, 8 };
    UnlinkedSimpleJumpTable rawSwitch[1] = { { .min = 0, .defaultOffset = 12, .size = 2, .branchOffsets = switchOffsets } };
    typedef __typeof__(*(((UnlinkedStringJumpTable *)0)->offsetTable)) StrCase;
    StrCase strCases[3] = { { &strZ, 10, 0 }, { &strA, 20, 1 }, { &strM, 30, 2 } };
    UnlinkedStringJumpTable rawStrSwitch[1] = { { .defaultOffset = 40, .size = 3, .minLength = 1, .maxLength = 1, .offsetTable = strCases } };
    uint64_t bvWord = 0x5u;
    BitVector rawBV[1] = { { .bits = 4, .words = &bvWord } };
    int fakeSourceTextRefs = 1;
    JS_DupAtomRT(&testVM, 30);

    Arena genArena;
    Arena_begin(&genArena);
    UnlinkedCodeBlock proto = {
        .codeType = GlobalCode,
        .numParameters = 2,
        .numVars = 3,
        .numCalleeLocals = 4,
        .constantRegisters = rawConsts,
        .constantsSourceCodeRepresentation = rawRepr,
        .constantRegisterCount = 2,
        .identifiers = rawIdents,
        .identifierCount = 2,
        .declarations = rawDecls,
        .declarationCount = 1,
        .constantIdentifierSets = rawIdentSets,
        .constantIdentifierSetCount = 1,
        .sourceURL = 30,
        .sourceText = &fakeSourceTextRefs,
        .metadata = NULL,
    };
    UnlinkedCodeBlockGenerator gen = { .arena = &genArena, .codeBlock = &proto };
    JSInstructionStreamWriter_begin(&gen.writer, &genArena);
    JSInstructionStreamWriter_emit(&gen.writer, op_enter, 0, NULL);
    int32_t ret0[] = { -1 };
    JSInstructionStreamWriter_emit(&gen.writer, op_ret, 1, ret0);
    Vector_append(&genArena, &gen.unlinkedSwitchJumpTables, rawSwitch[0]);
    Vector_append(&genArena, &gen.unlinkedStringSwitchJumpTables, rawStrSwitch[0]);
    Vector_append(&genArena, &gen.bitVectors, rawBV[0]);
    Vector_append(&genArena, &gen.opProfileControlFlowBytecodeOffsets, BytecodeIndex_make(0, 0));
    Vector_append(&genArena, &gen.opProfileControlFlowBytecodeOffsets, BytecodeIndex_make(1, 0));
    UnlinkedCodeBlockGenerator_sync(&gen);
    assert(proto.opProfileControlFlowBytecodeOffsetCount == 2);

    UnlinkedMetadataTable *meta = UnlinkedMetadataTable_create();
    assert(meta);
    UnlinkedMetadataTable_addEntry(meta, op_get_by_val);
    UnlinkedMetadataTable_addValueProfile(meta);
    proto.codeType = FunctionCode;
    proto.metadata = meta;
    assert(UnlinkedCodeBlock_allocateSharedProfiles(&proto, 2, 1));
    assert(proto.arrayProfileCount == 1 && proto.binaryArithProfileCount == 2 && proto.unaryArithProfileCount == 1);
    assert(UnlinkedMetadataTable_finalize(meta));

    UnlinkedCodeBlock *u = UnlinkedCodeBlock_create(&testVM, &proto);
    gen.opProfileControlFlowBytecodeOffsets.data[0] = BytecodeIndex_make(99, 0);
    gen.opProfileControlFlowBytecodeOffsets.data[1] = BytecodeIndex_make(88, 0);
    free(proto.arrayProfiles);
    free(proto.binaryArithProfiles);
    free(proto.unaryArithProfiles);
    Arena_end(&genArena);
    assert(u && JSCell_structure(&u->cell) == unlinkedFnStructure);
    assert(u->quickDFGTierUp == TriState_Indeterminate);
    assert(u->opProfileControlFlowBytecodeOffsetCount == 2 && u->opProfileControlFlowBytecodeOffsets);
    assert(u->opProfileControlFlowBytecodeOffsets[0] == BytecodeIndex_make(0, 0));
    assert(u->opProfileControlFlowBytecodeOffsets[1] == BytecodeIndex_make(1, 0));
    assert(unlinkedSourceRetained == 1 && atomRefs[30] == 2 && fakeSourceTextRefs == 2);
    JS_FreeAtomRT(&testVM, 30);
    fakeSourceTextRefs--;
    assert(atomRefs[30] == 1 && fakeSourceTextRefs == 1);
    assert(u->unlinkedStringSwitchJumpTables[0].offsetTable[0].key == &strA);
    assert(u->unlinkedStringSwitchJumpTables[0].offsetTable[1].key == &strM);
    assert(u->unlinkedStringSwitchJumpTables[0].offsetTable[2].key == &strZ);
    assert(strA.refCount == 2 * StringImpl_refCountIncrement);
    assert(atomRefs[20] == 1 && atomRefs[21] == 1 && atomRefs[22] == 1 && atomRefs[23] == 1 && atomRefs[24] == 1);
    assert(reportedExtraAlloc > 0);

    assert(UnlinkedCodeBlock_readyProfiles(u));
    assert(u->valueProfiles && u->arrayProfiles);

    assert(UnlinkedCodeBlock_thresholdForJIT(u, 100) == 100);
    u->metadata->didOptimize = TriState_False;
    assert(UnlinkedCodeBlock_thresholdForJIT(u, 100) == 400);
    u->metadata->didOptimize = TriState_True;
    assert(UnlinkedCodeBlock_thresholdForJIT(u, 100) == 50);

    for (int i = 0; i < 10; i++) {
        visitedCellCount = 0;
        UnlinkedCodeBlock_visitChildren(&u->cell, NULL);
    }
    assert(u->age == 7 && wasVisited(unlinkedFnStructure));

    UnlinkedCodeBlock_destroy(&testVM, &u->cell);
    assert(unlinkedSourceReleased == 1 && atomRefs[30] == 0 && fakeSourceTextRefs == 0);
    assert(atomRefs[20] == 0 && atomRefs[21] == 0 && atomRefs[22] == 0 && atomRefs[23] == 0 && atomRefs[24] == 0);
    assert(strA.refCount == StringImpl_refCountIncrement && strM.refCount == StringImpl_refCountIncrement && strZ.refCount == StringImpl_refCountIncrement);

    UnlinkedCodeBlock progProto = { .codeType = GlobalCode };
    UnlinkedCodeBlock *prog = UnlinkedCodeBlock_create(&testVM, &progProto);
    assert(JSCell_structure(&prog->cell) == unlinkedProgStructure);
    UnlinkedCodeBlock_destroy(&testVM, &prog->cell);
    freeTrackedAllocs();
}

static void fakeJITDestroy(VM *vm, JITCode *code) { (void)vm; (void)code; jitCodeDestroyed++; }
static void fakeForEachIC(JITCode *code, CodeBlock *cb, void (*each)(void *, PropertyInlineCache *), void *opaque)
{
    (void)code; (void)cb;
    static PropertyInlineCache dummyIC;
    each(opaque, &dummyIC);
}
static void fakeClearWatchpoints(JITCode *code, CodeBlock *cb) { (void)code; (void)cb; watchpointsCleared++; }
static bool fakeInvalidate(JITCode *code, CodeBlock *cb) { (void)code; (void)cb; jitCodeInvalidated++; return true; }
static void fakeForEachTakenExit(JITCode *code, CodeBlock *cb, void (*each)(void *, const OSRExitBase *), void *opaque)
{
    (void)code; (void)cb;
    OSRExitBase exit = { .kind = ExitKind_BadType, .codeOriginForExitProfile = { NULL, BytecodeIndex_make(0, 0) } };
    each(opaque, &exit);
}

static const JITCodeMethods fakeDFGMethods = {
    .destroy = fakeJITDestroy,
    .forEachPropertyInlineCache = fakeForEachIC,
    .clearWatchpoints = fakeClearWatchpoints,
    .invalidate = fakeInvalidate,
    .forEachTakenExit = fakeForEachTakenExit,
};

static const JITCodeMethods fakeBaselineMethods = {
    .destroy = fakeJITDestroy,
};

static void testCodeBlockAndLifecycle(void)
{
    initWorld();
    Arena arena;
    Arena_begin(&arena);
    JSInstructionStreamWriter writer;
    JSInstructionStreamWriter_begin(&writer, &arena);

    UnlinkedMetadataTable *meta = UnlinkedMetadataTable_create();
    assert(meta);

    SymbolTable *globalSymTable = SymbolTable_create(&testVM, SymbolTable_GlobalLexicalScope, false);
    assert(SymbolTable_set(globalSymTable, shadowedGlobalAtom, VarKind_Scope, 0, SymbolTableEntry_Lexical));
    testGlobal.globalLexicalEnv.symbolTable = globalSymTable;

    SymbolTable *constSymTable = SymbolTable_create(&testVM, SymbolTable_LexicalScope, false);
    assert(SymbolTable_set(constSymTable, 15, VarKind_Scope, 0, SymbolTableEntry_Lexical));

    JSInstructionStreamWriter_emit(&writer, op_enter, 0, NULL);

    uint32_t rsGlobalShadow = UnlinkedMetadataTable_addEntry(meta, op_resolve_scope);
    int32_t rs1[] = { -1, -2, 0, GlobalProperty, 0, (int32_t)rsGlobalShadow };
    JSInstructionStreamWriter_emit(&writer, op_resolve_scope, 6, rs1);

    uint32_t rsGlobalPlain = UnlinkedMetadataTable_addEntry(meta, op_resolve_scope);
    int32_t rs2[] = { -1, -2, 1, GlobalProperty, 0, (int32_t)rsGlobalPlain };
    JSInstructionStreamWriter_emit(&writer, op_resolve_scope, 6, rs2);

    uint32_t rsModule = UnlinkedMetadataTable_addEntry(meta, op_resolve_scope);
    int32_t rs3[] = { -1, -2, 2, GlobalProperty, 0, (int32_t)rsModule };
    JSInstructionStreamWriter_emit(&writer, op_resolve_scope, 6, rs3);

    uint32_t gfsGlobal = UnlinkedMetadataTable_addEntry(meta, op_get_from_scope);
    uint32_t vp0 = UnlinkedMetadataTable_addValueProfile(meta);
    int32_t gfs1[] = { -1, -2, 3, GlobalProperty, 0, 0, (int32_t)vp0, (int32_t)gfsGlobal };
    JSInstructionStreamWriter_emit(&writer, op_get_from_scope, 8, gfs1);

    uint32_t ptsResolved = UnlinkedMetadataTable_addEntry(meta, op_put_to_scope);
    int32_t pts1[] = { -2, 5, -1, ResolvedClosureVar, 1, 0, (int32_t)ptsResolved };
    JSInstructionStreamWriter_emit(&writer, op_put_to_scope, 7, pts1);

    uint32_t ptsClosure = UnlinkedMetadataTable_addEntry(meta, op_put_to_scope);
    int32_t pts2[] = { -2, 4, -1, GlobalProperty, 0, 0, (int32_t)ptsClosure };
    JSInstructionStreamWriter_emit(&writer, op_put_to_scope, 7, pts2);

    uint32_t newObjId = UnlinkedMetadataTable_addEntry(meta, op_new_object);
    int32_t newObjOps[] = { -1, 4, (int32_t)newObjId };
    JSInstructionStreamWriter_emit(&writer, op_new_object, 3, newObjOps);

    uint32_t newArrId = UnlinkedMetadataTable_addEntry(meta, op_new_array_buffer);
    int32_t newArrOps[] = { -1, 0, Int32Shape | IsArray, (int32_t)newArrId };
    JSInstructionStreamWriter_emit(&writer, op_new_array_buffer, 4, newArrOps);

    int32_t restOps[] = { -1, 2 };
    JSInstructionStreamWriter_emit(&writer, op_create_rest, 2, restOps);

    uint32_t callId = UnlinkedMetadataTable_addEntry(meta, op_call);
    uint32_t vpCall = UnlinkedMetadataTable_addValueProfile(meta);
    int32_t callOps[] = { -1, -2, 1, 0, (int32_t)vpCall, (int32_t)callId };
    JSInstructionStreamWriter_emit(&writer, op_call, 6, callOps);

    uint32_t catchId = UnlinkedMetadataTable_addEntry(meta, op_catch);
    int32_t catchOps[] = { -1, -2, (int32_t)catchId };
    uint32_t catchOffset = JSInstructionStreamWriter_emit(&writer, op_catch, 3, catchOps);

    int32_t retOps[] = { -1 };
    JSInstructionStreamWriter_emit(&writer, op_ret, 1, retOps);

    assert(UnlinkedMetadataTable_finalize(meta));
    uint32_t instSize = 0;
    uint8_t *instBytes = JSInstructionStreamWriter_finalize(&writer, &instSize);

    JSValue consts[4] = {
        JSValue_fromInt32(LinkTimeConstant_Object),
        JSValue_fromCell(constSymTable),
        JSValue_fromCell(constSymTable),
        JSValue_fromCell(&templateDescriptorCell),
    };
    uint8_t reprs[4] = {
        SourceCodeRepresentation_LinkTimeConstant,
        SourceCodeRepresentation_Other,
        SourceCodeRepresentation_Other,
        SourceCodeRepresentation_Other,
    };
    JSAtom idents[6] = { shadowedGlobalAtom, unshadowedGlobalAtom, 12, 13, 14, 15 };
    UnlinkedHandlerInfo handlers[1] = { { .start = 0, .end = catchOffset, .target = catchOffset, .type = Handler_Catch } };

    UnlinkedCodeBlock proto = {
        .codeType = FunctionCode,
        .parseMode = SourceParseMode_NormalFunctionMode,
        .numParameters = 2,
        .numVars = 3,
        .numCalleeLocals = 4,
        .instructions = instBytes,
        .instructionsSize = instSize,
        .constantRegisters = consts,
        .constantsSourceCodeRepresentation = reprs,
        .constantRegisterCount = 4,
        .identifiers = idents,
        .identifierCount = 6,
        .exceptionHandlers = handlers,
        .exceptionHandlerCount = 1,
        .metadata = meta,
    };
    UnlinkedCodeBlock *u = UnlinkedCodeBlock_create(&testVM, &proto);
    free(instBytes);
    assert(u);

    FunctionExecutable *topLevel = FunctionExecutable_create(&testGlobal, NULL, NULL);
    topLevel->topLevelExecutable = topLevel;
    FunctionExecutable *owner = FunctionExecutable_create(&testGlobal, NULL, topLevel);
    assert(owner != topLevel && owner->topLevelExecutable == topLevel);

    testVM.barrier.barrierThreshold = UINT32_MAX;
    writeBarrierCount = 0;
    writeBarrierCellCount = 0;
    CodeBlock *cb = CodeBlock_create(&testGlobal, owner, u, (JSScope *)&testGlobal.globalLexicalEnv, CodeForCall);
    assert(cb && deferralDepth == 0);
    assert(codeBlockSetAdded == 1);
    assert(cb->constantRegisters[0] == JSValue_fromInt32(10000 + LinkTimeConstant_Object));
    assert(JSValue_asCell(cb->constantRegisters[1]) == &cachedCloneSymTable->cell);
    assert(cb->constantRegisters[2] == cb->constantRegisters[1]);
    assert(cb->constantRegisters[3] == JSValue_fromCell(&templateResultObject));
    assert(templateCreateCalls == 1 && lastTemplateExecutable == topLevel);
    assert(lastTemplateStartOffset == templateDescriptorStartOffset && lastTemplateEndOffset == templateDescriptorEndOffset);
    assert(sawOwnerBarrierBeforeTemplate);
    assert(cb->constantRegisterCount == 5);
    assert(JSValue_asCell(cb->constantRegisters[4]) == &fakeModuleLexEnv.scope.object.cell);
    assert(cb->numberOfArgumentsToSkip == 2);
    ObjectAllocationProfile *newObjProfile = MetadataTable_get(cb->metadata, op_new_object, newObjId);
    ArrayAllocationProfile *newArrProfile = MetadataTable_get(cb->metadata, op_new_array_buffer, newArrId);
    assert(objectAllocProfileInitCount == 1 && newObjProfile->structure == objAllocStructure);
    assert(ArrayAllocationProfile_selectIndexingTypeConcurrently(newArrProfile) == (Int32Shape | IsArray));
    assert(callLinkInitCount == 1 && writeBarrierCount > 0 && sawWriteBarrierFor(&cb->cell));
    assert(CodeBlock_bytecodeCost(cb) > 0);
    assert(InlineWatchpointSet_hasBeenInvalidated(&closureVarWatchpoint));

    OpGetFromScope_Metadata *gfsMeta = MetadataTable_get(cb->metadata, op_get_from_scope, gfsGlobal);
    assert(gfsMeta->watchpointSet == &globalVarWatchpoint && gfsMeta->operand == 99);
    OpPutToScope_Metadata *ptsMeta = MetadataTable_get(cb->metadata, op_put_to_scope, ptsResolved);
    assert(ptsMeta->watchpointSet != NULL);

    assert(CodeBlock_handlerForIndex(cb, 0) == &cb->exceptionHandlers[0]);
    assert(CodeBlock_handlerForIndex(cb, catchOffset) == NULL);
    assert(cb->exceptionHandlers[0].nativeCode == LLInt_handleCatch(1));

    testGlobal.lexicalEpoch = 19;
    CodeBlock_notifyLexicalBindingUpdate(cb);
    OpResolveScope_Metadata *rsMeta1 = MetadataTable_get(cb->metadata, op_resolve_scope, rsGlobalShadow);
    OpResolveScope_Metadata *rsMeta2 = MetadataTable_get(cb->metadata, op_resolve_scope, rsGlobalPlain);
    assert(rsMeta1->globalLexicalBindingEpoch == 0);
    assert(rsMeta2->globalLexicalBindingEpoch == 19);

    CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(cb, BytecodeIndex_make(catchOffset, 0));
    OpCatch_Metadata *catchMeta = MetadataTable_get(cb->metadata, op_catch, catchId);
    ValueProfileAndVirtualRegisterBuffer *firstBuf = atomic_load(&catchMeta->buffer);
    assert(firstBuf && firstBuf->size == 3);
    assert(firstBuf->data[0].operand == virtualRegisterForLocal(0));
    assert(firstBuf->data[1].operand == virtualRegisterForArgumentIncludingThis(0));
    assert(firstBuf->data[2].operand == virtualRegisterForArgumentIncludingThis(1));
    CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(cb, BytecodeIndex_make(catchOffset, 0));
    assert(atomic_load(&catchMeta->buffer) == firstBuf);

    failTemplateCreate = true;
    CodeBlock *failedCB = CodeBlock_create(&testGlobal, owner, u, (JSScope *)&testGlobal.globalLexicalEnv, CodeForCall);
    assert(!failedCB && deferralDepth == 0 && lastAllocatedCodeBlock != cb);
    CodeBlock_destroy(&testVM, &lastAllocatedCodeBlock->cell);
    failTemplateCreate = false;

    owner->codeBlockForCall = cb;
    assert(CodeBlock_replacement(cb) == cb);
    assert(CodeBlock_baselineVersion(cb) == cb);
    assert(!CodeBlock_hasOptimizedReplacement(cb));

    uint8_t fakeCodeBytes[256] = { 0 };
    uint32_t catchMachineOffset = catchOffset + 77;
    assert(catchMachineOffset < sizeof fakeCodeBytes);
    BytecodeIndex mapIndices[1] = { BytecodeIndex_make(catchOffset, 0) };
    uint32_t mapCodeOffsets[1] = { catchMachineOffset };
    ExecutableMemoryHandle fakeMem = { .start = fakeCodeBytes, .size = sizeof fakeCodeBytes, .refCount = 1 };
    BaselineUnlinkedPropertyInlineCache unlinkedIC = { .slowOperation = (const void *)0x1234 };
    BaselineJITCode baselineJIT = {
        .base = { .vtable = &fakeBaselineMethods, .refCount = 1, .jitType = JITType_BaselineJIT, .code = &fakeMem },
        .jitCodeMap = { .size = 1, .bytecodeIndices = mapIndices, .codeOffsets = mapCodeOffsets },
        .unlinkedPropertyInlineCaches = &unlinkedIC,
        .unlinkedPropertyInlineCacheCount = 1,
        .isShareable = true,
    };
    CodeBlock_setupWithUnlinkedBaselineCode(cb, &baselineJIT);
    assert(CodeBlock_jitType(cb) == JITType_BaselineJIT);
    assert(jitDataCreated == 1 && icInitCount == 1);
    assert(u->unlinkedBaselineCode == &baselineJIT);
    assert(cb->exceptionHandlers[0].nativeCode == fakeCodeBytes + catchMachineOffset);

    assert(CodeBlock_optimizationThresholdScalingFactor(cb) > 0.8);
    assert(CodeBlock_adjustedCounterValue(cb, 100) >= 80);
    CodeBlock_jitNextInvocation(cb);
    assert(CodeBlock_checkIfJITThresholdReached(cb));
    CodeBlock_dontJITAnytimeSoon(cb);
    assert(!CodeBlock_checkIfJITThresholdReached(cb));
    CodeBlock_jitSoon(cb);
    CodeBlock_didInstallDFGCode(cb);
    assert(u->quickDFGTierUp == TriState_True && u->metadata->didOptimize == TriState_True);
    Options.testTheFTL = true;
    assert(CodeBlock_numberOfDFGCompiles(cb) == 0);
    CodeBlock_didInstallFTLCode(cb);
    assert(u->quickFTLTierUp == 1 && cb->hasBeenCompiledWithFTL && CodeBlock_numberOfDFGCompiles(cb) == 1);
    CodeBlock_didFailFTLCompilation(cb);
    assert(u->quickFTLTierUp == 0 && cb->didFailFTLCompilation && CodeBlock_numberOfDFGCompiles(cb) == 1000000);
    Options.testTheFTL = false;
    cb->didFailFTLCompilation = false;
    CodeBlock_didInstallFTLCode(cb);
    assert(u->quickFTLTierUp == 1);

    CodeBlock *dfgCB = CodeBlock_newReplacement(cb);
    assert(dfgCB && dfgCB->alternative == cb && dfgCB->metadata == cb->metadata);
    JITCode dfgJIT = { .vtable = &fakeDFGMethods, .refCount = 1, .jitType = JITType_DFGJIT };
    JITCode_ref(&dfgJIT);
    dfgCB->jitCode = &dfgJIT;
    dfgCB->jitData = calloc(1, 16);
    owner->codeBlockForCall = dfgCB;
    assert(CodeBlock_hasOptimizedReplacement(cb));
    assert(CodeBlock_baselineVersion(dfgCB) == cb);
    assert(CodeBlock_exitCountThresholdForReoptimization(dfgCB) == (uint32_t)Options.osrExitCountForReoptimization);
    dfgCB->osrExitCounter = CodeBlock_exitCountThresholdForReoptimization(dfgCB);
    assert(CodeBlock_shouldReoptimizeNow(dfgCB));

    visitedCellCount = 0;
    CodeBlock_visitChildren(&dfgCB->cell, NULL);
    assert(icVisitedCount == 1);

    CallLinkInfoBase incoming = { 0 };
    CodeBlock_linkIncomingCall(dfgCB, NULL, &incoming);
    assert(SentinelNode_isOnList(&dfgCB->incomingCalls));

    CodeBlock_jettison(dfgCB, JettisonDueToOSRExit, CountReoptimization, NULL);
    assert(dfgCB->isJettisoned);
    assert(u->quickDFGTierUp == TriState_False);
    assert(icDerefCount == 1 && watchpointsCleared == 1 && jitCodeInvalidated == 1 && exitTalliedCount == 1);
    assert(installedCode == cb && owner->codeBlockForCall == cb);
    assert(callLinkUnlinkCount == 1 && !SentinelNode_isOnList(&dfgCB->incomingCalls));
    assert(cb->reoptimizationRetryCounter == 1);

    assert(CodeBlock_shouldVisitStrongly(cb, NULL));
    Options.forceCodeBlockToJettisonDueToOldAge = true;
    Options.verifyGC = true;
    assert(CodeBlock_shouldJettisonDueToOldAge(cb, NULL));
    assert(!CodeBlock_shouldVisitStrongly(cb, NULL));
    assert(cb->visitChildrenSkippedDueToOldAge);
    Options.forceCodeBlockToJettisonDueToOldAge = false;
    Options.verifyGC = false;
    assert(!CodeBlock_shouldVisitStrongly(cb, NULL));

    int dummyWatchpointMap = 0, dummyDirectEvalCache = 0;
    cb->llintGetByIdWatchpointMap = (HashMap *)&dummyWatchpointMap;
    cb->directEvalCodeCache = (struct DirectEvalCodeCache *)&dummyDirectEvalCache;
    visitedCellCount = 0;
    CodeBlock_visitChildren(&cb->cell, NULL);
    assert(!cb->visitChildrenSkippedDueToOldAge);
    assert(wasVisited(&testGlobal.cell) && wasVisited(owner) && wasVisited(u) && wasVisited(objAllocStructure));
    assert(directEvalVisited == 1 && codeBlockSetVisited == 2);

    CodeBlock_jettison(cb, JettisonDueToOldAge, DontCountReoptimization, NULL);
    assert(removedCode && owner->codeBlockForCall == NULL);

    CodeBlock_destroy(&testVM, &dfgCB->cell);
    CodeBlock_destroy(&testVM, &cb->cell);
    assert(jitDataDestroyed == 1 && dfgDataDestroyed == 1 && callLinkDestroyCount == 2);
    assert(llintWatchpointMapDestroyed == 1 && directEvalDestroyed == 1);
    assert(codeBlockSetRemoved == 3);

    SymbolTable_destroy(&testVM, &cachedCloneSymTable->cell);
    SymbolTable_release(&testVM, constSymTable);
    SymbolTable_destroy(&testVM, &constSymTable->cell);
    SymbolTable_release(&testVM, globalSymTable);
    SymbolTable_destroy(&testVM, &globalSymTable->cell);
    UnlinkedCodeBlock_destroy(&testVM, &u->cell);
    assert(jitCodeDestroyed == 0);
    JITCode_deref(&testVM, &dfgJIT);
    JITCode_deref(&testVM, &baselineJIT.base);
    assert(jitCodeDestroyed == 2);
    Arena_end(&arena);
    freeTrackedAllocs();
}

static void testModuleCodeBlockSymbolTableIndex(void)
{
    initWorld();
    Arena arena;
    Arena_begin(&arena);
    JSInstructionStreamWriter writer;
    JSInstructionStreamWriter_begin(&writer, &arena);
    JSInstructionStreamWriter_emit(&writer, op_enter, 0, NULL);
    int32_t retOps[] = { -1 };
    JSInstructionStreamWriter_emit(&writer, op_ret, 1, retOps);
    uint32_t instSize = 0;
    uint8_t *instBytes = JSInstructionStreamWriter_finalize(&writer, &instSize);

    SymbolTable *modEnvSymTable = SymbolTable_create(&testVM, SymbolTable_LexicalScope, false);
    FunctionExecutable *modOwner = FunctionExecutable_create(&testGlobal, NULL, NULL);
    modOwner->topLevelExecutable = modOwner;
    modOwner->moduleEnvironmentSymbolTable = modEnvSymTable;

    JSValue consts[2] = { JSValue_fromInt32(11), JSValue_fromInt32(22) };
    UnlinkedCodeBlock proto0 = {
        .codeType = ModuleCode,
        .parseMode = SourceParseMode_ModuleEvaluateMode,
        .numParameters = 6,
        .numVars = 1,
        .numCalleeLocals = 1,
        .instructions = instBytes,
        .instructionsSize = instSize,
        .constantRegisters = consts,
        .constantRegisterCount = 2,
        .moduleEnvironmentSymbolTableConstant = 0,
    };
    UnlinkedCodeBlock *u0 = UnlinkedCodeBlock_create(&testVM, &proto0);
    assert(u0);
    testVM.barrier.barrierThreshold = UINT32_MAX;
    writeBarrierCount = 0;
    writeBarrierCellCount = 0;
    CodeBlock *cb0 = CodeBlock_create(&testGlobal, modOwner, u0, (JSScope *)&fakeModuleLexEnv, CodeForCall);
    assert(cb0 && sawWriteBarrierFor(&cb0->cell));
    assert(cb0->constantRegisters[0] == JSValue_fromCell(modEnvSymTable));
    assert(cb0->constantRegisters[1] == JSValue_fromInt32(22));

    UnlinkedCodeBlock proto1 = proto0;
    proto1.moduleEnvironmentSymbolTableConstant = (uint32_t)(FirstConstantRegisterIndex + 1);
    UnlinkedCodeBlock *u1 = UnlinkedCodeBlock_create(&testVM, &proto1);
    assert(u1);
    CodeBlock *cb1 = CodeBlock_create(&testGlobal, modOwner, u1, (JSScope *)&fakeModuleLexEnv, CodeForCall);
    assert(cb1 && cb1->constantRegisters[0] == JSValue_fromInt32(11));
    assert(cb1->constantRegisters[1] == JSValue_fromCell(modEnvSymTable));

    CodeBlock_destroy(&testVM, &cb1->cell);
    CodeBlock_destroy(&testVM, &cb0->cell);
    UnlinkedCodeBlock_destroy(&testVM, &u1->cell);
    UnlinkedCodeBlock_destroy(&testVM, &u0->cell);
    SymbolTable_release(&testVM, modEnvSymTable);
    SymbolTable_destroy(&testVM, &modEnvSymTable->cell);
    free(instBytes);
    Arena_end(&arena);
    freeTrackedAllocs();
}

static void testExecutionCounter(void)
{
    ExecutionCounter c;
    ExecutionCounter_setNewThreshold(&c, CountingForBaseline, 200, NULL);
    assert(c.activeThreshold == 200 && c.counter < 0);
    assert(!ExecutionCounter_checkIfThresholdCrossedAndSet(&c, CountingForBaseline, NULL));
    c.counter = 0;
    c.totalCount = 250;
    assert(ExecutionCounter_checkIfThresholdCrossedAndSet(&c, CountingForBaseline, NULL));
    ExecutionCounter_deferIndefinitely(&c);
    assert(c.activeThreshold == INT32_MAX && c.counter == INT32_MIN);
    assert(!ExecutionCounter_checkIfThresholdCrossedAndSet(&c, CountingForBaseline, NULL));
    ExecutionCounter_forceSlowPathConcurrently(&c);
    assert(c.counter == 0);
    assert(applyMemoryUsageHeuristicsAndConvertToInt(123, NULL) == 123);
    assert(ExecutionCounter_clippedThreshold(CountingForUpperTiers, NULL, 99999999) == Options.maximumExecutionCountsBetweenCheckpointsForUpperTiers);
}

int main(void)
{
    testBytecodeIntrinsicRegistry();
    testSymbolTable();
    testUnlinkedCodeBlock();
    testCodeBlockAndLifecycle();
    testModuleCodeBlockSymbolTableIndex();
    testExecutionCounter();
    return 0;
}
