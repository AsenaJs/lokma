#include "../../../jsc/b3/B3Phases.h"

static void branch(B3Procedure *p, B3BasicBlock *from, B3BasicBlock *left, B3BasicBlock *right)
{
    B3Value *condition = B3Procedure_addInt32Constant(p, NULL, 1);
    B3BasicBlock_append(p, from, condition);
    B3BasicBlock_append(p, from, B3Procedure_add(p, B3Kind_make(B3_Branch), B3_Void, NULL, 1, &condition));
    B3BasicBlock_setSuccessors(from, (B3FrequentedBlock){ left, FrequencyClass_Rare }, (B3FrequentedBlock){ right, FrequencyClass_Normal });
}

static void checkGraph(B3Procedure *p)
{
    CFG cfg = B3Procedure_cfg(p);
    Vector_for(&p->blocks, i) {
        B3BasicBlock *block = p->blocks.data[i];
        B3_check(block->index == i, "stale index");
        const uint32_t *edges;
        uint32_t count = cfg.successors(cfg.graph, i, &edges);
        for (uint32_t j = 0; j < count; j++) {
            const uint32_t *preds;
            uint32_t n = cfg.predecessors(cfg.graph, edges[j], &preds);
            unsigned matches = 0;
            for (uint32_t k = 0; k < n; k++)
                matches += preds[k] == i;
            B3_check(matches == 1, "missing or duplicate predecessor");
        }
    }
#ifdef CHECK_DOMINANCE
    B3_validate(p, NULL);
    B3Procedure_dominators(p);
#endif
}

static void repeatedEdges(bool join)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *source = B3Procedure_addBlock(p, 2);
    B3BasicBlock *target = B3Procedure_addBlock(p, 3);
    branch(p, entry, source, join ? target : source);
    branch(p, source, target, target);
    B3BasicBlock_append(p, target, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, target, 0, NULL));
    B3Procedure_resetReachability(p);
    checkGraph(p);
    B3_breakCriticalEdges(p);
    B3_check(p->blocks.size == (join ? 6u : 3u), "wrong pad count");
    B3_check(target->predecessors.size == (join ? 3u : 1u), "wrong incoming edges");
    B3_check(entry->successors.data[0].block == source, "split noncritical edge");
    if (join) {
        B3_check(!p->dominators, "stale dominators");
        for (unsigned i = 0; i < 3; i++) {
            B3BasicBlock *from = i ? source : entry;
            B3FrequentedBlock edge = from->successors.data[i ? i - 1 : 1];
            B3BasicBlock *pad = edge.block;
            B3_check(pad == p->blocks.data[2 + i] && pad->frequency == 3, "pad order or frequency");
            B3_check(edge.frequency == (i == 1 ? FrequencyClass_Rare : FrequencyClass_Normal), "edge frequency");
            B3_check(pad->predecessors.size == 1 && pad->predecessors.data[0] == from, "pad predecessor");
            B3_check(pad->successors.size == 1 && pad->successors.data[0].block == target, "pad successor");
            B3_check(pad->values.size == 1 && pad->values.data[0]->kind.opcode == B3_Jump && pad->values.data[0]->origin == target, "pad jump");
        }
    }
    checkGraph(p);
    Dominators *cached = p->dominators;
    uint32_t blocks = p->blocks.size;
    B3_breakCriticalEdges(p);
    B3_check(p->blocks.size == blocks && p->dominators == cached, "second pass changed graph");
    checkGraph(p);
    Arena_end(&arena);
}

static void singleSuccessor(bool returnsValue)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *source = B3Procedure_addBlock(p, 2);
    B3BasicBlock *target = B3Procedure_addBlock(p, 3);
    branch(p, entry, source, target);
    B3Value *terminal = returnsValue
        ? B3Procedure_add(p, B3Kind_make(B3_Patchpoint), B3_Int64, NULL, 0, NULL)
        : B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, NULL, 0, NULL);
    if (returnsValue)
        ((B3PatchpointValue *)terminal)->effects.terminal = true;
    B3BasicBlock_append(p, source, terminal);
    B3BasicBlock_setSuccessor(source, (B3FrequentedBlock){ target, FrequencyClass_Normal });
    B3BasicBlock_append(p, target, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL));
    B3Procedure_resetReachability(p);
    checkGraph(p);
    B3_breakCriticalEdges(p);
    B3_check(p->blocks.size == (returnsValue ? 5u : 4u), "single successor pad count");
    B3_check((source->successors.data[0].block != target) == returnsValue, "single successor split");
    checkGraph(p);
    Arena_end(&arena);
}

int main(void)
{
    singleSuccessor(false);
    singleSuccessor(true);
    repeatedEdges(false);
    repeatedEdges(true);
    return 0;
}
