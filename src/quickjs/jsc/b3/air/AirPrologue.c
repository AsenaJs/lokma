/// JavaScriptCore: defaultPrologueGenerator() and Code::emitEpilogue() of b3/air/AirCode.cpp (BSD, two clauses). Written anew in C. Stands apart from AirCode.c because it needs the assembler.
#include "AirInternal.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { offsetsMayNeedScratch = false };
#else
enum { offsetsMayNeedScratch = true };
#endif

void AirCode_defaultPrologue(MacroAssembler *jit, AirCode *code, AirGenerationContext *context, void *data)
{
    (void)context, (void)data;
    emitFunctionPrologue(jit);
    bool before = offsetsMayNeedScratch && MacroAssembler_beginAllowScratch(jit);
    if (code->frameSize)
        sub64_ir(jit, TrustedImm(code->frameSize), stackPointerRegister);
    emitSaveCalleeSavesFor(jit, AirCode_calleeSaveRegisterAtOffsetList(code));
    if (offsetsMayNeedScratch)
        MacroAssembler_endScratchScope(jit, before);
}

void AirCode_emitEpilogue(AirCode *c, MacroAssembler *jit)
{
    if (c->frameSize) {
        bool before = offsetsMayNeedScratch && MacroAssembler_beginAllowScratch(jit);
        emitRestoreCalleeSavesFor(jit, AirCode_calleeSaveRegisterAtOffsetList(c));
        emitFunctionEpilogue(jit);
        if (offsetsMayNeedScratch)
            MacroAssembler_endScratchScope(jit, before);
    } else
        emitFunctionEpilogueWithEmptyFrame(jit);
    ret(jit);
}
