/// Follows bytecode/Opcode.cpp of JavaScriptCore (BSD): the names, operands and groups of the instructions, all from the list in bytecode.h.
#include "bytecode.h"
#include "profile.h"

typedef struct { char bytes[4096]; } none;

#define LOKMA_METADATA_SIZE(metadata) ((uint16_t)(sizeof(metadata) == sizeof(none) ? 0 : sizeof(metadata)))
#define LOKMA_METADATA_ALIGNMENT(metadata) ((uint16_t)(sizeof(metadata) == sizeof(none) ? 0 : _Alignof(metadata)))

const JSOpcodeTraits opcodeTraits[numOpcodeIDs] = {
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) { #name, operands, LOKMA_METADATA_SIZE(metadata), LOKMA_METADATA_ALIGNMENT(metadata), checkpoints, tmps },
    FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE
};

bool isUnconditionalBranch(OpcodeID op) { return op == op_jmp; }
bool isTerminal(OpcodeID op) { return op == op_ret || op == op_unreachable; }
bool isThrow(OpcodeID op) { return op == op_throw || op == op_throw_static_error; }
bool isBranch(OpcodeID op) { return op == op_switch_imm || op == op_switch_char || op == op_switch_string || strchr(opcodeTraits[op].operands, 'j'); }
