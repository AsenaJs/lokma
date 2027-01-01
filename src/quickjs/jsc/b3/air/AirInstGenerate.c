/// JavaScriptCore: Inst::generate(), which opcode_generator.rb writes, and the generate() of AirCustom.h (BSD, two clauses). Written anew in C: an instruction whose registers are known is handed to
/// MacroAssembler_emit().
#include "AirInternal.h"

static Reg registerOf(AirTmp tmp)
{
    Air_check(AirTmp_isReg(tmp), "a name without a register when code is written");
    return AirTmp_reg(tmp);
}

static EmitArg emitArg(const AirArg *a)
{
    switch ((AirArgKind)a->kind) {
    case AirArg_Tmp:
        return (EmitArg){ .kind = Arg_Reg, .reg = registerOf(a->base) };
    case AirArg_Imm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_FPImm32: case AirArg_FPImm64:
        return (EmitArg){ .kind = Arg_Imm, .value = a->value };
    case AirArg_BigImm:
        return (EmitArg){ .kind = Arg_BigImm, .value = a->value };
    case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr:
        return (EmitArg){ .kind = Arg_Addr, .reg = registerOf(a->base), .offset = a->kind == AirArg_SimpleAddr ? 0 : a->offset };
    case AirArg_Index: {
        static const uint8_t extends[] = { [AirArgExtend_ZExt32] = Extend_ZExt32, [AirArgExtend_SExt32] = Extend_SExt32, [AirArgExtend_None] = Extend_None };
        return (EmitArg){ .kind = Arg_Index, .reg = registerOf(a->base), .index = registerOf(a->index), .scale = a->scale, .offset = a->offset, .value = extends[a->extend] };
    }
    case AirArg_PreIndex:
        return (EmitArg){ .kind = Arg_PreIndex, .reg = registerOf(a->base), .offset = a->offset };
    case AirArg_PostIndex:
        return (EmitArg){ .kind = Arg_PostIndex, .reg = registerOf(a->base), .offset = a->offset };
    case AirArg_RelCond:
        return (EmitArg){ .kind = Arg_RelCond, .value = a->condition };
    case AirArg_ResCond:
        return (EmitArg){ .kind = Arg_ResCond, .value = a->condition };
    case AirArg_DoubleCond:
        return (EmitArg){ .kind = Arg_DoubleCond, .value = a->condition };
    case AirArg_StatusCond:
        return (EmitArg){ .kind = Arg_StatusCond, .value = a->condition };
    case AirArg_SIMDInfo:
        return (EmitArg){ .kind = Arg_SIMDInfo, .scale = a->scale, .value = a->condition };
    case AirArg_ZeroReg:
#if defined(__x86_64__) || defined(_M_X64)
        break;
#else
        return (EmitArg){ .kind = Arg_ZeroReg, .reg = zeroRegister };
#endif
    case AirArg_Invalid: case AirArg_FPImm128: case AirArg_Stack: case AirArg_CallArg: case AirArg_Special: case AirArg_WidthArg:
        break;
    }
    Air_unreachable("an operand that no machine instruction takes");
}

Jump AirInst_generate(AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    AirArg *args = AirInst_args(i);
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None: {
        if (airOpcodeAttributes[i->opcode] & AirAttribute_nocode)
            return (Jump){ 0 };
        EmitArg operands[AirForm_maximumArgs];
        Air_check(i->numArgs <= AirForm_maximumArgs, "too many operands");
        for (uint32_t n = 0; n < i->numArgs; n++)
            operands[n] = emitArg(&args[n]);
        return MacroAssembler_emit(jit, (AirOpcode)i->opcode, i->numArgs, operands);
    }
    case AirCustom_Patch: {
        Air_check(i->numArgs && args[0].kind == AirArg_Special, "a Patch without its special");
        AirSpecial *special = args[0].special;
        return special->type->generate(special, i, jit, context);
    }
    case AirCustom_Shuffle:
        Air_unreachable("a Shuffle that nobody has lowered");
    case AirCustom_ColdCCall:
        Air_unreachable("a call of C that nobody has lowered");
    case AirCustom_EntrySwitch:
        Air_unreachable("an EntrySwitch that nobody has lowered");
    case AirCustom_WasmBoundsCheck:
        Air_unreachable("WasmBoundsCheck belongs to WebAssembly and is not written");
    }
    Air_unreachable("no such custom opcode");
}
