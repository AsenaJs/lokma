/// Questions about values and cells that take more than one comparison: truth, `typeof`, BigInts, atoms, watched sets, lengths of typed arrays, Math.random. After jit/AssemblyHelpers.h (BSD, two clauses) and
/// jit/AssemblyHelpers.cpp.
#include "AssemblyHelpers.h"
#include "code_block.h"
#include "watch.h"
#include <assert.h>
#include <string.h>

#if defined(__x86_64__) || defined(_M_X64)
#define X64 1
#else
#define X64 0
#endif
#define I TrustedImm
#define FIELD(cell, type, name) ((Address){ cell, (int32_t)offsetof(type, name) })
static Imm pointer(const void *p) { return I((int64_t)(uintptr_t)p); }

/// True for an object that has to be taken for undefined falls through; everything else jumps.
static JumpList branchIfNotMasqueradesAsUndefined(MacroAssembler *jit, GPRReg cell, GPRReg scratch, GPRReg realm, JSGlobalObject *globalObject, GPRReg globalObjectGPR)
{
    assert(realm != InvalidReg);
    JumpList isNot = { 0 };
    JumpList_append(jit, &isNot, branchTest8_cmi(jit, Zero, FIELD(cell, JSCell, flags), I(MasqueradesAsUndefined)));
    emitLoadStructure(jit, cell, scratch);
    if (globalObject)
        move_ir(jit, pointer(globalObject), realm);
    else if (globalObjectGPR != InvalidReg)
        move_rr(jit, globalObjectGPR, realm);
    else
        loadPtr_mr(jit, FIELD(jitDataRegister, BaselineJITData, globalObject), realm);
    JumpList_append(jit, &isNot, branch64_cmr(jit, NotEqual, FIELD(scratch, Structure, realm), realm));
    return isNot;
}
void emitConvertValueToBoolean(MacroAssembler *jit, VM *vm, GPRReg value, GPRReg result, GPRReg scratchIfShouldCheckMasqueradesAsUndefined, FPRReg valueAsFPR, FPRReg tempFPR,
    bool shouldCheckMasqueradesAsUndefined, JSGlobalObject *globalObject, bool invert)
{
    assert(value != result);
    JumpList done = { 0 };
    Jump notCell = branchIfNotCell(jit, value);
    Jump isString = branchIfType(jit, value, StringType, StringType);
    Jump isHeapBigInt = branchIfType(jit, value, HeapBigIntType, HeapBigIntType);

    if (shouldCheckMasqueradesAsUndefined) {
        JumpList isNot = branchIfNotMasqueradesAsUndefined(jit, value, result, scratchIfShouldCheckMasqueradesAsUndefined, globalObject, InvalidReg);
        move_ir(jit, I(invert), result);
        JumpList_append(jit, &done, MacroAssembler_jump(jit));
        JumpList_link(jit, &isNot);
    }
    move_ir(jit, I(!invert), result);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, isString);
    move_ir(jit, pointer(jsEmptyString(vm)), result);
    compare64_crrr(jit, invert ? Equal : NotEqual, value, result, result);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, isHeapBigInt);
    load32_mr(jit, FIELD(value, JSBigInt, length), result);
    compare32_crir(jit, invert ? Equal : NotEqual, result, I(0), result);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, notCell);
    Jump notInt32 = branchIfNotInt32(jit, value);
    compare32_crir(jit, invert ? Equal : NotEqual, value, I(0), result);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, notInt32);
    Jump notDouble = branchIfNotDoubleKnownNotInt32(jit, value);
    unboxDouble(jit, value, result, valueAsFPR);
    moveZeroToDouble_f(jit, tempFPR);
    compareDouble_cffr(jit, invert ? DoubleEqualOrUnordered : DoubleNotEqualAndOrdered, valueAsFPR, tempFPR, result);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, notDouble);
    compare64_crir(jit, invert ? NotEqual : Equal, value, I(ValueTrue), result);
    JumpList_link(jit, &done);
}
JumpList branchIfValue(MacroAssembler *jit, VM *vm, GPRReg value, GPRReg scratch, GPRReg scratchIfShouldCheckMasqueradesAsUndefined, FPRReg valueAsFPR, FPRReg tempFPR,
    bool shouldCheckMasqueradesAsUndefined, JSGlobalObject *globalObject, GPRReg globalObjectGPR, bool invert)
{
    assert(value != scratch);
    JumpList done = { 0 }, truthy = { 0 };
    Jump notCell = branchIfNotCell(jit, value);
    Jump isString = branchIfType(jit, value, StringType, StringType);
    Jump isHeapBigInt = branchIfType(jit, value, HeapBigIntType, HeapBigIntType);

    if (shouldCheckMasqueradesAsUndefined) {
        JumpList isNot = branchIfNotMasqueradesAsUndefined(jit, value, scratch, scratchIfShouldCheckMasqueradesAsUndefined, globalObject, globalObjectGPR);
        JumpList_append(jit, invert ? &truthy : &done, MacroAssembler_jump(jit));
        for (uint32_t i = 0; i < isNot.size; i++)
            JumpList_append(jit, invert ? &done : &truthy, isNot.data[i]);
    } else
        JumpList_append(jit, invert ? &done : &truthy, MacroAssembler_jump(jit));

    Jump_link(jit, isString);
    JumpList_append(jit, &truthy, branch64_cri(jit, invert ? Equal : NotEqual, value, pointer(jsEmptyString(vm))));
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, isHeapBigInt);
    JumpList_append(jit, &truthy, branchTest32_cmi(jit, invert ? Zero : NonZero, FIELD(value, JSBigInt, length), I(-1)));
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, notCell);
    Jump notInt32 = branchIfNotInt32(jit, value);
    JumpList_append(jit, &truthy, branchTest32_crr(jit, invert ? Zero : NonZero, value, value));
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, notInt32);
    Jump notDouble = branchIfNotDoubleKnownNotInt32(jit, value);
    unboxDouble(jit, value, scratch, valueAsFPR);
    JumpList_append(jit, invert ? &truthy : &done, branchDoubleZeroOrNaN_ff(jit, valueAsFPR, tempFPR));
    JumpList_append(jit, invert ? &done : &truthy, MacroAssembler_jump(jit));

    Jump_link(jit, notDouble);
    JumpList_append(jit, &truthy, branch64_cri(jit, invert ? NotEqual : Equal, value, I(ValueTrue)));
    JumpList_link(jit, &done);
    return truthy;
}

JumpList emitTypeofIsObject(MacroAssembler *jit, GPRReg value, GPRReg result)
{
    assert(value != result);
    JumpList slowCases = { 0 };
    Jump isCell = branchIfCell(jit, value);
    compare64_crir(jit, Equal, value, I(ValueNull), result);
    Jump box = MacroAssembler_jump(jit);

    Jump_link(jit, isCell);
    Jump isExotic = branchTest8_cmi(jit, NonZero, FIELD(value, JSCell, flags), I(MasqueradesAsUndefined | OverridesGetCallData));
    compare8_cmir(jit, AboveOrEqual, FIELD(value, JSCell, type), I(ObjectType), result);
    Jump_link(jit, box);
    boxBoolean(jit, result, result);
    Jump done = MacroAssembler_jump(jit);

    Jump_link(jit, isExotic);
    JumpList_append(jit, &slowCases, branchTest8_cmi(jit, NonZero, FIELD(value, JSCell, flags), I(MasqueradesAsUndefined)));
    JumpList_append(jit, &slowCases, branchIfNotType(jit, value, JSFunctionType, InternalFunctionType));
    move_ir(jit, I(ValueFalse), result);
    Jump_link(jit, done);
    return slowCases;
}
JumpList emitTypeofIsFunction(MacroAssembler *jit, GPRReg value, GPRReg result)
{
    assert(value != result);
    JumpList done = { 0 }, slowCases = { 0 };
    move_ir(jit, I(ValueFalse), result);
    JumpList_append(jit, &done, branchIfNotCell(jit, value));
    JumpList_append(jit, &done, branchIfNotObject(jit, value));
    JumpList_append(jit, &done, branchTest8_cmi(jit, Zero, FIELD(value, JSCell, flags), I(MasqueradesAsUndefined | OverridesGetCallData)));
    JumpList_append(jit, &slowCases, branchTest8_cmi(jit, NonZero, FIELD(value, JSCell, flags), I(MasqueradesAsUndefined)));
    JumpList_append(jit, &slowCases, branchIfNotType(jit, value, JSFunctionType, InternalFunctionType));
    move_ir(jit, I(ValueTrue), result);
    JumpList_link(jit, &done);
    return slowCases;
}

void toBigInt64(MacroAssembler *jit, GPRReg cell, GPRReg dest)
{
    assert(cell != dest);
    JumpList done = { 0 };
    load32_mr(jit, FIELD(cell, JSBigInt, length), dest);
    JumpList_append(jit, &done, branchTest32_crr(jit, Zero, dest, dest));
    load64_mr(jit, FIELD(cell, JSBigInt, data), dest);
    JumpList_append(jit, &done, branchTest8_cmi(jit, Zero, FIELD(cell, JSCell, flags), I(TypeInfoPerCellBit)));
    neg64_r(jit, dest);
    JumpList_link(jit, &done);
}
void emitAllocateJSBigInt64(MacroAssembler *jit, VM *vm, GPRReg result, GPRReg value, GPRReg scratch1, GPRReg scratch2, LocalAllocator *allocator, const Structure *structure, const JSBigInt *zero,
    bool isSigned, JumpList *slowCases)
{
    assert(value != result && value != scratch1 && value != scratch2 && result != scratch1 && result != scratch2 && scratch1 != scratch2);
    Jump isZero = branchTest64_crr(jit, Zero, value, value);
    emitAllocateJSCell(jit, result, (JITAllocator){ JITAllocator_Constant, allocator }, scratch1, structure, scratch2, slowCases, SlowAllocationResult_UndefinedBehavior);
    static_assert(offsetof(JSBigInt, hash) == offsetof(JSBigInt, length) + 4, "length and hash are written with one store");
    store64_im(jit, I(1), FIELD(result, JSBigInt, length));
    if (isSigned) {
        neg64_rr(jit, value, scratch1);
        moveConditionally64_crirrr(jit, LessThan, value, I(0), scratch1, value, scratch1);
        store64_rm(jit, scratch1, FIELD(result, JSBigInt, data));
        load8_mr(jit, FIELD(result, JSCell, flags), scratch1);
        or32_irr(jit, I(TypeInfoPerCellBit), scratch1, scratch2);
        moveConditionally64_crirrr(jit, LessThan, value, I(0), scratch2, scratch1, scratch1);
        store8_rm(jit, scratch1, FIELD(result, JSCell, flags));
    } else
        store64_rm(jit, value, FIELD(result, JSBigInt, data));
    mutatorFence(jit, vm);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, isZero);
    move_ir(jit, pointer(zero), result);
    Jump_link(jit, done);
}

JumpList branchIfNotAtomStringImpl(MacroAssembler *jit, GPRReg string, GPRReg impl, bool canBeRope)
{
    assert(string != impl);
    JumpList notAtom = { 0 };
    Jump knownAtom = branchTest8_cmi(jit, NonZero, FIELD(string, JSCell, flags), I(TypeInfoPerCellBit));
    if (canBeRope)
        JumpList_append(jit, &notAtom, branchIfRopeStringImpl(jit, impl));
    JumpList_append(jit, &notAtom, branchTest32_cmi(jit, Zero, FIELD(impl, StringImpl, hashAndFlags), I(StringImpl_flagIsAtom)));
    Jump_link(jit, knownAtom);
    return notAtom;
}
JumpList branchIfInlineWatchpointSetIsStillValid(MacroAssembler *jit, GPRReg setThenScratch)
{
    JumpList result = { 0 };
    loadPtr_mr(jit, FIELD(setThenScratch, InlineWatchpointSet, data), setThenScratch);
    Jump isThinInvalidated = branch64_cri(jit, Equal, setThenScratch, I((int64_t)InlineWatchpointSet_encodeState(IsInvalidated)));
    JumpList_append(jit, &result, branchTest64_cri(jit, NonZero, setThenScratch, I(1)));
    JumpList_append(jit, &result, branch8_cmi(jit, NotEqual, FIELD(setThenScratch, WatchpointSet, state), I(IsInvalidated)));
    Jump_link(jit, isThinInvalidated);
    return result;
}
JumpList branchIfInlineWatchpointSetIsStillValid_i(MacroAssembler *jit, const InlineWatchpointSet *set, GPRReg scratch)
{
    const WatchpointSet *inflated = InlineWatchpointSet_inflatedSetConcurrently(set);
    if (inflated) {
        JumpList result = { 0 };
        move_ir(jit, pointer(inflated), scratch);
        JumpList_append(jit, &result, branch8_cmi(jit, NotEqual, FIELD(scratch, WatchpointSet, state), I(IsInvalidated)));
        return result;
    }
    move_ir(jit, pointer(set), scratch);
    return branchIfInlineWatchpointSetIsStillValid(jit, scratch);
}

/// By JSType from FirstTypedArrayType on.
static const uint8_t logElementSizes[] = { 0, 0, 0, 1, 1, 2, 2, 1, 2, 3, 3, 3, 0 };
static_assert(sizeof logElementSizes == LastTypedArrayType - FirstTypedArrayType + 1, "one for each kind");
static uint32_t logSize(uint8_t type)
{
    assert(type >= FirstTypedArrayType && type <= LastTypedArrayType);
    return logElementSizes[type - FirstTypedArrayType];
}
static void loadLogSize(MacroAssembler *jit, GPRReg base, GPRReg dest)
{
    load8_mr(jit, FIELD(base, JSCell, type), dest);
    add64_ir(jit, pointer(logElementSizes), dest);
    load8_mr(jit, (Address){ dest, -FirstTypedArrayType }, dest);
}
/// The bytes that the buffer has now go to `scratch2`, the end of the view as it was made (its beginning, if it follows the length of the buffer) to `scratch`. `scratch` comes with the mode. The
/// jump: the view reaches over the end.
static Jump branchIfBeyondBuffer(MacroAssembler *jit, GPRReg base, GPRReg scratch, GPRReg scratch2, uint8_t type)
{
    if (type == DataViewType)
        loadPtr_mr(jit, FIELD(base, JSDataView, buffer), scratch2);
    else {
        loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch2);
        loadPtr_mr(jit, (Address){ scratch2, (int32_t)offsetof(IndexingHeader, arrayBuffer) - (int32_t)sizeof(IndexingHeader) }, scratch2);
    }
    Jump isGrowableShared = branchTest32_cri(jit, NonZero, scratch, I(isGrowableSharedMode));
    load64_mr(jit, FIELD(scratch2, ArrayBuffer, sizeInBytes), scratch2);
    Jump loaded = MacroAssembler_jump(jit);
    Jump_link(jit, isGrowableShared);
    loadPtr_mr(jit, FIELD(scratch2, ArrayBuffer, shared), scratch2);
#if X64
    load64_mr(jit, FIELD(scratch2, SharedArrayBufferContents, sizeInBytes), scratch2);
#else
    loadAcq64_mr(jit, FIELD(scratch2, SharedArrayBufferContents, sizeInBytes), scratch2);
#endif
    Jump_link(jit, loaded);
    if (type) {
        load64_mr(jit, FIELD(base, JSArrayBufferView, length), scratch);
        if (logSize(type))
            lshift64_ir(jit, I(logSize(type)), scratch);
    } else {
        loadLogSize(jit, base, scratch);
#if X64
        move_rr(jit, scratch, scratchRegister);
        load64_mr(jit, FIELD(base, JSArrayBufferView, length), scratch);
        lshift64_rr(jit, scratchRegister, scratch);
#else
        lshift64_mrr(jit, FIELD(base, JSArrayBufferView, length), scratch, scratch);
#endif
    }
    add64_mr(jit, FIELD(base, JSArrayBufferView, byteOffset), scratch);
    return branch64_crr(jit, Above, scratch, scratch2);
}
static Jump branchIfRawFieldsHold(MacroAssembler *jit, GPRReg base, GPRReg scratch, GPRReg scratch2)
{
    load8_mr(jit, FIELD(base, JSArrayBufferView, mode), scratch);
    and32_irr(jit, I(resizabilityAndAutoLengthMask), scratch, scratch2);
    return branch32_cri(jit, BelowOrEqual, scratch2, I(isGrowableSharedMode));
}
JumpList branchIfResizableOrGrowableSharedTypedArrayIsOutOfBounds(MacroAssembler *jit, GPRReg base, GPRReg scratch, GPRReg scratch2, uint8_t type)
{
    assert(scratch != scratch2 && base != scratch && base != scratch2 && type != DataViewType);
    JumpList outOfBounds = { 0 };
    JumpList_append(jit, &outOfBounds, branchTest64_cmi(jit, Zero, FIELD(base, JSArrayBufferView, vector), I(-1)));
    Jump rawFieldsHold = branchIfRawFieldsHold(jit, base, scratch, scratch2);
    JumpList_append(jit, &outOfBounds, branchIfBeyondBuffer(jit, base, scratch, scratch2, type));
    Jump_link(jit, rawFieldsHold);
    return outOfBounds;
}
typedef enum TypedArrayField { TypedArrayField_Length, TypedArrayField_ByteLength } TypedArrayField;
static Jump loadTypedArrayByteLengthImpl(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type, TypedArrayField field, JumpList *done)
{
    assert(scratch != scratch2 && scratch != value && base != scratch && base != scratch2 && (type || field == TypedArrayField_Length));
    Jump rawFieldsHold = branchIfRawFieldsHold(jit, base, scratch, scratch2);
    Jump outOfBounds = branchIfBeyondBuffer(jit, base, scratch, scratch2, type);
    Jump nonAutoLength = branchTest8_cmi(jit, Zero, FIELD(base, JSArrayBufferView, mode), I(isAutoLengthMode));
    if (type) {
        sub64_rrr(jit, scratch2, scratch, value);
        if (logSize(type) && field == TypedArrayField_ByteLength)
            and64_ir(jit, I(-(INT64_C(1) << logSize(type))), value);
        else if (logSize(type))
            urshift64_ir(jit, I(logSize(type)), value);
    } else {
        sub64_rrr(jit, scratch2, scratch, scratch2);
        loadLogSize(jit, base, scratch);
        urshift64_rrr(jit, scratch2, scratch, value);
    }
    JumpList_append(jit, done, MacroAssembler_jump(jit));

    Jump_link(jit, nonAutoLength);
    Jump_link(jit, rawFieldsHold);
    load64_mr(jit, FIELD(base, JSArrayBufferView, length), value);
    if (field == TypedArrayField_ByteLength && logSize(type))
        lshift64_ir(jit, I(logSize(type)), value);
    JumpList_append(jit, done, MacroAssembler_jump(jit));
    return outOfBounds;
}
static void loadTypedArrayByteLengthCommonImpl(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type, TypedArrayField field)
{
    JumpList done = { 0 };
    Jump outOfBounds = loadTypedArrayByteLengthImpl(jit, base, value, scratch, scratch2, type, field, &done);
    Jump_link(jit, outOfBounds);
    move_ir(jit, I(0), value);
    JumpList_link(jit, &done);
}
void loadTypedArrayByteLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type) { loadTypedArrayByteLengthCommonImpl(jit, base, value, scratch, scratch2, type, TypedArrayField_ByteLength); }
void loadTypedArrayLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type) { loadTypedArrayByteLengthCommonImpl(jit, base, value, scratch, scratch2, type, TypedArrayField_Length); }
Jump loadDataViewByteLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type, JumpList *done)
{
    assert(type == DataViewType);
    return loadTypedArrayByteLengthImpl(jit, base, value, scratch, scratch2, type, TypedArrayField_ByteLength, done);
}
JumpList loadTypedArrayBufferWrapper(MacroAssembler *jit, GPRReg base, GPRReg result)
{
    JumpList slowCases = { 0 };
    JumpList_append(jit, &slowCases, branchTest8_cmi(jit, Zero, FIELD(base, JSArrayBufferView, mode), I(isWastefulTypedArrayMode)));
    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), result);
    loadPtr_mr(jit, (Address){ result, (int32_t)offsetof(IndexingHeader, arrayBuffer) - (int32_t)sizeof(IndexingHeader) }, result);
    loadPtr_mr(jit, FIELD(result, ArrayBuffer, wrapper), result);
    JumpList_append(jit, &slowCases, branchTest64_crr(jit, Zero, result, result));
    JumpList_append(jit, &slowCases, branchTest64_cmi(jit, NonZero, FIELD(result, WeakImpl, weakHandleOwner), I(WeakImpl_StateMask)));
    load64_mr(jit, FIELD(result, WeakImpl, jsValue), result);
    return slowCases;
}

static void emitRandomThunkImpl(MacroAssembler *jit, Address low, Address high, GPRReg scratch0, GPRReg scratch1, GPRReg scratch2, FPRReg result)
{
    load64_mr(jit, low, scratch0);
    load64_mr(jit, high, scratch1);
    store64_rm(jit, scratch1, low);
#if X64
    lshift64_rir(jit, scratch0, I(23), scratch2);
    xor64_rr(jit, scratch2, scratch0);
    urshift64_rir(jit, scratch0, I(17), scratch2);
    xor64_rr(jit, scratch2, scratch0);
    urshift64_rir(jit, scratch1, I(26), scratch2);
    xor64_rr(jit, scratch1, scratch2);
#else
    xorLeftShift64_rrir(jit, scratch0, scratch0, I(23), scratch0);
    xorUnsignedRightShift64_rrir(jit, scratch0, scratch0, I(17), scratch0);
    xorUnsignedRightShift64_rrir(jit, scratch1, scratch1, I(26), scratch2);
#endif
    xor64_rr(jit, scratch2, scratch0);
    store64_rm(jit, scratch0, high);
    add64_rr(jit, scratch1, scratch0);
    and64_ir(jit, I((INT64_C(1) << 53) - 1), scratch0);
    convertInt64ToDouble_rf(jit, scratch0, result);
    static const double scale = 0x1p-53;
    move_ir(jit, pointer(&scale), scratch1);
    mulDouble_mf(jit, (Address){ scratch1, 0 }, result);
}
void emitRandomThunk(MacroAssembler *jit, GPRReg weakRandom, GPRReg scratch0, GPRReg scratch1, GPRReg scratch2, FPRReg result)
{
    assert(weakRandom != scratch0 && weakRandom != scratch1 && weakRandom != scratch2);
    emitRandomThunkImpl(jit, FIELD(weakRandom, WeakRandom, low), FIELD(weakRandom, WeakRandom, high), scratch0, scratch1, scratch2, result);
}

double powerOfTwoDivisorForDoubleMod(double divisor)
{
    int exponent;
    double size = __builtin_fabs(divisor);
    return __builtin_isfinite(size) && size >= 1 && __builtin_frexp(size, &exponent) == 0.5 ? size : 0;
}
static Imm bitsOf(double d)
{
    int64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return I(bits);
}
void emitDoubleModByPowerOfTwoIgnoringSignOfZero(MacroAssembler *jit, FPRReg dividend, double divisor, FPRReg result, FPRReg scratch)
{
    assert(powerOfTwoDivisorForDoubleMod(divisor) == divisor && dividend != result && dividend != scratch && result != scratch);
    if (divisor == 1) {
        roundTowardZeroDouble_ff(jit, dividend, result);
        subDouble_fff(jit, dividend, result, result);
        return;
    }
    move64ToDouble_if(jit, bitsOf(1 / divisor), scratch);
    mulDouble_fff(jit, dividend, scratch, result);
    roundTowardZeroDouble_ff(jit, result, result);
    move64ToDouble_if(jit, bitsOf(divisor), scratch);
    mulDouble_fff(jit, result, scratch, result);
    subDouble_fff(jit, dividend, result, result);
}
void emitDoubleModByPowerOfTwo(MacroAssembler *jit, FPRReg dividend, double divisor, FPRReg result, FPRReg scratch)
{
    emitDoubleModByPowerOfTwoIgnoringSignOfZero(jit, dividend, divisor, result, scratch);
    move64ToDouble_if(jit, I(INT64_MIN), scratch);
    andDouble_fff(jit, dividend, scratch, scratch);
    orDouble_fff(jit, result, scratch, result);
}

void shiftAndAdd(MacroAssembler *jit, GPRReg base, GPRReg index, uint8_t shift, GPRReg dest)
{
    assert(shift < 32);
#if X64
    if (shift <= 3) {
        x86Lea64_xr(jit, (BaseIndex){ .base = base, .index = index, .scale = shift }, dest);
        return;
    }
    GPRReg scratch = base == dest ? scratchRegister : dest;
    move_rr(jit, index, scratch);
    lshift64_ir(jit, I(shift), scratch);
    x86Lea64_xr(jit, (BaseIndex){ .base = base, .index = scratch, .scale = TimesOne }, dest);
#else
    addLeftShift64_rrir(jit, base, index, I(shift), dest);
#endif
}
