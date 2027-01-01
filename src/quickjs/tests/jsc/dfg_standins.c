/// Stand-ins for a unit that builds a DFG graph, weak, so that the real body wins by itself. The answers about use kinds come out of the table of dfg_use.h and are whole.
/// What says "?" in a dump, or stops with its name, belongs to a part that is not written yet.
#include "dfg_abstract.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#define STANDIN __attribute__((weak))

STANDIN const char *const DFG_useKindNames[DFG_USE_KIND_COUNT] = {
#define DFG_ONE(name, passes, representation, check) #name,
    DFG_USE_KINDS(DFG_ONE)
#undef DFG_ONE
};
static const struct { SpeculatedType passes; char representation, check; } useKinds[DFG_USE_KIND_COUNT] = {
#define DFG_ONE(name, passes, representation, check) { passes, #representation[0], #check[0] },
    DFG_USE_KINDS(DFG_ONE)
#undef DFG_ONE
};
STANDIN SpeculatedType DFG_typeFilterFor(DFGUseKind use) { return useKinds[use].passes; }
STANDIN bool DFG_shouldNotHaveTypeCheck(DFGUseKind use) { return useKinds[use].check != 'C'; }
STANDIN bool DFG_mayHaveTypeCheck(DFGUseKind use) { return !DFG_shouldNotHaveTypeCheck(use); }
STANDIN bool DFG_isDouble(DFGUseKind use) { return useKinds[use].representation == 'D'; }
STANDIN bool DFG_isCell(DFGUseKind use) { return !(useKinds[use].passes & ~(SpeculatedType)SpecCellCheck); }

/// Numbers instead of the names of JavaScriptCore, until the abstract values has written SpeculatedType.c.
STANDIN void dumpSpeculation(SpeculatedType value, char *to, size_t size) { snprintf(to, size, "Spec:0x%" PRIx64, value); }
STANDIN SpeculatedType speculationFromValue(JSValue v)
{
    if (JSValue_isInt32(v))
        return SpecInt32Only;
    if (JSValue_isBoolean(v))
        return SpecBoolean;
    if (JSValue_isUndefinedOrNull(v))
        return SpecOther;
    if (JSValue_isDouble(v) && JSValue_asDouble(v) != JSValue_asDouble(v))
        return SpecDoublePureNaN;
    fprintf(stderr, "stand-in: speculationFromValue has no body for this value\n");
    exit(70);
}

STANDIN void DFGGraph_dumpEffects(DFGGraph *g, const DFGNode *node, PrintStream *out)
{
    (void)g, (void)node;
    PrintStream_printf(out, ", Effects:?");
}
STANDIN void DFGGraph_dumpAbstractValues(DFGGraph *g, const DFGAbstractValue *values, PrintStream *out)
{
    (void)g, (void)values;
    PrintStream_printf(out, "?");
}
#define LOKMA_ONE(type, name, value) .name = value,
STANDIN OptionsStorage Options = { FOR_EACH_JSC_OPTION(LOKMA_ONE) };
#undef LOKMA_ONE
STANDIN void DFGAbstractValue_makeFullTop(DFGAbstractValue *v)
{
    (void)v;
    fprintf(stderr, "stand-in: DFGAbstractValue_makeFullTop has no body in this unit\n");
    exit(70);
}

STANDIN DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    if (JSValue_isCell(v)) {
        fprintf(stderr, "stand-in: DFGGraph_freeze has no body for a cell\n");
        exit(70);
    }
    DFGFrozenValue *f = Arena_allocate(g->arena, sizeof *f);
    f->value = v;
    Vector_append(g->arena, &g->frozenValues, f);
    return f;
}
STANDIN void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s)
{
    (void)g, (void)s;
    fprintf(stderr, "stand-in: DFGGraph_assertIsRegistered has no body in this unit\n");
    exit(70);
}
