/// Counting towards the next tier. After bytecode/ExecutionCounter.cpp and .h of JavaScriptCore (two-clause BSD).
#include "CodeLife.h"
#include <math.h>

/// Without the JIT executable allocator linked, memory pressure multiplier is neutral.
__attribute__((weak)) double ExecutableAllocator_memoryPressureMultiplier(VM *vm, size_t addedMemoryUsage)
{
    (void)vm;
    (void)addedMemoryUsage;
    return 1.0;
}

static double applyMemoryUsageHeuristics(int32_t value, CodeBlock *code)
{
    double multiplier = code ? ExecutableAllocator_memoryPressureMultiplier(code->vm, CodeBlock_predictedMachineCodeSize(CodeBlock_baselineAlternative(code))) : 1.0;
    ASSERT(multiplier >= 1.0);
    return multiplier * value;
}
int32_t applyMemoryUsageHeuristicsAndConvertToInt(int32_t value, CodeBlock *code)
{
    double result = applyMemoryUsageHeuristics(value, code);
    ASSERT(result >= 0);
    return result > INT32_MAX ? INT32_MAX : (int32_t)result;
}

/// A very large function updates its profiles less often in Baseline.
int32_t maximumExecutionCountsBetweenCheckpoints(CountingVariant variant, CodeBlock *code)
{
    if (variant == CountingForUpperTiers)
        return Options.maximumExecutionCountsBetweenCheckpointsForUpperTiers;
    int32_t threshold = Options.maximumExecutionCountsBetweenCheckpointsForBaseline;
    if (code && (int32_t)CodeBlock_bytecodeCost(code) >= Options.highCostBaselineProfilingFunctionBytecodeCost) {
        double relaxed = threshold * fmax(sqrt(CodeBlock_optimizationThresholdScalingFactor(code)), 1.0);
        return relaxed > INT32_MAX ? INT32_MAX : (int32_t)relaxed;
    }
    return threshold;
}
int32_t ExecutionCounter_clippedThreshold(CountingVariant variant, CodeBlock *code, int32_t threshold)
{
    int32_t most = maximumExecutionCountsBetweenCheckpoints(variant, code);
    return threshold > most ? most : threshold;
}

/// `counter` is written by compiler threads too.
static void setCounter(ExecutionCounter *c, int32_t to) { __atomic_store_n(&c->counter, to, __ATOMIC_RELAXED); }
static double count(const ExecutionCounter *c) { return (double)c->totalCount + __atomic_load_n(&c->counter, __ATOMIC_RELAXED); }

/// Close enough counts: half of what one checkpoint may span. Else a threshold that grows with the memory for code would be chased in ever smaller steps.
static bool hasCrossedThreshold(const ExecutionCounter *c, CountingVariant variant, CodeBlock *code)
{
    double wanted = applyMemoryUsageHeuristics(c->activeThreshold, code) - (double)ExecutionCounter_clippedThreshold(variant, code, c->activeThreshold) / 2;
    return count(c) >= wanted;
}
static bool setThreshold(ExecutionCounter *c, CountingVariant variant, CodeBlock *code)
{
    if (c->activeThreshold == INT32_MAX) {
        ExecutionCounter_deferIndefinitely(c);
        return false;
    }
    double seen = count(c);
    double threshold = applyMemoryUsageHeuristics(c->activeThreshold, code);
    ASSERT(threshold >= 0);
    threshold -= seen;
    if (threshold <= 0) {
        setCounter(c, 0);
        c->totalCount = (float)seen;
        return true;
    }
    threshold = fmin(threshold, maximumExecutionCountsBetweenCheckpoints(variant, code));
    setCounter(c, (int32_t)-threshold);
    c->totalCount = (float)(seen + threshold);
    return false;
}

bool ExecutionCounter_checkIfThresholdCrossedAndSet(ExecutionCounter *c, CountingVariant variant, CodeBlock *code) { return hasCrossedThreshold(c, variant, code) || setThreshold(c, variant, code); }
void ExecutionCounter_setNewThreshold(ExecutionCounter *c, CountingVariant variant, int32_t threshold, CodeBlock *code)
{
    setCounter(c, 0);
    c->totalCount = 0;
    c->activeThreshold = threshold;
    setThreshold(c, variant, code);
}
void ExecutionCounter_deferIndefinitely(ExecutionCounter *c) { setCounter(c, INT32_MIN), c->totalCount = 0, c->activeThreshold = INT32_MAX; }
void ExecutionCounter_forceSlowPathConcurrently(ExecutionCounter *c) { setCounter(c, 0); }
