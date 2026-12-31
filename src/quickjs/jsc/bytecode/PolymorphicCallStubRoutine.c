/// The callees of a place that knows several, their counts, and how a place comes to have them. After jit/PolymorphicCallStubRoutine.cpp and linkPolymorphicCall of bytecode/Repatch.cpp (two-clause
/// BSD). The search through the slots is a thunk: ThunkGenerators.c (the thunks of calls), or LLIntStubs.c without a JIT.
#include "CallLinkWanted.h"
#include "CallLinks.h"
#include <stdlib.h>

static PolymorphicCallStubRoutine *ownerOf(PolymorphicCallNode *node) { return (PolymorphicCallStubRoutine *)(void *)(node - node->index + node->totalSize); }

/// The place of the callee is still good when only the code is new. False: the node stands in a list again, or the slot belongs to other code.
static bool upgradeIfPossible(PolymorphicCallStubRoutine *stub, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock, uint8_t index)
{
    PolymorphicCallNode *node = PolymorphicCallStubRoutine_node(stub, index);
    CallSlot *slot = &stub->slots[index];
    if (SentinelNode_isOnList(&node->base.node) || slot->codeBlock != oldCodeBlock)
        return false;
    slot->target = CallLinkInfo_addressForCall(newCodeBlock, (ArityCheckMode)slot->arityCheckMode);
    slot->codeBlock = newCodeBlock;
    CodeBlock_linkIncomingCall(newCodeBlock, NULL, &node->base);
    return true;
}
/// The node leaves the list first: the link may let go of the routine that it lies in.
void PolymorphicCallNode_unlinkOrUpgrade(VM *vm, PolymorphicCallNode *node, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock)
{
    if (SentinelNode_isOnList(&node->base.node))
        SentinelNode_remove(&node->base.node);
    if (node->cleared)
        return;
    PolymorphicCallStubRoutine *stub = ownerOf(node);
    if (newCodeBlock && upgradeIfPossible(stub, oldCodeBlock, newCodeBlock, node->index))
        return;
    node->cleared = true;
    CallLinkInfo_unlinkOrUpgrade(vm, &stub->callLinkInfo->base, oldCodeBlock, newCodeBlock);
}

PolymorphicCallStubRoutine *PolymorphicCallStubRoutine_create(VM *vm, JSCell *owner, CallLinkInfo *info, const CallSlot *slots, uint32_t slotCount, bool notUsingCounting, bool isClosureCall)
{
    size_t front = slotCount * sizeof(PolymorphicCallNode);
    char *memory = calloc(1, front + sizeof(PolymorphicCallStubRoutine) + (slotCount + 1) * sizeof(CallSlot));
    if (!memory)
        crashBecauseMemoryIsExhausted("the callees of a call");
    PolymorphicCallStubRoutine *stub = (PolymorphicCallStubRoutine *)(void *)(memory + front);
    stub->base.refCount = 1;
    stub->base.type = JITStubRoutineType_PolymorphicCallStubRoutine;
    stub->base.isCodeImmutable = true;
    stub->base.owner = owner;
    stub->nodeCount = slotCount;
    stub->notUsingCounting = notUsingCounting;
    stub->isClosureCall = isClosureCall;
    stub->callLinkInfo = info;
    for (uint32_t i = 0; i < slotCount; i++) {
        PolymorphicCallNode *node = PolymorphicCallStubRoutine_node(stub, i);
        stub->slots[i] = slots[i];
        *node = (PolymorphicCallNode){ .base.callSiteType = CallSiteType_PolymorphicCallNode, .index = (uint8_t)i, .totalSize = (uint8_t)slotCount };
        if (slots[i].codeBlock)
            CodeBlock_linkIncomingCall(slots[i].codeBlock, owner, &node->base);
        Heap_writeBarrier(vm, owner, JSValue_fromCell(slots[i].calleeOrExecutable));
    }
    atomic_thread_fence(memory_order_release);
    stub->base.isGCAware = true;
    JITStubRoutineSet_add(vm, &stub->base);
    return stub;
}
void PolymorphicCallStubRoutine_destroy(PolymorphicCallStubRoutine *stub)
{
    PolymorphicCallStubRoutine_unlinkForcefully(stub);
    free(PolymorphicCallStubRoutine_node(stub, 0));
}
void PolymorphicCallStubRoutine_unlinkForcefully(PolymorphicCallStubRoutine *stub)
{
    for (uint32_t i = 0; i < stub->nodeCount; i++) {
        PolymorphicCallNode *node = PolymorphicCallStubRoutine_node(stub, i);
        node->cleared = true;
        if (SentinelNode_isOnList(&node->base.node))
            SentinelNode_remove(&node->base.node);
    }
}
bool PolymorphicCallStubRoutine_reconcileWeakReferencesAtGCEnd(PolymorphicCallStubRoutine *stub)
{
    bool isStillLive = true;
    for (uint32_t i = 0; i < stub->nodeCount; i++) {
        CallSlot *slot = &stub->slots[i];
        if (slot->calleeOrExecutable && Heap_isMarked(slot->calleeOrExecutable))
            continue;
        *slot = (CallSlot){ .arityCheckMode = MustCheckArity };
        isStillLive = false;
    }
    return isStillLive;
}
bool PolymorphicCallStubRoutine_hasDeadWeakReferenceAtGCEnd(const PolymorphicCallStubRoutine *stub)
{
    for (uint32_t i = 0; i < stub->nodeCount; i++) {
        if (!stub->slots[i].calleeOrExecutable || !Heap_isMarked(stub->slots[i].calleeOrExecutable))
            return true;
    }
    return false;
}
uint32_t PolymorphicCallStubRoutine_edges(const PolymorphicCallStubRoutine *stub, CallEdge edges[maxPolymorphicCallVariantListSize])
{
    for (uint32_t i = 0; i < stub->nodeCount; i++)
        edges[i] = (CallEdge){ { stub->slots[i].calleeOrExecutable }, __atomic_load_n(&stub->slots[i].count, __ATOMIC_RELAXED) };
    return stub->nodeCount;
}

typedef struct CallVariantList { CallVariant variants[maxPolymorphicCallVariantListSize + 1]; uint32_t size; } CallVariantList;
static void append(CallVariantList *list, CallVariant variant)
{
    if (list->size > maxPolymorphicCallVariantListSize)
        __builtin_trap();
    list->variants[list->size++] = variant;
}
/// Adds the callee, or takes the closure of the same text that is there for the text alone.
static CallVariantList variantListWithVariant(const CallVariantList *list, CallVariant added)
{
    CallVariantList result = { .size = 0 };
    for (uint32_t i = 0; i < list->size; i++) {
        CallVariant variant = list->variants[i];
        if (added.callee) {
            if (variant.callee == added.callee)
                added.callee = NULL;
            else if (CallVariant_despecifiedClosure(variant).callee == CallVariant_despecifiedClosure(added).callee) {
                variant = CallVariant_despecifiedClosure(variant);
                added.callee = NULL;
            }
        }
        append(&result, variant);
    }
    if (added.callee)
        append(&result, added);
    for (uint32_t i = 0; ASSERT_ENABLED && i < result.size; i++) {
        for (uint32_t k = i + 1; k < result.size; k++)
            ASSERT(result.variants[i].callee != result.variants[k].callee);
    }
    return result;
}
static CallVariantList despecifiedVariantList(const CallVariantList *list)
{
    CallVariantList result = { .size = 0 };
    for (uint32_t i = 0; i < list->size; i++)
        result = variantListWithVariant(&result, CallVariant_despecifiedClosure(list->variants[i]));
    return result;
}

static const void *polymorphicThunkFor(VM *vm, bool notUsingCounting, bool isClosureCall)
{
    if (!Options.useJIT)
        return LLInt_thunk(isClosureCall ? LLIntThunk_polymorphicClosureCall : LLIntThunk_polymorphicCall);
    if (notUsingCounting)
        return JITThunks_get(vm, isClosureCall ? ThunkID_PolymorphicTopTierThunkForClosure : ThunkID_PolymorphicTopTierThunk);
    return JITThunks_get(vm, isClosureCall ? ThunkID_PolymorphicThunkForClosure : ThunkID_PolymorphicThunk);
}
static void linkPolymorphicCallWithoutCollecting(VM *vm, CodeBlock *owner, const CallFrame *calleeFrame, CallLinkInfo *info, CallVariant newVariant)
{
    if (!newVariant.callee || Options.forceICFailure) {
        CallLinkInfo_setVirtualCall(vm, info);
        return;
    }
    bool isClosureCall = false, isTopTier = CodeBlock_jitType(owner) == JITType_FTLJIT;
    CallVariantList list = { .size = 0 };
    if (info->stub) {
        isClosureCall = info->stub->isClosureCall;
        for (uint32_t i = 0; i < info->stub->nodeCount; i++)
            append(&list, (CallVariant){ info->stub->slots[i].calleeOrExecutable });
    } else if (info->callee) {
        ASSERT(!(info->callee & CallLinkInfo_polymorphicCalleeMask));
        append(&list, (CallVariant){ (JSCell *)info->callee });
    }
    list = variantListWithVariant(&list, newVariant);
    for (uint32_t i = 0; i < list.size && !isClosureCall; i++) {
        if (CallVariant_isClosureCall(list.variants[i])) {
            list = despecifiedVariantList(&list);
            isClosureCall = true;
        }
    }
    if (isClosureCall)
        __atomic_store_n(&info->hasSeenClosure, true, __ATOMIC_RELAXED);
    uint32_t limit = isTopTier ? Options.maxPolymorphicCallVariantListSizeForTopTier : Options.maxPolymorphicCallVariantListSize;
    if (list.size > limit || list.size > maxPolymorphicCallVariantListSize) {
        CallLinkInfo_setVirtualCall(vm, info);
        return;
    }
    CallSlot slots[maxPolymorphicCallVariantListSize];
    uint32_t slotCount = 0;
    for (uint32_t i = 0; i < list.size; i++) {
        CallVariant variant = list.variants[i];
        JSCell *executable = CallVariant_executable(variant), *caseValue = isClosureCall ? executable : &CallVariant_function(variant)->object.cell;
        CodeBlock *codeBlock = NULL;
        ArityCheckMode arity = ArityCheckNotRequired;
        if (!executable)
            __builtin_trap();
        if (executable->type != NativeExecutableType) {
            codeBlock = ((FunctionExecutable *)(void *)executable)->codeBlockForCall;
            if (!codeBlock) {
                CallLinkInfo_setVirtualCall(vm, info);
                return;
            }
            if (calleeFrame->argumentCountIncludingThis < codeBlock->numParameters || CallLinkInfo_isVarargsCallType((CallType)info->callType))
                arity = MustCheckArity;
        }
        slots[slotCount] = (CallSlot){ .calleeOrExecutable = caseValue, .index = (uint8_t)slotCount, .arityCheckMode = (uint8_t)arity, .codeBlock = codeBlock,
            .target = Executable_entrypointFor(executable, CodeForCall, arity == MustCheckArity) };
        slotCount++;
    }
    bool notUsingCounting = isTopTier || !slotCount;
    PolymorphicCallStubRoutine *stub = PolymorphicCallStubRoutine_create(vm, &owner->cell, info, slots, slotCount, notUsingCounting, isClosureCall);
    CallLinkInfo_setStub(vm, info, stub, polymorphicThunkFor(vm, notUsingCounting, isClosureCall));
}
void linkPolymorphicCall(CallFrame *calleeFrame, CallLinkInfo *info, CallVariant newVariant)
{
    CodeBlock *owner = info->owner ? (CodeBlock *)(void *)info->owner : calleeFrame->callerFrame->codeBlock;
    VM *vm = owner->vm;
    Heap_incrementDeferralDepth(vm);
    linkPolymorphicCallWithoutCollecting(vm, owner, calleeFrame, info, newVariant);
    Heap_decrementDeferralDepth(vm);
}
