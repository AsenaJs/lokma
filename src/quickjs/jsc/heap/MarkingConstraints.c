/// The fixpoint: which constraint runs when. After heap/MarkingConstraint.cpp, MarkingConstraintSet.cpp and MarkingConstraintSolver.cpp (BSD), with one marker.
#include "HeapInternals.h"

void MarkingConstraintSet_add(MarkingConstraintSet *s, const MarkingConstraint *constraint)
{
    if (s->count == s->capacity) {
        s->capacity = s->capacity ? s->capacity * 2 : 8;
        s->set = realloc(s->set, s->capacity * sizeof *s->set);
        s->ordered = realloc(s->ordered, s->capacity * sizeof *s->ordered);
        s->executed = realloc(s->executed, s->capacity * sizeof *s->executed);
        if (!s->set || !s->ordered || !s->executed)
            crashBecauseMemoryIsExhausted("the list of constraints");
    }
    MarkingConstraint *copy = malloc(sizeof *copy);
    if (!copy)
        crashBecauseMemoryIsExhausted("a constraint");
    *copy = *constraint;
    copy->index = s->count;
    copy->lastVisitCount = 0;
    s->set[s->count] = s->ordered[s->count] = copy;
    s->count++;
}
void MarkingConstraintSet_destroy(MarkingConstraintSet *s)
{
    for (uint32_t i = 0; i < s->count; i++)
        free(s->set[i]);
    free(s->set);
    free(s->ordered);
    free(s->executed);
    *s = (MarkingConstraintSet){ 0 };
}
void MarkingConstraintSet_didStartMarking(MarkingConstraintSet *s)
{
    for (uint32_t i = 0; i < s->count; i++)
        s->set[i]->lastVisitCount = 0;
    s->iteration = 1;
}

static double quickWorkEstimate(const MarkingConstraint *c, SlotVisitor *v) { return c->quickWorkEstimate ? c->quickWorkEstimate(c->opaque_, v) : 0; }
static double workEstimate(const MarkingConstraint *c, SlotVisitor *v) { return (double)c->lastVisitCount + quickWorkEstimate(c, v); }
static void execute(MarkingConstraintSet *s, MarkingConstraint *c, SlotVisitor *v)
{
    if (s->executed[c->index])
        return;
    size_t before = v->visitCount;
    c->execute(c->opaque_, v);
    c->lastVisitCount = v->visitCount - before;
    s->executed[c->index] = true;
}
static void drainAll(MarkingConstraintSet *s, SlotVisitor *v, ConstraintVolatility volatility)
{
    for (uint32_t i = 0; i < s->count; i++)
        if (s->set[i]->volatility == volatility)
            execute(s, s->set[i], v);
}

/// Constraints that may run beside others run at once, in their order, until something was found. Those that may not wait until then, and run all the same.
static void converge(MarkingConstraintSet *s, SlotVisitor *v)
{
    size_t before = v->visitCount;
    uint32_t i = 0;
    if (s->count && quickWorkEstimate(s->ordered[0], v) > 0) {
        execute(s, s->ordered[i++], v);
        if (v->visitCount != before)
            return;
    }
    uint32_t first = i;
    for (; i < s->count && v->visitCount == before; i++)
        if (s->ordered[i]->concurrency != ConstraintConcurrency_Sequential)
            execute(s, s->ordered[i], v);
    for (uint32_t j = first; j < i; j++)
        execute(s, s->ordered[j], v);
}

typedef struct Rank { double estimate; bool isOutgrowth; uint8_t volatility; } Rank;
static bool comesBefore(Rank a, Rank b, bool isWavefrontAdvancing)
{
    if (a.isOutgrowth != b.isOutgrowth)
        return a.isOutgrowth == isWavefrontAdvancing;
    if (a.estimate != b.estimate)
        return a.estimate > b.estimate;
    return a.volatility > b.volatility;
}
static Rank rankOf(const MarkingConstraint *c, SlotVisitor *v) { return (Rank){ workEstimate(c, v), c->volatility == GreyedByMarking, c->volatility }; }

bool MarkingConstraintSet_executeConvergence(MarkingConstraintSet *s, SlotVisitor *v)
{
    for (uint32_t i = 0; i < s->count; i++)
        s->executed[i] = false;
    uint32_t iteration = s->iteration++;
    if (iteration <= 2) {
        drainAll(s, v, iteration == 1 ? GreyedByExecution : GreyedByMarking);
        return false;
    }
    bool isWavefrontAdvancing = false;
    for (uint32_t i = 0; i < s->count; i++)
        isWavefrontAdvancing |= s->set[i]->volatility == GreyedByMarking && workEstimate(s->set[i], v) > 0;
    for (uint32_t i = 1; i < s->count; i++) {
        MarkingConstraint *c = s->ordered[i];
        Rank rank = rankOf(c, v);
        uint32_t j = i;
        for (; j && comesBefore(rank, rankOf(s->ordered[j - 1], v), isWavefrontAdvancing); j--)
            s->ordered[j] = s->ordered[j - 1];
        s->ordered[j] = c;
    }
    size_t before = v->visitCount;
    converge(s, v);
    return v->visitCount == before;
}
void MarkingConstraintSet_executeAllSynchronously(MarkingConstraintSet *s, SlotVisitor *v)
{
    for (uint32_t i = 0; i < s->count; i++)
        s->set[i]->execute(s->set[i]->opaque_, v);
}
