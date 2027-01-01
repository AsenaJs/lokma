/// The machine code of a place that calls, and links that are written into the code. After emitFastPathImpl and DirectCallLinkInfo of bytecode/CallLinkInfo.cpp, linkDirectCall of
/// bytecode/Repatch.cpp and BaselineJITRegisters::Call (two-clause BSD).
///
/// The callee stands in regT0, the link in regT2, and the target comes into regT5. Before a call the stack pointer lies at the CodeBlock of the new frame, at the entry of a tail call below the
/// return address.
#include "CallLinkWanted.h"
#include "CallLinks.h"
#include "LinkBuffer.h"

enum { calleeGPR = regT0, callLinkInfoGPR = regT2, callTargetGPR = regT5 };
#if defined(__x86_64__) || defined(_M_X64)
enum { codeBlockBeforeTailCall = 8 };
#else
enum { codeBlockBeforeTailCall = 0 };
#endif
static Address fieldOf(size_t offset) { return (Address){ callLinkInfoGPR, (int32_t)offset }; }
static Address calleeFrameCodeBlock(bool isTailCall) { return (Address){ stackPointerRegister, isTailCall ? codeBlockBeforeTailCall : 0 }; }

static void emitFastPath(MacroAssembler *jit, const CallLinkInfo *info, bool isTailCall, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque)
{
    JumpList found = { 0 };
    if (info)
        move_ir(jit, TrustedImm((int64_t)(uintptr_t)info), callLinkInfoGPR);
    loadPtr_mr(jit, fieldOf(offsetof(CallLinkInfo, monomorphicCallDestination)), callTargetGPR);
    bool before = MacroAssembler_beginDisallowScratch(jit);
    loadPtr_mr(jit, fieldOf(offsetof(CallLinkInfo, callee)), scratchRegister);
    JumpList_append(jit, &found, branchPtr_crr(jit, Equal, scratchRegister, calleeGPR));
    JumpList_append(jit, &found, branchTestPtr_cri(jit, NonZero, scratchRegister, TrustedImm(CallLinkInfo_polymorphicCalleeMask)));
    MacroAssembler_endScratchScope(jit, before);
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)LLInt_thunk(LLIntThunk_defaultCall)), callTargetGPR);
    JumpList_link(jit, &found);
    if (isTailCall)
        prepareForTailCall(jit, opaque);
    loadPtr_mr(jit, fieldOf(offsetof(CallLinkInfo, codeBlock)), scratchRegister);
    storePtr_rm(jit, scratchRegister, calleeFrameCodeBlock(isTailCall));
    if (isTailCall)
        farJump_r(jit, callTargetGPR);
    else
        call_r(jit, callTargetGPR);
}
void CallLinkInfo_emitDataICFastPath(MacroAssembler *jit) { emitFastPath(jit, NULL, false, NULL, NULL); }
void CallLinkInfo_emitTailCallDataICFastPath(MacroAssembler *jit, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque) { emitFastPath(jit, NULL, true, prepareForTailCall, opaque); }
void OptimizingCallLinkInfo_emitFastPath(CallLinkInfo *info, MacroAssembler *jit)
{
    ASSERT(info->isOptimizing && CallLinkInfoBase_callModeFor((CallType)info->callType) != CallMode_Tail);
    emitFastPath(jit, info, false, NULL, NULL);
}
void OptimizingCallLinkInfo_emitTailCallFastPath(CallLinkInfo *info, MacroAssembler *jit, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque)
{
    ASSERT(info->isOptimizing && CallLinkInfoBase_callModeFor((CallType)info->callType) == CallMode_Tail);
    emitFastPath(jit, info, true, prepareForTailCall, opaque);
}

static bool isTailCall(const DirectCallLinkInfo *info) { return CallLinkInfoBase_callModeFor((CallType)info->callType) == CallMode_Tail; }
static void leaveList(DirectCallLinkInfo *info)
{
    if (SentinelNode_isOnList(&info->base.node))
        SentinelNode_remove(&info->base.node);
}
static void clearTarget(DirectCallLinkInfo *info)
{
    info->target = NULL;
    info->codeBlock = NULL;
}
typedef struct DirectCallLabels { DirectCallLinkInfo *info; Label fastPathStart; DataLabelPtr codeBlockStore; Call call; } DirectCallLabels;
static void didLink(LinkBuffer *linkBuffer, void *data)
{
    const DirectCallLabels *labels = data;
    DirectCallLinkInfo *info = labels->info;
    if (isTailCall(info))
        info->fastPathStart = LinkBuffer_locationOf(linkBuffer, labels->fastPathStart);
    info->codeBlockLocation = LinkBuffer_locationOf(linkBuffer, labels->codeBlockStore);
    info->callLocation = LinkBuffer_locationOf(linkBuffer, labels->call);
}
void DirectCallLinkInfo_emitFastPath(DirectCallLinkInfo *info, MacroAssembler *jit, JumpList *slowPath, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque)
{
    DirectCallLabels labels = { .info = info };
    bool isTail = isTailCall(info);
    if (info->useDataIC) {
        move_ir(jit, TrustedImm((int64_t)(uintptr_t)info), callLinkInfoGPR);
        JumpList_append(jit, slowPath, branchTestPtr_cmi(jit, Zero, fieldOf(offsetof(DirectCallLinkInfo, target)), TrustedImm(-1)));
        if (isTail)
            prepareForTailCall(jit, opaque);
        loadPtr_mr(jit, fieldOf(offsetof(DirectCallLinkInfo, codeBlock)), scratchRegister);
        storePtr_rm(jit, scratchRegister, calleeFrameCodeBlock(isTail));
        if (isTail)
            farJump_m(jit, fieldOf(offsetof(DirectCallLinkInfo, target)));
        else
            call_m(jit, fieldOf(offsetof(DirectCallLinkInfo, target)));
        return;
    }
    if (isTail) {
        labels.fastPathStart = MacroAssembler_label(jit);
        emitNops(jit, MacroAssembler_patchableJumpSize());
        prepareForTailCall(jit, opaque);
    }
    labels.codeBlockStore = MacroAssembler_moveWithPatch(jit, 0, scratchRegister);
    storePtr_rm(jit, scratchRegister, calleeFrameCodeBlock(isTail));
    labels.call = isTail ? MacroAssembler_nearTailCall(jit) : MacroAssembler_nearCall(jit);
    MacroAssembler_addLinkTask(jit, didLink, &labels, sizeof labels);
}
static void goToSlowPath(DirectCallLinkInfo *info)
{
    ASSERT(info->callLocation && info->codeBlockLocation);
    if (!isTailCall(info)) {
        MacroAssembler_repatchNearCall(info->callLocation, info->slowPathStart);
        return;
    }
    if (!info->fastPathStart)
        __builtin_trap();
    MacroAssembler_replaceWithJump(info->fastPathStart, info->slowPathStart);
}
void DirectCallLinkInfo_reset(DirectCallLinkInfo *info)
{
    leaveList(info);
    if (!info->useDataIC)
        goToSlowPath(info);
    clearTarget(info);
}
void DirectCallLinkInfo_unlinkWithoutRepatching(DirectCallLinkInfo *info)
{
    leaveList(info);
    clearTarget(info);
}
void DirectCallLinkInfo_setCallTarget(DirectCallLinkInfo *info, CodeBlock *codeBlock, const void *target)
{
    info->codeBlock = codeBlock;
    info->target = target;
    if (info->useDataIC)
        return;
    if (isTailCall(info)) {
        if (!info->fastPathStart)
            __builtin_trap();
        MacroAssembler_replaceWithNops(info->fastPathStart, MacroAssembler_patchableJumpSize());
    }
    MacroAssembler_repatchNearCall(info->callLocation, target);
    MacroAssembler_repatchPointer(info->codeBlockLocation, (uintptr_t)codeBlock);
}
void DirectCallLinkInfo_unlinkOrUpgrade(VM *vm, DirectCallLinkInfo *info, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    leaveList(info);
    if (!info->target)
        return;
    ASSERT(info->owner);
    if (VM_heap(vm)->isCollecting && !Heap_isMarked(info->owner))
        clearTarget(info);
    else if (info->codeBlock && newCodeBlock && oldCodeBlock == info->codeBlock) {
        DirectCallLinkInfo_setCallTarget(info, newCodeBlock, CallLinkInfo_addressForCall(newCodeBlock, CallLinkInfo_arityCheckOf(oldCodeBlock, info->target)));
        CodeBlock_linkIncomingCall(newCodeBlock, NULL, &info->base);
    } else
        DirectCallLinkInfo_reset(info);
}
bool DirectCallLinkInfo_hasDeadWeakReferenceAtGCEnd(const DirectCallLinkInfo *info) { return info->codeBlock && !Heap_isMarked(info->codeBlock); }
void DirectCallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, DirectCallLinkInfo *info)
{
    if (DirectCallLinkInfo_hasDeadWeakReferenceAtGCEnd(info))
        DirectCallLinkInfo_unlinkOrUpgrade(vm, info, NULL, NULL);
}

/// The code that the callee has now, and where it is entered. NULL: none, or it is the code whose better version calls here.
static CodeBlock *retrieveCodeBlock(const DirectCallLinkInfo *info, const void **target)
{
    FunctionExecutable *executable = (FunctionExecutable *)(void *)info->executable;
    CodeBlock *codeBlock = FunctionExecutable_codeBlockFor(executable, CallLinkInfo_specializationKindFor((CallType)info->callType)), *owner = (CodeBlock *)(void *)info->owner;
    *target = NULL;
    if (!codeBlock || !owner || owner->alternative == codeBlock)
        return NULL;
    Lock_lock(&codeBlock->lock);
    if (codeBlock->jitCode)
        *target = CallLinkInfo_addressForCall(codeBlock, info->maxArgumentCountIncludingThis < codeBlock->numParameters ? MustCheckArity : ArityCheckNotRequired);
    Lock_unlock(&codeBlock->lock);
    return codeBlock;
}
void DirectCallLinkInfo_repatchSpeculatively(DirectCallLinkInfo *info)
{
    const void *target;
    CodeBlock *codeBlock = NULL;
    if (info->executable->type == NativeExecutableType) {
        const NativeExecutable *native = (const NativeExecutable *)(const void *)info->executable;
        target = CallLinkInfo_specializationKindFor((CallType)info->callType) == CodeForCall ? native->jitCodeForCallWithArityCheck : native->jitCodeForConstructWithArityCheck;
    } else if (info->executable->type == FunctionExecutableType)
        codeBlock = retrieveCodeBlock(info, &target);
    else
        target = NULL;
    if (target)
        DirectCallLinkInfo_setCallTarget(info, codeBlock, target);
    else if (!info->useDataIC)
        goToSlowPath(info);
}
void DirectCallLinkInfo_validateSpeculativeRepatchOnMainThread(DirectCallLinkInfo *info)
{
    if (info->executable->type != FunctionExecutableType)
        return;
    const void *target;
    CodeBlock *codeBlock = retrieveCodeBlock(info, &target);
    if (info->codeBlock != codeBlock || info->target != target) {
        if (codeBlock && target)
            DirectCallLinkInfo_setCallTarget(info, codeBlock, target);
        else
            DirectCallLinkInfo_reset(info);
    }
    if (info->codeBlock)
        CodeBlock_linkIncomingCall(info->codeBlock, info->owner, &info->base);
}
void linkDirectCall(DirectCallLinkInfo *info, CodeBlock *calleeCodeBlock, const void *target)
{
    DirectCallLinkInfo_setCallTarget(info, calleeCodeBlock, target);
    if (calleeCodeBlock)
        CodeBlock_linkIncomingCall(calleeCodeBlock, info->owner, &info->base);
}
