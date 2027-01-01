/// After dfg/DFGGraph.cpp of JavaScriptCore (two-clause BSD): tryWatchArrayIteratorProtocol, tryWatchSetIteratorProtocol, tryEnsureAbsence and tryGetFoldableView. Apart from DFGGraphDesires.c because it asks for
/// abstract values and for more of the realm.
#include "dfg_codegen.h"
#include "dfg_abstract.h"
#include "executable.h"

/// The numbers of the names that quickjs-ng is born with.
enum {
    NoAtom,
#define DEF(name, letters) Atom_##name,
#include "engine/quickjs-atom.h"
#undef DEF
};

static DFGPlan *planOf(const DFGGraph *g) { return (DFGPlan *)(void *)g->plan; }
static bool isUnlinked(const DFGGraph *g) { return planOf(g)->base.mode == JITCompilationMode_UnlinkedDFG; }

/// Wanted from the driver: ValueEmpty and NULL if the realm has not made them yet; any thread.
JSValue JSGlobalObject_arrayPrototype(JSGlobalObject *ctx);
Structure *JSGlobalObject_setStructureConcurrently(JSGlobalObject *ctx);

static bool mayInterceptIndexedAccesses(const Structure *s)
{
    return Structure_indexingModeIncludingHistory(s) & MayHaveIndexedAccessors || Structure_typeInfo(s).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero;
}
static bool isWatchingArrayIteratorProtocol(DFGGraph *g, JSGlobalObject *realm)
{
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(realm);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->arrayPrototypeChainIsSaneWatchpointSet) && DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->arrayIteratorProtocolWatchpointSet)
        && DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->havingABadTimeWatchpointSet);
}
static bool isWatchingSetIteratorProtocol(DFGGraph *g, JSGlobalObject *realm)
{
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(realm);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->setIteratorProtocolWatchpointSet) && DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->havingABadTimeWatchpointSet);
}
static bool isPrimordial(Structure *s, JSValue prototype)
{
    return prototype != ValueEmpty && Structure_hasMonoProto(s) && s->prototype == prototype && !Structure_isDictionary(s) && Structure_getConcurrently(s, Atom_Symbol_iterator, NULL) == invalidOffset;
}
static bool canAskForProtocol(const DFGGraph *g, const DFGAbstractValue *v, SpeculatedType type)
{
    return !isUnlinked(g) && !DFGAbstractValue_isClear(v) && DFGAbstractValue_isType(v, type) && DFGStructureAbstractValue_isFinite(&v->structure) && DFGStructureAbstractValue_size(&v->structure);
}
bool DFGGraph_tryWatchArrayIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v)
{
    (void)iterable;
    if (!canAskForProtocol(g, v, SpecArray))
        return false;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&v->structure); i++) {
        Structure *s = DFGStructureAbstractValue_at(&v->structure, i);
        if (!s->realm || mayInterceptIndexedAccesses(s) || !isPrimordial(s, JSGlobalObject_arrayPrototype(s->realm)) || !isWatchingArrayIteratorProtocol(g, s->realm))
            return false;
    }
    return true;
}
bool DFGGraph_tryWatchSetIteratorProtocol(DFGGraph *g, DFGNode *iterable, const DFGAbstractValue *v)
{
    (void)iterable;
    if (!canAskForProtocol(g, v, SpecSetObject))
        return false;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&v->structure); i++) {
        Structure *s = DFGStructureAbstractValue_at(&v->structure, i), *original = s->realm ? JSGlobalObject_setStructureConcurrently(s->realm) : NULL;
        if (!original || !isPrimordial(s, original->prototype) || !isWatchingSetIteratorProtocol(g, s->realm))
            return false;
    }
    return true;
}

static bool isAbsenceCacheable(Structure *s, JSAtom uid)
{
    uint32_t attributes;
    const uint32_t flags = Structure_typeInfo(s).flags;
    return !Structure_isDictionary(s) && !(flags & OverridesGetOwnPropertySlot) && Structure_propertyAccessesAreCacheable(s) && Structure_propertyAccessesAreCacheableForAbsence(s)
        && Structure_getConcurrently(s, uid, &attributes) == invalidOffset && Structure_hasMonoProto(s)
        && (!(flags & HasStaticPropertyTable) || Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified) || !Structure_findPropertyHashEntry(s, uid, &attributes));
}
bool DFGGraph_tryWatchAbsence(DFGGraph *g, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid)
{
    if (!isAbsenceCacheable(headStructure, uid))
        return false;
    ObjectPropertyConditionSet *conditions = generateConditionsForPropertyMissConcurrently(g->vm, ctx, headStructure, uid);
    bool holds = ObjectPropertyConditionSet_isValid(conditions);
    for (uint32_t i = 0; holds && i < ObjectPropertyConditionSet_size(conditions); i++) {
        const JSObject *object = conditions->conditions[i].object;
        holds = object && isAbsenceCacheable(JSCell_structure(&object->cell), uid);
    }
    holds = holds && DFGGraph_watchConditions(g, conditions);
    ObjectPropertyConditionSet_deref(conditions);
    return holds;
}

JSArrayBufferView *DFGGraph_tryGetFoldableView(DFGGraph *g, JSValue value)
{
    if (isUnlinked(g) || value == ValueEmpty || !JSValue_isCell(value) || JSValue_asCell(value)->type < FirstTypedArrayType || JSValue_asCell(value)->type > LastTypedArrayType)
        return NULL;
    JSArrayBufferView *view = (JSArrayBufferView *)(void *)JSValue_asCell(value);
    if (!canUseArrayBufferViewRawFieldsDirectly(view->mode) || !__atomic_load_n(&view->length, __ATOMIC_ACQUIRE))
        return NULL;
    DFGGraph_freeze(g, value);
    DesiredWatchpoints_addLazilyView(g->arena, &planOf(g)->watchpoints, view);
    return view;
}
