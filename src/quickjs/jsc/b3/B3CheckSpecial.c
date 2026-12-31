/// JavaScriptCore: b3/B3CheckSpecial.h, B3CheckSpecial.cpp (BSD, two clauses). Written anew in C. The operands of the Patch: the special, those of the hidden branch, the children of the stackmap
/// behind the ones that the check itself works on.
#include "B3StackmapSpecial.h"
#include "AssemblyHelpers.h"
#if defined(__x86_64__) || defined(_M_X64)
#include "X86Assembler.h"
/// assembler.h has these for arm64 only.
static void pushToSave_r(MacroAssembler *jit, GPRReg reg) { push_r(jit, reg); }
static void popToRestore_r(MacroAssembler *jit, GPRReg reg) { pop_r(jit, reg); }
static void setCarry_r(MacroAssembler *jit, GPRReg dest)
{
    X86Assembler_setCC_r(jit, ConditionC, dest);
    X86Assembler_movzbl_rr(jit, dest, dest);
}
#endif

typedef struct CheckSpecial { AirSpecial base; uint32_t numCheckArgs; uint16_t opcode; bool effects; uint8_t role; } CheckSpecial;

static uint32_t numB3Args(const AirInst *i)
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

static B3StackmapArgs ignoredArgs(const CheckSpecial *s, const AirInst *i) { return (B3StackmapArgs){ numB3Args(i), s->numCheckArgs + 1 }; }

/// The branch that will be written. More than three operands are those of the Patch themselves, not a copy: this is asked very often.
static AirInst hiddenBranch(const CheckSpecial *s, const AirInst *i)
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

typedef struct HiddenArgs { AirArgCallback *f; void *data; const AirArg *hidden; AirArg *args; int defArgWidth; } HiddenArgs;
static void visitHiddenArg(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    HiddenArgs *h = data;
    if (AirArg_isAnyDef(role) && role != AirArg_Scratch) {
        B3_check(h->defArgWidth == B3StackmapSpecial_none, "a branch with two results");
        h->defArgWidth = (int)width;
    }
    h->f(h->data, &h->args[1 + (arg - h->hidden)], role, bank, width);
}

static void forEachArg(AirSpecial *base, AirInst *i, AirArgCallback *f, void *data)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    AirInst hidden = hiddenBranch(s, i);
    HiddenArgs each = { f, data, AirInst_args(&hidden), AirInst_args(i), B3StackmapSpecial_none };
    AirInst_forEachArg(&hidden, visitHiddenArg, &each);
    int firstRecoverableIndex = s->opcode == Air_BranchAdd32 || s->opcode == Air_BranchAdd64 ? 1 : B3StackmapSpecial_none;
    B3StackmapSpecial_forEachArgImpl(ignoredArgs(s, i), i, (B3StackmapSpecialRoleMode)s->role, firstRecoverableIndex, f, data, each.defArgWidth);
}

static bool isValid(AirSpecial *base, AirInst *i)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    AirInst hidden = hiddenBranch(s, i);
    return AirInst_isValidForm(&hidden) && B3StackmapSpecial_isValidImpl(base, ignoredArgs(s, i), i)
        && i->numArgs - s->numCheckArgs - 1 == B3Value_numChildren(i->origin) - numB3Args(i);
}

static bool admitsStack(AirSpecial *base, AirInst *i, uint32_t argIndex)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    if (argIndex >= 1 && argIndex < 1 + s->numCheckArgs) {
        AirInst hidden = hiddenBranch(s, i);
        return AirInst_admitsStack(&hidden, argIndex - 1);
    }
    return B3StackmapSpecial_admitsStackImpl(ignoredArgs(s, i), i, argIndex);
}

static bool admitsExtendedOffsetAddr(AirSpecial *base, AirInst *i, uint32_t argIndex)
{
    if (argIndex >= 1 && argIndex < 1 + ((const CheckSpecial *)base)->numCheckArgs)
        return false;
    return admitsStack(base, i, argIndex);
}

static uint32_t shouldTryAliasingDef(AirSpecial *base, AirInst *i)
{
    AirInst hidden = hiddenBranch((const CheckSpecial *)base, i);
    uint32_t branchDef = AirInst_shouldTryAliasingDef(&hidden);
    return branchDef == UINT32_MAX ? UINT32_MAX : branchDef + 1;
}

typedef struct CheckLatePath { const CheckSpecial *special; B3StackmapValue *value; B3ValueRep *reps; uint32_t numReps; Jump fail; AirArg args[]; } CheckLatePath;

static void generateTwo(MacroAssembler *jit, AirGenerationContext *context, AirOpcode opcode, const AirArg *src, const AirArg *dst)
{
    AirInst undo = AirInst_of(context->code, opcode, NULL, *src, *dst);
    AirInst_generate(&undo, jit, context);
}

/// x + x has lost its top bit, which is in the carry.
static void undoAddToSelf(MacroAssembler *jit, const AirArg *arg, bool is64)
{
    B3_check(AirArg_isReg(arg) && AirArg_isGPTmp(arg), "an addition to itself outside of a register");
    GPRReg value = AirTmp_reg(arg->base), scratch = selectScratchGPR((RegisterSet){ RegisterSet_bit(value), 0 });
    pushToSave_r(jit, scratch);
    setCarry_r(jit, scratch);
    if (is64) {
        lshift64_ir(jit, TrustedImm(63), scratch);
        urshift64_ir(jit, TrustedImm(1), value);
        or64_rr(jit, scratch, value);
    } else {
        lshift32_ir(jit, TrustedImm(31), scratch);
        urshift32_ir(jit, TrustedImm(1), value);
        or32_rr(jit, scratch, value);
    }
    popToRestore_r(jit, scratch);
}

static void undoAdd(MacroAssembler *jit, AirGenerationContext *context, const AirArg *args, uint32_t count, bool is64)
{
    AirOpcode sub = is64 ? Air_Sub64 : Air_Sub32;
    if ((count == 4 && AirArg_equals(&args[1], &args[2]) && AirArg_equals(&args[2], &args[3])) || (count == 3 && AirArg_equals(&args[1], &args[2])))
        undoAddToSelf(jit, &args[1], is64);
    else if (count == 4) {
        if (AirArg_equals(&args[1], &args[3]))
            generateTwo(jit, context, sub, &args[2], &args[3]);
        else if (AirArg_equals(&args[2], &args[3]))
            generateTwo(jit, context, sub, &args[1], &args[3]);
    } else if (count == 3)
        generateTwo(jit, context, sub, &args[1], &args[2]);
}

static void undoOperation(MacroAssembler *jit, AirGenerationContext *context, const CheckLatePath *path)
{
    const AirArg *args = path->args;
    uint32_t count = path->special->numCheckArgs, opcode = path->special->opcode;
    if (opcode == Air_BranchAdd32 || opcode == Air_BranchAdd64)
        undoAdd(jit, context, args, count, opcode == Air_BranchAdd64);
    else if ((opcode == Air_BranchSub32 || opcode == Air_BranchSub64) && count == 3)
        generateTwo(jit, context, opcode == Air_BranchSub64 ? Air_Add64 : Air_Add32, &args[1], &args[2]);
    else if (opcode == Air_BranchNeg32 || opcode == Air_BranchNeg64) {
        AirInst undo = AirInst_of(context->code, opcode == Air_BranchNeg64 ? Air_Neg64 : Air_Neg32, NULL, args[1]);
        AirInst_generate(&undo, jit, context);
    }
}

static void runLatePath(MacroAssembler *jit, AirGenerationContext *context, void *data)
{
    const CheckLatePath *path = data;
    Jump_link(jit, path->fail);
    undoOperation(jit, context, path);
    B3StackmapGenerationParams params = { path->value, path->reps, path->numReps, NULL, NULL, context, context->code->proc };
    B3_check(path->value->generator, "a check without a generator");
    path->value->generator(jit, &params, path->value->generatorData);
}

/// Writes the branch. The way out follows behind all blocks. For Air a check is no terminal, so no Jump comes back.
static Jump generate(AirSpecial *base, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    Arena *arena = base->code->arena;
    AirInst hidden = hiddenBranch(s, i);
    CheckLatePath *path = Arena_allocate(arena, sizeof *path + s->numCheckArgs * sizeof *path->args);
    path->fail = AirInst_generate(&hidden, jit, context);
    B3_check(Jump_isSet(path->fail), "a check whose branch gives no jump");
    B3StackmapArgs ignored = ignoredArgs(s, i);
    path->special = s;
    path->value = B3StackmapSpecial_valueOf(i);
    path->numReps = B3Value_numChildren(i->origin) - ignored.numIgnoredB3Args;
    path->reps = Arena_allocate(arena, (path->numReps + 1) * sizeof *path->reps);
    B3StackmapSpecial_repsImpl(context, ignored, i, path->reps);
    memcpy(path->args, AirInst_args(i) + 1, s->numCheckArgs * sizeof *path->args);
    Vector_append(arena, &context->latePaths, (AirLatePath){ i->origin->origin, runLatePath, path });
    return (Jump){ 0 };
}

static void dump(const AirSpecial *base, void (*print)(void *, const char *), void *data)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    B3Printer out = { print, data };
    B3Printer_format(&out, "%s%s(%u,%s)", AirOpcode_name((AirOpcode)s->opcode), s->effects ? "<Effects>" : "", s->numCheckArgs, B3StackmapSpecialRoleMode_name((B3StackmapSpecialRoleMode)s->role));
}

static void deepDump(const AirSpecial *base, void (*print)(void *, const char *), void *data)
{
    const CheckSpecial *s = (const CheckSpecial *)base;
    B3Printer out = { print, data };
    B3Printer_format(&out, "B3::CheckValue lowered to %s%s with %u args.", AirOpcode_name((AirOpcode)s->opcode), s->effects ? "<Effects>" : "", s->numCheckArgs);
}

static const AirSpecialType checkSpecialType = {
    .name = "Check", .forEachArg = forEachArg, .isValid = isValid, .admitsStack = admitsStack, .admitsExtendedOffsetAddr = admitsExtendedOffsetAddr,
    .shouldTryAliasingDef = shouldTryAliasingDef, .reportUsedRegisters = B3StackmapSpecial_reportUsedRegisters, .generate = generate,
    .extraEarlyClobberedRegs = B3StackmapSpecial_extraEarlyClobberedRegs, .extraClobberedRegs = B3StackmapSpecial_extraClobberedRegs, .dump = dump, .deepDump = deepDump,
};

AirSpecial *AirCode_checkSpecial(AirCode *c, AirOpcode branchOpcode, bool branchEffects, uint32_t numArgs, B3StackmapSpecialRoleMode role)
{
    B3_check(Air_isDefinitelyTerminal(branchOpcode), "a check has to hide a branch");
    uint64_t key = (uint64_t)branchOpcode | (uint64_t)branchEffects << 16 | (uint64_t)role << 24 | (uint64_t)numArgs << 32;
    uint64_t *known = HashMap_find(&c->checkSpecials, key);
    if (known)
        return (AirSpecial *)(uintptr_t)*known;
    CheckSpecial *s = Arena_allocate(c->arena, sizeof *s);
    *s = (CheckSpecial){ .base = { .type = &checkSpecialType }, .numCheckArgs = numArgs, .opcode = (uint16_t)branchOpcode, .effects = branchEffects, .role = (uint8_t)role };
    AirCode_addSpecial(c, &s->base);
    HashMap_add(c->arena, &c->checkSpecials, key, (uint64_t)(uintptr_t)s, NULL);
    return &s->base;
}

AirSpecial *AirCode_checkSpecialForBranch(AirCode *c, const AirInst *branch) { return AirCode_checkSpecial(c, (AirOpcode)branch->opcode, branch->effects, branch->numArgs, RoleMode_SameAsRep); }
