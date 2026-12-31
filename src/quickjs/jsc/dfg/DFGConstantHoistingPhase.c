/// After dfg/DFGConstantHoistingPhase.cpp of JavaScriptCore (two-clause BSD): all constants go to the beginning of the root, each value once in each of its forms.
#include "DFGPhase.h"

typedef enum ConstantForm { JSValues, DoubleValues, Int52Values, StoragePointers, numberOfConstantForms } ConstantForm;

static ConstantForm formOf(const DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_JSConstant:
        return JSValues;
    case DFG_DoubleConstant:
        return DoubleValues;
    case DFG_Int52Constant:
        return Int52Values;
    case DFG_ConstantStoragePointer:
        return StoragePointers;
    }
    return numberOfConstantForms;
}

bool DFG_performConstantHoisting(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, "constant hoisting", "it runs in SSA only");
    DFGGraph_clearReplacements(g);
    HashMap values[numberOfConstantForms] = { 0 };
    Vector(DFGNode *) toFree = { 0 };
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        uint32_t target = 0;
        Vector_for(&block->nodes, source) {
            DFGNode *node = block->nodes.data[source];
            const ConstantForm form = formOf(node);
            if (form == numberOfConstantForms) {
                block->nodes.data[target++] = node;
                continue;
            }
            const uint64_t key = form == StoragePointers ? (uint64_t)(uintptr_t)DFGNode_storagePointer(node) : (uint64_t)(uintptr_t)DFGNode_constant(node);
            bool isNewEntry;
            const uint64_t *first = HashMap_add(g->arena, &values[form], key, (uint64_t)(uintptr_t)node, &isNewEntry);
            if (isNewEntry)
                node->origin = g->blocks.data[0]->nodes.data[0]->origin;
            else {
                node->replacement = (DFGNode *)(uintptr_t)*first;
                Vector_append(g->arena, &toFree, node);
            }
        }
        Vector_shrink(&block->nodes, target);
    }
    DFGInsertionSet insertionSet = { .graph = g };
    for (uint32_t form = 0; form < numberOfConstantForms; form++) {
        Vector_for(&values[form], i)
            DFGInsertionSet_insert(&insertionSet, 0, (DFGNode *)(uintptr_t)values[form].entries[i].value);
    }
    DFGInsertionSet_execute(&insertionSet, g->blocks.data[0]);
    Vector_for(&g->blocks, b) {
        for (uint32_t i = 0; g->blocks.data[b] && i < g->blocks.data[b]->nodes.size; i++)
            DFGGraph_performSubstitution(g, g->blocks.data[b]->nodes.data[i]);
    }
    DFGGraph_invalidateNodeLiveness(g);
    Vector_for(&toFree, i)
        DFGGraph_deleteNode(g, toFree.data[i]);
    return true;
}
