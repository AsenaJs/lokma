/// Follows bytecode/BytecodeRewriter.cpp and BytecodeRewriter.h of JavaScriptCore (BSD), and applyModification() of bytecode/UnlinkedCodeBlockGenerator.cpp (BSD): instructions are put
/// into a finished text or taken out, and everything that names an offset moves with them.
#include "bytecode.h"
#include "code_block.h"
#include <assert.h>
#include <stdlib.h>

typedef BytecodeRewriterInsertionPoint InsertionPoint;
typedef BytecodeRewriterInsertion Insertion;

void UnlinkedCodeBlockGenerator_sync(UnlinkedCodeBlockGenerator *g) {
    UnlinkedCodeBlock *u = g->codeBlock;
    u->instructions = g->writer.buffer;
    u->instructionsSize = g->writer.size;
    u->exceptionHandlers = g->exceptionHandlers.data;
    u->exceptionHandlerCount = g->exceptionHandlers.size;
    u->unlinkedSwitchJumpTables = g->unlinkedSwitchJumpTables.data;
    u->switchJumpTableCount = g->unlinkedSwitchJumpTables.size;
    u->unlinkedStringSwitchJumpTables = g->unlinkedStringSwitchJumpTables.data;
    u->stringSwitchJumpTableCount = g->unlinkedStringSwitchJumpTables.size;
    u->bitVectors = g->bitVectors.data;
    u->bitVectorCount = g->bitVectors.size;
    u->outOfLineJumpTargets = (void *)g->outOfLineJumpTargets.data;
    u->outOfLineJumpTargetCount = g->outOfLineJumpTargets.size;
    u->opProfileControlFlowBytecodeOffsets = g->opProfileControlFlowBytecodeOffsets.data;
    u->opProfileControlFlowBytecodeOffsetCount = g->opProfileControlFlowBytecodeOffsets.size;
}

void UnlinkedCodeBlockGenerator_addOutOfLineJumpTarget(UnlinkedCodeBlockGenerator *g, uint32_t offset, int32_t target) {
    if (!target)
        abort();
    __typeof__(*g->outOfLineJumpTargets.data) far = { .bytecodeOffset = offset, .target = target };
    Vector_append(g->arena, &g->outOfLineJumpTargets, far);
}

static bool comesBefore(InsertionPoint a, InsertionPoint b) { return a.bytecodeOffset != b.bytecodeOffset ? a.bytecodeOffset < b.bytecodeOffset : a.position < b.position; }

static uint32_t lengthOf(const Insertion *i) { return i->isRemove ? i->removeLength : i->instructions.size; }

static Insertion *insert(BytecodeRewriter *r, uint32_t offset, BytecodeRewriterPosition position) {
    Insertion insertion = { .index = { (int32_t)offset, position } };
    JSInstructionStreamWriter_begin(&insertion.instructions, r->codeBlock->arena);
    Vector_append(r->codeBlock->arena, &r->insertions, insertion);
    return &Vector_last(&r->insertions);
}

BytecodeRewriterInsertion *BytecodeRewriter_insertFragmentBefore(BytecodeRewriter *r, uint32_t offset) { return insert(r, offset, BytecodeRewriterPosition_Before); }
BytecodeRewriterInsertion *BytecodeRewriter_insertFragmentAfter(BytecodeRewriter *r, uint32_t offset) { return insert(r, offset, BytecodeRewriterPosition_After); }

BytecodeRewriterInsertion *BytecodeRewriter_replaceBytecodeWithFragment(BytecodeRewriter *r, uint32_t offset) {
    Insertion *removal = insert(r, offset, BytecodeRewriterPosition_OriginalBytecodePoint);
    removal->isRemove = true;
    removal->removeLength = JSInstructionStream_at(r->codeBlock->writer.buffer, offset).size;
    return BytecodeRewriter_insertFragmentAfter(r, offset);
}

void BytecodeRewriterFragment_appendInstruction(BytecodeRewriterInsertion *fragment, OpcodeID op, uint32_t operandCount, const int32_t *operands) {
    fragment->includeBranch |= isBranch(op);
    JSInstructionStreamWriter_emit(&fragment->instructions, op, operandCount, operands);
}

static int32_t calculateDifference(const Insertion *begin, const Insertion *end) {
    int32_t result = 0;
    for (; begin < end; begin++)
        result += begin->isRemove ? -(int32_t)lengthOf(begin) : (int32_t)lengthOf(begin);
    return result;
}

static const Insertion *lowerBound(const BytecodeRewriter *r, InsertionPoint point) {
    uint32_t low = 0, high = r->insertions.size;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (comesBefore(r->insertions.data[middle].index, point))
            low = middle + 1;
        else
            high = middle;
    }
    return r->insertions.data + low;
}

static int32_t adjustPoints(const BytecodeRewriter *r, InsertionPoint start, InsertionPoint target) {
    if (comesBefore(target, start))
        return -adjustPoints(r, target, start);
    return target.bytecodeOffset + calculateDifference(lowerBound(r, start), lowerBound(r, target)) - start.bytecodeOffset;
}

static int32_t adjustAbsoluteOffset(const BytecodeRewriter *r, uint32_t offset) {
    return adjustPoints(r, (InsertionPoint){ 0, BytecodeRewriterPosition_Entrypoint }, (InsertionPoint){ (int32_t)offset, BytecodeRewriterPosition_LabelPoint });
}

static int32_t adjustJumpTarget(const BytecodeRewriter *r, uint32_t offset, int32_t target) {
    return adjustPoints(r, (InsertionPoint){ (int32_t)offset, BytecodeRewriterPosition_LabelPoint }, (InsertionPoint){ target, BytecodeRewriterPosition_LabelPoint });
}

/// How a distance that is written becomes a new one. In a fragment stands the old offset of the place instead.
typedef struct Adjustment { const BytecodeRewriter *rewriter; uint32_t offset, finalOffset; bool isInFragment; } Adjustment;
static int32_t adjust(const Adjustment *a, int32_t target) {
    if (a->isInFragment)
        return adjustAbsoluteOffset(a->rewriter, (uint32_t)target) - (int32_t)a->finalOffset;
    return adjustJumpTarget(a->rewriter, a->offset, (int32_t)a->offset + target);
}

/// `old`: the text whose outOfLineJumpTargets still have the old offsets.
static void updateStoredJumpTargetsForInstruction(const Adjustment *a, const UnlinkedCodeBlock *old, JSInstructionStreamWriter *writer, uint32_t offsetInWriter, const JSInstruction *i) {
    UnlinkedCodeBlockGenerator *g = a->rewriter->codeBlock;
    if (i->opcodeID == op_switch_imm || i->opcodeID == op_switch_char) {
        UnlinkedSimpleJumpTable *table = &g->unlinkedSwitchJumpTables.data[i->operands[0]];
        for (uint32_t k = table->isList; k < table->size; k += 1 + table->isList)
            table->branchOffsets[k] = adjust(a, table->branchOffsets[k]);
        table->defaultOffset = adjust(a, table->defaultOffset);
    } else if (i->opcodeID == op_switch_string) {
        UnlinkedStringJumpTable *table = &g->unlinkedStringSwitchJumpTables.data[i->operands[0]];
        for (uint32_t k = 0; k < table->size; k++)
            table->offsetTable[k].branchOffset = adjust(a, table->offsetTable[k].branchOffset);
        table->defaultOffset = adjust(a, table->defaultOffset);
    } else if (isBranch((OpcodeID)i->opcodeID)) {
        uint32_t operand = (uint32_t)(strchr(opcodeTraits[i->opcodeID].operands, 'j') - opcodeTraits[i->opcodeID].operands);
        int32_t target = adjust(a, UnlinkedCodeBlock_jumpOffset(old, offsetInWriter, i));
        if (!JSInstructionStreamWriter_setOperand(writer, offsetInWriter, operand, target)) {
            JSInstructionStreamWriter_setOperand(writer, offsetInWriter, operand, 0);
            UnlinkedCodeBlockGenerator_addOutOfLineJumpTarget(g, a->finalOffset, target);
        }
    }
}

static void adjustJumpTargets(BytecodeRewriter *r) {
    UnlinkedCodeBlockGenerator *g = r->codeBlock;
    UnlinkedCodeBlockGenerator_sync(g);
    UnlinkedCodeBlock old = { .outOfLineJumpTargets = g->codeBlock->outOfLineJumpTargets, .outOfLineJumpTargetCount = g->codeBlock->outOfLineJumpTargetCount };
    g->outOfLineJumpTargets = (__typeof__(g->outOfLineJumpTargets)){ 0 };
    uint32_t next = 0;
    int32_t moved = 0;
    for (uint32_t offset = 0; offset < g->writer.size;) {
        int32_t before = 0, after = 0;
        uint32_t remove = 0;
        for (; next < r->insertions.size && (uint32_t)r->insertions.data[next].index.bytecodeOffset == offset; next++) {
            const Insertion *insertion = &r->insertions.data[next];
            if (insertion->isRemove)
                remove += lengthOf(insertion);
            else if (insertion->index.position == BytecodeRewriterPosition_Before)
                before += (int32_t)lengthOf(insertion);
            else
                after += (int32_t)lengthOf(insertion);
        }
        moved += before;
        if (remove) {
            moved -= (int32_t)remove;
            offset += remove;
        } else {
            JSInstruction i = JSInstructionStream_at(g->writer.buffer, offset);
            Adjustment a = { r, offset, offset + (uint32_t)moved, false };
            updateStoredJumpTargetsForInstruction(&a, &old, &g->writer, offset, &i);
            offset += i.size;
        }
        moved += after;
    }
}

static void adjustJumpTargetsInFragment(BytecodeRewriter *r, Insertion *insertion, uint32_t finalOffset) {
    static const UnlinkedCodeBlock none;
    for (uint32_t offset = 0; offset < insertion->instructions.size;) {
        JSInstruction i = JSInstructionStream_at(insertion->instructions.buffer, offset);
        if (isBranch((OpcodeID)i.opcodeID)) {
            Adjustment a = { r, offset, finalOffset + offset, true };
            updateStoredJumpTargetsForInstruction(&a, &none, &insertion->instructions, offset, &i);
        }
        offset += i.size;
    }
}

static void copyInstructions(JSInstructionStreamWriter *to, const uint8_t *from, uint32_t size) {
    if (!size)
        return;
    if (to->size + size > to->capacity)
        to->buffer = Vector_grow(to->arena, to->buffer, &to->capacity, to->size + size, 1);
    memcpy(to->buffer + to->size, from, size);
    to->position = to->size += size;
}

static void applyModification(BytecodeRewriter *r) {
    JSInstructionStreamWriter *old = &r->codeBlock->writer, result;
    JSInstructionStreamWriter_begin(&result, r->codeBlock->arena);
    uint32_t copied = 0;
    Vector_for(&r->insertions, k) {
        Insertion *insertion = &r->insertions.data[k];
        uint32_t at = (uint32_t)insertion->index.bytecodeOffset;
        if (copied < at) {
            copyInstructions(&result, old->buffer + copied, at - copied);
            copied = at;
        }
        if (insertion->isRemove) {
            copied = at + insertion->removeLength;
            continue;
        }
        if (insertion->includeBranch)
            adjustJumpTargetsInFragment(r, insertion, result.size);
        copyInstructions(&result, insertion->instructions.buffer, insertion->instructions.size);
    }
    copyInstructions(&result, old->buffer + copied, old->size - copied);
    if (old->buffer)
        Arena_giveBack(old->arena, old->buffer, old->capacity);
    *old = result;
}

static InstPC remapInstPC(void *opaque, InstPC old) { return (InstPC)adjustAbsoluteOffset(opaque, old); }

void BytecodeRewriter_execute(BytecodeRewriter *r) {
    UnlinkedCodeBlockGenerator *g = r->codeBlock;
    for (uint32_t i = 1; i < r->insertions.size; i++) {
        Insertion moved = r->insertions.data[i];
        uint32_t k = i;
        for (; k && comesBefore(moved.index, r->insertions.data[k - 1].index); k--)
            r->insertions.data[k] = r->insertions.data[k - 1];
        r->insertions.data[k] = moved;
    }

    adjustJumpTargets(r);
    Vector_for(&g->exceptionHandlers, i) {
        UnlinkedHandlerInfo *handler = &g->exceptionHandlers.data[i];
        handler->target = (uint32_t)adjustAbsoluteOffset(r, handler->target);
        handler->start = (uint32_t)adjustAbsoluteOffset(r, handler->start);
        handler->end = (uint32_t)adjustAbsoluteOffset(r, handler->end);
    }
    Vector_for(&g->opProfileControlFlowBytecodeOffsets, i) {
        BytecodeIndex index = g->opProfileControlFlowBytecodeOffsets.data[i];
        uint32_t offset = (uint32_t)adjustAbsoluteOffset(r, BytecodeIndex_offset(index));
        g->opProfileControlFlowBytecodeOffsets.data[i] = BytecodeIndex_make(offset, BytecodeIndex_checkpoint(index));
    }

    Vector(InstPC) labels = { 0 };
    Vector_for(&r->insertions, i) {
        InstPC label = (InstPC)r->insertions.data[i].index.bytecodeOffset;
        if (!labels.size || Vector_last(&labels) != label)
            Vector_append(g->arena, &labels, label);
    }
    ExpressionInfoEncoder_remap(&g->expressionInfoEncoder, labels.size, labels.data, remapInstPC, r);

    applyModification(r);
    Vector_shrink(&r->insertions, 0);
    UnlinkedCodeBlockGenerator_sync(g);
}
