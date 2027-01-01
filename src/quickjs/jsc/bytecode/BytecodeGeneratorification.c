/// Follows bytecode/BytecodeGeneratorification.cpp of JavaScriptCore (BSD), and the walks over the places of a generator in bytecode/BytecodeOperandsForCheckpoint.h (BSD): `yield`
/// becomes a save, a return and a restore, and a switch at the beginning goes on where the last run ended.
#include "bytecode.h"
#include "code_block.h"
#include "executable.h"
#include <stdlib.h>

static uint32_t bitCount(const uint64_t *words, uint32_t numWords) {
    uint32_t count = 0;
    for (uint32_t k = 0; k < numWords; k++)
        count += (uint32_t)__builtin_popcountll(words[k]);
    return count;
}

static uint32_t bitCountOf(const BitVector *b) { return bitCount(b->words, (b->bits + 63) / 64); }

/// save_generator_locals: frame, bit vector, first slot, number of slots. restore_generator_locals: frame, bit vector, first slot, first value profile.
enum { liveLocalsOperand = 1, firstSlotOperand = 2, numberOfSlotsOperand = 3 };

void forEachLiveGeneratorLocal(const UnlinkedCodeBlock *u, const JSInstruction *i, void (*each)(void *opaque, VirtualRegister local, uint32_t slot), void *opaque) {
    const BitVector *live = &u->bitVectors[i->operands[liveLocalsOperand]];
    uint32_t slot = (uint32_t)i->operands[firstSlotOperand];
    for (uint32_t local = 0; (local = BitVector_find(live, local, true)) < live->bits; local++)
        each(opaque, virtualRegisterForLocal(local), slot++);
}

void forEachClearedGeneratorSlot(const UnlinkedCodeBlock *u, const JSInstruction *i, void (*each)(void *opaque, uint32_t slot), void *opaque) {
    for (uint32_t slot = bitCountOf(&u->bitVectors[i->operands[liveLocalsOperand]]); slot < (uint32_t)i->operands[numberOfSlotsOperand]; slot++)
        each(opaque, (uint32_t)i->operands[firstSlotOperand] + slot);
}

uint32_t numberOfGeneratorFrameSlots(const UnlinkedCodeBlock *u) {
    uint32_t result = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        if (i.opcodeID == op_save_generator_locals && (uint32_t)i.operands[numberOfSlotsOperand] > result)
            result = (uint32_t)i.operands[numberOfSlotsOperand];
        offset += i.size;
    }
    return result;
}

/// Behind the internal fields stands the number of the places, then the places.
static uint32_t firstGeneratorFrameSlotIndex(SourceParseMode parseMode) {
    if (parseMode == SourceParseMode_GeneratorBodyMode)
        return JSGenerator_numberOfInternalFields + 1;
    if (parseMode == SourceParseMode_AsyncGeneratorBodyMode)
        return JSAsyncGenerator_numberOfInternalFields + 1;
    if (parseMode == SourceParseMode_AsyncFunctionBodyMode || parseMode == SourceParseMode_AsyncArrowFunctionBodyMode)
        return JSAsyncFunctionGenerator_numberOfInternalFields + 1;
    abort();
}

typedef struct YieldData { uint32_t point; VirtualRegister argument; uint64_t *liveness; uint32_t liveLocals, numberOfSlots; } YieldData;
typedef struct BytecodeGeneratorification { UnlinkedCodeBlockGenerator *codeBlock; uint32_t enterPoint; BytecodeGraph graph; Vector(YieldData) yields; } BytecodeGeneratorification;

static uint32_t nextOffset(const UnlinkedCodeBlock *u, uint32_t offset) { return offset + JSInstructionStream_at(u->instructions, offset).size; }

static void findYields(BytecodeGeneratorification *p) {
    const UnlinkedCodeBlock *u = p->codeBlock->codeBlock;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        if (i.opcodeID == op_enter)
            p->enterPoint = offset;
        else if (i.opcodeID == op_yield) {
            uint32_t yieldPoint = (uint32_t)i.operands[0];
            if (yieldPoint >= p->yields.size)
                Vector_resize(p->codeBlock->arena, &p->yields, yieldPoint + 1);
            p->yields.data[yieldPoint].point = offset;
            p->yields.data[yieldPoint].argument = i.operands[1];
        }
        offset += i.size;
    }
}

static void runGeneratorLivenessAnalysis(BytecodeGeneratorification *p) {
    const UnlinkedCodeBlock *u = p->codeBlock->codeBlock;
    BytecodeLivenessPropagation_runLivenessFixpoint(u, &p->graph);
    Vector_for(&p->yields, k) {
        YieldData *data = &p->yields.data[k];
        data->liveness = Arena_allocate(p->codeBlock->arena, p->graph.numWords * sizeof(uint64_t));
        BytecodeLivenessPropagation_getLivenessInfoAtInstruction(u, &p->graph, BytecodeIndex_make(nextOffset(u, data->point), 0), data->liveness);
        data->liveLocals = bitCount(data->liveness, p->graph.numWords);
    }
}

typedef struct SlotsInUse { Arena *arena; uint32_t *atHead; bool *inWorklist; Vector(uint32_t) worklist; } SlotsInUse;

static void enqueue(SlotsInUse *s, uint32_t block) {
    if (s->inWorklist[block])
        return;
    s->inWorklist[block] = true;
    Vector_append(s->arena, &s->worklist, block);
}

static void merge(SlotsInUse *s, uint32_t block, uint32_t slotsInUse) {
    if (s->atHead[block] >= slotsInUse)
        return;
    s->atHead[block] = slotsInUse;
    enqueue(s, block);
}

/// A `yield` empties the places that the one before it on any way has filled and that it does not fill itself.
static void computeNumberOfSlots(BytecodeGeneratorification *p) {
    const UnlinkedCodeBlock *u = p->codeBlock->codeBlock;
    const BytecodeGraph *g = &p->graph;
    SlotsInUse s = { .arena = p->codeBlock->arena };
    s.atHead = Arena_allocate(s.arena, g->basicBlocks.size * sizeof *s.atHead);
    s.inWorklist = Arena_allocate(s.arena, g->basicBlocks.size * sizeof *s.inWorklist);
    Vector_for(&p->yields, k)
        enqueue(&s, BytecodeGraph_findBasicBlockForBytecodeOffset(g, p->yields.data[k].point)->index);
    while (s.worklist.size) {
        uint32_t index = Vector_takeLast(&s.worklist);
        s.inWorklist[index] = false;
        const JSBytecodeBasicBlock *block = &g->basicBlocks.data[index];
        uint32_t slotsInUse = s.atHead[index], offset = block->leaderOffset;
        for (uint32_t d = 0; d < block->deltaCount; offset += block->delta[d++]) {
            const UnlinkedHandlerInfo *handler = UnlinkedCodeBlock_handlerForBytecodeIndex(u, BytecodeIndex_make(offset, 0));
            if (handler)
                merge(&s, BytecodeGraph_findBasicBlockWithLeaderOffset(g, handler->target)->index, slotsInUse);
            JSInstruction i = JSInstructionStream_at(u->instructions, offset);
            if (i.opcodeID != op_yield)
                continue;
            YieldData *data = &p->yields.data[i.operands[0]];
            data->numberOfSlots = slotsInUse > data->liveLocals ? slotsInUse : data->liveLocals;
            slotsInUse = data->liveLocals;
        }
        Vector_for(&block->successors, k)
            merge(&s, block->successors.data[k], slotsInUse);
    }
}

static void insertSwitch(BytecodeGeneratorification *p, BytecodeRewriter *rewriter) {
    UnlinkedCodeBlockGenerator *g = p->codeBlock;
    uint32_t nextToEnterPoint = nextOffset(g->codeBlock, p->enterPoint);
    UnlinkedSimpleJumpTable table = { .min = 0, .defaultOffset = (int32_t)nextToEnterPoint, .size = p->yields.size + 1 };
    table.branchOffsets = Arena_allocate(g->arena, table.size * sizeof *table.branchOffsets);
    table.branchOffsets[0] = (int32_t)nextToEnterPoint;
    Vector_for(&p->yields, k)
        table.branchOffsets[k + 1] = (int32_t)p->yields.data[k].point;
    int32_t operands[] = { (int32_t)g->unlinkedSwitchJumpTables.size, virtualRegisterForArgumentIncludingThis(JSGeneratorArgument_State) };
    Vector_append(g->arena, &g->unlinkedSwitchJumpTables, table);
    BytecodeRewriterFragment_appendInstruction(BytecodeRewriter_insertFragmentBefore(rewriter, nextToEnterPoint), op_switch_imm, 2, operands);
}

/// Equal sets of registers share one bit vector.
static uint32_t addBitVector(BytecodeGeneratorification *p, HashMap *bitVectorIndices, const uint64_t *words) {
    UnlinkedCodeBlockGenerator *g = p->codeBlock;
    uint64_t key = p->graph.numWords;
    for (uint32_t k = 0; k < p->graph.numWords; k++)
        key = (key ^ words[k]) * UINT64_C(0x9e3779b97f4a7c15) + (key >> 29);
    for (;; key++) {
        bool isNew;
        uint32_t index = (uint32_t)*HashMap_add(g->arena, bitVectorIndices, key, g->bitVectors.size, &isNew);
        if (!isNew && memcmp(g->bitVectors.data[index].words, words, p->graph.numWords * sizeof *words))
            continue;
        if (isNew) {
            BitVector live = { 0 };
            BitVector_ensure(g->arena, &live, g->codeBlock->numCalleeLocals);
            memcpy(live.words, words, p->graph.numWords * sizeof *words);
            Vector_append(g->arena, &g->bitVectors, live);
        }
        return index;
    }
}

void performGeneratorification(UnlinkedCodeBlockGenerator *g, SymbolTable *moduleEnvironmentSymbolTable) {
    BytecodeGeneratorification p = { .codeBlock = g };
    UnlinkedCodeBlockGenerator_sync(g);
    BytecodeGraph_compute(&p.graph, g->arena, g->codeBlock);
    findYields(&p);
    runGeneratorLivenessAnalysis(&p);
    computeNumberOfSlots(&p);

    BytecodeRewriter rewriter = { .codeBlock = g };
    insertSwitch(&p, &rewriter);

    VirtualRegister frame;
    uint32_t firstSlot;
    if (moduleEnvironmentSymbolTable) {
        uint32_t maxLiveLocals = 0;
        Vector_for(&p.yields, k)
            if (p.yields.data[k].liveLocals > maxLiveLocals)
                maxLiveLocals = p.yields.data[k].liveLocals;
        frame = virtualRegisterForArgumentIncludingThis(JSGeneratorArgument_ResumeMode + 1);
        firstSlot = moduleEnvironmentSymbolTable->maxScopeOffset + 1;
        if (maxLiveLocals)
            moduleEnvironmentSymbolTable->maxScopeOffset = firstSlot + maxLiveLocals - 1;
    } else {
        frame = virtualRegisterForArgumentIncludingThis(JSGeneratorArgument_Generator);
        firstSlot = firstGeneratorFrameSlotIndex((SourceParseMode)g->codeBlock->parseMode);
    }

    HashMap bitVectorIndices = { 0 };
    Vector_for(&p.yields, k) {
        const YieldData *data = &p.yields.data[k];
        uint32_t liveLocalsIndex = data->numberOfSlots ? addBitVector(&p, &bitVectorIndices, data->liveness) : 0, firstValueProfile = 0;
        for (uint32_t i = 0; i < data->liveLocals; i++) {
            uint32_t valueProfile = UnlinkedMetadataTable_addValueProfile(g->codeBlock->metadata);
            if (!i)
                firstValueProfile = valueProfile;
        }
        BytecodeRewriterInsertion *before = BytecodeRewriter_insertFragmentBefore(&rewriter, data->point);
        if (data->numberOfSlots)
            BytecodeRewriterFragment_appendInstruction(before, op_save_generator_locals, 4, (int32_t[]){ frame, (int32_t)liveLocalsIndex, (int32_t)firstSlot, (int32_t)data->numberOfSlots });
        BytecodeRewriterFragment_appendInstruction(before, op_ret, 1, &data->argument);
        BytecodeRewriterInsertion *instead = BytecodeRewriter_replaceBytecodeWithFragment(&rewriter, data->point);
        if (data->liveLocals)
            BytecodeRewriterFragment_appendInstruction(instead, op_restore_generator_locals, 4, (int32_t[]){ frame, (int32_t)liveLocalsIndex, (int32_t)firstSlot, (int32_t)firstValueProfile });
    }
    BytecodeRewriter_execute(&rewriter);
}
