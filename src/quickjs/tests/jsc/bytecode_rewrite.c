#include "bytecode.h"
#include "code_block.h"
#include <assert.h>

int main(void) {
    Arena arena;
    Arena_begin(&arena);
    UnlinkedCodeBlock code = { 0 };
    UnlinkedCodeBlockGenerator g = { .arena = &arena, .codeBlock = &code };
    JSInstructionStreamWriter_begin(&g.writer, &arena);
    ExpressionInfoEncoder_begin(&g.expressionInfoEncoder, &arena);
    JSInstructionStreamWriter_emit(&g.writer, op_nop, 0, NULL);
    uint32_t at = JSInstructionStreamWriter_emit(&g.writer, op_instanceof, 7, (int32_t[]){ -1, -2, -3, -4, 1, 2, 0 });
    int32_t back = -(int32_t)g.writer.size;
    JSInstructionStreamWriter_emit(&g.writer, op_jmp, 1, &back);
    Vector_append(&arena, &g.opProfileControlFlowBytecodeOffsets, BytecodeIndex_make(at, 0));
    Vector_append(&arena, &g.opProfileControlFlowBytecodeOffsets, BytecodeIndex_make(at, 2));
    UnlinkedCodeBlockGenerator_sync(&g);
    BytecodeGraph graph;
    BytecodeGraph_compute(&graph, &arena, &code);
    JSBytecodeBasicBlock *entry = graph.basicBlocks.data;
    assert(entry->successors.size == 1);
    assert(entry[entry->successors.data[0]].deltaCount == 3);

    BytecodeRewriter rewrite = { .codeBlock = &g };
    BytecodeRewriterFragment_appendInstruction(BytecodeRewriter_insertFragmentBefore(&rewrite, at), op_nop, 0, NULL);
    BytecodeRewriter_execute(&rewrite);
    assert(code.opProfileControlFlowBytecodeOffsets[0] == BytecodeIndex_make(at + 1, 0));
    assert(code.opProfileControlFlowBytecodeOffsets[1] == BytecodeIndex_make(at + 1, 2));
    Arena_end(&arena);
}
