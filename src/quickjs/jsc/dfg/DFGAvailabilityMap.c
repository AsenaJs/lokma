/// After dfg/DFGAvailabilityMap.cpp, DFGAvailability.cpp and DFGFlushedAt.cpp of JavaScriptCore (two-clause BSD).
#include "DFGAvailabilityMap.h"
#include "DFGPhase.h"
#include <string.h>

typedef __typeof__(*((DFGAvailabilityMap *)0)->heap.data) HeapPair;
static const char name[] = "availability";

DFGFlushedAt DFGFlushedAt_merge(DFGFlushedAt a, DFGFlushedAt b)
{
    if (a.format == DeadFlush)
        return b;
    if (b.format == DeadFlush || DFGFlushedAt_isEqual(a, b))
        return a;
    return DFGFlushedAt_nowhere(ConflictingFlush);
}
static DFGNode *mergeNodes(DFGNode *a, DFGNode *b)
{
    if (!a)
        return b;
    return !b || a == b ? a : DFG_UNAVAILABLE;
}
DFGAvailability DFGAvailability_merge(DFGAvailability a, DFGAvailability b) { return (DFGAvailability){ mergeNodes(a.node, b.node), DFGFlushedAt_merge(a.flushedAt, b.flushedAt) }; }

static uint32_t countOf(const DFGGraph *g) { return DFGOperandCounts_numberOfOperands(g->operands); }

DFGAvailabilityMap DFGAvailabilityMap_make(DFGGraph *g)
{
    DFGAvailabilityMap m = { .locals = Arena_allocate(g->arena, (countOf(g) + 1) * sizeof *m.locals) };
    DFGAvailabilityMap_clear(g, &m);
    return m;
}
void DFGAvailabilityMap_clear(DFGGraph *g, DFGAvailabilityMap *m)
{
    for (uint32_t i = countOf(g); i--;)
        m->locals[i] = DFGAvailability_undecided();
    Vector_shrink(&m->heap, 0);
}
static void resizeHeap(DFGGraph *g, DFGAvailabilityMap *m, uint32_t size) { Vector_resize(g->arena, &m->heap, size); }
void DFGAvailabilityMap_copy(DFGGraph *g, DFGAvailabilityMap *to, const DFGAvailabilityMap *from)
{
    memcpy(to->locals, from->locals, countOf(g) * sizeof *to->locals);
    resizeHeap(g, to, from->heap.size);
    if (from->heap.size)
        memcpy(to->heap.data, from->heap.data, from->heap.size * sizeof *to->heap.data);
}

static int compareLocations(DFGPromotedHeapLocation a, DFGPromotedHeapLocation b)
{
    if (a.base != b.base)
        return a.base->index < b.base->index ? -1 : 1;
    if (a.meta.kind != b.meta.kind)
        return a.meta.kind < b.meta.kind ? -1 : 1;
    return (a.meta.info > b.meta.info) - (a.meta.info < b.meta.info);
}
/// The first place that is not in front of `at`.
static uint32_t lowerBound(const DFGAvailabilityMap *m, DFGPromotedHeapLocation at)
{
    uint32_t low = 0, high = m->heap.size;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        if (compareLocations(m->heap.data[middle].at, at) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}
DFGAvailability *DFGAvailabilityMap_findHeap(const DFGAvailabilityMap *m, DFGPromotedHeapLocation at)
{
    const uint32_t i = lowerBound(m, at);
    return i < m->heap.size && !compareLocations(m->heap.data[i].at, at) ? &m->heap.data[i].value : NULL;
}
void DFGAvailabilityMap_setHeap(DFGGraph *g, DFGAvailabilityMap *m, DFGPromotedHeapLocation at, DFGAvailability value)
{
    const uint32_t i = lowerBound(m, at), size = m->heap.size;
    if (i == size || compareLocations(m->heap.data[i].at, at)) {
        resizeHeap(g, m, size + 1);
        memmove(m->heap.data + i + 1, m->heap.data + i, (size - i) * sizeof *m->heap.data);
        m->heap.data[i].at = at;
    }
    m->heap.data[i].value = value;
}

bool DFGAvailabilityMap_isEqual(DFGGraph *g, const DFGAvailabilityMap *a, const DFGAvailabilityMap *b)
{
    if (a->heap.size != b->heap.size)
        return false;
    for (uint32_t i = countOf(g); i--;) {
        if (!DFGAvailability_isEqual(a->locals[i], b->locals[i]))
            return false;
    }
    Vector_for(&a->heap, i) {
        if (compareLocations(a->heap.data[i].at, b->heap.data[i].at) || !DFGAvailability_isEqual(a->heap.data[i].value, b->heap.data[i].value))
            return false;
    }
    return true;
}

void DFGAvailabilityMap_merge(DFGGraph *g, DFGAvailabilityMap *into, const DFGAvailabilityMap *from)
{
    for (uint32_t i = countOf(g); i--;)
        into->locals[i] = DFGAvailability_merge(from->locals[i], into->locals[i]);
    if (!from->heap.size)
        return;
    uint32_t missing = 0, a = 0;
    Vector_for(&from->heap, i) {
        while (a < into->heap.size && compareLocations(into->heap.data[a].at, from->heap.data[i].at) < 0)
            a++;
        missing += a == into->heap.size || compareLocations(into->heap.data[a].at, from->heap.data[i].at);
    }
    uint32_t left = into->heap.size, right = from->heap.size, to = left + missing;
    resizeHeap(g, into, to);
    HeapPair *data = into->heap.data;
    while (right) {
        const HeapPair other = from->heap.data[right - 1];
        const int order = left ? compareLocations(data[left - 1].at, other.at) : -1;
        if (order > 0) {
            data[--to] = data[--left];
            continue;
        }
        HeapPair merged = other;
        if (left && !order)
            merged.value = DFGAvailability_merge(other.value, data[--left].value);
        data[--to] = merged;
        right--;
    }
}

void DFGAvailabilityMap_closeOverNodes(const DFGAvailabilityMap *m, bool (*has)(void *data, DFGNode *node), bool (*add)(void *data, DFGNode *node), void *data)
{
    for (bool changed = true; changed;) {
        changed = false;
        Vector_for(&m->heap, i) {
            if (DFGAvailability_hasNode(m->heap.data[i].value) && has(data, m->heap.data[i].at.base))
                changed |= add(data, m->heap.data[i].value.node);
        }
    }
}
void DFGAvailabilityMap_closeStartingWithLocal(const DFGAvailabilityMap *m, DFGOperandCounts operands, DFGOperand o, bool (*has)(void *data, DFGNode *node), bool (*add)(void *data, DFGNode *node), void *data)
{
    const DFGAvailability availability = m->locals[DFGOperandCounts_operandIndex(operands, o)];
    if (DFGAvailability_hasNode(availability) && add(data, availability.node))
        DFGAvailabilityMap_closeOverNodes(m, has, add, data);
}

typedef struct Pruning { DFGGraph *graph; BitVector live; HashSet possibleNodes; } Pruning;
static void noteLive(void *data, DFGOperand o)
{
    Pruning *p = data;
    BitVector_set(p->graph->arena, &p->live, DFGOperandCounts_operandIndex(p->graph->operands, o));
}
static bool isPossible(void *data, DFGNode *node) { return HashSet_contains(&((const Pruning *)data)->possibleNodes, (uint64_t)(uintptr_t)node); }
static bool addPossible(void *data, DFGNode *node)
{
    Pruning *p = data;
    return HashSet_add(p->graph->arena, &p->possibleNodes, (uint64_t)(uintptr_t)node);
}
void DFGAvailabilityMap_pruneByLiveness(DFGGraph *g, DFGAvailabilityMap *m, CodeOrigin where)
{
    Pruning p = { .graph = g };
    BitVector_ensure(g->arena, &p.live, countOf(g));
    DFGGraph_forAllLiveInBytecode(g, where, noteLive, &p);
    for (uint32_t i = countOf(g); i--;) {
        if (!BitVector_get(&p.live, i))
            m->locals[i] = DFGAvailability_unavailable();
        else if (m->heap.size && DFGAvailability_hasNode(m->locals[i]))
            addPossible(&p, m->locals[i].node);
    }
    if (!m->heap.size)
        return;
    DFGAvailabilityMap_closeOverNodes(m, isPossible, addPossible, &p);
    uint32_t kept = 0;
    Vector_for(&m->heap, i) {
        if (isPossible(&p, m->heap.data[i].at.base))
            m->heap.data[kept++] = m->heap.data[i];
    }
    Vector_shrink(&m->heap, kept);
}

static bool isPhantomArgumentsAllocation(const DFGNode *node) { return node->op == DFG_PhantomDirectArguments || node->op == DFG_PhantomClonedArguments || node->op == DFG_PhantomCreateRest; }
void DFGAvailabilityMap_validateAvailability(DFGGraph *g, const DFGAvailabilityMap *m, const DFGNode *where)
{
    if (!where->origin.exitOK)
        return;
    Vector_for(&m->heap, i) {
        const DFGAvailability field = m->heap.data[i].value;
        if (!DFGAvailability_isFlushUseful(field))
            continue;
        if (!isPhantomArgumentsAllocation(m->heap.data[i].at.base) && !DFGAvailability_hasNode(field))
            DFGPhase_crash(name, where, "a field that lies on the stack has no node");
        if (field.flushedAt.virtualRegister == InvalidVirtualRegister) {
            if (g->planStage >= DFG_AfterStackLayout)
                DFGPhase_crash(name, where, "a field has no place on the stack behind StackLayout");
            continue;
        }
        for (uint32_t k = 0; k < countOf(g); k++) {
            const DFGAvailability local = m->locals[k];
            if (local.flushedAt.virtualRegister != field.flushedAt.virtualRegister)
                continue;
            if (DFGAvailability_hasNode(local) && field.node != local.node)
                DFGPhase_crash(name, where, "a field and a local do not agree on the node that a place of the stack holds");
            if (local.flushedAt.format != field.flushedAt.format)
                DFGPhase_crash(name, where, "a field and a local do not agree on the format of a place of the stack");
            break;
        }
    }
}

static const char *const formatNames[] = { "DeadFlush", "FlushedInt32", "FlushedInt52", "FlushedDouble", "FlushedCell", "FlushedBoolean", "FlushedJSValue", "ConflictingFlush" };
static void dumpAvailability(DFGAvailability a, PrintStream *out)
{
    PrintStream_printf(out, a.flushedAt.virtualRegister == InvalidVirtualRegister ? "%s/" : "%s:r%d/", formatNames[a.flushedAt.format], (int)a.flushedAt.virtualRegister);
    if (DFGAvailability_hasNode(a))
        PrintStream_printf(out, "D@%u", a.node->index);
    else
        PrintStream_printf(out, "%s", a.node ? "Unavailable" : "Undecided");
}
void DFGAvailabilityMap_dump(DFGGraph *g, const DFGAvailabilityMap *m, PrintStream *out)
{
    static const char *const kinds[] = { "arg", "loc", "tmp" };
    PrintStream_printf(out, "{locals =");
    for (uint32_t i = 0; i < countOf(g); i++) {
        const DFGOperand o = DFGOperandCounts_operandForIndex(g->operands, i);
        PrintStream_printf(out, " %s%d:", kinds[o.kind], (int)o.value);
        dumpAvailability(m->locals[i], out);
    }
    PrintStream_printf(out, "; heap =");
    Vector_for(&m->heap, i) {
        const DFGPromotedHeapLocation at = m->heap.data[i].at;
        PrintStream_printf(out, " D@%u.%u(%u):", at.base->index, at.meta.kind, at.meta.info);
        dumpAvailability(m->heap.data[i].value, out);
    }
    PrintStream_printf(out, "}");
}
