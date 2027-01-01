/// JavaScriptCore: b3/B3StackmapSpecial.cpp (BSD, two clauses). Written anew in C.
#include "B3StackmapSpecial.h"

void B3StackmapSpecial_reportUsedRegisters(AirSpecial *s, AirInst *i, const RegisterSet *used)
{
    (void)s;
    B3StackmapValue *value = B3StackmapSpecial_valueOf(i);
    value->usedRegisters.bits |= used->bits;
    value->usedRegisters.upper |= used->upper;
}

RegisterSet B3StackmapSpecial_extraClobberedRegs(AirSpecial *s, AirInst *i) { (void)s; return B3StackmapSpecial_valueOf(i)->lateClobbered; }
RegisterSet B3StackmapSpecial_extraEarlyClobberedRegs(AirSpecial *s, AirInst *i) { (void)s; return B3StackmapSpecial_valueOf(i)->earlyClobbered; }

static AirArgRole B3StackmapSpecial_roleForRep(B3ValueRepKind kind)
{
    switch (kind) {
    case B3ValueRep_WarmAny: case B3ValueRep_SomeRegister: case B3ValueRep_Register: case B3ValueRep_Stack: case B3ValueRep_StackArgument: case B3ValueRep_Constant:
        return AirArg_Use;
    case B3ValueRep_SomeRegisterWithClobber:
        return AirArg_UseDef;
    case B3ValueRep_SomeLateRegister: case B3ValueRep_LateRegister:
        return AirArg_LateUse;
    case B3ValueRep_ColdAny:
        return AirArg_ColdUse;
    case B3ValueRep_LateColdAny:
        return AirArg_LateColdUse;
    case B3ValueRep_SomeEarlyRegister:
        break;
    }
    B3_unreachable("SomeEarlyRegister is for results only");
}

void B3StackmapSpecial_forEachArgImpl(B3StackmapArgs ignored, AirInst *i, B3StackmapSpecialRoleMode mode, int firstRecoverableIndex, AirArgCallback *f, void *data, int defArgWidth)
{
    B3StackmapValue *value = B3StackmapSpecial_valueOf(i);
    AirArg *args = AirInst_args(i);
    uint32_t numChildren = B3Value_numChildren(&value->base);
    B3_check(numChildren >= ignored.numIgnoredB3Args && i->numArgs >= ignored.numIgnoredAirArgs
        && i->numArgs - ignored.numIgnoredAirArgs >= numChildren - ignored.numIgnoredB3Args, "a Patch with fewer operands than its stackmap");
    for (uint32_t n = 0; n < numChildren - ignored.numIgnoredB3Args; n++) {
        AirArg *arg = &args[n + ignored.numIgnoredAirArgs];
        const B3Value *child = B3Value_children(&value->base)[n + ignored.numIgnoredB3Args];
        AirArgRole role = AirArg_LateColdUse;
        bool isAsRep = mode == RoleMode_SameAsRep;
        if (mode == RoleMode_ForceLateUseUnlessRecoverable) {
            B3_check(firstRecoverableIndex != B3StackmapSpecial_none, "nothing to recover from");
            isAsRep = AirArg_equals(arg, &args[firstRecoverableIndex]) || AirArg_equals(arg, &args[firstRecoverableIndex + 1]);
        }
        if (isAsRep) {
            role = B3StackmapSpecial_roleForRep((B3ValueRepKind)B3StackmapValue_rep(value, n + ignored.numIgnoredB3Args).kind);
            if (!AirArg_isLateUse(role) && defArgWidth != B3StackmapSpecial_none && defArgWidth < (int)B3Type_width(child->type)) {
                B3_check(!AirArg_isAnyDef(role), "a check that clobbers an operand of its stackmap");
                role = AirArg_isColdUse(role) ? AirArg_LateColdUse : AirArg_LateUse;
            }
        }
        f(data, arg, role, B3StackmapSpecial_bankForType(child->type), B3Type_width(child->type));
    }
}

bool B3StackmapSpecial_isValidImpl(const AirSpecial *s, B3StackmapArgs ignored, const AirInst *i)
{
    B3StackmapValue *value = B3StackmapSpecial_valueOf(i);
    const AirArg *args = AirInst_args((AirInst *)i);
    uint32_t numChildren = B3Value_numChildren(&value->base);
    B3_check(i->numArgs >= ignored.numIgnoredAirArgs && numChildren >= ignored.numIgnoredB3Args, "a Patch with fewer operands than its branch");
    if (i->numArgs - ignored.numIgnoredAirArgs < numChildren - ignored.numIgnoredB3Args)
        return false;
    for (uint32_t n = 0; n < numChildren - ignored.numIgnoredB3Args; n++) {
        if (!B3StackmapSpecial_isArgValidForType(&args[n + ignored.numIgnoredAirArgs], B3Value_children(&value->base)[n + ignored.numIgnoredB3Args]->type))
            return false;
    }
    B3_check(value->reps.size <= numChildren, "more wishes than children");
    for (uint32_t n = ignored.numIgnoredB3Args; n < value->reps.size; n++) {
        if (!B3StackmapSpecial_isArgValidForRep(s->code, &args[n - ignored.numIgnoredB3Args + ignored.numIgnoredAirArgs], value->reps.data[n]))
            return false;
    }
    return true;
}

bool B3StackmapSpecial_admitsStackImpl(B3StackmapArgs ignored, const AirInst *i, uint32_t argIndex)
{
    B3StackmapValue *value = B3StackmapSpecial_valueOf(i);
    uint32_t index = argIndex - ignored.numIgnoredAirArgs + ignored.numIgnoredB3Args;
    if (index >= B3Value_numChildren(&value->base))
        return false;
    return B3ValueRep_isAny(B3StackmapValue_rep(value, index));
}

void B3StackmapSpecial_repsImpl(const AirGenerationContext *context, B3StackmapArgs ignored, const AirInst *i, B3ValueRep *into)
{
    const AirArg *args = AirInst_args((AirInst *)i);
    for (uint32_t n = 0; n < B3Value_numChildren(i->origin) - ignored.numIgnoredB3Args; n++)
        into[n] = B3StackmapSpecial_repForArg(context->code, &args[n + ignored.numIgnoredAirArgs]);
}

bool B3StackmapSpecial_isArgValidForType(const AirArg *arg, B3Type type)
{
    if (arg->kind != AirArg_Tmp && arg->kind != AirArg_Imm && arg->kind != AirArg_BigImm && !AirArg_isStackMemory(arg))
        return false;
    return AirArg_canRepresent(arg, type);
}

static bool B3StackmapSpecial_isRegister(const AirArg *arg, Reg reg) { return arg->kind == AirArg_Tmp && arg->base == AirTmp_fromReg(reg); }

static bool B3StackmapSpecial_isArgumentPlace(const AirCode *c, const AirArg *arg, int32_t offsetFromSP)
{
    if (arg->kind == AirArg_CallArg)
        return arg->offset == offsetFromSP;
    if ((arg->kind != AirArg_Addr && arg->kind != AirArg_ExtendedOffsetAddr) || !c->frameSize)
        return false;
    return (arg->base == AirTmp_fromReg(callFrameRegister) && arg->offset == (int64_t)offsetFromSP - c->frameSize)
        || (arg->base == AirTmp_fromReg(stackPointerRegister) && arg->offset == offsetFromSP);
}

bool B3StackmapSpecial_isArgValidForRep(const AirCode *c, const AirArg *arg, B3ValueRep rep)
{
    switch ((B3ValueRepKind)rep.kind) {
    case B3ValueRep_WarmAny: case B3ValueRep_ColdAny: case B3ValueRep_LateColdAny:
        return true;
    case B3ValueRep_SomeRegister: case B3ValueRep_SomeRegisterWithClobber: case B3ValueRep_SomeEarlyRegister: case B3ValueRep_SomeLateRegister:
        return arg->kind == AirArg_Tmp;
    case B3ValueRep_LateRegister: case B3ValueRep_Register:
        return B3StackmapSpecial_isRegister(arg, rep.reg);
    case B3ValueRep_StackArgument:
        return B3StackmapSpecial_isArgumentPlace(c, arg, rep.offset);
    case B3ValueRep_Stack: case B3ValueRep_Constant:
        break;
    }
    B3_unreachable("Stack and Constant are no wishes");
}

B3ValueRep B3StackmapSpecial_repForArg(const AirCode *c, const AirArg *arg)
{
    if (arg->kind == AirArg_Tmp) {
        B3_check(AirTmp_isReg(arg->base), "an operand of a stackmap without a register");
        return B3ValueRep_reg(AirTmp_reg(arg->base));
    }
    if (arg->kind == AirArg_Imm || arg->kind == AirArg_BigImm)
        return B3ValueRep_constant(arg->value);
    B3_check(arg->kind == AirArg_Addr || arg->kind == AirArg_ExtendedOffsetAddr, "an operand of a stackmap without a place");
    if (arg->base == AirTmp_fromReg(callFrameRegister))
        return B3ValueRep_stack(arg->offset);
    B3_check(arg->kind == AirArg_Addr && arg->base == AirTmp_fromReg(stackPointerRegister), "an operand of a stackmap outside of the frame");
    return B3ValueRep_stack(arg->offset - (int32_t)c->frameSize);
}

const char *B3StackmapSpecialRoleMode_name(B3StackmapSpecialRoleMode mode)
{
    switch (mode) {
    case RoleMode_SameAsRep:
        return "SameAsRep";
    case RoleMode_ForceLateUseUnlessRecoverable:
        return "ForceLateUseUnlessRecoverable";
    case RoleMode_ForceLateUse:
        return "ForceLateUse";
    }
    B3_unreachable("no such mode");
}
