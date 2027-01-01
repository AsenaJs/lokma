/// JavaScriptCore: b3/B3PureCSE.cpp, B3BlockWorklist.h (BSD, two clauses). The same pure value twice, written anew in C.
#include "B3Phases.h"

bool B3ValueKey_equal(const void *a, const void *b)
{
    const B3ValueKey *x = a, *y = b;
    return x->kind.opcode == y->kind.opcode && x->kind.isChill == y->kind.isChill && x->kind.traps == y->kind.traps
        && x->kind.isCloningForbidden == y->kind.isCloningForbidden && x->type == y->type
        && !memcmp(x->child, y->child, sizeof x->child) && !memcmp(x->bits, y->bits, sizeof x->bits);
}

void B3PureCSE_init(B3PureCSE *c, Arena *arena)
{
    *c = (B3PureCSE){ .arena = arena, .map.equal = B3ValueKey_equal };
}

void B3PureCSE_clear(B3PureCSE *c)
{
    B3PureCSE_init(c, c->arena);
}

static bool isAvailable(const B3Value *match, const B3BasicBlock *block, const Dominators *dominators)
{
    return match->owner && match->owner->index != UINT32_MAX && block && block->index != UINT32_MAX
        && Dominators_dominates(dominators, match->owner->index, block->index);
}

B3Value *B3PureCSE_findMatch(const B3PureCSE *c, const B3ValueKey *key, const B3BasicBlock *block, const Dominators *dominators)
{
    if (!block || block->index == UINT32_MAX || !B3ValueKey_isThere(key))
        return NULL;
    KeyMapEntry *entry = KeyMap_find(&c->map, B3ValueKey_hash(key), key);
    if (!entry)
        return NULL;
    const B3Matches *matches = (const B3Matches *)entry->value;
    Vector_for(matches, i) {
        if (isAvailable(matches->data[i], block, dominators))
            return matches->data[i];
    }
    return NULL;
}

bool B3PureCSE_process(B3PureCSE *c, B3Value *v, const Dominators *dominators)
{
    if (!v->owner || v->owner->index == UINT32_MAX || v->kind.opcode == B3_Identity || B3Value_isConstant(v))
        return false;
    B3ValueKey key = B3Value_key(v);
    if (!B3ValueKey_isThere(&key))
        return false;
    uint64_t hash = B3ValueKey_hash(&key);
    KeyMapEntry *entry = KeyMap_find(&c->map, hash, &key);
    if (!entry) {
        B3ValueKey *copy = Arena_allocate(c->arena, sizeof *copy);
        *copy = key;
        entry = KeyMap_add(c->arena, &c->map, hash, copy, NULL);
        entry->value = (uintptr_t)Arena_allocate(c->arena, sizeof(B3Matches));
    }
    B3Matches *matches = (B3Matches *)entry->value;
    Vector_for(matches, i) {
        B3Value *match = matches->data[i];
        if (match == v)
            return false;
        if (isAvailable(match, v->owner, dominators)) {
            B3Value_replaceWithIdentity(v, match);
            return true;
        }
    }
    Vector_append(c->arena, matches, v);
    return false;
}

bool B3_pureCSE(B3Procedure *p)
{
    B3PhaseScope_begin(p, "pureCSE");
    B3Procedure_resetValueOwners(p);
    Arena scratch;
    Arena_begin(&scratch);
    const Dominators *dominators = B3Procedure_dominators(p);
    CFG cfg = B3Procedure_cfg(p);
    NodeList order = { 0 };
    CFG_blocksInPreOrder(&scratch, &cfg, &order);
    B3PureCSE cse;
    B3PureCSE_init(&cse, &scratch);
    bool result = false;
    Vector_for(&order, b) {
        B3BasicBlock *block = p->blocks.data[order.data[b]];
        Vector_for(&block->values, i) {
            result |= B3Value_performSubstitution(block->values.data[i]);
            result |= B3PureCSE_process(&cse, block->values.data[i], dominators);
        }
    }
    Arena_end(&scratch);
    B3PhaseScope_end(p);
    return result;
}

void B3BlockWorklist_init(B3BlockWorklist *w, Arena *arena, const B3Procedure *p)
{
    *w = (B3BlockWorklist){ .arena = arena, .proc = p };
    IndexSparseSet_init(arena, &w->seen, p->blocks.size);
}

void B3BlockWorklist_pushSuccessors(B3BlockWorklist *w, const B3BasicBlock *block)
{
    Vector_for(&block->successors, i)
        B3BlockWorklist_push(w, block->successors.data[i].block);
}

void B3BlockWorklist_pushPredecessors(B3BlockWorklist *w, const B3BasicBlock *block)
{
    Vector_for(&block->predecessors, i)
        B3BlockWorklist_push(w, block->predecessors.data[i]);
}
