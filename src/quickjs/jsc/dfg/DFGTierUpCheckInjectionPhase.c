/// After dfg/DFGTierUpCheckInjectionPhase.cpp of JavaScriptCore (two-clause BSD): the nodes that count towards the FTL, one behind the LoopHint of each loop and one in front of each end of the function.
/// The plan learns at which loops the FTL can be entered, and which loops lie around each one.
#include "DFGPhase.h"
#include "ftl.h"
#include "options.h"

static const char phaseName[] = "tier-up check injection";

/// LoopHintDescriptor, by the bytecode of its LoopHint. Loops of merged functions have the numbers of their own bytecode: the first one that brings a number keeps it.
typedef struct Descriptor { BytecodeIndex loop; NodeList osrEntryCandidates; bool canOSREnter; } Descriptor;
typedef Vector(Descriptor) Descriptors;
typedef Vector(struct { const NaturalLoop *loop; BytecodeIndex hint; }) LoopHints;

/// Node::isSemanticallySkippable.
static bool isSemanticallySkippable(const DFGNode *node) { return node->op == DFG_CountExecution || node->op == DFG_InvalidationPoint; }

/// Only for the first LoopHint of a block; after much simplification of the graph a block can have more than one.
static bool canOSREnterAtLoopHint(FTLCapability level, const DFGBasicBlock *block, uint32_t nodeIndex)
{
    const DFGNode *node = block->nodes.data[nodeIndex];
    if (level != FTL_CanCompileAndOSREnter || node->origin.semantic.inlineCallFrame)
        return false;
    for (uint32_t i = nodeIndex; i--;) {
        if (!isSemanticallySkippable(block->nodes.data[i]))
            return false;
    }
    return true;
}

static const BytecodeIndex *hintOf(const LoopHints *hints, const NaturalLoop *loop)
{
    Vector_for(hints, i) {
        if (hints->data[i].loop == loop)
            return &hints->data[i].hint;
    }
    return NULL;
}
static LoopHints buildNaturalLoopToLoopHintMap(DFGGraph *g, const NaturalLoops *naturalLoops)
{
    LoopHints hints = { 0 };
    NodeList postOrder = { 0 };
    DFGGraph_blocksInPostOrder(g, &postOrder);
    for (uint32_t b = postOrder.size; b--;) {
        const DFGBasicBlock *block = g->blocks.data[postOrder.data[b]];
        Vector_for(&block->nodes, n) {
            const DFGNode *node = block->nodes.data[n];
            if (node->op != DFG_LoopHint)
                continue;
            const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(naturalLoops, SingleRootGraph_node(block->index));
            if (loop && !hintOf(&hints, loop)) {
                const __typeof__(*hints.data) hint = { loop, node->origin.semantic.bytecodeIndex };
                Vector_append(g->arena, &hints, hint);
            }
            break;
        }
    }
    return hints;
}

static const Descriptor *descriptorOf(const Descriptors *all, BytecodeIndex loop)
{
    Vector_for(all, i) {
        if (all->data[i].loop == loop)
            return &all->data[i];
    }
    return NULL;
}

/// Node::isFunctionTerminal: an end of a block that leads to no other one.
static bool isFunctionTerminal(const DFGNode *node) { return DFGNode_isTerminal(node) && node->op != DFG_Jump && node->op != DFG_Branch && node->op != DFG_Switch && node->op != DFG_EntrySwitch; }

bool DFG_performTierUpCheckInjection(DFGGraph *g)
{
    DFGPlan *plan = (DFGPlan *)g->plan;
    DFGPhase_require(plan->base.mode == JITCompilationMode_DFG, phaseName, "only code of the DFG counts towards the FTL");
    if (!Options.useFTLJIT || g->profiledBlock->didFailFTLCompilation)
        return false;
    if (!OptionRange_isInRange(&Options.bytecodeRangeToFTLCompile, g->profiledBlock->unlinkedCode->instructionsSize))
        return false;
    FTLCapability level = FTL_canCompile(g);
    if (level == FTL_CannotCompile)
        return false;
    if (!Options.useOSREntryToFTL)
        level = FTL_CanCompile;

    const NaturalLoops *naturalLoops = DFGGraph_ensureCPSNaturalLoops(g);
    const LoopHints hints = buildNaturalLoopToLoopHintMap(g, naturalLoops);
    Descriptors hierarchy = { 0 };
    DFGInsertionSet insertionSet = { .graph = g };
    for (uint32_t b = g->blocks.size; b--;) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->nodes, n) {
            const DFGNode *node = block->nodes.data[n];
            if (node->op != DFG_LoopHint)
                continue;
            const DFGNodeOrigin origin = node->origin;
            const bool canOSREnter = canOSREnterAtLoopHint(level, block, n);
            DFGInsertionSet_insertNode(&insertionSet, n + 1, SpecNone, canOSREnter ? DFG_CheckTierUpAndOSREnter : DFG_CheckTierUpInLoop, origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            const BytecodeIndex bytecodeIndex = origin.semantic.bytecodeIndex;
            if (canOSREnter)
                Vector_append(g->arena, &plan->tierUpAndOSREnterBytecodes, bytecodeIndex);
            const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(naturalLoops, SingleRootGraph_node(block->index));
            if (loop && !descriptorOf(&hierarchy, bytecodeIndex)) {
                Descriptor descriptor = { .loop = bytecodeIndex, .canOSREnter = canOSREnter };
                while ((loop = NaturalLoops_innerMostOuterLoop(naturalLoops, loop))) {
                    const BytecodeIndex *hint = hintOf(&hints, loop);
                    if (hint)
                        Vector_append(g->arena, &descriptor.osrEntryCandidates, *hint);
                }
                Vector_append(g->arena, &hierarchy, descriptor);
            }
            break;
        }
        uint32_t index;
        const DFGNode *terminal = DFGBasicBlock_terminal(block, &index);
        if (isFunctionTerminal(terminal))
            DFGInsertionSet_insertNode(&insertionSet, index, SpecNone, DFG_CheckTierUpAtReturn, terminal->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        DFGInsertionSet_execute(&insertionSet, block);
    }

    Vector_for(&hierarchy, i) {
        __typeof__(*plan->tierUpInLoopHierarchy.data) entry = { .loop = hierarchy.data[i].loop };
        Vector_for(&hierarchy.data[i].osrEntryCandidates, c) {
            const Descriptor *candidate = descriptorOf(&hierarchy, hierarchy.data[i].osrEntryCandidates.data[c]);
            if (candidate && candidate->canOSREnter)
                Vector_append(g->arena, &entry.outerLoops, candidate->loop);
        }
        if (entry.outerLoops.size)
            Vector_append(g->arena, &plan->tierUpInLoopHierarchy, entry);
    }
    plan->willTryToTierUp = true;
    return true;
}
