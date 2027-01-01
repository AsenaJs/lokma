/// Follows bytecode/PreciseJumpTargets.cpp, BytecodeBasicBlock.cpp, BytecodeGraph.h, BytecodeLivenessAnalysis.cpp and FullBytecodeLiveness.h of JavaScriptCore (BSD): the blocks of a
/// text and which registers live where.
#include "bytecode.h"
#include "code_block.h"
#include <assert.h>
#include <stdlib.h>

/// Handlers stand with the innermost first.
UnlinkedHandlerInfo *UnlinkedCodeBlock_handlerForBytecodeIndex(const UnlinkedCodeBlock *u, BytecodeIndex index) {
    uint32_t offset = BytecodeIndex_offset(index);
    for (uint32_t i = 0; i < u->exceptionHandlerCount; i++)
        if (u->exceptionHandlers[i].start <= offset && offset < u->exceptionHandlers[i].end)
            return &u->exceptionHandlers[i];
    return NULL;
}

typedef Vector(uint32_t) Offsets;

static void extractStoredJumpTargetsForInstruction(Arena *arena, const UnlinkedCodeBlock *u, uint32_t offset, const JSInstruction *i, Offsets *out) {
    if (i->opcodeID == op_switch_imm || i->opcodeID == op_switch_char) {
        const UnlinkedSimpleJumpTable *table = &u->unlinkedSwitchJumpTables[i->operands[0]];
        for (uint32_t k = table->isList; k < table->size; k += 1 + table->isList)
            Vector_append(arena, out, offset + (uint32_t)table->branchOffsets[k]);
        Vector_append(arena, out, offset + (uint32_t)table->defaultOffset);
    } else if (i->opcodeID == op_switch_string) {
        const UnlinkedStringJumpTable *table = &u->unlinkedStringSwitchJumpTables[i->operands[0]];
        for (uint32_t k = 0; k < table->size; k++)
            Vector_append(arena, out, offset + (uint32_t)table->offsetTable[k].branchOffset);
        Vector_append(arena, out, offset + (uint32_t)table->defaultOffset);
    } else if (isBranch((OpcodeID)i->opcodeID))
        Vector_append(arena, out, offset + (uint32_t)UnlinkedCodeBlock_jumpOffset(u, offset, i));
}

static void getJumpTargetsForInstruction(Arena *arena, const UnlinkedCodeBlock *u, uint32_t offset, const JSInstruction *i, Offsets *out) {
    extractStoredJumpTargetsForInstruction(arena, u, offset, i, out);
    if (i->opcodeID == op_loop_hint)
        Vector_append(arena, out, offset);
}

static int compareOffsets(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void sortAndRemoveRepeated(Offsets *offsets) {
    if (!offsets->size)
        return;
    qsort(offsets->data, offsets->size, sizeof *offsets->data, compareOffsets);
    uint32_t to = 1;
    for (uint32_t from = 1; from < offsets->size; from++)
        if (offsets->data[from] != offsets->data[to - 1])
            offsets->data[to++] = offsets->data[from];
    Vector_shrink(offsets, to);
}

void computePreciseJumpTargets(Arena *arena, const UnlinkedCodeBlock *u, uint32_t **targets, uint32_t *targetCount) {
    Offsets out = { 0 };
    for (uint32_t i = u->exceptionHandlerCount; i--;) {
        Vector_append(arena, &out, u->exceptionHandlers[i].target);
        Vector_append(arena, &out, u->exceptionHandlers[i].start);
        Vector_append(arena, &out, u->exceptionHandlers[i].end);
    }
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        getJumpTargetsForInstruction(arena, u, offset, &i, &out);
        offset += i.size;
    }
    sortAndRemoveRepeated(&out);
    *targets = out.data;
    *targetCount = out.size;
}

static bool isJumpTarget(OpcodeID op, const uint32_t *targets, uint32_t count, uint32_t offset) {
    return op == op_catch || (count && bsearch(&offset, targets, count, sizeof *targets, compareOffsets));
}

static JSBytecodeBasicBlock *appendBlock(BytecodeGraph *g, uint32_t leaderOffset, uint32_t totalLength, uint8_t *delta) {
    JSBytecodeBasicBlock block = { .leaderOffset = leaderOffset, .totalLength = totalLength, .index = g->basicBlocks.size, .delta = delta };
    Vector_append(g->arena, &g->basicBlocks, block);
    return &Vector_last(&g->basicBlocks);
}

static void linkBlocks(BytecodeGraph *g, JSBytecodeBasicBlock *from, const JSBytecodeBasicBlock *to) { Vector_append(g->arena, &from->successors, to->index); }

static const JSBytecodeBasicBlock *blockWithLeader(const BytecodeGraph *g, uint32_t leaderOffset) {
    const JSBytecodeBasicBlock *block = BytecodeGraph_findBasicBlockWithLeaderOffset(g, leaderOffset);
    if (!block)
        abort();
    return block;
}

static bool hasSuccessor(const JSBytecodeBasicBlock *block, uint32_t index) {
    Vector_for(&block->successors, i)
        if (block->successors.data[i] == index)
            return true;
    return false;
}

/// The links of the last instruction of a block: nothing else in it can leave it.
static bool linkLastInstruction(BytecodeGraph *g, const UnlinkedCodeBlock *u, JSBytecodeBasicBlock *block) {
    if (!block->deltaCount)
        return true;
    uint32_t offset = block->leaderOffset + block->totalLength - block->delta[block->deltaCount - 1];
    JSInstruction i = JSInstructionStream_at(u->instructions, offset);
    OpcodeID op = (OpcodeID)i.opcodeID;
    const JSBytecodeBasicBlock *exit = &Vector_last(&g->basicBlocks);
    if (isTerminal(op)) {
        linkBlocks(g, block, exit);
        return false;
    }
    if (isThrow(op)) {
        const UnlinkedHandlerInfo *handler = UnlinkedCodeBlock_handlerForBytecodeIndex(u, BytecodeIndex_make(offset, 0));
        linkBlocks(g, block, handler ? blockWithLeader(g, handler->target) : exit);
        return false;
    }
    if (!isBranch(op))
        return true;
    Offsets targets = { 0 };
    getJumpTargetsForInstruction(g->arena, u, offset, &i, &targets);
    sortAndRemoveRepeated(&targets);
    Vector_for(&targets, k)
        linkBlocks(g, block, blockWithLeader(g, targets.data[k]));
    return !isUnconditionalBranch(op);
}

void BytecodeGraph_compute(BytecodeGraph *g, Arena *arena, const UnlinkedCodeBlock *u) {
    *g = (BytecodeGraph){ .arena = arena, .numWords = (u->numCalleeLocals + 63) / 64 };
    uint32_t *jumpTargets, jumpTargetCount, instructionCount = 0;
    computePreciseJumpTargets(arena, u, &jumpTargets, &jumpTargetCount);
    for (uint32_t offset = 0; offset < u->instructionsSize; instructionCount++)
        offset += JSInstructionStream_at(u->instructions, offset).size;
    uint8_t *delta = Arena_allocate(arena, instructionCount + 1);

    Vector_reserve(arena, &g->basicBlocks, jumpTargetCount + 3);
    appendBlock(g, 0, 0, NULL);
    JSBytecodeBasicBlock *current = appendBlock(g, 0, 0, delta);
    linkBlocks(g, &g->basicBlocks.data[0], current);
    bool nextInstructionIsLeader = false;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        OpcodeID op = (OpcodeID)i.opcodeID;
        if (offset && (nextInstructionIsLeader || isJumpTarget(op, jumpTargets, jumpTargetCount, offset)))
            current = appendBlock(g, offset, 0, delta);
        nextInstructionIsLeader = isBranch(op) || isTerminal(op) || isThrow(op);
        *delta++ = i.size;
        current->deltaCount++;
        current->totalLength += i.size;
        offset += i.size;
    }
    appendBlock(g, UINT32_MAX, UINT32_MAX, NULL);

    for (uint32_t k = 0; k < g->basicBlocks.size; k++) {
        JSBytecodeBasicBlock *block = &g->basicBlocks.data[k];
        if (JSBytecodeBasicBlock_isEntryBlock(block) || JSBytecodeBasicBlock_isExitBlock(block))
            continue;
        if (linkLastInstruction(g, u, block) && !hasSuccessor(block, k + 1))
            linkBlocks(g, block, &g->basicBlocks.data[k + 1]);
    }
}

/// The last block that begins at `offset` or in front of it. The entry and the first block begin at the same place, the second of them has the instructions.
static JSBytecodeBasicBlock *lastBlockUpTo(const BytecodeGraph *g, uint32_t offset) {
    uint32_t low = 0, high = g->basicBlocks.size;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (g->basicBlocks.data[middle].leaderOffset <= offset)
            low = middle + 1;
        else
            high = middle;
    }
    return &g->basicBlocks.data[low - 1];
}

JSBytecodeBasicBlock *BytecodeGraph_findBasicBlockForBytecodeOffset(const BytecodeGraph *g, uint32_t offset) {
    JSBytecodeBasicBlock *block = lastBlockUpTo(g, offset);
    assert(offset - block->leaderOffset < block->totalLength);
    return block;
}

JSBytecodeBasicBlock *BytecodeGraph_findBasicBlockWithLeaderOffset(const BytecodeGraph *g, uint32_t offset) {
    JSBytecodeBasicBlock *block = lastBlockUpTo(g, offset);
    return block->leaderOffset == offset ? block : NULL;
}

static void useLocal(void *opaque, VirtualRegister r) {
    uint64_t *out = opaque;
    if (VirtualRegister_isLocal(r))
        out[VirtualRegister_toLocal(r) / 64] |= UINT64_C(1) << VirtualRegister_toLocal(r) % 64;
}

static void defLocal(void *opaque, VirtualRegister r) {
    uint64_t *out = opaque;
    if (VirtualRegister_isLocal(r))
        out[VirtualRegister_toLocal(r) / 64] &= ~(UINT64_C(1) << VirtualRegister_toLocal(r) % 64);
}

static void stepOverBytecodeIndexUseInExceptionHandler(const UnlinkedCodeBlock *u, const BytecodeGraph *g, uint32_t offset, uint64_t *out) {
    const UnlinkedHandlerInfo *handler = UnlinkedCodeBlock_handlerForBytecodeIndex(u, BytecodeIndex_make(offset, 0));
    if (!handler)
        return;
    const uint64_t *in = blockWithLeader(g, handler->target)->in;
    for (uint32_t k = 0; k < g->numWords; k++)
        out[k] |= in[k];
}

static uint32_t numberOfCheckpoints(const JSInstruction *i) { return opcodeTraits[i->opcodeID].checkpointCount ? opcodeTraits[i->opcodeID].checkpointCount : 1; }

/// Backwards: the writes first, then what lives at the handler, then the reads, because an instruction reads before it writes.
static void stepOverInstruction(const UnlinkedCodeBlock *u, const BytecodeGraph *g, uint32_t offset, uint64_t *out) {
    JSInstruction i = JSInstructionStream_at(u->instructions, offset);
    UseDefVisitor visitor = { out, useLocal, defLocal };
    for (uint32_t checkpoint = numberOfCheckpoints(&i); checkpoint--;) {
        computeDefsForBytecodeIndex(u, &i, checkpoint, &visitor);
        stepOverBytecodeIndexUseInExceptionHandler(u, g, offset, out);
        computeUsesForBytecodeIndex(u, &i, checkpoint, &visitor);
    }
}

static void computeLocalLivenessForInstruction(const UnlinkedCodeBlock *u, const BytecodeGraph *g, const JSBytecodeBasicBlock *block, uint32_t targetOffset, uint64_t *out) {
    memcpy(out, block->out, g->numWords * sizeof *out);
    uint32_t cursor = block->totalLength;
    for (uint32_t i = block->deltaCount; i--;) {
        cursor -= block->delta[i];
        if (targetOffset > block->leaderOffset + cursor)
            break;
        stepOverInstruction(u, g, block->leaderOffset + cursor, out);
    }
}

void BytecodeLivenessPropagation_getLivenessInfoAtInstruction(const UnlinkedCodeBlock *u, const BytecodeGraph *g, BytecodeIndex index, uint64_t *bits) {
    assert(!BytecodeIndex_checkpoint(index));
    uint32_t offset = BytecodeIndex_offset(index);
    computeLocalLivenessForInstruction(u, g, BytecodeGraph_findBasicBlockForBytecodeOffset(g, offset), offset, bits);
}

void BytecodeLivenessPropagation_runLivenessFixpoint(const UnlinkedCodeBlock *u, BytecodeGraph *g) {
    size_t bytes = g->numWords * sizeof(uint64_t);
    uint64_t *words = Arena_allocate(g->arena, (g->basicBlocks.size * 2 + 1) * bytes);
    Vector_for(&g->basicBlocks, k) {
        g->basicBlocks.data[k].in = words;
        g->basicBlocks.data[k].out = words + g->numWords;
        words += 2 * g->numWords;
    }
    uint64_t *newIn = words;
    bool changed;
    do {
        changed = false;
        for (uint32_t k = g->basicBlocks.size; k--;) {
            JSBytecodeBasicBlock *block = &g->basicBlocks.data[k];
            memset(block->out, 0, bytes);
            Vector_for(&block->successors, s) {
                const uint64_t *in = g->basicBlocks.data[block->successors.data[s]].in;
                for (uint32_t w = 0; w < g->numWords; w++)
                    block->out[w] |= in[w];
            }
            if (JSBytecodeBasicBlock_isEntryBlock(block) || JSBytecodeBasicBlock_isExitBlock(block))
                continue;
            computeLocalLivenessForInstruction(u, g, block, block->leaderOffset, newIn);
            if (memcmp(block->in, newIn, bytes)) {
                memcpy(block->in, newIn, bytes);
                changed = true;
            }
        }
    } while (changed);
}

BytecodeLivenessAnalysis *UnlinkedCodeBlock_livenessAnalysis(UnlinkedCodeBlock *u) {
    BytecodeLivenessAnalysis *a = atomic_load_explicit(&u->liveness, memory_order_acquire);
    if (a)
        return a;
    Lock_lock(&u->lock);
    a = atomic_load_explicit(&u->liveness, memory_order_relaxed);
    if (!a) {
        a = malloc(sizeof *a);
        if (!a)
            crashBecauseMemoryIsExhausted("the liveness of a function");
        Arena_begin(&a->arena);
        BytecodeGraph_compute(&a->graph, &a->arena, u);
        BytecodeLivenessPropagation_runLivenessFixpoint(u, &a->graph);
        atomic_store_explicit(&u->liveness, a, memory_order_release);
    }
    Lock_unlock(&u->lock);
    return a;
}

void BytecodeLivenessAnalysis_destroy(BytecodeLivenessAnalysis *a) {
    if (!a)
        return;
    Arena_end(&a->arena);
    free(a);
}

/// A row for each instruction and checkpoint: first `AfterUse`, then `BeforeUse`. A checkpoint takes the place of the offset behind it, which begins no instruction, because every
/// instruction with checkpoints is longer than their number.
FullBytecodeLiveness *BytecodeLivenessAnalysis_computeFullLiveness(const BytecodeLivenessAnalysis *a, Arena *arena, const UnlinkedCodeBlock *u) {
    const BytecodeGraph *g = &a->graph;
    FullBytecodeLiveness *f = Arena_allocate(arena, sizeof *f);
    f->numWords = g->numWords;
    f->size = u->instructionsSize;
    f->rows = Arena_allocate(arena, (size_t)f->size * sizeof *f->rows);
    uint32_t rowCount = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        assert(numberOfCheckpoints(&i) <= i.size);
        for (uint32_t checkpoint = 0; checkpoint < numberOfCheckpoints(&i); checkpoint++)
            f->rows[offset + checkpoint] = rowCount++;
        offset += i.size;
    }
    size_t bytes = f->numWords * sizeof(uint64_t);
    f->words = Arena_allocate(arena, (rowCount * (size_t)2 + 1) * bytes);
    uint64_t *out = f->words + (size_t)rowCount * 2 * f->numWords;
    UseDefVisitor visitor = { out, useLocal, defLocal };
    for (uint32_t k = g->basicBlocks.size; k--;) {
        const JSBytecodeBasicBlock *block = &g->basicBlocks.data[k];
        if (JSBytecodeBasicBlock_isEntryBlock(block) || JSBytecodeBasicBlock_isExitBlock(block))
            continue;
        memcpy(out, block->out, bytes);
        uint32_t offset = block->leaderOffset + block->totalLength;
        for (uint32_t d = block->deltaCount; d--;) {
            offset -= block->delta[d];
            JSInstruction i = JSInstructionStream_at(u->instructions, offset);
            for (uint32_t checkpoint = numberOfCheckpoints(&i); checkpoint--;) {
                uint64_t *row = f->words + (size_t)f->rows[offset + checkpoint] * 2 * f->numWords;
                computeDefsForBytecodeIndex(u, &i, checkpoint, &visitor);
                stepOverBytecodeIndexUseInExceptionHandler(u, g, offset, out);
                memcpy(row, out, bytes);
                computeUsesForBytecodeIndex(u, &i, checkpoint, &visitor);
                memcpy(row + f->numWords, out, bytes);
            }
        }
    }
    return f;
}

const uint64_t *FullBytecodeLiveness_getLiveness(const FullBytecodeLiveness *f, BytecodeIndex index, LivenessCalculationPoint point) {
    uint32_t place = BytecodeIndex_offset(index) + BytecodeIndex_checkpoint(index);
    assert(place < f->size);
    return f->words + ((size_t)f->rows[place] * 2 + (point == LivenessCalculationPoint_BeforeUse)) * f->numWords;
}

bool FullBytecodeLiveness_virtualRegisterIsLive(const FullBytecodeLiveness *f, VirtualRegister r, BytecodeIndex index, LivenessCalculationPoint point) {
    if (!VirtualRegister_isLocal(r))
        return true;
    uint32_t local = VirtualRegister_toLocal(r);
    return local / 64 < f->numWords && FullBytecodeLiveness_getLiveness(f, index, point)[local / 64] >> local % 64 & 1;
}

uint32_t tmpLivenessForCheckpoint(const UnlinkedCodeBlock *u, BytecodeIndex index) {
    enum { OpCallVarargs_makeCall = 1, OpCallVarargs_argCountIncludingThis = 0, OpIteratorNext_nextResult = 0 };
    uint32_t checkpoint = BytecodeIndex_checkpoint(index);
    if (!checkpoint)
        return 0;
    switch ((int)JSInstructionStream_at(u->instructions, BytecodeIndex_offset(index)).opcodeID) {
    case op_call_varargs:
    case op_call_varargs_with_spread:
    case op_tail_call_varargs:
    case op_construct_varargs:
    case op_super_construct_varargs:
        return checkpoint == OpCallVarargs_makeCall ? 1u << OpCallVarargs_argCountIncludingThis : 0;
    case op_iterator_next:
        return 1u << OpIteratorNext_nextResult;
    case op_iterator_open:
    case op_async_iterator_open:
    case op_instanceof:
        return 0;
    }
    abort();
}
