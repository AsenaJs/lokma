/// What the three files of the watchpoints share, and what they ask of parts that are not joined yet. Nobody else includes it.
#ifndef LOKMA_WATCHPOINT_INTERNALS_H
#define LOKMA_WATCHPOINT_INTERNALS_H
#include "watch.h"
#include <stdlib.h>

#if defined(LOKMA_JSC_ASSERTS)
#include <stdio.h>
#define ASSERT(x) ((x) ? (void)0 : (fprintf(stderr, "%s:%d: ASSERT(%s)\n", __FILE__, __LINE__, #x), abort()))
#else
#define ASSERT(x) ((void)sizeof(x))
#endif
#define RELEASE_ASSERT(x) ((x) ? (void)0 : abort())

static inline void *fastZeroedMalloc(size_t bytes)
{
    void *result = calloc(1, bytes);
    if (!result)
        crashBecauseMemoryIsExhausted("a watchpoint");
    return result;
}

/// Asked of the marking, for heap.h: the end of DeferGCForAWhile. Counts down and never collects.
void Heap_decrementDeferralDepth(VM *vm);

/// Asked of the marking, for heap.h: dead by the last marking and not swept yet. False for a cell that was born since.
bool HeapCell_isPendingDestruction(const void *cell);
/// JSObject::mightBeSpecialProperty: whether the put of a class with OverridesPut may take this name for something that no structure knows (`length` of a list and the like).
bool JSObject_mightBeSpecialProperty(VM *vm, uint8_t type, JSAtom name);
/// The prototype where a lookup on a text, a symbol or a big number begins.
JSObject *JSGlobalObject_prototypeForPrimitive(JSGlobalObject *ctx, uint8_t type);
/// Asked of the texts: the text is `-0`, or a number whose text is this one again ("0.1", "NaN", "Infinity"). Such names stop at a typed array.
bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name);

/// Watchpoint::runWithDowncast. X(type, struct)
#define FOR_EACH_WATCHPOINT_TYPE(X) \
    X(AdaptiveInferredPropertyValueStructure, AdaptiveInferredPropertyValueStructureWatchpoint) X(AdaptiveInferredPropertyValueProperty, AdaptiveInferredPropertyValuePropertyWatchpoint) \
    X(CodeBlockJettisoning, CodeBlockJettisoningWatchpoint) X(LLIntPrototypeLoadAdaptiveStructure, LLIntPrototypeLoadAdaptiveStructureWatchpoint) \
    X(FunctionRareDataAllocationProfileClearing, AllocationProfileClearingWatchpoint) X(CachedSpecialPropertyAdaptiveStructure, CachedSpecialPropertyAdaptiveStructureWatchpoint) \
    X(StructureChainInvalidation, StructureChainInvalidationWatchpoint) X(ObjectAdaptiveStructure, ObjectAdaptiveStructureWatchpoint) X(Chained, ChainedWatchpoint) \
    X(StructureTransitionPropertyInlineCacheClearing, StructureTransitionPropertyInlineCacheClearingWatchpoint) X(PropertyInlineCacheClearing, PropertyInlineCacheClearingWatchpoint) \
    X(AdaptiveStructure, AdaptiveStructureWatchpoint)
#endif
