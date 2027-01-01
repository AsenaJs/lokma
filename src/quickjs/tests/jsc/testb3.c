/// The tests of B3 (part 5.P2): the runner. The notation and the tables: b3/testb3.h, b3/testb3_*.c. After JavaScriptCore's b3/testb3.h (BSD); the operands are those of its lists and ours at the edges.
///
/// Each row runs in the interpreter of B3 first, which proves the row; then, with PHASES=1, in the interpreter behind the phases of B3; then as machine code at the levels 0, 1 and 2.
///   testb3 [part of a name] [-O0|-O1|-O2] ; LIST=1 only names ; NATIVE=0 no machine code ; SHOW=1 the procedure and Air ; KEEP=1 no process of its own for the rows ; FIRST=1 ends at the first failure ; STATUS=1 a line for each row: b3/testb3_table.py
#include "testhelpers_run.h"
#include <signal.h>
#include <sys/wait.h>
#define main testb3lower_main
#include "testb3lower.c"
#undef main
#undef C_L
#include "options.h"
#include "b3/testb3.h"

void operationGCSafeMemoryMove(void *to, const void *from, size_t count);
void operationMemoryMove(void *to, const void *from, size_t count);

uint8_t *wanted;
bool isNotAsked;
static Case *cases;
static uint32_t numCases, sizeOfCases;
void addCase(Case c)
{
    if (numCases == sizeOfCases)
        cases = realloc(cases, (sizeOfCases = sizeOfCases * 2 + 64) * sizeof *cases);
    cases[numCases++] = c;
}
static const Case *current;
static bool showsAll;
static _Noreturn void broken(const char *what, const char *at)
{
    fprintf(stderr, "TEXT: %s: %s at: %.60s\n", current->name, what, at);
    exit(2);
}

/// The functions that a text can call. `run` is the same one for the interpreter and for the emulator.
typedef struct PairResult { uint64_t first, second; } PairResult;
static PairResult cPair(uint64_t a, uint64_t b) { return (PairResult){ a + 3, b ^ a }; }
static int32_t cAdd(int32_t a, int32_t b) { return a + b; }
static int64_t cAdd64(int64_t a, int64_t b) { return a + b; }
static double cAddDouble(double a, double b) { return a + b; }
static float cAddFloat(float a, float b) { return a + b; }
#define TEN(T, n) T n##0, T n##1, T n##2, T n##3, T n##4, T n##5, T n##6, T n##7, T n##8, T n##9
#define SUM(n) (n##0 + 2 * n##1 + 3 * n##2 + 4 * n##3 + 5 * n##4 + 6 * n##5 + 7 * n##6 + 8 * n##7 + 9 * n##8 + 10 * n##9)
static int32_t cMany(TEN(int32_t, a), TEN(int32_t, b)) { return SUM(a) + 100 * SUM(b); }
static int64_t cMany64(TEN(int64_t, a)) { return SUM(a); }
static double cManyDouble(TEN(double, a), TEN(double, b)) { return SUM(a) + 100 * SUM(b); }
static float cManyFloat(TEN(float, a), TEN(float, b)) { return SUM(a) + 100 * SUM(b); }
static double cMixed(int32_t a, double b, int64_t c, float d) { return a + 2 * b + 3 * (double)c + 4 * (double)d; }
static void cNote(int64_t a) { X(20) = X(20) * 31 + (uint64_t)a; }
static double cMod(double a, double b) { return fmod(a, b); }
#define A32(i) (int32_t)a[i]
#define A64(i) (int64_t)a[i]
#define AD(i) asDouble(a[i])
#define AF(i) asFloat(a[i])
#define ALL(A, i) A(i), A(i + 1), A(i + 2), A(i + 3), A(i + 4), A(i + 5), A(i + 6), A(i + 7), A(i + 8), A(i + 9)
static uint64_t runAdd(const uint64_t *a) { return (uint32_t)cAdd(A32(0), A32(1)); }
static uint64_t runAdd64(const uint64_t *a) { return (uint64_t)cAdd64(A64(0), A64(1)); }
static uint64_t runAddDouble(const uint64_t *a) { return ofDouble(cAddDouble(AD(0), AD(1))); }
static uint64_t runAddFloat(const uint64_t *a) { return ofFloat(cAddFloat(AF(0), AF(1))); }
static uint64_t runMany(const uint64_t *a) { return (uint32_t)cMany(ALL(A32, 0), ALL(A32, 10)); }
static uint64_t runMany64(const uint64_t *a) { return (uint64_t)cMany64(ALL(A64, 0)); }
static uint64_t runManyDouble(const uint64_t *a) { return ofDouble(cManyDouble(ALL(AD, 0), ALL(AD, 10))); }
static uint64_t runManyFloat(const uint64_t *a) { return ofFloat(cManyFloat(ALL(AF, 0), ALL(AF, 10))); }
static uint64_t runMixed(const uint64_t *a) { return ofDouble(cMixed(A32(0), AD(1), A64(2), AF(3))); }
static uint64_t runNote(const uint64_t *a) { cNote(A64(0)); return 0; }
static uint64_t runMod(const uint64_t *a) { return ofDouble(cMod(AD(0), AD(1))); }
static uint64_t runMove(const uint64_t *a) { return (uint64_t)(uintptr_t)memmove((void *)(uintptr_t)a[0], (const void *)(uintptr_t)a[1], a[2]); }
typedef struct Function { const char *name; void *function; uint64_t (*run)(const uint64_t *a); char result; const char *arguments; } Function;
static const Function functions[] = {
    { "pair", cPair, NULL, 'P', "LL" }, { "gcMove", operationGCSafeMemoryMove, runMove, 'V', "LLL" }, { "add", cAdd, runAdd, 'I', "II" }, { "add64", cAdd64, runAdd64, 'L', "LL" }, { "addDouble", cAddDouble, runAddDouble, 'D', "DD" },
    { "addFloat", cAddFloat, runAddFloat, 'F', "FF" }, { "many", cMany, runMany, 'I', "IIIIIIIIIIIIIIIIIIII" }, { "many64", cMany64, runMany64, 'L', "LLLLLLLLLL" },
    { "manyDouble", cManyDouble, runManyDouble, 'D', "DDDDDDDDDDDDDDDDDDDD" }, { "manyFloat", cManyFloat, runManyFloat, 'F', "FFFFFFFFFFFFFFFFFFFF" },
    { "mixed", cMixed, runMixed, 'D', "IDLF" }, { "note", cNote, runNote, 'V', "L" }, { "mod", cMod, runMod, 'D', "DD" }, { "fmod", fmod, runMod, 'D', "DD" }, { "move", operationMemoryMove, runMove, 'V', "LLL" } };
static const Function *functionAt(uint64_t address)
{
    for (int i = 0; i < NUMBER_OF(functions); i++) {
        if ((uintptr_t)functions[i].function == address)
            return &functions[i];
    }
    return NULL;
}

/// Reading the text.
typedef struct Name { char name[24]; char kind; void *what; } Name;
typedef struct Text { const char *at; B3Procedure *p; B3BasicBlock *block; const Operand *values; Name names[128]; uint32_t numNames; B3Value *arguments[8], *base; } Text;
static void blank(Text *t) { t->at += strspn(t->at, " \n"); }
static bool skip(Text *t, const char *what)
{
    blank(t);
    size_t n = strlen(what);
    if (strncmp(t->at, what, n))
        return false;
    t->at += n;
    return true;
}
static void word(Text *t, char *to)
{
    blank(t);
    size_t n = strcspn(t->at, " ()\n=:");
    if (!n || n > 23)
        broken("a word", t->at);
    memcpy(to, t->at, n);
    to[n] = 0;
    t->at += n;
}
static Name *named(Text *t, char kind, const char *name)
{
    for (uint32_t i = 0; i < t->numNames; i++) {
        if (t->names[i].kind == kind && !strcmp(t->names[i].name, name))
            return &t->names[i];
    }
    if (t->numNames == NUMBER_OF(t->names))
        broken("too many names", name);
    Name *n = &t->names[t->numNames++];
    *n = (Name){ .kind = kind };
    strcpy(n->name, name);
    return n;
}
static B3FrequentedBlock blockNamed(Text *t)
{
    char name[24];
    bool isRare = skip(t, "~");
    word(t, name);
    Name *n = named(t, ':', name);
    if (!n->what)
        n->what = B3Procedure_addBlock(t->p, isRare ? 0.001 : 1);
    return (B3FrequentedBlock){ n->what, isRare ? FrequencyClass_Rare : FrequencyClass_Normal };
}
static B3Type typeNamed(char c, const char *at)
{
    switch (c) {
    case 'L': case 'U': return B3_Int64;
    case 'I': case 'J': case 'S': case 'N': return B3_Int32;
    case 'D': return B3_Double;
    case 'F': case 'G': return B3_Float;
    case 'V': return B3_Void;
    }
    broken("a type", at);
}
static B3Value *here(Text *t, B3Value *v) { return B3BasicBlock_append(t->p, t->block, v), v; }
static B3Value *valueOf(Text *t, B3Kind kind, B3Type type, uint32_t count, B3Value *const *children) { return here(t, B3Procedure_add(t->p, kind, type, NULL, count, children)); }
static B3Value *constantOf(Text *t, B3Type type, Operand v)
{
    return here(t, type == B3_Int32 ? B3Procedure_addInt32Constant(t->p, NULL, v.I) : type == B3_Int64 ? B3Procedure_addInt64Constant(t->p, NULL, v.L)
        : type == B3_Double ? B3Procedure_addDoubleConstant(t->p, NULL, v.D) : B3Procedure_addFloatConstant(t->p, NULL, v.F));
}
static B3Value *expression(Text *t);
static bool isNext(Text *t, char c) { return blank(t), *t->at == c; }
static int64_t integer(Text *t)
{
    char *end;
    blank(t);
    int64_t x = *t->at == '-' ? strtoll(t->at, &end, 0) : (int64_t)strtoull(t->at, &end, 0);
    if (end == t->at)
        broken("a number", t->at);
    t->at = end;
    return x;
}
static B3Value *memoryOptions(Text *t, B3Value *v)
{
    B3MemoryValue *m = (B3MemoryValue *)v;
    while (!isNext(t, ')')) {
        if (skip(t, "+-")) m->offset = -(int32_t)integer(t);
        else if (skip(t, "+")) m->offset = (int32_t)integer(t);
        else if (skip(t, "acq")) m->fenceRange = B3_HEAP_TOP;
        else if (skip(t, "fixed")) m->isImmutable = true;
        else if (skip(t, "free")) m->controlDependent = false;
        else if (skip(t, "w1")) m->accessWidth = Width8;
        else if (skip(t, "w2")) m->accessWidth = Width16;
        else if (skip(t, "r")) {
            uint64_t from = (uint64_t)integer(t);
            if (!skip(t, "-"))
                broken("a range", t->at);
            m->range = (B3HeapRange){ from, (uint64_t)integer(t) };
        } else
            broken("an option of memory", t->at);
    }
    return v;
}
static uint32_t stackArguments;
static B3ValueRep wishOf(Text *t)
{
    char c = *t->at++;
    switch (c) {
    case 'w': return B3ValueRep_make(B3ValueRep_WarmAny);
    case 'c': return B3ValueRep_make(B3ValueRep_ColdAny);
    case 'l': return B3ValueRep_make(B3ValueRep_LateColdAny);
    case 'r': return B3ValueRep_make(B3ValueRep_SomeRegister);
    case 'R': return B3ValueRep_make(B3ValueRep_SomeLateRegister);
    case 'k': return B3ValueRep_make(B3ValueRep_SomeRegisterWithClobber);
    case 'e': return B3ValueRep_make(B3ValueRep_SomeEarlyRegister);
    case 'A': return B3ValueRep_lateReg(argumentOrder[*t->at++ - '0']);
    case 'x': return B3ValueRep_reg((Reg)(firstFPRIndex + *t->at++ - '0'));
    case 's': {
        int32_t offset = (int32_t)integer(t);
        if ((uint32_t)offset + 8 > stackArguments)
            stackArguments = (uint32_t)offset + 8;
        return B3ValueRep_stackArgument(offset);
    }
    }
    if (c < '0' || c > '5')
        broken("a wish", t->at - 1);
    return B3ValueRep_reg(argumentOrder[c - '0']);
}
static B3ValueRep restOfOperand(Text *t) { return *t->at == '!' ? (t->at++, wishOf(t)) : B3ValueRep_make(B3ValueRep_ColdAny); }

static GPRReg otherThan(uint64_t *taken)
{
    for (int i = 0; i < NUMBER_OF(givenOut); i++) {
        if (!(*taken >> givenOut[i] & 1))
            return *taken |= BIT(givenOut[i]), givenOut[i];
    }
    CHECK(!"a register is free");
    return InvalidReg;
}
static uint64_t registersOf(const B3StackmapGenerationParams *params, uint32_t from)
{
    uint64_t taken = 0;
    for (uint32_t i = from; i < params->numReps; i++)
        taken |= params->reps[i].kind == B3ValueRep_Register ? BIT(params->reps[i].reg) : 0;
    return taken;
}
static void generateExit(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const B3Value *v = &params->value->base;
    uint32_t numIgnored = v->kind.opcode == B3_Patchpoint ? 0 : v->kind.opcode == B3_Check ? 1 : 2;
    bool scratchBefore = MacroAssembler_beginAllowScratch(jit);
    CHECK(params->numReps == v->list.size - numIgnored);
    uint64_t taken = registersOf(params, 0);
    GPRReg address = otherThan(&taken), other = otherThan(&taken);
    move_ir(jit, TrustedImm((int64_t)B3InterpreterBase), address);
    for (uint32_t pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < params->numReps; i++) {
            B3ValueRep rep = params->reps[i];
            CHECK(rep.kind == B3ValueRep_Register || rep.kind == B3ValueRep_Stack || rep.kind == B3ValueRep_Constant);
            if ((rep.kind == B3ValueRep_Register) != !pass)
                continue;
            Address to = { address, (int32_t)(1024 + 8 * i) };
            bool isSmall = v->list.data[i + numIgnored]->type == B3_Int32 || v->list.data[i + numIgnored]->type == B3_Float;
            if (pass)
                B3ValueRep_emitRestore(rep, jit, rep.reg = other);
            if (rep.reg >= firstFPRIndex)
                isSmall ? storeFloat_fm(jit, rep.reg, to) : storeDouble_fm(jit, rep.reg, to);
            else
                isSmall ? store32_rm(jit, rep.reg, to) : store64_rm(jit, rep.reg, to);
        }
    }
    move_ir(jit, TrustedImm((int64_t)(uintptr_t)data), returnValueGPR);
    AirCode_emitEpilogue(params->proc->code, jit);
    MacroAssembler_endScratchScope(jit, scratchBefore);
}
static bool isSmallType(B3Type t) { return t == B3_Int32 || t == B3_Float; }
/// The sum of (i + 1) * operand i. Whole numbers and the bits of fractions for a whole result, fractions for a fraction.
static void generateSum(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    bool scratchBefore = MacroAssembler_beginAllowScratch(jit);
    const B3StackmapValue *v = params->value;
    B3Type type = v->base.type;
    bool hasResult = type != B3_Void, isEarly = hasResult && ((B3PatchpointValue *)v)->resultConstraints.data[0].kind == B3ValueRep_SomeEarlyRegister, isFraction = B3Type_isFloat(type);
    B3ValueRep result = hasResult ? params->reps[0] : B3ValueRep_make(B3ValueRep_ColdAny);
    if (params->proc->needsUsedRegisters && v->base.list.size && B3StackmapValue_rep(v, 0).kind == B3ValueRep_LateRegister)
        CHECK(B3StackmapGenerationParams_usedRegisters(params).bits & BIT(params->reps[hasResult].reg));
    Reg sum = params->gpScratch[0], one = params->gpScratch[1];
    uint64_t theirs = result.kind == B3ValueRep_Register ? BIT(result.reg) : 0;
    spoil(jit, (v->earlyClobbered.bits | BIT(sum) | BIT(one) | (isEarly ? theirs : 0)) & ~BIT(callFrameRegister) & ~BIT(stackPointerRegister));
    if (isFraction)
        moveZeroToDouble_f(jit, sum = params->fpScratch[0]), one = params->fpScratch[1];
    else
        move_ir(jit, TrustedImm(0), sum);
    for (uint32_t late = 0; late < 2; late++) {
        for (uint32_t i = 0; i < v->base.list.size; i++) {
            B3ValueRep rep = params->reps[i + hasResult];
            CHECK(rep.kind == B3ValueRep_Register || rep.kind == B3ValueRep_Stack || rep.kind == B3ValueRep_Constant);
            B3ValueRep wish = B3StackmapValue_rep(v, i);
            CHECK(wish.kind != B3ValueRep_Register || (rep.kind == B3ValueRep_Register && rep.reg == wish.reg));
            CHECK(wish.kind != B3ValueRep_SomeRegister || rep.kind == B3ValueRep_Register);
            CHECK(wish.kind != B3ValueRep_StackArgument || rep.kind == B3ValueRep_Stack);
            CHECK(params->context == NULL || !(registersOf(params, hasResult) >> params->gpScratch[0] & 1));
            if (isLateWish(wish.kind) != late)
                continue;
            B3ValueRep_emitRestore(rep, jit, one);
            B3Type from = v->base.list.data[i]->type;
            if (isFraction && from == B3_Float)
                convertFloatToDouble_ff(jit, one, one);
            else if (!isFraction && isSmallType(from))
                zeroExtend32ToWord_rr(jit, one, one);
            for (uint32_t k = 0; k <= i; k++)
                isFraction ? addDouble_ff(jit, one, sum) : add64_rr(jit, one, sum);
            if (wish.kind == B3ValueRep_SomeRegisterWithClobber)
                spoil(jit, BIT(rep.reg));
        }
        if (!late)
            spoil(jit, (v->lateClobbered.bits | theirs) & ~BIT(callFrameRegister) & ~BIT(stackPointerRegister));
    }
    if (result.kind == B3ValueRep_Register) {
        if (type == B3_Float)
            convertDoubleToFloat_ff(jit, sum, result.reg);
        else if (isFraction)
            moveDouble_ff(jit, sum, result.reg);
        else
            type == B3_Int32 ? zeroExtend32ToWord_rr(jit, sum, result.reg) : move_rr(jit, sum, result.reg);
    } else if (hasResult) {
        CHECK(result.kind == B3ValueRep_Stack);
        Address to = { callFrameRegister, result.offset };
        if (isFraction)
            storeDouble_fm(jit, sum, to);
        else
            isSmallType(type) ? store32_rm(jit, sum, to) : store64_rm(jit, sum, to);
    }
    MacroAssembler_endScratchScope(jit, scratchBefore);
}
static uint64_t interpretSum(Machine *m, const B3Value *v)
{
    uint64_t sum = 0;
    double fraction = 0;
    Vector_for(&v->list, i) {
        uint64_t x = get(m, v, v->list.data[i]);
        for (uint64_t k = 0; k <= i; k++)
            sum += x, fraction += v->list.data[i]->type == B3_Float ? (double)asFloat(x) : asDouble(x);
    }
    return v->type == B3_Double ? ofDouble(fraction) : v->type == B3_Float ? ofFloat((float)fraction) : sum;
}
typedef struct Jumps { Jump jumps[2]; const Label *labels[2]; uint32_t count; } Jumps;
/// The labels are bound when the late paths run, not before.
static void linkJumps(MacroAssembler *jit, void *data)
{
    const Jumps *j = data;
    for (uint32_t i = 0; i < j->count; i++)
        Jump_linkTo(jit, j->jumps[i], *j->labels[i]);
}
static void generateJump(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    bool scratchBefore = MacroAssembler_beginAllowScratch(jit), hasResult = params->value->base.type != B3_Void;
    B3ValueRep rep = params->reps[hasResult];
    CHECK(rep.kind == B3ValueRep_Register);
    move_rr(jit, rep.reg, params->gpScratch[0]);
    if (hasResult)
        move_ir(jit, TrustedImm(42), params->reps[0].reg);
    Jumps *jumps = Arena_allocate(params->proc->arena, sizeof *jumps);
    jumps->jumps[0] = branchTest64_crr(jit, Zero, params->gpScratch[0], params->gpScratch[0]);
    jumps->labels[0] = B3StackmapGenerationParams_successorLabel(params, 0), jumps->labels[1] = B3StackmapGenerationParams_successorLabel(params, 1);
    jumps->count = B3StackmapGenerationParams_fallsThroughToSuccessor(params, 1) ? 1 : 2;
    if (jumps->count == 2)
        jumps->jumps[1] = MacroAssembler_jump(jit);
    B3StackmapGenerationParams_addLatePath(params, linkJumps, jumps);
    MacroAssembler_endScratchScope(jit, scratchBefore);
}
/// Two results: the first operand and the second.
static void generateTuple(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    bool scratchBefore = MacroAssembler_beginAllowScratch(jit);
    for (uint32_t i = 0; i < 2; i++) {
        B3ValueRep_emitRestore(params->reps[2 + i], jit, params->gpScratch[0]);
        if (params->reps[i].kind == B3ValueRep_Register)
            move_rr(jit, params->gpScratch[0], params->reps[i].reg);
        else
            store64_rm(jit, params->gpScratch[0], (Address){ callFrameRegister, params->reps[i].offset });
    }
    MacroAssembler_endScratchScope(jit, scratchBefore);
}

static B3Opcode opcodeNamed(const char *name, const char *at)
{
    for (B3Opcode o = 0; o < B3_NumOpcodes; o++) {
        if (!strcmp(B3Opcode_name(o), name))
            return o;
    }
    broken("an opcode", at);
}
static uint32_t registersNamed(Text *t)
{
    uint32_t set = 0;
    for (; *t->at >= '0' && *t->at <= '5'; t->at++)
        set |= (uint32_t)BIT(argumentOrder[*t->at - '0']);
    return set;
}
static uint32_t selectedEntry;
static void generateClobber(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    bool before = MacroAssembler_beginAllowScratch(jit);
    spoil(jit, params->value->lateClobbered.bits);
    MacroAssembler_endScratchScope(jit, before);
}
static void generateOverride(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    CHECK(params->reps[1].reg == callFrameRegister);
    move_rr(jit, callFrameRegister, params->reps[0].reg);
    move_rr(jit, regT7, callFrameRegister);
}
static void generatePinned(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const B3PatchpointValue *patch = (const B3PatchpointValue *)params->value;
    Reg reg = params->reps[0].reg;
    CHECK(reg != regT7);
    if (patch->effects.readsPinned)
        move_rr(jit, regT7, reg);
    if (patch->effects.writesPinned)
        move_rr(jit, params->reps[patch->effects.readsPinned].reg, regT7);
}
static B3Value *patchpointOf(Text *t, B3Type type, bool isJump, bool isTuple)
{
    B3Type both[] = { B3_Int64, B3_Int64 };
    B3PatchpointValue *v = (B3PatchpointValue *)B3Procedure_add(t->p, B3Kind_make(B3_Patchpoint), isTuple ? B3Procedure_addTuple(t->p, both, 2) : type, NULL, 0, NULL);
    B3StackmapValue *s = &v->stackmap;
    s->earlyClobbered.bits = s->lateClobbered.bits = RegisterSet_macroClobberedGPRs().bits;
    while (isTuple && v->resultConstraints.size < 2)
        Vector_append(t->p->arena, &v->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister));
    v->numGPScratchRegisters = 2, v->numFPScratchRegisters = B3Type_isFloat(type) ? 2 : 0;
    B3StackmapValue_setGenerator(s, isJump ? generateJump : isTuple ? generateTuple : generateSum, (void *)(uintptr_t)1);
    while (!isNext(t, ')')) {
        if (skip(t, "early:")) s->earlyClobbered.bits |= registersNamed(t);
        else if (skip(t, "late:")) s->lateClobbered.bits |= registersNamed(t);
        else if (skip(t, "report")) t->p->needsUsedRegisters = true;
        else if (skip(t, "none")) v->numGPScratchRegisters = v->numFPScratchRegisters = 0;
        else if (skip(t, "pure")) v->effects = (B3Effects){ 0 };
        else if (skip(t, "exits")) v->effects = (B3Effects){ .exitsSideways = true, .reads = B3_HEAP_TOP };
        else if (skip(t, "reads")) v->effects = (B3Effects){ .reads = B3_HEAP_TOP };
        else if (skip(t, "writes")) v->effects = (B3Effects){ .writes = B3_HEAP_TOP };
        else if (skip(t, ">>")) v->resultConstraints.data[1] = wishOf(t);
        else if (skip(t, ">")) v->resultConstraints.data[0] = wishOf(t);
        else if (isJump && s->base.list.size) {
            v->effects.terminal = true;
            here(t, &s->base);
            B3FrequentedBlock taken = blockNamed(t);
            B3BasicBlock_setSuccessors(t->block, taken, blockNamed(t));
            return &s->base;
        } else {
            B3Value *child = expression(t);
            B3StackmapValue_append(t->p, s, child, restOfOperand(t));
        }
    }
    return here(t, &s->base);
}
static B3Value *form(Text *t)
{
    char name[24];
    B3Kind kind = { 0 };
    if (skip(t, "chill:")) kind.isChill = 1;
    if (skip(t, "trap:")) kind.traps = 1;
    word(t, name);
    const char *at = t->at;
    B3Type type = B3_Void;
    bool hasType = *t->at == ':';
    if (hasType)
        type = typeNamed(t->at[1], at), t->at += 2;
    B3Value *v = NULL, *children[24];
    uint32_t count = 0;
#define IS(x) !strcmp(name, x)
    if (IS("entry")) {
        selectedEntry = integer(t);
        t->p->numEntrypoints = 2;
        CHECK(selectedEntry < t->p->numEntrypoints);
        AirCode_setNumEntrypoints(t->p->code, t->p->numEntrypoints);
    } else if (IS("entrySwitch")) {
        valueOf(t, B3Kind_make(B3_EntrySwitch), B3_Void, 0, NULL);
        B3FrequentedBlock first = blockNamed(t);
        B3BasicBlock_setSuccessors(t->block, first, blockNamed(t));
    } else if (IS("clobberGP")) {
        B3PatchpointValue *patch = (B3PatchpointValue *)B3Procedure_add(t->p, B3Kind_make(B3_Patchpoint), B3_Void, NULL, 0, NULL);
        patch->stackmap.lateClobbered.bits = t->p->code->mutableRegs.bits & RegisterSet_allGPRs().bits;
        B3StackmapValue_setGenerator(&patch->stackmap, generateClobber, NULL);
        v = here(t, &patch->stackmap.base);
    } else if (IS("overrideFP")) {
        B3PatchpointValue *patch = (B3PatchpointValue *)B3Procedure_add(t->p, B3Kind_make(B3_Patchpoint), B3_Int64, NULL, 0, NULL);
        B3StackmapValue_append(t->p, &patch->stackmap, expression(t), B3ValueRep_reg(callFrameRegister));
        B3StackmapValue_setGenerator(&patch->stackmap, generateOverride, NULL);
        v = here(t, &patch->stackmap.base);
    } else if (IS("pin")) {
        B3Procedure_pinRegister(t->p, regT7);
        CHECK(t->p->code->pinnedRegs.bits & BIT(regT7));
        CHECK(!(t->p->code->mutableRegs.bits & BIT(regT7)));
    } else if (IS("readPin") || IS("writePin") || IS("swapPin")) {
        bool read = !IS("writePin"), write = !IS("readPin");
        B3PatchpointValue *patch = (B3PatchpointValue *)B3Procedure_add(t->p, B3Kind_make(B3_Patchpoint), read ? B3_Int64 : B3_Void, NULL, 0, NULL);
        patch->effects = (B3Effects){ .readsPinned = read, .writesPinned = write };
        if (write)
            B3StackmapValue_append(t->p, &patch->stackmap, expression(t), B3ValueRep_make(B3ValueRep_SomeLateRegister));
        B3StackmapValue_setGenerator(&patch->stackmap, generatePinned, NULL);
        v = here(t, &patch->stackmap.base);
    } else if (IS("jump")) {
        valueOf(t, B3Kind_make(B3_Jump), B3_Void, 0, NULL);
        B3BasicBlock_appendSuccessor(t->block, blockNamed(t));
    } else if (IS("br")) {
        children[0] = expression(t);
        valueOf(t, B3Kind_make(B3_Branch), B3_Void, 1, children);
        B3FrequentedBlock taken = blockNamed(t);
        B3BasicBlock_setSuccessors(t->block, taken, blockNamed(t));
    } else if (IS("switch")) {
        children[0] = expression(t);
        B3SwitchValue *s = (B3SwitchValue *)valueOf(t, B3Kind_make(B3_Switch), B3_Void, 1, children);
        while (!isNext(t, ')')) {
            if (strchr("-0123456789", *t->at)) {
                int64_t value = integer(t);
                t->at++;
                B3SwitchValue_appendCase(s, t->block, value, blockNamed(t));
            } else
                B3SwitchValue_setFallThrough(s, t->block, blockNamed(t));
        }
    } else if (IS("ret")) {
        if (!isNext(t, ')'))
            children[count++] = expression(t);
        valueOf(t, B3Kind_make(B3_Return), B3_Void, count, children);
    } else if (IS("oops"))
        valueOf(t, B3Kind_make(B3_Oops), B3_Void, 0, NULL);
    else if (IS("ups")) {
        children[0] = expression(t);
        word(t, name);
        Name *n = named(t, 'x', name);
        if (!n->what)
            n->what = B3Procedure_add(t->p, B3Kind_make(B3_Phi), children[0]->type, NULL, 0, NULL);
        ((B3UpsilonValue *)valueOf(t, B3Kind_make(B3_Upsilon), B3_Void, 1, children))->phi = n->what;
    } else if (IS("phi")) {
        word(t, name);
        Name *n = named(t, 'x', name);
        if (!n->what)
            n->what = B3Procedure_add(t->p, B3Kind_make(B3_Phi), hasType ? type : B3_Int32, NULL, 0, NULL);
        v = here(t, n->what);
    } else if (IS("set") || IS("get")) {
        char variable[24];
        word(t, variable);
        bool isSet = IS("set");
        if (isSet)
            type = (children[count++] = expression(t))->type;
        Name *n = named(t, 'v', variable);
        if (!n->what)
            n->what = B3Procedure_addVariable(t->p, type);
        v = valueOf(t, B3Kind_make(isSet ? B3_Set : B3_Get), isSet ? B3_Void : ((B3Variable *)n->what)->type, count, children);
        ((B3VariableValue *)v)->variable = n->what;
    } else if (IS("slot")) {
        v = B3Procedure_add(t->p, B3Kind_make(B3_SlotBase), B3_Int64, NULL, 0, NULL);
        ((B3SlotBaseValue *)v)->slot = B3Procedure_addStackSlot(t->p, (uint64_t)integer(t));
        here(t, v);
    } else if (IS("fence")) {
        v = valueOf(t, B3Kind_make(B3_Fence), B3_Void, 0, NULL);
        bool isStore = skip(t, "store"), isLoad = !isStore && skip(t, "load");
        ((B3FenceValue *)v)->read = isStore ? B3_HEAP_BOTTOM : B3_HEAP_TOP, ((B3FenceValue *)v)->write = isLoad ? B3_HEAP_BOTTOM : B3_HEAP_TOP;
    } else if (IS("addTarget"))
        v = constantOf(t, B3_Int64, (Operand){ .U = (uintptr_t)cAdd64 });
    else if (IS("indirectAdd")) {
        for (uint32_t i = 0; i < 3; i++)
            children[i] = expression(t);
        v = valueOf(t, B3Kind_make(B3_CCall), B3_Int64, 3, children);
    } else if (IS("call") || IS("pure")) {
        bool isPure = IS("pure");
        word(t, name);
        const Function *f = NULL;
        for (int i = 0; i < NUMBER_OF(functions); i++)
            f = strcmp(functions[i].name, name) ? f : &functions[i];
        if (!f)
            broken("a function", at);
        children[count++] = constantOf(t, B3_Int64, (Operand){ .U = (uintptr_t)f->function });
        while (!isNext(t, ')'))
            children[count++] = expression(t);
        B3Type result = f->result == 'P' ? B3Procedure_addTuple(t->p, (B3Type[]){ B3_Int64, B3_Int64 }, 2) : typeNamed(f->result, at);
        v = valueOf(t, B3Kind_make(B3_CCall), result, count, children);
        if (isPure)
            ((B3CCallValue *)v)->effects = (B3Effects){ 0 };
    } else if (IS("pp") || IS("ppj") || IS("tuple"))
        v = patchpointOf(t, type, IS("ppj"), IS("tuple"));
    else if (IS("first") || IS("second")) {
        bool isSecond = IS("second");
        children[0] = expression(t);
        v = valueOf(t, B3Kind_make(B3_Extract), B3_Int64, 1, children);
        ((B3ExtractValue *)v)->index = isSecond;
    } else if (IS("bottomTuple")) {
        B3Type both[] = { B3_Int64, B3_Int64 };
        v = valueOf(t, B3Kind_make(B3_BottomTuple), B3Procedure_addTuple(t->p, both, 2), 0, NULL);
    } else if (IS("check") || !strncmp(name, "Check", 5)) {
        B3Opcode o = IS("check") ? B3_Check : opcodeNamed(name, at);
        children[count++] = expression(t);
        if (o != B3_Check)
            children[count++] = expression(t);
        int64_t number = integer(t);
        v = B3Procedure_add(t->p, B3Kind_make(o), o == B3_Check ? B3_Void : children[0]->type, NULL, count, children);
        B3StackmapValue_setGenerator((B3StackmapValue *)v, generateExit, (void *)(uintptr_t)number);
        while (!isNext(t, ')')) {
            B3Value *child = expression(t);
            B3StackmapValue_append(t->p, (B3StackmapValue *)v, child, restOfOperand(t));
        }
        here(t, v);
    } else {
        bool gcMove = IS("GCSafeMemoryMove");
        B3Opcode o = gcMove ? B3_MemoryMove : opcodeNamed(name, at);
        kind.opcode = (uint8_t)o;
        uint32_t wantedChildren = B3Opcode_isLoad(o) ? 1 : B3Opcode_isStore(o) ? 2 : o == B3_AtomicWeakCAS || o == B3_AtomicStrongCAS ? 3 : B3Opcode_isAtomic(o) ? 2 : o >= B3_MemoryMove && o <= B3_MemoryFill128 ? 3 : 24;
        while (count < wantedChildren && !isNext(t, ')'))
            children[count++] = expression(t);
        if (!hasType)
            type = B3Opcode_isStore(o) || (o >= B3_MemoryMove && o <= B3_MemoryFill128) ? B3_Void : o == B3_AtomicWeakCAS ? B3_Int32 : B3Opcode_isAtomic(o) ? children[0]->type : B3Opcode_isLoad(o) ? B3_Int32 : B3Value_typeFor(kind, children, count);
        v = valueOf(t, kind, type, count, children);
        if (gcMove)
            ((B3BulkMemoryValue *)v)->isGCSafe = true;
        if (B3Opcode_isMemory(o))
            memoryOptions(t, v);
    }
    if (!skip(t, ")"))
        broken("a bracket", t->at);
    return v;
}
static B3Value *loadOf(Text *t, B3Type type, uint32_t at)
{
    B3Value *v = valueOf(t, B3Kind_make(B3_Load), type, 1, &t->base);
    ((B3MemoryValue *)v)->offset = (int32_t)at;
    return v;
}
static B3Value *expression(Text *t)
{
    if (skip(t, "("))
        return form(t);
    const char *at = t->at;
    if (*at == '$' || *at == '@') {
        uint32_t i = (uint32_t)(at[1] - 'a');
        if (i >= strlen(current->signature))
            broken("no such argument", at);
        t->at += 2;
        B3Type type = typeNamed(current->signature[i], at);
        return *at == '$' ? constantOf(t, type, t->values[i]) : loadOf(t, type, 8 * i);
    }
    if (strchr("-0123456789", *at)) {
        char *end;
        const char *body = at + strcspn(at, " )!=");
        char letter = body[-1];
        bool isHex = strstr(at, "0x") && strstr(at, "0x") < body;
        Operand v = { 0 };
        if (!isHex && (letter == 'D' || letter == 'F')) {
            double d = strtod(at, &end);
            letter == 'D' ? (void)(v.D = d) : (void)(v.F = (float)d);
        } else
            v.L = *at == '-' ? strtoll(at, &end, 0) : (int64_t)strtoull(at, &end, 0), letter = letter == 'L' ? 'L' : 'I';
        t->at = body;
        return constantOf(t, typeNamed(letter, at), v);
    }
    char name[24];
    size_t n = strcspn(at, " )!=(\n");
    if (!n || n > 23)
        broken("a value", at);
    memcpy(name, at, n), name[n] = 0;
    t->at += n;
    if (!name[1] && name[0] >= 'a' && (size_t)(name[0] - 'a') < strlen(current->signature))
        return t->arguments[name[0] - 'a'];
    if (!strcmp(name, "p"))
        return t->base;
    if (!strcmp(name, "m"))
        return constantOf(t, B3_Int64, (Operand){ .U = B3InterpreterBase });
    if (!strcmp(name, "fp"))
        return valueOf(t, B3Kind_make(B3_FramePointer), B3_Int64, 0, NULL);
    Name *known = named(t, 'x', name);
    if (!known->what)
        broken("a name that nobody gave", at);
    return known->what;
}
static B3Value *argumentIn(Text *t, Reg r)
{
    B3Value *v = B3Procedure_add(t->p, B3Kind_make(B3_ArgumentReg), r < firstFPRIndex ? B3_Int64 : B3_Double, NULL, 0, NULL);
    ((B3ArgumentRegValue *)v)->reg = r;
    return here(t, v);
}
/// Where argument i arrives.
static Reg placeOfArgument(const char *signature, uint32_t i)
{
    uint32_t whole = 0, fractions = 0;
    for (uint32_t k = 0; k < i; k++)
        signature[k] == 'D' || signature[k] == 'G' ? fractions++ : whole++;
    return signature[i] == 'D' || signature[i] == 'G' ? (Reg)(firstFPRIndex + fractions) : argumentOrder[whole];
}
static bool usesPointer;
static B3Procedure *readText(Arena *arena, const Operand *values)
{
    static Text t;
    t = (Text){ .at = current->text, .p = newProcedure(arena), .values = values };
    t.block = B3Procedure_addBlock(t.p, 1);
    selectedEntry = 0;
    stackArguments = 0;
    for (uint32_t i = 0; current->signature[i]; i++) {
        char c = current->signature[i];
        bool isUsed = false;
        for (const char *s = current->text; *s; s++)
            isUsed |= *s == (char)('a' + i) && (s == current->text || strchr(" (", s[-1])) && strchr(" )!", s[1]);
        if (!isUsed)
            continue;
        B3Value *v = argumentIn(&t, placeOfArgument(current->signature, i));
        if (c == 'G' || typeNamed(c, "") == B3_Int32 || c == 'F')
            v = valueOf(&t, B3Kind_make(c == 'G' ? B3_DoubleToFloat : B3_Trunc), c == 'G' ? B3_Float : B3_Int32, 1, &v);
        t.arguments[i] = c == 'F' ? valueOf(&t, B3Kind_make(B3_BitwiseCast), B3_Float, 1, &v) : v;
    }
    usesPointer = strchr(current->text, '@');
    for (const char *s = strstr(current->text, " p"); s; s = strstr(s + 1, " p"))
        usesPointer |= !s[2] || strchr(" )!", s[2]);
    if (usesPointer)
        t.base = argumentIn(&t, argumentOrder[5]);
    while (blank(&t), *t.at) {
        if (*t.at == ':') {
            t.at++;
            t.block = blockNamed(&t).block;
            continue;
        }
        size_t n = strcspn(t.at, " (=");
        if (t.at[n] == '=' && n) {
            char name[24];
            word(&t, name);
            t.at++;
            B3Value *v = expression(&t);
            named(&t, 'x', name)->what = v;
        } else if (skip(&t, "("))
            form(&t);
        else
            broken("a statement", t.at);
    }
    if (stackArguments)
        B3Procedure_requestCallArgAreaSizeInBytes(t.p, stackArguments);
    return t.p;
}

/// Running a procedure in the interpreter. An exit is what generateExit() does.
typedef struct Result { uint8_t memory[memorySize]; uint64_t value; const char *error; const B3Value *at; } Result;
static void interpretCase(B3Procedure *p, const uint64_t *arguments, Result *o)
{
    static uint8_t whole[memorySize + 1024];
    memcpy(whole, o->memory, memorySize);
    memset(whole + memorySize, 0, 1024);
    B3Run r = { .memory = whole, .size = sizeof whole, .immutableFrom = strstr(current->text, "fixed") ? 1900 : sizeof whole, .maxSteps = 1000000 };
    memcpy(r.arguments, arguments, sizeof r.arguments);
    Machine m = { .p = p, .run = &r };
    Arena_begin(&m.arena);
    m.values = Arena_allocate(&m.arena, (p->values.size + 1) * sizeof *m.values);
    uint64_t *seconds = Arena_allocate(&m.arena, (p->values.size + 1) * sizeof *seconds);
    m.shadows = Arena_allocate(&m.arena, (p->values.size + 1) * sizeof *m.shadows);
    m.variables = Arena_allocate(&m.arena, (p->variables.size + 1) * sizeof *m.variables);
    BitVector_ensure(&m.arena, &m.isThere, p->values.size);
    BitVector_ensure(&m.arena, &m.hasShadow, p->values.size);
    const B3Value *last = NULL;
    uint32_t slots = 0;
    wanted = whole;
    uint64_t pinned = 0;
    bool isExit = false;
    const B3BasicBlock *block = p->blocks.data[0];
    while (block && !r.error && !isExit) {
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            uint64_t x = 0;
            last = v;
            B3Opcode op = v->kind.opcode;
            if (op == B3_CCall) {
                uint64_t a[24];
                const Function *f = functionAt(get(&m, v, v->list.data[0]));
                for (uint32_t k = 1; k < v->list.size; k++)
                    a[k - 1] = get(&m, v, v->list.data[k]);
                if (f && f->result == 'P') {
                    PairResult pair = cPair(a[0], a[1]);
                    x = pair.first;
                    seconds[v->index] = pair.second;
                } else if (f)
                    x = f->run(a);
                else
                    stop(&m, v, "a call of something unknown");
            } else if (op == B3_Patchpoint) {
                void *generator = (void *)((B3StackmapValue *)v)->generator;
                if (generator == (void *)generateClobber)
                    x = 0;
                else if (generator == (void *)generateOverride)
                    x = get(&m, v, v->list.data[0]);
                else if (generator == (void *)generatePinned) {
                    x = pinned;
                    if (((B3PatchpointValue *)v)->effects.writesPinned)
                        pinned = get(&m, v, v->list.data[0]);
                } else if (generator == (void *)generateTuple)
                    x = get(&m, v, v->list.data[0]), seconds[v->index] = get(&m, v, v->list.data[1]);
                else if (generator == (void *)generateJump)
                    x = 42;
                else if (generator == (void *)generateSum)
                    x = interpretSum(&m, v);
                else if (generator == (void *)generateExit)
                    m.isOver = true;
                else
                    stop(&m, v, "a patchpoint of a phase");
            } else if (op == B3_SlotBase)
                x = B3InterpreterBase + memorySize + 128 * (uint64_t)((B3SlotBaseValue *)v)->slot->index, slots++;
            else if (op == B3_FramePointer)
                x = B3InterpreterBase + memorySize + 900;
            else if (op == B3_BottomTuple)
                seconds[v->index] = 0;
            else if (op == B3_Extract)
                x = ((B3ExtractValue *)v)->index ? seconds[v->child[0]->index] : get(&m, v, v->child[0]);
            else if (op != B3_EntrySwitch)
                x = evaluate(&m, v);
            if (m.isOver && !r.error && B3Opcode_isStackmap(op)) {
                uint32_t from = op == B3_Patchpoint ? 0 : op == B3_Check ? 1 : 2;
                for (uint32_t k = from; k < v->list.size; k++)
                    X(k - from) = get(&m, v, v->list.data[k]);
                o->value = (uintptr_t)((B3StackmapValue *)v)->generatorData;
                isExit = true;
                break;
            }
            if (m.isOver)
                break;
            m.values[v->index] = isSmallType(v->type) ? (uint32_t)x : x;
            BitVector_set(&m.arena, &m.isThere, v->index);
            if (++r.steps > r.maxSteps) {
                stop(&m, v, "too many steps");
                break;
            }
        }
        if (isExit || m.isOver)
            break;
        if (last->kind.opcode == B3_EntrySwitch)
            block = block->successors.data[selectedEntry].block;
        else if (last->kind.opcode == B3_Patchpoint)
            block = block->successors.data[get(&m, last, last->list.data[0]) != 0].block;
        else {
            block = follow(&m, block, last);
            if (!block && !r.error && last->kind.opcode == B3_Return)
                o->value = last->shape ? get(&m, last, last->child[0]) : 0;
        }
    }
    o->error = r.error, o->at = r.at;
    memcpy(o->memory, whole, memorySize);
    Arena_end(&m.arena);
}

/// Running the code. A call that leaves the piece is run here for the emulator.
#if defined(__x86_64__)
static void runNative(Piece *p) { execute(p); }
#else
static uint64_t registerOf(int r) { return r == 31 ? 0 : x[r]; }
/// What the emulator of 2.S7.1 and 4.G16 does not know yet. Typed from the manual of the processor.
static bool stepOurs(uint32_t w)
{
    int n = (int)bits(w, 5, 5), m = (int)bits(w, 16, 5);
    if ((w & 0xffa00c00) == 0x1e200400) {
        bool isDouble = w >> 22 & 1;
        if (condition((int)bits(w, 12, 4))) {
            double a = isDouble ? fd(n) : fs(n), b = isDouble ? fd(m) : fs(m);
            N = a < b, Z = a == b, C = !(a < b), V = a != a || b != b;
        } else
            N = w >> 3 & 1, Z = w >> 2 & 1, C = w >> 1 & 1, V = w & 1;
    } else if ((w & 0x3f200c00) == 0x38200000 || (w & 0x3fa07c00) == 0x08a07c00) {
        bool isCAS = (w & 0x3fa07c00) == 0x08a07c00;
        uint32_t width = 1u << (w >> 30), d = bits(w, 0, 5), opcode = bits(w, 12, 4);
        uint64_t old = 0, mask = width == 8 ? UINT64_MAX : (UINT64_C(1) << width * 8) - 1, operand = registerOf(m), new = 0;
        void *at = (void *)getsp(n);
        memcpy(&old, at, width);
        CHECK(isCAS || opcode < 4 || opcode == 8);
        new = isCAS ? old == (operand & mask) ? registerOf((int)d) : old : opcode == 0 ? old + operand : opcode == 1 ? old & ~operand : opcode == 2 ? old ^ operand : opcode == 3 ? old | operand : operand;
        memcpy(at, &new, width);
        set(isCAS ? m : (int)d, old, true);
    } else if ((w & 0x3fa00000) == 0x08000000) {
        uint32_t width = 1u << (w >> 30);
        uint64_t value = registerOf((int)bits(w, 0, 5));
        if (w >> 22 & 1)
            value = 0, memcpy(&value, (void *)getsp(n), width), set((int)bits(w, 0, 5), value, true);
        else
            memcpy((void *)getsp(n), &value, width), set(m, 0, true);
    } else
        return false;
    pc += 4;
    return true;
}
static void runNative(Piece *p)
{
    uint64_t start = (uint64_t)(uintptr_t)p->handle->start, end = start + p->handle->size;
    for (int i = 0; i < 31; i++)
        x[i] = state.r[i];
    x[16] = next(), x[17] = next();
    sp = state.r[31];
    for (int i = 0; i < 32; i++)
        v[i] = (u128)next() << 64 | state.r[32 + i];
    pc = start;
    for (uint32_t i = 0;; i++) {
        if (pc < start || pc >= end) {
            const Function *f = functionAt(pc);
            CHECK(f && i < 100000000);
            uint64_t a[24], whole = 0, fractions = 0, above = 0;
            for (uint32_t k = 0; f->arguments[k]; k++) {
                bool isFraction = f->arguments[k] == 'D' || f->arguments[k] == 'F';
                a[k] = isFraction ? fractions < 8 ? (uint64_t)v[fractions++] : ((uint64_t *)sp)[above++] : whole < 8 ? x[whole++] : ((uint64_t *)sp)[above++];
            }
            CHECK(!(sp & 15));
            PairResult pair = f->result == 'P' ? cPair(a[0], a[1]) : (PairResult){ f->run(a), 0 };
            for (int k = 0; k < 18; k++)
                x[k] = next();
            for (int k = 0; k < 32; k++)
                v[k] = k >= 8 && k < 16 ? (uint64_t)v[k] : next();
            uint64_t result = pair.first;
            if (f->result == 'P')
                x[0] = result, x[1] = pair.second;
            else if (f->result == 'D' || f->result == 'F')
                v[0] = f->result == 'F' ? (uint32_t)result : result;
            else if (f->result != 'V')
                x[0] = f->result == 'I' ? result | next() << 32 : result;
            pc = x[30];
            continue;
        }
        if (*(uint32_t *)pc == stopWord)
            break;
        if (!stepOurs(*(uint32_t *)pc) && !stepMore() && !stepFraction(*(uint32_t *)pc))
            step();
    }
    for (int i = 0; i < 31; i++)
        state.r[i] = x[i];
    state.spAfter = sp;
    for (int i = 0; i < 32; i++)
        state.r[32 + i] = (uint64_t)v[i];
}
#endif
static char *airText;
static size_t sizeOfAir;
static void compileCase(B3Procedure *p, Piece *piece)
{
    B3_prepareForGeneration(p);
    if (strstr(current->text, "(GCSafeMemoryMove ")) {
        bool sawHelper = false, sawStore = false;
        Vector_for(&p->values, i) {
            B3Value *v = p->values.data[i];
            if (!v)
                continue;
            if (v->kind.opcode == B3_CCall) {
                B3Value *callee = v->list.data[0];
                CHECK(callee->kind.opcode == B3_Const64 && ((B3ConstValue *)callee)->bits == (uintptr_t)operationGCSafeMemoryMove);
                sawHelper = true;
            }
            if (B3Opcode_isStore(v->kind.opcode)) {
                CHECK(v->kind.opcode == B3_Store && v->child[0]->type == B3_Int64);
                sawStore = true;
            }
        }
        CHECK(sawHelper && sawStore);
    }
    if (showsAll)
        AirCode_dump(p->code, printTo, stderr);
    if (airText)
        free(airText), airText = NULL;
    if (*current->checks && p->optLevel == 2) {
        FILE *f = open_memstream(&airText, &sizeOfAir);
        AirCode_dump(p->code, printTo, f);
        fclose(f);
    }
    MacroAssembler *jit = begin(piece);
    Jump over = MacroAssembler_jump(jit);
    B3_generate(p, jit);
    CHECK(selectedEntry < p->code->entrypointLabels.size);
    Label entry = p->code->entrypointLabels.data[selectedEntry];
    Jump_link(jit, over);
    Call call = MacroAssembler_nearCall(jit);
    leave(jit, 0);
    LinkBuffer *l = LinkBuffer_new(jit, vm, Profile_Uncategorized, JITCompilationMustSucceed);
    LinkBuffer_link(l, call, LinkBuffer_locationOf(l, entry));
    piece->handle = LinkBuffer_finalizeCode(l, "testb3");
    Arena_end(&piece->arena);
    bytesOfCode += piece->handle->size;
}
static void runCase(Piece *piece, const uint64_t *arguments, Result *o)
{
    fill();
    for (int i = 0; i < 6; i++)
        state.r[argumentOrder[i]] = arguments[argumentOrder[i]];
    for (uint32_t i = firstFPRIndex; i < firstFPRIndex + 8; i++)
        state.r[i] = arguments[i];
    state.r[stackPointerRegister] = (uint64_t)(uintptr_t)&largeStack[NUMBER_OF(largeStack) - 64];
    uint64_t belongsToCaller = BIT(callFrameRegister) | BIT(stackPointerRegister);
    for (int n = 0; n < NUMBER_OF(saved); n++)
        belongsToCaller |= BIT(saved[n]);
    memcpy(theMemory, o->memory, memorySize);
    wanted = theMemory;
    before = state;
    runNative(piece);
    for (int i = 0; i < 64; i++)
        CHECK(((neverCompared | ~belongsToCaller) >> i & 1) || state.r[i] == before.r[i]);
    CHECK(state.spAfter == before.r[stackPointerRegister]);
    memcpy(o->memory, theMemory, memorySize);
    char c = current->result;
    uint64_t result = state.r[c == 'D' || c == 'F' ? returnValueFPR : returnValueGPR];
    o->value = c == 'V' ? 0 : c == 'L' || c == 'U' || c == 'D' ? result : (uint32_t)result;
}

static const int64_t wide[] = { 0, 1, -1, 42, -42, INT64_MAX, INT64_MIN, INT32_MAX, INT32_MIN, UINT32_MAX, 0x80000000, 0x100000000, 255, 0x7fff, 4096, 0x123456789abcdef0 };
static const int32_t narrow[] = { 0, 1, -1, 42, -42, INT32_MAX, INT32_MIN, 2, 255, 0x8000, 0xffff, -128, 4096, 0x12345678 };
static const int32_t shifts[] = { 0, 1, 2, 7, 16, 31, 32, 33, 63, 64, -1 };
static const double fractions[] = { 0., -0., 0.5, -0.5, 0.6, -0.6, 1., -1., 1.1, -1.1, 2., -2., 3.141592653589793, -3.141592653589793, 0x1p-1022, 1.7976931348623157e308, -1.7976931348623157e308,
    0x1p-52, INFINITY, -INFINITY, NAN, 0x1p-1074, 2147483647., 0x1p31, 9007199254740993., 1.5, 2.5, -1e10 };
static const float smallFractions[] = { 0.f, -0.f, 0.5f, -0.5f, 0.6f, -0.6f, 1.f, -1.f, 1.1f, -1.1f, 2.f, -2.f, 3.14159274f, -3.14159274f, 0x1p-126f, 3.40282347e38f, -3.40282347e38f, 0x1p-23f, INFINITY,
    -INFINITY, NAN, 0x1p-149f, 16777217.f, 1.5f, 2.5f, -1e10f };
static uint32_t numValues(char c)
{
    return c == 'L' || c == 'U' ? NUMBER_OF(wide) : c == 'I' || c == 'J' ? NUMBER_OF(narrow) : c == 'S' ? NUMBER_OF(shifts) : c == 'N' ? 2 : c == 'D' ? NUMBER_OF(fractions) : NUMBER_OF(smallFractions);
}
static Operand valueNumber(char c, uint32_t i)
{
    Operand v = { 0 };
    switch (c) {
    case 'L': case 'U': v.L = wide[i]; break;
    case 'I': case 'J': v.I = narrow[i]; break;
    case 'S': v.I = shifts[i]; break;
    case 'N': v.I = (int32_t)i; break;
    case 'D': v.D = fractions[i]; break;
    default: v.F = smallFractions[i];
    }
    return v;
}

enum { inInterpreter, behindPhases, levelZero, levelOne, levelTwo, numModes };
static const char *const modeNames[numModes] = { "interpreter", "phases", "level 0", "level 1", "level 2" };
enum { notRun, passed, isWrong, hasDied, isAbsent };
typedef struct Shared { uint32_t at, mode; uint64_t runs, compiles, skipped; uint8_t status[4000][numModes]; } Shared;
static Shared *shared;

static bool sameBits(uint64_t a, uint64_t b, char c)
{
    if (a == b)
        return true;
    return c == 'D' ? isnan(asDouble(a)) && isnan(asDouble(b)) : c == 'F' && isnan(asFloat(a)) && isnan(asFloat(b));
}
static bool sameMemory(const uint8_t *a, const uint8_t *b)
{
    if (!memcmp(a, b, memorySize))
        return true;
    if (!strpbrk(current->signature, "DFG"))
        return false;
    for (uint32_t i = 0; i < memorySize; i += 8) {
        uint64_t x, y;
        memcpy(&x, a + i, 8), memcpy(&y, b + i, 8);
        if (!sameBits(x, y, 'D') && !((uint32_t)x != (uint32_t)y ? sameBits((uint32_t)x, (uint32_t)y, 'F') && x >> 32 == y >> 32 : sameBits(x >> 32, y >> 32, 'F')))
            return false;
    }
    return true;
}

/// The phases of level 2 that B3's interpreter can follow: up to foldPathConstants, and what is made again behind the macros.
static void runPhases(B3Procedure *p)
{
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    B3_reduceDoubleToFloat(p);
    B3_specializeSelect(p);
    B3_reduceStrength(p, ReduceStrengthPass_Initial);
    B3_hoistLoopInvariantValues(p);
    B3_eliminateCommonSubexpressions(p);
    B3_eliminateDeadCode(p);
    B3_inferSwitches(p);
    B3_duplicateTails(p);
    B3_fixSSA(p);
    B3_foldPathConstants(p);
    B3_optimizeAssociativeExpressionTrees(p);
    B3_reduceStrength(p, ReduceStrengthPass_Final);
    B3_validate(p, NULL);
}

static bool judge(uint32_t mode, B3Procedure *p, Piece *piece, const Operand *values)
{
    static Result found;
    static uint8_t want[memorySize];
    uint64_t arguments[64];
    for (uint32_t i = 0; i < 64; i++)
        arguments[i] = next();
    for (uint32_t i = 0; i < memorySize; i++)
        want[i] = (uint8_t)(i * 37 + 11 + (i >> 8));
    memset(want + 1024, 0, 512);
    memset(want, 0, 64);
    for (uint32_t i = 0; current->signature[i]; i++) {
        uint64_t x = values[i].bits;
        char c = current->signature[i];
        memcpy(want + 8 * i, &x, 8);
        arguments[placeOfArgument(current->signature, i)] = c == 'G' ? ofDouble((double)values[i].F) : c == 'L' || c == 'U' || c == 'D' ? x : (uint32_t)x | (next() & 0xffffffff00000000u);
    }
    if (usesPointer)
        arguments[argumentOrder[5]] = B3InterpreterBase;
    memcpy(found.memory, want, memorySize);
    wanted = want;
    isNotAsked = false;
    uint64_t answer = current->want(values);
    if (isNotAsked)
        return shared->skipped++, true;
    shared->runs++;
    found.error = NULL, found.value = 0;
    if (mode < levelZero)
        interpretCase(p, arguments, &found);
    else
        runCase(piece, arguments, &found);
    char c = current->result;
    const char *what = found.error ? found.error : c != 'V' && !sameBits(found.value, answer, c) ? "result" : !sameMemory(found.memory, want) ? "memory" : NULL;
    if (!what)
        return true;
    fprintf(stderr, "WRONG: %s, %s: %s: %llx, wanted %llx, for", current->name, modeNames[mode], what, (unsigned long long)found.value, (unsigned long long)answer);
    for (uint32_t i = 0; current->signature[i]; i++)
        fprintf(stderr, " %llx", (unsigned long long)values[i].bits);
    for (uint32_t i = 0; i < memorySize; i += 8) {
        if (memcmp(found.memory + i, want + i, 8)) {
            fprintf(stderr, "; at %u: %llx, wanted %llx", i, *(unsigned long long *)(void *)(found.memory + i), *(unsigned long long *)(void *)(want + i));
            break;
        }
    }
    fprintf(stderr, "\n");
    return false;
}

static bool looksRight(void)
{
#if defined(__x86_64__)
    const char *mine = "x86:";
#else
    const char *mine = "arm:";
#endif
    char list[256];
    snprintf(list, sizeof list, "%s", current->checks);
    for (char *word = strtok(list, " "); word; word = strtok(NULL, " ")) {
        if (strncmp(word, mine, 4) && strncmp(word, "all:", 4))
            continue;
        bool isUnwanted = word[4] == '!';
        size_t size = strlen(word + 4 + isUnwanted);
        bool isThere = false;
        for (const char *at = strstr(airText, word + 4 + isUnwanted); at; at = strstr(at + 1, word + 4 + isUnwanted))
            isThere |= at > airText && at[-1] == ' ' && strchr(" ,\n", at[size]);
        if (isThere == isUnwanted) {
            fprintf(stderr, "FORM: %s: %s is %s\n", current->name, word + 4 + isUnwanted, isThere ? "there" : "not there");
            return false;
        }
    }
    return true;
}

static bool runMode(uint32_t mode)
{
    const char *letters = current->signature;
    uint32_t count = (uint32_t)strlen(letters), outer = 1, inner = 1;
    bool isConstant[8] = { 0 };
    for (uint32_t i = 0; i < count; i++) {
        char text[3] = { '$', (char)('a' + i), 0 };
        isConstant[i] = strstr(current->text, text);
        *(isConstant[i] ? &outer : &inner) *= numValues(letters[i]);
    }
    uint32_t outers = outer > 200 ? 100 : outer, inners = inner > 900 ? 300 : inner;
    seed = 88172645463325252u + (uint64_t)(current - cases) * 7919;
    for (uint32_t o = 0; o < outers; o++) {
        uint32_t outerNumber = outers == outer ? o : (uint32_t)(next() >> 8) % outer;
        Arena arena;
        B3Procedure *p = NULL;
        Piece piece;
        for (uint32_t n = 0; n < inners; n++) {
            uint32_t a = outerNumber, b = inners == inner ? n : (uint32_t)(next() >> 8) % inner;
            Operand values[8] = { 0 };
            for (uint32_t i = 0; i < count; i++) {
                uint32_t size = numValues(letters[i]), *from = isConstant[i] ? &a : &b;
                values[i] = valueNumber(letters[i], *from % size);
                *from /= size;
            }
            if (!p) {
                p = readText(&arena, values);
                shared->compiles++;
                if (showsAll)
                    B3Procedure_dump(p, printTo, stderr);
                B3Procedure_setOptLevel(p, mode < levelZero ? 2 : mode - levelZero);
                if (mode == behindPhases)
                    runPhases(p);
                if (mode >= levelZero)
                    compileCase(p, &piece);
            }
            if (!judge(mode, p, &piece, values))
                return false;
        }
        if (mode >= levelZero)
            drop(&piece);
        Arena_end(&arena);
        if (mode == levelTwo && *current->checks && !o && !looksRight())
            return false;
    }
    return true;
}

static void runFrom(uint32_t from, uint32_t fromMode, uint32_t modes, const char *filter)
{
    for (uint32_t i = from; i < numCases; i++) {
        current = &cases[i];
        if (filter && !strstr(current->name, filter))
            continue;
        for (uint32_t mode = i == from ? fromMode : 0; mode < numModes; mode++) {
            if (!(modes >> mode & 1))
                continue;
            shared->at = i, shared->mode = mode;
            shared->status[i][mode] = hasDied;
            where = current->name;
            alarm(20);
            shared->status[i][mode] = runMode(mode) ? passed : isWrong;
            if (shared->status[i][mode] == isWrong && getenv("FIRST"))
                exit(0);
        }
    }
}

int main(int argc, char **argv)
{
    const char *filter = NULL;
    uint32_t modes = 1u << numModes;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] == 'O')
            modes = 1u << (levelZero + argv[i][2] - '0');
        else
            filter = argv[i];
    }
    if (modes == 1u << numModes)
        modes = getenv("MODES") ? (uint32_t)strtoul(getenv("MODES"), NULL, 0) : 31;
    if (getenv("LIST")) {
        for (uint32_t i = 0; i < numCases; i++)
            puts(cases[i].name);
        return 0;
    }
    setvbuf(stderr, NULL, _IOLBF, 0);
    showsAll = getenv("SHOW");
    Options.validateGraphAtEachPhase = !getenv("FAST");
    VMExecutableMemory_initialize(&theVM.executableMemory);
    theMemory = mmap((void *)(uintptr_t)B3InterpreterBase, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    CHECK(theMemory == (uint8_t *)(uintptr_t)B3InterpreterBase);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(shared != MAP_FAILED && numCases <= NUMBER_OF(shared->status));
    uint32_t from = 0, mode = 0;
    while (from < numCases) {
        pid_t child = getenv("KEEP") ? 0 : fork();
        if (!child) {
            runFrom(from, mode, modes, filter);
            exit(0);
        }
        int status;
        waitpid(child, &status, 0);
        if (WIFEXITED(status) && !WEXITSTATUS(status))
            break;
        fprintf(stderr, "DIED: %s, %s: %s %d\n", cases[shared->at].name, modeNames[shared->mode], WIFSIGNALED(status) ? "signal" : "exit", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        from = shared->at, mode = shared->mode + 1;
        if (getenv("FIRST"))
            break;
        if (mode == numModes)
            from++, mode = 0;
    }
    uint32_t counts[numModes][5] = { 0 }, bad = 0;
    for (uint32_t i = 0; i < numCases; i++) {
        for (mode = 0; mode < numModes; mode++)
            counts[mode][shared->status[i][mode]]++, bad += shared->status[i][mode] > passed;
        if (getenv("STATUS"))
            printf("%s\t%u\t%u\t%u\t%u\t%u\n", cases[i].name, shared->status[i][0], shared->status[i][1], shared->status[i][2], shared->status[i][3], shared->status[i][4]);
    }
    for (mode = 0; mode < numModes; mode++)
        fprintf(stderr, "%-12s %u rows passed, %u wrong, %u stopped\n", modeNames[mode], counts[mode][passed], counts[mode][isWrong], counts[mode][hasDied]);
    fprintf(stderr, "%u rows, %llu procedures, %llu runs, %llu not asked\n", numCases, (unsigned long long)shared->compiles, (unsigned long long)shared->runs, (unsigned long long)shared->skipped);
    return bad ? 1 : 0;
}
