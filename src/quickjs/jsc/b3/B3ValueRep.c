/// JavaScriptCore: b3/B3ValueRep.h, B3ValueRep.cpp (BSD, two clauses). Written anew in C. The text of a rep is B3ValueRep_dump() of B3Dump.c.
#include "B3Internal.h"
#include "osr.h"

RegisterSet B3ValueRep_usedRegisters(B3ValueRep r, bool usesSIMD)
{
    switch ((B3ValueRepKind)r.kind) {
    case B3ValueRep_WarmAny: case B3ValueRep_ColdAny: case B3ValueRep_LateColdAny: case B3ValueRep_SomeRegister: case B3ValueRep_SomeRegisterWithClobber: case B3ValueRep_SomeEarlyRegister:
    case B3ValueRep_SomeLateRegister: case B3ValueRep_Constant:
        return (RegisterSet){ 0, 0 };
    case B3ValueRep_LateRegister: case B3ValueRep_Register:
        return (RegisterSet){ RegisterSet_bit(r.reg), usesSIMD && r.reg >= firstFPRIndex ? RegisterSet_bit(r.reg) : 0 };
    case B3ValueRep_Stack: case B3ValueRep_StackArgument:
        return (RegisterSet){ RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(callFrameRegister), 0 };
    }
    B3_unreachable("no such rep");
}

RegisterSet B3ValueRep_usedRegistersOfList(const B3ValueRep *reps, uint32_t count, bool usesSIMD)
{
    RegisterSet result = { 0, 0 };
    for (uint32_t i = 0; i < count; i++) {
        RegisterSet one = B3ValueRep_usedRegisters(reps[i], usesSIMD);
        result.bits |= one.bits;
        result.upper |= one.upper;
    }
    return result;
}

static bool B3ValueRep_isRegister(B3ValueRep r) { return r.kind == B3ValueRep_Register || r.kind == B3ValueRep_LateRegister; }

void B3ValueRep_emitRestore(B3ValueRep r, MacroAssembler *jit, Reg reg)
{
    B3_check(B3ValueRep_isRegister(r) || r.kind == B3ValueRep_Stack || r.kind == B3ValueRep_Constant, "a rep without a place");
    bool toGPR = reg < firstFPRIndex, fromGPR = r.reg < firstFPRIndex;
    Address place = { callFrameRegister, r.offset };
    if (B3ValueRep_isRegister(r)) {
        if (toGPR)
            fromGPR ? move_rr(jit, r.reg, reg) : moveDoubleTo64_fr(jit, r.reg, reg);
        else
            fromGPR ? move64ToDouble_rf(jit, r.reg, reg) : moveDouble_ff(jit, r.reg, reg);
    } else if (r.kind == B3ValueRep_Stack)
        toGPR ? load64_mr(jit, place, reg) : loadDouble_mf(jit, place, reg);
    else {
        GPRReg into = toGPR ? reg : scratchRegister;
        move_ir(jit, TrustedImm(r.value), into);
        if (!toGPR)
            move64ToDouble_rf(jit, into, reg);
    }
}

ValueRecovery B3ValueRep_recoveryForJSValue(B3ValueRep r)
{
    ValueRecovery result = { 0 };
    if (B3ValueRep_isRegister(r)) {
        B3_check(r.reg < firstFPRIndex, "a JSValue in a register for fractions");
        result.technique = InGPR;
        result.source.gpr = r.reg;
    } else if (r.kind == B3ValueRep_Stack) {
        B3_check(!(r.offset % 8), "a JSValue at a crooked place");
        result.technique = DisplacedInJSStack;
        result.source.virtualReg = r.offset / 8;
    } else {
        B3_check(r.kind == B3ValueRep_Constant, "a rep without a place");
        result.technique = ValueRecovery_Constant;
        result.source.constant = (EncodedJSValue)r.value;
    }
    return result;
}
