/// JavaScriptCore: b3/B3LowerToAir.cpp (BSD, two clauses). Written anew in C. The walk over the procedure, and the lowering of each opcode but those that the lowering to Air has.
#include "B3LowerToAir.h"
#include "air/AirCCallingConvention.h"
#include "air/AirEmitShuffle.h"

#define append(...) lower_append(__VA_ARGS__)
#define tmp(v) lower_tmp(v)
#define isValidForm(...) Air_isValidFormOf(__VA_ARGS__)
#define canBeInternal(v) B3LowerToAir_canBeInternal(l, (v))
#define commitInternal(v) B3LowerToAir_commitInternal(l, (v))
#define isLocked(v) B3LowerToAir_isLocked(l, (v))
#define imm(v) B3LowerToAir_imm(v)
#define immForInt(v) B3LowerToAir_immForInt(v)
#define isOpcode(v, o) ((v)->kind.opcode == (o))
/// tryOpcodeForType() for whole numbers. `name` stands in front of 32 and 64.
#define opcodeForInt(name, type) B3LowerToAir_tryOpcodeForType(Air_##name##32, Air_##name##64, Air_Oops, Air_Oops, (type))
#define appendUnOp(o32, o64, oDouble, oFloat, v) B3LowerToAir_appendUnOp(l, (o32), (o64), (oDouble), (oFloat), (v))
#define appendBinOp(...) B3LowerToAir_appendBinOp(l, __VA_ARGS__)
/// opcodeBasedOnShiftKind(): `name`LeftShift, RightShift, UnsignedRightShift.
#define opcodeBasedOnShiftKind(name, shift) \
    (isOpcode((shift), B3_Shl) ? opcodeForInt(name##LeftShift, l->value->type) : isOpcode((shift), B3_SShr) ? opcodeForInt(name##RightShift, l->value->type) \
     : isOpcode((shift), B3_ZShr) ? opcodeForInt(name##UnsignedRightShift, l->value->type) : Air_Oops)

static bool isImm(const B3Value *v) { return B3Value_hasInt(v) && AirArg_isValidImmForm(B3Value_asInt(v)); }
/// A shift by a number that an instruction takes and that is not negative.
static bool isShiftAmount(const B3Value *v) { return isImm(v) && B3Value_asInt(v) >= 0; }
static uint64_t datasizeOf(const B3LowerToAir *l) { return l->value->type == B3_Int32 ? 32 : 64; }
/// A field of ones that begins at bit 0.
static bool isLowMask(uint64_t mask) { return mask && !(mask & (mask + 1)); }
static uint64_t bitCount(uint64_t mask) { return (uint64_t)__builtin_popcountll(mask); }
/// Whether `width` bits from bit `lsb` on lie inside of `datasize`.
static bool isFieldInside(uint64_t lsb, uint64_t width, uint64_t datasize)
{
    uint64_t end;
    return !__builtin_add_overflow(lsb, width, &end) && end <= datasize;
}
/// Whether two masks are each other's opposite in the bits of the type.
static bool areOpposite(uint64_t mask, uint64_t other, uint64_t datasize) { return datasize == 32 ? (uint32_t)(mask ^ other) == UINT32_MAX : (mask ^ other) == UINT64_MAX; }

static AirInst trapping(const B3LowerToAir *l, AirInst inst)
{
    inst.effects |= l->value->kind.traps;
    return inst;
}

/// PreIndex and PostIndex of arm64: the addition in front of the access goes into it. Gives the operand, and has moved the base to the name of the sum. Not set: it does not fit.
/// A sum that is stored to its own base does not go in: the instruction would store the base. That condition is of Bun's fork, WebKit has none.
static AirArg tryIncrementAddress(B3LowerToAir *l, B3Type type)
{
    AirArg none = { 0 };
    AirOpcode opcode = opcodeForInt(MoveWithIncrement, type);
    if (!isValidForm(opcode, AirArg_PreIndex, AirArg_Tmp) || !l->index)
        return none;
    B3Value *address = l->block->values.data[l->index - 1];
    if (!isOpcode(address, B3_Add) || address->type != B3_Int64 || isLocked(address) || (isOpcode(l->value, B3_Store) && address == l->value->child[0]))
        return none;
    B3MemoryValue *memory = B3LowerToAir_memory(l->value);
    if (address->child[0] != B3LowerToAir_lastChild(l->value) || !isOpcode(address->child[1], B3_Const64))
        return none;
    int64_t offset = B3Value_asInt(address->child[1]);
    int32_t smallOffset = (int32_t)offset;
    if (smallOffset != offset || !AirArg_isValidIncrementIndexForm(smallOffset) || (memory->offset && memory->offset != smallOffset))
        return none;
    AirTmp sum = B3LowerToAir_tmp(l, address);
    append(Air_relaxedMoveForType(address->type), tmp(address->child[0]), AirArg_tmp(sum));
    commitInternal(address);
    return memory->offset ? AirArg_preIndex(sum, smallOffset) : AirArg_postIndex(sum, smallOffset);
}

static void lowerLoad(B3LowerToAir *l)
{
    B3Value *value = l->value;
    bool hasFence = B3LowerToAir_hasFence(value);
    if (!hasFence) {
        AirArg incrementArg = tryIncrementAddress(l, value->type);
        if (AirArg_isSet(&incrementArg)) {
            append(opcodeForInt(MoveWithIncrement, value->type), incrementArg, tmp(value));
            return;
        }
    }
    AirOpcode opcode = Air_moveForType(value->type);
    if (hasFence && !B3LowerToAir_isX86) {
        opcode = opcodeForInt(LoadAcq, value->type);
        if (opcode == Air_Oops)
            B3LowerToAir_stop(l, "a load of a fraction with a fence");
    }
    AirInst inst = trapping(l, AirInst_of(l->code, opcode, value, B3LowerToAir_addr(l, value, AddrRequestMode_NoRestriction), tmp(value)));
    inst.effects |= hasFence && B3LowerToAir_isX86;
    B3LowerToAir_appendInst(l, inst);
}

static void lowerNarrowLoad(B3LowerToAir *l, AirOpcode opcode, AirOpcode acquire)
{
    bool hasFence = B3LowerToAir_hasFence(l->value);
    if (hasFence && !B3LowerToAir_isX86)
        opcode = acquire;
    AirInst inst = trapping(l, AirInst_of(l->code, opcode, l->value, B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction), tmp(l->value)));
    inst.effects |= hasFence && B3LowerToAir_isX86;
    B3LowerToAir_appendInst(l, inst);
}

/// MultiplyAdd, MultiplySub, MultiplyNeg of arm64: `product` is a Mul that its user takes in. `addend` is NULL for MultiplyNeg. The first try is for two factors that are extended alike.
static bool tryAppendMultiply(B3LowerToAir *l, B3Value *product, B3Value *addend, AirOpcode opcode, AirOpcode wide, AirOpcode signExtend, AirOpcode zeroExtend)
{
    if (!isOpcode(product, B3_Mul) || !canBeInternal(product))
        return false;
    B3Value *left = product->child[0], *right = product->child[1];
    AirOpcode extending = Air_Oops;
    if (opcode == wide) {
        if (B3LowerToAir_isMergeableValue(l, left, B3_SExt32) && B3LowerToAir_isMergeableValue(l, right, B3_SExt32))
            extending = signExtend;
        else if (B3LowerToAir_isMergeableValue(l, left, B3_ZExt32) && B3LowerToAir_isMergeableValue(l, right, B3_ZExt32))
            extending = zeroExtend;
    }
    bool isExtending = addend ? isValidForm(extending, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp) : isValidForm(extending, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp);
    if (isExtending) {
        left = left->child[0];
        right = right->child[0];
        opcode = extending;
    } else {
        if (!(addend ? isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp) : isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)))
            return false;
        if (isLocked(left) || isLocked(right))
            return false;
    }
    if (addend)
        append(opcode, tmp(left), tmp(right), tmp(addend), tmp(l->value));
    else
        append(opcode, tmp(left), tmp(right), tmp(l->value));
    commitInternal(product);
    return true;
}

static bool tryAppendAddWithExtend(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (!B3LowerToAir_isARM64 || !canBeInternal(right) || isImm(left))
        return false;
    bool isZero = B3LowerToAir_isMergeableValue(l, right, B3_ZExt32);
    if (!isZero && !B3LowerToAir_isMergeableValue(l, right, B3_SExt32))
        return false;
    append(isZero ? Air_AddZeroExtend64 : Air_AddSignExtend64, tmp(left), tmp(right->child[0]), tmp(l->value));
    commitInternal(right);
    return true;
}

static void lowerAdd(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (B3LowerToAir_tryAppendLea(l))
        return;
    if (!isImm(right) || l->valueToTmp[right->index]) {
        AirOpcode opcode = opcodeForInt(MultiplyAdd, l->value->type);
        if (!isLocked(right) && tryAppendMultiply(l, left, right, opcode, Air_MultiplyAdd64, Air_MultiplyAddSignExtend32, Air_MultiplyAddZeroExtend32))
            return;
        if (!isLocked(left) && tryAppendMultiply(l, right, left, opcode, Air_MultiplyAdd64, Air_MultiplyAddSignExtend32, Air_MultiplyAddZeroExtend32))
            return;
    }
    if (B3LowerToAir_tryAppendBitOpWithShift(l, left, right, opcodeBasedOnShiftKind(Add, right)) || B3LowerToAir_tryAppendBitOpWithShift(l, right, left, opcodeBasedOnShiftKind(Add, left)))
        return;
    if (tryAppendAddWithExtend(l, left, right) || tryAppendAddWithExtend(l, right, left))
        return;
    appendBinOp(Air_Add32, Air_Add64, Air_AddDouble, Air_AddFloat, Commutative, left, right);
}

static void lowerSub(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if ((!isImm(right) || l->valueToTmp[right->index]) && !isLocked(left)
        && tryAppendMultiply(l, right, left, opcodeForInt(MultiplySub, l->value->type), Air_MultiplySub64, Air_MultiplySubSignExtend32, Air_MultiplySubZeroExtend32))
        return;
    if (B3LowerToAir_tryAppendBitOpWithShift(l, left, right, opcodeBasedOnShiftKind(Sub, right)))
        return;
    appendBinOp(Air_Sub32, Air_Sub64, Air_SubDouble, Air_SubFloat, NotCommutative, left, right);
}

static AirOpcode multiplyNegFor(B3Type type) { return B3LowerToAir_tryOpcodeForType(Air_MultiplyNeg32, Air_MultiplyNeg64, Air_MultiplyNegDouble, Air_MultiplyNegFloat, type); }

static void lowerMul(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (l->value->type == B3_Int64) {
        AirOpcode opcode = Air_Oops;
        if (B3LowerToAir_isMergeableValue(l, left, B3_SExt32) && B3LowerToAir_isMergeableValue(l, right, B3_SExt32))
            opcode = Air_MultiplySignExtend32;
        else if (B3LowerToAir_isMergeableValue(l, left, B3_ZExt32) && B3LowerToAir_isMergeableValue(l, right, B3_ZExt32))
            opcode = Air_MultiplyZeroExtend32;
        if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
            append(opcode, tmp(left->child[0]), tmp(right->child[0]), tmp(l->value));
            return;
        }
    }
    AirOpcode negated = multiplyNegFor(l->value->type);
    if (isValidForm(negated, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
        B3Value *neg = isOpcode(left, B3_Neg) && canBeInternal(left) ? left : isOpcode(right, B3_Neg) && canBeInternal(right) ? right : NULL;
        B3Value *other = neg == left ? right : left;
        if (neg && !isLocked(neg->child[0]) && !isLocked(other)) {
            append(negated, tmp(neg->child[0]), tmp(other), tmp(l->value));
            commitInternal(neg);
            return;
        }
    }
    appendBinOp(Air_Mul32, Air_Mul64, Air_MulDouble, Air_MulFloat, Commutative, left, right);
}

#if defined(__x86_64__) || defined(_M_X64)
static void appendX86Div(B3LowerToAir *l, bool isUnsigned, bool isRemainder)
{
    AirArg eax = lower_reg(X86_eax), edx = lower_reg(X86_edx);
    bool is32 = l->value->type == B3_Int32;
    append(Air_Move, tmp(l->value->child[0]), eax);
    if (isUnsigned)
        append(Air_Move, AirArg_imm(0), edx);
    else
        append(is32 ? Air_X86ConvertToDoubleWord32 : Air_X86ConvertToQuadWord64, eax, edx);
    append(isUnsigned ? (is32 ? Air_X86UDiv32 : Air_X86UDiv64) : is32 ? Air_X86Div32 : Air_X86Div64, eax, edx, tmp(l->value->child[1]));
    append(Air_Move, isRemainder ? edx : eax, tmp(l->value));
}

static void appendX86MulHigh(B3LowerToAir *l, AirOpcode opcode)
{
    AirArg eax = lower_reg(X86_eax), edx = lower_reg(X86_edx);
    append(Air_Move, tmp(l->value->child[1]), eax);
    append(opcode, tmp(l->value->child[0]), eax, edx);
    append(Air_Move, edx, tmp(l->value));
}
#endif

static void lowerMulHigh(B3LowerToAir *l, bool isUnsigned)
{
#if defined(__x86_64__) || defined(_M_X64)
    appendX86MulHigh(l, isUnsigned ? opcodeForInt(X86UMulHigh, l->value->type) : opcodeForInt(X86MulHigh, l->value->type));
#else
    B3Value *left = l->value->child[0], *right = l->value->child[1];
    if (isUnsigned)
        appendBinOp(Air_UMulHigh32, Air_UMulHigh64, Air_Oops, Air_Oops, NotCommutative, left, right);
    else
        appendBinOp(Air_MulHigh32, Air_MulHigh64, Air_Oops, Air_Oops, NotCommutative, left, right);
#endif
}

static void lowerDivision(B3LowerToAir *l)
{
    B3Value *value = l->value;
    bool isUnsigned = isOpcode(value, B3_UDiv) || isOpcode(value, B3_UMod), isRemainder = isOpcode(value, B3_Mod) || isOpcode(value, B3_UMod);
    if (B3LowerToAir_isX86 && value->kind.isChill)
        B3LowerToAir_stop(l, "lowerMacros has to take the chill one out");
#if defined(__x86_64__) || defined(_M_X64)
    if (B3Type_isInt(value->type)) {
        appendX86Div(l, isUnsigned, isRemainder);
        return;
    }
#endif
    if (isRemainder || (isUnsigned && !B3Type_isInt(value->type)))
        B3LowerToAir_stop(l, "lowerMacros has to take this one out");
    if (isUnsigned)
        appendBinOp(Air_UDiv32, Air_UDiv64, Air_Oops, Air_Oops, NotCommutative, value->child[0], value->child[1]);
    else
        appendBinOp(Air_Div32, Air_Div64, Air_DivDouble, Air_DivFloat, NotCommutative, value->child[0], value->child[1]);
}

static void lowerMinMax(B3LowerToAir *l, AirOpcode opcodeDouble, AirOpcode opcodeFloat)
{
    if (!B3LowerToAir_isARM64)
        B3LowerToAir_stop(l, "lowerMacros has to take this one out");
    append(l->value->type == B3_Float ? opcodeFloat : opcodeDouble, tmp(l->value->child[0]), tmp(l->value->child[1]), tmp(l->value));
}

/// n opcode (m ^ -1) in one instruction, arm64: BIC and ORN.
static bool tryAppendWithNot(B3LowerToAir *l, AirOpcode opcode, B3Value *left, B3Value *right)
{
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp) || !isOpcode(right, B3_BitXor))
        return false;
    B3Value *mValue = right->child[0];
    if (isLocked(left) || isLocked(mValue) || !B3Value_isInt(right->child[1], -1))
        return false;
    append(opcode, tmp(left), tmp(mValue), tmp(l->value));
    return true;
}

/// UBFX: (src >> lsb) & mask.
static bool tryAppendUBFX(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForInt(ExtractUnsignedBitfield, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_Tmp) || (!isOpcode(left, B3_ZShr) && !isOpcode(left, B3_SShr)))
        return false;
    B3Value *srcValue = left->child[0], *lsbValue = left->child[1];
    if (isLocked(srcValue) || !isShiftAmount(lsbValue) || !B3Value_hasInt(right))
        return false;
    uint64_t mask = (uint64_t)B3Value_asInt(right);
    if (!isLowMask(mask) || !isFieldInside((uint64_t)B3Value_asInt(lsbValue), bitCount(mask), datasizeOf(l)))
        return false;
    append(opcode, tmp(srcValue), imm(lsbValue), immForInt((int64_t)bitCount(mask)), tmp(l->value));
    return true;
}

static void lowerBitAnd(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (tryAppendUBFX(l, left, right))
        return;
    if (B3Value_isInt(right, 0xff)) {
        appendUnOp(Air_ZeroExtend8To32, Air_ZeroExtend8To32, Air_Oops, Air_Oops, left);
        return;
    }
    if (B3Value_isInt(right, 0xffff)) {
        appendUnOp(Air_ZeroExtend16To32, Air_ZeroExtend16To32, Air_Oops, Air_Oops, left);
        return;
    }
    if (B3Value_isInt64(right, 0xffffffff) || B3Value_isInt32(right, -1)) {
        appendUnOp(Air_Move32, Air_Move32, Air_Oops, Air_Oops, left);
        return;
    }
    AirOpcode clearBits = opcodeForInt(ClearBitsWithMask, l->value->type);
    if (tryAppendWithNot(l, clearBits, left, right) || tryAppendWithNot(l, clearBits, right, left))
        return;
    if (B3LowerToAir_tryAppendBitOpWithShift(l, left, right, opcodeBasedOnShiftKind(And, right)) || B3LowerToAir_tryAppendBitOpWithShift(l, right, left, opcodeBasedOnShiftKind(And, left)))
        return;
    appendBinOp(Air_And32, Air_And64, Air_AndDouble, Air_AndFloat, Commutative, left, right);
}

/// EXTR: ((n & mask) << highWidth) | (m >>> lowWidth), where both widths are the whole size and the mask has lowWidth ones.
static bool tryAppendEXTR(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForInt(ExtractRegister, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Imm, AirArg_Tmp) || !isOpcode(left, B3_Shl) || !isOpcode(left->child[0], B3_BitAnd) || !isOpcode(right, B3_ZShr))
        return false;
    B3Value *nValue = left->child[0]->child[0], *maskValue = left->child[0]->child[1], *highWidthValue = left->child[1];
    B3Value *mValue = right->child[0], *lowWidthValue = right->child[1];
    if (isLocked(nValue) || isLocked(mValue) || !B3Value_hasInt(maskValue) || !isShiftAmount(highWidthValue) || !isShiftAmount(lowWidthValue))
        return false;
    uint64_t mask = (uint64_t)B3Value_asInt(maskValue), highWidth = (uint64_t)B3Value_asInt(highWidthValue), lowWidth = (uint64_t)B3Value_asInt(lowWidthValue), datasize = datasizeOf(l);
    if (!isLowMask(mask) || !isFieldInside(lowWidth, highWidth, datasize) || lowWidth + highWidth != datasize || bitCount(mask) != lowWidth || lowWidth == datasize)
        return false;
    append(opcode, tmp(nValue), tmp(mValue), imm(lowWidthValue), tmp(l->value));
    return true;
}

/// BFI: ((n & mask1) << lsb) | (d & mask2). BFXIL: ((n >> lsb) & mask1) | (d & mask2). mask2 is the opposite of where the field goes.
static bool tryAppendBitfieldInsert(B3LowerToAir *l, bool isLowEnd, B3Value *left, B3Value *right)
{
    AirOpcode opcode = isLowEnd ? opcodeForInt(ExtractInsertBitfieldAtLowEnd, l->value->type) : opcodeForInt(InsertBitField, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_Tmp) || !isOpcode(right, B3_BitAnd))
        return false;
    if (!isOpcode(left, isLowEnd ? B3_BitAnd : B3_Shl) || !isOpcode(left->child[0], isLowEnd ? B3_ZShr : B3_BitAnd))
        return false;
    B3Value *inner = left->child[0], *nValue = inner->child[0], *dValue = right->child[0], *maskValue2 = right->child[1];
    B3Value *maskValue1 = isLowEnd ? left->child[1] : inner->child[1], *lsbValue = isLowEnd ? inner->child[1] : left->child[1];
    if (isLocked(nValue) || isLocked(dValue) || !B3Value_hasInt(maskValue1) || !isShiftAmount(lsbValue) || !B3Value_hasInt(maskValue2))
        return false;
    uint64_t lsb = (uint64_t)B3Value_asInt(lsbValue), mask1 = (uint64_t)B3Value_asInt(maskValue1), datasize = datasizeOf(l), width = bitCount(mask1);
    if (!isLowMask(mask1) || !isFieldInside(lsb, width, datasize) || !areOpposite(isLowEnd ? mask1 : mask1 << lsb, (uint64_t)B3Value_asInt(maskValue2), datasize))
        return false;
    AirArg result = tmp(l->value);
    append(Air_relaxedMoveForType(l->value->type), tmp(dValue), result);
    append(opcode, tmp(nValue), imm(lsbValue), immForInt((int64_t)width), result);
    return true;
}

static void lowerBitOr(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (tryAppendEXTR(l, left, right) || tryAppendEXTR(l, right, left))
        return;
    if (tryAppendBitfieldInsert(l, false, left, right) || tryAppendBitfieldInsert(l, false, right, left))
        return;
    if (tryAppendBitfieldInsert(l, true, left, right) || tryAppendBitfieldInsert(l, true, right, left))
        return;
    AirOpcode orNot = opcodeForInt(OrNot, l->value->type);
    if (tryAppendWithNot(l, orNot, left, right) || tryAppendWithNot(l, orNot, right, left))
        return;
    if (B3LowerToAir_tryAppendBitOpWithShift(l, left, right, opcodeBasedOnShiftKind(Or, right)) || B3LowerToAir_tryAppendBitOpWithShift(l, right, left, opcodeBasedOnShiftKind(Or, left)))
        return;
    appendBinOp(Air_Or32, Air_Or64, Air_OrDouble, Air_OrFloat, Commutative, left, right);
}

/// EON: n ^ (m ^ -1), also with m shifted by a number.
static bool tryAppendEON(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (!isOpcode(right, B3_BitXor) || isLocked(left) || !B3Value_isInt(right->child[1], -1))
        return false;
    B3Value *shiftValue = right->child[0];
    AirOpcode opcode = opcodeBasedOnShiftKind(XorNot, shiftValue);
    if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Imm, AirArg_Tmp) && canBeInternal(right)) {
        B3Value *mValue = shiftValue->child[0], *amountValue = shiftValue->child[1];
        if (canBeInternal(shiftValue) && !isLocked(mValue) && isShiftAmount(amountValue) && (uint64_t)B3Value_asInt(amountValue) < datasizeOf(l)) {
            append(opcode, tmp(left), tmp(mValue), imm(amountValue), tmp(l->value));
            commitInternal(right);
            commitInternal(shiftValue);
            return true;
        }
    }
    return tryAppendWithNot(l, opcodeForInt(XorNot, l->value->type), left, right);
}

static void lowerBitXor(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (B3Value_isInt(right, -1)) {
        appendUnOp(Air_Not32, Air_Not64, Air_Oops, Air_Oops, left);
        return;
    }
    if (B3Value_isInt(right, 1) && isOpcode(left, B3_AtomicWeakCAS) && canBeInternal(left) && !B3LowerToAir_crossesInterference(l, left)) {
        commitInternal(left);
        B3LowerToAir_appendCAS(l, left, true);
        return;
    }
    if (tryAppendEON(l, left, right) || tryAppendEON(l, right, left))
        return;
    if (B3LowerToAir_tryAppendBitOpWithShift(l, left, right, opcodeBasedOnShiftKind(Xor, right)) || B3LowerToAir_tryAppendBitOpWithShift(l, right, left, opcodeBasedOnShiftKind(Xor, left)))
        return;
    appendBinOp(Air_Xor32, Air_Xor64, Air_XorDouble, Air_XorFloat, Commutative, left, right);
}

/// UBFIZ: (n & mask) << lsb, and ZExt32(Trunc(n)) << lsb.
static bool tryAppendUBFIZ(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForInt(InsertUnsignedBitfieldInZero, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_Tmp) || !isShiftAmount(right) || !canBeInternal(left))
        return false;
    B3Value *nValue, *inner = NULL;
    uint64_t mask;
    if (isOpcode(left, B3_BitAnd)) {
        if (!B3Value_hasInt(left->child[1]))
            return false;
        nValue = left->child[0];
        mask = (uint64_t)B3Value_asInt(left->child[1]);
    } else if (isOpcode(left, B3_ZExt32) && isOpcode(left->child[0], B3_Trunc) && canBeInternal(left->child[0])) {
        inner = left->child[0];
        nValue = inner->child[0];
        mask = UINT32_MAX;
    } else
        return false;
    if (isLocked(nValue) || !isLowMask(mask) || !isFieldInside((uint64_t)B3Value_asInt(right), bitCount(mask), datasizeOf(l)))
        return false;
    append(opcode, tmp(nValue), imm(right), immForInt((int64_t)bitCount(mask)), tmp(l->value));
    commitInternal(inner);
    commitInternal(left);
    return true;
}

/// SBFIZ: SExt32(src) << lsb, and ((src << amount) >> amount) << lsb.
static bool tryAppendSBFIZ(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForInt(InsertSignedBitfieldInZero, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_Tmp))
        return false;
    if (isOpcode(left, B3_SExt32)) {
        if (!canBeInternal(left) || !isShiftAmount(right) || B3Value_asInt(right) > 32)
            return false;
        append(opcode, tmp(left->child[0]), imm(right), immForInt(32), tmp(l->value));
        commitInternal(left);
        return true;
    }
    if (!isOpcode(left, B3_SShr) || !isOpcode(left->child[0], B3_Shl))
        return false;
    B3Value *srcValue = left->child[0]->child[0], *amount1Value = left->child[0]->child[1], *amount2Value = left->child[1];
    if (isLocked(srcValue) || !isShiftAmount(amount1Value) || !isShiftAmount(amount2Value) || !isShiftAmount(right))
        return false;
    uint64_t amount = (uint64_t)B3Value_asInt(amount1Value), datasize = datasizeOf(l);
    if (amount >= datasize || amount != (uint64_t)B3Value_asInt(amount2Value) || !isFieldInside((uint64_t)B3Value_asInt(right), datasize - amount, datasize))
        return false;
    append(opcode, tmp(srcValue), imm(right), immForInt((int64_t)(datasize - amount)), tmp(l->value));
    return true;
}

static void lowerShl(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    if (tryAppendUBFIZ(l, left, right) || tryAppendSBFIZ(l, left, right))
        return;
    if (B3Value_isInt32(right, 1)) {
        appendBinOp(Air_Add32, Air_Add64, Air_AddDouble, Air_AddFloat, Commutative, left, left);
        return;
    }
    B3LowerToAir_appendShift(l, Air_Lshift32, Air_Lshift64, left, right);
}

/// SBFX: ((src >> lsb) << amount) >> amount, and (src << less) >> amount.
static bool tryAppendSBFX(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForInt(ExtractSignedBitfield, l->value->type);
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Imm, AirArg_Tmp) || !isOpcode(left, B3_Shl) || !isShiftAmount(right))
        return false;
    uint64_t datasize = datasizeOf(l), amount = (uint64_t)B3Value_asInt(right);
    if (amount >= datasize || !isShiftAmount(left->child[1]))
        return false;
    uint64_t leftAmount = (uint64_t)B3Value_asInt(left->child[1]), lsb;
    B3Value *srcValue = left->child[0];
    if (isOpcode(srcValue, B3_ZShr) || isOpcode(srcValue, B3_SShr)) {
        if (!isShiftAmount(srcValue->child[1]) || leftAmount != amount)
            return false;
        lsb = (uint64_t)B3Value_asInt(srcValue->child[1]);
        srcValue = srcValue->child[0];
    } else {
        if (amount <= leftAmount)
            return false;
        lsb = amount - leftAmount;
    }
    if (isLocked(srcValue) || !isFieldInside(lsb, datasize - amount, datasize))
        return false;
    append(opcode, tmp(srcValue), immForInt((int64_t)lsb), immForInt((int64_t)(datasize - amount)), tmp(l->value));
    return true;
}

/// The upper half of a product of two Int32, shifted: one multiplication with 64 bits and one shift, arm64.
static bool tryAppendShiftOfMulHigh(B3LowerToAir *l, B3Opcode mulHigh, AirOpcode multiply, AirOpcode shift, B3Value *left, B3Value *right)
{
    if (l->value->type != B3_Int32 || !isValidForm(multiply, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp) || !isOpcode(left, mulHigh) || !canBeInternal(left) || !isShiftAmount(right))
        return false;
    if (B3Value_asInt(right) >= 32)
        return false;
    AirArg beforeShift = AirArg_tmp(AirCode_newTmp(l->code, GP));
    append(multiply, tmp(left->child[0]), tmp(left->child[1]), beforeShift);
    append(shift, beforeShift, immForInt(B3Value_asInt(right) + 32), tmp(l->value));
    commitInternal(left);
    return true;
}

static void lowerStore(B3LowerToAir *l)
{
    B3Value *stored = l->value->child[0];
    AirArg incrementArg = tryIncrementAddress(l, stored->type);
    if (AirArg_isSet(&incrementArg)) {
        append(opcodeForInt(MoveWithIncrement, stored->type), tmp(stored), incrementArg);
        return;
    }
    if (canBeInternal(stored)) {
        bool matched = false;
        if (isOpcode(stored, B3_Add))
            matched = B3LowerToAir_tryAppendStoreBinOp(l, Air_Add32, Air_Add64, Commutative, stored->child[0], stored->child[1]);
        else if (isOpcode(stored, B3_Sub) && B3Value_isInt(stored->child[0], 0))
            matched = B3LowerToAir_tryAppendStoreUnOp(l, Air_Neg32, Air_Neg64, stored->child[1]);
        else if (isOpcode(stored, B3_Sub))
            matched = B3LowerToAir_tryAppendStoreBinOp(l, Air_Sub32, Air_Sub64, NotCommutative, stored->child[0], stored->child[1]);
        else if (isOpcode(stored, B3_BitAnd))
            matched = B3LowerToAir_tryAppendStoreBinOp(l, Air_And32, Air_And64, Commutative, stored->child[0], stored->child[1]);
        else if (isOpcode(stored, B3_BitXor) && B3Value_isInt(stored->child[1], -1))
            matched = B3LowerToAir_tryAppendStoreUnOp(l, Air_Not32, Air_Not64, stored->child[0]);
        else if (isOpcode(stored, B3_BitXor))
            matched = B3LowerToAir_tryAppendStoreBinOp(l, Air_Xor32, Air_Xor64, Commutative, stored->child[0], stored->child[1]);
        if (matched) {
            commitInternal(stored);
            return;
        }
    }
    B3LowerToAir_appendStore(l, l->value, B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction));
}

static void lowerNarrowStore(B3LowerToAir *l, AirOpcode add)
{
    B3Value *stored = l->value->child[0];
    if (canBeInternal(stored) && isOpcode(stored, B3_Add) && B3LowerToAir_tryAppendStoreBinOp(l, add, Air_Oops, Commutative, stored->child[0], stored->child[1])) {
        commitInternal(stored);
        return;
    }
    B3LowerToAir_appendStore(l, l->value, B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction));
}

static void lowerFence(B3LowerToAir *l)
{
    const B3FenceValue *fence = (const B3FenceValue *)l->value;
    bool writes = fence->write.begin != fence->write.end, reads = fence->read.begin != fence->read.end;
    if (writes || reads)
        lower_appendBare(!writes ? Air_StoreFence : !reads ? Air_LoadFence : Air_MemoryFence);
}

static void lowerConstFloat(B3LowerToAir *l)
{
    uint32_t bits = (uint32_t)((const B3ConstValue *)l->value)->i32;
    if (AirArg_isValidFPImm32Form(bits)) {
        append(Air_MoveFloat, AirArg_fpImm32(bits), tmp(l->value));
        return;
    }
    AirArg scratch = AirArg_tmp(AirCode_newTmp(l->code, GP));
    append(Air_Move, AirArg_isValidImmForm(bits) ? AirArg_imm(bits) : AirArg_bigImm(bits), scratch);
    append(Air_Move32ToFloat, scratch, tmp(l->value));
}

/// The parts of a value: itself, or those of a tuple. Its names come with it, for a Phi those of the value behind it.
typedef struct Parts { const B3Type *types; const AirTmp *tmps; uint32_t count; } Parts;
static Parts partsOf(B3LowerToAir *l, B3Value *value)
{
    if (!B3Type_isTuple(value->type)) {
        B3LowerToAir_tmp(l, value);
        return (Parts){ &value->type, &l->valueToTmp[value->index], 1 };
    }
    __auto_type tuple = &l->proc->tuples.data[value->type & ~(uint32_t)B3_Tuple];
    return (Parts){ tuple->types, B3LowerToAir_tmpsForTuple(l, value), tuple->count };
}

static void lowerBottomTuple(B3LowerToAir *l)
{
    Parts parts = partsOf(l, l->value);
    for (uint32_t i = 0; i < parts.count; i++) {
        AirArg zero = B3Type_isInt(parts.types[i]) ? AirArg_imm(0) : parts.types[i] == B3_Float ? AirArg_fpImm32(0) : parts.types[i] == B3_Double ? AirArg_fpImm64(0) : AirArg_fpImm128(0, 0);
        append(Air_relaxedMoveForType(parts.types[i]), zero, AirArg_tmp(parts.tmps[i]));
    }
}

static void lowerConversionOfUnsigned(B3LowerToAir *l, AirOpcode fromUnsigned, AirOpcode opcode32, AirOpcode opcode64)
{
    B3Value *child = l->value->child[0];
    if (isValidForm(fromUnsigned, AirArg_Tmp, AirArg_Tmp) && isOpcode(child, B3_ZExt32) && canBeInternal(child)) {
        append(fromUnsigned, tmp(child->child[0]), tmp(l->value));
        commitInternal(child);
        return;
    }
    appendUnOp(opcode32, opcode64, Air_Oops, Air_Oops, child);
}

static void lowerCCall(B3LowerToAir *l)
{
    B3Value *value = l->value;
    B3CCallValue *cCall = (B3CCallValue *)value;
    uint32_t count = B3Value_numChildren(value);
    B3Value **children = B3Value_children(value);
    if (l->isRare && l->code->optLevel >= 2) {
        B3AirArgs args = { 0 };
        Vector_append(l->arena, &args, AirArg_special(AirCode_cCallSpecial(l->code)));
        Vector_append(l->arena, &args, tmp(children[0]));
        if (value->type != B3_Void) {
            Parts results = partsOf(l, value);
            for (uint32_t i = 0; i < results.count; i++)
                Vector_append(l->arena, &args, AirArg_tmp(results.tmps[i]));
        }
        for (uint32_t i = 1; i < count; i++)
            Vector_append(l->arena, &args, B3LowerToAir_immOrTmp(l, children[i]));
        B3LowerToAir_appendPatch(l, Air_ColdCCall, value, &args);
        return;
    }

    AirArg *destinations = Arena_allocate(l->arena, count * sizeof *destinations);
    Air_computeCCallingConvention(l->code, cCall, destinations);
    uint32_t resultCount = Air_cCallResultCount(l->code, cCall);
    Parts results = { 0 };
    if (resultCount)
        results = partsOf(l, value);
    AirShufflePair *pairs = Arena_allocate(l->arena, count * sizeof *pairs);
    bool hasRegisterSource = false;
    for (uint32_t i = 1; i < count; i++) {
        pairs[i] = (AirShufflePair){ B3LowerToAir_immOrTmp(l, children[i]), destinations[i], Air_cCallArgumentRegisterWidth(children[i]->type) };
        hasRegisterSource |= AirArg_isReg(&pairs[i].from);
    }
    if (hasRegisterSource)
        B3LowerToAir_appendInst(l, Air_createShuffle(l->code, value, pairs + 1, count - 1));
    else {
        for (uint32_t round = 0; round < 2; round++) {
            for (uint32_t i = 1; i < count; i++) {
                if (AirArg_isMemory(&pairs[i].to) != !round)
                    continue;
                AirInst insts[2];
                uint32_t numInsts = AirShufflePair_insts(l->code, &pairs[i], value, insts);
                for (uint32_t j = 0; j < numInsts; j++)
                    B3LowerToAir_appendInst(l, insts[j]);
            }
        }
    }
    destinations[0] = tmp(children[0]);
    B3LowerToAir_appendInst(l, Air_buildCCall(l->code, value, destinations, count));
    bool isTuple = B3Type_isTuple(value->type);
    for (uint32_t i = 0; i < resultCount; i++)
        append(isTuple ? Air_Move : Air_moveForType(value->type), AirArg_tmp(Air_cCallResult(l->code, cCall, i)), AirArg_tmp(results.tmps[i]));
}

static void lowerPatchpoint(B3LowerToAir *l)
{
    B3PatchpointValue *patchpoint = (B3PatchpointValue *)l->value;
    B3AirArgs args = { 0 };
    Vector(AirInst) after = { 0 };
    Vector_append(l->arena, &args, AirArg_special(AirCode_patchpointSpecial(l->code)));
    Parts results = { 0 };
    if (l->value->type != B3_Void)
        results = partsOf(l, l->value);
    for (uint32_t i = 0; i < results.count; i++) {
        B3ValueRep rep = patchpoint->resultConstraints.data[i];
        AirArg result = AirArg_tmp(results.tmps[i]);
        switch ((B3ValueRepKind)rep.kind) {
        case B3ValueRep_WarmAny:
        case B3ValueRep_ColdAny:
        case B3ValueRep_LateColdAny:
        case B3ValueRep_SomeRegister:
        case B3ValueRep_SomeEarlyRegister:
        case B3ValueRep_SomeLateRegister:
            Vector_append(l->arena, &args, result);
            break;
        case B3ValueRep_Register:
            Vector_append(l->arena, &args, lower_reg(rep.reg));
            Vector_append(l->arena, &after, AirInst_of(l->code, Air_relaxedMoveForType(results.types[i]), l->value, lower_reg(rep.reg), result));
            break;
        case B3ValueRep_StackArgument:
            Vector_append(l->arena, &args, AirArg_callArg(rep.offset));
            Vector_append(l->arena, &after, AirInst_of(l->code, Air_moveForType(results.types[i]), l->value, AirArg_callArg(rep.offset), result));
            break;
        case B3ValueRep_SomeRegisterWithClobber:
        case B3ValueRep_LateRegister:
        case B3ValueRep_Stack:
        case B3ValueRep_Constant:
            B3LowerToAir_stop(l, "nobody can ask this of a result");
        }
    }
    B3LowerToAir_fillStackmap(l, &args, &patchpoint->stackmap, 0);
    Vector_for(&patchpoint->resultConstraints, i) {
        B3ValueRep rep = patchpoint->resultConstraints.data[i];
        if (rep.kind == B3ValueRep_Register || rep.kind == B3ValueRep_LateRegister) {
            patchpoint->stackmap.lateClobbered.bits &= ~RegisterSet_bit(rep.reg);
            patchpoint->stackmap.lateClobbered.upper &= ~RegisterSet_bit(rep.reg);
        }
    }
    for (uint32_t i = patchpoint->numGPScratchRegisters; i--;)
        Vector_append(l->arena, &args, AirArg_tmp(AirCode_newTmp(l->code, GP)));
    for (uint32_t i = patchpoint->numFPScratchRegisters; i--;)
        Vector_append(l->arena, &args, AirArg_tmp(AirCode_newTmp(l->code, FP)));
    B3LowerToAir_appendPatch(l, Air_Patch, l->value, &args);
    Vector_for(&after, i)
        B3LowerToAir_appendInst(l, after.data[i]);
}

static void lowerUpsilon(B3LowerToAir *l)
{
    B3Value *value = l->value->child[0], *phi = ((B3UpsilonValue *)l->value)->phi;
    if (!B3Type_isTuple(value->type)) {
        B3LowerToAir_moveToTmp(l, Air_relaxedMoveForType(value->type), B3LowerToAir_immOrTmpOrZeroReg(l, value), l->phiToTmp[phi->index]);
        return;
    }
    Parts parts = partsOf(l, value);
    for (uint32_t i = 0; i < parts.count; i++)
        append(Air_relaxedMoveForType(parts.types[i]), AirArg_tmp(parts.tmps[i]), AirArg_tmp(l->tuplePhiToTmps[phi->index][i]));
}

/// The value of a Phi is copied where the Phi stands: an Upsilon behind it may write the Phi while the old value is still wanted.
static void lowerPhi(B3LowerToAir *l)
{
    Parts parts = partsOf(l, l->value);
    const AirTmp *phiTmps = B3Type_isTuple(l->value->type) ? l->tuplePhiToTmps[l->value->index] : &l->phiToTmp[l->value->index];
    for (uint32_t i = 0; i < parts.count; i++)
        append(Air_relaxedMoveForType(parts.types[i]), AirArg_tmp(phiTmps[i]), AirArg_tmp(parts.tmps[i]));
}

static void lowerReturn(B3LowerToAir *l)
{
    if (!B3Value_numChildren(l->value)) {
        lower_appendBare(Air_RetVoid);
        return;
    }
    B3Value *value = l->value->child[0];
    if (B3Type_isInt(value->type)) {
        B3LowerToAir_moveToTmp(l, Air_Move, B3LowerToAir_immOrTmpOrZeroReg(l, value), AirTmp_fromReg(returnValueGPR));
        append(value->type == B3_Int32 ? Air_Ret32 : Air_Ret64, lower_reg(returnValueGPR));
        return;
    }
    B3_check(B3Type_isFloat(value->type), "a return of this type");
    append(Air_moveForType(value->type), tmp(value), lower_reg(returnValueFPR));
    append(value->type == B3_Float ? Air_RetFloat : Air_RetDouble, lower_reg(returnValueFPR));
}

static void lower(B3LowerToAir *l)
{
    B3Value *value = l->value, *left = value->child[0], *right = value->child[1];
    switch ((B3Opcode)value->kind.opcode) {
    case B3_Nop:
        return;
    case B3_Load:
        lowerLoad(l);
        return;
    case B3_Load8S:
        lowerNarrowLoad(l, Air_Load8SignedExtendTo32, Air_LoadAcq8SignedExtendTo32);
        return;
    case B3_Load8Z:
        lowerNarrowLoad(l, Air_Load8, Air_LoadAcq8);
        return;
    case B3_Load16S:
        lowerNarrowLoad(l, Air_Load16SignedExtendTo32, Air_LoadAcq16SignedExtendTo32);
        return;
    case B3_Load16Z:
        lowerNarrowLoad(l, Air_Load16, Air_LoadAcq16);
        return;
    case B3_Add:
        lowerAdd(l, left, right);
        return;
    case B3_Sub:
        lowerSub(l, left, right);
        return;
    case B3_Neg:
        if (!tryAppendMultiply(l, left, NULL, multiplyNegFor(value->type), Air_MultiplyNeg64, Air_MultiplyNegSignExtend32, Air_MultiplyNegZeroExtend32))
            appendUnOp(Air_Neg32, Air_Neg64, Air_NegateDouble, Air_NegateFloat, left);
        return;
    case B3_Mul:
        lowerMul(l, left, right);
        return;
    case B3_MulHigh:
        lowerMulHigh(l, false);
        return;
    case B3_UMulHigh:
        lowerMulHigh(l, true);
        return;
    B3_CASES_DIVISION:
        lowerDivision(l);
        return;
    case B3_FMin:
        lowerMinMax(l, Air_DoubleMin, Air_FloatMin);
        return;
    case B3_FMax:
        lowerMinMax(l, Air_DoubleMax, Air_FloatMax);
        return;
    case B3_BitAnd:
        lowerBitAnd(l, left, right);
        return;
    case B3_BitOr:
        lowerBitOr(l, left, right);
        return;
    case B3_BitXor:
        lowerBitXor(l, left, right);
        return;
    case B3_Depend:
        if (!B3LowerToAir_isARM64)
            B3LowerToAir_stop(l, "only arm64 has it");
        appendUnOp(Air_Depend32, Air_Depend64, Air_Oops, Air_Oops, left);
        return;
    case B3_Shl:
        lowerShl(l, left, right);
        return;
    case B3_SShr:
        if (!tryAppendSBFX(l, left, right) && !tryAppendShiftOfMulHigh(l, B3_MulHigh, Air_MultiplySignExtend32, Air_Rshift64, left, right))
            B3LowerToAir_appendShift(l, Air_Rshift32, Air_Rshift64, left, right);
        return;
    case B3_ZShr:
        if (!tryAppendShiftOfMulHigh(l, B3_UMulHigh, Air_MultiplyZeroExtend32, Air_Urshift64, left, right))
            B3LowerToAir_appendShift(l, Air_Urshift32, Air_Urshift64, left, right);
        return;
    case B3_RotR:
        B3LowerToAir_appendShift(l, Air_RotateRight32, Air_RotateRight64, left, right);
        return;
    case B3_RotL:
        B3LowerToAir_appendShift(l, Air_RotateLeft32, Air_RotateLeft64, left, right);
        return;
    case B3_Clz:
        appendUnOp(Air_CountLeadingZeros32, Air_CountLeadingZeros64, Air_Oops, Air_Oops, left);
        return;
    case B3_Abs:
        if (B3LowerToAir_isX86)
            B3LowerToAir_stop(l, "lowerMacros has to take this one out");
        appendUnOp(Air_Oops, Air_Oops, Air_AbsDouble, Air_AbsFloat, left);
        return;
    case B3_Ceil:
        appendUnOp(Air_Oops, Air_Oops, Air_CeilDouble, Air_CeilFloat, left);
        return;
    case B3_Floor:
        appendUnOp(Air_Oops, Air_Oops, Air_FloorDouble, Air_FloorFloat, left);
        return;
    case B3_FTrunc:
        appendUnOp(Air_Oops, Air_Oops, Air_TruncDouble, Air_TruncFloat, left);
        return;
    case B3_Sqrt:
        appendUnOp(Air_Oops, Air_Oops, Air_SqrtDouble, Air_SqrtFloat, left);
        return;
    case B3_BitwiseCast:
        appendUnOp(Air_Move32ToFloat, Air_Move64ToDouble, Air_MoveDoubleTo64, Air_MoveFloatTo32, left);
        return;
    case B3_Store:
        lowerStore(l);
        return;
    case B3_Store8:
        lowerNarrowStore(l, Air_Add8);
        return;
    case B3_Store16:
        lowerNarrowStore(l, Air_Add16);
        return;
    case B3_PurifyNaN:
    case B3_MemoryMove:
    B3_CASES_MEMORY_FILL:
        B3LowerToAir_stop(l, "lowerMacros has to take this one out");
    case B3_Fence:
        lowerFence(l);
        return;
    case B3_Trunc:
    case B3_Identity:
    case B3_Opaque:
        B3_check(B3LowerToAir_tmp(l, left) == B3LowerToAir_tmp(l, value), "a copy with a name of its own");
        return;
    case B3_SExt8:
        appendUnOp(Air_SignExtend8To32, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_SExt16:
        appendUnOp(Air_SignExtend16To32, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_SExt8To64:
        appendUnOp(Air_SignExtend8To64, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_SExt16To64:
        appendUnOp(Air_SignExtend16To64, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_ZExt32:
        appendUnOp(Air_Move32, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_SExt32:
        appendUnOp(Air_SignExtend32To64, Air_Oops, Air_Oops, Air_Oops, left);
        return;
    case B3_FloatToDouble:
        appendUnOp(Air_Oops, Air_Oops, Air_Oops, Air_ConvertFloatToDouble, left);
        return;
    case B3_DoubleToFloat:
        appendUnOp(Air_Oops, Air_Oops, Air_ConvertDoubleToFloat, Air_Oops, left);
        return;
    case B3_IToD:
        lowerConversionOfUnsigned(l, Air_ConvertUInt32ToDouble, Air_ConvertInt32ToDouble, Air_ConvertInt64ToDouble);
        return;
    case B3_IToF:
        lowerConversionOfUnsigned(l, Air_ConvertUInt32ToFloat, Air_ConvertInt32ToFloat, Air_ConvertInt64ToFloat);
        return;
    case B3_ArgumentReg:
        Vector_append(l->arena, &l->prologue, AirInst_of(l->code, Air_moveForType(value->type), value, lower_reg(((B3ArgumentRegValue *)value)->reg), tmp(value)));
        return;
    case B3_Const32:
    case B3_Const64:
        append(Air_Move, isImm(value) ? imm(value) : AirArg_bigImm(B3Value_asInt(value)), tmp(value));
        return;
    case B3_ConstDouble:
        append(Air_MoveDouble, AirArg_fpImm64(((B3ConstValue *)value)->i64), tmp(value));
        return;
    case B3_ConstFloat:
        lowerConstFloat(l);
        return;
    case B3_BottomTuple:
        lowerBottomTuple(l);
        return;
    case B3_FramePointer:
        B3_check(B3LowerToAir_tmp(l, value) == AirTmp_fromReg(callFrameRegister), "a frame pointer with a name of its own");
        return;
    case B3_SlotBase:
        append(Air_Lea64, AirArg_stack(((B3SlotBaseValue *)value)->slot, 0), tmp(value));
        return;
    B3_CASES_COMPARE:
        B3LowerToAir_lowerComparison(l);
        return;
    case B3_Select:
        B3LowerToAir_lowerSelect(l);
        return;
    case B3_CCall:
        lowerCCall(l);
        return;
    case B3_Patchpoint:
        lowerPatchpoint(l);
        return;
    case B3_Extract:
        append(Air_relaxedMoveForType(value->type), AirArg_tmp(B3LowerToAir_tmpsForTuple(l, left)[((B3ExtractValue *)value)->index]), tmp(value));
        return;
    B3_CASES_CHECK_MATH:
        B3LowerToAir_lowerCheckMath(l);
        return;
    case B3_Check:
        B3LowerToAir_lowerCheck(l);
        return;
    case B3_Upsilon:
        lowerUpsilon(l);
        return;
    case B3_Phi:
        lowerPhi(l);
        return;
    case B3_Branch:
        B3LowerToAir_lowerBranch(l);
        return;
    case B3_Jump:
        lower_appendBare(Air_Jump);
        return;
    case B3_Return:
        lowerReturn(l);
        return;
    case B3_Oops:
        lower_appendBare(Air_Oops);
        return;
    case B3_EntrySwitch:
        lower_appendBare(Air_EntrySwitch);
        return;
    B3_CASES_ATOMIC:
        B3LowerToAir_lowerAtomic(l);
        return;
    case B3_Set:
    case B3_Get:
        B3LowerToAir_stop(l, "fixSSA has to take this one out");
    case B3_Switch:
        B3LowerToAir_stop(l, "lowerMacros has to take this one out");
    case B3_Const128:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    B3_CASES_VECTOR:
        B3LowerToAir_stop(l, "vectors and WebAssembly are part W");
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("lowerToAir: no opcode");
}

void B3LowerToAir_finishAppendingInstructions(B3LowerToAir *l, AirBasicBlock *target)
{
    Vector_reserve(target->arena, &target->insts, target->insts.size + l->insts.size);
    uint32_t end = l->insts.size;
    for (uint32_t i = l->starts.size; i--;) {
        uint32_t start = l->starts.data[i];
        for (uint32_t j = start; j < end; j++)
            AirBasicBlock_append(target, l->insts.data[j]);
        end = start;
    }
    l->insts.size = 0;
    l->starts.size = 0;
}

AirBasicBlock *B3LowerToAir_newBlock(B3LowerToAir *l)
{
    Arena *arena = l->code->arena;
    const AirBasicBlock *after = l->blockToBlock[l->block->index];
    AirBasicBlock *block = Arena_allocate(arena, sizeof *block);
    block->index = UINT32_MAX;
    block->arena = arena;
    block->frequency = after->frequency;
    __typeof__(*l->blockInsertionSet.insertions.data) insertion = { after->index + 1, block };
    Vector_append(arena, &l->blockInsertionSet.insertions, insertion);
    return block;
}

void B3LowerToAir_splitBlock(B3LowerToAir *l, AirBasicBlock **previous, AirBasicBlock **next)
{
    AirBasicBlock *block = l->blockToBlock[l->block->index];
    *previous = block;
    *next = B3LowerToAir_newBlock(l);
    B3LowerToAir_finishAppendingInstructions(l, *next);
    (*next)->successors = block->successors;
    block->successors = (__typeof__(block->successors)){ 0 };
    Vector_append(l->arena, &l->starts, 0);
}

static AirTmp *newTupleTmps(B3LowerToAir *l, B3Type type)
{
    __auto_type tuple = &l->proc->tuples.data[type & ~(uint32_t)B3_Tuple];
    AirTmp *tmps = Arena_allocate(l->arena, tuple->count * sizeof *tmps);
    for (uint32_t i = 0; i < tuple->count; i++)
        tmps[i] = AirCode_newTmp(l->code, B3Type_bank(tuple->types[i]));
    return tmps;
}

static void makeTmps(B3LowerToAir *l)
{
    Vector_for(&l->proc->values, i) {
        B3Value *value = l->proc->values.data[i];
        if (!value)
            continue;
        if (B3Type_isTuple(value->type)) {
            if (isOpcode(value, B3_Phi))
                l->tuplePhiToTmps[i] = newTupleTmps(l, value->type);
            l->tupleValueToTmps[i] = newTupleTmps(l, value->type);
        } else if (isOpcode(value, B3_Phi))
            l->phiToTmp[i] = AirCode_newTmp(l->code, B3Type_bank(value->type));
    }
}

/// Blocks that a way without a rare edge leads to.
static BitVector findFastBlocks(B3LowerToAir *l)
{
    BitVector saw = { 0 };
    Vector(B3BasicBlock *) worklist = { 0 };
    Vector_append(l->arena, &worklist, l->proc->blocks.data[0]);
    BitVector_set(l->arena, &saw, 0);
    while (worklist.size) {
        B3BasicBlock *block = Vector_takeLast(&worklist);
        Vector_for(&block->successors, i) {
            B3FrequentedBlock successor = block->successors.data[i];
            if (successor.frequency == FrequencyClass_Rare || BitVector_get(&saw, successor.block->index))
                continue;
            BitVector_set(l->arena, &saw, successor.block->index);
            Vector_append(l->arena, &worklist, successor.block);
        }
    }
    return saw;
}

static void lowerBlock(B3LowerToAir *l, B3BasicBlock *block)
{
    AirBasicBlock *target = l->blockToBlock[block->index];
    l->block = block;
    Vector_for(&block->successors, i) {
        B3FrequentedBlock successor = block->successors.data[i];
        AirFrequentedBlock airSuccessor = { l->blockToBlock[successor.block->index], successor.frequency };
        Vector_append(target->arena, &target->successors, airSuccessor);
    }
    for (uint32_t i = block->values.size; i--;) {
        l->index = i;
        l->value = block->values.data[i];
        if (isLocked(l->value))
            continue;
        Vector_append(l->arena, &l->starts, l->insts.size);
        lower(l);
    }
    B3LowerToAir_finishAppendingInstructions(l, target);
}

static void run(B3LowerToAir *l)
{
    B3Procedure *p = l->proc;
    Vector_for(&p->blocks, i) {
        if (p->blocks.data[i])
            l->blockToBlock[i] = AirCode_addBlock(l->code, p->blocks.data[i]->frequency);
    }
    makeTmps(l);
    B3_check(!p->variables.size, "fixSSA has to take the variables out");
    BitVector fastBlocks = findFastBlocks(l);
    B3Procedure_resetValueOwners(p);
    CFG cfg = B3Procedure_cfg(p);
    NodeList order = { 0 };
    CFG_blocksInPreOrder(l->arena, &cfg, &order);
    Vector_for(&order, i) {
        l->isRare = !BitVector_get(&fastBlocks, order.data[i]);
        lowerBlock(l, p->blocks.data[order.data[i]]);
    }
    AirBlockInsertionSet_execute(&l->blockInsertionSet);
    AirInsertionSet insertionSet = { .code = l->code };
    Vector_for(&l->prologue, i)
        AirInsertionSet_insertInst(&insertionSet, 0, 0, l->prologue.data[i]);
    AirInsertionSet_execute(&insertionSet, l->code->blocks.data[0]);
}

void B3_lowerToAir(B3Procedure *p)
{
    B3PhaseScope_begin(p, "lowerToAir");
    Arena arena;
    Arena_begin(&arena);
    size_t numValues = p->values.size;
    AirCode *code = p->code ? p->code : AirCode_new(p);
    B3LowerToAir l = {
        .proc = p, .code = code, .arena = &arena,
        .valueToTmp = Arena_allocate(&arena, numValues * sizeof(AirTmp)), .phiToTmp = Arena_allocate(&arena, numValues * sizeof(AirTmp)),
        .tupleValueToTmps = Arena_allocate(&arena, numValues * sizeof(AirTmp *)), .tuplePhiToTmps = Arena_allocate(&arena, numValues * sizeof(AirTmp *)),
        .blockToBlock = Arena_allocate(&arena, p->blocks.size * sizeof(AirBasicBlock *)),
        .useCounts = B3UseCounts_new(p), .phiChildren = B3PhiChildren_new(p), .dominators = B3Procedure_dominators(p), .blockInsertionSet = { .code = code },
    };
    run(&l);
    Arena_end(&arena);
    B3PhaseScope_end(p);
}
