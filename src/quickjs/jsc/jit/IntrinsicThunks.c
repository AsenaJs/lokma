/// The functions of the library that have a thunk of their own, and which intrinsic has which. After the second half of jit/ThunkGenerators.cpp and thunkGeneratorForIntrinsic() of runtime/VM.cpp of
/// JavaScriptCore (two-clause and three-clause BSD). Each does the frequent case; what it does not know goes to ThunkID_NativeTailCall, with nothing written.
///
/// Departures: a text has its letters before its flags, so the two are loaded in that order. WasmFunctionIntrinsic has no thunk: WebAssembly has its own entry.
#include "AssemblyHelpers.h"
#include "JITThunks.h"
#include "JSGlobalObject.h"
#include "thunks.h"
#include <math.h>

#define I(value) TrustedImm(value)
#define FIELD(base, type, member) ((Address){ base, offsetof(type, member) })
#define INDEX(base, index, scale) ((BaseIndex){ base, index, scale, 0, Extend_None })

enum { fpRegT0 = firstFPRIndex, fpRegT1, fpRegT2 };
#if defined(__x86_64__) || defined(_M_X64)
static bool supportsFloatingPointRounding(void) { return CPUFeatures_supported() & CPU_SSE4_1; }
#else
static bool supportsFloatingPointRounding(void) { return true; }
#endif

typedef struct Thunk { Arena arena; SpecializedThunkJIT t; } Thunk;
static MacroAssembler *begin(Thunk *thunk, VM *vm, int count)
{
    Arena_begin(&thunk->arena);
    MacroAssembler *jit = MacroAssembler_new(&thunk->arena);
    SpecializedThunkJIT_begin(&thunk->t, jit, vm, count);
    return jit;
}
static ExecutableMemoryHandle *finish(Thunk *thunk, const char *name)
{
    ExecutableMemoryHandle *code = SpecializedThunkJIT_finalize(&thunk->t, JITThunks_get(thunk->t.vm, ThunkID_NativeTailCall), name);
    Arena_end(&thunk->arena);
    return code;
}
static void fail(Thunk *thunk, Jump jump) { SpecializedThunkJIT_appendFailure(&thunk->t, jump); }

/// The letter goes to regT0. `isRelative`: an index below zero counts from the end.
static void stringCharLoad(Thunk *thunk, bool isRelative)
{
    MacroAssembler *jit = thunk->t.jit;
    SpecializedThunkJIT_loadJSStringArgument(&thunk->t, SpecializedThunk_ThisArgument, regT0);
    load64_mr(jit, FIELD(regT0, JSString, fiber), regT0);
    fail(thunk, branchIfRopeStringImpl(jit, regT0));
    load32_mr(jit, FIELD(regT0, StringImpl, length), regT2);
    SpecializedThunkJIT_loadInt32Argument(&thunk->t, 0, regT1, NULL);
    if (isRelative) {
        add32_rrr(jit, regT2, regT1, regT3);
        moveConditionally32_crirrr(jit, LessThan, regT1, I(0), regT3, regT1, regT1);
    }
    fail(thunk, branch32_crr(jit, AboveOrEqual, regT1, regT2));
    load32_mr(jit, FIELD(regT0, StringImpl, hashAndFlags), regT2);
    load64_mr(jit, FIELD(regT0, StringImpl, data), regT0);
    Jump is16Bit = branchTest32_cri(jit, Zero, regT2, I(StringImpl_flagIs8Bit));
    load8_xr(jit, INDEX(regT0, regT1, TimesOne), regT0);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, is16Bit);
    load16_xr(jit, INDEX(regT0, regT1, TimesTwo), regT0);
    Jump_link(jit, done);
}
static void charToString(Thunk *thunk, GPRReg src, GPRReg dst, GPRReg scratch)
{
    MacroAssembler *jit = thunk->t.jit;
    enum { maxSingleCharacterString = 0xff };
    fail(thunk, branch32_cri(jit, Above, src, I(maxSingleCharacterString)));
    move_ir(jit, I((int64_t)(uintptr_t)VM_singleCharacterStrings(thunk->t.vm)), scratch);
    load64_xr(jit, INDEX(scratch, src, TimesEight), dst);
    fail(thunk, branchTest64_crr(jit, Zero, dst, dst));
}
static ExecutableMemoryHandle *charCodeAtThunkGenerator(VM *vm)
{
    Thunk thunk;
    begin(&thunk, vm, 1);
    stringCharLoad(&thunk, false);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);
    return finish(&thunk, "charCodeAt");
}
static ExecutableMemoryHandle *charThunk(VM *vm, bool isRelative, const char *name)
{
    Thunk thunk;
    begin(&thunk, vm, 1);
    stringCharLoad(&thunk, isRelative);
    charToString(&thunk, regT0, regT0, regT1);
    SpecializedThunkJIT_returnJSCell(&thunk.t, regT0);
    return finish(&thunk, name);
}
static ExecutableMemoryHandle *charAtThunkGenerator(VM *vm) { return charThunk(vm, false, "charAt"); }
static ExecutableMemoryHandle *stringAtThunkGenerator(VM *vm) { return charThunk(vm, true, "at"); }
/// Below 256 a code point is a letter, so both functions have the same code.
static ExecutableMemoryHandle *fromCodeThunk(VM *vm, const char *name)
{
    Thunk thunk;
    begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadInt32Argument(&thunk.t, 0, regT0, NULL);
    charToString(&thunk, regT0, regT0, regT1);
    SpecializedThunkJIT_returnJSCell(&thunk.t, regT0);
    return finish(&thunk, name);
}
static ExecutableMemoryHandle *fromCharCodeThunkGenerator(VM *vm) { return fromCodeThunk(vm, "fromCharCode"); }
static ExecutableMemoryHandle *fromCodePointThunkGenerator(VM *vm) { return fromCodeThunk(vm, "fromCodePoint"); }
static ExecutableMemoryHandle *stringPrototypeCodePointAtThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSStringArgument(&thunk.t, SpecializedThunk_ThisArgument, regT0);
    load64_mr(jit, FIELD(regT0, JSString, fiber), regT0);
    fail(&thunk, branchIfRopeStringImpl(jit, regT0));
    load32_mr(jit, FIELD(regT0, StringImpl, length), regT3);
    SpecializedThunkJIT_loadInt32Argument(&thunk.t, 0, regT1, NULL);
    fail(&thunk, branch32_crr(jit, AboveOrEqual, regT1, regT3));

    JumpList done = { 0 };
    load64_mr(jit, FIELD(regT0, StringImpl, data), regT2);
    Jump is16Bit = branchTest32_cmi(jit, Zero, FIELD(regT0, StringImpl, hashAndFlags), I(StringImpl_flagIs8Bit));
    load8_xr(jit, INDEX(regT2, regT1, TimesOne), regT0);
    JumpList_append(jit, &done, MacroAssembler_jump(jit));

    Jump_link(jit, is16Bit);
    load16_xr(jit, INDEX(regT2, regT1, TimesTwo), regT0);
    add32_ir(jit, I(1), regT1);
    JumpList_append(jit, &done, branch32_crr(jit, AboveOrEqual, regT1, regT3));
    and32_irr(jit, I((int32_t)0xfffffc00), regT0, regT3);
    JumpList_append(jit, &done, branch32_cri(jit, NotEqual, regT3, I(0xd800)));
    load16_xr(jit, INDEX(regT2, regT1, TimesTwo), regT2);
    and32_irr(jit, I((int32_t)0xfffffc00), regT2, regT3);
    JumpList_append(jit, &done, branch32_cri(jit, NotEqual, regT3, I(0xdc00)));
    lshift32_ir(jit, I(10), regT0);
    enum { surrogateOffset = (0xd800 << 10) + 0xdc00 - 0x10000 };
    getEffectiveAddress_xr(jit, (BaseIndex){ regT0, regT2, TimesOne, -surrogateOffset, Extend_None }, regT0);
    JumpList_link(jit, &done);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);
    return finish(&thunk, "codePointAt");
}

/// What is true or false of each whole number.
static ExecutableMemoryHandle *int32QuestionThunk(VM *vm, bool answer, const char *name)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    fail(&thunk, branchIfNotInt32(jit, regT0));
    move_ir(jit, I((int64_t)(answer ? ValueTrue : ValueFalse)), regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    return finish(&thunk, name);
}
static ExecutableMemoryHandle *globalIsNaNThunkGenerator(VM *vm) { return int32QuestionThunk(vm, false, "isNaN"); }
static ExecutableMemoryHandle *numberIsNaNThunkGenerator(VM *vm) { return int32QuestionThunk(vm, false, "Number.isNaN"); }
static ExecutableMemoryHandle *globalIsFiniteThunkGenerator(VM *vm) { return int32QuestionThunk(vm, true, "isFinite"); }
static ExecutableMemoryHandle *numberIsFiniteThunkGenerator(VM *vm) { return int32QuestionThunk(vm, true, "Number.isFinite"); }
static ExecutableMemoryHandle *numberIsSafeIntegerThunkGenerator(VM *vm) { return int32QuestionThunk(vm, true, "Number.isSafeInteger"); }
/// Equal words are the same value. Other words can be the same number or text, but never the same object.
static ExecutableMemoryHandle *objectIsThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 2);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT2);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 1, regT4);
    move_ir(jit, I((int64_t)ValueTrue), regT0);
    Jump same = branch64_crr(jit, Equal, regT2, regT4);
    fail(&thunk, branchIfNotCell(jit, regT2));
    fail(&thunk, branchIfNotObject(jit, regT2));
    move_ir(jit, I((int64_t)ValueFalse), regT0);
    Jump_link(jit, same);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    return finish(&thunk, "is");
}
static ExecutableMemoryHandle *numberConstructorCallThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    fail(&thunk, branchIfNotNumber(jit, regT0));
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    return finish(&thunk, "Number");
}
static ExecutableMemoryHandle *stringConstructorCallThunkGenerator(VM *vm)
{
    Thunk thunk;
    begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSStringArgument(&thunk.t, 0, regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    return finish(&thunk, "String");
}
/// For the library that is written in JavaScript (part C9).
static ExecutableMemoryHandle *toIntegerOrInfinityThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    fail(&thunk, branchIfNotInt32(jit, regT0));
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    return finish(&thunk, "toIntegerOrInfinity");
}
static ExecutableMemoryHandle *toLengthThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    fail(&thunk, branchIfNotInt32(jit, regT0));
    move_ir(jit, I(0), regT2);
    moveConditionally32_crirrr(jit, LessThan, regT0, I(0), regT2, regT0, regT0);
    zeroExtend32ToWord_rr(jit, regT0, regT0);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);
    return finish(&thunk, "toLength");
}

static ExecutableMemoryHandle *clz32ThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    Jump notInt32;
    SpecializedThunkJIT_loadInt32Argument(&thunk.t, 0, regT0, &notInt32);
    Label converted = MacroAssembler_label(jit);
    countLeadingZeros32_rr(jit, regT0, regT1);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT1);
    Jump_link(jit, notInt32);
    SpecializedThunkJIT_loadDoubleArgument(&thunk.t, 0, fpRegT0, regT0);
    Jump_linkTo(jit, branchTruncateDoubleToInt32_fr(jit, fpRegT0, regT0, true), converted);
    fail(&thunk, MacroAssembler_jump(jit));
    return finish(&thunk, "clz32");
}
static ExecutableMemoryHandle *imulThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 2);
    Jump notInt32[2];
    SpecializedThunkJIT_loadInt32Argument(&thunk.t, 0, regT0, &notInt32[0]);
    Label hasFirst = MacroAssembler_label(jit);
    SpecializedThunkJIT_loadInt32Argument(&thunk.t, 1, regT1, &notInt32[1]);
    Label hasSecond = MacroAssembler_label(jit);
    mul32_rr(jit, regT1, regT0);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);
    for (int i = 0; i < 2; i++) {
        const GPRReg to = i ? regT1 : regT0;
        Jump_link(jit, notInt32[i]);
        SpecializedThunkJIT_loadDoubleArgument(&thunk.t, i, fpRegT0, to);
        Jump_linkTo(jit, branchTruncateDoubleToInt32_fr(jit, fpRegT0, to, true), i ? hasSecond : hasFirst);
        fail(&thunk, MacroAssembler_jump(jit));
    }
    return finish(&thunk, "imul");
}
static ExecutableMemoryHandle *sqrtThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadDoubleArgument(&thunk.t, 0, fpRegT0, regT0);
    sqrtDouble_ff(jit, fpRegT0, fpRegT0);
    SpecializedThunkJIT_returnDouble(&thunk.t, fpRegT0);
    return finish(&thunk, "sqrt");
}
/// fpRegT0 as a whole number where it is one, but for -0. `notInt32` may have jumps already.
static ExecutableMemoryHandle *finishRounding(Thunk *thunk, JumpList *notInt32, const char *name)
{
    MacroAssembler *jit = thunk->t.jit;
    branchConvertDoubleToInt32(jit, fpRegT0, regT0, notInt32, fpRegT1, true);
    SpecializedThunkJIT_returnInt32(&thunk->t, regT0);
    JumpList_link(jit, notInt32);
    SpecializedThunkJIT_returnDouble(&thunk->t, fpRegT0);
    return finish(thunk, name);
}
/// A whole number is its own answer.
static MacroAssembler *beginRounding(Thunk *thunk, VM *vm)
{
    MacroAssembler *jit = begin(thunk, vm, 1);
    Jump notInt32;
    SpecializedThunkJIT_loadInt32Argument(&thunk->t, 0, regT0, &notInt32);
    SpecializedThunkJIT_returnInt32(&thunk->t, regT0);
    Jump_link(jit, notInt32);
    SpecializedThunkJIT_loadDoubleArgument(&thunk->t, 0, fpRegT0, regT0);
    return jit;
}
static ExecutableMemoryHandle *floorThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = beginRounding(&thunk, vm);
    JumpList doubleResult = { 0 };
    if (supportsFloatingPointRounding()) {
        floorDouble_ff(jit, fpRegT0, fpRegT0);
        return finishRounding(&thunk, &doubleResult, "floor");
    }
    moveZeroToDouble_f(jit, fpRegT1);
    JumpList_append(jit, &doubleResult, branchDouble_cff(jit, DoubleEqualAndOrdered, fpRegT0, fpRegT1));
    Jump isNegative = branchDouble_cff(jit, DoubleLessThanOrUnordered, fpRegT0, fpRegT1);
    Jump isLarge = branchTruncateDoubleToInt32_fr(jit, fpRegT0, regT0, false);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);
    Jump_link(jit, isNegative);
    Jump_link(jit, isLarge);
    SpecializedThunkJIT_callDoubleToDoublePreservingReturn(&thunk.t, floor);
    return finishRounding(&thunk, &doubleResult, "floor");
}
static ExecutableMemoryHandle *ceilThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = beginRounding(&thunk, vm);
    if (supportsFloatingPointRounding())
        ceilDouble_ff(jit, fpRegT0, fpRegT0);
    else
        SpecializedThunkJIT_callDoubleToDoublePreservingReturn(&thunk.t, ceil);
    return finishRounding(&thunk, &(JumpList){ 0 }, "ceil");
}
static ExecutableMemoryHandle *truncThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = beginRounding(&thunk, vm);
    if (supportsFloatingPointRounding())
        roundTowardZeroDouble_ff(jit, fpRegT0, fpRegT0);
    else
        SpecializedThunkJIT_callDoubleToDoublePreservingReturn(&thunk.t, trunc);
    return finishRounding(&thunk, &(JumpList){ 0 }, "trunc");
}
static double jsRound(double value)
{
    double integer = ceil(value);
    return integer - (integer - 0.5 > value);
}
static Imm bitsOf(double value)
{
    int64_t bits;
    memcpy(&bits, &value, sizeof bits);
    return I(bits);
}
static ExecutableMemoryHandle *roundThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = beginRounding(&thunk, vm);
    JumpList doubleResult = { 0 };
    if (!supportsFloatingPointRounding()) {
        SpecializedThunkJIT_callDoubleToDoublePreservingReturn(&thunk.t, jsRound);
        return finishRounding(&thunk, &doubleResult, "round");
    }
    moveZeroToDouble_f(jit, fpRegT1);
    JumpList_append(jit, &doubleResult, branchDouble_cff(jit, DoubleEqualAndOrdered, fpRegT0, fpRegT1));
    ceilDouble_ff(jit, fpRegT0, fpRegT1);
    move64ToDouble_if(jit, bitsOf(-0.5), fpRegT2);
    addDouble_ff(jit, fpRegT1, fpRegT2);
    Jump shouldRoundDown = branchDouble_cff(jit, DoubleGreaterThanAndOrdered, fpRegT2, fpRegT0);
    moveDouble_ff(jit, fpRegT1, fpRegT0);
    Jump rounded = MacroAssembler_jump(jit);
    Jump_link(jit, shouldRoundDown);
    move64ToDouble_if(jit, bitsOf(1), fpRegT2);
    subDouble_fff(jit, fpRegT1, fpRegT2, fpRegT0);
    Jump_link(jit, rounded);
    return finishRounding(&thunk, &doubleResult, "round");
}
static ExecutableMemoryHandle *functionOfDoublesThunk(VM *vm, SpecializedThunkDoubleFunction *function, const char *name)
{
    Thunk thunk;
    begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadDoubleArgument(&thunk.t, 0, fpRegT0, regT0);
    SpecializedThunkJIT_callDoubleToDoublePreservingReturn(&thunk.t, function);
    SpecializedThunkJIT_returnDouble(&thunk.t, fpRegT0);
    return finish(&thunk, name);
}
static ExecutableMemoryHandle *expThunkGenerator(VM *vm) { return functionOfDoublesThunk(vm, exp, "exp"); }
static ExecutableMemoryHandle *logThunkGenerator(VM *vm) { return functionOfDoublesThunk(vm, log, "log"); }
static ExecutableMemoryHandle *absThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    Jump notInt32 = branchIfNotInt32(jit, regT0);
    rshift32_rir(jit, regT0, I(31), regT1);
    add32_rr(jit, regT1, regT0);
    xor32_rr(jit, regT1, regT0);
    Jump isIntMin = branchTest32_crr(jit, Signed, regT0, regT0);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT0);

    Jump_link(jit, notInt32);
    fail(&thunk, branchIfNotNumber(jit, regT0));
    unboxDouble(jit, regT0, regT0, fpRegT0);
    Label isDouble = MacroAssembler_label(jit);
    absDouble_ff(jit, fpRegT0, fpRegT1);
    boxDouble(jit, fpRegT1, regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);

    Jump_link(jit, isIntMin);
    convertInt32ToDouble_rf(jit, regT0, fpRegT0);
    Jump_linkTo(jit, MacroAssembler_jump(jit), isDouble);
    return finish(&thunk, "abs");
}
static ExecutableMemoryHandle *signThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 1);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    Jump notInt32 = branchIfNotInt32(jit, regT0);
    rshift32_rir(jit, regT0, I(31), regT1);
    neg32_rr(jit, regT0, regT2);
    urshift32_ir(jit, I(31), regT2);
    or32_rr(jit, regT2, regT1);
    SpecializedThunkJIT_returnInt32(&thunk.t, regT1);

    Jump_link(jit, notInt32);
    fail(&thunk, branchIfNotNumber(jit, regT0));
    unboxDouble(jit, regT0, regT0, fpRegT0);
    moveZeroToDouble_f(jit, fpRegT1);
    Jump notPositive = branchDouble_cff(jit, DoubleLessThanOrEqualOrUnordered, fpRegT0, fpRegT1);
    move_ir(jit, I((int64_t)JSValue_fromInt32(1)), regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    Jump_link(jit, notPositive);
    Jump notNegative = branchDouble_cff(jit, DoubleGreaterThanOrEqualOrUnordered, fpRegT0, fpRegT1);
    move_ir(jit, I((int64_t)JSValue_fromInt32(-1)), regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    Jump_link(jit, notNegative);
    SpecializedThunkJIT_returnDouble(&thunk.t, fpRegT0);
    return finish(&thunk, "sign");
}
static ExecutableMemoryHandle *randomThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 0);
    load64_mr(jit, FIELD(callFrameRegister, CallFrame, callee), regT0);
    emitLoadStructure(jit, regT0, regT0);
    load64_mr(jit, FIELD(regT0, Structure, realm), regT0);
    add64_ir(jit, I(offsetof(JSGlobalObject, weakRandom)), regT0);
    emitRandomThunk(jit, regT0, regT1, regT2, regT3, fpRegT0);
    SpecializedThunkJIT_returnDouble(&thunk.t, fpRegT0);
    return finish(&thunk, "random");
}
#if !defined(__x86_64__) && !defined(_M_X64)
static ExecutableMemoryHandle *minMaxThunk(VM *vm, bool isMax, const char *name)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, 2);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 0, regT0);
    SpecializedThunkJIT_loadJSArgument(&thunk.t, 1, regT2);
    fail(&thunk, branchIfNotNumber(jit, regT0));
    fail(&thunk, branchIfNotNumber(jit, regT2));
    JumpList compare = { 0 };

    Jump leftNotInt32 = branchIfNotInt32(jit, regT0);
    Jump rightNotInt32 = branchIfNotInt32(jit, regT2);
    moveConditionally32_crrrrr(jit, isMax ? LessThan : GreaterThan, regT0, regT2, regT2, regT0, regT0);
    SpecializedThunkJIT_returnJSValue(&thunk.t, regT0);
    Jump_link(jit, rightNotInt32);
    convertInt32ToDouble_rf(jit, regT0, fpRegT0);
    unboxDouble(jit, regT2, regT4, fpRegT1);
    JumpList_append(jit, &compare, MacroAssembler_jump(jit));

    Jump_link(jit, leftNotInt32);
    unboxDouble(jit, regT0, regT4, fpRegT0);
    rightNotInt32 = branchIfNotInt32(jit, regT2);
    convertInt32ToDouble_rf(jit, regT2, fpRegT1);
    JumpList_append(jit, &compare, MacroAssembler_jump(jit));
    Jump_link(jit, rightNotInt32);
    unboxDouble(jit, regT2, regT4, fpRegT1);
    JumpList_link(jit, &compare);
    (isMax ? doubleMax_fff : doubleMin_fff)(jit, fpRegT0, fpRegT1, fpRegT0);
    return finishRounding(&thunk, &(JumpList){ 0 }, name);
}
static ExecutableMemoryHandle *minThunkGenerator(VM *vm) { return minMaxThunk(vm, false, "min"); }
static ExecutableMemoryHandle *maxThunkGenerator(VM *vm) { return minMaxThunk(vm, true, "max"); }
#else
#define minThunkGenerator NULL
#define maxThunkGenerator NULL
#endif

/// Goes on only for a list of whole numbers or of values. Gives the jump of the second.
static Jump arrayWithInt32OrContiguous(Thunk *thunk, GPRReg array, GPRReg scratch)
{
    MacroAssembler *jit = thunk->t.jit;
    SpecializedThunkJIT_loadCellArgument(&thunk->t, SpecializedThunk_ThisArgument, array);
    fail(thunk, branchIfNotType(jit, array, ArrayType, ArrayType));
    load8_mr(jit, FIELD(array, JSCell, indexingTypeAndMisc), scratch);
    and32_ir(jit, I(IndexingModeMask), scratch);
    Jump isContiguous = branch32_cri(jit, Equal, scratch, I(IsArray | ContiguousShape));
    fail(thunk, branch32_cri(jit, NotEqual, scratch, I(IsArray | Int32Shape)));
    return isContiguous;
}
/// Up to eight arguments, where there is room. A store that would need a write barrier goes the slow way before anything is written.
static ExecutableMemoryHandle *arrayPushThunkGenerator(VM *vm)
{
    enum { maxArgumentCount = 8 };
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, SpecializedThunk_AnyCount);
    const GPRReg array = regT0, count = regT1, butterfly = regT2, length = regT3, scratch = regT4, index = regT5, value = regT6;
    const BaseIndex argument = { callFrameRegister, index, TimesEight, (CallFrame_thisArgumentOffset + 1) * 8, Extend_None };

    load32_mr(jit, FIELD(callFrameRegister, CallFrame, argumentCountIncludingThis), count);
    sub32_ir(jit, I(1), count);
    fail(&thunk, branchTest32_crr(jit, Zero, count, count));
    fail(&thunk, branch32_cri(jit, Above, count, I(maxArgumentCount)));
    Jump isContiguous = arrayWithInt32OrContiguous(&thunk, array, scratch);

    move_ir(jit, I(0), index);
    Label areInt32 = MacroAssembler_label(jit);
    load64_xr(jit, argument, value);
    fail(&thunk, branchIfNotInt32(jit, value));
    add32_ir(jit, I(1), index);
    Jump_linkTo(jit, branch32_crr(jit, Below, index, count), areInt32);
    Jump mayStore = MacroAssembler_jump(jit);

    Jump_link(jit, isContiguous);
    Jump noBarrier = barrierBranch(jit, vm, array, scratch);
    move_ir(jit, I(0), index);
    Label areNoCells = MacroAssembler_label(jit);
    load64_xr(jit, argument, value);
    fail(&thunk, branchIfCell(jit, value));
    add32_ir(jit, I(1), index);
    Jump_linkTo(jit, branch32_crr(jit, Below, index, count), areNoCells);
    Jump_link(jit, noBarrier);
    Jump_link(jit, mayStore);

    load64_mr(jit, FIELD(array, JSObject, butterfly), butterfly);
    load32_mr(jit, (Address){ butterfly, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) }, length);
    add32_rrr(jit, length, count, scratch);
    fail(&thunk, branch32_crm(jit, Above, scratch, (Address){ butterfly, (int32_t)offsetof(IndexingHeader, vectorLength) - (int32_t)sizeof(IndexingHeader) }));
    store32_rm(jit, scratch, (Address){ butterfly, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) });
    move_ir(jit, I(0), index);
    Label store = MacroAssembler_label(jit);
    load64_xr(jit, argument, value);
    store64_rx(jit, value, INDEX(butterfly, length, TimesEight));
    add32_ir(jit, I(1), length);
    add32_ir(jit, I(1), index);
    Jump_linkTo(jit, branch32_crr(jit, Below, index, count), store);
    SpecializedThunkJIT_returnInt32(&thunk.t, length);
    return finish(&thunk, "push");
}
/// The last element, if it is there.
static ExecutableMemoryHandle *arrayPopThunkGenerator(VM *vm)
{
    Thunk thunk;
    MacroAssembler *jit = begin(&thunk, vm, SpecializedThunk_AnyCount);
    const GPRReg value = regT0, array = regT1, butterfly = regT2, length = regT3, scratch = regT4;
    Jump_link(jit, arrayWithInt32OrContiguous(&thunk, array, scratch));
    load64_mr(jit, FIELD(array, JSObject, butterfly), butterfly);
    load32_mr(jit, (Address){ butterfly, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) }, length);
    fail(&thunk, branchTest32_crr(jit, Zero, length, length));
    sub32_ir(jit, I(1), length);
    load64_xr(jit, INDEX(butterfly, length, TimesEight), value);
    fail(&thunk, branchIfEmpty(jit, value));
    store64_ix(jit, I((int64_t)ValueEmpty), INDEX(butterfly, length, TimesEight));
    store32_rm(jit, length, (Address){ butterfly, (int32_t)offsetof(IndexingHeader, publicLength) - (int32_t)sizeof(IndexingHeader) });
    SpecializedThunkJIT_returnJSValue(&thunk.t, value);
    return finish(&thunk, "pop");
}

const char *const intrinsicNames[] = {
#define JSC_INTRINSIC(name) #name,
#include "intrinsics.def"
#undef JSC_INTRINSIC
};
ThunkGenerator *VM_thunkGeneratorForIntrinsic(Intrinsic intrinsic)
{
    static ThunkGenerator *const generators[numberOfIntrinsics] = {
        [CharCodeAtIntrinsic] = charCodeAtThunkGenerator, [CharAtIntrinsic] = charAtThunkGenerator, [StringPrototypeAtIntrinsic] = stringAtThunkGenerator,
        [StringPrototypeCodePointAtIntrinsic] = stringPrototypeCodePointAtThunkGenerator, [FromCharCodeIntrinsic] = fromCharCodeThunkGenerator, [FromCodePointIntrinsic] = fromCodePointThunkGenerator,
        [GlobalIsNaNIntrinsic] = globalIsNaNThunkGenerator, [NumberIsNaNIntrinsic] = numberIsNaNThunkGenerator, [GlobalIsFiniteIntrinsic] = globalIsFiniteThunkGenerator,
        [NumberIsFiniteIntrinsic] = numberIsFiniteThunkGenerator, [NumberIsSafeIntegerIntrinsic] = numberIsSafeIntegerThunkGenerator, [ObjectIsIntrinsic] = objectIsThunkGenerator,
        [Clz32Intrinsic] = clz32ThunkGenerator, [IMulIntrinsic] = imulThunkGenerator, [SqrtIntrinsic] = sqrtThunkGenerator, [AbsIntrinsic] = absThunkGenerator, [SignIntrinsic] = signThunkGenerator,
        [FloorIntrinsic] = floorThunkGenerator, [CeilIntrinsic] = ceilThunkGenerator, [TruncIntrinsic] = truncThunkGenerator, [RoundIntrinsic] = roundThunkGenerator, [ExpIntrinsic] = expThunkGenerator,
        [LogIntrinsic] = logThunkGenerator, [RandomIntrinsic] = randomThunkGenerator, [MinIntrinsic] = minThunkGenerator, [MaxIntrinsic] = maxThunkGenerator,
        [ArrayPushIntrinsic] = arrayPushThunkGenerator, [ArrayPopIntrinsic] = arrayPopThunkGenerator, [NumberConstructorIntrinsic] = numberConstructorCallThunkGenerator,
        [StringConstructorIntrinsic] = stringConstructorCallThunkGenerator, [ToIntegerOrInfinityIntrinsic] = toIntegerOrInfinityThunkGenerator, [ToLengthIntrinsic] = toLengthThunkGenerator,
        [BoundFunctionCallIntrinsic] = boundFunctionCallGenerator,
    };
    return generators[intrinsic];
}
