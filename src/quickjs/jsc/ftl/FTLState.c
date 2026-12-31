/// What one compile of FTL knows: procedure, code to be, exits. After ftl/FTLState.cpp of JavaScriptCore (two-clause BSD); its printing of the code is not here.
#include "FTLOSRExit.h"
#include "DFGPlan.h"
#include <string.h>

FTLState *FTLState_new(DFGGraph *graph)
{
    const DFGPlan *plan = DFGGraph_plan(graph);
    FTLState *s = Arena_allocate(graph->arena, sizeof *s);
    memset(s, 0, sizeof *s);
    s->graph = graph;
    DFGGraph_planState(graph)->ftlState = s;
    s->arena = graph->arena;
    FTLJITCode *code = s->jitCode = FTL_newZeroed(sizeof *code);
    code->common.vtable = &FTLJITCode_methods;
    code->common.refCount = 1;
    code->common.jitType = JITType_FTLJIT;
    code->dfgCommon = FTL_newZeroed(sizeof *code->dfgCommon);
    code->dfgCommon->isStillValid = true;
    code->entryBytecodeIndex = invalidBytecodeIndex;
    switch (plan->base.mode) {
    case JITCompilationMode_FTL: break;
    case JITCompilationMode_FTLForOSREntry:
        code->entryBytecodeIndex = plan->osrEntryBytecodeIndex;
        code->entryBuffer = VM_scratchBufferForSize(graph->vm, graph->profiledBlock->numCalleeLocals * sizeof(EncodedJSValue))->values;
        break;
    case InvalidCompilation:
    case JITCompilationMode_Baseline:
    case JITCompilationMode_DFG:
    case JITCompilationMode_UnlinkedDFG: FTL_REQUIRE(false);
    }
    s->proc = B3Procedure_new(s->arena);
    s->proc->needsUsedRegisters = true;
    AirCode_new(s->proc);
    B3Procedure_setOptLevel(s->proc, (uint8_t)Options.defaultB3OptLevel);
    s->proc->frontendData = graph;
    return s;
}

uint32_t FTLState_addUniqueCallSiteIndex(FTLState *s, CodeOrigin origin)
{
    Vector_append(s->arena, &s->codeOrigins, origin);
    return s->codeOrigins.size - 1;
}
/// CodeOriginPool::addCodeOrigin: the last one is asked, no other.
uint32_t FTLState_addCodeOrigin(FTLState *s, CodeOrigin origin)
{
    if (s->codeOrigins.size) {
        const CodeOrigin last = s->codeOrigins.data[s->codeOrigins.size - 1];
        if (last.inlineCallFrame == origin.inlineCallFrame && last.bytecodeIndex == origin.bytecodeIndex)
            return s->codeOrigins.size - 1;
    }
    return FTLState_addUniqueCallSiteIndex(s, origin);
}

void FTLState_nearCallThunk(FTLState *s, MacroAssembler *jit, const void *thunk)
{
    __typeof__(*s->thunkCalls.data) row = { MacroAssembler_nearCall(jit), thunk };
    Vector_append(s->arena, &s->thunkCalls, row);
}
void FTLState_jumpThunk(FTLState *s, MacroAssembler *jit, const void *thunk)
{
    __typeof__(*s->thunkJumps.data) row = { MacroAssembler_jump(jit), thunk };
    Vector_append(s->arena, &s->thunkJumps, row);
}
