/// What a compiler learns about a place that calls: which callees, and whether others may come. After bytecode/CallLinkStatus.cpp and ExitFlag.h (two-clause BSD).
///
/// The lock that is held belongs to the CodeBlock with the link, but the link may be cleared by the code of its callee, whose lock is another one. So each field is read once, as a whole. What it
/// points at stays: links die only in a collection, and a collection waits for the compiler threads.
#include "CallLinkWanted.h"
#include "HeapInternals.h"

static CallLinkStatus takesSlowPath(void) { return (CallLinkStatus){ .couldTakeSlowPath = true }; }
CallLinkStatus CallLinkStatus_forVariant(CallVariant variant) { return (CallLinkStatus){ .variants = { variant }, .variantCount = 1 }; }
CallLinkStatus CallLinkStatus_forConstant(JSValue callee) { return JSValue_isCell(callee) && callee != ValueEmpty ? CallLinkStatus_forVariant((CallVariant){ JSValue_asCell(callee) }) : takesSlowPath(); }

/// The most frequent first. As the number of slots is at most eight, an insertion; equal counts keep their order.
static void sortEdges(CallEdge *edges, uint32_t count)
{
    for (uint32_t i = 1; i < count; i++) {
        CallEdge edge = edges[i];
        uint32_t at = i;
        for (; at && edges[at - 1].count < edge.count; at--)
            edges[at] = edges[at - 1];
        edges[at] = edge;
    }
}
static CallLinkStatus computeFromCallLinkInfo(const CallLinkInfo *info)
{
    if (__atomic_load_n(&info->clearedByGC, __ATOMIC_RELAXED) || __atomic_load_n(&info->clearedByVirtual, __ATOMIC_RELAXED))
        return takesSlowPath();
    const PolymorphicCallStubRoutine *stub = __atomic_load_n(&info->stub, __ATOMIC_ACQUIRE);
    if (stub) {
        if (!PolymorphicCallStubRoutine_hasEdges(stub))
            return takesSlowPath();
        CallEdge edges[maxPolymorphicCallVariantListSize];
        uint32_t count = PolymorphicCallStubRoutine_edges(stub, edges);
        if (!count)
            __builtin_trap();
        sortEdges(edges, count);
        double totalCallsToKnown = 0, totalCallsToUnknown = 0;
        CallLinkStatus result = { .isBasedOnStub = true };
        for (uint32_t i = 0; i < count; i++) {
            if (i >= Options.maxPolymorphicCallVariantsForInlining || edges[i].count < Options.frequentCallThreshold)
                totalCallsToUnknown += edges[i].count;
            else {
                totalCallsToKnown += edges[i].count;
                result.variants[result.variantCount++] = edges[i].callee;
            }
        }
        if (!result.variantCount || totalCallsToKnown / totalCallsToUnknown < Options.minimumCallToKnownRate)
            return takesSlowPath();
        result.couldTakeSlowPath = totalCallsToUnknown;
        return result;
    }
    JSObject *target = __atomic_load_n(&info->lastSeenCallee, __ATOMIC_ACQUIRE);
    if (!target)
        return (CallLinkStatus){ 0 };
    CallVariant variant = { &target->cell };
    return CallLinkStatus_forVariant(__atomic_load_n(&info->hasSeenClosure, __ATOMIC_RELAXED) ? CallVariant_despecifiedClosure(variant) : variant);
}

void CallLinkStatus_makeClosureCall(CallLinkStatus *s)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < s->variantCount; i++) {
        CallVariant variant = CallVariant_despecifiedClosure(s->variants[i]);
        uint32_t k = 0;
        while (k < count && s->variants[k].callee != variant.callee)
            k++;
        s->variants[k] = variant;
        count += k == count;
    }
    s->variantCount = (uint8_t)count;
}
static void accountForExits(CallLinkStatus *s, ExitSiteData exits, ExitingInlineKind inlineKind)
{
    if (ExitFlag_isSet(exits.badFunction, inlineKind)) {
        if (s->isBasedOnStub)
            CallLinkStatus_makeClosureCall(s);
        else
            s->couldTakeSlowPath = true;
    }
    if (ExitFlag_isSet(exits.takesSlowPath, inlineKind))
        s->couldTakeSlowPath = true;
}
CallLinkStatus CallLinkStatus_computeForCallLinkInfo(CodeBlock *profiledBlock, CallLinkInfo *info, ExitSiteData exits, ExitingInlineKind inlineKind)
{
    (void)profiledBlock;
    CallLinkStatus result = computeFromCallLinkInfo(info);
    result.maxArgumentCountIncludingThisForVarargs = __atomic_load_n(&info->maxArgumentCountIncludingThisForVarargs, __ATOMIC_RELAXED);
    accountForExits(&result, exits, inlineKind);
    return result;
}

static ExitFlag exitedWith(UnlinkedCodeBlock *u, BytecodeIndex index, ExitKind kind, ExitingInlineKind inlineKind)
{
    if (!UnlinkedCodeBlock_hasExitSite(u, (FrequentExitSite){ .bytecodeIndex = index, .kind = (uint8_t)kind, .jitType = ExitFromAnything, .inlineKind = (uint8_t)inlineKind }))
        return 0;
    return inlineKind == ExitFromInlined ? ExitFlag_trueInlined : ExitFlag_trueNotInlined;
}
ExitSiteData CallLinkStatus_computeExitSiteData(CodeBlock *profiledBlock, BytecodeIndex index)
{
    UnlinkedCodeBlock *u = profiledBlock->unlinkedCode;
    ExitSiteData result = { 0 };
    static const ExitingInlineKind kinds[] = { ExitFromNotInlined, ExitFromInlined };
    for (int i = 0; i < 2; i++) {
        result.takesSlowPath |= exitedWith(u, index, ExitKind_BadType, kinds[i]) | exitedWith(u, index, ExitKind_BadExecutable, kinds[i]);
        result.badFunction |= exitedWith(u, index, ExitKind_BadConstantValue, kinds[i]);
    }
    return result;
}
/// Before Baseline an exit weighs more: the interpreter has not looked at the place again since.
CallLinkStatus CallLinkStatus_computeForBaseline(CodeBlock *profiledBlock, BytecodeIndex index, const ICStatusMap *map, ExitSiteData exits)
{
    Lock_lock(&profiledBlock->lock);
    const ICStatus *status = ICStatusMap_get(map, (CodeOrigin){ NULL, index });
    CallLinkInfo *info = status ? status->callLinkInfo : NULL;
    CallLinkStatus result = { 0 };
    if (info) {
        bool belongsToLLInt = !info->isOptimizing && !profiledBlock->jitData;
        if (belongsToLLInt && (exits.takesSlowPath || exitedWith(profiledBlock->unlinkedCode, index, ExitKind_BadConstantValue, ExitFromAnyInlineKind)))
            result = takesSlowPath();
        else
            result = CallLinkStatus_computeForCallLinkInfo(profiledBlock, info, exits, ExitFromAnyInlineKind);
    }
    Lock_unlock(&profiledBlock->lock);
    return result;
}

typedef struct Question { CodeBlock *baselineBlock; CodeOrigin origin; const ICStatusMap *baselineMap; ExitSiteData exits; } Question;
/// The place stood in the machine function itself: what Baseline has seen counts too.
static CallLinkStatus bless(const Question *q, const ICStatusContext *context, CallLinkStatus result)
{
    if (!ICStatusContext_isInlined(context, q->origin)) {
        CallLinkStatus baseline = CallLinkStatus_computeForBaseline(q->baselineBlock, q->origin.bytecodeIndex, q->baselineMap, q->exits);
        CallLinkStatus_merge(&result, &baseline);
    }
    return result;
}
static ExitingInlineKind inlineKindOf(const ICStatusContext *context, CodeOrigin origin) { return ICStatusContext_isInlined(context, origin) ? ExitFromInlined : ExitFromNotInlined; }
static CallLinkStatus checkInfo(const Question *q, const ICStatusContext *context, const ICStatus *status)
{
    if (!status->callLinkInfo)
        return (CallLinkStatus){ 0 };
    Lock_lock(&context->optimizedCodeBlock->lock);
    CallLinkStatus result = CallLinkStatus_computeForCallLinkInfo(context->optimizedCodeBlock, status->callLinkInfo, q->exits, inlineKindOf(context, q->origin));
    Lock_unlock(&context->optimizedCodeBlock->lock);
    return bless(q, context, result);
}
static CallLinkStatus checkStatus(const Question *q, const ICStatusContext *context, const ICStatus *status)
{
    if (!status->callStatus)
        return (CallLinkStatus){ 0 };
    CallLinkStatus result = *status->callStatus;
    accountForExits(&result, q->exits, inlineKindOf(context, q->origin));
    return bless(q, context, result);
}
CallLinkStatus CallLinkStatus_computeFor(CodeBlock *baselineBlock, CodeOrigin origin, const ICStatusMap *baselineMap, const ICStatusContextStack *optimizedStack)
{
    const Question q = { baselineBlock, origin, baselineMap, CallLinkStatus_computeExitSiteData(baselineBlock, origin.bytecodeIndex) };
    for (uint32_t i = 0; i < optimizedStack->size; i++) {
        const ICStatusContext *context = optimizedStack->contexts[i];
        const ICStatus *status = ICStatusContext_get(context, origin);
        if (!status)
            continue;
        bool checkStatusFirst = CodeBlock_jitType(context->optimizedCodeBlock) == JITType_FTLJIT;
        CallLinkStatus result = checkStatusFirst ? checkStatus(&q, context, status) : checkInfo(&q, context, status);
        if (!CallLinkStatus_isSet(&result))
            result = checkStatusFirst ? checkInfo(&q, context, status) : checkStatus(&q, context, status);
        if (CallLinkStatus_isSet(&result))
            return result;
    }
    return CallLinkStatus_computeForBaseline(baselineBlock, origin.bytecodeIndex, baselineMap, q.exits);
}

void CallLinkStatus_setProvenConstantCallee(CallLinkStatus *s, CallVariant variant)
{
    s->variants[0] = variant;
    s->variantCount = 1;
    s->couldTakeSlowPath = false;
    s->isProved = true;
}
bool CallLinkStatus_isClosureCall(const CallLinkStatus *s)
{
    for (uint32_t i = 0; i < s->variantCount; i++) {
        if (CallVariant_isClosureCall(s->variants[i]))
            return true;
    }
    return false;
}
bool CallLinkStatus_isStillLive(const CallLinkStatus *s)
{
    for (uint32_t i = 0; i < s->variantCount; i++) {
        if (!CallVariant_isStillLive(s->variants[i]))
            return false;
    }
    return true;
}
void CallLinkStatus_merge(CallLinkStatus *into, const CallLinkStatus *other)
{
    into->couldTakeSlowPath |= other->couldTakeSlowPath;
    for (uint32_t i = 0; i < other->variantCount; i++) {
        uint32_t k = 0;
        while (k < into->variantCount && !CallVariant_merge(&into->variants[k], other->variants[i]))
            k++;
        if (k < into->variantCount)
            continue;
        if (k < maxCallLinkStatusVariants)
            into->variants[into->variantCount++] = other->variants[i];
        else
            into->couldTakeSlowPath = true;
    }
}
void CallLinkStatus_filter(CallLinkStatus *s, JSValue callee)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < s->variantCount; i++) {
        CallVariant variant = s->variants[i];
        CallVariant_filter(&variant, callee);
        if (variant.callee)
            s->variants[count++] = variant;
    }
    s->variantCount = (uint8_t)count;
}
