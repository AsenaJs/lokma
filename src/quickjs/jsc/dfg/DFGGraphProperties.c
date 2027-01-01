/// After four functions of dfg/DFGGraph.cpp of JavaScriptCore (two-clause BSD): what is known of a property while a plan runs. For the parser and for constant folding.
#include "dfg_abstract.h"
#include "dfg_codegen.h"
#include "../runtime/JSGlobalObjectWatch.h"
#include "../runtime/JSSegmentedVariableObject.h"

DFGGetByOffsetMethod DFGGraph_promoteToConstant(DFGGraph *g, DFGGetByOffsetMethod m)
{
    if (m.kind == DFG_MethodLoadFromPrototype && DFGGraph_tryWatch(g, m.constantOrPrototype->structure)) {
        Structure *s = m.constantOrPrototype->structure;
        JSValue v = DFGGraph_tryGetConstantProperty(g, m.constantOrPrototype->value, &(StructureSet){ 1, 1, &s }, m.offset);
        if (v != ValueEmpty)
            return (DFGGetByOffsetMethod){ DFG_MethodConstant, DFGGraph_freeze(g, v), invalidOffset };
    }
    return m;
}

bool DFGGraph_watchGlobalProperty(DFGGraph *g, JSGlobalObject *ctx, uint32_t identifierNumber)
{
    if (g->plan->mode == JITCompilationMode_UnlinkedDFG)
        return false;
    JSAtom name = g->identifiers.data[identifierNumber];
    WatchpointSet *known = JSGlobalObject_getReferencedPropertyWatchpointSet(ctx, name);
    if (known && !WatchpointSet_isStillValid(known))
        return false;
    DesiredWatchpoints_addLazilyGlobalProperty(g->arena, &((DFGPlan *)g->plan)->watchpoints, ctx, name);
    return true;
}

static JSValue constantAccessor(const DFGNode *pair, bool isSetter)
{
    if (!DFGNode_isConstant(pair) || !JSValue_isCell(DFGNode_constant(pair)->value) || DFGNode_constant(pair)->value == ValueEmpty)
        return ValueEmpty;
    const JSCell *cell = JSValue_asCell(DFGNode_constant(pair)->value);
    if (cell->type != GetterSetterType)
        return ValueEmpty;
    const GetterSetter *accessor = (const void *)cell;
    return JSValue_fromCell(__atomic_load_n(isSetter ? &accessor->setter : &accessor->getter, __ATOMIC_RELAXED));
}
JSValue DFGGraph_tryGetConstantGetter(DFGGraph *g, const DFGNode *pair) { return (void)g, constantAccessor(pair, false); }
JSValue DFGGraph_tryGetConstantSetter(DFGGraph *g, const DFGNode *pair) { return (void)g, constantAccessor(pair, true); }
