#ifndef LOKMA_AIR_DISASSEMBLER_H
#define LOKMA_AIR_DISASSEMBLER_H
/// JavaScriptCore: b3/air/AirDisassembler.h (BSD, two clauses). Written anew in C. Where each instruction of a code lies in the machine code that Air_generateCode() wrote.
#include "AirInternal.h"

typedef struct AirInstRange { const AirInst *inst; Label start, end; } AirInstRange;
typedef struct AirDisassembler {
    Arena *arena;
    Vector(AirBasicBlock *) blocks;
    /// In the order of writing. An instruction without a row is a Jump to the block behind it.
    Vector(AirInstRange) ranges;
    Label entrypointStart, entrypointEnd, latePathStart, latePathEnd;
} AirDisassembler;
/// Sets c->disassembler; lies in the arena of the code.
AirDisassembler *AirDisassembler_new(AirCode *c);
void AirDisassembler_startEntrypoint(AirDisassembler *d, MacroAssembler *jit), AirDisassembler_endEntrypoint(AirDisassembler *d, MacroAssembler *jit);
void AirDisassembler_startLatePath(AirDisassembler *d, MacroAssembler *jit), AirDisassembler_endLatePath(AirDisassembler *d, MacroAssembler *jit);
void AirDisassembler_startBlock(AirDisassembler *d, AirBasicBlock *block);
void AirDisassembler_addInst(AirDisassembler *d, const AirInst *inst, Label start, Label end);
/// `disassemble` prints the bytes from `start` to `end`, each line behind `prefix`; the program itself has none. `doToEachInst` may be NULL.
typedef struct AirDisassemblerPrinter {
    void (*print)(void *data, const char *text);
    void (*disassemble)(void *data, const uint8_t *start, const uint8_t *end, const char *prefix);
    void (*doToEachInst)(void *data, const AirInst *inst);
    void *data;
    const char *airPrefix, *asmPrefix;
} AirDisassemblerPrinter;
/// `code`: where the linked code begins, `size`: its length.
void AirDisassembler_dump(const AirDisassembler *d, const AirCode *c, const uint8_t *code, size_t size, const AirDisassemblerPrinter *out);
/// The label at the end of what is written, without the room that a watchpoint needs in front of a jump's target.
Label Air_labelIgnoringWatchpoints(MacroAssembler *jit);
#endif
