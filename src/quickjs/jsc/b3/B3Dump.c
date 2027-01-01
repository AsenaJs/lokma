/// JavaScriptCore: the `dump`, `deepDump` and `dumpMeta` of b3/B3Procedure.cpp, B3BasicBlock.cpp, B3Value.cpp, B3*Value.cpp, B3Kind.cpp, B3Effects.cpp, B3ValueRep.cpp, wtf/Range.h (BSD, two clauses).
/// The text is the one that the stock `bun` prints with BUN_JSC_dumpB3GraphAtEachPhase=1, written anew in C. tests/jsc/B3Reader.c reads it back.
#include <stdarg.h>
#include "B3Internal.h"

#define TIER_NAME "b3  "

static const char *const opcodeNames[B3_NumOpcodes] = {
    [B3_Nop] = "Nop", [B3_Identity] = "Identity", [B3_Opaque] = "Opaque", [B3_Const32] = "Const32", [B3_Const64] = "Const64",
    [B3_ConstDouble] = "ConstDouble", [B3_ConstFloat] = "ConstFloat", [B3_Const128] = "Const128", [B3_BottomTuple] = "BottomTuple", [B3_Set] = "Set",
    [B3_Get] = "Get", [B3_SlotBase] = "SlotBase", [B3_ArgumentReg] = "ArgumentReg", [B3_FramePointer] = "FramePointer", [B3_Add] = "Add",
    [B3_Sub] = "Sub", [B3_Mul] = "Mul", [B3_Div] = "Div", [B3_UDiv] = "UDiv", [B3_Mod] = "Mod", [B3_UMod] = "UMod", [B3_MulHigh] = "MulHigh",
    [B3_UMulHigh] = "UMulHigh", [B3_Neg] = "Neg", [B3_BitAnd] = "BitAnd", [B3_BitOr] = "BitOr", [B3_BitXor] = "BitXor", [B3_Shl] = "Shl",
    [B3_SShr] = "SShr", [B3_ZShr] = "ZShr", [B3_RotR] = "RotR", [B3_RotL] = "RotL", [B3_Clz] = "Clz", [B3_Abs] = "Abs", [B3_Ceil] = "Ceil",
    [B3_Floor] = "Floor", [B3_FTrunc] = "FTrunc", [B3_Sqrt] = "Sqrt", [B3_FMax] = "FMax", [B3_FMin] = "FMin", [B3_BitwiseCast] = "BitwiseCast",
    [B3_SExt8] = "SExt8", [B3_SExt16] = "SExt16", [B3_SExt8To64] = "SExt8To64", [B3_SExt16To64] = "SExt16To64", [B3_SExt32] = "SExt32",
    [B3_ZExt32] = "ZExt32", [B3_Trunc] = "Trunc", [B3_IToD] = "IToD", [B3_IToF] = "IToF", [B3_FloatToDouble] = "FloatToDouble",
    [B3_DoubleToFloat] = "DoubleToFloat", [B3_PurifyNaN] = "PurifyNaN", [B3_Equal] = "Equal", [B3_NotEqual] = "NotEqual", [B3_LessThan] = "LessThan",
    [B3_GreaterThan] = "GreaterThan", [B3_LessEqual] = "LessEqual", [B3_GreaterEqual] = "GreaterEqual", [B3_Above] = "Above", [B3_Below] = "Below",
    [B3_AboveEqual] = "AboveEqual", [B3_BelowEqual] = "BelowEqual", [B3_EqualOrUnordered] = "EqualOrUnordered", [B3_Select] = "Select",
    [B3_Load8Z] = "Load8Z", [B3_Load8S] = "Load8S", [B3_Load16Z] = "Load16Z", [B3_Load16S] = "Load16S", [B3_Load] = "Load", [B3_Store8] = "Store8",
    [B3_Store16] = "Store16", [B3_Store] = "Store", [B3_AtomicWeakCAS] = "AtomicWeakCAS", [B3_AtomicStrongCAS] = "AtomicStrongCAS",
    [B3_AtomicXchgAdd] = "AtomicXchgAdd", [B3_AtomicXchgAnd] = "AtomicXchgAnd", [B3_AtomicXchgOr] = "AtomicXchgOr",
    [B3_AtomicXchgSub] = "AtomicXchgSub", [B3_AtomicXchgXor] = "AtomicXchgXor", [B3_AtomicXchg] = "AtomicXchg", [B3_Depend] = "Depend",
    [B3_WasmAddress] = "WasmAddress", [B3_MemoryMove] = "MemoryMove", [B3_MemoryFill8] = "MemoryFill8", [B3_MemoryFill16] = "MemoryFill16",
    [B3_MemoryFill32] = "MemoryFill32", [B3_MemoryFill64] = "MemoryFill64", [B3_MemoryFill128] = "MemoryFill128", [B3_Fence] = "Fence",
    [B3_CCall] = "CCall", [B3_Patchpoint] = "Patchpoint", [B3_Extract] = "Extract", [B3_CheckAdd] = "CheckAdd", [B3_CheckSub] = "CheckSub",
    [B3_CheckMul] = "CheckMul", [B3_Check] = "Check", [B3_WasmBoundsCheck] = "WasmBoundsCheck", [B3_VectorExtractLane] = "VectorExtractLane",
    [B3_VectorReplaceLane] = "VectorReplaceLane", [B3_VectorDupElement] = "VectorDupElement", [B3_VectorSplat] = "VectorSplat",
    [B3_VectorEqual] = "VectorEqual", [B3_VectorNotEqual] = "VectorNotEqual", [B3_VectorLessThan] = "VectorLessThan",
    [B3_VectorLessThanOrEqual] = "VectorLessThanOrEqual", [B3_VectorBelow] = "VectorBelow", [B3_VectorBelowOrEqual] = "VectorBelowOrEqual",
    [B3_VectorGreaterThan] = "VectorGreaterThan", [B3_VectorGreaterThanOrEqual] = "VectorGreaterThanOrEqual", [B3_VectorAbove] = "VectorAbove",
    [B3_VectorAboveOrEqual] = "VectorAboveOrEqual", [B3_VectorAdd] = "VectorAdd", [B3_VectorSub] = "VectorSub", [B3_VectorAddSat] = "VectorAddSat",
    [B3_VectorSubSat] = "VectorSubSat", [B3_VectorMul] = "VectorMul", [B3_VectorMulHigh] = "VectorMulHigh", [B3_VectorMulLow] = "VectorMulLow",
    [B3_VectorDotProduct] = "VectorDotProduct", [B3_VectorDiv] = "VectorDiv", [B3_VectorMin] = "VectorMin", [B3_VectorMax] = "VectorMax",
    [B3_VectorPmin] = "VectorPmin", [B3_VectorPmax] = "VectorPmax", [B3_VectorNarrow] = "VectorNarrow", [B3_VectorNot] = "VectorNot",
    [B3_VectorAnd] = "VectorAnd", [B3_VectorAndnot] = "VectorAndnot", [B3_VectorOr] = "VectorOr", [B3_VectorXor] = "VectorXor",
    [B3_VectorShl] = "VectorShl", [B3_VectorShr] = "VectorShr", [B3_VectorAbs] = "VectorAbs", [B3_VectorNeg] = "VectorNeg",
    [B3_VectorPopcnt] = "VectorPopcnt", [B3_VectorCeil] = "VectorCeil", [B3_VectorFloor] = "VectorFloor", [B3_VectorTrunc] = "VectorTrunc",
    [B3_VectorTruncSat] = "VectorTruncSat", [B3_VectorConvert] = "VectorConvert", [B3_VectorConvertLow] = "VectorConvertLow",
    [B3_VectorNearest] = "VectorNearest", [B3_VectorSqrt] = "VectorSqrt", [B3_VectorExtendLow] = "VectorExtendLow",
    [B3_VectorExtendHigh] = "VectorExtendHigh", [B3_VectorPromote] = "VectorPromote", [B3_VectorDemote] = "VectorDemote",
    [B3_VectorAnyTrue] = "VectorAnyTrue", [B3_VectorAllTrue] = "VectorAllTrue", [B3_VectorAvgRound] = "VectorAvgRound",
    [B3_VectorBitmask] = "VectorBitmask", [B3_VectorBitwiseSelect] = "VectorBitwiseSelect", [B3_VectorExtaddPairwise] = "VectorExtaddPairwise",
    [B3_VectorMulSat] = "VectorMulSat", [B3_VectorSwizzle] = "VectorSwizzle", [B3_VectorUnzipEven] = "VectorUnzipEven",
    [B3_VectorUnzipOdd] = "VectorUnzipOdd", [B3_VectorZipLower] = "VectorZipLower", [B3_VectorZipHigher] = "VectorZipHigher",
    [B3_VectorTransposeEven] = "VectorTransposeEven", [B3_VectorTransposeOdd] = "VectorTransposeOdd", [B3_VectorReverse] = "VectorReverse",
    [B3_VectorExtractPair] = "VectorExtractPair", [B3_VectorRelaxedSwizzle] = "VectorRelaxedSwizzle",
    [B3_VectorRelaxedTruncSat] = "VectorRelaxedTruncSat", [B3_VectorRelaxedMAdd] = "VectorRelaxedMAdd",
    [B3_VectorRelaxedNMAdd] = "VectorRelaxedNMAdd", [B3_VectorRelaxedLaneSelect] = "VectorRelaxedLaneSelect",
    [B3_VectorRelaxedMin] = "VectorRelaxedMin", [B3_VectorRelaxedMax] = "VectorRelaxedMax", [B3_VectorRelaxedQ15Mulr] = "VectorRelaxedQ15Mulr",
    [B3_VectorRelaxedDotI8x16I7x16] = "VectorRelaxedDotI8x16I7x16", [B3_VectorRelaxedDotI8x16I7x16Add] = "VectorRelaxedDotI8x16I7x16Add",
    [B3_VectorMulByElement] = "VectorMulByElement", [B3_Upsilon] = "Upsilon", [B3_Phi] = "Phi", [B3_Jump] = "Jump", [B3_Branch] = "Branch",
    [B3_Switch] = "Switch", [B3_EntrySwitch] = "EntrySwitch", [B3_Return] = "Return", [B3_Oops] = "Oops",
};

const char *B3Opcode_name(B3Opcode opcode)
{
    return opcode < B3_NumOpcodes ? opcodeNames[opcode] : "<invalid>";
}

void B3Printer_put(const B3Printer *out, const char *text)
{
    out->print(out->data, text);
}

void B3Printer_format(const B3Printer *out, const char *format, ...)
{
    char text[512];
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    B3_check(length >= 0 && (size_t)length < sizeof text, "a piece of the dump is too long");
    B3Printer_put(out, text);
}

const char *B3Reg_name(Reg reg)
{
#if defined(__x86_64__) || defined(_M_X64)
    static const char *const names[] = { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15" };
    static const char *const fpNames[] = { "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15" };
#else
    static const char *const names[] = { "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19",
        "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "fp", "lr", "sp" };
    static const char *const fpNames[] = { "q0", "q1", "q2", "q3", "q4", "q5", "q6", "q7", "q8", "q9", "q10", "q11", "q12", "q13", "q14", "q15", "q16", "q17", "q18", "q19",
        "q20", "q21", "q22", "q23", "q24", "q25", "q26", "q27", "q28", "q29", "q30", "q31" };
#endif
    if (reg < sizeof names / sizeof *names)
        return names[reg];
    if (reg >= firstFPRIndex && reg - firstFPRIndex < (int)(sizeof fpNames / sizeof *fpNames))
        return fpNames[reg - firstFPRIndex];
    return NULL;
}

static void putReg(const B3Printer *out, Reg reg)
{
    const char *name = B3Reg_name(reg);
    if (name)
        B3Printer_format(out, "%%%s", name);
    else
        B3Printer_put(out, "<none>");
}

static void putRegisterSet(const B3Printer *out, RegisterSet set)
{
    const char *comma = "[";
    for (uint32_t i = 0; i < 64; i++) {
        if (!(set.bits & RegisterSet_bit(i)))
            continue;
        B3Printer_put(out, comma);
        putReg(out, (Reg)i);
        if (set.upper & RegisterSet_bit(i))
            B3Printer_put(out, ":upper");
        comma = ", ";
    }
    B3Printer_put(out, set.bits ? "]" : "[]");
}

void B3Printer_putRange(const B3Printer *out, B3HeapRange r)
{
    if (!r.begin && !r.end)
        B3Printer_put(out, "Bottom");
    else if (!r.begin && r.end == UINT64_MAX)
        B3Printer_put(out, "Top");
    else if (r.begin + 1 == r.end)
        B3Printer_format(out, "%llu", (unsigned long long)r.begin);
    else
        B3Printer_format(out, "%llu...%llu", (unsigned long long)r.begin, (unsigned long long)r.end);
}

static void putType(const B3Printer *out, const B3Procedure *p, B3Type type)
{
    static const char *const names[] = { "Void", "Int32", "Int64", "Float", "Double", "V128" };
    if (!B3Type_isTuple(type)) {
        if (type < sizeof names / sizeof *names)
            B3Printer_put(out, names[type]);
        else
            B3Printer_format(out, "InvalidType(%u)", type);
        return;
    }
    if (!p) {
        B3Printer_put(out, "Tuple");
        return;
    }
    uint32_t index = type & ~B3_Tuple;
    if (index >= p->tuples.size) {
        B3Printer_format(out, "InvalidType(%u)", type);
        return;
    }
    bool singleton = p->tuples.data[index].count == 1;
    if (singleton)
        B3Printer_put(out, "(");
    for (uint32_t i = 0; i < p->tuples.data[index].count; i++) {
        if (i)
            B3Printer_put(out, ", ");
        putType(out, p, p->tuples.data[index].types[i]);
    }
    if (singleton)
        B3Printer_put(out, ")");
}

static void putKind(const B3Printer *out, B3Kind kind)
{
    const char *comma = "<";
    B3Printer_put(out, B3Opcode_name(kind.opcode));
    if (kind.isChill) {
        B3Printer_format(out, "%sChill", comma);
        comma = ", ";
    }
    if (kind.traps) {
        B3Printer_format(out, "%sTraps", comma);
        comma = ", ";
    }
    if (kind.isCloningForbidden) {
        B3Printer_format(out, "%sCloningForbidden", comma);
        comma = ", ";
    }
    if (*comma == ',')
        B3Printer_put(out, ">");
}

void B3ValueRep_dump(const B3ValueRep *rep, const B3Printer *out)
{
    static const char *const names[] = { "WarmAny", "ColdAny", "LateColdAny", "SomeRegister", "SomeRegisterWithClobber", "SomeEarlyRegister", "SomeLateRegister", "Register", "LateRegister",
        "Stack", "StackArgument", "Constant" };
    B3Printer_put(out, names[rep->kind]);
    switch ((B3ValueRepKind)rep->kind) {
    case B3ValueRep_WarmAny:
    case B3ValueRep_ColdAny:
    case B3ValueRep_LateColdAny:
    case B3ValueRep_SomeRegister:
    case B3ValueRep_SomeRegisterWithClobber:
    case B3ValueRep_SomeEarlyRegister:
    case B3ValueRep_SomeLateRegister:
        return;
    case B3ValueRep_Register:
    case B3ValueRep_LateRegister:
        B3Printer_put(out, "(");
        putReg(out, rep->reg);
        B3Printer_put(out, ")");
        return;
    case B3ValueRep_Stack:
    case B3ValueRep_StackArgument:
        B3Printer_format(out, "(%d)", rep->offset);
        return;
    case B3ValueRep_Constant:
        B3Printer_format(out, "(%lld)", (long long)rep->value);
        return;
    }
}

void B3Value_dump(const B3Value *v, const B3Printer *out)
{
    if (!v) {
        B3Printer_put(out, "<null>");
        return;
    }
    const B3ConstValue *c = (const B3ConstValue *)v;
    bool isConstant = B3Value_isConstant(v);
    if (v->kind.opcode == B3_Const32)
        B3Printer_format(out, "$%d(", c->i32);
    else if (v->kind.opcode == B3_Const64)
        B3Printer_format(out, "$%lld(", (long long)c->i64);
    else if (v->kind.opcode == B3_Const128)
        B3Printer_format(out, "$%llu%llu(", (unsigned long long)c->v128[0], (unsigned long long)c->v128[1]);
    else if (v->kind.opcode == B3_ConstFloat)
        B3Printer_format(out, "$%lf(", (double)c->f32);
    else if (v->kind.opcode == B3_ConstDouble)
        B3Printer_format(out, "$%lf(", c->f64);
    B3Printer_format(out, "b@%u%s", v->index, isConstant ? ")" : "");
}

typedef struct Meta { const B3Printer *out; bool didPrint; } Meta;

static const B3Printer *next(Meta *m)
{
    if (m->didPrint)
        B3Printer_put(m->out, ", ");
    m->didPrint = true;
    return m->out;
}

static uint32_t generatorNumber(const B3Procedure *p, const B3StackmapValue *v)
{
    Vector_for(&p->values, i) {
        const B3Value *other = p->values.data[i];
        if (other && B3Opcode_isStackmap(other->kind.opcode) && ((const B3StackmapValue *)other)->generator == v->generator
            && ((const B3StackmapValue *)other)->generatorData == v->generatorData)
            return i;
    }
    return UINT32_MAX;
}

static void putStackmapMeta(const B3StackmapValue *v, const B3Procedure *p, bool isComplete, Meta *m)
{
    if (!isComplete) {
        B3Printer_format(next(m), "generator = %p", v->generatorData ? v->generatorData : (void *)(uintptr_t)v->generator);
        return;
    }
    if (v->generator || v->generatorData)
        B3Printer_format(next(m), "generator = #%u", generatorNumber(p, v));
    else
        B3Printer_put(next(m), "generator = none");
    B3Printer_put(next(m), "earlyClobbered = ");
    putRegisterSet(m->out, v->earlyClobbered);
    B3Printer_put(next(m), "lateClobbered = ");
    putRegisterSet(m->out, v->lateClobbered);
    B3Printer_put(next(m), "usedRegisters = ");
    putRegisterSet(m->out, v->usedRegisters);
}

static void putMemoryMeta(const B3MemoryValue *v, Meta *m)
{
    B3Opcode opcode = v->base.kind.opcode;
    bool isExotic = v->fenceRange.begin != v->fenceRange.end || B3Opcode_isAtomic(opcode);
    B3Effects effects = B3Value_effects(&v->base);
    B3HeapRange seen = B3Opcode_isLoad(opcode) ? effects.reads : effects.writes;
    if (v->offset)
        B3Printer_format(next(m), "offset = %d", v->offset);
    if (isExotic || seen.begin != v->range.begin || seen.end != v->range.end) {
        B3Printer_put(next(m), "range = ");
        B3Printer_putRange(m->out, v->range);
    }
    if (isExotic) {
        B3Printer_put(next(m), "fenceRange = ");
        B3Printer_putRange(m->out, v->fenceRange);
    }
}

static void putMeta(const B3Value *v, const B3Procedure *p, bool isComplete, Meta *m)
{
    const B3ConstValue *c = (const B3ConstValue *)v;
    switch ((B3Opcode)v->kind.opcode) {
    case B3_Const32:
        B3Printer_format(next(m), "%d", c->i32);
        return;
    case B3_Const64:
        B3Printer_format(next(m), "%lld", (long long)c->i64);
        return;
    case B3_ConstDouble:
        B3Printer_format(next(m), "%le(%llu)", c->f64, (unsigned long long)c->bits);
        return;
    case B3_ConstFloat:
        B3Printer_format(next(m), "%le(%u)", (double)c->f32, (uint32_t)c->i32);
        return;
    case B3_Const128:
        B3Printer_format(next(m), "%llu, %llu", (unsigned long long)c->v128[0], (unsigned long long)c->v128[1]);
        return;
    case B3_ArgumentReg:
        putReg(next(m), ((const B3ArgumentRegValue *)v)->reg);
        return;
    B3_CASES_ATOMIC:
        if (((const B3MemoryValue *)v)->accessWidth <= Width64)
            B3Printer_format(next(m), "width = %u", 8u << ((const B3MemoryValue *)v)->accessWidth);
        else
            B3Printer_put(next(m), "width = invalid");
        putMemoryMeta((const B3MemoryValue *)v, m);
        return;
    B3_CASES_LOAD:
    B3_CASES_STORE:
        putMemoryMeta((const B3MemoryValue *)v, m);
        return;
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove: {
        const B3BulkMemoryValue *b = (const B3BulkMemoryValue *)v;
        B3Printer_put(next(m), "readRange = ");
        B3Printer_putRange(m->out, b->readRange);
        B3Printer_put(next(m), "writeRange = ");
        B3Printer_putRange(m->out, b->writeRange);
        B3Printer_format(next(m), "gcSafe = %s", b->isGCSafe ? "true" : "false");
        return;
    }
    case B3_Extract:
        B3Printer_format(next(m), "<<%d", ((const B3ExtractValue *)v)->index);
        return;
    case B3_BottomTuple:
        B3Printer_format(next(m), "<<%u", v->index);
        return;
    B3_CASES_CHECK_MATH:
    case B3_Check:
        putStackmapMeta((const B3StackmapValue *)v, p, isComplete, m);
        return;
    case B3_Patchpoint: {
        const B3PatchpointValue *patch = (const B3PatchpointValue *)v;
        putStackmapMeta(&patch->stackmap, p, isComplete, m);
        bool isList = patch->resultConstraints.size > 1;
        B3Printer_format(next(m), "resultConstraints = %s", isList ? "[" : "");
        Vector_for(&patch->resultConstraints, i) {
            if (i)
                B3Printer_put(m->out, ", ");
            B3ValueRep_dump(&patch->resultConstraints.data[i], m->out);
        }
        if (isList)
            B3Printer_put(m->out, "]");
        if (patch->numGPScratchRegisters)
            B3Printer_format(next(m), "numGPScratchRegisters = %u", patch->numGPScratchRegisters);
        if (patch->numFPScratchRegisters)
            B3Printer_format(next(m), "numFPScratchRegisters = %u", patch->numFPScratchRegisters);
        return;
    }
    case B3_SlotBase: {
        const AirStackSlot *slot = ((const B3SlotBaseValue *)v)->slot;
        if (slot)
            B3Printer_format(next(m), "%s%u", slot->kind == StackSlotKind_Spill ? "spill" : "stack", slot->index);
        else
            B3Printer_put(next(m), "(null)");
        return;
    }
    case B3_Set:
    case B3_Get:
        if (((const B3VariableValue *)v)->variable)
            B3Printer_format(next(m), "var%u", ((const B3VariableValue *)v)->variable->index);
        else
            B3Printer_put(next(m), "(null)");
        return;
    case B3_Upsilon: {
        const B3Value *phi = ((const B3UpsilonValue *)v)->phi;
        if (phi)
            B3Printer_format(next(m), "^%u", phi->index);
        else
            B3Printer_put(next(m), "^(null)");
        return;
    }
    case B3_Switch: {
        const B3SwitchValue *s = (const B3SwitchValue *)v;
        B3Printer_put(next(m), "cases = [");
        Vector_for(&s->values, i)
            B3Printer_format(m->out, "%s%lld", i ? ", " : "", (long long)s->values.data[i]);
        B3Printer_put(m->out, "]");
        return;
    }
    case B3_WasmAddress:
        putReg(next(m), ((const B3WasmAddressValue *)v)->pinned);
        return;
    case B3_WasmBoundsCheck: {
        const B3WasmBoundsCheckValue *w = (const B3WasmBoundsCheckValue *)v;
        B3Printer_format(next(m), "offset = %u", w->offset);
        if (w->isMaximum)
            B3Printer_format(next(m), "maximum = %llu", (unsigned long long)w->maximum);
        else {
            B3Printer_put(next(m), "pinnedSize = ");
            putReg(m->out, w->pinnedSize);
        }
        return;
    }
    B3_CASES_VECTOR: {
        const B3SIMDValue *s = (const B3SIMDValue *)v;
        B3Printer_format(next(m), "lane = %u, signMode = %u, imm = %u", s->lane, s->signMode, s->immediate);
        return;
    }
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_BINARY:
    B3_CASES_DIVISION:
    B3_CASES_COMPARE:
    case B3_Nop:
    case B3_FramePointer:
    case B3_Select:
    case B3_Fence:
    case B3_CCall:
    case B3_Phi:
    case B3_Jump:
    case B3_Branch:
    case B3_EntrySwitch:
    case B3_Return:
    case B3_Oops:
    case B3_NumOpcodes:
        return;
    }
}

void B3Value_deepDump(const B3Value *v, const B3Procedure *p, bool isComplete, const B3Printer *out)
{
    putType(out, p, v->type);
    B3Printer_format(out, " b@%u = ", v->index);
    putKind(out, v->kind);
    B3Printer_put(out, "(");
    Meta m = { out, false };
    B3Value *const *children = B3Value_children((B3Value *)v);
    for (uint32_t i = 0; i < B3Value_numChildren(v); i++) {
        B3Value_dump(children[i], next(&m));
        if (B3Opcode_isStackmap(v->kind.opcode)) {
            B3ValueRep rep = B3StackmapValue_rep((const B3StackmapValue *)v, i);
            B3Printer_put(out, ":");
            B3ValueRep_dump(&rep, out);
        }
    }
    putMeta(v, p, isComplete, &m);
    B3Effects effects = B3Value_effects(v);
    if (B3Effects_isAnything(&effects))
        B3Effects_dump(&effects, next(&m));
    if (v->origin) {
        next(&m);
        if (p && p->originPrinter)
            p->originPrinter(p->frontendData, v->origin, out->print, out->data);
        else
            B3Printer_format(out, "Origin(0x%llx)", (unsigned long long)(uintptr_t)v->origin);
    }
    B3Printer_put(out, ")");
}

static void putFrequented(const B3Printer *out, B3FrequentedBlock to)
{
    if (to.frequency != FrequencyClass_Normal)
        B3Printer_put(out, "Rare:");
    if (to.block)
        B3Printer_format(out, "#%u", to.block->index);
    else
        B3Printer_put(out, "(null)");
}

static void putSuccessors(const B3BasicBlock *block, const B3Printer *out)
{
    const B3Value *last = block->values.size ? Vector_last(&block->values) : NULL;
    uint32_t count = block->successors.size;
    bool isBranch = last && last->kind.opcode == B3_Branch && count == 2;
    const B3SwitchValue *cases = last && last->kind.opcode == B3_Switch && ((const B3SwitchValue *)last)->values.size + 1 == count ? (const B3SwitchValue *)last : NULL;
    for (uint32_t i = 0; i < count; i++) {
        if (i)
            B3Printer_put(out, ", ");
        if (isBranch)
            B3Printer_put(out, i ? "Else:" : "Then:");
        else if (cases && i + 1 < count)
            B3Printer_format(out, "%lld->", (long long)cases->values.data[i]);
        else if (cases)
            B3Printer_put(out, "default->");
        putFrequented(out, block->successors.data[i]);
    }
}

static void putBlock(const B3BasicBlock *block, const B3Procedure *p, bool isComplete, const B3Printer *out)
{
    B3Printer_format(out, TIER_NAME "BB#%u: ; frequency = %lf\n", block->index, block->frequency);
    if (block->predecessors.size) {
        B3Printer_put(out, TIER_NAME "  Predecessors: ");
        Vector_for(&block->predecessors, i)
            B3Printer_format(out, "%s#%u", i ? ", " : "", block->predecessors.data[i]->index);
        B3Printer_put(out, "\n");
    }
    Vector_for(&block->values, i) {
        B3Printer_put(out, TIER_NAME "    ");
        B3Value_deepDump(block->values.data[i], p, isComplete, out);
        B3Printer_put(out, "\n");
    }
    if (block->successors.size) {
        B3Printer_put(out, TIER_NAME "  Successors: ");
        putSuccessors(block, out);
        B3Printer_put(out, "\n");
    }
}

static bool isInItsPlace(const B3Procedure *p, const B3Value *v)
{
    Vector_for(&p->blocks, b) {
        if (!p->blocks.data[b])
            continue;
        Vector_for(&p->blocks.data[b]->values, i) {
            if (p->blocks.data[b]->values.data[i] == v)
                return true;
        }
    }
    return false;
}

static void putWhatTheTextLeavesOut(const B3Procedure *p, const B3Printer *out)
{
    const char *comma = "";
    B3Printer_put(out, TIER_NAME "Fast constants: ");
    for (uint32_t i = 0; i < p->fastConstants.capacity && p->fastConstants.entries; i++) {
        const B3ValueKey *key = p->fastConstants.entries[i].key;
        if (!key)
            continue;
        B3Printer_format(out, "%s%s(%llu", comma, B3Opcode_name(key->kind.opcode), (unsigned long long)key->bits[0]);
        if (key->kind.opcode == B3_Const128)
            B3Printer_format(out, ", %llu", (unsigned long long)key->bits[1]);
        B3Printer_put(out, ")");
        comma = ", ";
    }
    B3Printer_put(out, "\n" TIER_NAME "Pinned registers: ");
    putRegisterSet(out, p->code ? p->code->pinnedRegs : (RegisterSet){ 0 });
    B3Printer_put(out, "\n");
}

void B3Procedure_dumpWith(const B3Procedure *p, bool isComplete, void (*print)(void *, const char *), void *data)
{
    B3Printer printer = { print, data }, *out = &printer;
    uint32_t inBlocks = 0, live = 0;
    B3Printer_format(out, "Opt Level: %u\n", p->optLevel);
    Vector_for(&p->blocks, i) {
        if (!p->blocks.data[i])
            continue;
        inBlocks += p->blocks.data[i]->values.size;
        putBlock(p->blocks.data[i], p, isComplete, out);
    }
    Vector_for(&p->values, i)
        live += p->values.data[i] != NULL;
    bool didPrint = false;
    if (live != inBlocks) {
        Vector_for(&p->values, i) {
            const B3Value *v = p->values.data[i];
            if (!v || isInItsPlace(p, v))
                continue;
            if (!didPrint)
                B3Printer_put(out, TIER_NAME "Orphaned values:\n");
            didPrint = true;
            B3Printer_put(out, TIER_NAME "    ");
            B3Value_deepDump(v, p, isComplete, out);
            B3Printer_put(out, "\n");
        }
    }
    if (p->hasQuirks)
        B3Printer_put(out, TIER_NAME "Has Quirks: True\n");
    if (p->variables.size)
        B3Printer_put(out, TIER_NAME "Variables:\n");
    Vector_for(&p->variables, i) {
        if (!p->variables.data[i])
            continue;
        B3Printer_put(out, TIER_NAME "    ");
        putType(out, p, p->variables.data[i]->type);
        B3Printer_format(out, " var%u\n", p->variables.data[i]->index);
    }
    if (p->code && p->code->stackSlots.size) {
        B3Printer_put(out, TIER_NAME "Stack slots:\n");
        Vector_for(&p->code->stackSlots, i) {
            const AirStackSlot *slot = p->code->stackSlots.data[i];
            if (!slot)
                continue;
            bool isSpill = slot->kind == StackSlotKind_Spill;
            B3Printer_format(out, TIER_NAME "    %s%u: byteSize = %u, offsetFromFP = %d, kind = %s\n", isSpill ? "spill" : "stack", slot->index, slot->byteSize, slot->offsetFromFP,
                isSpill ? "Spill" : "Locked");
        }
    }
    if (isComplete)
        putWhatTheTextLeavesOut(p, out);
}

void B3Procedure_dump(const B3Procedure *p, void (*print)(void *, const char *), void *data)
{
    B3Procedure_dumpWith(p, false, print, data);
}

void B3Effects_dump(const B3Effects *e, const B3Printer *out)
{
    const char *comma = "";
#define FLAG(condition, name) \
    if (condition) { \
        B3Printer_format(out, "%s%s", comma, name); \
        comma = "|"; \
    }
    FLAG(e->terminal, "Terminal")
    FLAG(e->exitsSideways, "ExitsSideways")
    FLAG(e->controlDependent, "ControlDependent")
    FLAG(e->readsImmutable, "ReadsImmutable")
    FLAG(e->writesLocalState, "WritesLocalState")
    FLAG(e->readsLocalState, "ReadsLocalState")
    FLAG(e->writesPinned, "WritesPinned")
    FLAG(e->readsPinned, "ReadsPinned")
    FLAG(e->fence, "Fence")
#undef FLAG
    if (e->writes.begin != e->writes.end) {
        B3Printer_format(out, "%sWrites:", comma);
        comma = "|";
        B3Printer_putRange(out, e->writes);
    }
    if (e->reads.begin != e->reads.end) {
        B3Printer_format(out, "%sReads:", comma);
        B3Printer_putRange(out, e->reads);
    }
}
