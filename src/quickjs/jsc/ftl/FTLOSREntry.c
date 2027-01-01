/// The way into the code of FTL in the middle of a loop that the code of DFG runs. After ftl/FTLOSREntry.cpp, ftl/FTLForOSREntryJITCode.h, JITCode::reconstruct of dfg/DFGJITCode.cpp and
/// ValueRecovery::recover of bytecode/ValueRecovery.cpp of JavaScriptCore (two-clause BSD).
///
/// The locals go into FTLJITCode.entryBuffer, out of which ExtractOSREntryLocal reads them; no collection can come between, so nobody marks the buffer.
#include "FTLGateCount.h"
#include "FTLOSRExit.h"
#include "DFGTierUp.h"
#include "AssemblyHelpers.h"
#include "dfg_codegen.h"
#include "executable.h"
#include "options.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { int52ShiftAmount = 12 };

static JSValue numberFromInt52(int64_t v) { return v == (int32_t)v ? JSValue_fromInt32((int32_t)v) : JSValue_fromDouble((double)v); }
/// jsNumber(double): an Int32 where it is one, and -0 is none.
static JSValue numberFromDouble(double d)
{
    if (d >= INT32_MIN && d <= INT32_MAX && d == (int32_t)d && !(d == 0 && signbit(d)))
        return JSValue_fromInt32((int32_t)d);
    return JSValue_fromDouble(d != d ? (double)NAN : d);
}
JSValue ValueRecovery_recover(const ValueRecovery *r, CallFrame *frame)
{
    switch ((ValueRecoveryTechnique)r->technique) {
    case DisplacedInJSStack:
    case CellDisplacedInJSStack:
    case BooleanDisplacedInJSStack: return *CallFrame_r(frame, r->source.virtualReg);
    case Int32DisplacedInJSStack: return JSValue_fromInt32((int32_t)*CallFrame_r(frame, r->source.virtualReg));
    case Int52DisplacedInJSStack: return numberFromInt52((int64_t)*CallFrame_r(frame, r->source.virtualReg) >> int52ShiftAmount);
    case StrictInt52DisplacedInJSStack: return numberFromInt52((int64_t)*CallFrame_r(frame, r->source.virtualReg));
    case DoubleDisplacedInJSStack: {
        double d;
        memcpy(&d, CallFrame_r(frame, r->source.virtualReg), sizeof d);
        return numberFromDouble(d);
    }
    case ValueRecovery_Constant: return r->source.constant;
    case InGPR:
    case UnboxedInt32InGPR:
    case UnboxedInt52InGPR:
    case UnboxedStrictInt52InGPR:
    case UnboxedCellInGPR:
    case InFPR:
    case UnboxedDoubleInFPR:
    case DirectArgumentsThatWereNotCreated:
    case ClonedArgumentsThatWereNotCreated:
    case DontKnow: break;
    }
    FTL_REQUIRE(!"a value at a loop lies in the frame or is a constant");
    return ValueEmpty;
}
static bool hasFormat(JSValue v, DFGFlushFormat format)
{
    switch (format) {
    case FlushedInt32: return JSValue_isInt32(v);
    case FlushedBoolean: return JSValue_isBoolean(v);
    case FlushedCell: return JSValue_isCellOrEmpty(v);
    case FlushedJSValue: return true;
    case DeadFlush:
    case FlushedInt52:
    case FlushedDouble:
    case ConflictingFlush: break;
    }
    FTL_REQUIRE(!"an argument is flushed as Int32, Boolean, Cell or JSValue");
    return false;
}

static void *enter(VM *vm, CallFrame *frame, CodeBlock *dfg, CodeBlock *entry, const FTLJITCode *entryCode, const ValueRecovery *recoveries, DFGOperandCounts counts)
{
    for (uint32_t argument = counts.arguments; argument--;) {
        const JSValue onStack = *CallFrame_r(frame, CallFrame_thisArgumentOffset + (int32_t)argument), reconstructed = ValueRecovery_recover(&recoveries[argument], frame);
        if (!hasFormat(reconstructed, (DFGFlushFormat)entryCode->argumentFlushFormats[argument]))
            return NULL;
        FTL_REQUIRE(!argument || onStack == reconstructed);
    }
    const JSValue reconstructedThis = ValueRecovery_recover(&recoveries[0], frame);
    FTL_REQUIRE(counts.locals == CodeBlock_baselineVersion(dfg)->numCalleeLocals);
    for (uint32_t local = counts.locals; local--;)
        entryCode->entryBuffer[local] = ValueRecovery_recover(&recoveries[counts.arguments + local], frame);

    const DFGCommonData *common = entryCode->dfgCommon;
    const uint32_t frameSize = common->frameRegisterCount > common->requiredRegisterCountForExit ? common->frameRegisterCount : common->requiredRegisterCountForExit;
    if ((uintptr_t)CallFrame_r(frame, -(int32_t)frameSize) <= (uintptr_t)VM_fields(vm)->softStackLimit) {
        if (Options.verboseOSR)
            fprintf(stderr, "    OSR failed because stack growth failed.\n");
        return NULL;
    }
    void *address = (void *)(uintptr_t)entryCode->common.entry.addressForCall;
    FTL_REQUIRE(address);
    FTLGate_loop();
    frame->codeBlock = entry;
    frame->thisArgument = reconstructedThis;
    return address;
}

void *FTL_prepareOSREntry(VM *vm, CallFrame *frame, CodeBlock *dfg, CodeBlock *entry, BytecodeIndex index, uint32_t streamIndex)
{
    DFGJITCode *dfgCode = (DFGJITCode *)(void *)dfg->jitCode;
    const FTLJITCode *entryCode = (const FTLJITCode *)(const void *)entry->jitCode;
    if (!entryCode->dfgCommon->isStillValid) {
        DFGJITCode_clearOSREntryBlockAndResetThresholds(dfgCode, dfg);
        return NULL;
    }
    if (Options.verboseOSR)
        fprintf(stderr, "FTL OSR from %p to %p at bc#%u\n", (void *)dfg, (void *)entry, BytecodeIndex_offset(index));
    if (index)
        dfg->ownerExecutable->didTryToEnterInLoop = true;
    if (index != entryCode->entryBytecodeIndex) {
        if (Options.verboseOSR)
            fprintf(stderr, "    OSR failed because we don't have an entrypoint for bc#%u; ours is for bc#%u\n", BytecodeIndex_offset(index), BytecodeIndex_offset(entryCode->entryBytecodeIndex));
        return NULL;
    }
    const CodeOrigin origin = { .inlineCallFrame = NULL, .bytecodeIndex = index };
    DFGOperandCounts counts;
    DFG_reconstruct(dfg, origin, streamIndex, NULL, &counts);
    ValueRecovery *recoveries = FTL_newZeroed((DFGOperandCounts_numberOfOperands(counts) + 1) * sizeof *recoveries);
    DFG_reconstruct(dfg, origin, streamIndex, recoveries, &counts);
    void *address = enter(vm, frame, dfg, entry, entryCode, recoveries, counts);
    free(recoveries);
    if (Options.verboseOSR && address)
        fprintf(stderr, "    Entry will succeed, going to address %p\n", address);
    return address;
}
