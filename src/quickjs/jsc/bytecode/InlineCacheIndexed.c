/// Inline caches by index: lists of each kind, texts, arguments and typed arrays. After bytecode/InlineCacheCompiler.cpp of JavaScriptCore (two-clause BSD).
///
/// A handler asks for an Int32 key and then for the kind of the elements, not for the structure, so one handler serves all objects of a kind. No scratch register is asked for that a place has not got:
/// a load has three on x64, a store two.
#include "InlineCacheIndexed.h"
#include "executable.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define I(n) TrustedImm(n)
#define FIELD(base, type, field) ((Address){ base, (int32_t)offsetof(type, field) })
#define HEADER(butterfly, field) ((Address){ butterfly, (int32_t)offsetof(IndexingHeader, field) - (int32_t)sizeof(IndexingHeader) })
#define ELEMENT(base_, index_, scale_, offset_) ((BaseIndex){ .base = base_, .index = index_, .scale = scale_, .offset = (int32_t)(offset_) })
#define FALL(jump) JumpList_append(jit, &jumps->fallThrough, jump)
#define IGNORE(jump) JumpList_append(jit, &jumps->failAndIgnore, jump)
#define REPATCH(jump) JumpList_append(jit, &jumps->failAndRepatch, jump)
#define IGNORE_AFTER(jump) JumpList_append(jit, &jumps->failAndIgnoreAfterPreserve, jump)
#define REPATCH_AFTER(jump) JumpList_append(jit, &jumps->failAndRepatchAfterPreserve, jump)
#define REGISTERS \
    [[maybe_unused]] const GPRReg base = regs->baseGPR, property = regs->propertyGPR, value = regs->valueGPR, profile = regs->arrayProfileGPR, scratch = regs->scratchGPR, scratch2 = regs->scratch2GPR, \
        scratch3 = regs->scratch3GPR; \
    [[maybe_unused]] const FPRReg scratchFPR = regs->scratchFPR
#define ARGUMENTS MacroAssembler *jit, const IndexedAccessRegisters *regs, IndexedAccessJumps *jumps, const IndexedAccessHooks *hooks
enum { IndexingShapeAndWritabilityMask = IndexingShapeMask | CopyOnWrite, maxSingleCharacter = 0xff, caseLoad = 0, caseStore, caseIn, casesOfOneKind = 3, casesOfOneType = 2 * casesOfOneKind };

static void preserveScratch(MacroAssembler *jit, const IndexedAccessHooks *hooks)
{
    if (hooks->preserveScratch)
        hooks->preserveScratch(jit, hooks->context);
}
static void succeed(MacroAssembler *jit, const IndexedAccessHooks *hooks) { hooks->succeed(jit, hooks->context); }
static void moveValueTo(MacroAssembler *jit, JSValue v, GPRReg to) { move_ir(jit, I((int64_t)v), to); }
static void setFlag(MacroAssembler *jit, GPRReg profile, uint32_t flag)
{
    if (profile != InvalidReg)
        or32_im(jit, I((int32_t)flag), FIELD(profile, ArrayProfile, arrayProfileFlags));
}
static void loadShape(MacroAssembler *jit, GPRReg base, int32_t mask, GPRReg to)
{
    load8_mr(jit, FIELD(base, JSCell, indexingTypeAndMisc), to);
    and32_ir(jit, I(mask), to);
}

static void emitArrayLengthStoreAccess(ARGUMENTS)
{
    REGISTERS;
    loadShape(jit, base, IndexingModeMask, scratch);
    Jump isInt32 = branch32_cri(jit, Equal, scratch, I(IsArray | Int32Shape));
    Jump isContiguous = branch32_cri(jit, Equal, scratch, I(IsArray | ContiguousShape));
    FALL(branch32_cri(jit, NotEqual, scratch, I(IsArray | DoubleShape)));
    move_ir(jit, I((int64_t)PNaN_BITS), scratch);
    Jump holeReady = MacroAssembler_jump(jit);
    Jump_link(jit, isInt32);
    Jump_link(jit, isContiguous);
    moveValueTo(jit, ValueEmpty, scratch);
    Jump_link(jit, holeReady);
    IGNORE(branchIfNotInt32(jit, value));
    preserveScratch(jit, hooks);

    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch2);
    load32_mr(jit, HEADER(scratch2, publicLength), scratch3);
    IGNORE_AFTER(branch32_crr(jit, Above, value, scratch3));
    Label loop = MacroAssembler_label(jit);
    Jump done = branch32_crr(jit, BelowOrEqual, scratch3, value);
    sub32_ir(jit, I(1), scratch3);
    store64_rx(jit, scratch, ELEMENT(scratch2, scratch3, TimesEight, 0));
    Jump_linkTo(jit, MacroAssembler_jump(jit), loop);
    Jump_link(jit, done);
    store32_rm(jit, value, HEADER(scratch2, publicLength));
    succeed(jit, hooks);
}

static void emitIndexedScopedArgumentsAccess(ARGUMENTS, bool isIn)
{
    REGISTERS;
    FALL(branchIfNotType(jit, base, ScopedArgumentsType, ScopedArgumentsType));
    preserveScratch(jit, hooks);
    IGNORE_AFTER(branch32_crm(jit, AboveOrEqual, property, FIELD(base, ScopedArguments, totalLength)));

    loadPtr_mr(jit, FIELD(base, ScopedArguments, table), scratch);
    load32_mr(jit, FIELD(scratch, ScopedArgumentsTable, length), scratch2);
    Jump overflowCase = branch32_crr(jit, AboveOrEqual, property, scratch2);
    loadPtr_mr(jit, FIELD(base, ScopedArguments, scope), scratch2);
    loadPtr_mr(jit, FIELD(scratch, ScopedArgumentsTable, arguments), scratch);
    zeroExtend32ToWord_rr(jit, property, scratch3);
    load32_xr(jit, ELEMENT(scratch, scratch3, TimesFour, 0), scratch);
    IGNORE_AFTER(branch32_cri(jit, Equal, scratch, I((int32_t)invalidScopeOffset)));
    if (isIn)
        moveValueTo(jit, ValueTrue, value);
    else
        load64_xr(jit, ELEMENT(scratch2, scratch, TimesEight, offsetof(JSLexicalEnvironment, variables)), value);
    Jump done = MacroAssembler_jump(jit);

    Jump_link(jit, overflowCase);
    sub32_rr(jit, property, scratch2);
    neg32_r(jit, scratch2);
    loadPtr_mr(jit, FIELD(base, ScopedArguments, storage), scratch3);
    load64_xr(jit, ELEMENT(scratch3, scratch2, TimesEight, 0), scratch);
    IGNORE_AFTER(branchIfEmpty(jit, scratch));
    isIn ? moveValueTo(jit, ValueTrue, value) : move_rr(jit, scratch, value);
    Jump_link(jit, done);
    succeed(jit, hooks);
}

static void emitIndexedDirectArgumentsAccess(ARGUMENTS, bool isIn)
{
    REGISTERS;
    FALL(branchIfNotType(jit, base, DirectArgumentsType, DirectArgumentsType));
    load32_mr(jit, FIELD(base, DirectArguments, length), scratch);
    REPATCH(branch32_crr(jit, AboveOrEqual, property, scratch));
    REPATCH(branchTest64_cmi(jit, NonZero, FIELD(base, DirectArguments, mappedArguments), I(-1)));
    if (isIn)
        moveValueTo(jit, ValueTrue, value);
    else {
        zeroExtend32ToWord_rr(jit, property, scratch);
        load64_xr(jit, ELEMENT(base, scratch, TimesEight, offsetof(DirectArguments, storage)), value);
    }
    succeed(jit, hooks);
}

static void emitIndexedStringAccess(ARGUMENTS, VM *vm, bool isIn)
{
    REGISTERS;
    FALL(branchIfNotString(jit, base));
    preserveScratch(jit, hooks);
    loadPtr_mr(jit, FIELD(base, JSString, fiber), scratch2);
    IGNORE_AFTER(branchIfRopeStringImpl(jit, scratch2));
    load32_mr(jit, FIELD(scratch2, StringImpl, length), scratch);
    IGNORE_AFTER(branch32_crr(jit, AboveOrEqual, property, scratch));
    if (isIn)
        moveValueTo(jit, ValueTrue, value);
    else {
        assert(vm);
        load32_mr(jit, FIELD(scratch2, StringImpl, hashAndFlags), scratch);
        loadPtr_mr(jit, FIELD(scratch2, StringImpl, data), scratch2);
        Jump is16Bit = branchTest32_cri(jit, Zero, scratch, I(StringImpl_flagIs8Bit));
        zeroExtend32ToWord_rr(jit, property, scratch);
        load8_xr(jit, ELEMENT(scratch2, scratch, TimesOne, 0), scratch2);
        Jump is8BitLoadDone = MacroAssembler_jump(jit);
        Jump_link(jit, is16Bit);
        zeroExtend32ToWord_rr(jit, property, scratch);
        load16_xr(jit, ELEMENT(scratch2, scratch, TimesTwo, 0), scratch2);
        Jump_link(jit, is8BitLoadDone);
        IGNORE_AFTER(branch32_cri(jit, Above, scratch2, I(maxSingleCharacter)));
        move_ir(jit, I((int64_t)(uintptr_t)VM_singleCharacterStrings(vm)), scratch);
        loadPtr_xr(jit, ELEMENT(scratch, scratch2, TimesEight, 0), value);
    }
    succeed(jit, hooks);
}

static void emitIndexedArrayStorageLoadOrIn(ARGUMENTS, bool isIn)
{
    REGISTERS;
    loadShape(jit, base, IndexingShapeMask, scratch);
    sub32_ir(jit, I(ArrayStorageShape), scratch);
    FALL(branch32_cri(jit, Above, scratch, I(SlowPutArrayStorageShape - ArrayStorageShape)));
    preserveScratch(jit, hooks);
    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
    IGNORE_AFTER(branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, vectorLength)));
    zeroExtend32ToWord_rr(jit, property, scratch2);
    load64_xr(jit, ELEMENT(scratch, scratch2, TimesEight, offsetof(ArrayStorage, vector)), scratch);
    IGNORE_AFTER(branchIfEmpty(jit, scratch));
    isIn ? moveValueTo(jit, ValueTrue, value) : move_rr(jit, scratch, value);
    succeed(jit, hooks);
}
static void emitIndexedArrayLoadOrIn(ARGUMENTS, uint8_t expectedShape, bool isIn)
{
    REGISTERS;
    loadShape(jit, base, IndexingShapeMask, scratch);
    FALL(branch32_cri(jit, NotEqual, scratch, I(expectedShape)));
    preserveScratch(jit, hooks);
    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
    IGNORE_AFTER(branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, publicLength)));
    zeroExtend32ToWord_rr(jit, property, scratch2);
    if (expectedShape == DoubleShape) {
        loadDouble_xf(jit, ELEMENT(scratch, scratch2, TimesEight, 0), scratchFPR);
        IGNORE_AFTER(branchIfNaN(jit, scratchFPR));
        isIn ? moveValueTo(jit, ValueTrue, value) : boxDouble(jit, scratchFPR, value);
    } else {
        load64_xr(jit, ELEMENT(scratch, scratch2, TimesEight, 0), scratch);
        IGNORE_AFTER(branchIfEmpty(jit, scratch));
        isIn ? moveValueTo(jit, ValueTrue, value) : move_rr(jit, scratch, value);
    }
    succeed(jit, hooks);
}

/// The answer is the number 1, as that of the slow operation.
static void emitIndexedArrayDelete(ARGUMENTS, uint8_t expectedShape)
{
    REGISTERS;
    load8_mr(jit, FIELD(base, JSCell, type), scratch);
    Jump isFinalObject = branch32_cri(jit, Equal, scratch, I(FinalObjectType));
    FALL(branch32_cri(jit, NotEqual, scratch, I(ArrayType)));
    Jump_link(jit, isFinalObject);
    loadShape(jit, base, IndexingShapeAndWritabilityMask, scratch);
    FALL(branch32_cri(jit, NotEqual, scratch, I(expectedShape)));
    preserveScratch(jit, hooks);
    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
    Jump isOutOfBounds = branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, vectorLength));
    zeroExtend32ToWord_rr(jit, property, scratch2);
    store64_ix(jit, I(expectedShape == DoubleShape ? (int64_t)PNaN_BITS : (int64_t)ValueEmpty), ELEMENT(scratch, scratch2, TimesEight, 0));
    Label deleted = MacroAssembler_label(jit);
    move_ir(jit, I(1), value);
    succeed(jit, hooks);
    Jump_link(jit, isOutOfBounds);
    Jump_linkTo(jit, branch32_cri(jit, GreaterThanOrEqual, property, I(0)), deleted);
    IGNORE_AFTER(MacroAssembler_jump(jit));
}

static void loadShapeForStore(ARGUMENTS, uint8_t expectedShape)
{
    REGISTERS;
    load8_mr(jit, FIELD(base, JSCell, indexingTypeAndMisc), scratch);
    FALL(branchTest32_cri(jit, NonZero, scratch, I(CopyOnWrite)));
    and32_ir(jit, I(IndexingShapeMask), scratch);
    FALL(branch32_cri(jit, NotEqual, scratch, I(expectedShape)));
    preserveScratch(jit, hooks);
    loadPtr_mr(jit, FIELD(base, JSObject, butterfly), scratch);
}
static void emitIndexedArrayStorageStore(ARGUMENTS)
{
    REGISTERS;
    loadShapeForStore(jit, regs, jumps, hooks, ArrayStorageShape);
    IGNORE_AFTER(branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, vectorLength)));
    zeroExtend32ToWord_rr(jit, property, scratch2);
    const BaseIndex slot = ELEMENT(scratch, scratch2, TimesEight, offsetof(ArrayStorage, vector));
    Jump isHole = branchTest64_cxi(jit, Zero, slot, I(-1));
    Label storeResult = MacroAssembler_label(jit);
    store64_rx(jit, value, slot);
    succeed(jit, hooks);

    Jump_link(jit, isHole);
    setFlag(jit, profile, ArrayProfileFlag_MayStoreHole);
    add32_im(jit, I(1), FIELD(scratch, ArrayStorage, numValuesInVector));
    Jump_linkTo(jit, branch32_crm(jit, Below, scratch2, HEADER(scratch, publicLength)), storeResult);
    add32_ir(jit, I(1), scratch2);
    store32_rm(jit, scratch2, HEADER(scratch, publicLength));
    sub32_ir(jit, I(1), scratch2);
    Jump_linkTo(jit, MacroAssembler_jump(jit), storeResult);
}
static void emitIndexedArrayStore(ARGUMENTS, uint8_t expectedShape)
{
    REGISTERS;
    loadShapeForStore(jit, regs, jumps, hooks, expectedShape);
    Jump isOutOfBounds = branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, publicLength));
    Label storeResult = MacroAssembler_label(jit);
    const BaseIndex slot = ELEMENT(scratch, scratch2, TimesEight, 0);
    if (expectedShape == DoubleShape) {
        Jump notInt = branchIfNotInt32(jit, value);
        convertInt32ToDouble_rf(jit, value, scratchFPR);
        Jump ready = MacroAssembler_jump(jit);
        Jump_link(jit, notInt);
        unboxDouble(jit, value, scratch2, scratchFPR);
        REPATCH_AFTER(branchIfNaN(jit, scratchFPR));
        Jump_link(jit, ready);
        zeroExtend32ToWord_rr(jit, property, scratch2);
        storeDouble_fx(jit, scratchFPR, slot);
    } else {
        zeroExtend32ToWord_rr(jit, property, scratch2);
        if (expectedShape == Int32Shape)
            REPATCH_AFTER(branchIfNotInt32(jit, value));
        store64_rx(jit, value, slot);
    }
    succeed(jit, hooks);

    Jump_link(jit, isOutOfBounds);
    IGNORE_AFTER(branch32_crm(jit, AboveOrEqual, property, HEADER(scratch, vectorLength)));
    setFlag(jit, profile, ArrayProfileFlag_MayStoreHole);
    add32_irr(jit, I(1), property, scratch2);
    store32_rm(jit, scratch2, HEADER(scratch, publicLength));
    Jump_linkTo(jit, MacroAssembler_jump(jit), storeResult);
}

_Static_assert(AccessCase_IndexedTypedArrayInt8Store == AccessCase_IndexedTypedArrayInt8Load + caseStore && AccessCase_IndexedTypedArrayInt8In == AccessCase_IndexedTypedArrayInt8Load + caseIn
    && AccessCase_IndexedResizableTypedArrayInt8Load == AccessCase_IndexedTypedArrayInt8Load + casesOfOneKind && AccessCase_IndexedTypedArrayUint8Load == AccessCase_IndexedTypedArrayInt8Load + casesOfOneType,
    "the order of the cases");
#define LOKMA_ONE(name) _Static_assert((AccessCase_IndexedTypedArray##name##Load - AccessCase_IndexedTypedArrayInt8Load) / casesOfOneType == name##ArrayType - Int8ArrayType, "the order of the types");
FOR_EACH_IC_TYPED_ARRAY(LOKMA_ONE)
#undef LOKMA_ONE
static bool isTypedArrayCase(AccessCaseType type) { return type >= AccessCase_IndexedTypedArrayInt8Load && type <= AccessCase_IndexedResizableTypedArrayFloat64In; }
uint8_t AccessCaseType_typedArrayType(AccessCaseType type)
{
    assert(isTypedArrayCase(type));
    return (uint8_t)(Int8ArrayType + (type - AccessCase_IndexedTypedArrayInt8Load) / casesOfOneType);
}
static bool isFloatType(uint8_t type) { return type == Float16ArrayType || type == Float32ArrayType || type == Float64ArrayType; }
static void checkView(ARGUMENTS, uint8_t type, bool isResizable)
{
    REGISTERS;
    (void)hooks;
    FALL(branch8_cmi(jit, NotEqual, FIELD(base, JSCell, type), I(type)));
    if (!isResizable)
        FALL(branchTest8_cmi(jit, NonZero, FIELD(base, JSArrayBufferView, mode), I(isResizableOrGrowableSharedMode)));
}
/// The index, with its sign, in `scratch`; the jump is taken out of bounds.
static Jump checkBounds(MacroAssembler *jit, const IndexedAccessRegisters *regs, uint8_t type, bool isResizable)
{
    REGISTERS;
    if (isResizable)
        loadTypedArrayLength(jit, base, scratch2, scratch, scratch2, type);
    signExtend32To64_rr(jit, property, scratch);
    return isResizable ? branch64_crr(jit, AboveOrEqual, scratch, scratch2) : branch64_crm(jit, AboveOrEqual, scratch, FIELD(base, JSArrayBufferView, length));
}
static void emitIndexedTypedArrayLoadOrIn(ARGUMENTS, uint8_t type, bool isResizable, bool isIn)
{
    REGISTERS;
    checkView(jit, regs, jumps, hooks, type, isResizable);
    preserveScratch(jit, hooks);
    Jump isOutOfBounds = checkBounds(jit, regs, type, isResizable);
    if (isIn)
        moveValueTo(jit, ValueTrue, value);
    else {
        loadPtr_mr(jit, FIELD(base, JSArrayBufferView, vector), scratch2);
        Jump done = { 0 };
        switch ((int)type) {
        case Int8ArrayType: load8SignedExtendTo32_xr(jit, ELEMENT(scratch2, scratch, TimesOne, 0), value); break;
        case Uint8ArrayType: case Uint8ClampedArrayType: load8_xr(jit, ELEMENT(scratch2, scratch, TimesOne, 0), value); break;
        case Int16ArrayType: load16SignedExtendTo32_xr(jit, ELEMENT(scratch2, scratch, TimesTwo, 0), value); break;
        case Uint16ArrayType: load16_xr(jit, ELEMENT(scratch2, scratch, TimesTwo, 0), value); break;
        case Int32ArrayType: load32_xr(jit, ELEMENT(scratch2, scratch, TimesFour, 0), value); break;
        case Uint32ArrayType: {
            load32_xr(jit, ELEMENT(scratch2, scratch, TimesFour, 0), value);
            Jump canBeInt = branch32_cri(jit, GreaterThanOrEqual, value, I(0));
            convertUInt32ToDouble_rf(jit, value, scratchFPR);
            boxDouble(jit, scratchFPR, value);
            done = MacroAssembler_jump(jit);
            Jump_link(jit, canBeInt);
            break;
        }
        case Float16ArrayType:
            loadFloat16_xf(jit, ELEMENT(scratch2, scratch, TimesTwo, 0), scratchFPR);
            convertFloat16ToDouble_ff(jit, scratchFPR, scratchFPR);
            break;
        case Float32ArrayType:
            loadFloat_xf(jit, ELEMENT(scratch2, scratch, TimesFour, 0), scratchFPR);
            convertFloatToDouble_ff(jit, scratchFPR, scratchFPR);
            break;
        case Float64ArrayType: loadDouble_xf(jit, ELEMENT(scratch2, scratch, TimesEight, 0), scratchFPR); break;
        }
        if (isFloatType(type)) {
            purifyNaN_ff(jit, scratchFPR, scratchFPR);
            boxDouble(jit, scratchFPR, value);
        } else
            boxInt32(jit, value, value);
        if (type == Uint32ArrayType)
            Jump_link(jit, done);
    }
    succeed(jit, hooks);

    Jump_link(jit, isOutOfBounds);
    setFlag(jit, profile, ArrayProfileFlag_OutOfBounds);
    moveValueTo(jit, isIn ? ValueFalse : ValueUndefined, value);
    succeed(jit, hooks);
}
static void emitIndexedTypedArrayStore(ARGUMENTS, uint8_t type, bool isResizable, bool isDirect)
{
    REGISTERS;
    checkView(jit, regs, jumps, hooks, type, isResizable);
    if (isFloatType(type)) {
        Jump doubleCase = branchIfNotInt32(jit, value);
        convertInt32ToDouble_rf(jit, value, scratchFPR);
        Jump ready = MacroAssembler_jump(jit);
        Jump_link(jit, doubleCase);
        REPATCH(branchIfNotNumber(jit, value));
        unboxDouble(jit, value, scratch, scratchFPR);
        Jump_link(jit, ready);
    } else
        REPATCH(branchIfNotInt32(jit, value));
    preserveScratch(jit, hooks);
    Jump isOutOfBounds = checkBounds(jit, regs, type, isResizable);
    loadPtr_mr(jit, FIELD(base, JSArrayBufferView, vector), scratch2);
    switch ((int)type) {
    case Uint8ClampedArrayType: {
        getEffectiveAddress_xr(jit, ELEMENT(scratch2, scratch, TimesOne, 0), scratch2);
        move_rr(jit, value, scratch);
        Jump inBounds = branch32_cri(jit, BelowOrEqual, scratch, I(0xff)), tooBig = branch32_cri(jit, GreaterThan, scratch, I(0xff));
        xor32_rr(jit, scratch, scratch);
        Jump clamped = MacroAssembler_jump(jit);
        Jump_link(jit, tooBig);
        move_ir(jit, I(0xff), scratch);
        Jump_link(jit, clamped);
        Jump_link(jit, inBounds);
        store8_rm(jit, scratch, (Address){ scratch2, 0 });
        break;
    }
    case Int8ArrayType: case Uint8ArrayType: store8_rx(jit, value, ELEMENT(scratch2, scratch, TimesOne, 0)); break;
    case Int16ArrayType: case Uint16ArrayType: store16_rx(jit, value, ELEMENT(scratch2, scratch, TimesTwo, 0)); break;
    case Int32ArrayType: case Uint32ArrayType: store32_rx(jit, value, ELEMENT(scratch2, scratch, TimesFour, 0)); break;
    case Float16ArrayType:
        convertDoubleToFloat16_ff(jit, scratchFPR, scratchFPR);
        storeFloat16_fx(jit, scratchFPR, ELEMENT(scratch2, scratch, TimesTwo, 0));
        break;
    case Float32ArrayType:
        convertDoubleToFloat_ff(jit, scratchFPR, scratchFPR);
        storeFloat_fx(jit, scratchFPR, ELEMENT(scratch2, scratch, TimesFour, 0));
        break;
    case Float64ArrayType: storeDouble_fx(jit, scratchFPR, ELEMENT(scratch2, scratch, TimesEight, 0)); break;
    }
    if (isDirect) {
        succeed(jit, hooks);
        Jump_link(jit, isOutOfBounds);
        REPATCH_AFTER(MacroAssembler_jump(jit));
    } else {
        Jump_link(jit, isOutOfBounds);
        succeed(jit, hooks);
    }
}

void InlineCacheCompiler_emitIndexedAccess(MacroAssembler *jit, VM *vm, AccessCaseType type, bool isDirect, const IndexedAccessRegisters *regs, IndexedAccessJumps *jumps, const IndexedAccessHooks *hooks)
{
    if (isTypedArrayCase(type)) {
        const int step = (type - AccessCase_IndexedTypedArrayInt8Load) % casesOfOneType;
        const bool isResizable = step >= casesOfOneKind;
        const uint8_t elements = AccessCaseType_typedArrayType(type);
        if (step % casesOfOneKind == caseStore)
            emitIndexedTypedArrayStore(jit, regs, jumps, hooks, elements, isResizable, isDirect);
        else
            emitIndexedTypedArrayLoadOrIn(jit, regs, jumps, hooks, elements, isResizable, step % casesOfOneKind == caseIn);
        return;
    }
    switch ((int)type) {
    case AccessCase_ArrayLengthStore: emitArrayLengthStoreAccess(jit, regs, jumps, hooks); return;
    case AccessCase_IndexedInt32Load: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, Int32Shape, false); return;
    case AccessCase_IndexedDoubleLoad: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, DoubleShape, false); return;
    case AccessCase_IndexedContiguousLoad: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, ContiguousShape, false); return;
    case AccessCase_IndexedArrayStorageLoad: emitIndexedArrayStorageLoadOrIn(jit, regs, jumps, hooks, false); return;
    case AccessCase_IndexedScopedArgumentsLoad: emitIndexedScopedArgumentsAccess(jit, regs, jumps, hooks, false); return;
    case AccessCase_IndexedDirectArgumentsLoad: emitIndexedDirectArgumentsAccess(jit, regs, jumps, hooks, false); return;
    case AccessCase_IndexedStringLoad: emitIndexedStringAccess(jit, regs, jumps, hooks, vm, false); return;
    case AccessCase_IndexedInt32InHit: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, Int32Shape, true); return;
    case AccessCase_IndexedDoubleInHit: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, DoubleShape, true); return;
    case AccessCase_IndexedContiguousInHit: emitIndexedArrayLoadOrIn(jit, regs, jumps, hooks, ContiguousShape, true); return;
    case AccessCase_IndexedArrayStorageInHit: emitIndexedArrayStorageLoadOrIn(jit, regs, jumps, hooks, true); return;
    case AccessCase_IndexedScopedArgumentsInHit: emitIndexedScopedArgumentsAccess(jit, regs, jumps, hooks, true); return;
    case AccessCase_IndexedDirectArgumentsInHit: emitIndexedDirectArgumentsAccess(jit, regs, jumps, hooks, true); return;
    case AccessCase_IndexedStringInHit: emitIndexedStringAccess(jit, regs, jumps, hooks, vm, true); return;
    case AccessCase_IndexedInt32Store: emitIndexedArrayStore(jit, regs, jumps, hooks, Int32Shape); return;
    case AccessCase_IndexedDoubleStore: emitIndexedArrayStore(jit, regs, jumps, hooks, DoubleShape); return;
    case AccessCase_IndexedContiguousStore: emitIndexedArrayStore(jit, regs, jumps, hooks, ContiguousShape); return;
    case AccessCase_IndexedArrayStorageStore: emitIndexedArrayStorageStore(jit, regs, jumps, hooks); return;
    case AccessCase_IndexedInt32Delete: emitIndexedArrayDelete(jit, regs, jumps, hooks, Int32Shape); return;
    case AccessCase_IndexedDoubleDelete: emitIndexedArrayDelete(jit, regs, jumps, hooks, DoubleShape); return;
    case AccessCase_IndexedContiguousDelete: emitIndexedArrayDelete(jit, regs, jumps, hooks, ContiguousShape); return;
    }
    fprintf(stderr, "InlineCacheIndexed: case %d has no access by index\n", type);
    abort();
}

static void emitReturn(MacroAssembler *jit, void *context)
{
    (void)context;
    InlineCacheCompiler_emitICStubEpilogue(jit);
    ret(jit);
}
/// The way out of all handlers here: a miss that is not worth a look gives the place's countdown back what the slow way will take.
static ExecutableMemoryHandle *finishHandler(Arena *arena, MacroAssembler *jit, VM *vm, GPRReg propertyCacheGPR, IndexedAccessJumps *jumps, const char *name)
{
    if (jumps->failAndIgnore.size || jumps->failAndIgnoreAfterPreserve.size) {
        JumpList_link(jit, &jumps->failAndIgnore);
        JumpList_link(jit, &jumps->failAndIgnoreAfterPreserve);
        add8_im(jit, I(1), FIELD(propertyCacheGPR, PropertyInlineCache, countdown));
    }
    JumpList_link(jit, &jumps->fallThrough);
    JumpList_link(jit, &jumps->failAndRepatch);
    JumpList_link(jit, &jumps->failAndRepatchAfterPreserve);
    InlineCacheCompiler_emitDataICJumpNextHandler(jit);
    LinkBuffer *l = LinkBuffer_new(jit, vm, Profile_InlineCache, JITCompilationMustSucceed);
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(l, name);
    Arena_end(arena);
    return code;
}
static ExecutableMemoryHandle *indexedHandler(VM *vm, AccessCaseType type, AccessType access)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const BaselineICRegisters *b = &baselineICRegisters[access];
    const IndexedAccessRegisters regs = { .baseGPR = b->cache.baseGPR, .propertyGPR = b->cache.extraGPR, .valueGPR = b->cache.valueGPR, .arrayProfileGPR = b->cache.arrayProfileGPR,
        .scratchGPR = b->scratch[0], .scratch2GPR = b->scratch[1], .scratch3GPR = b->scratch[2], .scratchFPR = firstFPRIndex };
    IndexedAccessJumps jumps = { 0 };
    InlineCacheCompiler_emitICStubPrologue(jit);
    if (regs.propertyGPR != InvalidReg)
        JumpList_append(jit, &jumps.failAndRepatch, branchIfNotInt32(jit, regs.propertyGPR));
    InlineCacheCompiler_emitIndexedAccess(jit, vm, type, access == AccessType_PutByValDirectStrict, &regs, &jumps, &(IndexedAccessHooks){ .succeed = emitReturn });
    return finishHandler(&arena, jit, vm, b->cache.propertyCacheGPR, &jumps, "handler by index");
}
/// Nothing on the way has elements: the conditions of the case say so, and the structure of the base is asked.
static ExecutableMemoryHandle *indexedNoIndexingMissHandler(bool isIn, AccessType access)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const BaselineICRegisters *b = &baselineICRegisters[access];
    const GPRReg property = access == AccessType_GetByValWithThis ? b->cache.extra2GPR : b->cache.extraGPR;
    IndexedAccessJumps jumps = { 0 };
    InlineCacheCompiler_emitICStubPrologue(jit);
    JumpList_append(jit, &jumps.fallThrough, branchIfNotInt32(jit, property));
    InlineCacheCompiler_emitDataICCheckStructure(jit, b->cache.baseGPR, b->scratch[0], &jumps.fallThrough);
    JumpList_append(jit, &jumps.failAndIgnore, branch32_cri(jit, LessThan, property, I(0)));
    moveValueTo(jit, isIn ? ValueFalse : ValueUndefined, b->resultGPR);
    emitReturn(jit, NULL);
    return finishHandler(&arena, jit, NULL, b->cache.propertyCacheGPR, &jumps, "handler by index, no elements");
}

#define ONE(name, type, access) ExecutableMemoryHandle *name(void) { return indexedHandler(NULL, AccessCase_##type, access); }
#define GET(name) ONE(getByVal##name##LoadHandler, name##Load, AccessType_GetByVal)
#define IN(name) ONE(inByVal##name##InHitHandler, name##InHit, AccessType_InByVal)
#define PUT(name) ONE(putByVal##name##StoreHandler, name##Store, AccessType_PutByValStrict)
#define DELETE(name) ONE(deleteByVal##name##DeleteHandler, name##Delete, AccessType_DeleteByValStrict)
GET(IndexedInt32) GET(IndexedDouble) GET(IndexedContiguous) GET(IndexedArrayStorage) GET(IndexedScopedArguments) GET(IndexedDirectArguments)
IN(IndexedInt32) IN(IndexedDouble) IN(IndexedContiguous) IN(IndexedArrayStorage) IN(IndexedScopedArguments) IN(IndexedDirectArguments) IN(IndexedString)
PUT(IndexedInt32) PUT(IndexedDouble) PUT(IndexedContiguous) PUT(IndexedArrayStorage)
DELETE(IndexedInt32) DELETE(IndexedDouble) DELETE(IndexedContiguous)
#define LOKMA_ONE(name) \
    GET(IndexedTypedArray##name) GET(IndexedResizableTypedArray##name) PUT(IndexedTypedArray##name) PUT(IndexedResizableTypedArray##name) \
    ONE(inByValIndexedTypedArray##name##InHandler, IndexedTypedArray##name##In, AccessType_InByVal) ONE(inByValIndexedResizableTypedArray##name##InHandler, IndexedResizableTypedArray##name##In, AccessType_InByVal) \
    ONE(putByValDirectIndexedTypedArray##name##StoreHandler, IndexedTypedArray##name##Store, AccessType_PutByValDirectStrict) \
    ONE(putByValDirectIndexedResizableTypedArray##name##StoreHandler, IndexedResizableTypedArray##name##Store, AccessType_PutByValDirectStrict)
FOR_EACH_IC_TYPED_ARRAY(LOKMA_ONE)
#undef LOKMA_ONE
ExecutableMemoryHandle *getByValIndexedStringLoadHandler(VM *vm) { return indexedHandler(vm, AccessCase_IndexedStringLoad, AccessType_GetByVal); }
ONE(putByIdArrayLengthStoreHandler, ArrayLengthStore, AccessType_PutByIdStrict)
ExecutableMemoryHandle *getByValIndexedNoIndexingMissHandler(void) { return indexedNoIndexingMissHandler(false, AccessType_GetByVal); }
ExecutableMemoryHandle *getByValWithThisIndexedNoIndexingMissHandler(void) { return indexedNoIndexingMissHandler(false, AccessType_GetByValWithThis); }
ExecutableMemoryHandle *inByValIndexedNoIndexingInMissHandler(void) { return indexedNoIndexingMissHandler(true, AccessType_InByVal); }

int InlineCacheCompiler_indexedThunk(AccessCaseType type, AccessType access)
{
    const bool isGet = access == AccessType_GetByVal, isIn = access == AccessType_InByVal, isDirect = access == AccessType_PutByValDirectStrict || access == AccessType_PutByValDirectSloppy;
    const bool isPut = isDirect || access == AccessType_PutByValStrict || access == AccessType_PutByValSloppy, isDelete = access == AccessType_DeleteByValStrict || access == AccessType_DeleteByValSloppy;
    switch ((int)type) {
#define CASE(name, suffix, prefix, isPlace) case AccessCase_##name##suffix: return isPlace ? ThunkID_##prefix##name##suffix##Handler : -1;
#define ALL(name) CASE(name, Load, GetByVal, isGet) CASE(name, InHit, InByVal, isIn)
    ALL(IndexedInt32) ALL(IndexedDouble) ALL(IndexedContiguous) ALL(IndexedArrayStorage) ALL(IndexedScopedArguments) ALL(IndexedDirectArguments) ALL(IndexedString)
    CASE(IndexedInt32, Store, PutByVal, isPut) CASE(IndexedDouble, Store, PutByVal, isPut) CASE(IndexedContiguous, Store, PutByVal, isPut) CASE(IndexedArrayStorage, Store, PutByVal, isPut)
    CASE(IndexedInt32, Delete, DeleteByVal, isDelete) CASE(IndexedDouble, Delete, DeleteByVal, isDelete) CASE(IndexedContiguous, Delete, DeleteByVal, isDelete)
    case AccessCase_IndexedNoIndexingMiss:
        return isGet ? ThunkID_GetByValIndexedNoIndexingMissHandler : access == AccessType_GetByValWithThis ? ThunkID_GetByValWithThisIndexedNoIndexingMissHandler : -1;
    case AccessCase_IndexedNoIndexingInMiss: return isIn ? ThunkID_InByValIndexedNoIndexingInMissHandler : -1;
    case AccessCase_ArrayLengthStore: return access == AccessType_PutByIdStrict || access == AccessType_PutByIdSloppy ? ThunkID_PutByIdArrayLengthStoreHandler : -1;
#define TYPED(name) CASE(name, Load, GetByVal, isGet) CASE(name, In, InByVal, isIn) \
    case AccessCase_##name##Store: return isDirect ? ThunkID_PutByValDirect##name##StoreHandler : isPut ? ThunkID_PutByVal##name##StoreHandler : -1;
#define LOKMA_ONE(name) TYPED(IndexedTypedArray##name) TYPED(IndexedResizableTypedArray##name)
    FOR_EACH_IC_TYPED_ARRAY(LOKMA_ONE)
#undef LOKMA_ONE
    }
    return -1;
}
