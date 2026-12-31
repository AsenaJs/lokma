/// The caches and links of a CodeBlock by place, and what a compile leaves behind for the next one. After bytecode/ICStatusMap.cpp, RecordedStatuses.cpp, CodeOrigin.cpp and CodeBlock::getICStatusMap()
/// of bytecode/CodeBlock.cpp (two-clause BSD).
#include "ICStatuses.h"
#include "InlineCacheWanted.h"
#include "StructureInternals.h"

/// `terminal`: the place lies in a function that is being merged; the way out ends there as if it were the machine function.
static uint64_t approximateHash(CodeOrigin origin, const InlineCallFrame *terminal)
{
    uint64_t result = 2;
    for (;;) {
        result += origin.bytecodeIndex;
        if (!origin.inlineCallFrame || origin.inlineCallFrame == terminal)
            return result;
        result += (uint64_t)(uintptr_t)origin.inlineCallFrame->baselineCodeBlock * UINT64_C(0x9e3779b97f4a7c15);
        origin = origin.inlineCallFrame->directCaller;
    }
}
static bool isApproximatelyEqualTo(CodeOrigin a, CodeOrigin b, const InlineCallFrame *terminal)
{
    for (;;) {
        const bool aIsMerged = a.inlineCallFrame && a.inlineCallFrame != terminal;
        if (a.bytecodeIndex != b.bytecodeIndex || aIsMerged != (b.inlineCallFrame != NULL))
            return false;
        if (!aIsMerged)
            return true;
        if (a.inlineCallFrame->baselineCodeBlock != b.inlineCallFrame->baselineCodeBlock)
            return false;
        a = a.inlineCallFrame->directCaller, b = b.inlineCallFrame->directCaller;
    }
}
static ICStatusMapEntry *find(const ICStatusMap *map, CodeOrigin origin, const InlineCallFrame *terminal)
{
    const uint64_t *first = HashMap_find(&map->byCodeOrigin, approximateHash(origin, terminal));
    for (uint32_t at = first ? (uint32_t)*first : 0; at; at = map->statuses.data[at - 1].next) {
        if (isApproximatelyEqualTo(origin, map->statuses.data[at - 1].origin, terminal))
            return &map->statuses.data[at - 1];
    }
    return NULL;
}
const ICStatus *ICStatusMap_get(const ICStatusMap *map, CodeOrigin origin)
{
    const ICStatusMapEntry *entry = find(map, origin, NULL);
    return entry ? &entry->status : NULL;
}
ICStatus *ICStatusMap_add(Arena *arena, ICStatusMap *map, CodeOrigin origin)
{
    ICStatusMapEntry *entry = find(map, origin, NULL);
    if (entry)
        return &entry->status;
    const uint32_t number = map->statuses.size + 1;
    bool isNew;
    uint64_t *first = HashMap_add(arena, &map->byCodeOrigin, approximateHash(origin, NULL), number, &isNew);
    const uint32_t next = isNew ? 0 : (uint32_t)*first;
    *first = number;
    Vector_append(arena, &map->statuses, (ICStatusMapEntry){ .origin = origin, .next = next });
    return &Vector_last(&map->statuses).status;
}
const ICStatus *ICStatusContext_get(const ICStatusContext *context, CodeOrigin origin)
{
    const ICStatusMapEntry *entry = find(&context->map, origin, context->inlineCallFrame);
    return entry ? &entry->status : NULL;
}
bool ICStatusContext_isInlined(const ICStatusContext *context, CodeOrigin origin) { return origin.inlineCallFrame && origin.inlineCallFrame != context->inlineCallFrame; }

typedef struct Filling { Arena *arena; ICStatusMap *map; } Filling;
static void addLinkOfBaseline(void *opaque_, CallLinkInfo *info, BytecodeIndex index)
{
    const Filling *f = opaque_;
    ICStatusMap_add(f->arena, f->map, (CodeOrigin){ NULL, index })->callLinkInfo = info;
}
static void addCache(void *opaque_, PropertyInlineCache *cache)
{
    const Filling *f = opaque_;
    ICStatusMap_add(f->arena, f->map, cache->codeOrigin)->propertyCache = cache;
}
/// Direct calls have proved their callee: nothing to learn.
static void addLinkOfOptimizedCode(void *opaque_, CallLinkInfoBase *base)
{
    const Filling *f = opaque_;
    if (base->callSiteType != CallSiteType_CallLinkInfo)
        return;
    CallLinkInfo *info = (CallLinkInfo *)base;
    ICStatusMap_add(f->arena, f->map, info->codeOrigin)->callLinkInfo = info;
}
void CodeBlock_getICStatusMap(Arena *arena, CodeBlock *code, ICStatusMap *result)
{
    Filling f = { arena, result };
    Lock_lock(&code->lock);
    const JITType type = CodeBlock_jitType(code);
    if (JITCode_isBaselineCode(type))
        CodeBlock_forEachLLIntOrBaselineCallLinkInfo(code, addLinkOfBaseline, &f);
    if (type == JITType_BaselineJIT || JITCode_isOptimizingJIT(type))
        code->jitCode->vtable->forEachPropertyInlineCache(code->jitCode, code, addCache, &f);
    if (JITCode_isOptimizingJIT(type)) {
        code->jitCode->vtable->forEachCallLinkInfo(code->jitCode, code, addLinkOfOptimizedCode, &f);
        const RecordedStatuses *r = JITCode_recordedStatuses(code->jitCode);
        if (r) {
            Vector_for(&r->calls, i)
                ICStatusMap_add(arena, result, r->calls.data[i].origin)->callStatus = r->calls.data[i].status;
            Vector_for(&r->gets.list, i)
                ICStatusMap_add(arena, result, r->gets.list.data[i].origin)->getStatus = r->gets.list.data[i].status;
            Vector_for(&r->puts.list, i)
                ICStatusMap_add(arena, result, r->puts.list.data[i].origin)->putStatus = r->puts.list.data[i].status;
            Vector_for(&r->ins.list, i)
                ICStatusMap_add(arena, result, r->ins.list.data[i].origin)->inStatus = r->ins.list.data[i].status;
            Vector_for(&r->deletes.list, i)
                ICStatusMap_add(arena, result, r->deletes.list.data[i].origin)->deleteStatus = r->deletes.list.data[i].status;
        }
    }
    Lock_unlock(&code->lock);
}

/// --- RecordedStatuses
static size_t sizeOfStatus(const ICStatusOfAccess *s) { return offsetof(ICStatusOfAccess, variants) + s->variantCount * sizeof(ICVariant); }
ICStatusOfAccess ICStatusOfAccess_copy(const ICStatusOfAccess *from)
{
    ICStatusOfAccess result = { 0 };
    memcpy(&result, from, sizeOfStatus(from));
    return result;
}
/// A copy that has nothing in common with `from`, whose lists belong to the code that recorded it.
ICStatusOfAccess ICStatusOfAccess_copyIntoArena(Arena *a, const ICStatusOfAccess *from)
{
    ICStatusOfAccess result = ICStatusOfAccess_copy(from);
    for (uint32_t i = 0; i < result.variantCount; ++i) {
        ICVariant *v = &result.variants[i];
        const uint32_t structures = v->structureSet.size;
        Structure **list = structures ? Arena_allocate(a, structures * sizeof *list) : NULL;
        if (structures)
            memcpy(list, v->structureSet.list, structures * sizeof *list);
        v->structureSet = (StructureSet){ structures, structures, list };
        if (v->callLinkStatus) {
            CallLinkStatus *calls = Arena_allocate(a, sizeof *calls);
            *calls = *v->callLinkStatus;
            v->callLinkStatus = calls;
        }
        if (ObjectPropertyConditionSet_size(v->conditionSet)) {
            const size_t size = sizeof *v->conditionSet + v->conditionSet->size * sizeof *v->conditionSet->conditions;
            v->conditionSet = memcpy(Arena_allocate(a, size), v->conditionSet, size);
        }
    }
    return result;
}
CallLinkStatus *RecordedStatuses_addCallLinkStatus(Arena *a, RecordedStatuses *r, CodeOrigin origin, const CallLinkStatus *status)
{
    CallLinkStatus *copy = Arena_allocate(a, sizeof *copy);
    *copy = *status;
    Vector_append(a, &r->calls, (__typeof__(*r->calls.data)){ origin, copy });
    return copy;
}
ICStatusOfAccess *RecordedStatusList_add(Arena *a, RecordedStatusList *l, CodeOrigin origin, const ICStatusOfAccess *status)
{
    ICStatusOfAccess *copy = Arena_allocate(a, sizeof *copy);
    *copy = ICStatusOfAccess_copy(status);
    Vector_append(a, &l->list, (__typeof__(*l->list.data)){ origin, copy });
    return copy;
}

#define FOR_EACH_LIST(r, l) for (__typeof__(&(r)->gets) l = &(r)->gets; l != &(r)->gets + 6; ++l)
_Static_assert(offsetof(RecordedStatuses, setPrivateBrands) == offsetof(RecordedStatuses, gets) + 5 * sizeof(RecordedStatusList), "six lists in a row");

/// Called twice: with `memory` NULL it only counts.
typedef struct Block { char *memory; size_t size; } Block;
static void *copyInto(Block *b, const void *from, size_t size)
{
    void *result = b->memory ? b->memory + b->size : NULL;
    if (result && size)
        memcpy(result, from, size);
    b->size += (size + 15) & ~(size_t)15;
    return result;
}
static ICStatusOfAccess *copyStatusInto(Block *b, const ICStatusOfAccess *from)
{
    ICStatusOfAccess *result = copyInto(b, from, sizeOfStatus(from));
    for (uint32_t i = 0; i < from->variantCount; ++i) {
        const ICVariant *v = &from->variants[i];
        Structure **list = copyInto(b, v->structureSet.list, v->structureSet.size * sizeof *list);
        CallLinkStatus *calls = v->callLinkStatus ? copyInto(b, v->callLinkStatus, sizeof *calls) : NULL;
        ObjectPropertyConditionSet *conditions = v->conditionSet;
        if (ObjectPropertyConditionSet_size(conditions))
            conditions = copyInto(b, conditions, sizeof *conditions + conditions->size * sizeof *conditions->conditions);
        if (result)
            result->variants[i].structureSet = (StructureSet){ v->structureSet.size, v->structureSet.size, list }, result->variants[i].callLinkStatus = calls, result->variants[i].conditionSet = conditions;
    }
    return result;
}
static RecordedStatuses *copyAllInto(Block *b, const RecordedStatuses *from)
{
    RecordedStatuses *result = copyInto(b, from, sizeof *from);
    __typeof__(from->calls.data) calls = copyInto(b, from->calls.data, from->calls.size * sizeof *calls);
    if (result)
        result->calls.data = calls, result->calls.capacity = from->calls.size;
    Vector_for(&from->calls, i) {
        CallLinkStatus *status = copyInto(b, from->calls.data[i].status, sizeof *status);
        if (result)
            calls[i].status = status;
    }
    for (int k = 0; k < 6; ++k) {
        const RecordedStatusList *old = &from->gets + k;
        __typeof__(old->list.data) entries = copyInto(b, old->list.data, old->list.size * sizeof *entries);
        if (result)
            (&result->gets + k)->list.data = entries, (&result->gets + k)->list.capacity = old->list.size;
        Vector_for(&old->list, i) {
            ICStatusOfAccess *status = copyStatusInto(b, old->list.data[i].status);
            if (result)
                entries[i].status = status;
        }
    }
    return result;
}
RecordedStatuses *RecordedStatuses_createForCode(const RecordedStatuses *ofPlan)
{
    Block b = { 0 };
    copyAllInto(&b, ofPlan);
    b.memory = fastZeroedMalloc(b.size);
    b.size = 0;
    return copyAllInto(&b, ofPlan);
}

static void visitIdentifier(CacheableIdentifier i, SlotVisitor *v)
{
    JSCell *cell = CacheableIdentifier_isEmpty(i) ? NULL : CacheableIdentifier_cell(i);
    if (cell)
        SlotVisitor_appendCell(v, cell);
}
void RecordedStatuses_visitAggregate(const RecordedStatuses *r, SlotVisitor *v)
{
    FOR_EACH_LIST (r, l) {
        Vector_for(&l->list, i) {
            const ICStatusOfAccess *s = l->list.data[i].status;
            if (s->state == ICStatus_ModuleNamespace)
                visitIdentifier(s->moduleNamespaceData.identifier, v);
            for (uint32_t k = 0; k < s->variantCount; ++k)
                visitIdentifier(s->variants[k].identifier, v);
        }
    }
}
void RecordedStatuses_markIfCheap(const RecordedStatuses *r, SlotVisitor *v)
{
    FOR_EACH_LIST (r, l) {
        Vector_for(&l->list, i) {
            const ICStatusOfAccess *s = l->list.data[i].status;
            for (uint32_t k = 0; k < s->variantCount; ++k) {
                for (uint32_t n = 0; n < s->variants[k].structureSet.size; ++n)
                    Structure_markIfCheap(s->variants[k].structureSet.list[n], v);
                if (s->variants[k].newStructure)
                    Structure_markIfCheap(s->variants[k].newStructure, v);
            }
        }
    }
}
static bool isMarkedOrNone(const void *cell) { return !cell || Heap_isMarked(cell); }
static bool isStillLive(const ICStatusOfAccess *s)
{
    for (uint32_t i = 0; i < s->variantCount; ++i) {
        const ICVariant *v = &s->variants[i];
        for (uint32_t k = 0; k < v->structureSet.size; ++k) {
            if (!Heap_isMarked(v->structureSet.list[k]))
                return false;
        }
        if (!isMarkedOrNone(v->newStructure) || !isMarkedOrNone(v->intrinsicFunction) || !ObjectPropertyConditionSet_areStillLive(v->conditionSet) || (v->callLinkStatus && !CallLinkStatus_isStillLive(v->callLinkStatus)))
            return false;
    }
    return s->state != ICStatus_ModuleNamespace || (isMarkedOrNone(s->moduleNamespaceData.moduleNamespaceObject) && isMarkedOrNone(s->moduleNamespaceData.moduleEnvironment));
}
void RecordedStatuses_reconcileWeakReferencesWithoutDeleting(RecordedStatuses *r)
{
    Vector_for(&r->calls, i) {
        if (!CallLinkStatus_isStillLive(r->calls.data[i].status))
            *r->calls.data[i].status = (CallLinkStatus){ 0 };
    }
    FOR_EACH_LIST (r, l) {
        Vector_for(&l->list, i) {
            if (!isStillLive(l->list.data[i].status))
                memset(l->list.data[i].status, 0, sizeOfStatus(l->list.data[i].status));
        }
    }
}
static bool shouldRemoveCall(const CallLinkStatus *s) { return !CallLinkStatus_isSet(s) || !CallLinkStatus_isStillLive(s); }
static bool shouldRemove(const ICStatusOfAccess *s) { return !ICStatusOfAccess_isSet(s) || !isStillLive(s); }
void RecordedStatuses_reconcileWeakReferences(RecordedStatuses *r)
{
    uint32_t kept = 0;
    Vector_for(&r->calls, i) {
        if (!shouldRemoveCall(r->calls.data[i].status))
            r->calls.data[kept++] = r->calls.data[i];
    }
    r->calls.size = kept;
    FOR_EACH_LIST (r, l) {
        kept = 0;
        Vector_for(&l->list, i) {
            if (!shouldRemove(l->list.data[i].status))
                l->list.data[kept++] = l->list.data[i];
        }
        l->list.size = kept;
    }
}
bool RecordedStatuses_hasStatusToRemove(const RecordedStatuses *r)
{
    Vector_for(&r->calls, i) {
        if (shouldRemoveCall(r->calls.data[i].status))
            return true;
    }
    FOR_EACH_LIST (r, l) {
        Vector_for(&l->list, i) {
            if (shouldRemove(l->list.data[i].status))
                return true;
        }
    }
    return false;
}
