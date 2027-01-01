/// JavaScriptCore: b3/B3CheckSpecial.h, B3CheckSpecial.cpp (BSD, two clauses). Written anew in C. The operands of the Patch: the special, those of the hidden branch, the children of the stackmap
/// behind the ones that the check itself works on.
#include "B3StackmapSpecial.h"
#include "air/AirInternal.h"
#include "AssemblyHelpers.h"
#if defined(__x86_64__) || defined(_M_X64)
#include "X86Assembler.h"
enum { B3CheckSpecial_saveSize = 8 };
/// assembler.h has these for arm64 only.
static void B3CheckSpecial_pushToSave_r(MacroAssembler *jit, GPRReg reg) { push_r(jit, reg); }
static void B3CheckSpecial_popToRestore_r(MacroAssembler *jit, GPRReg reg) { pop_r(jit, reg); }
static void B3CheckSpecial_setCarry_r(MacroAssembler *jit, GPRReg dest)
{
    X86Assembler_setCC_r(jit, ConditionC, dest);
    X86Assembler_movzbl_rr(jit, dest, dest);
}
#else
enum { B3CheckSpecial_saveSize = 16 };
#define B3CheckSpecial_pushToSave_r pushToSave_r
#define B3CheckSpecial_popToRestore_r popToRestore_r
#define B3CheckSpecial_setCarry_r setCarry_r
#endif

typedef struct B3CheckSpecial { AirSpecial base; uint32_t numCheckArgs; uint16_t opcode; bool effects; uint8_t role; } B3CheckSpecial;

static uint32_t B3CheckSpecial_numB3Args(const AirInst *i)
{
    switch ((B3Opcode)B3StackmapSpecial_valueOf(i)->base.kind.opcode) {
    B3_CASES_CHECK_MATH:
        return 2;
    case B3_Check:
        return 1;
    default:
        B3_unreachable("no check");
    }
}

static B3StackmapArgs B3CheckSpecial_ignoredArgs(const B3CheckSpecial *s, const AirInst *i) { return (B3StackmapArgs){ B3CheckSpecial_numB3Args(i), s->numCheckArgs + 1 }; }

/// The branch that will be written. More than three operands are those of the Patch themselves, not a copy: this is asked very often.
static AirInst B3CheckSpecial_hiddenBranch(const B3CheckSpecial *s, const AirInst *i)
{
    AirArg *args = AirInst_args((AirInst *)i) + 1;
    B3_check(i->numArgs > s->numCheckArgs, "a check with fewer operands than its branch");
    AirInst branch = { .opcode = s->opcode, .effects = s->effects, .numArgs = (uint16_t)s->numCheckArgs, .origin = i->origin };
    if (s->numCheckArgs > AirInst_inlineArgs)
        branch.args = args;
    else
        memcpy(branch.inlined, args, s->numCheckArgs * sizeof *args);
    return branch;
}

typedef struct B3CheckSpecial_HiddenArgs { AirArgCallback *f; void *data; const AirArg *hidden; AirArg *args; int defArgWidth; } B3CheckSpecial_HiddenArgs;
static void B3CheckSpecial_visitHiddenArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    B3CheckSpecial_HiddenArgs *h = data;
    if (AirArg_isTmp(arg) && AirArg_isAnyDef(role) && role != AirArg_Scratch) {
        B3_check(h->defArgWidth == B3StackmapSpecial_none, "a branch with two results");
        h->defArgWidth = (int)width;
    }
    h->f(h->data, &h->args[1 + (arg - h->hidden)], role, bank, width);
}

static void B3CheckSpecial_forEachArg(AirSpecial *base, AirInst *i, AirArgCallback *f, void *data)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    AirInst hidden = B3CheckSpecial_hiddenBranch(s, i);
    B3CheckSpecial_HiddenArgs each = { f, data, AirInst_args(&hidden), AirInst_args(i), B3StackmapSpecial_none };
    AirInst_forEachArg(&hidden, B3CheckSpecial_visitHiddenArg, &each);
    int firstRecoverableIndex = s->opcode == Air_BranchAdd32 || s->opcode == Air_BranchAdd64 ? 2 : B3StackmapSpecial_none;
    B3StackmapSpecialRoleMode mode = (B3StackmapSpecialRoleMode)s->role;
    if (mode == RoleMode_ForceLateUseUnlessRecoverable && firstRecoverableIndex == B3StackmapSpecial_none)
        mode = RoleMode_ForceLateUse;
    B3StackmapSpecial_forEachArgImpl(B3CheckSpecial_ignoredArgs(s, i), i, mode, firstRecoverableIndex, f, data, each.defArgWidth);
}

static bool B3CheckSpecial_hasUnrecoverableResult(AirOpcode opcode)
{
    return airOpcodeRules[opcode] == AirRule_BranchAtomicStrongCAS || opcode == Air_BranchMul32 || opcode == Air_BranchMul64;
}

static bool B3CheckSpecial_isValid(AirSpecial *base, AirInst *i)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    if (i->numArgs <= s->numCheckArgs || !i->origin || !B3Opcode_isCheck((B3Opcode)i->origin->kind.opcode))
        return false;
    B3StackmapArgs ignored = B3CheckSpecial_ignoredArgs(s, i);
    uint32_t children = B3Value_numChildren(i->origin);
    if (children < ignored.numIgnoredB3Args || i->numArgs - ignored.numIgnoredAirArgs != children - ignored.numIgnoredB3Args)
        return false;
    AirInst hidden = B3CheckSpecial_hiddenBranch(s, i);
    if (!AirInst_isValidForm(&hidden))
        return false;
    const AirArg *args = AirInst_args(&hidden);
    bool separateAddResult = (s->opcode == Air_BranchAdd32 || s->opcode == Air_BranchAdd64) && hidden.numArgs == 4
        && !AirArg_equals(&args[3], &args[1]) && !AirArg_equals(&args[3], &args[2]);
    bool earlySubResult = (s->opcode == Air_BranchSub32 || s->opcode == Air_BranchSub64) && hidden.numArgs == 4;
    if (earlySubResult && (AirArg_equals(&args[3], &args[1]) || AirArg_equals(&args[3], &args[2])))
        return false;
    bool unrecoverable = separateAddResult || earlySubResult || B3CheckSpecial_hasUnrecoverableResult((AirOpcode)s->opcode);
    bool narrowResult = s->opcode == Air_BranchAdd32 || s->opcode == Air_BranchSub32 || s->opcode == Air_BranchNeg32;
    if (unrecoverable || (narrowResult && AirArg_isReg(&args[hidden.numArgs - 1]))) {
        uint32_t resultIndex = airOpcodeRules[s->opcode] == AirRule_BranchAtomicStrongCAS ? 1 : hidden.numArgs - 1;
        const AirArg *scratch = s->opcode == Air_BranchMul64 && hidden.numArgs == 5 ? &args[3] : NULL;
        if (scratch && (AirArg_equals(scratch, &args[1]) || AirArg_equals(scratch, &args[2]) || AirArg_equals(scratch, &args[resultIndex])))
            return false;
        for (uint32_t n = ignored.numIgnoredAirArgs; n < i->numArgs; ++n) {
            const AirArg *input = &AirInst_args(i)[n];
            if (scratch && AirArg_equals(scratch, input))
                return false;
            if (!AirArg_equals(&args[resultIndex], input))
                continue;
            uint32_t child = n - ignored.numIgnoredAirArgs + ignored.numIgnoredB3Args;
            if (unrecoverable || B3Type_width(B3Value_children(i->origin)[child]->type) > Width32)
                return false;
        }
    }
    return B3StackmapSpecial_isValidImpl(base, ignored, i);
}

static bool B3CheckSpecial_admitsStack(AirSpecial *base, AirInst *i, uint32_t argIndex)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    if (!argIndex)
        return false;
    if (argIndex <= s->numCheckArgs) {
        AirInst hidden = B3CheckSpecial_hiddenBranch(s, i);
        return AirInst_admitsStack(&hidden, argIndex - 1);
    }
    return B3StackmapSpecial_admitsStackImpl(B3CheckSpecial_ignoredArgs(s, i), i, argIndex);
}

static bool B3CheckSpecial_admitsExtendedOffsetAddr(AirSpecial *base, AirInst *i, uint32_t argIndex)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    if (argIndex <= s->numCheckArgs)
        return false;
    B3StackmapArgs ignored = B3CheckSpecial_ignoredArgs(s, i);
    uint32_t child = argIndex - ignored.numIgnoredAirArgs + ignored.numIgnoredB3Args;
    if (child >= B3Value_numChildren(i->origin))
        return false;
    B3ValueRep rep = B3StackmapValue_rep(B3StackmapSpecial_valueOf(i), child);
    return B3ValueRep_isAny(rep) || rep.kind == B3ValueRep_StackArgument;
}

static uint32_t B3CheckSpecial_shouldTryAliasingDef(AirSpecial *base, AirInst *i)
{
    AirInst hidden = B3CheckSpecial_hiddenBranch((const B3CheckSpecial *)base, i);
    uint32_t branchDef = AirInst_shouldTryAliasingDef(&hidden);
    return branchDef == UINT32_MAX ? UINT32_MAX : branchDef + 1;
}

typedef struct B3CheckSpecial_LatePath { const B3CheckSpecial *special; B3StackmapValue *value; B3ValueRep *reps; uint32_t numReps; Jump fail; AirTmp savedDestination; AirArg args[]; } B3CheckSpecial_LatePath;

static void B3CheckSpecial_generateTwo(MacroAssembler *jit, AirGenerationContext *context, AirOpcode opcode, const AirArg *src, const AirArg *dst)
{
    AirInst undo = AirInst_of(context->code, opcode, NULL, *src, *dst);
    AirInst_generate(&undo, jit, context);
}

/// x + x has lost its top bit, which is in the carry.
static void B3CheckSpecial_undoAddToSelf(MacroAssembler *jit, const AirArg *arg, bool is64)
{
    B3_check(AirArg_isReg(arg) && AirArg_isGPTmp(arg), "an addition to itself outside of a register");
    GPRReg value = AirTmp_reg(arg->base), scratch = selectScratchGPR((RegisterSet){ RegisterSet_bit(value), 0 });
    B3CheckSpecial_pushToSave_r(jit, scratch);
    B3CheckSpecial_setCarry_r(jit, scratch);
    if (is64) {
        lshift64_ir(jit, TrustedImm(63), scratch);
        urshift64_ir(jit, TrustedImm(1), value);
        or64_rr(jit, scratch, value);
    } else {
        lshift32_ir(jit, TrustedImm(31), scratch);
        urshift32_ir(jit, TrustedImm(1), value);
        or32_rr(jit, scratch, value);
    }
    B3CheckSpecial_popToRestore_r(jit, scratch);
}

static void B3CheckSpecial_undoAdd(MacroAssembler *jit, AirGenerationContext *context, const AirArg *args, uint32_t count, bool is64)
{
    AirOpcode sub = is64 ? Air_Sub64 : Air_Sub32;
    if ((count == 4 && AirArg_equals(&args[1], &args[2]) && AirArg_equals(&args[2], &args[3])) || (count == 3 && AirArg_equals(&args[1], &args[2])))
        B3CheckSpecial_undoAddToSelf(jit, &args[1], is64);
    else if (count == 4) {
        if (AirArg_equals(&args[1], &args[3]))
            B3CheckSpecial_generateTwo(jit, context, sub, &args[2], &args[3]);
        else if (AirArg_equals(&args[2], &args[3]))
            B3CheckSpecial_generateTwo(jit, context, sub, &args[1], &args[3]);
    } else if (count == 3)
        B3CheckSpecial_generateTwo(jit, context, sub, &args[1], &args[2]);
}

static void B3CheckSpecial_undoOperation(MacroAssembler *jit, AirGenerationContext *context, const B3CheckSpecial_LatePath *path)
{
    const AirArg *args = path->args;
    uint32_t count = path->special->numCheckArgs, opcode = path->special->opcode;
    if (opcode == Air_BranchAdd32 || opcode == Air_BranchAdd64)
        B3CheckSpecial_undoAdd(jit, context, args, count, opcode == Air_BranchAdd64);
    else if ((opcode == Air_BranchSub32 || opcode == Air_BranchSub64) && count == 3)
        B3CheckSpecial_generateTwo(jit, context, opcode == Air_BranchSub64 ? Air_Add64 : Air_Add32, &args[1], &args[2]);
    else if (opcode == Air_BranchNeg32 || opcode == Air_BranchNeg64) {
        AirInst undo = AirInst_of(context->code, opcode == Air_BranchNeg64 ? Air_Neg64 : Air_Neg32, NULL, args[1]);
        AirInst_generate(&undo, jit, context);
    }
}

static AirTmp B3CheckSpecial_destinationToSave(AirInst *branch)
{
    if (branch->opcode != Air_BranchAdd32 && branch->opcode != Air_BranchAdd64 && branch->opcode != Air_BranchSub32 && branch->opcode != Air_BranchSub64)
        return 0;
    const AirArg *args = AirInst_args(branch);
    const AirArg *dst = &args[branch->numArgs - 1];
    if (!AirArg_isReg(dst))
        return 0;
    if ((branch->opcode == Air_BranchSub32 || branch->opcode == Air_BranchSub64) && branch->numArgs == 3
        && args[0].condition != Overflow && AirArg_equals(&args[1], dst))
        return dst->base;
    bool inPlace = branch->numArgs == 3 || AirArg_equals(&args[1], dst) || AirArg_equals(&args[2], dst);
    for (uint32_t n = 1; n + 1 < branch->numArgs; ++n) {
        if (args[n].kind == AirArg_Addr && args[n].base != AirTmp_fromReg(stackPointerRegister)
            && (inPlace || args[n].base == dst->base))
            return dst->base;
    }
    return 0;
}

static void B3CheckSpecial_runLatePath(MacroAssembler *jit, AirGenerationContext *context, void *data)
{
    const B3CheckSpecial_LatePath *path = data;
    Jump_link(jit, path->fail);
    if (path->savedDestination)
        B3CheckSpecial_popToRestore_r(jit, AirTmp_reg(path->savedDestination));
    else
        B3CheckSpecial_undoOperation(jit, context, path);
    B3StackmapGenerationParams params = { path->value, path->reps, path->numReps, NULL, NULL, context, context->code->proc };
    B3_check(path->value->generator, "a check without a generator");
    path->value->generator(jit, &params, path->value->generatorData);
}

/// Writes the branch. The way out follows behind all blocks. For Air a check is no terminal, so no Jump comes back.
static Jump B3CheckSpecial_generate(AirSpecial *base, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    Arena *arena = base->code->arena;
    AirInst hidden = B3CheckSpecial_hiddenBranch(s, i);
    B3CheckSpecial_LatePath *path = Arena_allocate(arena, sizeof *path + s->numCheckArgs * sizeof *path->args);
    path->savedDestination = B3CheckSpecial_destinationToSave(&hidden);
    if (path->savedDestination)
        B3CheckSpecial_pushToSave_r(jit, AirTmp_reg(path->savedDestination));
    path->fail = AirInst_generate(&hidden, jit, context);
    if (path->savedDestination)
        add64_ir(jit, TrustedImm(B3CheckSpecial_saveSize), stackPointerRegister);
    B3_check(Jump_isSet(path->fail), "a check whose branch gives no jump");
    B3StackmapArgs ignored = B3CheckSpecial_ignoredArgs(s, i);
    path->special = s;
    path->value = B3StackmapSpecial_valueOf(i);
    path->numReps = B3Value_numChildren(i->origin) - ignored.numIgnoredB3Args;
    path->reps = Arena_allocate(arena, (path->numReps + 1) * sizeof *path->reps);
    B3StackmapSpecial_repsImpl(context, ignored, i, path->reps);
    memcpy(path->args, AirInst_args(i) + 1, s->numCheckArgs * sizeof *path->args);
    Vector_append(arena, &context->latePaths, (AirLatePath){ i->origin->origin, B3CheckSpecial_runLatePath, path });
    return (Jump){ 0 };
}

#ifdef LOKMA_JIT_TESTS
static void B3CheckSpecial_dump(const AirSpecial *base, void (*print)(void *, const char *), void *data)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    B3Printer out = { print, data };
    B3Printer_format(&out, "%s%s(%u,%s)", AirOpcode_name((AirOpcode)s->opcode), s->effects ? "<Effects>" : "", s->numCheckArgs, B3StackmapSpecialRoleMode_name((B3StackmapSpecialRoleMode)s->role));
}

static void B3CheckSpecial_deepDump(const AirSpecial *base, void (*print)(void *, const char *), void *data)
{
    const B3CheckSpecial *s = (const B3CheckSpecial *)base;
    B3Printer out = { print, data };
    B3Printer_format(&out, "B3::CheckValue lowered to %s%s with %u args.", AirOpcode_name((AirOpcode)s->opcode), s->effects ? "<Effects>" : "", s->numCheckArgs);
}
#endif

static const AirSpecialType B3CheckSpecial_checkSpecialType = {
    .name = "Check", .forEachArg = B3CheckSpecial_forEachArg, .isValid = B3CheckSpecial_isValid, .admitsStack = B3CheckSpecial_admitsStack, .admitsExtendedOffsetAddr = B3CheckSpecial_admitsExtendedOffsetAddr,
    .shouldTryAliasingDef = B3CheckSpecial_shouldTryAliasingDef, .reportUsedRegisters = B3StackmapSpecial_reportUsedRegisters, .generate = B3CheckSpecial_generate,
    .extraEarlyClobberedRegs = B3StackmapSpecial_extraEarlyClobberedRegs, .extraClobberedRegs = B3StackmapSpecial_extraClobberedRegs,
#ifdef LOKMA_JIT_TESTS
    .dump = B3CheckSpecial_dump, .deepDump = B3CheckSpecial_deepDump,
#endif
};

AirSpecial *AirCode_checkSpecial(AirCode *c, AirOpcode branchOpcode, bool branchEffects, uint32_t numArgs, B3StackmapSpecialRoleMode role)
{
    B3_check((unsigned)branchOpcode < AirOpcode_count && (airOpcodeAttributes[branchOpcode] & AirAttribute_branch), "a check has to hide a branch");
    if (B3CheckSpecial_hasUnrecoverableResult(branchOpcode))
        role = RoleMode_ForceLateUse;
    else if ((branchOpcode == Air_BranchAdd32 || branchOpcode == Air_BranchAdd64) && numArgs == 4 && role == RoleMode_SameAsRep)
        role = RoleMode_ForceLateUseUnlessRecoverable;
    uint64_t key = (uint64_t)branchOpcode | (uint64_t)branchEffects << 16 | (uint64_t)role << 24 | (uint64_t)numArgs << 32;
    uint64_t *known = HashMap_find(&c->checkSpecials, key);
    if (known)
        return (AirSpecial *)(uintptr_t)*known;
    B3CheckSpecial *s = Arena_allocate(c->arena, sizeof *s);
    *s = (B3CheckSpecial){ .base = { .type = &B3CheckSpecial_checkSpecialType }, .numCheckArgs = numArgs, .opcode = (uint16_t)branchOpcode, .effects = branchEffects, .role = (uint8_t)role };
    AirCode_addSpecial(c, &s->base);
    HashMap_add(c->arena, &c->checkSpecials, key, (uint64_t)(uintptr_t)s, NULL);
    return &s->base;
}

AirSpecial *AirCode_checkSpecialForBranch(AirCode *c, const AirInst *branch) { return AirCode_checkSpecial(c, (AirOpcode)branch->opcode, branch->effects, branch->numArgs, RoleMode_SameAsRep); }
