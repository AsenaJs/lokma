/// The memory of the code gets its content, and what the program will ask of it leaves the arena of the plan. After ftl/FTLLink.cpp and FTLJITFinalizer.cpp of JavaScriptCore (two-clause BSD).
#include "FTLOSRExit.h"
#include "DFGPlan.h"
#include "B3Lowering.h"
#include <stdlib.h>
#include <string.h>

/// OpaqueByproducts: the tables and constants of B3 that the code reads.
typedef struct FTLByproducts { uint32_t count; void *sections[]; } FTLByproducts;
void FTLByproducts_destroy(void *byproducts)
{
    FTLByproducts *b = byproducts;
    if (!b)
        return;
    for (uint32_t i = 0; i < b->count; i++)
        B3DataSection_destroy(b->sections[i]);
    free(b);
}

/// The end of a compile that gave no code, State::~State there. The plan calls it once, on the thread of the runtime; nothing to do behind FTL_link().
void FTLState_abandon(VM *vm, FTLState *s)
{
    if (s->jitCode->common.code)
        return;
    B3Procedure_destroyDataSections(s->proc);
    s->jitCode->common.vtable->destroy(vm, &s->jitCode->common);
}

bool FTL_link(FTLState *s)
{
    DFGGraph *g = s->graph;
    FTLJITCode *code = s->jitCode;
    DFGCommonData *common = code->dfgCommon;
    common->requiredRegisterCountForExit = DFGGraph_requiredRegisterCountForExit(g);
    common->codeOriginCount = s->codeOrigins.size;
    if (s->codeOrigins.size) {
        common->codeOrigins = FTL_newZeroed(s->codeOrigins.size * sizeof *common->codeOrigins);
        memcpy(common->codeOrigins, s->codeOrigins.data, s->codeOrigins.size * sizeof *common->codeOrigins);
    }
    common->jumpReplacementCount = s->jumpReplacements.size;
    if (s->jumpReplacements.size)
        common->jumpReplacements = FTL_newZeroed(s->jumpReplacements.size * sizeof *common->jumpReplacements);
    Vector_for(&s->jumpReplacements, i) {
        common->jumpReplacements[i].source = LinkBuffer_locationOf(s->link, s->jumpReplacements.data[i].from);
        common->jumpReplacements[i].destination = LinkBuffer_locationOf(s->link, s->jumpReplacements.data[i].to);
    }
    code->common.code = LinkBuffer_finalizeCode(s->link, "FTL B3 code");
    if (!code->common.code) {
        s->allocationFailed = true;
        return false;
    }
    if (g->concatKeyAtomStringCaches.size) {
        common->concatKeyAtomStringCaches = FTL_newZeroed(g->concatKeyAtomStringCaches.size * sizeof *common->concatKeyAtomStringCaches);
        memcpy(common->concatKeyAtomStringCaches, g->concatKeyAtomStringCaches.data, g->concatKeyAtomStringCaches.size * sizeof *common->concatKeyAtomStringCaches);
        common->concatKeyAtomStringCacheCount = g->concatKeyAtomStringCaches.size;
        g->concatKeyAtomStringCaches.size = 0;
    }
    for (uint32_t i = 0; i < common->directCallLinkInfoCount; i++)
        DirectCallLinkInfo_repatchSpeculatively(common->directCallLinkInfos[i]);
    if (s->proc->dataSections.size) {
        FTLByproducts *kept = FTL_newZeroed(sizeof *kept + s->proc->dataSections.size * sizeof *kept->sections);
        kept->count = s->proc->dataSections.size;
        memcpy(kept->sections, s->proc->dataSections.data, kept->count * sizeof *kept->sections);
        s->proc->dataSections.size = 0;
        code->B3_byproducts = kept;
    }
    code->size = code->common.code->size;
    FTLJITCode_encodeOSRExits(code, s);
    FTLJITCode_takeDescriptors(code, s);
    return true;
}

bool FTL_finalize(FTLState *s, CodeBlock *codeBlock)
{
    Lock_lock(&codeBlock->lock);
    codeBlock->jitCode = &s->jitCode->common;
    Lock_unlock(&codeBlock->lock);
    return true;
}
