/// JavaScriptCore: b3/B3BasicBlock.cpp, B3BasicBlockUtils.h, B3BlockInsertionSet.h, B3GenericBlockInsertionSet.h, B3MemoryValue.cpp, B3Value.cpp (isFree), B3Procedure.cpp (addDataSection,
/// backwardsDominators), B3DataSection.cpp (BSD, two clauses). The body of B3Lowering.h, written anew in C.
#include "B3Lowering.h"

B3Value *B3Procedure_addPureCall(B3Procedure *p, B3Origin origin, B3Type type, B3Value *function, B3Value *a, B3Value *b)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_CCall), type, origin, b ? 3 : 2, (B3Value *const[]){ function, a, b });
    ((B3CCallValue *)v)->effects = (B3Effects){ 0 };
    return v;
}

void B3BasicBlock_removeLast(B3Procedure *p, B3BasicBlock *block)
{
    B3Procedure_deleteValue(p, Vector_last(&block->values));
    Vector_removeLast(&block->values);
}

bool B3Value_isFree(const B3Value *v)
{
    B3Opcode o = v->kind.opcode;
    return o == B3_Const32 || o == B3_Const64 || o == B3_ConstDouble || o == B3_ConstFloat || o == B3_Identity || o == B3_Opaque || o == B3_Nop;
}

bool B3MemoryValue_isLegalOffset(const B3MemoryValue *m, int64_t offset)
{
    if (offset != (int32_t)offset)
        return false;
    bool isExotic = B3MemoryValue_hasFence(m) || B3Opcode_isAtomic(m->base.kind.opcode);
    if (!B3_isX86 && isExotic)
        return !offset;
    return AirArg_isValidAddrForm(offset, m->accessWidth);
}

void B3BasicBlock_updatePredecessorsAfter(B3BasicBlock *root)
{
    Arena scratch;
    Arena_begin(&scratch);
    Vector(B3BasicBlock *) worklist = { 0 };
    Vector_append(&scratch, &worklist, root);
    while (worklist.size) {
        B3BasicBlock *block = Vector_takeLast(&worklist);
        Vector_for(&block->successors, i) {
            B3BasicBlock *successor = block->successors.data[i].block;
            if (B3BasicBlock_addPredecessor(successor, block))
                Vector_append(&scratch, &worklist, successor);
        }
    }
    Arena_end(&scratch);
}

B3BasicBlock *B3BlockInsertionSet_insertAfter(B3BlockInsertionSet *s, B3BasicBlock *after, double frequency)
{
    B3BasicBlock *result = B3BlockInsertionSet_insertBefore(s, after, frequency);
    Vector_last(&s->insertions).index = after->index + 1;
    return result;
}

const Dominators *B3Procedure_backwardsDominators(B3Procedure *p)
{
    if (!p->backwardsDominators) {
        CFG cfg = B3Procedure_cfg(p), backwards = BackwardsGraph_new(p->arena, &cfg);
        p->backwardsDominators = Dominators_new(p->arena, &backwards);
    }
    return p->backwardsDominators;
}

typedef struct DataSection { size_t size; alignas(16) uint8_t data[]; } DataSection;

static DataSection *sectionOf(const void *data) { return (DataSection *)((uintptr_t)data - offsetof(DataSection, data)); }

void *B3Procedure_addDataSection(B3Procedure *p, size_t size)
{
    if (!size)
        return NULL;
    size_t bytes;
    DataSection *section = __builtin_add_overflow(size, sizeof *section, &bytes) ? NULL : calloc(1, bytes);
    if (!section)
        crashBecauseMemoryIsExhausted("a table of the code of B3");
    section->size = size;
    Vector_append(p->arena, &p->dataSections, section->data);
    return section->data;
}

size_t B3DataSection_size(const void *section) { return sectionOf(section)->size; }

void B3DataSection_destroy(void *section) { free(sectionOf(section)); }

void B3Procedure_destroyDataSections(B3Procedure *p)
{
    Vector_for(&p->dataSections, i)
        B3DataSection_destroy(p->dataSections.data[i]);
    p->dataSections.size = 0;
}

void B3JumpTable_fill(const B3JumpTable *t, void *const *locations)
{
    for (uint32_t i = 0; i < t->tableSize; i++)
        t->table[i] = locations[t->numCases];
    for (uint32_t i = 0; i < t->numCases; i++)
        t->table[t->handledIndices[i]] = locations[i];
}
