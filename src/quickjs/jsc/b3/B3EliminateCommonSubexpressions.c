/// JavaScriptCore: b3/B3EliminateCommonSubexpressions.cpp (BSD, two clauses). Pure values, loads and stores that are there already, written anew in C.
#include "B3Phases.h"

typedef Vector(B3MemoryValue *) MemoryMatches;

/// The accesses by the last child of each, the pointer. An entry may have become an Identity or a Nop since it was added, so its opcode is looked at again.
typedef struct MemoryValueMap { HashMap byPointer; } MemoryValueMap;

typedef struct ImpureBlockData {
    RangeSet reads, writes;
    bool fence, writesPinned;
    MemoryValueMap memoryStoresAtHead, memoryValuesAtTail;
    /// From (x, pinned) to y = WasmAddress(x, pinned).
    HashMap candidateWasmAddressesAtTail;
} ImpureBlockData;

typedef struct PendingResolution { B3Value *placeholder; B3BasicBlock *useBlock; uint32_t variable; } PendingResolution;

typedef struct CSE {
    B3Procedure *proc;
    Arena arena;
    Dominators *dominators;
    B3PureCSE pureCSE;
    ImpureBlockData *impureBlockData, data;
    B3BasicBlock *block;
    uint32_t index;
    B3Value *value;
    /// From a match to a B3Matches: what has to stand behind it, put there by finalize().
    HashMap sets;
    BitVector blocksWithSets;
    B3InsertionSet insertionSet;
    B3BlockWorklist worklist;
    SSACalculator *ssa;
    Vector(PendingResolution) pendingResolutions;
    bool changed;
} CSE;

/// Whether `candidate`, an access through the same pointer, answers `memory`.
typedef bool Filter(const B3MemoryValue *memory, const B3MemoryValue *candidate);

static B3Value *lastChild(const B3MemoryValue *memory)
{
    return memory->base.child[memory->base.shape - 1];
}

static bool hasFence(const B3MemoryValue *memory)
{
    return memory->fenceRange.begin != memory->fenceRange.end;
}

static bool isAny(B3HeapRange r)
{
    return r.begin != r.end;
}

static void MemoryValueMap_add(Arena *arena, MemoryValueMap *m, B3MemoryValue *memory)
{
    uint64_t *entry = HashMap_add(arena, &m->byPointer, (uintptr_t)lastChild(memory), 0, NULL);
    if (!*entry)
        *entry = (uintptr_t)Arena_allocate(arena, sizeof(B3Matches));
    B3Matches *matches = (B3Matches *)*entry;
    Vector_for(matches, i) {
        if (matches->data[i] == &memory->base)
            return;
    }
    Vector_append(arena, matches, &memory->base);
}

static B3MemoryValue *MemoryValueMap_find(const MemoryValueMap *m, const B3Value *pointer, Filter *filter, const B3MemoryValue *memory)
{
    const uint64_t *entry = HashMap_find(&m->byPointer, (uintptr_t)pointer);
    if (!entry)
        return NULL;
    const B3Matches *matches = (const B3Matches *)*entry;
    Vector_for(matches, i) {
        B3Value *candidate = matches->data[i];
        if (B3Opcode_isMemory(candidate->kind.opcode) && filter(memory, (B3MemoryValue *)candidate))
            return (B3MemoryValue *)candidate;
    }
    return NULL;
}

static void MemoryValueMap_removeClobbered(Arena *arena, MemoryValueMap *m, B3HeapRange writes)
{
    HashMap *map = &m->byPointer;
    uint32_t empty = 0;
    for (uint32_t e = 0; e < map->size; e++) {
        B3Matches *matches = (B3Matches *)map->entries[e].value;
        uint32_t target = 0;
        Vector_for(matches, i) {
            const B3MemoryValue *memory = (const B3MemoryValue *)matches->data[i];
            if (B3Opcode_isMemory(memory->base.kind.opcode) && (memory->isImmutable || !Range_overlaps(memory->range, writes)))
                matches->data[target++] = matches->data[i];
        }
        Vector_shrink(matches, target);
        empty += !target;
    }
    if (!empty)
        return;
    HashMap rest = { 0 };
    for (uint32_t e = 0; empty < map->size && e < map->size; e++) {
        if (((B3Matches *)map->entries[e].value)->size)
            HashMap_add(arena, &rest, map->entries[e].key, map->entries[e].value, NULL);
    }
    *map = rest;
}

static void clobber(CSE *c, ImpureBlockData *data, B3HeapRange writes)
{
    RangeSet_add(&c->arena, &data->writes, writes);
    MemoryValueMap_removeClobbered(&c->arena, &data->memoryValuesAtTail, writes);
}

static uint64_t wasmAddressKey(const B3Value *v)
{
    return ((uint64_t)v->child[0]->index << 32) | ((const B3WasmAddressValue *)v)->pinned;
}

static void summarize(CSE *c, const B3BasicBlock *block, ImpureBlockData *data)
{
    Vector_for(&block->values, i) {
        B3Value *v = block->values.data[i];
        B3Effects effects = B3Value_effects(v);
        B3MemoryValue *memory = B3Opcode_isMemory(v->kind.opcode) ? (B3MemoryValue *)v : NULL;
        if (memory && B3Opcode_isStore(v->kind.opcode) && !RangeSet_overlaps(&data->reads, memory->range) && !RangeSet_overlaps(&data->writes, memory->range)
            && (!data->fence || !hasFence(memory)))
            MemoryValueMap_add(&c->arena, &data->memoryStoresAtHead, memory);
        RangeSet_add(&c->arena, &data->reads, effects.reads);
        if (isAny(effects.writes))
            clobber(c, data, effects.writes);
        data->fence |= effects.fence;
        if (memory)
            MemoryValueMap_add(&c->arena, &data->memoryValuesAtTail, memory);
        if (v->kind.opcode == B3_WasmAddress)
            HashMap_add(&c->arena, &data->candidateWasmAddressesAtTail, wasmAddressKey(v), (uintptr_t)v, NULL);
        if (effects.writesPinned) {
            data->writesPinned = true;
            data->candidateWasmAddressesAtTail = (HashMap){ 0 };
        }
    }
}

static MemoryMatches findMemoryValue(CSE *c, const B3MemoryValue *memory, Filter *filter)
{
    MemoryMatches matches = { 0 }, none = { 0 };
    const B3Value *pointer = lastChild(memory);
    if (hasFence(memory))
        return none;
    B3MemoryValue *match = MemoryValueMap_find(&c->data.memoryValuesAtTail, pointer, filter, memory);
    if (match) {
        Vector_append(&c->arena, &matches, match);
        return matches;
    }
    if (!c->block->index || RangeSet_overlaps(&c->data.writes, memory->range))
        return none;
    B3BlockWorklist_clear(&c->worklist);
    B3BlockWorklist_pushPredecessors(&c->worklist, c->block);
    for (B3BasicBlock *block; (block = B3BlockWorklist_pop(&c->worklist));) {
        ImpureBlockData *data = &c->impureBlockData[block->index];
        match = MemoryValueMap_find(&data->memoryValuesAtTail, pointer, filter, memory);
        if (match && match != memory) {
            Vector_append(&c->arena, &matches, match);
            continue;
        }
        if (!block->index || RangeSet_overlaps(&data->writes, memory->range) || !block->predecessors.size)
            return none;
        B3BlockWorklist_pushPredecessors(&c->worklist, block);
    }
    return matches;
}

/// Whether on every way from here a store to the same place comes before anything that could see this one. The search ends at the block that computes
/// the pointer: a store there belongs to the next turn of a loop and goes to another address (Bun's fork).
static bool findStoreAfterClobber(CSE *c, const B3MemoryValue *memory, Filter *filter)
{
    const B3Value *pointer = lastChild(memory);
    if (hasFence(memory))
        return false;
    for (uint32_t i = c->index + 1; i < c->block->values.size; i++) {
        const B3Value *v = c->block->values.data[i];
        if (B3Opcode_isMemory(v->kind.opcode) && lastChild((const B3MemoryValue *)v) == pointer && filter(memory, (const B3MemoryValue *)v))
            return true;
        B3Effects effects = B3Value_effects(v);
        if (Range_overlaps(effects.reads, memory->range) || Range_overlaps(effects.writes, memory->range))
            return false;
    }
    if (!c->block->successors.size)
        return false;
    B3BlockWorklist_clear(&c->worklist);
    B3BlockWorklist_pushSuccessors(&c->worklist, c->block);
    for (const B3BasicBlock *block; (block = B3BlockWorklist_pop(&c->worklist));) {
        if (block == pointer->owner)
            return false;
        ImpureBlockData *data = &c->impureBlockData[block->index];
        const B3MemoryValue *match = MemoryValueMap_find(&data->memoryStoresAtHead, pointer, filter, memory);
        if (match && match != memory)
            continue;
        if (RangeSet_overlaps(&data->writes, memory->range) || RangeSet_overlaps(&data->reads, memory->range) || !block->successors.size)
            return false;
        B3BlockWorklist_pushSuccessors(&c->worklist, block);
    }
    return true;
}

/// Something that shows that the memory holds already what `memory` stores.
static bool holdsWhatIsStored(const B3MemoryValue *memory, const B3MemoryValue *candidate)
{
    if (candidate->offset != memory->offset)
        return false;
    B3Opcode opcode = candidate->base.kind.opcode, store = memory->base.kind.opcode;
    const B3Value *value = memory->base.child[0];
    if (opcode == store)
        return candidate->base.child[0] == value;
    if (&candidate->base != value)
        return false;
    return store == B3_Store8 ? opcode == B3_Load8Z || opcode == B3_Load8S : store == B3_Store16 ? opcode == B3_Load16Z || opcode == B3_Load16S : opcode == B3_Load;
}

/// A later store that covers `memory`. A wider one that may trap does not (Bun's fork; replay-known.tsv).
static bool overwrites(const B3MemoryValue *memory, const B3MemoryValue *candidate)
{
    return candidate->base.kind.opcode == memory->base.kind.opcode && candidate->offset == memory->offset
        && (candidate->accessWidth == memory->accessWidth || (candidate->accessWidth > memory->accessWidth && !candidate->base.kind.traps));
}

static bool givesTheLoad(const B3MemoryValue *memory, const B3MemoryValue *candidate)
{
    if (candidate->offset != memory->offset)
        return false;
    B3Opcode opcode = candidate->base.kind.opcode, load = memory->base.kind.opcode;
    if (load != B3_Load)
        return opcode == load || opcode == (load == B3_Load8Z || load == B3_Load8S ? B3_Store8 : B3_Store16);
    if (opcode != B3_Load && opcode != B3_Store)
        return false;
    B3Type type = opcode == B3_Load ? candidate->base.type : candidate->base.child[0]->type;
    return type == memory->base.type || (type == B3_Int64 && memory->base.type == B3_Int32);
}

static B3Value *addFixup(CSE *c, B3Matches *fixups, B3Opcode opcode, B3Type type, uint32_t numChildren, B3Value *const *children)
{
    B3Value *v = B3Procedure_add(c->proc, B3Kind_make(opcode), type, c->value->origin, numChildren, children);
    Vector_append(&c->arena, fixups, v);
    return v;
}

/// What the load gives when `match` answers it; what has to be computed for that goes into `fixups`.
static B3Value *replacement(CSE *c, B3MemoryValue *match, B3Matches *fixups)
{
    bool isStore = B3Opcode_isStore(match->base.kind.opcode);
    B3Value *known = isStore ? match->base.child[0] : &match->base;
    B3Opcode load = c->value->kind.opcode;
    if (load == B3_Load)
        return known->type == c->value->type ? known : addFixup(c, fixups, B3_Trunc, B3_Int32, 1, &known);
    if (!isStore)
        return known;
    if (load == B3_Load8S || load == B3_Load16S)
        return addFixup(c, fixups, load == B3_Load8S ? B3_SExt8 : B3_SExt16, B3_Int32, 1, &known);
    B3Value *mask = B3Procedure_addInt32Constant(c->proc, c->value->origin, load == B3_Load8Z ? 0xff : 0xffff);
    Vector_append(&c->arena, fixups, mask);
    return addFixup(c, fixups, B3_BitAnd, B3_Int32, 2, (B3Value *const[]){ known, mask });
}

static bool replaceMemoryValue(CSE *c, const MemoryMatches *matches)
{
    if (!matches->size)
        return false;
    c->changed = true;
    B3Procedure *p = c->proc;
    if (matches->size == 1) {
        B3MemoryValue *match = matches->data[0];
        B3_check(Dominators_dominates(c->dominators, match->base.owner->index, c->block->index), "a match that does not dominate");
        B3Matches extras = { 0 };
        B3Value *value = replacement(c, match, &extras);
        Vector_for(&extras, i)
            B3InsertionSet_insertValue(&c->insertionSet, c->index, extras.data[i]);
        B3Value_replaceWithIdentity(c->value, value);
        return true;
    }
    uint32_t variable = SSACalculator_newVariable(c->ssa);
    B3Value *placeholder = B3Procedure_addBottom(p, c->value->origin, c->value->type);
    B3InsertionSet_insertValue(&c->insertionSet, c->index, placeholder);
    Vector_for(matches, i) {
        B3MemoryValue *match = matches->data[i];
        BitVector_set(&c->arena, &c->blocksWithSets, match->base.owner->index);
        uint64_t *extras = HashMap_add(&c->arena, &c->sets, (uintptr_t)match, 0, NULL);
        if (!*extras)
            *extras = (uintptr_t)Arena_allocate(&c->arena, sizeof(B3Matches));
        SSACalculator_newDef(c->ssa, variable, match->base.owner->index, replacement(c, match, (B3Matches *)*extras));
    }
    B3Value_replaceWithIdentity(c->value, placeholder);
    PendingResolution resolution = { placeholder, c->block, variable };
    Vector_append(&c->arena, &c->pendingResolutions, resolution);
    B3_check(variable == c->pendingResolutions.size - 1, "a variable for each resolution");
    return true;
}

static void processWasmAddressValue(CSE *c)
{
    B3Value *v = c->value;
    uint64_t pointer = wasmAddressKey(v);
    const uint64_t *known = HashMap_find(&c->data.candidateWasmAddressesAtTail, pointer);
    if (known) {
        B3Value_replaceWithIdentity(v, (B3Value *)*known);
        c->changed = true;
        return;
    }
    HashMap_add(&c->arena, &c->data.candidateWasmAddressesAtTail, pointer, (uintptr_t)v, NULL);
    if (c->data.writesPinned)
        return;
    uint32_t dominator = Dominators_idom(c->dominators, c->block->index);
    for (; dominator != NoNode; dominator = Dominators_idom(c->dominators, dominator)) {
        known = HashMap_find(&c->impureBlockData[dominator].candidateWasmAddressesAtTail, pointer);
        if (known)
            break;
    }
    if (dominator == NoNode)
        return;
    B3BlockWorklist_clear(&c->worklist);
    B3BlockWorklist_pushPredecessors(&c->worklist, c->block);
    for (const B3BasicBlock *block; (block = B3BlockWorklist_pop(&c->worklist));) {
        if (block->index == dominator)
            continue;
        if (c->impureBlockData[block->index].writesPinned)
            return;
        B3BlockWorklist_pushPredecessors(&c->worklist, block);
    }
    B3Value_replaceWithIdentity(v, (B3Value *)*known);
    c->changed = true;
}

static void process(CSE *c)
{
    B3Value *v = c->value;
    B3Value_performSubstitution(v);
    if (B3PureCSE_process(&c->pureCSE, v, c->dominators)) {
        c->changed = true;
        return;
    }
    if (v->kind.opcode == B3_WasmAddress) {
        processWasmAddressValue(c);
        return;
    }
    B3Effects effects = B3Value_effects(v);
    if (effects.writesPinned) {
        c->data.writesPinned = true;
        c->data.candidateWasmAddressesAtTail = (HashMap){ 0 };
    }
    B3MemoryValue *memory = B3Opcode_isMemory(v->kind.opcode) ? (B3MemoryValue *)v : NULL;
    bool isStore = B3Opcode_isStore(v->kind.opcode), isLoad = B3Opcode_isLoad(v->kind.opcode);
    if (isStore && findMemoryValue(c, memory, holdsWhatIsStored).size) {
        B3Value_replaceWithNop(v);
        c->changed = true;
        return;
    }
    if (isAny(effects.writes))
        clobber(c, &c->data, effects.writes);
    if (isStore) {
        if (!v->kind.traps && findStoreAfterClobber(c, memory, overwrites)) {
            B3Value_replaceWithNop(v);
            c->changed = true;
        } else
            MemoryValueMap_add(&c->arena, &c->data.memoryValuesAtTail, memory);
    } else if (isLoad) {
        MemoryMatches matches = findMemoryValue(c, memory, givesTheLoad);
        if (!replaceMemoryValue(c, &matches))
            MemoryValueMap_add(&c->arena, &c->data.memoryValuesAtTail, memory);
    }
    RangeSet_add(&c->arena, &c->data.reads, effects.reads);
}

static void performCSE(CSE *c, const BitVector *filter)
{
    CFG cfg = B3Procedure_cfg(c->proc);
    NodeList order = { 0 };
    CFG_blocksInPostOrder(&c->arena, &cfg, &order);
    for (uint32_t b = order.size; b--;) {
        if (filter && !BitVector_get(filter, order.data[b]))
            continue;
        c->block = c->proc->blocks.data[order.data[b]];
        c->data = (ImpureBlockData){ 0 };
        for (c->index = 0; c->index < c->block->values.size; c->index++) {
            c->value = c->block->values.data[c->index];
            process(c);
        }
        B3InsertionSet_execute(&c->insertionSet, c->block);
        c->impureBlockData[c->block->index] = c->data;
    }
}

static void *makePhi(void *data, uint32_t variable, uint32_t block)
{
    (void)block;
    CSE *c = data;
    const B3Value *placeholder = c->pendingResolutions.data[variable].placeholder;
    return B3Procedure_add(c->proc, B3Kind_make(B3_Phi), placeholder->type, placeholder->origin, 0, NULL);
}

static void insertExtras(CSE *c, const B3BasicBlock *block)
{
    if (!BitVector_get(&c->blocksWithSets, block->index))
        return;
    Vector_for(&block->values, i) {
        const uint64_t *entry = HashMap_find(&c->sets, (uintptr_t)block->values.data[i]);
        if (!entry)
            continue;
        const B3Matches *extras = (const B3Matches *)*entry;
        Vector_for(extras, e)
            B3InsertionSet_insertValue(&c->insertionSet, i + 1, extras->data[e]);
    }
}

static void insertUpsilons(CSE *c, const B3BasicBlock *block)
{
    if (!block->values.size)
        return;
    uint32_t index = block->values.size - 1, count;
    B3Origin origin = Vector_last(&block->values)->origin;
    Vector_for(&block->successors, s) {
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(c->ssa, block->successors.data[s].block->index, &count);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t variable = phis[i]->variable;
            const SSACalculatorDef *reaching = SSACalculator_reachingDefAtTail(c->ssa, block->index, variable);
            B3Value *child = reaching ? B3Value_foldIdentity(reaching->value)
                : B3InsertionSet_insertBottom(&c->insertionSet, index, origin, c->pendingResolutions.data[variable].placeholder->type);
            B3Value *upsilon = B3Procedure_add(c->proc, B3Kind_make(B3_Upsilon), B3_Void, origin, 1, &child);
            ((B3UpsilonValue *)upsilon)->phi = phis[i]->value;
            B3InsertionSet_insertValue(&c->insertionSet, index, upsilon);
        }
    }
}

static B3Value *reachingValue(CSE *c, const PendingResolution *resolution)
{
    uint32_t count;
    SSACalculatorDef *const *phis = SSACalculator_phisForBlock(c->ssa, resolution->useBlock->index, &count);
    for (uint32_t i = 0; i < count; i++) {
        if (phis[i]->variable == resolution->variable)
            return phis[i]->value;
    }
    const SSACalculatorDef *def = SSACalculator_reachingDefAtHead(c->ssa, resolution->useBlock->index, resolution->variable);
    B3_check(def, "no def reaches a load that was taken out");
    return def->value;
}

static void finalize(CSE *c)
{
    if (!c->pendingResolutions.size)
        return;
    B3Procedure *p = c->proc;
    SSACalculator_computePhis(c->ssa, makePhi, c);
    CFG cfg = B3Procedure_cfg(p);
    NodeList order = { 0 };
    CFG_blocksInPreOrder(&c->arena, &cfg, &order);
    Vector_for(&order, b) {
        B3BasicBlock *block = p->blocks.data[order.data[b]];
        uint32_t count;
        SSACalculatorDef *const *phis = SSACalculator_phisForBlock(c->ssa, block->index, &count);
        for (uint32_t i = 0; i < count; i++)
            B3InsertionSet_insertValue(&c->insertionSet, 0, phis[i]->value);
        insertExtras(c, block);
        insertUpsilons(c, block);
        B3InsertionSet_execute(&c->insertionSet, block);
    }
    Vector_for(&c->pendingResolutions, i) {
        const PendingResolution *resolution = &c->pendingResolutions.data[i];
        B3Value_replaceWithIdentity(resolution->placeholder, B3Value_foldIdentity(reachingValue(c, resolution)));
    }
}

static void run(CSE *c)
{
    B3Procedure *p = c->proc;
    B3_breakCriticalEdges(p);
    B3Procedure_resetValueOwners(p);
    c->dominators = B3Procedure_dominators(p);
    c->impureBlockData = Arena_allocate(&c->arena, p->blocks.size * sizeof *c->impureBlockData);
    CFG cfg = B3Procedure_cfg(p);
    c->ssa = SSACalculator_new(&c->arena, &cfg, c->dominators);
    B3PureCSE_init(&c->pureCSE, &c->arena);
    B3BlockWorklist_init(&c->worklist, &c->arena, p);
    B3InsertionSet_init(&c->insertionSet, p);
    Vector_for(&p->blocks, b) {
        if (p->blocks.data[b])
            summarize(c, p->blocks.data[b], &c->impureBlockData[b]);
    }
    performCSE(c, NULL);
    const NaturalLoops *loops = B3Procedure_naturalLoops(p);
    if (loops->loops.size) {
        BitVector loopBlocks = { 0 };
        Vector_for(&loops->loops, l) {
            Vector_for(&loops->loops.data[l].body, i)
                BitVector_set(&c->arena, &loopBlocks, loops->loops.data[l].body.data[i]);
        }
        B3PureCSE_clear(&c->pureCSE);
        performCSE(c, &loopBlocks);
    }
    finalize(c);
}

bool B3_eliminateCommonSubexpressions(B3Procedure *p)
{
    B3PhaseScope_begin(p, "eliminateCommonSubexpressions");
    CSE c = { .proc = p };
    Arena_begin(&c.arena);
    run(&c);
    Arena_end(&c.arena);
    B3PhaseScope_end(p);
    return c.changed;
}
