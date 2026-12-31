/// JavaScriptCore: b3/B3LowerToAir.cpp (BSD, two clauses). Written anew in C. Operands, addresses, and the search for a form that the machine has.
#include "B3LowerToAir.h"

#define isValidForm(...) Air_isValidFormOf(__VA_ARGS__)

_Noreturn void B3LowerToAir_stop(const B3LowerToAir *l, const char *why)
{
    fprintf(stderr, "B3: lowerToAir: %s (@%u): %s\n", B3Opcode_name(l->value->kind.opcode), l->value->index, why);
    abort();
}

AirOpcode Air_moveForType(B3Type type)
{
    switch (type) {
    case B3_Int32:
        return Air_Move32;
    case B3_Int64:
        return Air_Move;
    case B3_Float:
        return Air_MoveFloat;
    case B3_Double:
        return Air_MoveDouble;
    case B3_V128:
        return Air_MoveVector;
    }
    B3_unreachable("no move for this type");
}

AirOpcode Air_relaxedMoveForType(B3Type type) { return type == B3_Int32 ? Air_Move : Air_moveForType(type); }

Width B3LowerToAir_accessWidth(B3Value *v)
{
    switch ((B3Opcode)v->kind.opcode) {
    case B3_Load8Z:
    case B3_Load8S:
    case B3_Store8:
        return Width8;
    case B3_Load16Z:
    case B3_Load16S:
    case B3_Store16:
        return Width16;
    case B3_Load:
        return B3Type_width(v->type);
    case B3_Store:
        return B3Type_width(v->child[0]->type);
    B3_CASES_ATOMIC:
        return (Width)((B3MemoryValue *)v)->accessWidth;
    B3_CASES_CONSTANT:
    B3_CASES_COMPARE:
    B3_CASES_DIVISION:
    B3_CASES_BINARY:
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    B3_CASES_MEMORY_FILL:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_Select:
    case B3_WasmAddress:
    case B3_MemoryMove:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Check:
    case B3_WasmBoundsCheck:
    case B3_Upsilon:
    case B3_Phi:
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("accessWidth of something that is no access");
}

AirArg B3ArgPromise_consume(B3LowerToAir *l, const B3ArgPromise *p)
{
    if (!AirArg_isSet(&p->arg) && p->value)
        return lower_tmp(p->value);
    B3LowerToAir_commitInternal(l, p->value);
    return p->arg;
}

static bool shouldCopyPropagate(const B3Value *value)
{
    return value->kind.opcode == B3_Trunc || value->kind.opcode == B3_Identity || value->kind.opcode == B3_Opaque;
}

static bool isFastConstant(const B3Procedure *p, const B3Value *value)
{
    if (!p->fastConstants.size || !B3Value_isConstant(value))
        return false;
    B3ValueKey key = B3Value_key(value);
    return KeyMap_find(&p->fastConstants, B3ValueKey_hash(&key), &key);
}

AirTmp B3LowerToAir_tmp(B3LowerToAir *l, B3Value *value)
{
    AirTmp *tmp = &l->valueToTmp[value->index];
    if (*tmp)
        return *tmp;
    while (shouldCopyPropagate(value))
        value = value->child[0];
    if (value->kind.opcode == B3_FramePointer)
        return AirTmp_fromReg(callFrameRegister);
    AirTmp *realTmp = &l->valueToTmp[value->index];
    if (!*realTmp) {
        *realTmp = AirCode_newTmp(l->code, B3Type_bank(value->type));
        if (isFastConstant(l->proc, value))
            AirCode_addFastTmp(l->code, *realTmp);
    }
    return *tmp = *realTmp;
}

const AirTmp *B3LowerToAir_tmpsForTuple(B3LowerToAir *l, B3Value *tupleValue)
{
    const AirTmp *tmps = l->tupleValueToTmps[tupleValue->index];
    B3_check(tmps, "a tuple that nobody makes");
    return tmps;
}

bool B3LowerToAir_canBeInternal(const B3LowerToAir *l, const B3Value *value)
{
    return !l->valueToTmp[value->index] && l->useCounts.counts[value->index].numUses == 1;
}

void B3LowerToAir_commitInternal(B3LowerToAir *l, const B3Value *value)
{
    if (value)
        BitVector_set(l->arena, &l->locked, value->index);
}

bool B3LowerToAir_crossesInterference(const B3LowerToAir *l, const B3Value *value)
{
    if (value->owner != l->value->owner)
        return true;
    B3Effects effects = B3Value_effects(value);
    for (uint32_t i = l->index; i--;) {
        const B3Value *otherValue = l->block->values.data[i];
        if (otherValue == value)
            return false;
        B3Effects otherEffects = B3Value_effects(otherValue);
        if (B3Effects_interferes(&effects, &otherEffects))
            return true;
    }
    B3_unreachable("a value that does not stand in front of its user");
}

bool B3LowerToAir_isMergeableValue(const B3LowerToAir *l, const B3Value *value, B3Opcode opcode)
{
    return value->kind.opcode == opcode && !B3LowerToAir_isLocked(l, value->child[0]);
}

AirArg B3LowerToAir_indexArg(B3LowerToAir *l, AirTmp base, B3Value *index, int logScale, int32_t offset)
{
    if (B3LowerToAir_isARM64) {
        if (B3LowerToAir_isMergeableValue(l, index, B3_ZExt32))
            return AirArg_index(base, B3LowerToAir_tmp(l, index->child[0]), logScale, offset, AirArgExtend_ZExt32);
        if (B3LowerToAir_isMergeableValue(l, index, B3_SExt32))
            return AirArg_index(base, B3LowerToAir_tmp(l, index->child[0]), logScale, offset, AirArgExtend_SExt32);
    }
    return AirArg_index(base, B3LowerToAir_tmp(l, index), logScale, offset, AirArgExtend_None);
}

static bool isValidIndexForm(int logScale, int32_t offset, int width)
{
    if (width != Air_anyWidth)
        return AirArg_isValidIndexForm(logScale, offset, (Width)width);
    if (B3LowerToAir_isX86)
        return AirArg_isValidIndexForm(logScale, offset, Width64);
    return !offset;
}

int B3LowerToAir_scaleForShl(const B3Value *shl, int32_t offset, int width)
{
    if (shl->kind.opcode != B3_Shl || shl->child[1]->kind.opcode != B3_Const32)
        return -1;
    int logScale = ((const B3ConstValue *)shl->child[1])->i32 & (shl->type == B3_Int32 ? 31 : 63);
    if (logScale > TimesEight || !isValidIndexForm(logScale, offset, width))
        return -1;
    return logScale;
}

static AirArg tryIndex(B3LowerToAir *l, B3Value *index, B3Value *base, int32_t offset, Width width)
{
    int logScale = B3LowerToAir_scaleForShl(index, offset, width);
    if (logScale < 0 || B3LowerToAir_isLocked(l, index->child[0]) || B3LowerToAir_isLocked(l, base))
        return (AirArg){ 0 };
    return B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, base), index->child[0], logScale, offset);
}

static AirArg effectiveAddr(B3LowerToAir *l, B3Value *address, int32_t offset, Width width)
{
    enum { lotsOfUses = 10 };
    if (l->useCounts.counts[address->index].numUses > lotsOfUses)
        return AirArg_addr(B3LowerToAir_tmp(l, address), offset);
    if (address->kind.opcode == B3_Add) {
        B3Value *left = address->child[0], *right = address->child[1];
        AirArg result = tryIndex(l, left, right, offset, width);
        if (!AirArg_isSet(&result))
            result = tryIndex(l, right, left, offset, width);
        if (AirArg_isSet(&result))
            return result;
        if (!B3LowerToAir_isLocked(l, left) && !B3LowerToAir_isLocked(l, right) && isValidIndexForm(TimesOne, offset, width)) {
            if (B3LowerToAir_isMergeableValue(l, left, B3_ZExt32) || B3LowerToAir_isMergeableValue(l, left, B3_SExt32))
                return B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, right), left, TimesOne, offset);
            return B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, left), right, TimesOne, offset);
        }
    } else if (address->kind.opcode == B3_Shl) {
        B3Value *left = address->child[0];
        if (!B3LowerToAir_isLocked(l, left) && B3Value_isInt32(address->child[1], 1) && isValidIndexForm(TimesOne, offset, width))
            return B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, left), left, TimesOne, offset);
    } else if (address->kind.opcode == B3_FramePointer)
        return AirArg_addr(AirTmp_fromReg(callFrameRegister), offset);
    else if (address->kind.opcode == B3_SlotBase)
        return AirArg_stack(((B3SlotBaseValue *)address)->slot, offset);
    else if (address->kind.opcode == B3_WasmAddress)
        B3LowerToAir_stop(l, "addresses of WebAssembly are part W");
    return AirArg_addr(B3LowerToAir_tmp(l, address), offset);
}

static bool requiresSimpleAddr(B3Value *memory) { return !B3LowerToAir_isX86 && (B3Opcode_isAtomic(memory->kind.opcode) || B3LowerToAir_hasFence(memory)); }

AirArg B3LowerToAir_addr(B3LowerToAir *l, B3Value *memoryValue, B3AddrRequestMode mode)
{
    B3MemoryValue *memory = B3LowerToAir_memory(memoryValue);
    B3Value *pointer = B3LowerToAir_lastChild(memoryValue);
    bool isSimple = requiresSimpleAddr(memoryValue);
    Width width = B3LowerToAir_accessWidth(memoryValue);
    B3_check(isSimple ? !memory->offset : AirArg_isValidAddrForm(memory->offset, width), "an offset that legalizeMemoryOffsets has to take out");
    if (isSimple || (mode == AddrRequestMode_PreferSimpleAddr && !memory->offset))
        return AirArg_simpleAddr(B3LowerToAir_tmp(l, pointer));
    AirArg result = effectiveAddr(l, pointer, memory->offset, width);
    B3_check(AirArg_isValidFormForWidth(&result, width), "an address that no instruction takes");
    return result;
}

B3ArgPromise B3LowerToAir_loadPromiseAnyOpcode(B3LowerToAir *l, B3Value *loadValue, B3AddrRequestMode mode)
{
    B3LowerToAir_memory(loadValue);
    if (!B3LowerToAir_canBeInternal(l, loadValue) || B3LowerToAir_crossesInterference(l, loadValue))
        return (B3ArgPromise){ 0 };
    if (!B3LowerToAir_isX86 && B3LowerToAir_hasFence(loadValue))
        return (B3ArgPromise){ 0 };
    return (B3ArgPromise){ .arg = B3LowerToAir_addr(l, loadValue, mode), .value = loadValue, .traps = loadValue->kind.traps };
}

B3ArgPromise B3LowerToAir_loadPromise(B3LowerToAir *l, B3Value *loadValue, B3Opcode loadOpcode, B3AddrRequestMode mode)
{
    if (loadValue->kind.opcode != loadOpcode)
        return (B3ArgPromise){ 0 };
    return B3LowerToAir_loadPromiseAnyOpcode(l, loadValue, mode);
}

static B3ArgPromise loadPromise(B3LowerToAir *l, B3Value *loadValue) { return B3LowerToAir_loadPromise(l, loadValue, B3_Load, AddrRequestMode_NoRestriction); }

AirArg B3LowerToAir_immForInt(int64_t value) { return AirArg_isValidImmForm(value) ? AirArg_imm(value) : (AirArg){ 0 }; }
AirArg B3LowerToAir_imm(const B3Value *value) { return B3Value_hasInt(value) ? B3LowerToAir_immForInt(B3Value_asInt(value)) : (AirArg){ 0 }; }
AirArg B3LowerToAir_bitImm(const B3Value *value) { return B3Value_hasInt(value) && AirArg_isValidBitImmForm(B3Value_asInt(value)) ? AirArg_bitImm(B3Value_asInt(value)) : (AirArg){ 0 }; }
AirArg B3LowerToAir_bitImm64(const B3Value *value) { return B3Value_hasInt(value) && AirArg_isValidBitImm64Form(B3Value_asInt(value)) ? AirArg_bitImm64(B3Value_asInt(value)) : (AirArg){ 0 }; }
AirArg B3LowerToAir_fpImm32(const B3Value *value) { return B3Value_hasInt(value) && AirArg_isValidFPImm32Form(B3Value_asInt(value)) ? AirArg_fpImm32(B3Value_asInt(value)) : (AirArg){ 0 }; }
AirArg B3LowerToAir_fpImm64(const B3Value *value) { return B3Value_hasInt(value) && AirArg_isValidFPImm64Form(B3Value_asInt(value)) ? AirArg_fpImm64(B3Value_asInt(value)) : (AirArg){ 0 }; }

static bool isImm(const B3Value *value) { return B3Value_hasInt(value) && AirArg_isValidImmForm(B3Value_asInt(value)); }

AirArg B3LowerToAir_immOrTmp(B3LowerToAir *l, B3Value *value) { return isImm(value) ? B3LowerToAir_imm(value) : lower_tmp(value); }

AirArg B3LowerToAir_immOrTmpOrZeroReg(B3LowerToAir *l, B3Value *value)
{
    if (B3LowerToAir_isARM64 && B3Value_isInt(value, 0))
        return AirArg_zeroReg();
    return B3LowerToAir_immOrTmp(l, value);
}

AirOpcode B3LowerToAir_tryOpcodeForType(AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Type type)
{
    return type == B3_Int32 ? opcode32 : type == B3_Int64 ? opcode64 : type == B3_Float ? opcodeFloat : type == B3_Double ? opcodeDouble : Air_Oops;
}

static AirOpcode opcodeForType(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Type type)
{
    AirOpcode opcode = B3LowerToAir_tryOpcodeForType(opcode32, opcode64, opcodeDouble, opcodeFloat, type);
    if (opcode == Air_Oops)
        B3LowerToAir_stop(l, "no instruction for this type");
    return opcode;
}

void B3LowerToAir_appendInst(B3LowerToAir *l, AirInst inst) { Vector_append(l->arena, &l->insts, inst); }

void B3LowerToAir_moveToTmp(B3LowerToAir *l, AirOpcode opcode, AirArg source, AirTmp dest)
{
    if (source.kind == AirArg_ZeroReg && opcode != Air_Move) {
        if (opcode == Air_MoveFloat)
            source = AirArg_fpImm32(0);
        else if (opcode == Air_MoveDouble)
            source = AirArg_fpImm64(0);
        else {
            B3_check(opcode == Air_MoveVector, "no relaxed move");
            source = AirArg_fpImm128(0, 0);
        }
    }
    lower_append(opcode, source, AirArg_tmp(dest));
}

void B3LowerToAir_appendUnOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Value *value)
{
    AirOpcode opcode = opcodeForType(l, opcode32, opcode64, opcodeDouble, opcodeFloat, value->type);
    AirArg result = lower_tmp(l->value);
    B3ArgPromise addr = loadPromise(l, value);
    if (isValidForm(opcode, B3ArgPromise_kind(&addr), AirArg_Tmp)) {
        B3LowerToAir_appendInst(l, B3ArgPromise_inst(&addr, AirInst_of(l->code, opcode, l->value, B3ArgPromise_consume(l, &addr), result)));
        return;
    }
    if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp)) {
        lower_append(opcode, lower_tmp(value), result);
        return;
    }
    B3_check(value->type == l->value->type, "an instruction with one operand that changes the type");
    lower_append(Air_relaxedMoveForType(l->value->type), lower_tmp(value), result);
    lower_append(opcode, result);
}

bool B3LowerToAir_preferRightForResult(B3LowerToAir *l, B3Value *left, B3Value *right)
{
    bool leftIsPhiWithThis = B3PhiChildren_transitivelyUses(l->proc, &l->phiChildren, left, l->value);
    bool rightIsPhiWithThis = B3PhiChildren_transitivelyUses(l->proc, &l->phiChildren, right, l->value);
    if (leftIsPhiWithThis != rightIsPhiWithThis)
        return rightIsPhiWithThis;
    if (l->useCounts.counts[right->index].numUsingInstructions != 1)
        return false;
    if (l->useCounts.counts[left->index].numUsingInstructions != 1)
        return true;
    return !Dominators_strictlyDominates(l->dominators, right->owner->index, left->owner->index);
}

/// A number on the right of a commutative operation, on the left of another one, in the form number, register, register.
static bool tryAppendWithLeadingImm(B3LowerToAir *l, AirOpcode opcode, AirArgKind kind, AirArg (*imm)(const B3Value *), B3Commutativity commutativity, B3Value *left, B3Value *right, AirArg result)
{
    if (!isValidForm(opcode, kind, AirArg_Tmp, AirArg_Tmp))
        return false;
    AirArg number = imm(commutativity == Commutative ? right : left);
    if (!AirArg_isSet(&number))
        return false;
    lower_append(opcode, number, lower_tmp(commutativity == Commutative ? left : right), result);
    return true;
}

void B3LowerToAir_appendBinOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Commutativity commutativity, B3Value *left, B3Value *right)
{
    AirOpcode opcode = opcodeForType(l, opcode32, opcode64, opcodeDouble, opcodeFloat, left->type);
    AirOpcode move = Air_relaxedMoveForType(l->value->type);
    AirArg result = lower_tmp(l->value);

    if (tryAppendWithLeadingImm(l, opcode, AirArg_Imm, B3LowerToAir_imm, commutativity, left, right, result)
        || tryAppendWithLeadingImm(l, opcode, AirArg_BitImm, B3LowerToAir_bitImm, commutativity, left, right, result)
        || tryAppendWithLeadingImm(l, opcode, AirArg_BitImm64, B3LowerToAir_bitImm64, commutativity, left, right, result))
        return;
    if (isImm(right) && isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Tmp)) {
        lower_append(opcode, lower_tmp(left), B3LowerToAir_imm(right), result);
        return;
    }

    if (left != right) {
        B3ArgPromise leftAddr = loadPromise(l, left);
        uint8_t kind = B3ArgPromise_kind(&leftAddr);
        if (isValidForm(opcode, kind, AirArg_Tmp, AirArg_Tmp)) {
            B3LowerToAir_appendInst(l, B3ArgPromise_inst(&leftAddr, AirInst_of(l->code, opcode, l->value, B3ArgPromise_consume(l, &leftAddr), lower_tmp(right), result)));
            return;
        }
        if (commutativity == Commutative && isValidForm(opcode, kind, AirArg_Tmp)) {
            lower_append(move, lower_tmp(right), result);
            B3LowerToAir_appendInst(l, B3ArgPromise_inst(&leftAddr, AirInst_of(l->code, opcode, l->value, B3ArgPromise_consume(l, &leftAddr), result)));
            return;
        }
        B3ArgPromise rightAddr = loadPromise(l, right);
        kind = B3ArgPromise_kind(&rightAddr);
        if (isValidForm(opcode, AirArg_Tmp, kind, AirArg_Tmp)) {
            B3LowerToAir_appendInst(l, B3ArgPromise_inst(&rightAddr, AirInst_of(l->code, opcode, l->value, lower_tmp(left), B3ArgPromise_consume(l, &rightAddr), result)));
            return;
        }
        if (commutativity == Commutative && isValidForm(opcode, kind, AirArg_Tmp, AirArg_Tmp)) {
            B3LowerToAir_appendInst(l, B3ArgPromise_inst(&rightAddr, AirInst_of(l->code, opcode, l->value, B3ArgPromise_consume(l, &rightAddr), lower_tmp(left), result)));
            return;
        }
        if (isValidForm(opcode, kind, AirArg_Tmp)) {
            lower_append(move, lower_tmp(left), result);
            B3LowerToAir_appendInst(l, B3ArgPromise_inst(&rightAddr, AirInst_of(l->code, opcode, l->value, B3ArgPromise_consume(l, &rightAddr), result)));
            return;
        }
    }

    if (isImm(right) && isValidForm(opcode, AirArg_Imm, AirArg_Tmp)) {
        lower_append(move, lower_tmp(left), result);
        lower_append(opcode, B3LowerToAir_imm(right), result);
        return;
    }
    if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
        lower_append(opcode, lower_tmp(left), lower_tmp(right), result);
        return;
    }
    if (commutativity == Commutative && B3LowerToAir_preferRightForResult(l, left, right)) {
        lower_append(move, lower_tmp(right), result);
        lower_append(opcode, lower_tmp(left), result);
        return;
    }
    lower_append(move, lower_tmp(left), result);
    lower_append(opcode, lower_tmp(right), result);
}

void B3LowerToAir_appendShift(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Value *value, B3Value *amount)
{
    AirOpcode opcode = opcodeForType(l, opcode32, opcode64, Air_Oops, Air_Oops, value->type);
    if (isImm(amount)) {
        if (isValidForm(opcode, AirArg_Tmp, AirArg_Imm, AirArg_Tmp)) {
            lower_append(opcode, lower_tmp(value), B3LowerToAir_imm(amount), lower_tmp(l->value));
            return;
        }
        if (isValidForm(opcode, AirArg_Imm, AirArg_Tmp)) {
            lower_append(Air_Move, lower_tmp(value), lower_tmp(l->value));
            lower_append(opcode, B3LowerToAir_imm(amount), lower_tmp(l->value));
            return;
        }
    }
    if (isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Tmp)) {
        lower_append(opcode, lower_tmp(value), lower_tmp(amount), lower_tmp(l->value));
        return;
    }
#if defined(__x86_64__) || defined(_M_X64)
    lower_append(Air_Move, lower_tmp(value), lower_tmp(l->value));
    lower_append(Air_Move, lower_tmp(amount), lower_reg(X86_ecx));
    lower_append(opcode, lower_reg(X86_ecx), lower_tmp(l->value));
#else
    B3LowerToAir_stop(l, "a shift without a form");
#endif
}

bool B3LowerToAir_tryAppendStoreUnOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Value *value)
{
    AirOpcode opcode = B3LowerToAir_tryOpcodeForType(opcode32, opcode64, Air_Oops, Air_Oops, value->type);
    if (opcode == Air_Oops || B3LowerToAir_hasFence(l->value))
        return false;
    AirArg storeAddr = B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction);
    B3ArgPromise load = loadPromise(l, value);
    if (!AirArg_equals(&load.arg, &storeAddr) || !isValidForm(opcode, storeAddr.kind))
        return false;
    B3ArgPromise_consume(l, &load);
    AirInst inst = B3ArgPromise_inst(&load, AirInst_of(l->code, opcode, l->value, storeAddr));
    inst.effects |= l->value->kind.traps;
    B3LowerToAir_appendInst(l, inst);
    return true;
}

/// The load that a store of the same width could write back to.
static B3ArgPromise loadPromiseForStore(B3LowerToAir *l, B3Value *load)
{
    uint8_t store = l->value->kind.opcode, opcode = load->kind.opcode;
    bool isSameWidth = (store == B3_Store && opcode == B3_Load) || (store == B3_Store8 && (opcode == B3_Load8Z || opcode == B3_Load8S))
        || (store == B3_Store16 && (opcode == B3_Load16Z || opcode == B3_Load16S));
    return isSameWidth ? B3LowerToAir_loadPromiseAnyOpcode(l, load, AddrRequestMode_NoRestriction) : (B3ArgPromise){ 0 };
}

bool B3LowerToAir_tryAppendStoreBinOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Commutativity commutativity, B3Value *left, B3Value *right)
{
    AirOpcode opcode = B3LowerToAir_tryOpcodeForType(opcode32, opcode64, Air_Oops, Air_Oops, left->type);
    if (opcode == Air_Oops || B3LowerToAir_hasFence(l->value))
        return false;
    AirArg storeAddr = B3LowerToAir_addr(l, l->value, AddrRequestMode_NoRestriction);
    B3Value *otherValue = NULL;
    B3ArgPromise load = loadPromiseForStore(l, left);
    if (AirArg_equals(&load.arg, &storeAddr))
        otherValue = right;
    else if (commutativity == Commutative) {
        load = loadPromiseForStore(l, right);
        if (AirArg_equals(&load.arg, &storeAddr))
            otherValue = left;
    }
    if (!otherValue)
        return false;
    bool isNumber = isValidForm(opcode, AirArg_Imm, storeAddr.kind) && isImm(otherValue);
    if (!isNumber && !isValidForm(opcode, AirArg_Tmp, storeAddr.kind))
        return false;
    B3ArgPromise_consume(l, &load);
    AirInst inst = B3ArgPromise_inst(&load, AirInst_of(l->code, opcode, l->value, isNumber ? B3LowerToAir_imm(otherValue) : lower_tmp(otherValue), storeAddr));
    inst.effects |= l->value->kind.traps;
    B3LowerToAir_appendInst(l, inst);
    return true;
}

AirInst B3LowerToAir_createStore(B3LowerToAir *l, AirOpcode move, bool effects, B3Value *value, AirArg dest)
{
    AirArg source = B3LowerToAir_imm(value);
    if (AirArg_isSet(&source)) {
        int width = move == Air_Store8 ? Width8 : move == Air_Store16 ? Width16 : move == Air_Move32 ? Width32 : move == Air_Move ? Width64 : Air_anyWidth;
        if (!source.value && width != Air_anyWidth && isValidForm(move, AirArg_ZeroReg, dest.kind) && AirArg_isValidFormForWidth(&dest, (Width)width))
            source = AirArg_zeroReg();
        else if (!isValidForm(move, AirArg_Imm, dest.kind))
            source = (AirArg){ 0 };
    }
    if (!AirArg_isSet(&source))
        source = lower_tmp(value);
    AirInst inst = AirInst_of(l->code, move, l->value, source, dest);
    inst.effects |= effects;
    return inst;
}

void B3LowerToAir_appendStore(B3LowerToAir *l, B3Value *value, AirArg dest)
{
    B3_check(B3Opcode_isStore(value->kind.opcode), "no store");
    Width width = B3LowerToAir_accessWidth(value);
    Bank bank = B3Type_bank(value->child[0]->type);
    AirOpcode move;
    if (B3LowerToAir_hasFence(value)) {
        B3_check(bank == GP, "a store of a fraction with a fence");
        if (B3LowerToAir_isX86) {
            AirArg swapTmp = AirArg_tmp(AirCode_newTmp(l->code, GP));
            lower_append(Air_relaxedMoveForType(value->child[0]->type), lower_tmp(value->child[0]), swapTmp);
            AirInst inst = AirInst_of(l->code, Air_opcodeForWidth(Xchg, width), l->value, swapTmp, dest);
            inst.effects = true;
            B3LowerToAir_appendInst(l, inst);
            return;
        }
        move = Air_opcodeForWidth(StoreRel, width);
    } else if (width == Width8 || width == Width16) {
        B3_check(bank == GP, "a store of a fraction that is too narrow");
        move = width == Width8 ? Air_Store8 : Air_Store16;
    } else
        move = Air_moveForType(value->child[0]->type);
    B3LowerToAir_appendInst(l, B3LowerToAir_createStore(l, move, value->kind.traps, value->child[0], dest));
}

static bool tryShl(B3LowerToAir *l, AirOpcode leaOpcode, B3Value *shl, B3Value *other, int32_t offset, B3Value *innerAdd)
{
    int logScale = B3LowerToAir_scaleForShl(shl, offset, Air_anyWidth);
    if (logScale < 0 || !B3LowerToAir_canBeInternal(l, shl))
        return false;
    lower_append(leaOpcode, B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, other), shl->child[0], logScale, offset), lower_tmp(l->value));
    B3LowerToAir_commitInternal(l, innerAdd);
    B3LowerToAir_commitInternal(l, shl);
    return true;
}

bool B3LowerToAir_tryAppendLea(B3LowerToAir *l)
{
    AirOpcode leaOpcode = B3LowerToAir_tryOpcodeForType(Air_Lea32, Air_Lea64, Air_Oops, Air_Oops, l->value->type);
    if (!isValidForm(leaOpcode, AirArg_Index, AirArg_Tmp))
        return false;
    B3Value *innerAdd = NULL, *value = l->value;
    int32_t offset = 0;
    if (B3Value_hasInt(value->child[1]) && B3Value_asInt(value->child[1]) == (int32_t)B3Value_asInt(value->child[1]) && B3LowerToAir_canBeInternal(l, value->child[0])
        && value->child[0]->kind.opcode == B3_Add) {
        offset = (int32_t)B3Value_asInt(value->child[1]);
        value = innerAdd = value->child[0];
    }
    if (tryShl(l, leaOpcode, value->child[0], value->child[1], offset, innerAdd) || tryShl(l, leaOpcode, value->child[1], value->child[0], offset, innerAdd))
        return true;
    if (!offset)
        return false;
    lower_append(leaOpcode, B3LowerToAir_indexArg(l, B3LowerToAir_tmp(l, value->child[0]), value->child[1], TimesOne, offset), lower_tmp(l->value));
    B3LowerToAir_commitInternal(l, innerAdd);
    return true;
}

bool B3LowerToAir_tryAppendBitOpWithShift(B3LowerToAir *l, B3Value *left, B3Value *right, AirOpcode opcode)
{
    if (!isValidForm(opcode, AirArg_Tmp, AirArg_Tmp, AirArg_Imm, AirArg_Tmp) || !B3LowerToAir_canBeInternal(l, right) || !isImm(right->child[1]) || B3Value_asInt(right->child[1]) < 0)
        return false;
    if (B3Value_asInt(right->child[1]) >= (l->value->type == B3_Int32 ? 32 : 64))
        return false;
    lower_append(opcode, lower_tmp(left), lower_tmp(right->child[0]), B3LowerToAir_imm(right->child[1]), lower_tmp(l->value));
    B3LowerToAir_commitInternal(l, right);
    return true;
}

static void removeRegister(RegisterSet *set, Reg reg)
{
    set->bits &= ~RegisterSet_bit(reg);
    set->upper &= ~RegisterSet_bit(reg);
}

void B3LowerToAir_fillStackmap(B3LowerToAir *l, B3AirArgs *args, B3StackmapValue *stackmap, uint32_t numSkipped)
{
    uint32_t count = B3Value_numChildren(&stackmap->base);
    for (uint32_t i = numSkipped; i < count; i++) {
        B3Value *value = B3Value_children(&stackmap->base)[i];
        B3ValueRep rep = B3StackmapValue_rep(stackmap, i);
        const B3ConstValue *constant = (const B3ConstValue *)value;
        AirArg arg;
        switch ((B3ValueRepKind)rep.kind) {
        case B3ValueRep_WarmAny:
        case B3ValueRep_ColdAny:
        case B3ValueRep_LateColdAny:
            if (isImm(value))
                arg = B3LowerToAir_imm(value);
            else if (value->kind.opcode == B3_Const64)
                arg = AirArg_bigImm(constant->i64);
            else if ((value->kind.opcode == B3_ConstDouble || value->kind.opcode == B3_ConstFloat) && B3LowerToAir_canBeInternal(l, value)) {
                B3LowerToAir_commitInternal(l, value);
                arg = AirArg_bigImm(value->kind.opcode == B3_ConstDouble ? constant->i64 : (int64_t)(uint32_t)constant->i32);
            } else
                arg = lower_tmp(value);
            break;
        case B3ValueRep_SomeRegister:
        case B3ValueRep_SomeLateRegister:
            arg = lower_tmp(value);
            break;
        case B3ValueRep_SomeRegisterWithClobber: {
            AirTmp dstTmp = AirCode_newTmp(l->code, B3Type_bank(value->type));
            B3LowerToAir_moveToTmp(l, Air_relaxedMoveForType(value->type), B3LowerToAir_immOrTmpOrZeroReg(l, value), dstTmp);
            arg = AirArg_tmp(dstTmp);
            break;
        }
        case B3ValueRep_LateRegister:
            removeRegister(&stackmap->lateClobbered, rep.reg);
            [[fallthrough]];
        case B3ValueRep_Register:
            removeRegister(&stackmap->earlyClobbered, rep.reg);
            B3LowerToAir_moveToTmp(l, Air_relaxedMoveForType(value->type), B3LowerToAir_immOrTmpOrZeroReg(l, value), AirTmp_fromReg(rep.reg));
            arg = lower_reg(rep.reg);
            break;
        case B3ValueRep_StackArgument:
            arg = AirArg_callArg(rep.offset);
            B3LowerToAir_appendInst(l, B3LowerToAir_createStore(l, Air_moveForType(value->type), l->value->kind.traps, value, arg));
            break;
        case B3ValueRep_SomeEarlyRegister:
        case B3ValueRep_Stack:
        case B3ValueRep_Constant:
            B3LowerToAir_stop(l, "nobody can ask this of an operand");
        }
        Vector_append(l->arena, args, arg);
    }
}

void B3LowerToAir_appendPatch(B3LowerToAir *l, AirOpcode opcode, B3Value *origin, const B3AirArgs *args)
{
    B3LowerToAir_appendInst(l, AirInst_make(l->code, opcode, origin, args->size, args->data));
}
