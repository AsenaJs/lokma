/// Tests of Air's core (Air): tables, operands, code, validator, dump and reader. Expected roles, forms and texts are typed from AirOpcode.opcodes and from what the stock `bun` printed,
/// not read from the table under test. LOKMA_AIR_DUMP=<file>: also reads and prints a whole dump of the stock `bun`.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "testing.h"
#include "../../jsc/b3/air/AirInternal.h"
#include "options.h"
#include "AirReader.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { isX86 = true };
#else
enum { isX86 = false };
#endif

typedef struct Text { char *data; size_t size, capacity; } Text;
static void addText(void *data, const char *piece)
{
    Text *t = data;
    size_t length = strlen(piece);
    if (t->size + length + 1 > t->capacity) {
        t->capacity = (t->size + length + 1) * 2;
        t->data = realloc(t->data, t->capacity);
    }
    memcpy(t->data + t->size, piece, length + 1);
    t->size += length;
}

static AirCode *newCode(Arena *arena)
{
    Arena_begin(arena);
    B3Procedure *proc = Arena_allocate(arena, sizeof *proc);
    proc->arena = arena;
    proc->numEntrypoints = 1;
    return AirCode_new(proc);
}

static AirArg gp(uint32_t n) { return AirArg_tmp(AirTmp_gpTmpForIndex(n)); }
static AirArg fp(uint32_t n) { return AirArg_tmp(AirTmp_fpTmpForIndex(n)); }
static AirArg reg(Reg r) { return AirArg_tmp(AirTmp_fromReg(r)); }

typedef struct Roles { char text[256]; } Roles;
static void addRole(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    static const char *const names[] = { "U", "CU", "LU", "LCU", "D", "ZD", "UD", "UZD", "ED", "EZD", "S", "UA" };
    (void)arg;
    Roles *r = data;
    size_t at = strlen(r->text);
    snprintf(r->text + at, sizeof r->text - at, "%s%s:%c:%d", at ? " " : "", names[role], bank == GP ? 'G' : 'F', 8 << width);
}
static void addTmpRole(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width) { (void)tmp; addRole(data, NULL, role, bank, width); }

#define ROLES(inst, expected) do { Roles roles = { "" }; AirInst inst_ = inst; AirInst_forEachArg(&inst_, addRole, &roles); CHECK(!strcmp(roles.text, expected)); } while (0)
#define TMP_ROLES(inst, expected) do { Roles roles = { "" }; AirInst inst_ = inst; AirInst_forEachTmp(&inst_, addTmpRole, &roles); CHECK(!strcmp(roles.text, expected)); } while (0)
#define VALID(inst) do { AirInst inst_ = inst; CHECK(AirInst_isValidForm(&inst_)); } while (0)
#define INVALID(inst) do { AirInst inst_ = inst; CHECK(!AirInst_isValidForm(&inst_)); } while (0)
#define I(opcode, ...) AirInst_of(c, Air_##opcode, NULL, __VA_ARGS__)

Jump MacroAssembler_emit(MacroAssembler *jit, AirOpcode opcode, uint32_t count, const EmitArg *args)
{
    if (opcode == Air_VectorAdd) {
        CHECK(count == 4 && args[0].kind == Arg_SIMDInfo && args[0].scale == 2 && args[0].value == 1);
        CHECK(args[3].kind == Arg_Reg && args[3].reg == firstFPRIndex + 2);
        return (Jump){ .type = 9 };
    }
    CHECK(!jit && opcode == Air_Move && count == 2);
    CHECK(args[0].kind == Arg_Addr && args[0].reg == callFrameRegister && args[0].offset == -8);
    CHECK(args[1].kind == Arg_Reg && args[1].reg == returnValueGPR);
    return (Jump){ .type = 7 };
}

static void testEmission(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = newCode(&arena);
    AirInst load = I(Move, AirArg_addr(AirTmp_fromReg(callFrameRegister), -8), reg(returnValueGPR));
    CHECK(AirInst_isValidForm(&load));
    CHECK(AirInst_generate(&load, NULL, NULL).type == 7);
    AirInst vector = I(VectorAdd, AirArg_simdInfo(2, 1), reg(firstFPRIndex), reg(firstFPRIndex + 1), reg(firstFPRIndex + 2));
    CHECK(AirInst_isValidForm(&vector));
    CHECK(AirInst_generate(&vector, NULL, NULL).type == 9);
    AirInst padding = { .opcode = Air_Padding };
    CHECK(!AirInst_generate(&padding, NULL, NULL).type);
    Arena_end(&arena);
}

static void testRoles(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = newCode(&arena);
    AirArg memory = AirArg_addr(AirTmp_gpTmpForIndex(7), 8), indexed = AirArg_index(AirTmp_gpTmpForIndex(7), AirTmp_gpTmpForIndex(8), TimesOne, 0, AirArgExtend_None);
    ROLES(I(Add32, gp(0), gp(1), gp(2)), "U:G:32 U:G:32 ZD:G:32");
    ROLES(I(Add32, gp(0), gp(1)), "U:G:32 UZD:G:32");
    ROLES(I(Move, gp(0), gp(1)), "U:G:64 D:G:64");
    ROLES(I(Move, memory, memory, gp(1)), "U:G:64 D:G:64 S:G:64");
    ROLES(I(Lea32, memory, gp(1)), "UA:G:32 D:G:32");
    ROLES(I(MoveDouble, fp(0), fp(1)), "U:F:64 D:F:64");
    ROLES(I(BranchAdd32, AirArg_resCond(Overflow), gp(0), gp(1), gp(2)), "U:G:32 U:G:32 U:G:32 ZD:G:32");
    ROLES(I(Shuffle, gp(0), gp(1), AirArg_widthArg(Width32), fp(0), memory, AirArg_widthArg(Width64)), "U:G:32 D:G:32 U:G:8 U:F:64 D:F:64 U:G:8");
    ROLES(((AirInst){ .opcode = Air_Jump }), "");
    TMP_ROLES(I(Move, memory, gp(1)), "U:G:64 D:G:64");
    TMP_ROLES(I(Move32, gp(1), indexed), "U:G:32 U:G:64 U:G:64");
    TMP_ROLES(I(Lea32, memory, gp(1)), "U:G:32 D:G:32");
    TMP_ROLES(I(Move, AirArg_preIndex(AirTmp_gpTmpForIndex(1), 8), gp(2)), "UD:G:64 D:G:64");
    CHECK(Air_isDefinitelyTerminal(Air_Jump) && Air_isDefinitelyTerminal(Air_Branch32) && Air_isDefinitelyTerminal(Air_Ret64) && Air_isDefinitelyTerminal(Air_Oops));
    CHECK(!Air_isDefinitelyTerminal(Air_Move) && !Air_isDefinitelyTerminal(Air_Patch) && Air_isReturn(Air_RetVoid) && !Air_isReturn(Air_Oops));
    AirInst fence = { .opcode = Air_MemoryFence }, add = I(Add32, gp(0), gp(1)), jump = { .opcode = Air_Jump }, compare = I(Branch32, AirArg_relCond(Equal), gp(0), gp(1));
    CHECK(AirInst_hasNonArgEffects(&fence) && AirInst_hasNonArgNonControlEffects(&fence) && !AirInst_hasNonArgEffects(&add) && AirInst_hasNonControlEffects(&add));
    CHECK(AirInst_hasNonArgEffects(&jump) && !AirInst_hasNonArgNonControlEffects(&jump) && !AirInst_hasNonControlEffects(&compare));
    add.effects = 1;
    CHECK(AirInst_hasNonArgEffects(&add));
    Arena_end(&arena);
}

static void testForms(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = newCode(&arena);
    AirTmp base = AirTmp_gpTmpForIndex(7), index = AirTmp_gpTmpForIndex(8);
    AirArg memory = AirArg_addr(base, 8);
    AirArg spill = AirArg_stack(AirCode_addStackSlot(c, 8, StackSlotKind_Spill), 0), locked = AirArg_stack(AirCode_addStackSlot(c, 8, StackSlotKind_Locked), 0);
    VALID(I(Add32, gp(0), gp(1), gp(2)));
    VALID(I(Add32, AirArg_imm(5), gp(1), gp(2)));
    INVALID(I(Add32, gp(1), AirArg_imm(5), gp(2)));
    INVALID(I(Add32, fp(1), gp(1), gp(2)));
    INVALID(I(Add32, gp(1)));
    INVALID(I(Add32, AirArg_imm(INT64_C(1) << 33), gp(1)));
    INVALID(I(MoveDouble, gp(0), fp(1)));
    INVALID(I(Move, (AirArg){ .kind = AirArg_Tmp }, gp(1)));
    VALID(I(Move, memory, gp(1)));
    INVALID(I(Move, AirArg_addr(0, 8), gp(1)));
    INVALID(I(Move, AirArg_index(base, AirTmp_fromReg(stackPointerRegister), TimesOne, 0, AirArgExtend_None), gp(1)));
    VALID(I(Move, AirArg_index(AirTmp_fromReg(stackPointerRegister), index, TimesOne, 0, AirArgExtend_None), gp(1)));
    AirInst extended = I(Move, AirArg_index(base, index, TimesOne, 0, AirArgExtend_SExt32), gp(1));
    CHECK(AirInst_isValidForm(&extended) == !isX86);
    AirInst distant = I(Move, AirArg_addr(base, 32768), gp(1));
    CHECK(AirInst_isValidForm(&distant) == isX86);
    VALID(I(Move, AirArg_addr(base, 32760), gp(1)));
    VALID(I(Move, AirArg_callArg(32768), gp(1)));
    CHECK(!Air_isValidFormStatic(AirOpcode_count, 0, NULL));
    INVALID(I(Move, AirArg_addr(fp(0).base, 8), gp(1)));
    INVALID(I(Move, AirArg_index(base, fp(0).base, TimesOne, 0, AirArgExtend_None), gp(1)));
    INVALID(I(Move, AirArg_index(base, index, TimesOne, 0, 255), gp(1)));
    INVALID(I(Shuffle, gp(0), gp(1), ((AirArg){ .kind = AirArg_WidthArg })));
    INVALID(I(VectorAdd, AirArg_simdInfo(7, 1), fp(0), fp(1), fp(2)));
    INVALID(I(Patch, AirArg_special(NULL)));
    INVALID(((AirInst){ .opcode = AirOpcode_count }));
    VALID(I(Move, AirArg_callArg(8), gp(1)));
    VALID(I(Lea64, locked, gp(1)));
    INVALID(I(Lea64, spill, gp(1)));
    VALID(I(Move, spill, gp(1)));
    VALID(((AirInst){ .opcode = Air_EntrySwitch }));
    INVALID(I(EntrySwitch, gp(0)));
    CHECK(Air_isValidFormOf(Air_Add32, AirArg_Tmp, AirArg_Tmp) && Air_isValidFormOf(Air_Lea64, AirArg_Addr, AirArg_Tmp) && !Air_isValidFormOf(Air_Lea64, AirArg_Stack, AirArg_Tmp));
    CHECK(Air_isValidFormStatic(Air_Jump, 0, NULL) && !Air_isValidFormOf(Air_Jump, AirArg_Tmp) && !Air_isValidFormOf(Air_Add32, AirArg_Tmp));
    CHECK(Air_isValidFormOf(Air_Add32, AirArg_Imm, AirArg_Addr) == isX86 && Air_isValidFormOf(Air_Add32, AirArg_Imm, AirArg_Stack) == isX86);
    CHECK(Air_isValidFormOf(Air_Move, AirArg_ZeroReg, AirArg_Addr) == !isX86 && Air_isValidFormOf(Air_MultiplyAdd32, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp) == !isX86);
    INVALID(I(Shuffle, gp(0), gp(1)));
    VALID(I(Shuffle, gp(0), gp(1), AirArg_widthArg(Width64), gp(1), gp(0), AirArg_widthArg(Width64)));
    INVALID(I(Shuffle, gp(0), gp(1), AirArg_widthArg(Width64), gp(2), gp(1), AirArg_widthArg(Width64)));
    INVALID(I(Shuffle, gp(0), fp(1), AirArg_widthArg(Width64)));
    INVALID(I(Shuffle, memory, AirArg_tmp(base), AirArg_widthArg(Width64)));
    INVALID(I(Shuffle, gp(1), AirArg_imm(3), AirArg_widthArg(Width64)));
    AirInst load = I(Move, gp(0), gp(1)), store = I(Move, gp(0), memory), lea = I(Lea64, memory, gp(1)), three = I(Add32, gp(0), gp(1), gp(2)), two = I(Add32, gp(0), gp(1));
    CHECK(AirInst_admitsStack(&load, 0) && AirInst_admitsStack(&load, 1) && !AirInst_admitsStack(&store, 0) && AirInst_admitsStack(&store, 1) && !AirInst_admitsStack(&lea, 0));
    CHECK(!AirInst_admitsStack(&three, 0) && AirInst_admitsStack(&two, 0) == isX86 && AirInst_admitsStack(&two, 1) == isX86);
    AirInst shuffle = I(Shuffle, gp(0), gp(1), AirArg_widthArg(Width64));
    CHECK(AirInst_admitsStack(&shuffle, 0) && AirInst_admitsStack(&shuffle, 1) && !AirInst_admitsStack(&shuffle, 2));
#if defined(__x86_64__) || defined(_M_X64)
    VALID(I(Lshift32, reg(X86_ecx), gp(1)));
    INVALID(I(Lshift32, gp(3), gp(1)));
    CHECK(!Air_isValidFormOf(Air_Lshift32, AirArg_Tmp, AirArg_Tmp) && Air_isValidFormOf(Air_Lshift32, AirArg_Imm, AirArg_Tmp));
    VALID(I(X86Div32, reg(X86_eax), reg(X86_edx), gp(1)));
    INVALID(I(X86Div32, reg(X86_edx), reg(X86_eax), gp(1)));
    VALID(I(X86UMulHigh64, gp(1), reg(X86_eax), reg(X86_edx)));
    VALID(I(AtomicStrongCAS32, reg(X86_eax), gp(1), memory));
    INVALID(I(AtomicStrongCAS32, gp(4), gp(1), memory));
    VALID(I(AtomicStrongCAS32, AirArg_statusCond(Success), reg(X86_eax), gp(1), memory, gp(2)));
    VALID(I(Move, AirArg_index(base, index, TimesEight, 1000, AirArgExtend_None), gp(1)));
    CHECK(AirInst_shouldTryAliasingDef(&three) == 2 && AirInst_shouldTryAliasingDef(&two) == UINT32_MAX);
    AirInst select = I(MoveConditionally32, AirArg_relCond(Equal), gp(0), gp(1), gp(2), gp(3), gp(4)), sum = I(AddDouble, fp(0), fp(1), fp(2)), difference = I(SubDouble, fp(0), fp(1), fp(2));
    CHECK(AirInst_shouldTryAliasingDef(&select) == 5);
    bool hasAVX = CPUFeatures_supported() & CPU_AVX;
    CHECK(AirInst_shouldTryAliasingDef(&sum) == (hasAVX ? UINT32_MAX : 2) && AirInst_isValidForm(&difference) == hasAVX);
    CPUFeatures_mask = CPU_AVX;
    CHECK(AirInst_shouldTryAliasingDef(&sum) == 2 && AirInst_isValidForm(&sum) && !AirInst_isValidForm(&difference));
    CPUFeatures_mask = 0;
#else
    VALID(I(LoadPair64, AirArg_addr(base, -512), gp(0), gp(1)));
    INVALID(I(LoadPair64, AirArg_addr(base, -520), gp(0), gp(1)));
    VALID(I(StorePair64, gp(0), gp(1), AirArg_addr(base, 504)));
    INVALID(I(StorePair64, gp(0), gp(1), AirArg_addr(base, 512)));
    VALID(I(LoadPair32, AirArg_addr(base, 252), gp(0), gp(1)));
    INVALID(I(LoadPair32, AirArg_addr(base, 256), gp(0), gp(1)));
    VALID(I(StorePair32, gp(0), gp(1), AirArg_addr(base, -256)));
    INVALID(I(StorePair32, gp(0), gp(1), AirArg_addr(base, -2)));
    VALID(I(LoadPairDouble, AirArg_addr(base, 504), fp(0), fp(1)));
    INVALID(I(LoadPairDouble, AirArg_addr(base, 4), fp(0), fp(1)));
    VALID(I(StorePairDouble, fp(0), fp(1), AirArg_addr(base, -512)));
    INVALID(I(StorePairDouble, fp(0), fp(1), AirArg_addr(base, 512)));
    VALID(I(LoadPairFloat, AirArg_addr(base, -256), fp(0), fp(1)));
    INVALID(I(LoadPairFloat, AirArg_addr(base, -260), fp(0), fp(1)));
    VALID(I(StorePairFloat, fp(0), fp(1), AirArg_addr(base, 252)));
    INVALID(I(StorePairFloat, fp(0), fp(1), AirArg_addr(base, 256)));
    INVALID(I(Move, AirArg_index(base, index, TimesEight, 1000, AirArgExtend_None), gp(1)));
    VALID(I(Move, AirArg_index(base, index, TimesEight, 0, AirArgExtend_None), gp(1)));
    INVALID(I(Move32, AirArg_index(base, index, TimesEight, 0, AirArgExtend_None), gp(1)));
#endif
    Arena_end(&arena);
}

static void testImmediates(void *a, void *b)
{
    (void)a, (void)b;
    CHECK(AirArg_isValidImmForm(0) && AirArg_isValidImmForm(4095) && AirArg_isValidImmForm(-4095) && AirArg_isValidImmForm(0xfff000) && AirArg_isValidImmForm(-0xfff000));
    CHECK(AirArg_isValidImmForm(4097) == isX86 && AirArg_isValidImmForm(INT32_MIN) == isX86 && !AirArg_isValidImmForm(INT64_C(1) << 31 | 1) && !AirArg_isValidImmForm(INT64_C(1) << 40));
    CHECK(AirArg_isValidBitImm64Form(0xff) && AirArg_isValidBitImm64Form(-2) && AirArg_isValidBitImm64Form(0x55555555) == isX86 && AirArg_isValidBitImm64Form(0x5555555555555555) == !isX86);
    CHECK(AirArg_isValidBitImmForm(0x55555555) && AirArg_isValidBitImmForm(0) == isX86 && AirArg_isValidBitImmForm(-1) == isX86 && AirArg_isValidBitImmForm(0x00ff01ff) == isX86);
    CHECK(AirArg_isValidBitImm64Form(INT64_C(0xff000000000000)) == !isX86 && !AirArg_isValidBitImm64Form(INT64_C(0x123456789abcdef)));
    CHECK(AirArg_isValidFPImm64Form(0) && AirArg_isValidFPImm64Form(-1) && AirArg_isValidFPImm64Form(0x3ff0000000000000) && !AirArg_isValidFPImm64Form(0x400921fb54442d18));
    CHECK(AirArg_isValidFPImm64Form(0x4000000000000000) && AirArg_isValidFPImm64Form(0x4008000000000000) == !isX86 && AirArg_isValidFPImm64Form(INT64_MIN));
    CHECK(AirArg_isValidFPImm64Form(INT64_C(0xff00ff00ff00ff)) == !isX86 && AirArg_isValidFPImm64Form(INT64_C(0x3f8000003f800000)) && AirArg_isValidFPImm32Form(0x3f800000));
    CHECK(AirArg_isValidFPImm32Form(0x40490fdb) == false && AirArg_isValidFPImm32Form(0x0001ffff) && AirArg_isValidFPImm128Form(0, 0) && !AirArg_isValidFPImm128Form(0, 1));
    CHECK(AirArg_isValidAddrForm(-256, Width64) && AirArg_isValidAddrForm(32760, Width64) && AirArg_isValidAddrForm(32768, Width64) == isX86 && AirArg_isValidAddrForm(-257, Width8) == isX86);
    CHECK(AirArg_isValidAddrForm(1001, Width16) == isX86 && AirArg_isValidIndexForm(TimesFour, 0, Width32) && AirArg_isValidIndexForm(TimesFour, 0, Width64) == isX86);
    CHECK(AirArg_isValidIncrementIndexForm(8) == !isX86 && !AirArg_isValidIncrementIndexForm(256));
}

typedef struct TestSpecial { AirSpecial base; RegisterSet early, late; bool isTerminal; AirArgRole role; Width width; } TestSpecial;
static void testSpecialForEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data)
{
    TestSpecial *test = (TestSpecial *)s;
    for (uint32_t n = 1; n < i->numArgs; n++)
        f(data, &AirInst_args(i)[n], n == 1 ? test->role : AirArg_LateUse, AirArg_bank(&AirInst_args(i)[n]), test->width);
}
static bool testSpecialIsValid(AirSpecial *s, AirInst *i) { (void)s; return i->numArgs > 1; }
static RegisterSet testSpecialEarly(AirSpecial *s, AirInst *i) { (void)i; return ((TestSpecial *)s)->early; }
static RegisterSet testSpecialLate(AirSpecial *s, AirInst *i) { (void)i; return ((TestSpecial *)s)->late; }
static bool testSpecialIsTerminal(AirSpecial *s, AirInst *i) { (void)i; return ((TestSpecial *)s)->isTerminal; }
static void testSpecialDump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "Test"); }
static const AirSpecialType testSpecialType = {
    .name = "Test", .forEachArg = testSpecialForEachArg, .isValid = testSpecialIsValid, .extraEarlyClobberedRegs = testSpecialEarly, .extraClobberedRegs = testSpecialLate,
    .isTerminal = testSpecialIsTerminal, .dump = testSpecialDump, .deepDump = testSpecialDump,
};

static void addClobber(void *data, AirTmp tmp, AirArgRole role, Bank bank, Width width, bool preserves64)
{
    (void)bank;
    Text *t = data;
    AirTmp_dump(tmp, addText, t);
    char text[64];
    snprintf(text, sizeof text, ":%s:%d%s ", role == AirArg_EarlyDef ? "early" : "late", 8 << width, preserves64 ? ":half" : "");
    addText(t, text);
}

static void testPatch(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = newCode(&arena);
    TestSpecial *special = Arena_allocate(&arena, sizeof *special);
    special->base.type = &testSpecialType;
    special->role = AirArg_Def;
    special->width = Width64;
    AirArg patch = AirArg_special(AirCode_addSpecial(c, &special->base));
    special->late = (RegisterSet){ RegisterSet_bit(2), RegisterSet_bit(firstFPRIndex + 3) };
    special->early = (RegisterSet){ RegisterSet_bit(1), 0 };
    VALID(I(Patch, patch, reg(1), reg(3), gp(0), fp(0)));
    INVALID(I(Patch, patch, reg(2), reg(3)));
    INVALID(I(Patch, patch, reg(1), reg(2)));
    VALID(I(Patch, patch, reg(firstFPRIndex + 3)));
    special->width = Width128;
    INVALID(I(Patch, patch, reg(firstFPRIndex + 3)));
    special->width = Width64;
    special->role = AirArg_UseDef;
    INVALID(I(Patch, patch, reg(1)));
    INVALID(I(Patch, patch, reg(2)));
    VALID(I(Patch, patch, reg(3)));
    special->role = AirArg_Def;
    INVALID(I(Patch, patch));
    INVALID(I(Patch, gp(0), gp(1)));
    AirInst inst = I(Patch, patch, gp(0), gp(1), gp(2), gp(3)), copy = AirInst_clone(c, &inst);
    CHECK(copy.args != inst.args && !memcmp(copy.args, inst.args, 5 * sizeof(AirArg)));
    ROLES(inst, "U:G:64 D:G:64 LU:G:64 LU:G:64 LU:G:64");
    CHECK(AirInst_paddingSummary(&inst).hasEarlyDef && AirInst_paddingSummary(&inst).hasLateUseOrDef && !AirInst_isTerminal(&inst) && AirInst_hasNonArgEffects(&inst));
    Text text = { 0 };
    addText(&text, "");
    AirInst_forEachTmpDefWithExtraClobberedRegs(&inst, &copy, addClobber, &text);
    CHECK(!strcmp(text.data, isX86 ? "%tmp0:late:64 %rdx:late:64 %xmm3:late:128:half %rcx:early:64 " : "%tmp0:late:64 %x2:late:64 %q3:late:128:half %x1:early:64 "));
    Roles uses = { "" };
    AirInst_forEachTmpUse(&inst, &copy, addTmpRole, &uses);
    CHECK(!strcmp(uses.text, "LU:G:64 LU:G:64 LU:G:64"));
    free(text.data);
    Arena_end(&arena);
}

static void testCode(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = newCode(&arena);
    if (isX86) {
        static const Reg general[] = { 0, 1, 2, 6, 7, 8, 9, 10, 11, 3, 12, 13, 14, 15 };
        CHECK(c->regsInPriorityOrder[GP].size == 14 && !memcmp(c->regsInPriorityOrder[GP].data, general, sizeof general) && c->regsInPriorityOrder[FP].size == 16);
    }
    CHECK(c->regsInPriorityOrder[FP].data[0] == 32 && c->optLevel == 2 && !strcmp(c->lastPhaseName, "initial"));
    uint32_t size = c->regsInPriorityOrder[GP].size;
    AirCode_pinRegister(c, 1);
    CHECK(c->regsInPriorityOrder[GP].size == size - 1 && c->regsInPriorityOrder[GP].data[1] == 2 && !(c->mutableRegs.bits & 2) && (c->pinnedRegs.bits & 2));
    CHECK(c->pinnedRegs.bits == (RegisterSet_bit(1) | RegisterSet_bit(callFrameRegister)));

    RegisterAtOffsetList *saved = Arena_allocate(&arena, sizeof *saved + sizeof *saved->registers);
    saved->count = 1;
    saved->registers[0] = (RegisterAtOffset){ .reg = firstFPRIndex, .width = Width128 };
    AirCode_setCalleeSaveRegisterAtOffsetList(c, saved, NULL);
    CHECK(c->calleeSaveRegisters.upper == RegisterSet_bit(firstFPRIndex));
    saved->registers[0] = (RegisterAtOffset){ .reg = 1, .width = Width64 };
    AirCode_setCalleeSaveRegisterAtOffsetList(c, saved, NULL);
    CHECK(!c->calleeSaveRegisters.upper && c->calleeSaveRegisters.bits == RegisterSet_bit(1));

    AirBasicBlock *blocks[6];
    for (int i = 0; i < 6; i++)
        blocks[i] = AirCode_addBlock(c, i + 1);
#define TO(n) (AirFrequentedBlock){ blocks[n], FrequencyClass_Normal }
    AirBasicBlock_setSuccessors(blocks[0], TO(1), TO(1));
    AirBasicBlock_setSuccessors(blocks[1], TO(3), TO(1));
    AirBasicBlock_setSuccessor(blocks[2], TO(3));
    AirCode_resetReachability(c);
    CHECK(!c->blocks.data[2] && !c->blocks.data[4] && !c->blocks.data[5] && blocks[1]->predecessors.size == 2 && blocks[3]->predecessors.size == 1);
    CHECK(AirCode_findNextBlock(c, blocks[1]) == blocks[3] && !AirCode_findNextBlock(c, blocks[3]) && AirCode_isEntrypoint(c, blocks[0]) && !AirCode_isEntrypoint(c, blocks[1]));
    CFG cfg = AirCode_cfg(c);
    const uint32_t *list;
    CHECK(cfg.numNodes(cfg.graph) == 6 && !cfg.isThere(cfg.graph, 2) && cfg.successors(cfg.graph, 1, &list) == 2 && list[0] == 3 && list[1] == 1);
    Dominators *dom = Dominators_new(&arena, &cfg);
    CHECK(Dominators_idom(dom, 1) == 0 && Dominators_idom(dom, 3) == 1);
    CHECK(Dominators_idom(dom, 2) == NoNode && Dominators_strictlyDominates(dom, 0, 3));
    CHECK(AirBasicBlock_replacePredecessor(blocks[3], blocks[1], blocks[0]) && blocks[3]->predecessors.data[0] == blocks[0] && !AirBasicBlock_addPredecessor(blocks[3], blocks[0]));

    AirStackSlot *first = AirCode_addStackSlot(c, 8, StackSlotKind_Spill), *second = AirCode_addStackSlot(c, 40, StackSlotKind_Locked);
    AirCode_removeStackSlot(c, first);
    CHECK(AirCode_addStackSlot(c, 4, StackSlotKind_Spill)->index == 0 && second->index == 1 && AirStackSlot_alignment(second) == 16);
    AirCode_setFrameSize(c, 32);
    c->stackIsAllocated = true;
    AirStackSlot *late = AirCode_addStackSlot(c, 4, StackSlotKind_Spill);
    CHECK(late->offsetFromFP == -36 && c->frameSize == 48);
    AirCode_requestCallArgAreaSizeInBytes(c, 40);
    AirCode_requestCallArgAreaSizeInBytes(c, 8);
    CHECK(c->callArgAreaSize == 48);
    AirCode_addFastTmp(c, AirTmp_gpTmpForIndex(3));
    CHECK(AirCode_isFastTmp(c, AirTmp_gpTmpForIndex(3)) && !AirCode_isFastTmp(c, AirTmp_fpTmpForIndex(3)) && !AirCode_isFastTmp(c, AirTmp_gpTmpForIndex(4)));

    AirInsertionSet set = { .code = c };
    for (int i = 0; i < 3; i++)
        AirBasicBlock_append(blocks[3], I(Move, AirArg_imm(i * 10), gp(0)));
    static const struct { uint32_t index, phase; int64_t value; } wanted[] = { { 2, 0, 19 }, { 0, 1, -1 }, { 0, 0, -2 }, { 3, 0, 21 }, { 0, 1, -3 }, { 3, 0, 22 } };
    for (int i = 0; i < 6; i++)
        AirInsertionSet_insertInst(&set, wanted[i].index, wanted[i].phase, I(Move, AirArg_imm(wanted[i].value), gp(0)));
    AirInsertionSet_execute(&set, blocks[3]);
    static const int64_t expected[] = { -2, -1, -3, 0, 10, 19, 20, 21, 22 };
    CHECK(blocks[3]->insts.size == 9 && !set.insertions.size);
    for (int i = 0; i < 9; i++)
        CHECK(blocks[3]->insts.data[i].inlined[0].value == expected[i]);
    AirCode_setNumEntrypoints(c, 1);
    AirCode_setEntrypoints(c, 1, &TO(3));
    AirCode_resetReachability(c);
    CHECK(c->blocks.data[0] == blocks[3] && !blocks[3]->index && !c->blocks.data[1] && !c->blocks.data[3]);
    CHECK(c->entrypoints.data[0].block == blocks[3]);
    AirBasicBlock *exitBlock = AirCode_addBlock(c, 1);
    AirBasicBlock_setSuccessor(blocks[3], (AirFrequentedBlock){ exitBlock, FrequencyClass_Normal });
    AirCode_resetReachability(c);
    cfg = AirCode_cfg(c);
    dom = Dominators_new(&arena, &cfg);
    CHECK(Dominators_idom(dom, exitBlock->index) == 0);
    Arena_end(&arena);
}

static AirCode *smallCode(Arena *arena)
{
    AirCode *c = newCode(arena);
    AirBasicBlock *first = AirCode_addBlock(c, 1), *second = AirCode_addBlock(c, 0.5);
    AirBasicBlock_append(first, I(Move, AirArg_imm(1), gp(0)));
    AirBasicBlock_append(first, (AirInst){ .opcode = Air_Jump });
    AirBasicBlock_setSuccessor(first, (AirFrequentedBlock){ second, FrequencyClass_Rare });
    AirBasicBlock_append(second, I(Move, gp(0), reg(returnValueGPR)));
    AirBasicBlock_append(second, I(Ret64, reg(returnValueGPR)));
    AirCode_resetReachability(c);
    c->numGPTmps = 1;
    return c;
}

static void breakCode(AirCode *c, int mistake)
{
    AirBasicBlock *first = c->blocks.data[0], *second = c->blocks.data[1];
    Arena *other = c->arena;
    AirStackSlot *foreign = Arena_allocate(other, sizeof *foreign);
    foreign->byteSize = 8;
    switch (mistake) {
    case 1: Vector_removeLast(&first->insts); return;
    case 2: first->insts.data[0] = (AirInst){ .opcode = Air_Jump }; return;
    case 3: first->insts.data[0] = I(Add32, gp(0), AirArg_imm(1), gp(0)); return;
    case 4: first->insts.data[0] = I(Move, AirArg_stack(foreign, 0), gp(0)); return;
    case 5: AirBasicBlock_addPredecessor(first, second); return;
    case 6: Vector_append(c->arena, &second->predecessors, first); return;
    case 7: c->blocks.data[1] = NULL; return;
    case 8: first->insts.data[1] = (AirInst){ .opcode = Air_EntrySwitch }; c->proc->numEntrypoints = 2; return;
    case 9: first->insts.data[0] = I(Shuffle, gp(0), gp(1), AirArg_widthArg(Width64)); first->insts.data[0].effects = 1; return;
    case 10: first->insts.data[0] = I(Patch, AirArg_special(NULL)); return;
    case 11: first->insts.data[0] = I(Move, AirArg_stack(NULL, 0), gp(0)); return;
    case 12: first->insts.data[0] = I(Shuffle, gp(0), gp(1), ((AirArg){ .kind = AirArg_WidthArg })); return;
    case 13: first->insts.data[0] = I(VectorAdd, AirArg_simdInfo(255, 255), fp(1), fp(2), fp(3)); return;
    case 14: first->insts.data[0] = I(ExtractRegister64, gp(0), gp(1), AirArg_imm(-1), gp(2)); return;
    }
    abort();
}

static void testValidator(void *a, void *b)
{
    (void)b;
    int mistake = (int)(intptr_t)a;
    Arena arena;
    AirCode *c = smallCode(&arena);
    Air_validate(c, NULL);
    if (mistake) {
        FILE *diagnostics = tmpfile();
        CHECK(diagnostics);
        fflush(NULL);
        pid_t child = fork();
        CHECK(child >= 0);
        if (!child) {
            if (dup2(fileno(diagnostics), STDERR_FILENO) < 0)
                _exit(3);
            breakCode(c, mistake);
            Air_validate(c, NULL);
            _exit(0);
        }
        int status;
        CHECK(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
        rewind(diagnostics);
        char message[2048] = { 0 };
        CHECK(fread(message, 1, sizeof message - 1, diagnostics) > 0);
        CHECK(strstr(message, "AIR VALIDATION FAILURE: "));
        fclose(diagnostics);
    }
    Arena_end(&arena);
}

static void testDump(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    AirCode *c = smallCode(&arena);
    AirBasicBlock *second = c->blocks.data[1];
    AirArg slot = AirArg_stack(AirCode_addStackSlot(c, 8, StackSlotKind_Spill), 4);
    AirInst effects = I(Move32, AirArg_index(AirTmp_gpTmpForIndex(1), AirTmp_gpTmpForIndex(2), TimesFour, -8, AirArgExtend_SExt32), slot);
    effects.effects = 1;
    AirInst more[] = {
        effects, I(MoveDouble, AirArg_fpImm64(0x3ff0000000000000), fp(1)), I(Move, AirArg_callArg(16), AirArg_preIndex(AirTmp_gpTmpForIndex(1), 8)),
        I(Shuffle, AirArg_imm(-3), gp(1), AirArg_widthArg(Width32)), I(VectorAdd, AirArg_simdInfo(2, 1), fp(1), fp(2), fp(3)), I(MoveVector, AirArg_fpImm128(1, 2), fp(0)),
        I(BranchDouble, AirArg_doubleCond(DoubleLessThanOrUnordered), fp(0), fp(1)), I(Test32, AirArg_resCond(PositiveOrZero), AirArg_simpleAddr(AirTmp_gpTmpForIndex(0)), AirArg_zeroReg(), gp(1)),
    };
    for (size_t i = 0; i < sizeof more / sizeof *more; i++)
        AirBasicBlock_append(second, more[i]);
    static const char expected[] =
        "b3  BB#0: ; frequency = 1.000000\nb3      Move $1, %tmp0\nb3      Jump \nb3    Successors: Rare:#1\n"
        "b3  BB#1: ; frequency = 0.500000\nb3    Predecessors: #0\n"
#if defined(__x86_64__) || defined(_M_X64)
        "b3      Move %tmp0, %rax\nb3      Ret64 %rax\n"
#else
        "b3      Move %tmp0, %x0\nb3      Ret64 %x0\n"
#endif
        "b3      Move32<Effects> -8(%tmp1,%tmp2,SExt32,4), 4(spill0)\nb3      MoveDouble $0x3ff0000000000000, %ftmp1\nb3      Move 16(callArg), (%tmp1,Pre($8))\n"
        "b3      Shuffle $-3, %tmp1, 32\nb3      VectorAdd { i16x8, SignMode::Signed }, %ftmp1, %ftmp2, %ftmp3\n"
        "b3      MoveVector { 0x00000001, 0x00000000, 0x00000002, 0x00000000 }, %ftmp0\nb3      BranchDouble DoubleLessThanOrUnordered, %ftmp0, %ftmp1\n"
        "b3      Test32 PositiveOrZero, (%tmp0), %xzr, %tmp1\n"
        "Air Stack slots:\nAir     spill0: byteSize = 8, offsetFromFP = 0, kind = Spill\n";
    Text text = { 0 }, again = { 0 };
    AirCode_dump(c, addText, &text);
    if (strcmp(text.data, expected))
        fprintf(stderr, "%s", text.data);
    CHECK(!strcmp(text.data, expected));
    const char *at = text.data, *error = NULL;
    AirCode *read = AirReader_read(&arena, &at, &error);
    CHECK(read && !*at && read->proc->usesSIMD);
    AirCode_dump(read, addText, &again);
    CHECK(!strcmp(again.data, expected));
    free(text.data);
    free(again.data);
    Arena_end(&arena);
}

static void testReaderMetadata(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    const char *error = NULL;
    const char *bad[] = {
        "b3  BB#0: ; frequency = 1.000000\nAir Callee saves: %tmp33 at -8\n",
        "b3  BB#0: ; frequency = 1.000000\nAir Callee saves: %xmm128 at -8\n",
        "b3  BB", "b3  BB#4294967296: ; frequency = 1.000000\n",
        "b3  BB#0: ; frequency = 1.000000\nb3  BB#0: ; frequency = 1.000000\n",
        "b3  BB#0: ; frequency = 1.000000\nAir Specials:\nAir     &Test1: Test\n"
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        const char *at = bad[i];
        error = NULL;
        CHECK(!AirReader_read(&arena, &at, &error) && error && at >= bad[i] && at <= bad[i] + strlen(bad[i]));
    }
    const char *examples[] = {
        "Air Entrypoints: #0, #1\nb3  BB#0: ; frequency = 1.000000\nb3      RetVoid \nb3  BB#1: ; frequency = 1.000000\nb3      RetVoid \n",
        "b3  BB#0: ; frequency = 1.000000\nb3      EntrySwitch \nb3    Successors: #1, #2\n"
        "b3  BB#1: ; frequency = 1.000000\nb3    Predecessors: #0\nb3      RetVoid \n"
        "b3  BB#2: ; frequency = 1.000000\nb3    Predecessors: #0\nb3      RetVoid \n"
    };
    for (size_t i = 0; i < sizeof examples / sizeof *examples; ++i) {
        const char *at = examples[i];
        AirCode *c = AirReader_read(&arena, &at, &error);
        CHECK(c && !*at && c->proc->numEntrypoints == 2 && c->prologues.size == 2);
        Air_validate(c, NULL);
    }
    Arena_end(&arena);
}

static void readDump(const char *path)
{
    FILE *file = fopen(path, "r");
    CHECK(file);
    Text whole = { 0 };
    char piece[4096];
    while (fgets(piece, sizeof piece, file)) {
        if (whole.size && whole.data[whole.size - 1] != '\n') {
            addText(&whole, piece);
            continue;
        }
        if (!strncmp(piece, "Air", 3) || !strncmp(piece, "b3  ", 4))
            addText(&whole, piece);
    }
    fclose(file);
    CHECK(whole.size);
    const char *at = whole.data, *error = NULL;
    char after[64], before[64];
    uint32_t codes = 0, insts = 0, invalid = 0, validated = 0;
    while (AirReader_nextPhase(&at, after, before, sizeof after)) {
        Arena arena;
        Arena_begin(&arena);
        const char *begin = at;
        AirCode *c = AirReader_read(&arena, &at, &error);
        if (!c)
            fprintf(stderr, "wanted %s: %.*s\n", error, (int)strcspn(at, "\n"), at);
        CHECK(c);
        Text text = { 0 };
        AirCode_dump(c, addText, &text);
        if (text.size != (size_t)(at - begin) || memcmp(text.data, begin, text.size)) {
            size_t n = 0;
            while (n < text.size && text.data[n] == begin[n])
                n++;
            while (n && begin[n - 1] != '\n')
                n--;
            fprintf(stderr, "after %s: read  %.*s\nafter %s: wrote %.*s\n", after, (int)strcspn(begin + n, "\n"), begin + n, after, (int)strcspn(text.data + n, "\n"), text.data + n);
            CHECK(!"the same text");
        }
        bool hasSpecial = false;
        AirCode_forEachBlock(c, block) {
            Vector_for(&block->insts, i) {
                AirInst *inst = &block->insts.data[i];
                insts++;
                hasSpecial |= inst->opcode == Air_Patch || inst->opcode == Air_ColdCCall;
                if (inst->opcode == Air_Patch || inst->opcode == Air_ColdCCall || AirInst_isValidForm(inst))
                    continue;
                Text one = { 0 };
                AirInst_dump(inst, addText, &one);
                fprintf(stderr, "after %s: not valid: %s\n", after, one.data);
                free(one.data);
                invalid++;
            }
        }
        if (!hasSpecial && !invalid) {
            Air_validate(c, NULL);
            validated++;
        }
        free(text.data);
        Arena_end(&arena);
        codes++;
    }
    free(whole.data);
    fprintf(stderr, "%u codes with %u instructions, %u of them validated\n", codes, insts, validated);
    CHECK(codes >= 4 && !invalid);
}

static void testReader(void *a, void *b)
{
    (void)b;
    if (!isX86)
        return;
    if (a) {
        readDump(a);
        return;
    }
    char path[1024];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof path, "%.*sair/sum.txt", slash ? (int)(slash + 1 - __FILE__) : 0, __FILE__);
    readDump(path);
}

static void addAll(void)
{
    Test_add("emission", testEmission, NULL, NULL);
    Test_add("roles", testRoles, NULL, NULL);
    Test_add("forms", testForms, NULL, NULL);
    Test_add("immediates", testImmediates, NULL, NULL);
    Test_add("patch", testPatch, NULL, NULL);
    Test_add("code", testCode, NULL, NULL);
    for (intptr_t mistake = 0; mistake <= (isX86 ? 13 : 14); mistake++)
        Test_add("validator", testValidator, (void *)mistake, NULL);
    Test_add("dump", testDump, NULL, NULL);
    Test_add("reader metadata", testReaderMetadata, NULL, NULL);
    Test_add("reader", testReader, NULL, NULL);
    if (getenv("LOKMA_AIR_DUMP"))
        Test_add("whole dump", testReader, getenv("LOKMA_AIR_DUMP"), NULL);
}

int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
