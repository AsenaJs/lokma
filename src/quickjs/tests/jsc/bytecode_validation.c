#include "bytecode.h"
#include "code_block.h"
#include <assert.h>

static bool check(UnlinkedCodeBlock *code, OpcodeID op, const int32_t *operands) {
    Arena arena;
    Arena_begin(&arena);
    JSInstructionStreamWriter writer;
    JSInstructionStreamWriter_begin(&writer, &arena);
    uint32_t count = strlen(opcodeTraits[op].operands) + (op < numberOfBytecodesWithMetadata);
    JSInstructionStreamWriter_emit(&writer, op, count, operands);
    JSInstructionStreamWriter_emit(&writer, op_ret, 1, (int32_t[]){ -1 });
    code->instructions = writer.buffer;
    code->instructionsSize = writer.size;
    bool ok = validateBytecode(code, NULL);
    Arena_end(&arena);
    return ok;
}

#define VALID(op, ...) check(&code, op, (int32_t[]){ __VA_ARGS__ })

int main(void) {
    uint32_t counts[numOpcodeIDs] = { [op_new_object] = 1, [op_call] = 1, [op_call_varargs] = 1, [op_call_varargs_with_spread] = 1 };
    UnlinkedMetadataTable metadata = { .numValueProfiles = 1, .rawBuffer = (uint8_t *)counts, .hasMetadata = true };
    BitVector live = { 0 };
    int32_t offsets[] = { 10, 0 };
    UnlinkedSimpleJumpTable table = { .isList = true, .size = 2, .branchOffsets = offsets, .defaultOffset = 3 };
    UnlinkedCodeBlock code = { .numCalleeLocals = 4, .bitVectors = &live, .bitVectorCount = 1, .metadata = &metadata,
        .constantRegisterCount = 1, .switchJumpTableCount = 1, .unlinkedSwitchJumpTables = &table };
    assert(VALID(op_save_generator_locals, -1, 0, 0, 1));
    assert(!VALID(op_save_generator_locals, -1, 1, 0, 1));
    assert(VALID(op_restore_generator_locals, -1, 0, 0, 1));
    assert(!VALID(op_restore_generator_locals, -1, 1, 0, 1));
    assert(VALID(op_new_array_with_spread, -1, -2, 2, 0));
    assert(!VALID(op_new_array_with_spread, -1, -2, 2, 1));
    assert(!VALID(op_new_array_with_spread, -1, -2, INT32_MIN, 0));
    assert(!VALID(op_new_array_with_spread, -1, -2, INT32_MAX, 0));
    assert(!VALID(op_strcat, -1, INT32_MIN, 2));
    assert(VALID(op_new_reg_exp, -1, FirstConstantRegisterIndex));
    assert(!VALID(op_new_reg_exp, -1, FirstConstantRegisterIndex + 1));
    assert(VALID(op_new_object, -1, 0, 0));
    assert(!VALID(op_new_object, -1, 0, 1));
    assert(!VALID(op_new_reg_exp, -1, -2));
    assert(VALID(op_call, -1, -2, 2, 7, 1, 0));
    assert(!VALID(op_call, -1, -2, 0, 7, 1, 0));
    assert(!VALID(op_call, -1, -2, 2, 6, 1, 0));
    assert(!VALID(op_call, -1, -2, 1, INT32_MIN, 1, 0));
    assert(VALID(op_call_varargs, -1, -2, -3, -4, -1, 0, 1, 0));
    assert(!VALID(op_call_varargs, -1, -2, -3, -4, InvalidVirtualRegister, 0, 1, 0));
    assert(!VALID(op_call_varargs_with_spread, -1, -2, -3, -4, -1, 1, 1, 1, 0));
    assert(!VALID(op_call_varargs_with_spread, -1, -2, -3, InvalidVirtualRegister, -1, 1, 0, 1, 0));
    assert(VALID(op_switch_imm, 0, -1));
    table.size = 1;
    assert(!VALID(op_switch_imm, 0, -1));

    Arena arena;
    Arena_begin(&arena);
    JSInstructionStreamWriter writer;
    JSInstructionStreamWriter_begin(&writer, &arena);
    uint32_t at = JSInstructionStreamWriter_emit(&writer, op_add, 5, (int32_t[]){ -1, -2, -3, 0, 0x0200 });
    assert(JSInstructionStream_at(writer.buffer, at).operands[4] == 0x0200);
    at = JSInstructionStreamWriter_emit(&writer, op_add, 5, (int32_t[]){ -1, -2, -3, 0, 0x7e01 });
    assert(!JSInstructionStreamWriter_setOperand(&writer, at, 4, 0x0002));
    assert(JSInstructionStream_at(writer.buffer, at).operands[4] == 0x7e01);
    Arena_end(&arena);
}
