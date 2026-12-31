/// JavaScriptCore: b3/air/AirCCallSpecial.h, AirCCallSpecial.cpp (BSD, two clauses). Written anew in C. The operands of the Patch: the special, the callee, two registers and one for fractions with
/// what comes back, then the argument registers that this call uses. Arguments on the stack are stored by who makes the call.
#include "AirInternal.h"

enum { calleeArgOffset = 1, returnGPArgOffset = 2, returnFPArgOffset = 4, argArgOffset = 5 };
/// Not an argument register, and nobody may pass one in it.
enum { calleeScratch = nonPreservedNonArgumentGPR0 };

static Width conservativeWidth(const AirSpecial *s, Bank bank) { return bank == FP && s->code->proc->usesSIMD ? Width128 : Width64; }

static void forEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data)
{
    AirArg *args = AirInst_args(i);
    f(data, &args[calleeArgOffset], AirArg_Use, GP, Width64);
    f(data, &args[returnGPArgOffset], AirArg_Def, GP, Width64);
    f(data, &args[returnGPArgOffset + 1], AirArg_Def, GP, Width64);
    f(data, &args[returnFPArgOffset], AirArg_Def, FP, conservativeWidth(s, FP));
    for (uint32_t n = argArgOffset; n < i->numArgs; n++) {
        Bank bank = AirArg_bank(&args[n]);
        f(data, &args[n], AirArg_Use, bank, conservativeWidth(s, bank));
    }
}

static bool isRegister(const AirArg *arg, Reg reg) { return arg->kind == AirArg_Tmp && arg->base == AirTmp_fromReg(reg); }

static bool isValid(AirSpecial *s, AirInst *i)
{
    (void)s;
    if (i->numArgs < argArgOffset)
        return false;
    const AirArg *args = AirInst_args(i), *callee = &args[calleeArgOffset];
    if (!AirArg_isGP(callee))
        return false;
    if (callee->kind != AirArg_BigImm && callee->kind != AirArg_Tmp && callee->kind != AirArg_Addr && callee->kind != AirArg_ExtendedOffsetAddr && callee->kind != AirArg_Stack
        && callee->kind != AirArg_CallArg)
        return false;
    if (!isRegister(&args[returnGPArgOffset], returnValueGPR) || !isRegister(&args[returnGPArgOffset + 1], returnValueGPR2) || !isRegister(&args[returnFPArgOffset], returnValueFPR))
        return false;
    for (uint32_t n = argArgOffset; n < i->numArgs; n++) {
        if (!AirArg_isReg(&args[n]) || isRegister(&args[n], calleeScratch))
            return false;
    }
    return true;
}

static bool admitsStack(AirSpecial *s, AirInst *i, uint32_t argIndex)
{
    (void)s, (void)i;
#if defined(__x86_64__) || defined(_M_X64)
    return argIndex == calleeArgOffset;
#else
    (void)argIndex;
    return false;
#endif
}

static void reportUsedRegisters(AirSpecial *s, AirInst *i, const RegisterSet *used) { (void)s, (void)i, (void)used; }

static Jump generate(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    (void)s, (void)context;
    const AirArg *callee = &AirInst_args(i)[calleeArgOffset];
    if (callee->kind == AirArg_Imm || callee->kind == AirArg_BigImm) {
        move_ir(jit, TrustedImm(callee->value), calleeScratch);
        call_r(jit, calleeScratch);
    } else if (callee->kind == AirArg_Tmp) {
        Air_check(AirArg_isReg(callee), "a callee without a register");
        call_r(jit, AirTmp_reg(callee->base));
    } else {
        Air_check((callee->kind == AirArg_Addr || callee->kind == AirArg_ExtendedOffsetAddr) && AirTmp_isReg(callee->base), "a callee without a place");
        call_m(jit, (Address){ AirTmp_reg(callee->base), callee->offset });
    }
    return (Jump){ 0 };
}

static RegisterSet extraEarlyClobberedRegs(AirSpecial *s, AirInst *i) { (void)s, (void)i; return (RegisterSet){ 0, 0 }; }

/// All that a call of C destroys, without what it gives back: those are operands.
static RegisterSet extraClobberedRegs(AirSpecial *s, AirInst *i)
{
    (void)i;
    RegisterSet all = { RegisterSet_allGPRs().bits | RegisterSet_allFPRs().bits, s->code->proc->usesSIMD ? RegisterSet_allFPRs().bits : 0 };
    RegisterSet result = RegisterSet_registersToSaveForCCall(all);
    uint64_t returned = RegisterSet_bit(returnValueGPR) | RegisterSet_bit(returnValueGPR2) | RegisterSet_bit(returnValueFPR);
    return (RegisterSet){ result.bits & ~returned, result.upper & ~returned };
}

static void dump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "CCall"); }
static void deepDump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "function call that uses the C calling convention."); }

static const AirSpecialType cCallSpecialType = {
    .name = "CCall", .forEachArg = forEachArg, .isValid = isValid, .admitsStack = admitsStack, .admitsExtendedOffsetAddr = admitsStack, .reportUsedRegisters = reportUsedRegisters,
    .generate = generate, .extraEarlyClobberedRegs = extraEarlyClobberedRegs, .extraClobberedRegs = extraClobberedRegs, .dump = dump, .deepDump = deepDump,
};

AirSpecial *AirCode_cCallSpecial(AirCode *c)
{
    if (!c->theCCallSpecial) {
        AirSpecial *s = Arena_allocate(c->arena, sizeof *s);
        s->type = &cCallSpecialType;
        c->theCCallSpecial = AirCode_addSpecial(c, s);
    }
    return c->theCCallSpecial;
}
