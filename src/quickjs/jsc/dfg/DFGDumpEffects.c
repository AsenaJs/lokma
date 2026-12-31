/// After the end of Graph::dump() for one node, dfg/DFGGraph.cpp of JavaScriptCore (two-clause BSD): what the node reads and writes and whether it exits.
#include "dfg_abstract.h"
#include <inttypes.h>
#include <stdlib.h>

typedef struct HeapList { Arena *arena; Vector(DFGAbstractHeap) heaps; } HeapList;

static void addHeap(void *data, DFGAbstractHeap h)
{
    HeapList *list = data;
    Vector_append(list->arena, &list->heaps, h);
}

static void addRead(void *data, DFGAbstractHeap h) { addHeap(&((HeapList *)data)[0], h); }
static void addWrite(void *data, DFGAbstractHeap h) { addHeap(&((HeapList *)data)[1], h); }

static int byHeap(const void *a, const void *b)
{
    const DFGAbstractHeap *x = a, *y = b;
    if (x->kind != y->kind)
        return x->kind < y->kind ? -1 : 1;
    if (x->isTop != y->isTop)
        return x->isTop ? -1 : 1;
    return x->isTop || x->payload == y->payload ? 0 : x->payload < y->payload ? -1 : 1;
}

static void printHeap(DFGAbstractHeap h, PrintStream *out)
{
    static const char *const names[] = {
#define DFG_ONE(name) #name,
        DFG_ABSTRACT_HEAPS(DFG_ONE)
#undef DFG_ONE
    };
    PrintStream_printf(out, "%s", names[h.kind]);
    if (h.kind == AbstractHeap_InvalidAbstractHeap || h.kind == AbstractHeap_World || h.kind == AbstractHeap_Heap || h.isTop)
        return;
    if (h.kind != AbstractHeap_Stack) {
        PrintStream_printf(out, "(%" PRId64 ")", h.payload);
        return;
    }
    static const char *const kinds[] = { [DFG_OPERAND_ARGUMENT] = "arg", [DFG_OPERAND_LOCAL] = "loc", [DFG_OPERAND_TMP] = "tmp" };
    DFGOperand o = DFGOperand_fromBits((uint64_t)h.payload);
    PrintStream_printf(out, "(%s%d)", kinds[o.kind], o.value);
}

static void printHeaps(const char *title, HeapList *list, PrintStream *out)
{
    if (!list->heaps.size)
        return;
    qsort(list->heaps.data, list->heaps.size, sizeof *list->heaps.data, byHeap);
    PrintStream_printf(out, ", %s:", title);
    Vector_for(&list->heaps, i) {
        if (i && !byHeap(&list->heaps.data[i - 1], &list->heaps.data[i]))
            continue;
        PrintStream_printf(out, "%s", i ? "," : "");
        printHeap(list->heaps.data[i], out);
    }
}

void DFGGraph_dumpEffects(DFGGraph *g, const DFGNode *node, PrintStream *out)
{
    HeapList lists[2] = { { .arena = g->arena }, { .arena = g->arena } };
    DFGClobberizeVisitor visitor = { .data = lists, .read = addRead, .write = addWrite };
    DFG_clobberize(g, (DFGNode *)node, &visitor);
    printHeaps("R", &lists[0], out);
    printHeaps("W", &lists[1], out);
    switch (DFG_mayExit(g, (DFGNode *)node)) {
    case DFG_DoesNotExit:
        break;
    case DFG_ExitsForExceptions:
        PrintStream_printf(out, ", ExitsForExceptions");
        break;
    case DFG_Exits:
        PrintStream_printf(out, ", Exits");
        break;
    }
    if (DFG_clobbersExitState(g, (DFGNode *)node))
        PrintStream_printf(out, ", ClobbersExit");
}
