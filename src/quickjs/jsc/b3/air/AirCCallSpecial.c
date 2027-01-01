/// JavaScriptCore: b3/air/AirCCallSpecial.h, AirCCallSpecial.cpp (BSD, two clauses). Written anew in C. The operands of the Patch: the special, the callee, two registers and one for fractions with
/// what comes back, then the argument registers that this call uses. Arguments on the stack are stored by who makes the call.
#include "AirInternal.h"

enum { AirCCallSpecial_calleeArgOffset = 1, AirCCallSpecial_returnGPArgOffset = 2, AirCCallSpecial_returnFPArgOffset = 4, AirCCallSpecial_argArgOffset = 5 };
/// Not an argument register, and nobody may pass one in it.
enum { AirCCallSpecial_calleeScratch = nonPreservedNonArgumentGPR0 };

static Width AirCCallSpecial_conservativeWidth(const AirSpecial *s, Bank bank) { return bank == FP && s->code->proc->usesSIMD ? Width128 : Width64; }

static void AirCCallSpecial_forEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data)
{
    AirArg *args = AirInst_args(i);
    f(data, &args[AirCCallSpecial_calleeArgOffset], AirArg_Use, GP, Width64);
    f(data, &args[AirCCallSpecial_returnGPArgOffset], AirArg_Def, GP, Width64);
    f(data, &args[AirCCallSpecial_returnGPArgOffset + 1], AirArg_Def, GP, Width64);
    f(data, &args[AirCCallSpecial_returnFPArgOffset], AirArg_Def, FP, AirCCallSpecial_conservativeWidth(s, FP));
    for (uint32_t n = AirCCallSpecial_argArgOffset; n < i->numArgs; n++) {
        Bank bank = AirArg_bank(&args[n]);
        f(data, &args[n], AirArg_Use, bank, AirCCallSpecial_conservativeWidth(s, bank));
    }
}

static bool AirCCallSpecial_isRegister(const AirArg *arg, Reg reg) { return arg->kind == AirArg_Tmp && arg->base == AirTmp_fromReg(reg); }

static bool AirCCallSpecial_isValid(AirSpecial *s, AirInst *i)
{
    (void)s;
    if (i->numArgs < AirCCallSpecial_argArgOffset)
        return false;
    const AirArg *args = AirInst_args(i), *callee = &args[AirCCallSpecial_calleeArgOffset];
    if (!AirArg_isGP(callee) || !AirArg_isValidFormForWidth(callee, Width64))
        return false;
    if (callee->kind != AirArg_Imm && callee->kind != AirArg_BigImm && callee->kind != AirArg_Tmp && callee->kind != AirArg_Addr && callee->kind != AirArg_ExtendedOffsetAddr && callee->kind != AirArg_Stack
        && callee->kind != AirArg_CallArg)
        return false;
    if (!AirCCallSpecial_isRegister(&args[AirCCallSpecial_returnGPArgOffset], returnValueGPR) || !AirCCallSpecial_isRegister(&args[AirCCallSpecial_returnGPArgOffset + 1], returnValueGPR2) || !AirCCallSpecial_isRegister(&args[AirCCallSpecial_returnFPArgOffset], returnValueFPR))
        return false;
    for (uint32_t n = AirCCallSpecial_argArgOffset; n < i->numArgs; n++) {
        if (!AirArg_isReg(&args[n]) || AirCCallSpecial_isRegister(&args[n], AirCCallSpecial_calleeScratch))
            return false;
    }
    return true;
}

static bool AirCCallSpecial_admitsStack(AirSpecial *s, AirInst *i, uint32_t argIndex)
{
    (void)s, (void)i;
#if defined(__x86_64__) || defined(_M_X64)
    return argIndex == AirCCallSpecial_calleeArgOffset;
#else
    (void)argIndex;
    return false;
#endif
}

static void AirCCallSpecial_reportUsedRegisters(AirSpecial *s, AirInst *i, const RegisterSet *used) { (void)s, (void)i, (void)used; }

static Jump AirCCallSpecial_generate(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    (void)s, (void)context;
    const AirArg *callee = &AirInst_args(i)[AirCCallSpecial_calleeArgOffset];
    if (callee->kind == AirArg_Imm || callee->kind == AirArg_BigImm) {
        move_ir(jit, TrustedImm(callee->value), AirCCallSpecial_calleeScratch);
        call_r(jit, AirCCallSpecial_calleeScratch);
    } else if (callee->kind == AirArg_Tmp) {
        Air_check(AirArg_isReg(callee), "a callee without a register");
        call_r(jit, AirTmp_reg(callee->base));
    } else {
        Air_check((callee->kind == AirArg_Addr || callee->kind == AirArg_ExtendedOffsetAddr) && AirTmp_isReg(callee->base), "a callee without a place");
        call_m(jit, (Address){ AirTmp_reg(callee->base), callee->offset });
    }
    return (Jump){ 0 };
}

static RegisterSet AirCCallSpecial_extraEarlyClobberedRegs(AirSpecial *s, AirInst *i) { (void)s, (void)i; return (RegisterSet){ 0, 0 }; }

/// All that a call of C destroys, without what it gives back: those are operands.
static RegisterSet AirCCallSpecial_extraClobberedRegs(AirSpecial *s, AirInst *i)
{
    (void)i;
    RegisterSet all = { RegisterSet_allGPRs().bits | RegisterSet_allFPRs().bits, s->code->proc->usesSIMD ? RegisterSet_allFPRs().bits : 0 };
    RegisterSet result = RegisterSet_registersToSaveForCCall(all);
    uint64_t returned = RegisterSet_bit(returnValueGPR) | RegisterSet_bit(returnValueGPR2) | RegisterSet_bit(returnValueFPR);
    return (RegisterSet){ result.bits & ~returned, result.upper & ~returned };
}

static void AirCCallSpecial_dump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "CCall"); }
static void AirCCallSpecial_deepDump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "function call that uses the C calling convention."); }

static const AirSpecialType AirCCallSpecial_cCallSpecialType = {
    .name = "CCall", .forEachArg = AirCCallSpecial_forEachArg, .isValid = AirCCallSpecial_isValid, .admitsStack = AirCCallSpecial_admitsStack, .admitsExtendedOffsetAddr = AirCCallSpecial_admitsStack, .reportUsedRegisters = AirCCallSpecial_reportUsedRegisters,
    .generate = AirCCallSpecial_generate, .extraEarlyClobberedRegs = AirCCallSpecial_extraEarlyClobberedRegs, .extraClobberedRegs = AirCCallSpecial_extraClobberedRegs, .dump = AirCCallSpecial_dump, .deepDump = AirCCallSpecial_deepDump,
};

AirSpecial *AirCode_cCallSpecial(AirCode *c)
{
    if (!c->theCCallSpecial) {
        AirSpecial *s = Arena_allocate(c->arena, sizeof *s);
        s->type = &AirCCallSpecial_cCallSpecialType;
        c->theCCallSpecial = AirCode_addSpecial(c, s);
    }
    return c->theCCallSpecial;
}
