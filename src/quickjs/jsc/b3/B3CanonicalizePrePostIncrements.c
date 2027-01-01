/// JavaScriptCore: b3/B3CanonicalizePrePostIncrements.cpp (BSD, two clauses). arm64: an addition to a pointer goes beside the load or store that uses the pointer, so that both become one
/// instruction. Only useB3CanonicalizePrePostIncrements asks for it, and that is off. Written anew in C.
#include "B3Lowering.h"

const Dominators *B3Procedure_backwardsDominators(B3Procedure *p)
{
    if (!p->backwardsDominators) {
        CFG cfg = B3Procedure_cfg(p), backwards = BackwardsGraph_new(p->arena, &cfg);
        p->backwardsDominators = Dominators_new(p->arena, &backwards);
    }
    return p->backwardsDominators;
}

typedef Vector(B3Value *) Values;
typedef Vector(B3MemoryValue *) Memories;

typedef struct IncrementFinder {
    B3Procedure *proc;
    Arena scratch;
    uint32_t numValues;
    /// By the number of the value: the loads and stores at distance 0 of a base, those that use an address, and the candidates of a load or store.
    Memories *baseToMemories;
    Values *addressUses, *postIndexCandidates, *preIndexCandidates;
    BitVector isAddress, handledValues;
    uint32_t *memoryToIndex;
    /// The additions of a base, in the order of their finding.
    Values *baseToAddresses;
    /// By the number of the block, each load or store once.
    Memories *blockToPrePostIndexCandidates;
    const Dominators *dominators, *backwardsDominators;
} IncrementFinder;

static void addCandidate(IncrementFinder *f, B3MemoryValue *memory)
{
    Memories *list = &f->blockToPrePostIndexCandidates[memory->base.owner->index];
    Vector_for(list, i) {
        if (list->data[i] == memory)
            return;
    }
    Vector_append(&f->scratch, list, memory);
}

static void findMemory(IncrementFinder *f, B3MemoryValue *memory, uint32_t index)
{
    B3Type type = memory->base.kind.opcode == B3_Load ? memory->base.type : memory->base.child[0]->type;
    if (!B3Type_isInt(type))
        return;
    const B3Value *base = *B3MemoryValue_pointer(memory);
    f->memoryToIndex[memory->base.index] = index;
    if (!memory->offset) {
        Vector_append(&f->scratch, &f->baseToMemories[base->index], memory);
        return;
    }
    const Values *addresses = &f->baseToAddresses[base->index];
    Vector_for(addresses, i) {
        B3Value *address = addresses->data[i];
        if ((int32_t)B3Value_asInt64(address->child[1]) != memory->offset || f->addressUses[address->index].size)
            continue;
        Vector_append(&f->scratch, &f->preIndexCandidates[memory->base.index], address);
        addCandidate(f, memory);
    }
}

static void findAddress(IncrementFinder *f, B3Value *address)
{
    const B3Value *base = address->child[0], *offset = address->child[1];
    if (!B3Value_hasInt64(offset) || address->type != B3_Int64 || (int32_t)B3Value_asInt64(offset) != B3Value_asInt64(offset) || !AirArg_isValidIncrementIndexForm(B3Value_asInt64(offset)))
        return;
    BitVector_set(&f->scratch, &f->isAddress, address->index);
    Vector_append(&f->scratch, &f->baseToAddresses[base->index], address);
    const Memories *memories = &f->baseToMemories[base->index];
    Vector_for(memories, i) {
        Vector_append(&f->scratch, &f->postIndexCandidates[memories->data[i]->base.index], address);
        addCandidate(f, memories->data[i]);
    }
}

static bool controlEquivalent(const IncrementFinder *f, const B3Value *a, const B3Value *b)
{
    return Dominators_dominates(f->dominators, a->owner->index, b->owner->index)
        && Dominators_dominates(f->backwardsDominators, SingleRootGraph_node(b->owner->index), SingleRootGraph_node(a->owner->index));
}

static bool dominatesAll(const IncrementFinder *f, const B3BasicBlock *block, const Values *uses)
{
    Vector_for(uses, i) {
        if (!Dominators_dominates(f->dominators, block->index, uses->data[i]->owner->index))
            return false;
    }
    return true;
}

/// The addition moves down, right in front of the load or store that has the same distance.
static bool tryPreIndexTransform(IncrementFinder *f, B3InsertionSet *insertionSet, B3MemoryValue *memory)
{
    const Values *candidates = &f->preIndexCandidates[memory->base.index];
    Vector_for(candidates, c) {
        B3Value *address = candidates->data[c];
        const Values *uses = &f->addressUses[address->index];
        if (BitVector_get(&f->handledValues, address->index) || !controlEquivalent(f, address, &memory->base) || !dominatesAll(f, memory->base.owner, uses))
            continue;
        uint32_t index = f->memoryToIndex[memory->base.index];
        B3Value *newAddress = B3InsertionSet_insertNew(insertionSet, index, B3Kind_make(B3_Add), memory->base.origin, address->child[0], address->child[1], NULL);
        Vector_for(uses, u) {
            B3Value **children = B3Value_children(uses->data[u]);
            for (uint32_t i = 0; i < B3Value_numChildren(uses->data[u]); i++) {
                if (children[i] == address)
                    children[i] = newAddress;
            }
        }
        B3Value_replaceWithNopIgnoringType(address);
        BitVector_set(&f->scratch, &f->handledValues, address->index);
        return true;
    }
    return false;
}

/// The addition moves up, right in front of the load or store at distance 0.
static void postIndexTransform(IncrementFinder *f, B3InsertionSet *insertionSet, B3MemoryValue *memory)
{
    const Values *candidates = &f->postIndexCandidates[memory->base.index];
    Vector_for(candidates, c) {
        B3Value *address = candidates->data[c];
        if (BitVector_get(&f->handledValues, address->index) || !controlEquivalent(f, &memory->base, address))
            continue;
        uint32_t index = f->memoryToIndex[memory->base.index];
        B3Value *newOffset = B3InsertionSet_insertIntConstant(insertionSet, index, memory->base.origin, B3_Int64, B3Value_asInt(address->child[1]));
        B3Value_replaceWithIdentity(address, B3InsertionSet_insertNew(insertionSet, index, B3Kind_make(B3_Add), memory->base.origin, address->child[0], newOffset, NULL));
        BitVector_set(&f->scratch, &f->handledValues, address->index);
    }
}

bool B3_canonicalizePrePostIncrements(B3Procedure *p)
{
    if (!B3_isARM64)
        return false;
    B3PhaseScope_begin(p, "canonicalizePrePostIncrements");
    IncrementFinder f = { .proc = p, .numValues = p->values.size };
    Arena_begin(&f.scratch);
    B3Procedure_resetValueOwners(p);
    f.dominators = B3Procedure_dominators(p);
    f.backwardsDominators = B3Procedure_backwardsDominators(p);
#define TABLE(field, count) f.field = Arena_allocate(&f.scratch, ((count) + 1) * sizeof *f.field)
    TABLE(baseToMemories, f.numValues);
    TABLE(addressUses, f.numValues);
    TABLE(postIndexCandidates, f.numValues);
    TABLE(preIndexCandidates, f.numValues);
    TABLE(memoryToIndex, f.numValues);
    TABLE(baseToAddresses, f.numValues);
    TABLE(blockToPrePostIndexCandidates, p->blocks.size);
#undef TABLE

    NodeList order = { 0 };
    CFG cfg = B3Procedure_cfg(p);
    CFG_blocksInPreOrder(&f.scratch, &cfg, &order);
    Vector_for(&order, b) {
        const B3BasicBlock *block = p->blocks.data[order.data[b]];
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Load || v->kind.opcode == B3_Store)
                findMemory(&f, (B3MemoryValue *)v, i);
            else if (v->kind.opcode == B3_Add)
                findAddress(&f, v);
            B3Value **children = B3Value_children(v);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                if (BitVector_get(&f.isAddress, children[c]->index))
                    Vector_append(&f.scratch, &f.addressUses[children[c]->index], v);
            }
        }
    }

    B3InsertionSet insertionSet;
    B3InsertionSet_init(&insertionSet, p);
    uint32_t numBlocks = p->blocks.size;
    for (uint32_t b = 0; b < numBlocks; b++) {
        const Memories *memories = &f.blockToPrePostIndexCandidates[b];
        Vector_for(memories, i) {
            if (!tryPreIndexTransform(&f, &insertionSet, memories->data[i]))
                postIndexTransform(&f, &insertionSet, memories->data[i]);
        }
        if (p->blocks.data[b])
            B3InsertionSet_execute(&insertionSet, p->blocks.data[b]);
    }
    Arena_end(&f.scratch);
    B3PhaseScope_end(p);
    return true;
}
