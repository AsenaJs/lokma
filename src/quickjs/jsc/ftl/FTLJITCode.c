/// The finished code of FTL: what CodeBlock, the unwinder and the collector ask of it. After ftl/FTLJITCode.cpp and FTLForOSREntryJITCode.cpp of JavaScriptCore (two-clause BSD).
#include "FTLExceptionTarget.h"
#include "FTLOSRExit.h"
#include "DFGPlan.h"

static FTLJITCode *ftl(const JITCode *c) { return (FTLJITCode *)(void *)(uintptr_t)c; }

static void destroy(VM *vm, JITCode *base)
{
    FTLJITCode *c = ftl(base);
    for (uint32_t i = 0; i < c->osrExitStubCount; i++)
        ExecutableMemoryHandle_deref(vm, c->osrExitStubs[i].code);
    free(c->osrExitStubs);
    if (base->code)
        ExecutableMemoryHandle_deref(vm, base->code);
    FTLJITCode_freeDescriptors(c);
    DFGCommonData_destroy(vm, c->dfgCommon);
    free(c->dfgCommon);
    free(c->calleeSaves);
    free(c->argumentFlushFormats);
    void FTLByproducts_destroy(void *byproducts);
    FTLByproducts_destroy(c->B3_byproducts);
    FTLJITCode_destroyLazySlowPaths(vm, c);
    free(c);
}
static RegisterSet liveRegistersAtHandler(JITCode *base, CodeBlock *codeBlock, CallSiteIndex index)
{
    (void)codeBlock;
    const FTLJITCode *c = ftl(base);
    RegisterSet live = { 0 };
    for (uint32_t i = 0; i < c->exceptionHandlerExitCount; i++) {
        if (c->exceptionHandlerExits[i].callSite != index)
            continue;
        const uint32_t offset = c->exceptionHandlerExits[i].offset, count = FTLJITCode_valueReps(c, offset, NULL);
        B3ValueRep *reps = FTL_newZeroed((count + 1) * sizeof *reps);
        FTLJITCode_valueReps(c, offset, reps);
        live = B3ValueRep_usedRegistersOfList(reps, count, false);
        free(reps);
        break;
    }
    return live;
}
static CodeOrigin findPC(JITCode *base, CodeBlock *codeBlock, const void *pc)
{
    (void)codeBlock;
    const FTLJITCode *c = ftl(base);
    for (uint32_t i = 0; i < c->osrExitStubCount; i++) {
        const ExecutableMemoryHandle *h = c->osrExitStubs[i].code;
        if ((const uint8_t *)pc >= h->start && (const uint8_t *)pc < h->start + h->size)
            return FTLJITCode_osrExit(c, c->osrExitStubs[i].exitIndex).codeOriginForExitProfile;
    }
    return (CodeOrigin){ NULL, invalidBytecodeIndex };
}
static void forEachPropertyInlineCache(JITCode *base, CodeBlock *codeBlock, void (*each)(void *opaque, PropertyInlineCache *cache), void *opaque)
{
    (void)codeBlock;
    const DFGCommonData *common = ftl(base)->dfgCommon;
    for (uint32_t i = 0; i < common->repatchingPropertyInlineCacheCount; i++)
        each(opaque, &common->repatchingPropertyInlineCaches[i]->base);
}
static void forEachCallLinkInfo(JITCode *base, CodeBlock *codeBlock, void (*each)(void *opaque, CallLinkInfoBase *info), void *opaque)
{
    (void)codeBlock;
    const DFGCommonData *common = ftl(base)->dfgCommon;
    for (uint32_t i = 0; i < common->callLinkInfoCount; i++)
        each(opaque, &common->callLinkInfos[i]->base);
    for (uint32_t i = 0; i < common->directCallLinkInfoCount; i++)
        each(opaque, &common->directCallLinkInfos[i]->base);
}
static bool invalidate(JITCode *base, CodeBlock *codeBlock) { return (void)codeBlock, DFGCommonData_invalidateLinkedCode(ftl(base)->dfgCommon); }
static void forEachTakenExit(JITCode *base, CodeBlock *codeBlock, void (*each)(void *opaque, const struct OSRExitBase *exit), void *opaque)
{
    (void)codeBlock;
    const FTLJITCode *c = ftl(base);
    for (uint32_t i = 0; i < c->osrExitStubCount; i++) {
        const FTLOSRExit e = FTLJITCode_osrExit(c, c->osrExitStubs[i].exitIndex);
        const OSRExitBase exit = { .kind = (uint8_t)e.kind, .wasHoisted = e.wasHoisted, .codeOrigin = e.codeOrigin, .codeOriginForExitProfile = e.codeOriginForExitProfile, .dfgNodeIndex = e.dfgNodeIndex };
        each(opaque, &exit);
    }
}
static CodeOrigin codeOriginFor(JITCode *base, CallSiteIndex index)
{
    const DFGCommonData *common = ftl(base)->dfgCommon;
    FTL_REQUIRE(index < common->codeOriginCount);
    return common->codeOrigins[index];
}
static bool hasDeadWeakReference(JITCode *base) { return DFGCommonData_hasDeadWeakReference(ftl(base)->dfgCommon); }
static void propagateTransitions(JITCode *base, SlotVisitor *v) { DFGCommonData_propagateTransitions(ftl(base)->dfgCommon, v); }
static void visitChildren(JITCode *base, CodeBlock *codeBlock, SlotVisitor *v) { (void)codeBlock, DFGCommonData_visitChildren(ftl(base)->dfgCommon, v); }
static size_t sizeInBytes(const JITCode *base)
{
    const FTLJITCode *c = ftl(base);
    size_t bytes = sizeof *c + sizeof *c->dfgCommon + c->size + c->osrExitBytes + c->osrExitConstantCount * sizeof(JSValue) + c->osrExitDescriptorCount * sizeof *c->osrExitDescriptors;
    for (uint32_t i = 0; i < c->osrExitDescriptorCount; i++)
        bytes += c->osrExitDescriptors[i].values.size;
    return bytes;
}
static void clearWatchpoints(JITCode *base, CodeBlock *codeBlock) { (void)codeBlock, DFGCommonData_clearWatchpoints(ftl(base)->dfgCommon); }
static void reconcileWeakReferencesAtGCEnd(VM *vm, JITCode *base, CodeBlock *codeBlock)
{
    (void)vm, (void)codeBlock;
    if (ftl(base)->dfgCommon->recordedStatuses)
        RecordedStatuses_reconcileWeakReferences(ftl(base)->dfgCommon->recordedStatuses);
}

const JITCodeMethods FTLJITCode_methods = {
    .destroy = destroy,
    .liveRegistersToPreserveAtExceptionHandlingCallSite = liveRegistersAtHandler,
    .findPC = findPC,
    .forEachPropertyInlineCache = forEachPropertyInlineCache,
    .forEachCallLinkInfo = forEachCallLinkInfo,
    .invalidate = invalidate,
    .forEachTakenExit = forEachTakenExit,
    .codeOriginFor = codeOriginFor,
    .hasDeadWeakReference = hasDeadWeakReference,
    .propagateTransitions = propagateTransitions,
    .visitChildren = visitChildren,
    .sizeInBytes = sizeInBytes,
    .clearWatchpoints = clearWatchpoints,
    .reconcileWeakReferencesAtGCEnd = reconcileWeakReferencesAtGCEnd,
};
