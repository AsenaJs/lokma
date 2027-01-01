/// JavaScriptCore: the `dump` and `deepDump` of b3/air/AirCode.cpp, AirBasicBlock.cpp, AirInst.cpp, AirKind.cpp, AirArg.cpp, AirTmp.cpp, AirStackSlot.cpp, AirSpecial.cpp, B3GenericFrequentedBlock.h,
/// jit/RegisterAtOffset.cpp, jit/SIMDInfo.cpp (BSD, two clauses). The text is the one that the stock `bun` prints with BUN_JSC_dumpAirGraphAtEachPhase=1, written anew in C.
/// Blocks and instructions stand there behind "b3  ", the rest behind "Air ". tests/jsc/AirReader.c reads it back.
#include <stdarg.h>
#include "AirInternal.h"

static const char *const opcodeNames[AirOpcode_count] = {
#define AIR_OPCODE(name, attributes) #name,
#include "opcodes.def"
#undef AIR_OPCODE
};

const char *AirOpcode_name(AirOpcode opcode) { return opcode < AirOpcode_count ? opcodeNames[opcode] : "<invalid>"; }

void AirPrinter_put(const AirPrinter *out, const char *text) { out->print(out->data, text); }

void AirPrinter_format(const AirPrinter *out, const char *format, ...)
{
    char text[256];
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    Air_check(length >= 0 && (size_t)length < sizeof text, "a piece of the dump is too long");
    AirPrinter_put(out, text);
}

static void putReg(const AirPrinter *out, Reg reg)
{
#if defined(__x86_64__) || defined(_M_X64)
    static const char *const names[] = { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15" };
    if (reg < 16)
        AirPrinter_format(out, "%%%s", names[reg]);
    else
        AirPrinter_format(out, "%%xmm%d", reg - firstFPRIndex);
#else
    static const char *const names[] = { "fp", "lr", "sp" };
    if (reg < callFrameRegister)
        AirPrinter_format(out, "%%x%d", reg);
    else if (reg < firstFPRIndex)
        AirPrinter_format(out, "%%%s", names[reg - callFrameRegister]);
    else
        AirPrinter_format(out, "%%q%d", reg - firstFPRIndex);
#endif
}

static void putTmp(const AirPrinter *out, AirTmp tmp)
{
    if (!tmp)
        AirPrinter_put(out, "<none>");
    else if (AirTmp_isReg(tmp))
        putReg(out, AirTmp_reg(tmp));
    else
        AirPrinter_format(out, AirTmp_isGP(tmp) ? "%%tmp%u" : "%%ftmp%u", AirTmp_absoluteIndex(tmp) - AirTmp_registers);
}

static void putSlot(const AirPrinter *out, const AirStackSlot *slot) { AirPrinter_format(out, AirStackSlot_isSpill(slot) ? "spill%u" : "stack%u", slot->index); }

static void putSpecial(const AirPrinter *out, const AirSpecial *special)
{
    AirPrinter_put(out, "&");
    special->type->dump(special, out->print, out->data);
    AirPrinter_format(out, "%u", special->index);
}

static void putOffset(const AirPrinter *out, int32_t offset)
{
    if (offset)
        AirPrinter_format(out, "%d", offset);
}

static void putArg(const AirPrinter *out, const AirArg *a)
{
    static const char *const relations[] = { "Equal", "NotEqual", "Above", "AboveOrEqual", "Below", "BelowOrEqual", "GreaterThan", "GreaterThanOrEqual", "LessThan", "LessThanOrEqual" };
    static const char *const results[] = { "Carry", "Overflow", "Signed", "PositiveOrZero", "Zero", "NonZero" };
    static const char *const doubles[] = {
        "DoubleEqualAndOrdered", "DoubleNotEqualAndOrdered", "DoubleGreaterThanAndOrdered", "DoubleGreaterThanOrEqualAndOrdered", "DoubleLessThanAndOrdered",
        "DoubleLessThanOrEqualAndOrdered", "DoubleEqualOrUnordered", "DoubleNotEqualOrUnordered", "DoubleGreaterThanOrUnordered", "DoubleGreaterThanOrEqualOrUnordered",
        "DoubleLessThanOrUnordered", "DoubleLessThanOrEqualOrUnordered",
    };
    static const char *const lanes[] = { "v128", "i8x16", "i16x8", "i32x4", "i64x2", "f32x4", "f64x2" };
    static const char *const signModes[] = { "None", "Signed", "Unsigned" };
    static const char *const extends[] = { "ZExt32", "SExt32" };
    if (a->kind > AirArg_SIMDInfo || (a->kind == AirArg_Stack && !a->slot)
        || (a->kind == AirArg_Index && (a->extend > AirArgExtend_None || a->scale > TimesEight))
        || (a->kind >= AirArg_RelCond && !AirArg_isValidForm(a))) {
        AirPrinter_put(out, "<invalid>");
        return;
    }
    switch ((AirArgKind)a->kind) {
    case AirArg_Invalid:
        AirPrinter_put(out, "<invalid>");
        return;
    case AirArg_Tmp:
        putTmp(out, a->base);
        return;
    case AirArg_Imm: case AirArg_BitImm: case AirArg_FPImm32:
        AirPrinter_format(out, "$%lld", (long long)a->value);
        return;
    case AirArg_BigImm: case AirArg_BitImm64: case AirArg_FPImm64:
        AirPrinter_format(out, "$0x%llx", (unsigned long long)a->value);
        return;
    case AirArg_FPImm128:
        AirPrinter_format(out, "{ 0x%08x, 0x%08x, 0x%08x, 0x%08x }", (uint32_t)a->lower, (uint32_t)(a->lower >> 32), (uint32_t)a->upper, (uint32_t)(a->upper >> 32));
        return;
    case AirArg_ZeroReg:
        AirPrinter_put(out, "%xzr");
        return;
    case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr:
        putOffset(out, a->offset);
        AirPrinter_put(out, "(");
        putTmp(out, a->base);
        AirPrinter_put(out, ")");
        return;
    case AirArg_Index:
        putOffset(out, a->offset);
        AirPrinter_put(out, "(");
        putTmp(out, a->base);
        AirPrinter_put(out, ",");
        putTmp(out, a->index);
        if (a->extend != AirArgExtend_None)
            AirPrinter_format(out, ",%s", extends[a->extend]);
        if (a->scale)
            AirPrinter_format(out, ",%u", 1u << a->scale);
        AirPrinter_put(out, ")");
        return;
    case AirArg_PreIndex: case AirArg_PostIndex:
        AirPrinter_put(out, "(");
        putTmp(out, a->base);
        AirPrinter_format(out, ",%s($%d))", a->kind == AirArg_PreIndex ? "Pre" : "Post", a->offset);
        return;
    case AirArg_Stack:
        putOffset(out, a->offset);
        AirPrinter_put(out, "(");
        putSlot(out, a->slot);
        AirPrinter_put(out, ")");
        return;
    case AirArg_CallArg:
        putOffset(out, a->offset);
        AirPrinter_put(out, "(callArg)");
        return;
    case AirArg_RelCond:
        AirPrinter_put(out, relations[a->condition]);
        return;
    case AirArg_ResCond:
        AirPrinter_put(out, results[a->condition]);
        return;
    case AirArg_DoubleCond:
        AirPrinter_put(out, doubles[a->condition]);
        return;
    case AirArg_StatusCond:
        AirPrinter_put(out, a->condition == Success ? "Success" : "Failure");
        return;
    case AirArg_Special:
        putSpecial(out, a->special);
        return;
    case AirArg_WidthArg:
        AirPrinter_format(out, "%d", 8 << AirArg_width(a));
        return;
    case AirArg_SIMDInfo:
        AirPrinter_format(out, "{ %s, SignMode::%s }", lanes[a->scale], signModes[a->condition]);
        return;
    }
    Air_unreachable("no such kind of operand");
}

static void putInst(const AirPrinter *out, const AirInst *i)
{
    AirPrinter_format(out, "%s%s ", AirOpcode_name((AirOpcode)i->opcode), i->effects ? "<Effects>" : "");
    const AirArg *args = AirInst_args((AirInst *)i);
    for (uint32_t n = 0; n < i->numArgs; n++) {
        if (n)
            AirPrinter_put(out, ", ");
        putArg(out, &args[n]);
    }
}

static void putFrequentedBlock(const AirPrinter *out, uint32_t n, AirFrequentedBlock to)
{
    if (!to.block) {
        AirPrinter_put(out, "<invalid>");
        return;
    }
    AirPrinter_format(out, "%s%s#%u", n ? ", " : "", to.frequency == FrequencyClass_Rare ? "Rare:" : "", to.block->index);
}

void AirBasicBlock_dumpHeader(const AirPrinter *out, const AirBasicBlock *b)
{
    AirPrinter_format(out, "b3  BB#%u: ; frequency = %f\n", b->index, b->frequency);
    if (b->predecessors.size) {
        AirPrinter_put(out, "b3    Predecessors: ");
        Vector_for(&b->predecessors, i)
            AirPrinter_format(out, "%s#%u", i ? ", " : "", b->predecessors.data[i]->index);
        AirPrinter_put(out, "\n");
    }
}

void AirBasicBlock_dumpFooter(const AirPrinter *out, const AirBasicBlock *b)
{
    if (b->successors.size) {
        AirPrinter_put(out, "b3    Successors: ");
        Vector_for(&b->successors, i)
            putFrequentedBlock(out, i, b->successors.data[i]);
        AirPrinter_put(out, "\n");
    }
}

static void putBlock(const AirPrinter *out, const AirBasicBlock *b)
{
    AirBasicBlock_dumpHeader(out, b);
    Vector_for(&b->insts, i) {
        AirPrinter_put(out, "b3      ");
        putInst(out, &b->insts.data[i]);
        AirPrinter_put(out, "\n");
    }
    AirBasicBlock_dumpFooter(out, b);
}

void AirTmp_dump(AirTmp tmp, void (*print)(void *, const char *), void *data) { putTmp(&(AirPrinter){ print, data }, tmp); }
void AirArg_dump(const AirArg *a, void (*print)(void *, const char *), void *data) { putArg(&(AirPrinter){ print, data }, a); }
void AirInst_dump(const AirInst *i, void (*print)(void *, const char *), void *data) { putInst(&(AirPrinter){ print, data }, i); }
void AirBasicBlock_deepDump(const AirBasicBlock *b, void (*print)(void *, const char *), void *data) { putBlock(&(AirPrinter){ print, data }, b); }

void AirCode_dump(const AirCode *c, void (*print)(void *, const char *), void *data)
{
    const AirPrinter printer = { print, data }, *out = &printer;
    if (c->entrypoints.size) {
        AirPrinter_put(out, "Air Entrypoints: ");
        Vector_for(&c->entrypoints, i)
            putFrequentedBlock(out, i, c->entrypoints.data[i]);
        AirPrinter_put(out, "\n");
    }
    AirCode_forEachBlock(c, block)
        putBlock(out, block);
    bool hasTitle = false;
    Vector_for(&c->stackSlots, i) {
        const AirStackSlot *slot = c->stackSlots.data[i];
        if (!slot)
            continue;
        AirPrinter_put(out, hasTitle ? "Air     " : "Air Stack slots:\nAir     ");
        hasTitle = true;
        putSlot(out, slot);
        AirPrinter_format(out, ": byteSize = %u, offsetFromFP = %d, kind = %s\n", slot->byteSize, slot->offsetFromFP, AirStackSlot_isSpill(slot) ? "Spill" : "Locked");
    }
    if (c->specials.size)
        AirPrinter_put(out, "Air Specials:\n");
    Vector_for(&c->specials, i) {
        const AirSpecial *special = c->specials.data[i];
        AirPrinter_put(out, "Air     ");
        if (!special || !special->type) {
            AirPrinter_put(out, "<invalid>\n");
            continue;
        }
        putSpecial(out, special);
        AirPrinter_put(out, ": ");
        special->type->deepDump(special, print, data);
        AirPrinter_put(out, "\n");
    }
    if (c->frameSize || c->stackIsAllocated)
        AirPrinter_format(out, "Air Frame size: %u%s\n", c->frameSize, c->stackIsAllocated ? " (Allocated)" : "");
    if (c->callArgAreaSize)
        AirPrinter_format(out, "Air Call arg area size: %u\n", c->callArgAreaSize);
    const RegisterAtOffsetList *saved = AirCode_calleeSaveRegisterAtOffsetList(c);
    for (uint32_t i = 0; i < saved->count; i++) {
        AirPrinter_put(out, i ? ", " : "Air Callee saves: ");
        putReg(out, saved->registers[i].reg);
        AirPrinter_format(out, " at %d%s", saved->registers[i].offset, i + 1 == saved->count ? "\n" : "");
    }
}
