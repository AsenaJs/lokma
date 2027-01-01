/// JavaScriptCore: b3/B3PatchpointSpecial.cpp (BSD, two clauses). Written anew in C. The operands of the Patch: the special, the results, the children, scratch registers of the general bank, those
/// for fractions.
#include "B3StackmapSpecial.h"

static const B3PatchpointValue *B3PatchpointSpecial_patchpointOf(const AirInst *i)
{
    B3_check(i->origin && i->origin->kind.opcode == B3_Patchpoint, "a Patch whose origin is no patchpoint");
    return (const B3PatchpointValue *)i->origin;
}

static uint32_t B3PatchpointSpecial_resultCount(const B3Procedure *p, B3Type type) { return type == B3_Void ? 0 : B3Type_isTuple(type) ? p->tuples.data[type & ~(uint32_t)B3_Tuple].count : 1; }
static B3Type B3PatchpointSpecial_resultType(const B3Procedure *p, B3Type type, uint32_t n) { return B3Type_isTuple(type) ? p->tuples.data[type & ~(uint32_t)B3_Tuple].types[n] : type; }

static void B3PatchpointSpecial_forEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data)
{
    const B3Procedure *proc = s->code->proc;
    const B3PatchpointValue *patchpoint = B3PatchpointSpecial_patchpointOf(i);
    B3Type type = i->origin->type;
    AirArg *args = AirInst_args(i);
    uint32_t at = 1, results = B3PatchpointSpecial_resultCount(proc, type);
    for (uint32_t n = 0; n < results; n++) {
        AirArgRole role = patchpoint->resultConstraints.data[n].kind == B3ValueRep_SomeEarlyRegister ? AirArg_EarlyDef : AirArg_Def;
        B3Type part = B3PatchpointSpecial_resultType(proc, type, n);
        f(data, &args[at++], role, B3StackmapSpecial_bankForType(part), B3Type_width(part));
    }
    B3StackmapSpecial_forEachArgImpl((B3StackmapArgs){ 0, at }, i, RoleMode_SameAsRep, B3StackmapSpecial_none, f, data, B3StackmapSpecial_none);
    at += B3Value_numChildren(i->origin);
    for (uint32_t n = patchpoint->numGPScratchRegisters; n--;)
        f(data, &args[at++], AirArg_Scratch, GP, Width64);
    for (uint32_t n = patchpoint->numFPScratchRegisters; n--;)
        f(data, &args[at++], AirArg_Scratch, FP, proc->usesSIMD ? Width128 : Width64);
}

static bool B3PatchpointSpecial_isValid(AirSpecial *s, AirInst *i)
{
    const B3Procedure *proc = s->code->proc;
    const B3PatchpointValue *patchpoint = B3PatchpointSpecial_patchpointOf(i);
    const AirArg *args = AirInst_args(i);
    uint32_t at = 1, results = B3PatchpointSpecial_resultCount(proc, i->origin->type);
    for (uint32_t n = 0; n < results; n++, at++) {
        if (at >= i->numArgs || (args[at].kind != AirArg_Tmp && !AirArg_isStackMemory(&args[at]))
            || !B3StackmapSpecial_isArgValidForType(&args[at], B3PatchpointSpecial_resultType(proc, i->origin->type, n))
            || !B3StackmapSpecial_isArgValidForRep(s->code, &args[at], patchpoint->resultConstraints.data[n]))
            return false;
    }
    if (!B3StackmapSpecial_isValidImpl(s, (B3StackmapArgs){ 0, at }, i))
        return false;
    at += B3Value_numChildren(i->origin);
    if (at + patchpoint->numGPScratchRegisters + patchpoint->numFPScratchRegisters != i->numArgs)
        return false;
    for (uint32_t n = patchpoint->numGPScratchRegisters; n--;) {
        if (!AirArg_isGPTmp(&args[at++]))
            return false;
    }
    for (uint32_t n = patchpoint->numFPScratchRegisters; n--;) {
        if (!AirArg_isFPTmp(&args[at++]))
            return false;
    }
    return true;
}

static bool B3PatchpointSpecial_admitsStack(AirSpecial *s, AirInst *i, uint32_t argIndex)
{
    B3_check(argIndex, "the special itself is no operand");
    uint32_t results = B3PatchpointSpecial_resultCount(s->code->proc, i->origin->type);
    if (argIndex > results)
        return B3StackmapSpecial_admitsStackImpl((B3StackmapArgs){ 0, results + 1 }, i, argIndex);
    switch ((B3ValueRepKind)B3PatchpointSpecial_patchpointOf(i)->resultConstraints.data[argIndex - 1].kind) {
    case B3ValueRep_WarmAny: case B3ValueRep_ColdAny: case B3ValueRep_LateColdAny: case B3ValueRep_StackArgument:
        return true;
    case B3ValueRep_SomeRegister: case B3ValueRep_SomeRegisterWithClobber: case B3ValueRep_SomeEarlyRegister: case B3ValueRep_SomeLateRegister: case B3ValueRep_Register:
    case B3ValueRep_LateRegister:
        return false;
    case B3ValueRep_Stack: case B3ValueRep_Constant:
        break;
    }
    B3_unreachable("Stack and Constant are no wishes for a result");
}

static bool B3PatchpointSpecial_admitsExtendedOffsetAddr(AirSpecial *s, AirInst *i, uint32_t argIndex)
{
    if (B3PatchpointSpecial_admitsStack(s, i, argIndex))
        return true;
    uint32_t firstChild = 1 + B3PatchpointSpecial_resultCount(s->code->proc, i->origin->type);
    if (argIndex < firstChild || argIndex - firstChild >= B3Value_numChildren(i->origin))
        return false;
    return B3StackmapValue_rep(B3StackmapSpecial_valueOf(i), argIndex - firstChild).kind == B3ValueRep_StackArgument;
}

static Jump B3PatchpointSpecial_generate(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    AirCode *code = s->code;
    const B3PatchpointValue *patchpoint = B3PatchpointSpecial_patchpointOf(i);
    const AirArg *args = AirInst_args(i);
    uint32_t results = B3PatchpointSpecial_resultCount(code->proc, i->origin->type), children = B3Value_numChildren(i->origin), numGP = patchpoint->numGPScratchRegisters, numFP = patchpoint->numFPScratchRegisters;
    B3ValueRep *reps = Arena_allocate(code->arena, (results + children + 1) * sizeof *reps);
    for (uint32_t n = 0; n < results; n++)
        reps[n] = B3StackmapSpecial_repForArg(context->code, &args[1 + n]);
    B3StackmapSpecial_repsImpl(context, (B3StackmapArgs){ 0, 1 + results }, i, reps + results);
    Reg *scratch = Arena_allocate(code->arena, (numGP + numFP + 1) * sizeof *scratch);
    for (uint32_t n = 0; n < numGP + numFP; n++) {
        const AirArg *arg = &args[1 + results + children + n];
        B3_check(AirArg_isReg(arg), "a scratch register without a register");
        scratch[n] = AirTmp_reg(arg->base);
    }
    B3StackmapValue *value = B3StackmapSpecial_valueOf(i);
    B3_check(value->generator, "a patchpoint without a generator");
    B3StackmapGenerationParams params = { value, reps, results + children, scratch, scratch + numGP, context, code->proc };
    value->generator(jit, &params, value->generatorData);
    return (Jump){ 0 };
}

static bool B3PatchpointSpecial_isTerminal(AirSpecial *s, AirInst *i) { (void)s; return B3PatchpointSpecial_patchpointOf(i)->effects.terminal; }
static void B3PatchpointSpecial_dump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "Patchpoint"); }
static void B3PatchpointSpecial_deepDump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "Lowered B3::PatchpointValue."); }

static const AirSpecialType B3PatchpointSpecial_type = {
    .name = "Patchpoint", .forEachArg = B3PatchpointSpecial_forEachArg, .isValid = B3PatchpointSpecial_isValid, .admitsStack = B3PatchpointSpecial_admitsStack, .admitsExtendedOffsetAddr = B3PatchpointSpecial_admitsExtendedOffsetAddr,
    .reportUsedRegisters = B3StackmapSpecial_reportUsedRegisters, .generate = B3PatchpointSpecial_generate, .extraEarlyClobberedRegs = B3StackmapSpecial_extraEarlyClobberedRegs,
    .extraClobberedRegs = B3StackmapSpecial_extraClobberedRegs, .isTerminal = B3PatchpointSpecial_isTerminal, .dump = B3PatchpointSpecial_dump, .deepDump = B3PatchpointSpecial_deepDump,
};

AirSpecial *AirCode_patchpointSpecial(AirCode *c)
{
    if (!c->thePatchpointSpecial) {
        AirSpecial *s = Arena_allocate(c->arena, sizeof *s);
        s->type = &B3PatchpointSpecial_type;
        c->thePatchpointSpecial = AirCode_addSpecial(c, s);
    }
    return c->thePatchpointSpecial;
}
