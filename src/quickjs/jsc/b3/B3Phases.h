#ifndef LOKMA_B3_PHASES_H
#define LOKMA_B3_PHASES_H
/// What phases of B3 lend to each other, beyond border 2.1 (b3.h). JavaScriptCore: b3/B3PureCSE.h, B3EliminateDeadCode.h, B3BlockWorklist.h, B3GenericBlockInsertionSet.h, B3ValueKey.h
/// (BSD, two clauses), written anew in C.
#include "B3Internal.h"

/// Two places differ from JavaScriptCore, where a use can come to stand before its def, or a load before a write: eliminateCommonSubexpressions forgets its pure values before it looks at the
/// loops again; ensureLoopPreHeaders does not take a block that ends in a patchpoint for a pre-header.

/// ValueKey::operator==, for a KeyMap whose keys are B3ValueKey.
bool B3ValueKey_equal(const void *a, const void *b);
/// ValueKey::operator bool: false for a value that has no key.
static inline bool B3ValueKey_isThere(const B3ValueKey *k) { return k->kind.opcode != B3_Oops; }

/// B3::PureCSE. The map holds numbers of values: who has deleted values since the last walk calls B3PureCSE_clear(). Owners have to be right (B3Procedure_resetValueOwners());
/// a value whose owner is NULL, or a block that is not in the procedure yet, is passed over.
typedef Vector(B3Value *) B3Matches;
typedef struct B3PureCSE { Arena *arena; KeyMap map; } B3PureCSE;
void B3PureCSE_init(B3PureCSE *c, Arena *arena);
void B3PureCSE_clear(B3PureCSE *c);
B3Value *B3PureCSE_findMatch(const B3PureCSE *c, const B3ValueKey *key, const B3BasicBlock *block, const Dominators *dominators);
/// True if the value became an Identity (or a Nop, when it gives nothing) of one that dominates it.
bool B3PureCSE_process(B3PureCSE *c, B3Value *v, const Dominators *dominators);
/// The phase `pureCSE`.
bool B3_pureCSE(B3Procedure *p);

/// eliminateDeadCode without its PhaseScope, for reduceStrength.
bool B3_eliminateDeadCodeImpl(B3Procedure *p);

/// deleteVariable for every variable whose number is not in `live`, and deleteAllVariables when none is left.
void B3Procedure_deleteVariablesBut(B3Procedure *p, const BitVector *live);

/// BlockInsertionSet::insertBefore: an empty block without edges, in front of `before` once the set is executed. Its index is UINT32_MAX until then.
B3BasicBlock *B3BlockInsertionSet_insertBefore(B3BlockInsertionSet *s, B3BasicBlock *before, double frequency);

/// B3::BlockWorklist: each block once, the last one first.
typedef struct B3BlockWorklist { Arena *arena; const B3Procedure *proc; IndexSparseSet seen; NodeList worklist; } B3BlockWorklist;
void B3BlockWorklist_init(B3BlockWorklist *w, Arena *arena, const B3Procedure *p);
static inline void B3BlockWorklist_clear(B3BlockWorklist *w) { IndexSparseSet_clear(&w->seen); w->worklist.size = 0; }
static inline void B3BlockWorklist_push(B3BlockWorklist *w, const B3BasicBlock *block)
{
    if (IndexSparseSet_add(&w->seen, block->index, 0))
        Vector_append(w->arena, &w->worklist, block->index);
}
static inline B3BasicBlock *B3BlockWorklist_pop(B3BlockWorklist *w) { return w->worklist.size ? w->proc->blocks.data[Vector_takeLast(&w->worklist)] : NULL; }
void B3BlockWorklist_pushSuccessors(B3BlockWorklist *w, const B3BasicBlock *block);
void B3BlockWorklist_pushPredecessors(B3BlockWorklist *w, const B3BasicBlock *block);
#endif
