/// JavaScriptCore: b3/B3MoveConstants.cpp (BSD, two clauses). Where a constant comes into being: once, as high and as seldom as its users allow, and out of a table when the processor has no
/// instruction for it. Written anew in C.
#include "B3Lowering.h"

typedef bool ConstantFilter(const B3Value *v);
typedef Vector(B3Value *) Materializations;

typedef struct ConstantMover {
    B3Procedure *proc;
    B3InsertionSet insertionSet;
    /// Of one round.
    Arena scratch;
    ConstantFilter *filter;
    const Dominators *dominators;
    KeyMap valueForConstant;
    Materializations *materializations;
    B3BasicBlock *block;
    uint32_t valueIndex;
} ConstantMover;

static bool isHeavy(const B3Value *v) { return v->kind.opcode == B3_ConstDouble || v->kind.opcode == B3_Const128; }

static bool isLight(const B3Value *v)
{
    B3Opcode o = v->kind.opcode;
    return o == B3_Const32 || o == B3_ConstFloat || o == B3_Const64 || o == B3_ArgumentReg;
}

static KeyMapEntry *addKey(Arena *arena, KeyMap *map, const B3Value *v, bool *isNew)
{
    B3ValueKey key = B3Value_key(v);
    KeyMapEntry *entry = KeyMap_add(arena, map, B3ValueKey_hash(&key), &key, isNew);
    if (*isNew) {
        B3ValueKey *copy = Arena_allocate(arena, sizeof *copy);
        *copy = key;
        entry->key = copy;
    }
    return entry;
}

static KeyMapEntry *findKey(const KeyMap *map, const B3Value *v)
{
    B3ValueKey key = B3Value_key(v);
    return KeyMap_find(map, B3ValueKey_hash(&key), &key);
}

static B3BasicBlock *idom(const ConstantMover *m, const B3BasicBlock *block)
{
    uint32_t above = Dominators_idom(m->dominators, block->index);
    return above == NoNode ? NULL : m->proc->blocks.data[above];
}

static void findOwners(ConstantMover *m)
{
    Vector_for(&m->proc->blocks, b) {
        B3BasicBlock *block = m->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value **children = B3Value_children(block->values.data[i]);
            uint32_t count = B3Value_numChildren(block->values.data[i]);
            for (uint32_t c = 0; c < count; c++) {
                B3Value *child = children[c];
                if (!m->filter(child))
                    continue;
                bool isNew;
                KeyMapEntry *entry = addKey(&m->scratch, &m->valueForConstant, child, &isNew);
                if (isNew) {
                    entry->value = (uintptr_t)child;
                    child->owner = block;
                    continue;
                }
                children[c] = child = (B3Value *)entry->value;
                while (!Dominators_dominates(m->dominators, child->owner->index, block->index))
                    child->owner = idom(m, child->owner);
            }
        }
    }
    for (uint32_t i = 0; i < m->valueForConstant.size; i++) {
        B3Value *v = (B3Value *)m->valueForConstant.entries[i].value;
        for (B3BasicBlock *block = v->owner; block; block = idom(m, block)) {
            if (block->frequency < v->owner->frequency)
                v->owner = block;
        }
        Vector_append(&m->scratch, &m->materializations[v->owner->index], v);
    }
}

static void takeOut(ConstantMover *m)
{
    Vector_for(&m->proc->blocks, b) {
        B3BasicBlock *block = m->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (!m->filter(v))
                continue;
            KeyMapEntry *entry = findKey(&m->valueForConstant, v);
            if (entry && (B3Value *)entry->value == v)
                block->values.data[i] = B3Procedure_add(m->proc, B3Kind_make(B3_Nop), B3_Void, v->origin, 0, NULL);
            else
                B3Value_replaceWithNopIgnoringType(v);
        }
    }
}

/// The highest block that has one wins, in a block the first.
static B3Value *findBestConstant(const ConstantMover *m, bool (*predicate)(const B3Value *candidate, const void *data), const void *data)
{
    B3Value *result = NULL;
    for (uint32_t b = m->block->index; b != NoNode; b = Dominators_idom(m->dominators, b)) {
        const Materializations *list = &m->materializations[b];
        Vector_for(list, i) {
            if (predicate(list->data[i], data)) {
                result = list->data[i];
                break;
            }
        }
    }
    return result;
}

static void materialize(ConstantMover *m, B3Value *child)
{
    if (!m->filter(child) || child->owner != m->block)
        return;
    B3InsertionSet_insertValue(&m->insertionSet, m->valueIndex, child);
    child->owner = NULL;
}

/// Load(p, offset = c) is Load(q, offset = c + p - q).
static int64_t desiredOffset(const B3MemoryValue *memory, const B3Value *otherPointer)
{
    const B3Value *pointer = *B3MemoryValue_pointer((B3MemoryValue *)memory);
    return (int64_t)((uint64_t)(int64_t)memory->offset + (uint64_t)B3Value_asInt64(pointer) - (uint64_t)B3Value_asInt64(otherPointer));
}

static bool isPointerInReach(const B3Value *candidate, const void *memory)
{
    return B3Value_hasInt64(candidate) && B3MemoryValue_isLegalOffset(memory, desiredOffset(memory, candidate));
}

static bool isAddendOrItsOpposite(const B3Value *candidate, const void *data)
{
    const B3Value *addend = data;
    if (candidate->type != addend->type || !B3Value_hasInt(candidate))
        return false;
    return candidate == addend || (uint64_t)B3Value_asInt(candidate) == 0 - (uint64_t)B3Value_asInt(addend);
}

static void takeNearPointer(ConstantMover *m, B3MemoryValue *memory)
{
    B3Value **pointer = B3MemoryValue_pointer(memory);
    if (!B3Value_hasInt64(*pointer) || !m->filter(*pointer))
        return;
    B3Value *best = findBestConstant(m, isPointerInReach, memory);
    if (!best)
        return;
    int32_t offset = (int32_t)desiredOffset(memory, best);
    *pointer = best;
    memory->offset = offset;
}

static void takeOppositeAddend(ConstantMover *m, B3Value *v)
{
    B3Value *addend = v->child[1];
    if (!B3Value_hasInt(addend) || !m->filter(addend) || AirArg_isValidImmForm(B3Value_asInt(addend)))
        return;
    B3Value *best = findBestConstant(m, isAddendOrItsOpposite, addend);
    if (!best || best == addend)
        return;
    materialize(m, v->child[0]);
    materialize(m, best);
    B3Kind kind = B3Kind_make(v->kind.opcode == B3_Add ? B3_Sub : B3_Add);
    B3Value_replaceWithIdentity(v, B3InsertionSet_insertNew(&m->insertionSet, m->valueIndex, kind, v->origin, v->child[0], best, NULL));
}

static void putBack(ConstantMover *m)
{
    Vector_for(&m->proc->blocks, b) {
        B3BasicBlock *block = m->block = m->proc->blocks.data[b];
        if (!block)
            continue;
        for (m->valueIndex = 0; m->valueIndex < block->values.size; m->valueIndex++) {
            B3Value *v = block->values.data[m->valueIndex];
            B3MemoryValue *memory = B3Value_asMemory(v);
            if (memory)
                takeNearPointer(m, memory);
            else if (v->kind.opcode == B3_Add || v->kind.opcode == B3_Sub)
                takeOppositeAddend(m, v);
            B3Value **children = B3Value_children(v);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++)
                materialize(m, children[c]);
        }
        const Materializations *list = &m->materializations[block->index];
        Vector_for(list, i) {
            if (list->data[i]->owner)
                B3InsertionSet_insertValue(&m->insertionSet, block->values.size - 1, list->data[i]);
        }
        B3InsertionSet_execute(&m->insertionSet, block);
    }
}

static void hoistConstants(ConstantMover *m, ConstantFilter *filter)
{
    Arena_begin(&m->scratch);
    m->filter = filter;
    m->dominators = B3Procedure_dominators(m->proc);
    m->valueForConstant = (KeyMap){ .equal = B3ValueKey_equal };
    m->materializations = Arena_allocate(&m->scratch, m->proc->blocks.size * sizeof *m->materializations);
    findOwners(m);
    takeOut(m);
    putBack(m);
    Arena_end(&m->scratch);
}

static bool goesInTable(const B3Value *v)
{
    const B3ConstValue *constant = (const B3ConstValue *)v;
    if (v->kind.opcode == B3_ConstDouble)
        return !AirArg_isValidFPImm64Form((int64_t)constant->bits);
    if (v->kind.opcode == B3_Const128)
        return !AirArg_isValidFPImm128Form(constant->v128[0], constant->v128[1]);
    return false;
}

/// First the vectors, then the doubles.
static size_t offsetInTable(const B3ValueKey *key, uint32_t indexInKind, uint32_t v128Size)
{
    return key->kind.opcode == B3_Const128 ? 2 * sizeof(uint64_t) * indexInKind : 2 * sizeof(uint64_t) * v128Size + sizeof(double) * indexInKind;
}

/// A stackmap that takes its operand anywhere gets the constant as it is.
static void keepForStackmaps(ConstantMover *m, BitVector *offLimits)
{
    Vector_for(&m->proc->blocks, b) {
        B3BasicBlock *block = m->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (!B3Opcode_isStackmap(v->kind.opcode))
                continue;
            Vector_for(&v->list, c) {
                B3ValueRepKind rep = B3StackmapValue_rep((const B3StackmapValue *)v, c).kind;
                if ((rep != B3ValueRep_WarmAny && rep != B3ValueRep_ColdAny && rep != B3ValueRep_LateColdAny) || !goesInTable(v->list.data[c]) || v->list.data[c]->type == B3_V128)
                    continue;
                B3Value *copy = B3Procedure_addFPConstantBits(m->proc, v->origin, B3_Double, ((const B3ConstValue *)v->list.data[c])->bits);
                v->list.data[c] = B3InsertionSet_insertValue(&m->insertionSet, i, copy);
                BitVector_set(&m->scratch, offLimits, copy->index);
            }
        }
        B3InsertionSet_execute(&m->insertionSet, block);
    }
}

static void lowerMaterializationCostHeavyConstants(ConstantMover *m)
{
    Arena_begin(&m->scratch);
    uint32_t doubleSize = 0, v128Size = 0;
    KeyMap table = { .equal = B3ValueKey_equal };
    Vector_for(&m->proc->values, i) {
        const B3Value *v = m->proc->values.data[i];
        if (!v || !goesInTable(v))
            continue;
        bool isNew;
        KeyMapEntry *entry = addKey(&m->scratch, &table, v, &isNew);
        if (isNew)
            entry->value = v->kind.opcode == B3_Const128 ? v128Size++ : doubleSize++;
    }
    uint8_t *section = B3Procedure_addDataSection(m->proc, 2 * sizeof(uint64_t) * v128Size + sizeof(double) * doubleSize);
    for (uint32_t i = 0; i < table.size; i++) {
        const B3ValueKey *key = table.entries[i].key;
        memcpy(section + offsetInTable(key, (uint32_t)table.entries[i].value, v128Size), key->bits, key->kind.opcode == B3_Const128 ? 2 * sizeof(uint64_t) : sizeof(double));
    }

    BitVector offLimits = { 0 };
    keepForStackmaps(m, &offLimits);

    Vector_for(&m->proc->blocks, b) {
        B3BasicBlock *block = m->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (!goesInTable(v) || BitVector_get(&offLimits, v->index))
                continue;
            const KeyMapEntry *entry = findKey(&table, v);
            size_t offset = offsetInTable(entry->key, (uint32_t)entry->value, v128Size);
            if (offset > INT32_MAX)
                continue;
            B3Value *base = B3InsertionSet_insertValue(&m->insertionSet, i, B3Procedure_addPointerConstant(m->proc, v->origin, section));
            B3Value *load = B3InsertionSet_insertValue(&m->insertionSet, i, B3Procedure_add(m->proc, B3Kind_make(B3_Load), v->type, v->origin, 1, &base));
            ((B3MemoryValue *)load)->offset = (int32_t)offset;
            B3Value_replaceWithIdentity(v, load);
        }
        B3InsertionSet_execute(&m->insertionSet, block);
    }
    Arena_end(&m->scratch);
}

void B3_moveConstants(B3Procedure *p)
{
    B3PhaseScope_begin(p, "moveConstants");
    ConstantMover m = { .proc = p };
    B3InsertionSet_init(&m.insertionSet, p);
    hoistConstants(&m, isHeavy);
    lowerMaterializationCostHeavyConstants(&m);
    hoistConstants(&m, isLight);
    B3PhaseScope_end(p);
}
