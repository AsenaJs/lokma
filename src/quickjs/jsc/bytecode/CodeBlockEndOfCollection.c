/// The end of a collection for code. What the interpreter fills: predictions, dead structures and cells in the metadata, links to dead callees. After bytecode/CodeBlock.cpp (three-clause BSD),
/// reconcileOwnDataAtGCEnd() and reconcileWeakReferencesAtGCEnd(). And of machine code: caches, links, recorded statuses, and whether somebody ran it since the last time.
#include "CodeBlockWanted.h"
#include "CodeLife.h"
#include "InlineCacheInternals.h"
#include "speculation.h"
#include "OpcodesWithProfiles.h"
#include "heap.h"
#include "options.h"

void CodeBlock_updateValueProfilePredictionsAndCountLiveness(CodeBlock *code, uint32_t *numberOfLiveNonArgumentValueProfiles, uint32_t *numberOfSamplesInProfiles)
{
    const UnlinkedCodeBlock *u = code->unlinkedCode;
    uint32_t live = 0, samples = 0;
    for (uint32_t i = 0; code->argumentValueProfiles && i < u->numParameters; i++) {
        samples += ArgumentValueProfile_computeUpdatedPrediction(&code->argumentValueProfiles[i]) != SpecNone;
        if (!u->isBuiltinFunction)
            UnlinkedValueProfile_updateArgument(&u->valueProfiles[i], &code->argumentValueProfiles[i]);
    }
    *numberOfLiveNonArgumentValueProfiles = 0;
    *numberOfSamplesInProfiles = samples;
    if (!code->metadata)
        return;
    ValueProfile *behindTheLast = (ValueProfile *)(void *)MetadataTable_linkingData(code->metadata);
    for (uint32_t i = MetadataTable_numValueProfiles(code->metadata); i; i--) {
        live += ValueProfile_computeUpdatedPrediction(behindTheLast - i) != SpecNone;
        if (!u->isBuiltinFunction)
            UnlinkedValueProfile_update(&u->valueProfiles[u->numParameters + i - 1], behindTheLast - i);
    }
    *numberOfLiveNonArgumentValueProfiles = live;
    *numberOfSamplesInProfiles = samples + live;
    uint32_t count;
    OpCatch_Metadata *catches = MetadataTable_records(code->metadata, op_catch, &count);
    for (uint32_t i = 0; i < count; i++) {
        ValueProfileAndVirtualRegisterBuffer *buffer = atomic_load_explicit(&catches[i].buffer, memory_order_acquire);
        for (uint32_t k = 0; buffer && k < buffer->size; k++)
            ValueProfile_computeUpdatedPrediction(&buffer->data[k].profile);
    }
}

typedef struct ArrayProfileWalk { CodeBlock *code; uint32_t index; } ArrayProfileWalk;
static void updateArrayProfiles(ArrayProfileWalk *walk, OpcodeID op, size_t offset)
{
    CodeBlock *code = walk->code;
    uint32_t count;
    char *records = MetadataTable_records(code->metadata, op, &count);
    for (uint32_t i = 0; i < count; i++) {
        ArrayProfile *profile = (ArrayProfile *)(void *)(records + (size_t)i * opcodeTraits[op].metadataSize + offset);
        ArrayProfile_computeUpdatedPrediction(profile, code);
        if (!code->unlinkedCode->isBuiltinFunction)
            UnlinkedArrayProfile_update(&code->unlinkedCode->arrayProfiles[walk->index], profile);
        walk->index++;
    }
}
void CodeBlock_updateAllArrayProfilePredictions(CodeBlock *code)
{
    ArrayProfileWalk walk = { code, 0 };
    if (!code->metadata)
        return;
#define VISIT(op, Metadata, field) updateArrayProfiles(&walk, op_##op, offsetof(Metadata, field));
    FOR_EACH_OPCODE_WITH_ARRAY_PROFILE_IN(VISIT)
#undef VISIT
}

void CodeBlock_updatePredictionsConcurrently(CodeBlock *code)
{
    uint32_t live, samples;
    CodeBlock_updateValueProfilePredictionsAndCountLiveness(code, &live, &samples);
    CodeBlock_updateLazyValueProfilePredictions(code);
    CodeBlock_updateAllArrayProfilePredictions(code);
}
/// The profiles of births read the length of a butterfly: only on the program's thread, or while the world is stopped.
void CodeBlock_updateAllPredictions(CodeBlock *code)
{
    CodeBlock_updatePredictionsConcurrently(code);
    CodeBlock_updateAllArrayAllocationProfilePredictions(code);
}

static void reconcileToThis(CodeBlock *code)
{
    uint32_t count;
    OpToThis_Metadata *records = code->metadata ? MetadataTable_records(code->metadata, op_to_this, &count) : NULL;
    for (uint32_t i = 0; records && i < count; i++) {
        OpToThis_Metadata *m = &records[i];
        if (!m->cachedStructureID || Heap_isMarked(StructureID_decode(m->cachedStructureID)))
            continue;
        m->cachedStructureID = 0;
        m->toThisStatus = (uint8_t)ToThisStatus_merge((ToThisStatus)m->toThisStatus, ToThisClearedByGC);
    }
}

static void lookForDeadLink(void *found, CallLinkInfo *info) { *(bool *)found |= CallLinkInfo_hasDeadWeakReferenceAtGCEnd(info); }
/// The links that the interpreter and Baseline share lie in the metadata.
static bool callLinkInfosHaveDeadWeakReference(CodeBlock *code)
{
    bool found = false;
    if (JITCode_isBaselineCode(CodeBlock_jitType(code)) && code->metadata)
        MetadataTable_forEachCallLinkInfo(code->metadata, lookForDeadLink, &found);
    return found;
}
void CodeBlock_reconcileOwnDataAtGCEnd(VM *vm, CodeBlock *code)
{
    ASSERT(!code->ownDataReconciledAtGCEnd);
    if (JITCode_isBaselineCode(CodeBlock_jitType(code))) {
        CodeBlock_updateAllPredictions(code);
        CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(vm, code);
        CodeBlock_reconcileLLIntBirthsAndScopesAtGCEnd(vm, code);
        reconcileToThis(code);
    }
    code->callLinkInfosNeedReconciliationAtGCEnd = callLinkInfosHaveDeadWeakReference(code);
    code->jitInlineCachesNeedReconciliationAtGCEnd = CodeBlock_jitType(code) >= JITType_BaselineJIT;
    code->ownDataReconciledAtGCEnd = true;
}

static void reconcileLink(void *vm, CallLinkInfo *info) { CallLinkInfo_reconcileWeakReferencesAtGCEnd(vm, info); }
static void reconcileLinkOfOptimizedCode(void *vm, CallLinkInfoBase *base)
{
    switch ((CallSiteType)base->callSiteType) {
    case CallSiteType_CallLinkInfo:
        CallLinkInfo_reconcileWeakReferencesAtGCEnd(vm, (CallLinkInfo *)base);
        return;
    case CallSiteType_DirectCall:
        DirectCallLinkInfo_reconcileWeakReferencesAtGCEnd(vm, (DirectCallLinkInfo *)base);
        return;
    case CallSiteType_PolymorphicCallNode: case CallSiteType_CachedCall: case CallSiteType_MicrotaskCall:
        break;
    }
    __builtin_trap();
}
static void reconcileCache(void *code, PropertyInlineCache *cache) { PropertyInlineCache_reconcileWeakReferencesAtGCEnd(code, cache); }
static float count(const ExecutionCounter *c) { return c->totalCount + (float)c->counter; }

/// The text of code that ran since the last collection is young again.
static void updateActivity(CodeBlock *code)
{
    if (!VM_useUnlinkedCodeBlockJettisoning())
        return;
    float now = 0;
    bool alwaysActive = false;
    switch (CodeBlock_jitType(code)) {
    case JITType_None: case JITType_HostCallThunk:
        return;
    case JITType_InterpreterThunk:
        now = count(&code->unlinkedCode->llintExecuteCounter);
        break;
    case JITType_BaselineJIT:
        if (code->jitData)
            now = count(&((const BaselineJITData *)code->jitData)->executeCounter);
        break;
    case JITType_DFGJIT: case JITType_FTLJIT:
        alwaysActive = !code->jitCode->vtable->executionCount;
        if (!alwaysActive)
            now = code->jitCode->vtable->executionCount(code->jitCode, code);
        break;
    }
    if (alwaysActive || code->previousCounter < now)
        code->unlinkedCode->age = 0;
    code->previousCounter = now;
}

void CodeBlock_finalizeUnconditionally(VM *vm, CodeBlock *code, CollectionScope scope)
{
    (void)scope;
    ASSERT(code->ownDataReconciledAtGCEnd);
    code->ownDataReconciledAtGCEnd = false;
    JITType type = CodeBlock_jitType(code);
    if (code->callLinkInfosNeedReconciliationAtGCEnd && JITCode_isBaselineCode(type) && code->metadata)
        MetadataTable_forEachCallLinkInfo(code->metadata, reconcileLink, vm);
    if (code->jitInlineCachesNeedReconciliationAtGCEnd && type >= JITType_BaselineJIT) {
        const JITCodeMethods *methods = code->jitCode->vtable;
        if (JITCode_isOptimizingJIT(type) && methods->forEachCallLinkInfo)
            methods->forEachCallLinkInfo(code->jitCode, code, reconcileLinkOfOptimizedCode, vm);
        if (methods->forEachPropertyInlineCache)
            methods->forEachPropertyInlineCache(code->jitCode, code, reconcileCache, code);
        if (JITCode_isOptimizingJIT(type) && methods->reconcileWeakReferencesAtGCEnd)
            methods->reconcileWeakReferencesAtGCEnd(vm, code->jitCode, code);
    }
    updateActivity(code);
    code->callLinkInfosNeedReconciliationAtGCEnd = code->jitInlineCachesNeedReconciliationAtGCEnd = true;
    code->visitChildrenSkippedDueToOldAge = false;
}
