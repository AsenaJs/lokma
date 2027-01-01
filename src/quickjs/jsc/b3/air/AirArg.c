/// JavaScriptCore: b3/air/AirArg.h, AirArg.cpp, and of assembler/AssemblerCommon.h what tells a good immediate (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { isX86 = true };
#else
enum { isX86 = false };
#endif

bool AirArg_isStackMemory(const AirArg *a)
{
    switch ((AirArgKind)a->kind) {
    case AirArg_Addr:
        return a->base == AirTmp_fromReg(callFrameRegister) || a->base == AirTmp_fromReg(stackPointerRegister);
    case AirArg_ExtendedOffsetAddr: case AirArg_Stack: case AirArg_CallArg:
        return true;
    case AirArg_Invalid: case AirArg_Tmp: case AirArg_Imm: case AirArg_BigImm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_FPImm32: case AirArg_FPImm64:
    case AirArg_FPImm128: case AirArg_SimpleAddr: case AirArg_Index: case AirArg_PreIndex: case AirArg_PostIndex: case AirArg_RelCond: case AirArg_ResCond:
    case AirArg_DoubleCond: case AirArg_StatusCond: case AirArg_Special: case AirArg_WidthArg: case AirArg_ZeroReg: case AirArg_SIMDInfo:
        return false;
    }
    Air_unreachable("no such kind of operand");
}

bool AirArg_isGP(const AirArg *a)
{
    switch ((AirArgKind)a->kind) {
    case AirArg_Imm: case AirArg_BigImm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_FPImm32: case AirArg_FPImm64: case AirArg_FPImm128: case AirArg_ZeroReg:
    case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr: case AirArg_Index: case AirArg_PreIndex: case AirArg_PostIndex: case AirArg_Stack:
    case AirArg_CallArg: case AirArg_RelCond: case AirArg_ResCond: case AirArg_DoubleCond: case AirArg_StatusCond: case AirArg_Special: case AirArg_WidthArg:
        return true;
    case AirArg_Tmp:
        return AirTmp_isGP(a->base);
    case AirArg_SIMDInfo: case AirArg_Invalid:
        return false;
    }
    Air_unreachable("no such kind of operand");
}

/// A BigImm counts as a double: stackmaps need it.
bool AirArg_isFP(const AirArg *a)
{
    switch ((AirArgKind)a->kind) {
    case AirArg_Imm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_FPImm32: case AirArg_FPImm64: case AirArg_FPImm128: case AirArg_RelCond: case AirArg_ResCond:
    case AirArg_DoubleCond: case AirArg_StatusCond: case AirArg_Special: case AirArg_WidthArg: case AirArg_Invalid: case AirArg_ZeroReg: case AirArg_SIMDInfo:
        return false;
    case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr: case AirArg_Index: case AirArg_PreIndex: case AirArg_PostIndex: case AirArg_Stack:
    case AirArg_CallArg: case AirArg_BigImm:
        return true;
    case AirArg_Tmp:
        return AirTmp_isFP(a->base);
    }
    Air_unreachable("no such kind of operand");
}

static bool hasBank(const AirArg *a)
{
    return a->kind == AirArg_Imm || a->kind == AirArg_BitImm || a->kind == AirArg_BitImm64 || a->kind == AirArg_Special || a->kind == AirArg_Tmp;
}

bool AirArg_isCompatibleBank(const AirArg *a, const AirArg *other)
{
    if (hasBank(a))
        return AirArg_isBank(other, AirArg_bank(a));
    if (hasBank(other))
        return AirArg_isBank(a, AirArg_bank(other));
    return true;
}

bool AirArg_canRepresent(const AirArg *a, B3Type type)
{
    Air_check(type != B3_Void && !B3Type_isTuple(type), "a type without a bank");
    return AirArg_isBank(a, B3Type_isInt(type) ? GP : FP);
}

typedef struct FindTmp { AirTmp tmp; bool found; } FindTmp;
static void findTmp(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)role, (void)bank, (void)width;
    FindTmp *f = data;
    f->found |= *tmp == f->tmp;
}

bool AirArg_usesTmp(const AirArg *a, AirTmp tmp)
{
    FindTmp f = { tmp, false };
    AirArg_forEachTmp((AirArg *)a, AirArg_Use, GP, Width64, findTmp, &f);
    return f.found;
}

void AirArg_forEachTmp(AirArg *a, AirArgRole role, Bank bank, Width width, AirTmpCallback *f, void *data)
{
    Width inAddress = role == AirArg_UseAddr ? width : Width64;
    switch ((AirArgKind)a->kind) {
    case AirArg_Tmp:
        f(data, &a->base, role, bank, width);
        return;
    case AirArg_SimpleAddr: case AirArg_Addr: case AirArg_ExtendedOffsetAddr:
        f(data, &a->base, AirArg_Use, GP, inAddress);
        return;
    case AirArg_PreIndex: case AirArg_PostIndex:
        f(data, &a->base, AirArg_UseDef, GP, inAddress);
        return;
    case AirArg_Index:
        f(data, &a->base, AirArg_Use, GP, inAddress);
        f(data, &a->index, AirArg_Use, GP, inAddress);
        return;
    case AirArg_Invalid: case AirArg_Imm: case AirArg_BigImm: case AirArg_BitImm: case AirArg_BitImm64: case AirArg_FPImm32: case AirArg_FPImm64: case AirArg_FPImm128:
    case AirArg_Stack: case AirArg_CallArg: case AirArg_RelCond: case AirArg_ResCond: case AirArg_DoubleCond: case AirArg_StatusCond: case AirArg_Special:
    case AirArg_WidthArg: case AirArg_ZeroReg: case AirArg_SIMDInfo:
        return;
    }
    Air_unreachable("no such kind of operand");
}

static bool isInt32(int64_t value) { return value == (int32_t)value; }
static bool isUInt12(int64_t value) { return !(value & ~INT64_C(0xfff)); }
static int64_t negated(int64_t value) { return (int64_t)(0 - (uint64_t)value); }

bool AirArg_isValidImmForm(int64_t value)
{
    if (isX86)
        return isInt32(value);
    if (isUInt12(value) || isUInt12(negated(value)))
        return true;
    int64_t shifted = value >> 12;
    return !(value & 0xfff) && (isUInt12(shifted) || isUInt12(negated(shifted)));
}

/// Whether the bits that are set stand in one row, in a number of `width` bits that is neither 0 nor all ones.
static bool isContiguous(uint64_t value, unsigned width)
{
    uint64_t all = UINT64_MAX >> (64 - width);
    return value && value != all && !((value + (value & -value)) & value & all);
}

/// ARM64LogicalImmediate::create32 and create64: a row of ones that may go round the end, repeated in pieces of 2, 4, 8, 16, 32 or 64 bits.
static bool isLogicalImmediate(uint64_t value, unsigned width)
{
    for (;;) {
        uint64_t mask = UINT64_MAX >> (64 - width);
        value &= mask;
        if (isContiguous(value, width) || isContiguous(~value & mask, width))
            return true;
        width /= 2;
        if (width < 2 || (value & (mask >> width)) != value >> width)
            return false;
    }
}

bool AirArg_isValidBitImmForm(int64_t value)
{
    return isX86 ? isInt32(value) : isLogicalImmediate((uint32_t)value, 32);
}

bool AirArg_isValidBitImm64Form(int64_t value)
{
    return isX86 ? isInt32(value) : isLogicalImmediate((uint64_t)value, 64);
}

#if !(defined(__x86_64__) || defined(_M_X64))
/// ARM64FPImmediate::create64: every byte is 0 or 255.
static bool isBytesOfOnesAndZeros(uint64_t value)
{
    for (; value; value >>= 8) {
        if ((value & 0xff) && (value & 0xff) != 0xff)
            return false;
    }
    return true;
}

/// ARM64ShiftedImmediate16 and 32: one byte that is not 0.
static bool isOneByte(uint32_t value)
{
    for (unsigned shift = 0; shift < 32; shift += 8) {
        if (value && !(value & ~(UINT32_C(0xff) << shift)))
            return true;
    }
    return false;
}

/// ARM64ShiftedImmediateMSL32: one byte that is not 0, and only ones behind it.
static bool isOneByteAndOnes(uint32_t value)
{
    return (value >> 16 == 0 && (value & 0xff) == 0xff && value >> 8) || (value >> 24 == 0 && (value & 0xffff) == 0xffff && value >> 16);
}
#endif

bool AirArg_isValidFPImm16Form(int64_t value)
{
    if (!value)
        return true;
#if !(defined(__x86_64__) || defined(_M_X64))
    uint16_t bits = (uint16_t)value, masked = bits & 0x703f;
    if ((CPUFeatures_supported() & CPU_ARM64_FP16) && (masked == 0x3000 || masked == 0x4000))
        return true;
    return isOneByte(bits) || isOneByte((uint16_t)~bits) || isBytesOfOnesAndZeros(bits) || (bits & 0xff) == bits >> 8;
#else
    return false;
#endif
}

bool AirArg_isValidFPImm32Form(int64_t value)
{
    if (!value)
        return true;
    uint32_t bits = (uint32_t)value;
#if defined(__x86_64__) || defined(_M_X64)
    return bits == UINT32_MAX || isContiguous(bits, 32);
#else
    uint32_t masked = bits & 0x7e07ffff;
    if (masked == 0x3e000000 || masked == 0x40000000)
        return true;
    if (isOneByte(bits) || isOneByte(~bits) || isOneByteAndOnes(bits) || isOneByteAndOnes(~bits) || isBytesOfOnesAndZeros(bits))
        return true;
    return (bits & 0xffff) == bits >> 16 && AirArg_isValidFPImm16Form((int16_t)bits);
#endif
}

bool AirArg_isValidFPImm64Form(int64_t value)
{
    if (!value)
        return true;
    uint64_t bits = (uint64_t)value;
#if defined(__x86_64__) || defined(_M_X64)
    if (bits == UINT64_MAX || isContiguous(bits, 64))
        return true;
#else
    uint64_t masked = bits & UINT64_C(0x7fc0ffffffffffff);
    if (masked == UINT64_C(0x3fc0000000000000) || masked == UINT64_C(0x4000000000000000) || isBytesOfOnesAndZeros(bits))
        return true;
#endif
    return (uint32_t)bits == bits >> 32 && AirArg_isValidFPImm32Form((int32_t)bits);
}

bool AirArg_isValidFPImm128Form(uint64_t lower, uint64_t upper)
{
    return lower == upper && AirArg_isValidFPImm64Form((int64_t)lower);
}

static bool isSignedImm9(int64_t value) { return value >= -256 && value <= 255; }

bool AirArg_isValidAddrForm(int64_t offset, Width width)
{
    if (isX86 || isSignedImm9(offset))
        return true;
    int64_t bytes = INT64_C(1) << width;
    return offset >= 0 && !(offset % bytes) && offset / bytes <= 4095;
}

bool AirArg_isValidIndexForm(int logScale, int64_t offset, Width width)
{
    if (logScale < 0 || logScale > 3)
        return false;
    return isX86 || ((!logScale || logScale == (int)width) && !offset);
}

bool AirArg_isValidIncrementIndexForm(int64_t offset)
{
    return !isX86 && isSignedImm9(offset);
}

static bool isValidForm(const AirArg *a, bool hasWidth, Width width)
{
    switch ((AirArgKind)a->kind) {
    case AirArg_Invalid:
        return false;
    case AirArg_Imm:
        return AirArg_isValidImmForm(a->value);
    case AirArg_BitImm:
        return AirArg_isValidBitImmForm(a->value);
    case AirArg_BitImm64:
        return AirArg_isValidBitImm64Form(a->value);
    case AirArg_FPImm32:
        return AirArg_isValidFPImm32Form(a->value);
    case AirArg_FPImm64:
        return AirArg_isValidFPImm64Form(a->value);
    case AirArg_FPImm128:
        return AirArg_isValidFPImm128Form(a->lower, a->upper);
    case AirArg_Addr:
        return AirTmp_isGP(a->base) && (!hasWidth || AirArg_isValidAddrForm(a->offset, width));
    case AirArg_Stack:
        return a->slot && (!hasWidth || AirArg_isValidAddrForm(a->offset, width));
    case AirArg_CallArg:
        return !hasWidth || AirArg_isValidAddrForm(a->offset, width);
    case AirArg_Index:
        return AirTmp_isGP(a->base) && AirTmp_isGP(a->index) && a->index != AirTmp_fromReg(stackPointerRegister)
            && (isX86 ? a->extend == AirArgExtend_None : a->extend <= AirArgExtend_None)
            && AirArg_isValidIndexForm(a->scale, a->offset, hasWidth ? width : (Width)a->scale);
    case AirArg_PreIndex: case AirArg_PostIndex:
        return AirTmp_isGP(a->base) && AirArg_isValidIncrementIndexForm(a->offset);
    case AirArg_SimpleAddr: case AirArg_ExtendedOffsetAddr:
        return AirTmp_isGP(a->base);
    case AirArg_Tmp:
        return a->base != 0;
    case AirArg_SIMDInfo:
        return a->scale <= 6 && a->condition <= 2;
    case AirArg_RelCond:
        return a->condition <= LessThanOrEqual;
    case AirArg_ResCond:
        return a->condition <= NonZero;
    case AirArg_DoubleCond:
        return a->condition <= DoubleLessThanOrEqualOrUnordered;
    case AirArg_StatusCond:
        return a->condition <= Failure;
    case AirArg_WidthArg:
        return a->value > 0 && a->value <= 16 && !(a->value & (a->value - 1));
    case AirArg_Special:
        return a->special && a->special->type;
    case AirArg_BigImm: case AirArg_ZeroReg:
        return true;
    }
    Air_unreachable("no such kind of operand");
}

bool AirArg_isValidForm(const AirArg *a) { return isValidForm(a, false, Width64); }
bool AirArg_isValidFormForWidth(const AirArg *a, Width width) { return isValidForm(a, true, width); }

bool AirArg_isInvertible(const AirArg *a)
{
    if (a->kind == AirArg_ResCond)
        return a->condition == Zero || a->condition == NonZero || a->condition == Signed || a->condition == PositiveOrZero;
    return a->kind == AirArg_RelCond || a->kind == AirArg_DoubleCond || a->kind == AirArg_StatusCond;
}

static RelationalCondition invertRelational(RelationalCondition c)
{
    switch (c) {
    case Equal: return NotEqual;
    case NotEqual: return Equal;
    case Above: return BelowOrEqual;
    case AboveOrEqual: return Below;
    case Below: return AboveOrEqual;
    case BelowOrEqual: return Above;
    case GreaterThan: return LessThanOrEqual;
    case GreaterThanOrEqual: return LessThan;
    case LessThan: return GreaterThanOrEqual;
    case LessThanOrEqual: return GreaterThan;
    }
    Air_unreachable("no such condition");
}
static ResultCondition invertResult(ResultCondition c)
{
    switch (c) {
    case Zero: return NonZero;
    case NonZero: return Zero;
    case Signed: return PositiveOrZero;
    case PositiveOrZero: return Signed;
    case Carry: case Overflow: break;
    }
    Air_unreachable("a condition that has no opposite");
}
static DoubleCondition invertDouble(DoubleCondition c)
{
    switch (c) {
    case DoubleEqualAndOrdered: return DoubleNotEqualOrUnordered;
    case DoubleNotEqualAndOrdered: return DoubleEqualOrUnordered;
    case DoubleGreaterThanAndOrdered: return DoubleLessThanOrEqualOrUnordered;
    case DoubleGreaterThanOrEqualAndOrdered: return DoubleLessThanOrUnordered;
    case DoubleLessThanAndOrdered: return DoubleGreaterThanOrEqualOrUnordered;
    case DoubleLessThanOrEqualAndOrdered: return DoubleGreaterThanOrUnordered;
    case DoubleEqualOrUnordered: return DoubleNotEqualAndOrdered;
    case DoubleNotEqualOrUnordered: return DoubleEqualAndOrdered;
    case DoubleGreaterThanOrUnordered: return DoubleLessThanOrEqualAndOrdered;
    case DoubleGreaterThanOrEqualOrUnordered: return DoubleLessThanAndOrdered;
    case DoubleLessThanOrUnordered: return DoubleGreaterThanOrEqualAndOrdered;
    case DoubleLessThanOrEqualOrUnordered: return DoubleGreaterThanAndOrdered;
    }
    Air_unreachable("no such condition");
}

AirArg AirArg_inverted(const AirArg *a)
{
    if (a->kind == AirArg_RelCond)
        return AirArg_relCond(invertRelational((RelationalCondition)a->condition));
    if (a->kind == AirArg_ResCond)
        return AirArg_resCond(invertResult((ResultCondition)a->condition));
    if (a->kind == AirArg_DoubleCond)
        return AirArg_doubleCond(invertDouble((DoubleCondition)a->condition));
    Air_check(a->kind == AirArg_StatusCond, "an operand that is no condition has no opposite");
    return AirArg_statusCond(a->condition == Success ? Failure : Success);
}
