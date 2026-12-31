/// JavaScriptCore: b3/air/AirDisassembler.cpp (BSD, two clauses). Written anew in C.
#include "AirDisassembler.h"
#if defined(__x86_64__) || defined(_M_X64)
#include "../../assembler/X86Assembler.h"
Label Air_labelIgnoringWatchpoints(MacroAssembler *jit) { return X86Assembler_labelIgnoringWatchpoints(jit); }
#else
#include "../../assembler/ARM64Assembler.h"
Label Air_labelIgnoringWatchpoints(MacroAssembler *jit) { return ARM64Assembler_labelIgnoringWatchpoints(jit); }
#endif

AirDisassembler *AirDisassembler_new(AirCode *c)
{
    AirDisassembler *d = Arena_allocate(c->arena, sizeof *d);
    d->arena = c->arena;
    return c->disassembler = d;
}
void AirDisassembler_startEntrypoint(AirDisassembler *d, MacroAssembler *jit) { d->entrypointStart = Air_labelIgnoringWatchpoints(jit); }
void AirDisassembler_endEntrypoint(AirDisassembler *d, MacroAssembler *jit) { d->entrypointEnd = Air_labelIgnoringWatchpoints(jit); }
void AirDisassembler_startLatePath(AirDisassembler *d, MacroAssembler *jit) { d->latePathStart = Air_labelIgnoringWatchpoints(jit); }
void AirDisassembler_endLatePath(AirDisassembler *d, MacroAssembler *jit) { d->latePathEnd = Air_labelIgnoringWatchpoints(jit); }
void AirDisassembler_startBlock(AirDisassembler *d, AirBasicBlock *block) { Vector_append(d->arena, &d->blocks, block); }
void AirDisassembler_addInst(AirDisassembler *d, const AirInst *inst, Label start, Label end) { Vector_append(d->arena, &d->ranges, (AirInstRange){ inst, start, end }); }

static void dumpRange(const AirDisassemblerPrinter *out, const uint8_t *code, size_t size, Label start, Label end)
{
    Air_check(start.offset <= end.offset && end.offset <= size, "a piece of code that does not lie in it");
    if (start.offset < end.offset)
        out->disassemble(out->data, code + start.offset, code + end.offset, out->asmPrefix);
}

void AirDisassembler_dump(const AirDisassembler *d, const AirCode *c, const uint8_t *code, size_t size, const AirDisassemblerPrinter *out)
{
    AirPrinter plain = { out->print, out->data };
    uint32_t at = 0;
    Vector_for(&d->blocks, b) {
        const AirBasicBlock *block = d->blocks.data[b];
        AirBasicBlock_dumpHeader(&plain, block);
        if (AirCode_isEntrypoint(c, block))
            dumpRange(out, code, size, d->entrypointStart, d->entrypointEnd);
        Vector_for(&block->insts, i) {
            const AirInst *inst = &block->insts.data[i];
            if (out->doToEachInst)
                out->doToEachInst(out->data, inst);
            AirPrinter_put(&plain, out->airPrefix);
            AirInst_dump(inst, out->print, out->data);
            AirPrinter_put(&plain, "\n");
            if (at < d->ranges.size && d->ranges.data[at].inst == inst) {
                dumpRange(out, code, size, d->ranges.data[at].start, d->ranges.data[at].end);
                at++;
            } else
                Air_check(i + 1 == block->insts.size, "only the last instruction of a block may have no code of its own");
        }
        AirBasicBlock_dumpFooter(&plain, block);
    }
    Air_check(at == d->ranges.size, "a piece of code without its instruction");
    AirPrinter_put(&plain, "Air # Late paths\n");
    dumpRange(out, code, size, d->latePathStart, d->latePathEnd);
    if (d->latePathEnd.offset < size) {
        AirPrinter_put(&plain, "Air # Remaining\n");
        dumpRange(out, code, size, d->latePathEnd, (Label){ (uint32_t)size });
    }
}
