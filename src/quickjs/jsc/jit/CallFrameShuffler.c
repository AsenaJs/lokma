/// Moves the values of a call into its frame. After jit/CallFrameShuffler.cpp, CallFrameShuffler64.cpp, CallFrameShuffleData.cpp and CachedRecovery.h (BSD, two clauses).
#include "CallFrameShuffler.h"
#include "code_block.h"
#include <assert.h>
#include <stdlib.h>

#if defined(__x86_64__) || defined(_M_X64)
#define X64 1
#else
#define X64 0
#endif
#define I TrustedImm
#define RELEASE_ASSERT(x) do { if (!(x)) abort(); } while (0)
enum { CallerFrameAndPC_sizeInRegisters = 2, stackAlignmentRegisters = 2, JITUnexpectedCallFrameSize = 277, numberOfRegs = 64, int52ShiftAmount = 12 };

typedef Vector(VirtualRegister) VirtualRegisters;
/// One value: where it is now, the slots of the new frame that want it, and the register that wants it.
typedef struct CachedRecovery {
    struct CachedRecovery *next;
    VirtualRegisters targets;
    ValueRecovery recovery;
    GPRReg wantedGPR;
    FPRReg wantedFPR;
} CachedRecovery;
struct CallFrameShuffler {
    MacroAssembler *jit;
    CachedRecovery *cachedRecoveries;
    CachedRecovery **oldFrame, **newFrame;
    uint32_t oldFrameSize, newFrameSize;
    int32_t alignedOldFrameSize, alignedNewFrameSize, frameDelta, oldFrameOffset, newFrameOffset;
    VirtualRegister dangerFrontier;
    uint64_t lockedRegisters;
    CachedRecovery *registers[numberOfRegs], *newRegisters[numberOfRegs];
    GPRReg numberTagRegister, oldFrameBase, newFrameBase;
    bool didExtendFrame;
    uint32_t numPassedArgs, numParameters;
};
typedef CallFrameShuffler S;

void CallFrameShuffleData_init(CallFrameShuffleData *data)
{
    *data = (CallFrameShuffleData){ .numLocals = UINT32_MAX, .numPassedArgs = UINT32_MAX, .numParameters = UINT32_MAX, .numberTagRegister = InvalidReg, .callee = ValueRecovery_none() };
    for (uint32_t i = 0; i < numberOfRegs; i++)
        data->registers[i] = ValueRecovery_none();
}
void CallFrameShuffleData_setupCalleeSaveRegisters(CallFrameShuffleData *data, const RegisterAtOffsetList *list)
{
    RegisterSet calleeSaveRegisters = RegisterSet_vmCalleeSaveRegisters();
    for (uint32_t i = 0; i < list->count; i++) {
        RegisterAtOffset entry = list->registers[i];
        if (RegisterSet_contains(calleeSaveRegisters, entry.reg))
            data->registers[entry.reg] = ValueRecovery_displacedInJSStack(entry.offset / 8, DataFormatJS);
    }
    RegisterSet_for(calleeSaveRegisters, reg) {
        if (!ValueRecovery_isSet(data->registers[reg]))
            data->registers[reg] = ValueRecovery_inRegister(reg, DataFormatJS);
    }
}
CallFrameShuffleData CallFrameShuffleData_createForBaselineOrLLIntTailCall(Arena *arena, uint32_t argc, uint32_t argv, uint32_t numParameters, GPRReg calleeGPR)
{
    CallFrameShuffleData data;
    CallFrameShuffleData_init(&data);
    data.numPassedArgs = argc;
    data.numParameters = numParameters;
    data.numberTagRegister = numberTagRegister;
    data.numLocals = argv - CallerFrameAndPC_sizeInRegisters;
    data.numArgs = argc;
    data.args = Arena_allocate(arena, argc * sizeof *data.args);
    for (uint32_t i = 0; i < argc; i++)
        data.args[i] = ValueRecovery_displacedInJSStack(virtualRegisterForArgumentIncludingThis(i) - (int32_t)argv, DataFormatJS);
    data.callee = ValueRecovery_inGPR(calleeGPR, DataFormatJS);
    CallFrameShuffleData_setupCalleeSaveRegisters(&data, RegisterAtOffsetList_llintBaselineCalleeSaveRegisters());
    return data;
}

static bool boxingRequiresGPR(const CachedRecovery *c) { return ValueRecovery_dataFormat(c->recovery) == DataFormatDouble; }
static bool boxingRequiresFPR(const CachedRecovery *c)
{
    DataFormat format = ValueRecovery_dataFormat(c->recovery);
    return format == DataFormatInt52 || format == DataFormatStrictInt52;
}
static bool loadsIntoFPR(const CachedRecovery *c)
{
    uint8_t technique = c->recovery.technique;
    return technique == DoubleDisplacedInJSStack || technique == DisplacedInJSStack || technique == CellDisplacedInJSStack;
}
static bool loadsIntoGPR(const CachedRecovery *c) { return ValueRecovery_isInJSStack(c->recovery) && c->recovery.technique != DoubleDisplacedInJSStack; }
static bool isWantedInRegister(const CachedRecovery *c) { return c->wantedGPR != InvalidReg || c->wantedFPR != InvalidReg; }

static bool isLocked(const S *s, Reg reg) { return s->lockedRegisters & RegisterSet_bit(reg); }
static bool isUndecided(const S *s) { return s->newFrameBase == InvalidReg; }
static bool isSlowPath(const S *s) { return s->newFrameBase == stackPointerRegister; }
static int32_t numLocals(const S *s) { return (int32_t)s->oldFrameSize - CallerFrameAndPC_sizeInRegisters; }
static CachedRecovery **oldSlot(const S *s, VirtualRegister reg) { return &s->oldFrame[CallerFrameAndPC_sizeInRegisters - reg - 1]; }
static CachedRecovery *getOld(const S *s, VirtualRegister reg) { return *oldSlot(s, reg); }
static VirtualRegister firstOld(const S *s) { return -numLocals(s); }
enum { lastOld = CallerFrameAndPC_sizeInRegisters - 1, firstNew = 0 };
static bool isValidOld(const S *s, VirtualRegister reg) { return reg >= firstOld(s) && reg <= lastOld; }
static CachedRecovery *getNew(const S *s, VirtualRegister reg) { return s->newFrame[reg]; }
static VirtualRegister lastNew(const S *s) { return (VirtualRegister)s->newFrameSize - 1; }
static VirtualRegister newAsOld(const S *s, VirtualRegister reg) { return reg - s->frameDelta; }
static Address addressForOld(const S *s, VirtualRegister reg) { return (Address){ s->oldFrameBase, (s->oldFrameOffset + reg) * 8 }; }
static Address addressForNew(const S *s, VirtualRegister reg) { return (Address){ s->newFrameBase, (s->newFrameOffset + reg) * 8 }; }

static CachedRecovery **cachedRecoverySlot(S *s, ValueRecovery recovery)
{
    assert(!ValueRecovery_isConstant(recovery));
    if (ValueRecovery_isInRegisters(recovery))
        return &s->registers[recovery.source.gpr];
    assert(ValueRecovery_isInJSStack(recovery));
    return oldSlot(s, recovery.source.virtualReg);
}
static void clearCachedRecovery(S *s, ValueRecovery recovery)
{
    if (!ValueRecovery_isConstant(recovery))
        *cachedRecoverySlot(s, recovery) = NULL;
}
static void updateRecovery(S *s, CachedRecovery *c, ValueRecovery recovery)
{
    clearCachedRecovery(s, c->recovery);
    c->recovery = recovery;
    *cachedRecoverySlot(s, recovery) = c;
}
static CachedRecovery *addCachedRecovery(S *s, ValueRecovery recovery)
{
    CachedRecovery **slot = ValueRecovery_isConstant(recovery) ? NULL : cachedRecoverySlot(s, recovery);
    if (slot && *slot)
        return *slot;
    CachedRecovery *c = Arena_allocate(MacroAssembler_arena(s->jit), sizeof *c);
    *c = (CachedRecovery){ .next = s->cachedRecoveries, .recovery = recovery, .wantedGPR = InvalidReg, .wantedFPR = InvalidReg };
    s->cachedRecoveries = c;
    if (slot)
        *slot = c;
    return c;
}
static void addNewSlot(S *s, VirtualRegister reg, ValueRecovery recovery)
{
    CachedRecovery *c = addCachedRecovery(s, recovery);
    assert(!c->targets.size || c->targets.data[c->targets.size - 1] < reg);
    Vector_append(MacroAssembler_arena(s->jit), &c->targets, reg);
    s->newFrame[reg] = c;
}
static void addNewRegister(S *s, Reg reg, ValueRecovery recovery)
{
    assert(!s->newRegisters[reg]);
    assert(ValueRecovery_dataFormat(recovery) == DataFormatJS);
    CachedRecovery *c = addCachedRecovery(s, recovery);
    if (Reg_isGPR(reg)) {
        assert(c->wantedGPR == InvalidReg && c->wantedFPR == InvalidReg);
        c->wantedGPR = reg;
    } else {
        assert(c->wantedFPR == InvalidReg && c->wantedGPR == InvalidReg);
        c->wantedFPR = reg;
    }
    s->newRegisters[reg] = c;
}

/// The kinds of the functors of getFreeRegister and ensureRegister.
typedef enum RegisterKind { AnyRegister, AnyGPR, AnyFPR } RegisterKind;
static bool isOfKind(Reg reg, RegisterKind kind) { return kind == AnyRegister || Reg_isGPR(reg) == (kind == AnyGPR); }
static Reg getFreeRegister(S *s, RegisterKind kind)
{
    Reg nonTemp = InvalidReg;
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        if (isLocked(s, reg) || !isOfKind(reg, kind) || s->registers[reg])
            continue;
        if (!s->newRegisters[reg])
            return reg;
        if (nonTemp == InvalidReg)
            nonTemp = reg;
    }
    if (nonTemp == InvalidReg && s->numberTagRegister != InvalidReg && isOfKind(s->numberTagRegister, kind)) {
        assert(isLocked(s, s->numberTagRegister));
        nonTemp = s->numberTagRegister;
        s->lockedRegisters &= ~RegisterSet_bit(nonTemp);
        s->numberTagRegister = InvalidReg;
    }
    return nonTemp;
}
static GPRReg getFreeGPR(S *s) { return getFreeRegister(s, AnyGPR); }
static FPRReg getFreeFPR(S *s) { return getFreeRegister(s, AnyFPR); }

static bool tryAcquireNumberTagRegister(S *s)
{
    if (s->numberTagRegister != InvalidReg)
        return true;
    s->numberTagRegister = getFreeGPR(s);
    if (s->numberTagRegister == InvalidReg)
        return false;
    s->lockedRegisters |= RegisterSet_bit(s->numberTagRegister);
    move_ir(s->jit, I((int64_t)NumberTag), s->numberTagRegister);
    return true;
}
static DataFormat emitStore(S *s, CachedRecovery *c, Address address)
{
    Reg reg = c->recovery.source.gpr;
    switch ((ValueRecoveryTechnique)c->recovery.technique) {
    case InGPR:
        store64_rm(s->jit, reg, address);
        return DataFormatJS;
    case UnboxedInt32InGPR:
        store32_rm(s->jit, reg, address);
        return DataFormatInt32;
    case UnboxedInt52InGPR:
        rshift64_ir(s->jit, I(int52ShiftAmount), reg);
        store64_rm(s->jit, reg, address);
        return DataFormatStrictInt52;
    case UnboxedStrictInt52InGPR:
        store64_rm(s->jit, reg, address);
        return DataFormatStrictInt52;
    case UnboxedCellInGPR:
        store64_rm(s->jit, reg, address);
        return DataFormatCell;
    case UnboxedDoubleInFPR:
        storeDouble_fm(s->jit, reg, address);
        return DataFormatDouble;
    case InFPR:
        storeDouble_fm(s->jit, reg, address);
        return DataFormatJS;
    case ValueRecovery_Constant:
        store64_im(s->jit, I((int64_t)c->recovery.source.constant), address);
        return DataFormatJS;
    case DisplacedInJSStack: case Int32DisplacedInJSStack: case Int52DisplacedInJSStack: case StrictInt52DisplacedInJSStack: case DoubleDisplacedInJSStack: case CellDisplacedInJSStack:
    case BooleanDisplacedInJSStack: case DirectArgumentsThatWereNotCreated: case ClonedArgumentsThatWereNotCreated: case DontKnow:
        break;
    }
    abort();
}
/// Afterwards emitStore() writes the value as a JSValue. Nothing for a constant.
static void emitBox(S *s, CachedRecovery *c)
{
    if (ValueRecovery_isConstant(c->recovery))
        return;
    if (ValueRecovery_isInGPR(c->recovery)) {
        GPRReg gpr = c->recovery.source.gpr;
        DataFormat format = ValueRecovery_dataFormat(c->recovery);
        if (format == DataFormatInt32) {
            zeroExtend32ToWord_rr(s->jit, gpr, gpr);
            uint64_t before = s->lockedRegisters;
            s->lockedRegisters |= RegisterSet_bit(gpr);
            if (X64 && tryAcquireNumberTagRegister(s))
                or64_rr(s->jit, s->numberTagRegister, gpr);
            else
                or64_ir(s->jit, I((int64_t)NumberTag), gpr);
            assert(!(before & RegisterSet_bit(gpr)));
            s->lockedRegisters &= ~RegisterSet_bit(gpr);
            c->recovery = ValueRecovery_inGPR(gpr, DataFormatJS);
            return;
        }
        if (format != DataFormatInt52 && format != DataFormatStrictInt52)
            return;
        if (format == DataFormatInt52)
            rshift64_ir(s->jit, I(int52ShiftAmount), gpr);
        FPRReg resultFPR = getFreeFPR(s);
        assert(resultFPR != InvalidReg);
        convertInt64ToDouble_rf(s->jit, gpr, resultFPR);
        updateRecovery(s, c, ValueRecovery_inFPR(resultFPR, DataFormatDouble));
    }
    RELEASE_ASSERT(ValueRecovery_isInFPR(c->recovery));
    if (ValueRecovery_dataFormat(c->recovery) != DataFormatDouble)
        return;
    FPRReg fpr = c->recovery.source.fpr;
    GPRReg resultGPR = c->wantedGPR;
    if (resultGPR == InvalidReg || s->registers[resultGPR])
        resultGPR = getFreeGPR(s);
    assert(resultGPR != InvalidReg);
    purifyNaN_ff(s->jit, fpr, fpr);
    moveDoubleTo64_fr(s->jit, fpr, resultGPR);
    s->lockedRegisters |= RegisterSet_bit(resultGPR);
    if (tryAcquireNumberTagRegister(s))
        sub64_rr(s->jit, s->numberTagRegister, resultGPR);
    else
        sub64_ir(s->jit, I((int64_t)NumberTag), resultGPR);
    s->lockedRegisters &= ~RegisterSet_bit(resultGPR);
    updateRecovery(s, c, ValueRecovery_inGPR(resultGPR, DataFormatJS));
}

/// Writes to the new frame up to here may hit a slot of the old one that somebody still wants.
static void updateDangerFrontier(S *s)
{
    assert(!isUndecided(s));
    s->dangerFrontier = firstNew - 1;
    for (VirtualRegister reg = lastNew(s); reg >= firstNew; reg--) {
        if (!getNew(s, reg) || !isValidOld(s, newAsOld(s, reg)) || !getOld(s, newAsOld(s, reg)))
            continue;
        s->dangerFrontier = reg;
        break;
    }
}
static bool isDangerNew(const S *s, VirtualRegister reg) { return reg <= s->dangerFrontier; }
static bool hasOnlySafeWrites(const S *s, const CachedRecovery *c)
{
    Vector_for(&c->targets, i) {
        if (isDangerNew(s, c->targets.data[i]))
            return false;
    }
    return true;
}
static bool isFree(const S *s, Reg reg) { return reg != InvalidReg && !s->registers[reg] && !isLocked(s, reg); }
static void emitLoad(S *s, CachedRecovery *c)
{
    if (!ValueRecovery_isInJSStack(c->recovery))
        return;
    VirtualRegister reg = c->recovery.source.virtualReg;
    Address address = addressForOld(s, reg);
    DataFormat format = ValueRecovery_dataFormat(c->recovery);
    bool tryFPR = !(isFree(s, c->wantedGPR) && loadsIntoGPR(c));
    FPRReg resultFPR = InvalidReg;
    if (tryFPR && loadsIntoFPR(c))
        resultFPR = isFree(s, c->wantedFPR) ? c->wantedFPR : getFreeFPR(s);
    if (resultFPR != InvalidReg) {
        loadDouble_mf(s->jit, address, resultFPR);
        updateRecovery(s, c, ValueRecovery_inFPR(resultFPR, format == DataFormatDouble ? DataFormatDouble : DataFormatJS));
    } else {
        assert(loadsIntoGPR(c));
        GPRReg resultGPR = isFree(s, c->wantedGPR) ? c->wantedGPR : getFreeGPR(s);
        assert(resultGPR != InvalidReg);
        load64_mr(s->jit, address, resultGPR);
        updateRecovery(s, c, ValueRecovery_inGPR(resultGPR, format));
    }
    if (reg == newAsOld(s, s->dangerFrontier))
        updateDangerFrontier(s);
}
static bool canLoad(S *s, const CachedRecovery *c)
{
    return !ValueRecovery_isInJSStack(c->recovery) || (loadsIntoFPR(c) && getFreeFPR(s) != InvalidReg) || (loadsIntoGPR(c) && getFreeGPR(s) != InvalidReg);
}
static bool canBox(S *s, const CachedRecovery *c)
{
    return !(boxingRequiresGPR(c) && getFreeGPR(s) == InvalidReg) && !(boxingRequiresFPR(c) && getFreeFPR(s) == InvalidReg);
}
static bool canLoadAndBox(S *s, const CachedRecovery *c)
{
    assert(!loadsIntoFPR(c) || !boxingRequiresFPR(c));
    assert(!loadsIntoGPR(c) || !boxingRequiresGPR(c));
    return canLoad(s, c) && canBox(s, c);
}
static void emitDisplace(S *s, CachedRecovery *c)
{
    Reg wantedReg = c->wantedGPR != InvalidReg ? c->wantedGPR : c->wantedFPR;
    assert(wantedReg != InvalidReg && !isLocked(s, wantedReg));
    CachedRecovery *current = s->registers[wantedReg];
    if (current == c)
        return;
    if (current) {
        DataFormat format = ValueRecovery_dataFormat(current->recovery);
        Reg temp = Reg_isGPR(wantedReg) ? getFreeGPR(s) : getFreeFPR(s);
        assert(temp != InvalidReg);
        Reg_isGPR(wantedReg) ? move_rr(s->jit, wantedReg, temp) : moveDouble_ff(s->jit, wantedReg, temp);
        updateRecovery(s, current, ValueRecovery_inRegister(temp, format));
    }
    assert(!s->registers[wantedReg]);
    Reg from = c->recovery.source.gpr;
    if (ValueRecovery_isConstant(c->recovery)) {
        assert(Reg_isGPR(wantedReg));
        moveValue(s->jit, c->recovery.source.constant, wantedReg, DoNotHaveTagRegisters);
    } else if (ValueRecovery_isInGPR(c->recovery)) {
        Reg_isGPR(wantedReg) ? move_rr(s->jit, from, wantedReg) : move64ToDouble_rf(s->jit, from, wantedReg);
        RELEASE_ASSERT(ValueRecovery_dataFormat(c->recovery) == DataFormatJS);
    } else {
        assert(ValueRecovery_isInFPR(c->recovery));
        if (ValueRecovery_dataFormat(c->recovery) == DataFormatDouble) {
            assert(Reg_isGPR(wantedReg));
            emitBox(s, c);
            assert(s->registers[wantedReg] == c);
            return;
        }
        Reg_isGPR(wantedReg) ? moveDoubleTo64_fr(s->jit, from, wantedReg) : moveDouble_ff(s->jit, from, wantedReg);
    }
    updateRecovery(s, c, ValueRecovery_inRegister(wantedReg, DataFormatJS));
}

static void extendFrameIfNeeded(S *s)
{
    assert(!s->didExtendFrame);
    VirtualRegister firstRead = firstOld(s);
    while (firstRead <= -1 && !getOld(s, firstRead))
        firstRead++;
    uint32_t availableSize = (uint32_t)(firstRead - firstOld(s)), wantedSize = (uint32_t)((int32_t)s->newFrameSize + s->newFrameOffset);
    if (availableSize < wantedSize) {
        uint32_t delta = (wantedSize - availableSize + stackAlignmentRegisters - 1) & ~(uint32_t)(stackAlignmentRegisters - 1);
        CachedRecovery **grown = Arena_allocate(MacroAssembler_arena(s->jit), (s->oldFrameSize + delta) * sizeof *grown);
        for (uint32_t i = 0; i < s->oldFrameSize + delta; i++)
            grown[i] = i < s->oldFrameSize ? s->oldFrame[i] : NULL;
        s->oldFrame = grown;
        s->oldFrameSize += delta;
        subPtr_ir(s->jit, I(delta * 8), stackPointerRegister);
        if (isSlowPath(s))
            s->frameDelta = numLocals(s) + CallerFrameAndPC_sizeInRegisters;
        else {
            assert(s->oldFrameBase == stackPointerRegister);
            s->oldFrameOffset = numLocals(s);
        }
    }
    s->didExtendFrame = true;
}
static void spill(S *s, CachedRecovery *c)
{
    assert(!isSlowPath(s) && ValueRecovery_isInRegisters(c->recovery));
    for (int round = 0; round < 2; round++) {
        VirtualRegister end = newAsOld(s, firstNew) < 0 ? newAsOld(s, firstNew) : 0;
        for (VirtualRegister slot = firstOld(s); slot < end; slot++) {
            if (getOld(s, slot))
                continue;
            DataFormat format = emitStore(s, c, addressForOld(s, slot));
            updateRecovery(s, c, ValueRecovery_displacedInJSStack(slot, format));
            return;
        }
        RELEASE_ASSERT(!s->didExtendFrame);
        extendFrameIfNeeded(s);
    }
    abort();
}
/// First a register that is wanted afterwards: it would be taken for the longest time. Then the value of the first slot of the new frame, which is written last.
static void ensureRegister(S *s, RegisterKind kind)
{
    if (getFreeRegister(s, kind) != InvalidReg)
        return;
#define CAN_SPILL(c) ((c) && ValueRecovery_isInRegisters((c)->recovery) && isOfKind((c)->recovery.source.gpr, kind) && !isLocked(s, (c)->recovery.source.gpr))
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        if (!isLocked(s, reg) && CAN_SPILL(s->newRegisters[reg])) {
            spill(s, s->newRegisters[reg]);
            return;
        }
    }
    for (VirtualRegister reg = firstNew; reg <= lastNew(s); reg++) {
        if (CAN_SPILL(getNew(s, reg))) {
            spill(s, getNew(s, reg));
            return;
        }
    }
    abort();
}
static void ensureBox(S *s, CachedRecovery *c)
{
    if (canBox(s, c))
        return;
    if (boxingRequiresGPR(c))
        ensureRegister(s, AnyGPR);
    if (boxingRequiresFPR(c))
        ensureRegister(s, AnyFPR);
}
static void ensureLoad(S *s, CachedRecovery *c)
{
    if (!canLoad(s, c))
        ensureRegister(s, !loadsIntoFPR(c) ? AnyGPR : loadsIntoGPR(c) ? AnyRegister : AnyFPR);
}

/// False if there is no register for it. All writes have to be safe.
static bool tryWrites(S *s, CachedRecovery *c)
{
    assert(!isUndecided(s));
    bool isInPlace = isSlowPath(s) && ValueRecovery_isInJSStack(c->recovery) && c->targets.size == 1 && newAsOld(s, c->targets.data[0]) == c->recovery.source.virtualReg;
    if (isInPlace)
        s->newFrame[c->targets.data[0]] = NULL;
    else {
        if (!canLoadAndBox(s, c))
            return false;
        emitLoad(s, c);
        emitBox(s, c);
        assert(ValueRecovery_isInRegisters(c->recovery) || ValueRecovery_isConstant(c->recovery));
        Vector_for(&c->targets, i) {
            VirtualRegister target = c->targets.data[i];
            assert(!isDangerNew(s, target));
            emitStore(s, c, addressForNew(s, target));
            s->newFrame[target] = NULL;
        }
    }
    c->targets.size = 0;
    if (!isWantedInRegister(c))
        clearCachedRecovery(s, c->recovery);
    return true;
}
static bool performSafeWrites(S *s)
{
    Arena *arena = MacroAssembler_arena(s->jit);
    VirtualRegister firstSafe, end = lastNew(s) + 1;
    VirtualRegisters failures = { 0 };
    do {
        firstSafe = s->dangerFrontier + 1;
        bool didProgress = false;
        for (VirtualRegister reg = firstSafe; reg < end; reg++) {
            CachedRecovery *c = getNew(s, reg);
            if (!c || !hasOnlySafeWrites(s, c) || isWantedInRegister(c))
                continue;
            if (!tryWrites(s, c))
                Vector_append(arena, &failures, reg);
            didProgress = true;
        }
        end = firstSafe;
        if (didProgress && getFreeRegister(s, AnyRegister) != InvalidReg) {
            uint32_t stillFailing = 0;
            Vector_for(&failures, i) {
                CachedRecovery *c = getNew(s, failures.data[i]);
                if (c && !tryWrites(s, c))
                    failures.data[stillFailing++] = failures.data[i];
            }
            failures.size = stillFailing;
        }
    } while (firstSafe != s->dangerFrontier + 1);
    return !failures.size;
}
static void prepareAny(S *s)
{
    assert(!isUndecided(s));
    updateDangerFrontier(s);
    performSafeWrites(s);
    for (VirtualRegister reg = s->dangerFrontier; reg >= firstNew; reg--) {
        if (reg == s->dangerFrontier) {
            CachedRecovery *c = getOld(s, newAsOld(s, reg));
            assert(c);
            ensureLoad(s, c);
            emitLoad(s, c);
            ensureBox(s, c);
            emitBox(s, c);
            if (hasOnlySafeWrites(s, c))
                tryWrites(s, c);
        }
        assert(!isDangerNew(s, reg));
        CachedRecovery *c = getNew(s, reg);
        if (c && canLoadAndBox(s, c) && hasOnlySafeWrites(s, c) && !isWantedInRegister(c))
            RELEASE_ASSERT(tryWrites(s, c));
    }
    assert(s->dangerFrontier < firstNew);
    for (VirtualRegister reg = firstNew; reg <= lastNew(s); reg++) {
        if (getNew(s, reg))
            RELEASE_ASSERT(tryWrites(s, getNew(s, reg)));
    }
    if (s->numberTagRegister != InvalidReg && s->newRegisters[s->numberTagRegister])
        CallFrameShuffler_releaseGPR(s, s->numberTagRegister);
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        CachedRecovery *c = s->newRegisters[reg];
        if (!c)
            continue;
        emitLoad(s, c);
        emitBox(s, c);
        assert(!c->targets.size);
    }
    if (s->numberTagRegister != InvalidReg)
        CallFrameShuffler_releaseGPR(s, s->numberTagRegister);
    for (VirtualRegister reg = firstNew; reg <= lastNew(s); reg++)
        assert(!getNew(s, reg));
    for (CachedRecovery *c = s->cachedRecoveries; c; c = c->next)
        assert(!c->targets.size && (!isWantedInRegister(c) || !ValueRecovery_isInJSStack(c->recovery)));
    RELEASE_ASSERT(s->numPassedArgs != UINT32_MAX);
    store64_im(s->jit, I(s->numPassedArgs), addressForNew(s, CallFrameSlot_argumentCountIncludingThis));
    if (!isSlowPath(s)) {
        move_rr(s->jit, s->newFrameBase, stackPointerRegister);
        CallFrameShuffler_releaseGPR(s, s->newFrameBase);
    }
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        if (s->newRegisters[reg])
            emitDisplace(s, s->newRegisters[reg]);
    }
}

static int32_t alignedFrameSize(uint32_t argumentCount) { return (int32_t)((CallFrame_headerSizeInRegisters + argumentCount + stackAlignmentRegisters - 1) & ~(uint32_t)(stackAlignmentRegisters - 1)); }
CallFrameShuffler *CallFrameShuffler_new(MacroAssembler *jit, const CallFrameShuffleData *data)
{
    Arena *arena = MacroAssembler_arena(jit);
    S *s = Arena_allocate(arena, sizeof *s);
    *s = (S){ .jit = jit, .oldFrameSize = data->numLocals + CallerFrameAndPC_sizeInRegisters, .newFrameSize = data->numArgs + CallFrame_headerSizeInRegisters, .numberTagRegister = InvalidReg,
        .oldFrameBase = callFrameRegister, .newFrameBase = InvalidReg, .alignedOldFrameSize = alignedFrameSize(data->numParameters), .alignedNewFrameSize = alignedFrameSize(data->numArgs),
        .numPassedArgs = data->numPassedArgs, .numParameters = data->numParameters };
    s->frameDelta = s->alignedNewFrameSize - s->alignedOldFrameSize;
    s->oldFrame = Arena_allocate(arena, s->oldFrameSize * sizeof *s->oldFrame);
    s->newFrame = Arena_allocate(arena, s->newFrameSize * sizeof *s->newFrame);
    memset(s->oldFrame, 0, s->oldFrameSize * sizeof *s->oldFrame);
    memset(s->newFrame, 0, s->newFrameSize * sizeof *s->newFrame);
    s->lockedRegisters = ~RegisterSet_vmCalleeSaveRegisters().bits;
    for (uint32_t i = 0; i < GPRInfo_numberOfRegisters; i++)
        s->lockedRegisters &= ~RegisterSet_bit(GPRInfo_toRegister(i));
    for (uint32_t i = 0; i < FPRInfo_numberOfRegisters; i++)
        s->lockedRegisters &= ~RegisterSet_bit(FPRInfo_toRegister(i));
    assert(!ValueRecovery_isInJSStack(data->callee) || data->callee.source.virtualReg < 0);
    addNewSlot(s, CallFrameSlot_callee, data->callee);
    for (uint32_t i = 0; i < data->numArgs; i++) {
        assert(!ValueRecovery_isInJSStack(data->args[i]) || data->args[i].source.virtualReg < 0);
        addNewSlot(s, virtualRegisterForArgumentIncludingThis(i), data->args[i]);
    }
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        if (ValueRecovery_isSet(data->registers[reg]))
            addNewRegister(s, reg, data->registers[reg]);
    }
    s->numberTagRegister = data->numberTagRegister;
    if (s->numberTagRegister != InvalidReg)
        CallFrameShuffler_lockGPR(s, s->numberTagRegister);
    return s;
}
void CallFrameShuffler_lockGPR(S *s, GPRReg gpr)
{
    assert(Reg_isGPR(gpr) && !isLocked(s, gpr));
    s->lockedRegisters |= RegisterSet_bit(gpr);
}
void CallFrameShuffler_releaseGPR(S *s, GPRReg gpr) { s->lockedRegisters &= ~RegisterSet_bit(gpr); }
GPRReg CallFrameShuffler_acquireGPR(S *s)
{
    ensureRegister(s, AnyGPR);
    GPRReg gpr = getFreeGPR(s);
    assert(!s->registers[gpr]);
    CallFrameShuffler_lockGPR(s, gpr);
    return gpr;
}
void CallFrameShuffler_restoreGPR(S *s, GPRReg gpr)
{
    if (!s->newRegisters[gpr])
        return;
    ensureRegister(s, AnyGPR);
    emitDisplace(s, s->newRegisters[gpr]);
}
CallFrameShuffleData CallFrameShuffler_snapshot(S *s)
{
    assert(isUndecided(s));
    CallFrameShuffleData data;
    CallFrameShuffleData_init(&data);
    data.numLocals = (uint32_t)numLocals(s);
    data.numPassedArgs = s->numPassedArgs;
    data.numParameters = s->numParameters;
    data.callee = getNew(s, CallFrameSlot_callee)->recovery;
    data.numArgs = s->newFrameSize - CallFrame_headerSizeInRegisters;
    data.args = Arena_allocate(MacroAssembler_arena(s->jit), data.numArgs * sizeof *data.args);
    for (uint32_t i = 0; i < data.numArgs; i++)
        data.args[i] = getNew(s, virtualRegisterForArgumentIncludingThis(i))->recovery;
    for (Reg reg = 0; reg < numberOfRegs; reg++) {
        if (s->newRegisters[reg])
            data.registers[reg] = s->newRegisters[reg]->recovery;
    }
    return data;
}
void CallFrameShuffler_setCalleeGPR(S *s, GPRReg gpr)
{
    assert(isUndecided(s) && !s->newRegisters[gpr]);
    CachedRecovery *c = getNew(s, CallFrameSlot_callee);
    if (c->wantedGPR != InvalidReg) {
        s->newRegisters[c->wantedGPR] = NULL;
        c->wantedGPR = InvalidReg;
    }
    addNewRegister(s, gpr, c->recovery);
}

static void emitDeltaCheck(S *s)
{
#if defined(ASSERT_ENABLED) && ASSERT_ENABLED
    GPRReg scratch = getFreeGPR(s);
    if (scratch == InvalidReg)
        return;
    move_rr(s->jit, stackPointerRegister, scratch);
    subPtr_rr(s->jit, callFrameRegister, scratch);
    Jump ok = branch32_cri(s->jit, Equal, scratch, I(-numLocals(s) * 8));
    abortWithReason(s->jit, JITUnexpectedCallFrameSize);
    Jump_link(s->jit, ok);
#else
    (void)s;
#endif
}
void CallFrameShuffler_prepareForSlowPath(S *s)
{
    assert(isUndecided(s));
    emitDeltaCheck(s);
    s->frameDelta = numLocals(s) + CallerFrameAndPC_sizeInRegisters;
    s->newFrameBase = stackPointerRegister;
    s->newFrameOffset = -CallerFrameAndPC_sizeInRegisters;
    extendFrameIfNeeded(s);
    prepareAny(s);
}
void CallFrameShuffler_prepareForTailCall(S *s)
{
    assert(isUndecided(s));
    MacroAssembler *jit = s->jit;
    emitDeltaCheck(s);
    s->oldFrameBase = stackPointerRegister;
    s->oldFrameOffset = numLocals(s);
    GPRReg base = s->newFrameBase = CallFrameShuffler_acquireGPR(s);
    if (X64) {
        addNewSlot(s, 1, ValueRecovery_displacedInJSStack(1, DataFormatJS));
        s->newFrameOffset = -1;
    } else
        s->newFrameOffset = -2;
    load32_mr(jit, addressFor(CallFrameSlot_argumentCountIncludingThis), base);
    Jump argumentCountOK = branch32_cri(jit, BelowOrEqual, base, I(s->numParameters));
    add32_ir(jit, I(stackAlignmentRegisters - 1 + CallFrame_headerSizeInRegisters), base);
    and32_ir(jit, I(-stackAlignmentRegisters), base);
    mul32_irr(jit, I(8), base, base);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, argumentCountOK);
    move32_ir(jit, I(s->alignedOldFrameSize * 8), base);
    Jump_link(jit, done);
    addPtr_rr(jit, callFrameRegister, base);
    subPtr_ir(jit, I((s->alignedNewFrameSize + s->newFrameOffset) * 8), base);
#if !X64
    loadPtr_mr(jit, (Address){ callFrameRegister, 8 }, linkRegister);
#endif
    loadPtr_mr(jit, (Address){ callFrameRegister, 0 }, callFrameRegister);
    prepareAny(s);
}

void prepareForTailCallSlow(MacroAssembler *jit, RegisterSet preserved)
{
    GPRReg newFramePointer = selectScratchGPR(preserved);
    RegisterSet_add(&preserved, newFramePointer);
    GPRReg size = selectScratchGPR(preserved);
    load32_mr(jit, addressFor(CallFrameSlot_argumentCountIncludingThis), size);
    loadPtr_mr(jit, addressFor(CallFrameSlot_codeBlock), newFramePointer);
    load32_mr(jit, (Address){ newFramePointer, offsetof(CodeBlock, numParameters) }, newFramePointer);
    moveConditionally32_crrrrr(jit, Above, newFramePointer, size, newFramePointer, size, size);
    add32_ir(jit, I(stackAlignmentRegisters + CallFrame_headerSizeInRegisters - 1), size);
    and32_ir(jit, I(-stackAlignmentRegisters), size);
    mul32_irr(jit, I(8), size, size);
    addPtr_rrr(jit, callFrameRegister, size, newFramePointer);
    load32_mr(jit, calleeFrameSlot(CallFrameSlot_argumentCountIncludingThis), size);
    add32_ir(jit, I(stackAlignmentRegisters + CallFrame_headerSizeInRegisters - 1), size);
    and32_ir(jit, I(-stackAlignmentRegisters), size);
    mul32_irr(jit, I(8), size, size);
#if X64
    push_m(jit, (Address){ callFrameRegister, 8 });
    subPtr_ir(jit, I(8), size);
#else
    loadPtr_mr(jit, (Address){ callFrameRegister, 8 }, linkRegister);
    subPtr_ir(jit, I(16), size);
#endif
    subPtr_rr(jit, size, newFramePointer);
    loadPtr_mr(jit, (Address){ callFrameRegister, 0 }, callFrameRegister);
    Label copyLoop = MacroAssembler_label(jit);
    subPtr_ir(jit, I(8), size);
    MacroAssembler_invalidateAllTempRegisters(jit);
    load64_xr(jit, (BaseIndex){ .base = stackPointerRegister, .index = size }, scratchRegister);
    store64_rx(jit, scratchRegister, (BaseIndex){ .base = newFramePointer, .index = size });
    Jump_linkTo(jit, branchTest32_crr(jit, NonZero, size, size), copyLoop);
    move_rr(jit, newFramePointer, stackPointerRegister);
}
