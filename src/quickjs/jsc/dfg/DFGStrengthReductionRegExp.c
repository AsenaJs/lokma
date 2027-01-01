/// The rewrites with regular expressions in StrengthReduction, after dfg/DFGStrengthReductionPhase.cpp of JavaScriptCore (two-clause BSD), with Bun's difference: a sticky expression without `g` is not
/// folded in `replace`, it begins at lastIndex and changes it. The regular expressions, behind the door of the strength reduction.
///
/// Matches are made on the compiler's thread only with code that the runtime has made already (RegExp_matchLettersConcurrently); what is not decided there stays as it is.
#include "DFGStrengthReduction.h"
#include "DFGEffects.h"
#include "DFGPlan.h"
#include "options.h"
#include "osr.h"
#include "jsc/runtime/JSString.h"
#include "jsc/runtime/RegExpInternals.h"
enum { NoAtom,
#define DEF(name, str) JS_ATOM_##name,
#include "engine/quickjs-atom.h"
#undef DEF
};
#include <stdlib.h>
#include <string.h>

typedef DFGStrengthReduction Reduction;
/// Butterfly::optimalContiguousVectorLength: what the size class has room for.
static uint32_t optimalContiguousVectorLength(size_t properties, uint32_t vectorLength)
{
    vectorLength = !vectorLength ? baseContiguousVectorLengthEmpty : vectorLength < baseContiguousVectorLength ? baseContiguousVectorLength : vectorLength;
    const size_t bytes = (properties + 1 + (size_t)vectorLength) * sizeof(JSValue), sizeClass = MarkedSpace_sizeClassFor(bytes);
    return (uint32_t)((sizeClass ? sizeClass : bytes) / sizeof(JSValue) - 1 - properties);
}
/// Options::maximumRegExpTestInlineCodesize, and the largest number of groups that a list is folded with.
enum { maximumRegExpTestInlineCodesize = 500, ginormousNumberOfSubPatterns = 1000 };

static const StringImpl *tryGetString(const DFGNode *node) { return DFGNode_tryGetString(node, DFG_ginormousStringLength); }
static JSCell *cellConstant(const DFGNode *node, uint8_t type)
{
    const JSValue v = DFGNode_isConstant(node) ? DFGNode_constant(node)->value : ValueEmpty;
    return v != ValueEmpty && JSValue_isCell(v) && JSValue_asCell(v)->type == type ? JSValue_asCell(v) : NULL;
}
static bool nonNegativeConstant(const DFGNode *node, uint32_t *whole)
{
    if (!DFGNode_isConstant(node) || !JSValue_isInt32(DFGNode_constant(node)->value) || JSValue_asInt32(DFGNode_constant(node)->value) < 0)
        return false;
    *whole = (uint32_t)JSValue_asInt32(DFGNode_constant(node)->value);
    return true;
}
static DFGNodeOrigin withInvalidExit(DFGNodeOrigin origin)
{
    origin.exitOK = false;
    return origin;
}
static DFGNode *insertAt(Reduction *p, DFGNodeType op, DFGNodeOrigin origin, uint64_t opInfo, DFGEdge a, DFGEdge b) { return DFGInsertionSet_insertNode(&p->insertions, p->index, SpecNone, op, origin, opInfo, 0, a, b, DFG_NO_EDGE); }
static DFGEdge constantFor(Reduction *p, DFGNodeOrigin origin, JSValue v, DFGUseKind use) { return DFGInsertionSet_insertConstantForUse(&p->insertions, p->index, origin, DFGGraph_freeze(p->graph, v), use); }
static void insertJustChecks(Reduction *p, DFGNodeOrigin origin)
{
    const DFGAdjacencyList checks = DFGAdjacencyList_justChecks(&p->node->children);
    DFGInsertionSet_insertNode(&p->insertions, p->index, SpecNone, DFG_Check, origin, 0, 0, checks.child[0], checks.child[1], checks.child[2]);
}
static DFGNode *insertVarArgNode(Reduction *p, DFGNodeType op, DFGNodeOrigin origin, SpeculatedType type, uint64_t opInfo, uint64_t opInfo2, uint32_t firstChild)
{
    DFGNode *node = DFGGraph_addVarArgNode(p->graph, op, origin, opInfo, opInfo2, firstChild, p->graph->varArgChildren.size - firstChild);
    mergeSpeculation(&node->prediction, type);
    DFGInsertionSet_insert(&p->insertions, p->index, node);
    return node;
}
static void insertSetLastIndex(Reduction *p, DFGNodeOrigin origin, DFGNode *object, DFGEdge value) { insertAt(p, DFG_SetRegExpObjectLastIndex, origin, false, DFGEdge_make(object, RegExpObjectUse), value); }
static void add(DFGGraph *g, DFGEdge edge) { Vector_append(g->arena, &g->varArgChildren, edge); }
static void addProperty(DFGGraph *g, DFGObjectMaterializationData *data, DFGPromotedLocationKind kind, uint32_t info, DFGEdge value)
{
    add(g, value);
    Vector_append(g->arena, &data->properties, ((DFGPromotedLocationDescriptor){ .kind = kind, .info = info }));
}
static uint32_t ensureIdentifier(DFGGraph *g, JSAtom name)
{
    for (uint32_t i = 0; i < g->identifiers.size; i++)
        if (g->identifiers.data[i] == name)
            return i;
    Vector_append(g->arena, &g->identifiers, name);
    return g->identifiers.size - 1;
}

typedef struct Letters { uint16_t *data; uint32_t size, capacity; bool overflowed; } Letters;
static uint32_t unitAt(const StringImpl *s, uint32_t i) { return StringImpl_is8Bit(s) ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }
static void appendPart(Letters *b, const StringImpl *s, uint32_t from, uint32_t to)
{
    if (from >= to || b->overflowed)
        return;
    if (b->size + (to - from) > b->capacity) {
        const uint32_t capacity = (b->size + (to - from)) * 2 + 64;
        uint16_t *data = capacity > DFG_ginormousStringLength * 8 ? NULL : realloc(b->data, (size_t)capacity * 2);
        if (!data) {
            b->overflowed = true;
            return;
        }
        b->data = data;
        b->capacity = capacity;
    }
    for (uint32_t i = from; i < to; i++)
        b->data[b->size++] = (uint16_t)unitAt(s, i);
}
static bool finish(DFGGraph *g, Letters *b, DFGLazyJSValue *result)
{
    static const uint16_t none;
    StringImpl *s = b->overflowed ? NULL : StringImpl_create8BitIfPossible(b->data ? b->data : &none, b->size);
    free(b->data);
    *b = (Letters){ 0 };
    if (s)
        *result = DFGLazyJSValue_newString(g, s);
    return s;
}

/// substituteBackreferences: `$$`, `$&`, `` $` ``, `$'`, `$1` to `$99`, `$<name>`.
static void appendReplacement(VM *vm, Letters *b, const StringImpl *with, const StringImpl *text, const int32_t *ovector, const RegExp *r)
{
    uint32_t done = 0;
    for (uint32_t i = 0; i + 1 < with->length; i++) {
        if (unitAt(with, i) != '$')
            continue;
        const uint32_t c = unitAt(with, i + 1);
        uint32_t from = 0, to = 0, taken = 2;
        if (c == '$') {
            appendPart(b, with, done, i + 1);
            done = i + 2;
            i++;
            continue;
        }
        if (c == '&')
            from = (uint32_t)ovector[0], to = (uint32_t)ovector[1];
        else if (c == '`')
            to = (uint32_t)ovector[0];
        else if (c == '\'')
            from = (uint32_t)ovector[1], to = text->length;
        else if (c >= '0' && c <= '9') {
            uint32_t group = c - '0';
            if (group > r->numSubpatterns)
                continue;
            if (i + 2 < with->length && unitAt(with, i + 2) - '0' <= 9) {
                const uint32_t two = 10 * group + unitAt(with, i + 2) - '0';
                if (two && two <= r->numSubpatterns)
                    group = two, taken = 3;
            }
            if (!group)
                continue;
            if (ovector[2 * group] >= 0)
                from = (uint32_t)ovector[2 * group], to = (uint32_t)ovector[2 * group + 1];
        } else if (c == '<' && r->rareData && r->rareData->numberOfNames) {
            uint32_t end = i + 2;
            while (end < with->length && unitAt(with, end) != '>')
                end++;
            if (end == with->length)
                continue;
            taken = end + 1 - i;
            for (uint32_t k = 0; k < r->rareData->numberOfNames; k++) {
                const struct YarrNamedGroup *named = &r->rareData->namedGroupToParenIndices[k];
                const StringImpl *name = JSAtom_impl(vm, named->name);
                uint32_t same = 0;
                while (name->length == end - i - 2 && same < name->length && unitAt(name, same) == unitAt(with, i + 2 + same))
                    same++;
                if (name->length != end - i - 2 || same != name->length)
                    continue;
                for (uint32_t j = 0; j < named->count; j++)
                    if (ovector[2 * named->parenIndices[j]] >= 0)
                        from = (uint32_t)ovector[2 * named->parenIndices[j]], to = (uint32_t)ovector[2 * named->parenIndices[j] + 1];
            }
        } else
            continue;
        appendPart(b, with, done, i);
        appendPart(b, text, from, to);
        done = i + taken;
        i = done - 1;
    }
    appendPart(b, with, done, with->length);
}

/// The expression behind a node, if it is a constant or was born here, and nobody has changed one with compile(). The realm is the one that watches over it.
static RegExp *knownRegExp(Reduction *p, DFGNode *object, JSGlobalObject **realm, bool *isConstant)
{
    RegExpObject *o = (RegExpObject *)(void *)cellConstant(object, RegExpObjectType);
    *isConstant = o;
    if (!o && object->op != DFG_NewRegExp)
        return NULL;
    *realm = o ? JSCell_structure(&o->object.cell)->realm : DFG_globalObjectFor(p->graph, object);
    if (!DFGGraph_isWatchingGlobalObjectWatchpoint(p->graph, *realm, &JSGlobalObject_watchpoints(*realm)->regExpRecompiledWatchpointSet))
        return NULL;
    return o ? RegExpObject_regExp(o) : (RegExp *)(void *)JSValue_asCell(DFGNode_cellOperand(object)->value);
}

static void reduceNewRegExp(Reduction *p)
{
    DFGNode *node = p->node;
    if (DFGEdge_useKind(node->children.child[0]) != StringUse || DFGEdge_useKind(node->children.child[1]) != StringUse)
        return;
    const StringImpl *pattern = tryGetString(DFGNode_child(node, 0)), *letters = tryGetString(DFGNode_child(node, 1));
    const int flags = pattern && letters ? RegExp_parseFlags(letters) : -1;
    if (flags < 0 || DFGNode_structure(node) != DFG_globalObjectFor(p->graph, node)->regExpStructure || !p->graph->vm->regExpCache)
        return;
    RegExp *r = RegExpCache_lookup(p->graph->vm, (StringImpl *)(uintptr_t)pattern, (uint8_t)flags);
    if (!r || r->state == RegExp_ParseError)
        return;
    DFGNode_convertToNewRegExp(node, DFGGraph_freezeStrong(p->graph, JSValue_fromCell(r)), constantFor(p, node->origin, JSValue_fromInt32(0), UntypedUse));
    p->changed = true;
}

/// What of a match is known besides the expression.
typedef struct Match { JSGlobalObject *globalObject, *realm; DFGNode *object; RegExp *regExp; uint32_t lastIndex; bool needsLastIndexTypeCheck; } Match;
static void insertLastIndexTypeCheckIfNecessary(Reduction *p, const Match *m, DFGNodeOrigin origin)
{
    if (!m->needsLastIndexTypeCheck)
        return;
    DFGNode *lastIndex = insertAt(p, DFG_GetRegExpObjectLastIndex, origin, 0, DFGEdge_make(m->object, RegExpObjectUse), DFG_NO_EDGE);
    insertAt(p, DFG_Check, origin, 0, DFGEdge_make(lastIndex, Int32Use), DFG_NO_EDGE);
}

/// createRegExpMatchesArray as a node of the graph.
static DFGNode *materializeList(Reduction *p, DFGNodeOrigin origin, const RegExp *r, Structure *structure, DFGNode *stringNode, const StringImpl *string, const int32_t *ovector)
{
    DFGGraph *g = p->graph;
    StructureSet *set = DFGGraph_addStructureSet(g, 1);
    set->list[0] = structure;
    set->size = 1;
    DFGObjectMaterializationData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGObjectMaterializationData){ 0 };
    const uint32_t length = r->numSubpatterns + 1;
    Vector(DFGEdge) groups = { 0 };
    for (uint32_t i = 0; i < length; i++) {
        const int32_t from = ovector[2 * i], to = ovector[2 * i + 1];
        DFGEdge value;
        if (from < 0 || to < from)
            value = constantFor(p, origin, ValueUndefined, UntypedUse);
        else if (from == to)
            value = constantFor(p, origin, JSValue_fromCell(jsEmptyString(g->vm)), UntypedUse);
        else {
            Letters b = { 0 };
            appendPart(&b, string, (uint32_t)from, (uint32_t)to);
            DFGLazyJSValue *letters = Arena_allocate(g->arena, sizeof *letters);
            if (!finish(g, &b, letters))
                return NULL;
            value = DFGEdge_make(insertAt(p, DFG_LazyJSConstant, origin, (uintptr_t)letters, DFG_NO_EDGE, DFG_NO_EDGE), UntypedUse);
        }
        Vector_append(g->arena, &groups, value);
    }
    const DFGEdge first[] = {
        constantFor(p, origin, JSValue_fromCell(structure), KnownCellUse),
        constantFor(p, origin, JSValue_fromInt32((int32_t)length), KnownInt32Use),
        constantFor(p, origin, JSValue_fromInt32((int32_t)optimalContiguousVectorLength(Structure_outOfLineCapacity(structure->maxOffset), length)), KnownInt32Use),
        constantFor(p, origin, JSValue_fromInt32(ovector[0]), UntypedUse),
        DFGEdge_make(stringNode, UntypedUse),
        constantFor(p, origin, ValueUndefined, UntypedUse),
    };
    const uint32_t firstChild = g->varArgChildren.size;
    add(g, first[0]);
    addProperty(g, data, PublicLengthPLoc, 0, first[1]);
    addProperty(g, data, VectorLengthPLoc, 0, first[2]);
    addProperty(g, data, NamedPropertyPLoc, ensureIdentifier(g, JS_ATOM_index), first[3]);
    addProperty(g, data, NamedPropertyPLoc, ensureIdentifier(g, JS_ATOM_input), first[4]);
    addProperty(g, data, NamedPropertyPLoc, ensureIdentifier(g, JS_ATOM_groups), first[5]);
    Vector_for(&groups, i) addProperty(g, data, IndexedPropertyPLoc, i, groups.data[i]);
    return insertVarArgNode(p, DFG_MaterializeNewObject, origin, SpecArray, (uintptr_t)set, (uintptr_t)data, firstChild);
}

static bool foldToConstant(Reduction *p, const Match *m)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    const DFGNodeType op = node->op;
    const bool isExec = op == DFG_RegExpExec || op == DFG_RegExpExecNonGlobalOrSticky;
    RegExp *r = m->regExp;
    DFGNode *stringNode = DFGNode_child(node, op == DFG_RegExpExecNonGlobalOrSticky ? 1 : 2);
    const StringImpl *string = tryGetString(stringNode);
    if (!string || r->numSubpatterns > ginormousNumberOfSubPatterns || (isExec && ((r->rareData && r->rareData->numberOfNames) || r->flags & YarrFlag_HasIndices)))
        return false;
    if (!DFGGraph_isWatchingGlobalObjectWatchpoint(g, m->globalObject, &JSGlobalObject_watchpoints(m->globalObject)->havingABadTimeWatchpointSet))
        return false;
    Structure *structure = m->globalObject->regExpMatchesArrayStructure;
    if (isExec && (!structure || (Structure_indexingType(structure) & (IsArray | IndexingShapeMask)) != (IsArray | ContiguousShape)))
        return false;
    if (isExec)
        DFGGraph_registerStructure(g, structure);
    int32_t *ovector = isExec ? Arena_allocate(g->arena, r->offsetVectorSize * sizeof *ovector) : NULL;
    MatchResult result;
    if (!RegExp_matchLettersConcurrently(g->vm, r, string, m->lastIndex, ovector, &result))
        return false;
    const bool isMatch = result.start != JSRegExpNoMatch;
    DFGNodeOrigin origin = node->origin;
    DFGNode *list = isExec && isMatch ? materializeList(p, origin, r, structure, stringNode, string, ovector) : NULL;
    if (isExec && isMatch && !list)
        return false;
    p->changed = true;
    insertJustChecks(p, origin);
    insertLastIndexTypeCheckIfNecessary(p, m, origin);
    if (list)
        DFGNode_convertToIdentityOn(node, list);
    else
        DFGGraph_convertToConstant(g, node, DFGGraph_freeze(g, isExec ? ValueNull : op == DFG_RegExpTest ? (isMatch ? ValueTrue : ValueFalse) : JSValue_fromInt32(isMatch ? (int32_t)result.start : -1)));
    if (op == DFG_RegExpSearch) {
        if (!DFGGraph_isWatchingGlobalObjectWatchpoint(g, m->realm, &JSGlobalObject_watchpoints(m->realm)->regExpLastIndexWritableWatchpointSet)) {
            DFGNode *lastIndex = insertAt(p, DFG_GetRegExpObjectLastIndex, origin, 0, DFGEdge_make(m->object, RegExpObjectUse), DFG_NO_EDGE);
            insertSetLastIndex(p, origin, m->object, DFGEdge_make(lastIndex, UntypedUse));
            origin = withInvalidExit(origin);
        }
    } else if (RegExp_globalOrSticky(r)) {
        insertSetLastIndex(p, origin, m->object, constantFor(p, origin, JSValue_fromInt32(isMatch ? (int32_t)result.end : 0), UntypedUse));
        origin = withInvalidExit(origin);
    }
    if (isMatch) {
        const DFGEdge children[] = { constantFor(p, origin, JSValue_fromCell(m->globalObject), KnownCellUse), constantFor(p, origin, JSValue_fromCell(r), KnownCellUse), DFGEdge_make(stringNode, KnownCellUse),
            constantFor(p, origin, JSValue_fromInt32((int32_t)result.start), KnownInt32Use), constantFor(p, origin, JSValue_fromInt32((int32_t)result.end), KnownInt32Use) };
        const uint32_t firstChild = g->varArgChildren.size;
        for (int i = 0; i < 5; i++)
            add(g, children[i]);
        insertVarArgNode(p, DFG_RecordRegExpCachedResult, origin, SpecNone, 0, 0, firstChild);
        origin = withInvalidExit(origin);
    }
    node->origin = origin;
    return true;
}

static bool convertTestToTestInline(Reduction *p, const Match *m)
{
    const YarrCodeBlock *code = m->regExp->jitCode;
    if (p->node->op != DFG_RegExpTest || RegExp_globalOrSticky(m->regExp) || !code)
        return false;
    const YarrInlineStats *stats = &code->matchOnlyStats[Char8];
    if (!atomic_load(&stats->canInline) || stats->codeSize > maximumRegExpTestInlineCodesize)
        return false;
    const uint32_t slots = (stats->stackSize + 15) / 16 * 2;
    p->graph->parameterSlots = slots > p->graph->parameterSlots ? slots : p->graph->parameterSlots;
    const DFGNodeOrigin origin = p->node->origin;
    insertJustChecks(p, origin);
    insertLastIndexTypeCheckIfNecessary(p, m, origin);
    DFGNode_convertToRegExpTestInline(p->node, DFGGraph_freeze(p->graph, JSValue_fromCell(m->globalObject)), DFGGraph_freeze(p->graph, JSValue_fromCell(m->regExp)));
    p->changed = true;
    return true;
}
/// convertToStatic and convertToSticky: the expression is known, the text is not.
static void convertExec(Reduction *p, const Match *m)
{
    const bool isSticky = m->regExp->flags & YarrFlag_Sticky;
    if (p->node->op != DFG_RegExpExec || m->regExp->flags & YarrFlag_Global || DFGEdge_useKind(p->node->children.child[2]) != StringUse)
        return;
    const DFGNodeOrigin origin = p->node->origin;
    insertJustChecks(p, origin);
    insertLastIndexTypeCheckIfNecessary(p, m, origin);
    DFGFrozenValue *r = DFGGraph_freeze(p->graph, JSValue_fromCell(m->regExp));
    if (isSticky)
        DFGNode_convertToRegExpExecStickyWithoutChecks(p->node, r);
    else
        DFGNode_convertToRegExpExecNonGlobalOrStickyWithoutChecks(p->node, r);
    p->changed = true;
}

/// Looks back in the block for what lastIndex is. The insertions come first: a rewrite before this one may write it.
static bool proveLastIndex(Reduction *p, DFGNode *object, bool isConstant, uint32_t *lastIndex)
{
    p->index += DFGInsertionSet_execute(&p->insertions, p->block);
    for (uint32_t i = p->index; i--;) {
        DFGNode *other = p->block->nodes.data[i];
        if (other == object)
            return !isConstant && nonNegativeConstant(DFGNode_child(object, 0), lastIndex);
        if (other->op == DFG_SetRegExpObjectLastIndex && DFGNode_child(other, 0) == object && nonNegativeConstant(DFGNode_child(other, 1), lastIndex))
            return true;
        if (DFG_writesOverlap(p->graph, other, (DFGAbstractHeap){ .kind = AbstractHeap_RegExpObject_lastIndex, .isTop = true }))
            return false;
    }
    return false;
}

static void reduceMatch(Reduction *p)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    Match m = { .globalObject = (JSGlobalObject *)(void *)cellConstant(DFGNode_child(node, 0), GlobalObjectType) };
    if (!m.globalObject || WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(m.globalObject)->havingABadTimeWatchpointSet) || (DFGGraph_plan(g)->base.mode == JITCompilationMode_UnlinkedDFG && m.globalObject != DFG_globalObjectFor(g, node)))
        return;
    bool isConstant = false, isStickyAtRuntime = false;
    if (node->op == DFG_RegExpExecNonGlobalOrSticky)
        m.regExp = (RegExp *)(void *)JSValue_asCell(DFGNode_cellOperand(node)->value);
    else {
        m.object = DFGNode_child(node, 1);
        m.regExp = knownRegExp(p, m.object, &m.realm, &isConstant);
    }
    if (!m.regExp)
        return;
    const bool isGlobal = m.regExp->flags & YarrFlag_Global, isSticky = m.regExp->flags & YarrFlag_Sticky;
    if (node->op == DFG_RegExpMatchFast) {
        if (isGlobal) {
            if (isSticky || DFGEdge_useKind(node->children.child[2]) != StringUse)
                return;
            const DFGNodeOrigin origin = node->origin;
            insertJustChecks(p, origin);
            insertSetLastIndex(p, origin, m.object, constantFor(p, origin, JSValue_fromInt32(0), UntypedUse));
            DFGNode_convertToRegExpMatchFastGlobalWithoutChecks(node, DFGGraph_freeze(g, JSValue_fromCell(m.regExp)));
            node->origin = withInvalidExit(origin);
            p->changed = true;
            return;
        }
        node->op = DFG_RegExpExec;
        p->changed = true;
    }
    if (node->op != DFG_RegExpExecNonGlobalOrSticky && !proveLastIndex(p, m.object, isConstant, &m.lastIndex)) {
        if (isGlobal || (isSticky && node->op != DFG_RegExpExec) || DFGGraph_hasExitSite(g, node->origin.semantic, ExitKind_BadType))
            return;
        isStickyAtRuntime = isSticky;
        const RegExpObject *o = (const RegExpObject *)(void *)cellConstant(m.object, RegExpObjectType);
        if (o && !JSValue_isInt32((JSValue)__atomic_load_n(&o->lastIndex, __ATOMIC_RELAXED)))
            return;
        m.needsLastIndexTypeCheck = true;
    }
    if ((!isGlobal && !isSticky) || node->op == DFG_RegExpSearch)
        m.lastIndex = 0;
    if ((isStickyAtRuntime || !foldToConstant(p, &m)) && !convertTestToTestInline(p, &m))
        convertExec(p, &m);
}

/// The runtime matches without groups if the replacement has no `$` (jsc/doors/regexp.c), and only code that it has made can answer here.
static void reduceReplace(Reduction *p)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node, *stringNode = DFGNode_child(node, 0), *object = DFGNode_child(node, 1);
    const StringImpl *string = tryGetString(stringNode), *with = tryGetString(DFGNode_child(node, 2));
    JSGlobalObject *realm;
    bool isConstant, isDecided = true;
    RegExp *r = string && with ? knownRegExp(p, object, &realm, &isConstant) : NULL;
    if (!r || (DFGGraph_plan(g)->base.mode == JITCompilationMode_UnlinkedDFG && realm != DFG_globalObjectFor(g, node)))
        return;
    const bool isGlobal = r->flags & YarrFlag_Global;
    if (!isGlobal && (r->flags & YarrFlag_Sticky || node->op == DFG_StringReplaceAll))
        return;
    bool needsGroups = false;
    for (uint32_t i = 0; i < with->length; i++)
        needsGroups |= unitAt(with, i) == '$';
    int32_t *ovector = needsGroups ? Arena_allocate(g->arena, r->offsetVectorSize * sizeof *ovector) : NULL;
    Letters b = { 0 };
    uint32_t lastIndex = 0, start = 0;
    do {
        MatchResult result;
        isDecided = RegExp_matchLettersConcurrently(g->vm, r, string, start, ovector, &result);
        if (!isDecided || result.start == JSRegExpNoMatch)
            break;
        appendPart(&b, string, lastIndex, (uint32_t)result.start);
        if (needsGroups)
            appendReplacement(g->vm, &b, with, string, ovector, r);
        else
            appendPart(&b, with, 0, with->length);
        lastIndex = start = (uint32_t)result.end;
        if (result.start == result.end && (start = RegExp_advance(r, string, start)) > string->length)
            break;
    } while (isGlobal);
    const bool isUnchanged = !lastIndex && !b.size;
    DFGLazyJSValue value;
    if (isDecided && !isUnchanged)
        appendPart(&b, string, lastIndex, string->length);
    if (!isDecided || (!isUnchanged && !finish(g, &b, &value))) {
        free(b.data);
        return;
    }
    free(b.data);
    p->changed = true;
    DFGNodeOrigin origin = node->origin;
    insertJustChecks(p, origin);
    if (isGlobal) {
        insertSetLastIndex(p, origin, object, constantFor(p, origin, JSValue_fromInt32(0), UntypedUse));
        origin = withInvalidExit(origin);
    }
    if (isUnchanged)
        DFGNode_convertToIdentityOn(node, stringNode);
    else
        DFGNode_convertToLazyJSConstant(g, node, value);
    node->origin = origin;
}

bool DFG_reduceRegExp(DFGStrengthReduction *p)
{
    const bool before = p->changed;
    p->changed = false;
    if (p->node->op == DFG_NewRegExpUntyped)
        reduceNewRegExp(p);
    else if (p->node->op == DFG_StringReplace || p->node->op == DFG_StringReplaceAll || p->node->op == DFG_StringReplaceRegExp)
        reduceReplace(p);
    else
        reduceMatch(p);
    const bool isRewritten = p->changed;
    p->changed |= before;
    return isRewritten;
}
