/// JavaScriptCore: b3/air/AirInst.h, AirInst.cpp, AirInstInlines.h, AirCustom.h, AirCustom.cpp, AirKind.h, and what opcode_generator.rb writes about an instruction (BSD, two clauses).
/// Written anew in C, over the tables of AirOpcodeGenerated.c.
#include "AirInternal.h"

static const AirArg *constArgs(const AirInst *i) { return AirInst_args((AirInst *)i); }
static AirSpecial *specialOf(const AirInst *i)
{
    const AirArg *first = constArgs(i);
    Air_check(i->opcode == Air_Patch && i->numArgs && first->kind == AirArg_Special, "a Patch without its special");
    return first->special;
}

void AirInst_setArgs(AirCode *c, AirInst *i, uint32_t count, const AirArg *args)
{
    Air_check(count <= UINT16_MAX, "too many operands");
    if (count > AirInst_inlineArgs) {
        AirArg *list = Arena_allocate(c->arena, count * sizeof *list);
        memcpy(list, args, count * sizeof *list);
        i->args = list;
    } else if (count)
        memmove(i->inlined, args, count * sizeof *args);
    i->numArgs = (uint16_t)count;
}

AirInst AirInst_make(AirCode *c, AirOpcode opcode, B3Value *origin, uint32_t count, const AirArg *args)
{
    AirInst inst = { .opcode = (uint16_t)opcode, .origin = origin };
    AirInst_setArgs(c, &inst, count, args);
    return inst;
}

AirInst AirInst_clone(AirCode *c, const AirInst *i)
{
    AirInst copy = *i;
    if (i->numArgs > AirInst_inlineArgs)
        AirInst_setArgs(c, &copy, i->numArgs, i->args);
    return copy;
}

static const B3CCallValue *cCallOf(const AirInst *i)
{
    return i->origin && i->origin->kind.opcode == B3_CCall ? (const B3CCallValue *)i->origin : NULL;
}

/// cCallResultCount(): one for each part of a pair.
static uint32_t cCallResultCount(const B3Procedure *proc, const B3CCallValue *call, const B3Type **types)
{
    B3Type type = call->base.type;
    if (type == B3_Void)
        return 0;
    if (!B3Type_isTuple(type)) {
        *types = &call->base.type;
        return 1;
    }
    uint32_t tuple = type & ~(uint32_t)B3_Tuple;
    Air_check(proc->tuples.data[tuple].count == 2, "C gives back two values at most");
    *types = proc->tuples.data[tuple].types;
    return 2;
}

static Width widthForType(B3Type type)
{
    Air_check(type != B3_Void && !B3Type_isTuple(type), "a type without a width");
    return type == B3_Int32 || type == B3_Float ? Width32 : type == B3_V128 ? Width128 : Width64;
}

static Bank bankForType(B3Type type) { return B3Type_isInt(type) ? GP : FP; }

static void forEachArgOfCCall(AirInst *i, AirArgCallback *f, void *data)
{
    const B3CCallValue *call = cCallOf(i);
    Air_check(call, "a call without its value");
    AirArg *args = AirInst_args(i);
    AirArgRole use = AirArg_cooled(AirArg_Use);
    uint32_t next = 1;
    f(data, &args[next++], use, GP, Width64);
    const B3Type *types = NULL;
    uint32_t results = cCallResultCount(args[0].special->code->proc, call, &types);
    for (uint32_t n = 0; n < results; n++)
        f(data, &args[next++], AirArg_Def, bankForType(types[n]), widthForType(types[n]));
    B3Value *const *children = B3Value_children(i->origin);
    for (uint32_t n = 1; n < B3Value_numChildren(i->origin); n++)
        f(data, &args[next++], use, bankForType(children[n]->type), widthForType(children[n]->type));
}

static void forEachArgOfShuffle(AirInst *i, AirArgCallback *f, void *data)
{
    AirArg *args = AirInst_args(i);
    for (uint32_t n = 0; n + 2 < i->numArgs; n += 3) {
        Width width = AirArg_width(&args[n + 2]);
        Bank bank = AirArg_isGP(&args[n]) && AirArg_isGP(&args[n + 1]) ? GP : FP;
        f(data, &args[n], AirArg_Use, bank, width);
        f(data, &args[n + 1], AirArg_Def, bank, width);
        f(data, &args[n + 2], AirArg_Use, GP, Width8);
    }
}

void AirInst_forEachArg(AirInst *i, AirArgCallback *f, void *data)
{
    AirArg *args = AirInst_args(i);
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None: {
        const AirOverload *overload = AirOpcode_overload(i->opcode, i->numArgs);
        Air_check(overload, "an instruction with a number of operands that it does not take");
        const uint8_t *signature = &airSignatures[overload->signature];
        for (uint32_t n = 0; n < overload->numArgs; n++)
            f(data, &args[n], (AirArgRole)(signature[n] & 15), (Bank)(signature[n] >> 4 & 1), (Width)(signature[n] >> 5));
        return;
    }
    case AirCustom_EntrySwitch:
        return;
    case AirCustom_Shuffle:
        forEachArgOfShuffle(i, f, data);
        return;
    case AirCustom_Patch: {
        AirSpecial *special = specialOf(i);
        f(data, &args[0], AirArg_Use, GP, Width64);
        special->type->forEachArg(special, i, f, data);
        return;
    }
    case AirCustom_ColdCCall:
        forEachArgOfCCall(i, f, data);
        return;
    case AirCustom_WasmBoundsCheck:
        for (uint32_t n = 0; n < i->numArgs; n++)
            f(data, &args[n], AirArg_Use, GP, Width64);
        return;
    }
    Air_unreachable("no such custom opcode");
}

typedef struct EachTmp { AirTmpCallback *f; void *data; } EachTmp;
static void eachTmp(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    const EachTmp *each = data;
    AirArg_forEachTmp(arg, role, bank, width, each->f, each->data);
}

void AirInst_forEachTmp(AirInst *i, AirTmpCallback *f, void *data)
{
    AirInst_forEachArg(i, eachTmp, &(EachTmp){ f, data });
}

typedef struct Filtered { bool (*wanted)(AirArgRole role); AirTmpCallback *tmp; AirArgCallback *arg; void *data; } Filtered;
static void filterTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    const Filtered *f = data;
    if (f->wanted(role))
        f->tmp(f->data, tmp, role, bank, width);
}
static void filterArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    const Filtered *f = data;
    if (f->wanted(role))
        f->arg(f->data, arg, role, bank, width);
}

static void atBoundary(AirInst *previous, AirInst *next, bool (*late)(AirArgRole), bool (*early)(AirArgRole), AirTmpCallback *tmp, AirArgCallback *arg, void *data)
{
    AirInst *insts[] = { previous, next };
    bool (*const wanted[])(AirArgRole) = { late, early };
    for (int n = 0; n < 2; n++) {
        if (!insts[n])
            continue;
        Filtered filtered = { wanted[n], tmp, arg, data };
        if (tmp)
            AirInst_forEachTmp(insts[n], filterTmp, &filtered);
        else
            AirInst_forEachArg(insts[n], filterArg, &filtered);
    }
}

void AirInst_forEachTmpUse(AirInst *previous, AirInst *next, AirTmpCallback *f, void *data) { atBoundary(previous, next, AirArg_isLateUse, AirArg_isEarlyUse, f, NULL, data); }
void AirInst_forEachTmpDef(AirInst *previous, AirInst *next, AirTmpCallback *f, void *data) { atBoundary(previous, next, AirArg_isLateDef, AirArg_isEarlyDef, f, NULL, data); }
void AirInst_forEachArgUse(AirInst *previous, AirInst *next, AirArgCallback *f, void *data) { atBoundary(previous, next, AirArg_isLateUse, AirArg_isEarlyUse, NULL, f, data); }
void AirInst_forEachArgDef(AirInst *previous, AirInst *next, AirArgCallback *f, void *data) { atBoundary(previous, next, AirArg_isLateDef, AirArg_isEarlyDef, NULL, f, data); }

typedef struct Clobbers { AirClobberCallback *f; void *data; } Clobbers;
static void reportDef(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    const Clobbers *c = data;
    c->f(c->data, *tmp, role, bank, width, false);
}

static void reportClobbers(RegisterSet set, AirArgRole role, AirClobberCallback *f, void *data)
{
    for (uint64_t left = set.bits | set.upper; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        Bank bank = reg < firstFPRIndex ? GP : FP;
        bool hasUpper = set.upper & RegisterSet_bit(reg);
        f(data, AirTmp_fromReg(reg), role, bank, bank == FP && hasUpper ? Width128 : Width64, !(set.bits & RegisterSet_bit(reg)));
    }
}

void AirInst_forEachTmpDefWithExtraClobberedRegs(AirInst *previous, AirInst *next, AirClobberCallback *f, void *data)
{
    AirInst_forEachTmpDef(previous, next, reportDef, &(Clobbers){ f, data });
    if (previous && previous->opcode == Air_Patch)
        reportClobbers(AirInst_extraClobberedRegs(previous), AirArg_Def, f, data);
    if (next && next->opcode == Air_Patch)
        reportClobbers(AirInst_extraEarlyClobberedRegs(next), AirArg_EarlyDef, f, data);
}

RegisterSet AirInst_extraClobberedRegs(AirInst *i)
{
    AirSpecial *s = specialOf(i);
    return s->type->extraClobberedRegs(s, i);
}

RegisterSet AirInst_extraEarlyClobberedRegs(AirInst *i)
{
    AirSpecial *s = specialOf(i);
    return s->type->extraEarlyClobberedRegs(s, i);
}

void AirInst_reportUsedRegisters(AirInst *i, const RegisterSet *used)
{
    AirSpecial *s = specialOf(i);
    s->type->reportUsedRegisters(s, i, used);
}

/// Stack and CallArg stand where the table says Addr.
static uint32_t kindInTable(uint32_t kind) { return kind == AirArg_Stack || kind == AirArg_CallArg ? AirArg_Addr : kind; }

static bool processorHas(uint8_t flags)
{
    if (!(flags & ~AirFormFlag_custom))
        return true;
    uint32_t supported = CPUFeatures_supported();
    return !((flags & AirFormFlag_CPU_AVX) && !(supported & CPU_AVX)) && !((flags & AirFormFlag_CPU_ARM64_LSE) && !(supported & CPU_ARM64_LSE))
        && !((flags & AirFormFlag_CPU_ARM64_SHA3) && !(supported & CPU_ARM64_SHA3));
}

/// Whether the processor takes these kinds; `flags` are those of the form.
static bool findForm(const AirOverload *overload, uint32_t kinds, uint8_t *flags)
{
    uint32_t at = (uint32_t)(overload - airOverloads);
    for (uint32_t i = airOverloadForms[at]; i < airOverloadForms[at + 1]; i++) {
        if (airForms[i] == kinds) {
            *flags = airFormFlags[i];
            return processorHas(*flags);
        }
    }
    return false;
}

static bool isUseAddr(const AirOverload *overload, uint32_t n) { return (airSignatures[overload->signature + n] & 15) == AirArg_UseAddr; }

static bool isReg(const AirArg *a, Reg reg) { return a->kind == AirArg_Tmp && a->base == AirTmp_fromReg(reg); }

/// The functions is...Valid of AirInstInlines.h.
static bool isRuleKept(const AirInst *i, AirRule rule)
{
    const AirArg *args = constArgs(i);
#if defined(__x86_64__) || defined(_M_X64)
    switch (rule) {
    case AirRule_None: case AirRule_IndexIsNotStackPointer:
        return true;
    case AirRule_Shift:
        return isReg(&args[0], X86_ecx);
    case AirRule_X86Div:
        return isReg(&args[0], X86_eax) && isReg(&args[1], X86_edx);
    case AirRule_X86MulHigh:
        return isReg(&args[1], X86_eax) && isReg(&args[2], X86_edx);
    case AirRule_AtomicStrongCAS:
        return (i->numArgs == 3 && isReg(&args[0], X86_eax)) || (i->numArgs == 5 && isReg(&args[1], X86_eax));
    case AirRule_BranchAtomicStrongCAS:
        return isReg(&args[1], X86_eax);
    case AirRule_VectorSwizzle2:
        return false;
    }
#else
    switch (rule) {
    case AirRule_None: case AirRule_Shift:
        return true;
    case AirRule_IndexIsNotStackPointer:
        return !isReg(&args[1], stackPointerRegister);
    case AirRule_X86Div: case AirRule_X86MulHigh: case AirRule_AtomicStrongCAS: case AirRule_BranchAtomicStrongCAS:
        return false;
    case AirRule_VectorSwizzle2:
        return AirTmp_isReg(args[0].base) && AirTmp_isReg(args[1].base) && args[1].base == (args[0].base == -AirTmp_registers ? -1 : args[0].base - 1);
    }
#endif
    Air_unreachable("no such rule");
}

typedef struct CheckClobbers { RegisterSet early, late; bool isValid; } CheckClobbers;
static void checkClobbers(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    CheckClobbers *c = data;
    if (!AirTmp_isReg(*tmp))
        return;
    uint64_t bit = RegisterSet_bit(AirTmp_reg(*tmp));
    bool vector = bank == FP && width == Width128;
    if (AirArg_isEarlyUse(role) || AirArg_isEarlyDef(role))
        c->isValid &= !(bit & (c->early.bits | (vector ? c->early.upper : 0)));
    if (AirArg_isLateUse(role) || AirArg_isLateDef(role))
        c->isValid &= !(bit & (c->late.bits | (vector ? c->late.upper : 0)));
}

static bool isValidPatch(const AirInst *i)
{
    AirInst *inst = (AirInst *)i;
    if (!i->numArgs || constArgs(i)->kind != AirArg_Special || !AirArg_isValidForm(constArgs(i)))
        return false;
    AirSpecial *special = specialOf(i);
    if (!special->type->isValid(special, inst))
        return false;
    CheckClobbers check = { AirInst_extraEarlyClobberedRegs(inst), AirInst_extraClobberedRegs(inst), true };
    AirInst_forEachTmp(inst, checkClobbers, &check);
    return check.isValid;
}

static bool isValidCCall(const AirInst *i)
{
    const B3CCallValue *call = cCallOf(i);
    const AirArg *args = constArgs(i);
    if (!call || !i->numArgs || args[0].kind != AirArg_Special || !AirArg_isValidForm(args) || !args[0].special->code || !B3Value_numChildren(i->origin))
        return false;
    const B3Type *types = NULL;
    uint32_t results = cCallResultCount(args[0].special->code->proc, call, &types), children = B3Value_numChildren(i->origin);
    if (i->numArgs != 1 + results + children)
        return false;
    for (uint32_t n = 1; n < i->numArgs; n++) {
        if (args[n].kind != AirArg_Tmp && !AirArg_isStackMemory(&args[n]) && !AirArg_isSomeImm(&args[n]))
            return false;
    }
    if (!AirArg_isGP(&args[1]))
        return false;
    for (uint32_t n = 0; n < results; n++) {
        if (AirArg_isSomeImm(&args[2 + n]) || !AirArg_canRepresent(&args[2 + n], types[n]))
            return false;
    }
    for (uint32_t n = 1; n < children; n++) {
        if (!AirArg_canRepresent(&args[1 + results + n], B3Value_children(i->origin)[n]->type))
            return false;
    }
    return true;
}

/// No target twice, and no address stands on a target: all moves happen at once.
static bool isValidShuffle(const AirInst *i)
{
    const AirArg *args = constArgs(i);
    if (i->numArgs % 3)
        return false;
    for (uint32_t n = 0; n < i->numArgs; n += 3) {
        const AirArg *from = &args[n], *to = &args[n + 1];
        if (args[n + 2].kind != AirArg_WidthArg || !AirArg_isValidForm(&args[n + 2]))
            return false;
        if (!AirArg_isSomeImm(from) && (!AirArg_isCompatibleBank(from, to) || (from->kind != AirArg_Tmp && !AirArg_isMemory(from))))
            return false;
        if (to->kind != AirArg_Tmp && !AirArg_isMemory(to))
            return false;
        for (uint32_t m = 1; m < i->numArgs; m += 3) {
            if (m < n && AirArg_equals(to, &args[m]))
                return false;
            if (args[m].kind == AirArg_Tmp && ((AirArg_isMemory(from) && AirArg_usesTmp(from, args[m].base)) || (AirArg_isMemory(to) && AirArg_usesTmp(to, args[m].base))))
                return false;
        }
    }
    return true;
}

static bool isValidWasmBoundsCheck(const AirInst *i)
{
    const AirArg *args = constArgs(i);
    if (i->numArgs < 2 || i->numArgs > 3)
        return false;
    for (uint32_t n = 0; n < 2; n++) {
        if (args[n].kind != AirArg_Tmp && !AirArg_isSomeImm(&args[n]))
            return false;
    }
    return i->numArgs == 2 || args[2].kind == AirArg_Tmp;
}

static bool validMemoryOperand(AirOpcode opcode, const AirArg *arg, Width width)
{
    switch (opcode) {
    case Air_LoadPair32: case Air_StorePair32: case Air_LoadPairFloat: case Air_StorePairFloat:
    case Air_LoadPair64: case Air_StorePair64: case Air_LoadPairDouble: case Air_StorePairDouble: {
        int32_t bytes = 1 << (width - 1);
        return AirTmp_isGP(arg->base) && !(arg->offset % bytes) && arg->offset >= -64 * bytes && arg->offset <= 63 * bytes;
    }
    default:
        return AirArg_isValidFormForWidth(arg, width);
    }
}

bool AirInst_isValidForm(const AirInst *i)
{
    if (i->opcode >= AirOpcode_count)
        return false;
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None:
        break;
    case AirCustom_EntrySwitch:
        return !i->numArgs;
    case AirCustom_Shuffle:
        return isValidShuffle(i);
    case AirCustom_Patch:
        return isValidPatch(i);
    case AirCustom_ColdCCall:
        return isValidCCall(i);
    case AirCustom_WasmBoundsCheck:
        return isValidWasmBoundsCheck(i);
    }
    const AirOverload *overload = AirOpcode_overload(i->opcode, i->numArgs);
    if (!overload)
        return false;
    const AirArg *args = constArgs(i);
    uint32_t kinds = 0;
    for (uint32_t n = 0; n < i->numArgs; n++)
        kinds |= kindInTable(args[n].kind) << n * AirForm_bitsOfKind;
    uint8_t flags;
    if (!findForm(overload, kinds, &flags))
        return false;
    for (uint32_t n = 0; n < i->numArgs; n++) {
        uint8_t operand = airSignatures[overload->signature + n];
        if (args[n].kind == AirArg_Tmp && (Bank)(operand >> 4 & 1) != (AirTmp_isGP(args[n].base) ? GP : FP))
            return false;
        if (args[n].kind == AirArg_Stack && isUseAddr(overload, n) && (!args[n].slot || AirStackSlot_isSpill(args[n].slot)))
            return false;
        bool memory = args[n].kind == AirArg_Index || (args[n].kind == AirArg_Addr && !isUseAddr(overload, n));
        if (memory ? !validMemoryOperand((AirOpcode)i->opcode, &args[n], (Width)(operand >> 5)) : !AirArg_isValidForm(&args[n]))
            return false;
    }
    return !(flags & AirFormFlag_custom) || isRuleKept(i, (AirRule)airOpcodeRules[i->opcode]);
}

bool Air_isValidFormStatic(AirOpcode opcode, uint32_t count, const uint8_t *kinds)
{
    if ((unsigned)opcode >= AirOpcode_count)
        return false;
    if (opcode == Air_EntrySwitch)
        return !count;
    const AirOverload *overload = AirOpcode_overload(opcode, count);
    if (!overload)
        return false;
    uint32_t key = 0;
    for (uint32_t n = 0; n < count; n++) {
        if (kinds[n] == AirArg_Stack && isUseAddr(overload, n))
            return false;
        key |= kindInTable(kinds[n]) << n * AirForm_bitsOfKind;
    }
    uint8_t flags;
    return findForm(overload, key, &flags) && !(flags & AirFormFlag_custom);
}

bool AirInst_admitsStack(AirInst *i, uint32_t argIndex)
{
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None:
        break;
    case AirCustom_EntrySwitch: case AirCustom_WasmBoundsCheck:
        return false;
    case AirCustom_Shuffle:
        return argIndex % 3 != 2;
    case AirCustom_Patch: {
        AirSpecial *special = specialOf(i);
        return argIndex && special->type->admitsStack(special, i, argIndex);
    }
    case AirCustom_ColdCCall:
        return true;
    }
    const AirOverload *overload = AirOpcode_overload(i->opcode, i->numArgs);
    if (!overload || argIndex >= i->numArgs)
        return false;
    if (overload->admitsStackAlways >> argIndex & 1)
        return true;
    if (!(overload->admitsStackSometimes >> argIndex & 1))
        return false;
    const AirArg *args = constArgs(i);
    uint32_t kinds = 0;
    for (uint32_t n = 0; n < i->numArgs; n++)
        kinds |= (n == argIndex ? (uint32_t)AirArg_Addr : kindInTable(args[n].kind)) << n * AirForm_bitsOfKind;
    uint8_t flags;
    return findForm(overload, kinds, &flags);
}

bool AirInst_admitsExtendedOffsetAddr(AirInst *i, uint32_t argIndex)
{
    if (i->opcode != Air_Patch || !argIndex)
        return false;
    AirSpecial *special = specialOf(i);
    return special->type->admitsExtendedOffsetAddr(special, i, argIndex);
}

bool Air_isDefinitelyTerminal(AirOpcode opcode) { return airOpcodeAttributes[opcode] & AirAttribute_terminal; }
bool Air_isReturn(AirOpcode opcode) { return airOpcodeAttributes[opcode] & AirAttribute_return; }

/// An entry of AirSpecialType that is NULL answers as Air::Special does: not terminal, and with effects.
bool AirInst_isTerminal(const AirInst *i)
{
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None:
        return Air_isDefinitelyTerminal((AirOpcode)i->opcode);
    case AirCustom_EntrySwitch:
        return true;
    case AirCustom_Patch: {
        AirSpecial *special = specialOf(i);
        return special->type->isTerminal && special->type->isTerminal(special, (AirInst *)i);
    }
    case AirCustom_Shuffle: case AirCustom_ColdCCall: case AirCustom_WasmBoundsCheck:
        return false;
    }
    Air_unreachable("no such custom opcode");
}

bool AirInst_hasNonArgNonControlEffects(const AirInst *i)
{
    if (i->effects)
        return true;
    switch (AirOpcode_custom(i->opcode)) {
    case AirCustom_None:
        return airOpcodeAttributes[i->opcode] & AirAttribute_effects;
    case AirCustom_Patch: {
        AirSpecial *special = specialOf(i);
        return !special->type->hasNonArgNonControlEffects || special->type->hasNonArgNonControlEffects(special, (AirInst *)i);
    }
    case AirCustom_ColdCCall: case AirCustom_WasmBoundsCheck:
        return true;
    case AirCustom_EntrySwitch: case AirCustom_Shuffle:
        return false;
    }
    Air_unreachable("no such custom opcode");
}

bool AirInst_hasNonArgEffects(const AirInst *i)
{
    if (i->effects)
        return true;
    if (i->opcode == Air_Patch) {
        AirSpecial *special = specialOf(i);
        return !special->type->hasNonArgEffects || special->type->hasNonArgEffects(special, (AirInst *)i);
    }
    return AirInst_isTerminal(i) || AirInst_hasNonArgNonControlEffects(i);
}

static void summarizeRoles(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)arg, (void)bank, (void)width;
    AirPaddingSummary *summary = data;
    summary->hasEarlyDef |= AirArg_isEarlyDef(role);
    summary->hasLateUseOrDef |= AirArg_isLateUse(role) || AirArg_isLateDef(role);
}

AirPaddingSummary AirInst_paddingSummary(AirInst *i)
{
    AirPaddingSummary summary = { false, false };
    if (i->opcode == Air_Patch) {
        RegisterSet early = AirInst_extraEarlyClobberedRegs(i), late = AirInst_extraClobberedRegs(i);
        summary.hasEarlyDef = early.bits | early.upper;
        summary.hasLateUseOrDef = late.bits | late.upper;
        if (summary.hasEarlyDef && summary.hasLateUseOrDef)
            return summary;
    }
    AirInst_forEachArg(i, summarizeRoles, &summary);
    return summary;
}

static void findDef(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)arg, (void)bank, (void)width;
    *(bool *)data |= AirArg_isAnyDef(role);
}

bool AirInst_hasArgEffects(const AirInst *i)
{
    bool result = false;
    AirInst_forEachArg((AirInst *)i, findDef, &result);
    return result;
}

bool AirInst_hasNonControlEffects(const AirInst *i) { return AirInst_hasNonArgNonControlEffects(i) || AirInst_hasArgEffects(i); }

uint32_t AirInst_shouldTryAliasingDef(AirInst *i)
{
#if defined(__x86_64__) || defined(_M_X64)
    if (i->opcode == Air_Patch) {
        AirSpecial *special = specialOf(i);
        return special->type->shouldTryAliasingDef ? special->type->shouldTryAliasingDef(special, i) : UINT32_MAX;
    }
    const AirOverload *overload = AirOpcode_custom(i->opcode) ? NULL : AirOpcode_overload(i->opcode, i->numArgs);
    if (!overload || overload->aliasedUse == AirOverload_noAlias || (overload->aliasNotWithAVX && (CPUFeatures_supported() & CPU_AVX)))
        return UINT32_MAX;
    return overload->aliasedUse;
#else
    (void)i;
    return UINT32_MAX;
#endif
}
