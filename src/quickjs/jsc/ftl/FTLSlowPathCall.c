/// Slow calls out of FTL code: the place that calls saves the registers of the arguments, a thunk that places with the same key share saves the rest. After ftl/FTLSlowPathCall.cpp, FTLSlowPathCall.h and
/// FTLSlowPathCallKey.h and, for the thunk and its table, FTLThunks.cpp and FTLThunks.h of JavaScriptCore (two-clause BSD).
#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include "AssemblyHelpers.h"
#include "FTLSlowPathCall.h"
#include "LinkBuffer.h"
#include "options.h"

enum { wordSize = 8, stackAlignment = 16 };
#define MIN(a, b) ((a) < (b) ? (a) : (b))

void SlowPathCallContext_begin(MacroAssembler *jit, SlowPathCallContext *c, RegisterSet used, uint32_t argumentCount, GPRReg returnRegister, GPRReg indirectCallTarget)
{
    used = RegisterSet_exclude(used, RegisterSet_stackRegisters());
    used = RegisterSet_exclude(used, RegisterSet_reservedHardwareRegisters());
    used = RegisterSet_exclude(used, RegisterSet_calleeSaveRegisters());
    used.upper = 0;
    if (returnRegister != InvalidReg)
        RegisterSet_remove(&used, returnRegister);
    const uint32_t inRegisters = MIN(argumentCount, (uint32_t)NUMBER_OF_ARGUMENT_REGISTERS);
    *c = (SlowPathCallContext){ .argumentCount = argumentCount, .returnRegister = returnRegister, .offsetToSavingArea = (argumentCount - inRegisters) * wordSize };
    RegisterSet convention = { 0, 0 };
    static const uint8_t arguments[NUMBER_OF_ARGUMENT_REGISTERS] = {
        argumentGPR0, argumentGPR1, argumentGPR2, argumentGPR3, argumentGPR4, argumentGPR5,
#if !defined(__x86_64__) && !defined(_M_X64)
        argumentGPR6, argumentGPR7,
#endif
    };
    for (uint32_t i = 0; i < inRegisters; i++)
        RegisterSet_add(&convention, arguments[i]);
    if (returnRegister != InvalidReg)
        RegisterSet_add(&convention, returnValueGPR);
    if (indirectCallTarget != InvalidReg)
        RegisterSet_add(&convention, indirectCallTarget);
    convention = RegisterSet_filter(convention, used);
    c->callingConventionRegisters = convention;
    const uint32_t savedHere = RegisterSet_numberOfSetRegisters(convention);
    c->offset = c->offsetToSavingArea + savedHere * wordSize;
    c->stackBytesNeeded = c->offset + wordSize + (RegisterSet_numberOfSetRegisters(used) - savedHere) * wordSize;
    c->stackBytesNeeded = (c->stackBytesNeeded + stackAlignment - 1) & ~(uint32_t)(stackAlignment - 1);
    subPtr_ir(jit, TrustedImm(c->stackBytesNeeded), stackPointerRegister);
    uint32_t stackIndex = 0;
    for (uint32_t i = GPRInfo_numberOfRegisters; i--;) {
        const GPRReg reg = GPRInfo_toRegister(i);
        if (!RegisterSet_contains(convention, reg))
            continue;
        storePtr_rm(jit, reg, (Address){ stackPointerRegister, (int32_t)(c->offsetToSavingArea + stackIndex++ * wordSize) });
        RegisterSet_remove(&used, reg);
    }
    assert(stackIndex == savedHere);
    c->thunkSaveSet = used;
}

void SlowPathCallContext_end(MacroAssembler *jit, SlowPathCallContext *c)
{
    if (c->returnRegister != InvalidReg)
        move_rr(jit, returnValueGPR, c->returnRegister);
    uint32_t stackIndex = 0;
    for (uint32_t i = GPRInfo_numberOfRegisters; i--;) {
        const GPRReg reg = GPRInfo_toRegister(i);
        if (RegisterSet_contains(c->callingConventionRegisters, reg))
            loadPtr_mr(jit, (Address){ stackPointerRegister, (int32_t)(c->offsetToSavingArea + stackIndex++ * wordSize) }, reg);
    }
    addPtr_ir(jit, TrustedImm(c->stackBytesNeeded), stackPointerRegister);
}

static SlowPathCallKey keyWithTarget(const SlowPathCallContext *c, const void *callTarget, int32_t indirectOffset)
{
    return (SlowPathCallKey){ .callTarget = callTarget, .indirectOffset = indirectOffset, .offset = c->offset, .usedRegisters = c->thunkSaveSet,
        .argumentsIfChecked = Options.clobberAllRegsInFTLICSlowPath ? MIN(c->argumentCount, (uint32_t)NUMBER_OF_ARGUMENT_REGISTERS) : 0 };
}
typedef struct CallToThunk { Call call; VM *vm; SlowPathCallKey key; } CallToThunk;
static void linkCallToThunk(LinkBuffer *l, void *data)
{
    const CallToThunk *it = data;
    LinkBuffer_patch(l, it->call, (uint64_t)(uintptr_t)FTLThunks_getSlowPathCallThunk(it->vm, &it->key));
}
/// MacroAssembler::call(): the address is a number in the code, so that ftlThunkAwareRepatchCall() can put another thunk there. The label that comes back is the one behind the number.
static Call callThunk(MacroAssembler *jit, VM *vm, SlowPathCallKey key)
{
    const CallToThunk it = { MacroAssembler_moveWithPatch(jit, 0, scratchRegister), vm, key };
    call_r(jit, scratchRegister);
    MacroAssembler_addLinkTask(jit, linkCallToThunk, &it, sizeof it);
    return it.call;
}
Call SlowPathCallContext_call(MacroAssembler *jit, VM *vm, SlowPathCallContext *c, const void *callTarget)
{
    assert(callTarget);
    return callThunk(jit, vm, keyWithTarget(c, callTarget, 0));
}
Call SlowPathCallContext_callIndirect(MacroAssembler *jit, VM *vm, SlowPathCallContext *c, Address callTarget)
{
    assert(callTarget.base == nonPreservedNonArgumentGPR0);
    return callThunk(jit, vm, keyWithTarget(c, NULL, callTarget.offset));
}

static void storeCallSite(MacroAssembler *jit, uint32_t callSite)
{
    if (callSite != FTL_noCallSite)
        store32_im(jit, TrustedImm((int32_t)callSite), (Address){ callFrameRegister, (int32_t)offsetof(CallFrame, callSiteIndex) });
}
Call FTL_callOperation(MacroAssembler *jit, VM *vm, RegisterSet used, uint32_t callSite, JumpList *exceptions, const void *function, GPRReg result, uint32_t count, const EmitArg *args)
{
    storeCallSite(jit, callSite);
    SlowPathCallContext context;
    SlowPathCallContext_begin(jit, &context, used, count + 1, result, InvalidReg);
    setupArguments(jit, count, args);
    const Call call = SlowPathCallContext_call(jit, vm, &context, function);
    SlowPathCallContext_end(jit, &context);
    if (exceptions)
        JumpList_append(jit, exceptions, emitExceptionCheck(jit, vm, InvalidReg));
    return call;
}
Call FTL_callOperationIndirect(MacroAssembler *jit, VM *vm, RegisterSet used, uint32_t callSite, JumpList *exceptions, Address function, GPRReg result, uint32_t count, const EmitArg *args)
{
    storeCallSite(jit, callSite);
    SlowPathCallContext context;
    SlowPathCallContext_begin(jit, &context, used, count + 1, result, nonPreservedNonArgumentGPR0);
    setupArgumentsForIndirectCall(jit, function.base, count, args);
    const Call call = SlowPathCallContext_callIndirect(jit, vm, &context, (Address){ nonPreservedNonArgumentGPR0, function.offset });
    SlowPathCallContext_end(jit, &context);
    if (exceptions)
        JumpList_append(jit, exceptions, emitExceptionCheck(jit, vm, InvalidReg));
    return call;
}

typedef union Places { RegisterAtOffsetList list; uint8_t room[sizeof(RegisterAtOffsetList) + 64 * sizeof(RegisterAtOffset)]; } Places;
static void addPlace(Places *p, Reg reg, int32_t offset) { p->list.registers[p->list.count++] = (RegisterAtOffset){ reg, Width64, offset }; }
static void clobberAllBut(MacroAssembler *jit, RegisterSet kept)
{
    const RegisterSet clobbered = RegisterSet_exclude(RegisterSet_registersToSaveForJSCall(RegisterSet_allScalarRegisters()), kept);
    GPRReg some = InvalidReg;
    RegisterSet_for(clobbered, reg) {
        if (Reg_isGPR(reg))
            move32_ir(jit, TrustedImm(0x1337beef), some = reg);
        else
            move64ToDouble_rf(jit, some, reg);
    }
}

ExecutableMemoryHandle *FTL_slowPathCallThunkGenerator(VM *vm, const SlowPathCallKey *key)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    const RegisterSet none = { 0, 0 };
    int32_t offset = (int32_t)key->offset + wordSize;
#if defined(__x86_64__) || defined(_M_X64)
    offset += wordSize;
#endif
    Places general, floating;
    general.list.count = floating.list.count = 0;
    RegisterSet_for(key->usedRegisters, reg) {
        addPlace(Reg_isGPR(reg) ? &general : &floating, reg, offset);
        offset += wordSize;
    }
    moveRegisters(jit, &general.list, stackPointerRegister, none, true);
    moveRegisters(jit, &floating.list, stackPointerRegister, none, true);
    preserveReturnAddressAfterCall(jit, nonPreservedNonArgumentGPR1);
    storePtr_rm(jit, nonPreservedNonArgumentGPR1, (Address){ stackPointerRegister, (int32_t)key->offset });
    prepareCallOperation(jit, vm);
    if (Options.clobberAllRegsInFTLICSlowPath) {
        static const uint8_t arguments[] = {
            argumentGPR0, argumentGPR1, argumentGPR2, argumentGPR3, argumentGPR4, argumentGPR5,
#if !defined(__x86_64__) && !defined(_M_X64)
            argumentGPR6, argumentGPR7,
#endif
        };
        RegisterSet kept = none;
        for (uint32_t i = 0; i < key->argumentsIfChecked; i++)
            RegisterSet_add(&kept, arguments[i]);
        if (!key->callTarget)
            RegisterSet_add(&kept, nonPreservedNonArgumentGPR0);
        clobberAllBut(jit, kept);
    }
    if (key->callTarget)
        MacroAssembler_callOperation(jit, key->callTarget);
    else
        call_m(jit, (Address){ nonPreservedNonArgumentGPR0, key->indirectOffset });
    loadPtr_mr(jit, (Address){ stackPointerRegister, (int32_t)key->offset }, nonPreservedNonReturnGPR);
    restoreReturnAddressBeforeReturn(jit, nonPreservedNonReturnGPR);
    moveRegisters(jit, &floating.list, stackPointerRegister, none, false);
    moveRegisters(jit, &general.list, stackPointerRegister, none, false);
    ret(jit);
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_FTLThunk, JITCompilationMustSucceed), "FTL slow path call thunk");
    Arena_end(&arena);
    return code;
}

static bool isSameKey(const SlowPathCallKey *a, const SlowPathCallKey *b)
{
    return a->callTarget == b->callTarget && a->indirectOffset == b->indirectOffset && a->offset == b->offset && a->usedRegisters.bits == b->usedRegisters.bits
        && a->usedRegisters.upper == b->usedRegisters.upper && a->argumentsIfChecked == b->argumentsIfChecked;
}
static uint32_t hashOfKey(const SlowPathCallKey *key)
{
    uint64_t h = ((uintptr_t)key->callTarget ^ key->usedRegisters.bits * UINT64_C(0xff51afd7ed558ccd)) + key->offset + (uint32_t)key->indirectOffset;
    return (uint32_t)(h * UINT64_C(0x9e3779b97f4a7c15) >> 32);
}
static __typeof__(((FTLThunks *)0)->entries) placeFor(__typeof__(((FTLThunks *)0)->entries) entries, uint32_t capacity, const SlowPathCallKey *key)
{
    uint32_t i = hashOfKey(key) & (capacity - 1);
    while (entries[i].code && !isSameKey(&entries[i].key, key))
        i = (i + 1) & (capacity - 1);
    return &entries[i];
}
static __typeof__(((FTLThunks *)0)->fromThunk) placeForThunk(__typeof__(((FTLThunks *)0)->fromThunk) table, uint32_t capacity, const void *thunk)
{
    uint32_t i = (uint32_t)((uintptr_t)thunk * UINT64_C(0x9e3779b97f4a7c15) >> 32) & (capacity - 1);
    while (table[i].thunk && table[i].thunk != thunk)
        i = (i + 1) & (capacity - 1);
    return &table[i];
}
static void grow(FTLThunks *t)
{
    const uint32_t capacity = t->capacity ? t->capacity * 2 : 32;
    __typeof__(t->entries) entries = calloc(capacity, sizeof *entries);
    __typeof__(t->fromThunk) fromThunk = calloc(capacity, sizeof *fromThunk);
    if (!entries || !fromThunk)
        abort();
    for (uint32_t i = 0; i < t->capacity; i++) {
        if (t->entries[i].code)
            *placeFor(entries, capacity, &t->entries[i].key) = t->entries[i];
        if (t->capacity && t->fromThunk[i].thunk)
            *placeForThunk(fromThunk, capacity, t->fromThunk[i].thunk) = t->fromThunk[i];
    }
    free(t->entries), free(t->fromThunk);
    t->entries = entries, t->fromThunk = fromThunk, t->capacity = capacity;
}
const void *FTLThunks_getSlowPathCallThunk(VM *vm, const SlowPathCallKey *key)
{
    FTLThunks *t = VM_ftlThunks(vm);
    Lock_lock(&t->lock);
    if ((t->count + 1) * 2 > t->capacity)
        grow(t);
    __typeof__(t->entries) entry = placeFor(t->entries, t->capacity, key);
    if (!entry->code) {
        entry->key = *key;
        entry->code = FTL_slowPathCallThunkGenerator(vm, key);
        t->count++;
        __typeof__(t->fromThunk) back = placeForThunk(t->fromThunk, t->capacity, entry->code->start);
        back->thunk = entry->code->start, back->key = *key;
    }
    const void *start = entry->code->start;
    Lock_unlock(&t->lock);
    return start;
}
SlowPathCallKey FTLThunks_keyForSlowPathCallThunk(VM *vm, const void *thunk)
{
    FTLThunks *t = VM_ftlThunks(vm);
    Lock_lock(&t->lock);
    if (!thunk || !t->capacity || placeForThunk(t->fromThunk, t->capacity, thunk)->thunk != thunk)
        abort();
    const SlowPathCallKey key = placeForThunk(t->fromThunk, t->capacity, thunk)->key;
    Lock_unlock(&t->lock);
    return key;
}
void FTLThunks_destroy(VM *vm)
{
    FTLThunks *t = VM_ftlThunks(vm);
    for (uint32_t i = 0; i < t->capacity; i++) {
        if (t->entries[i].code)
            ExecutableMemoryHandle_deref(vm, t->entries[i].code);
    }
    free(t->entries), free(t->fromThunk);
    t->entries = NULL, t->fromThunk = NULL, t->capacity = t->count = 0;
}
