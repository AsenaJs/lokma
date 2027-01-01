#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "testing.h"
#include "air.h"
#include "AirInternal.h"
#include "AirEmitShuffle.h"
#include "AirDisassembler.h"
#include "LinkBuffer.h"
#include "ExecutableAllocator.h"
#include "options.h"

static pthread_rwlock_t optionLock = PTHREAD_RWLOCK_INITIALIZER;

typedef struct OptionGuard {
    bool locked, hasSaved;
    bool prevTail, prevValidate, prevRand, prevSpillAll, prevCoalesce;
    uint32_t prevMask, prevSeed;
} OptionGuard;
static _Thread_local OptionGuard tlsGuard;

static void releaseGuard(void)
{
    if (tlsGuard.hasSaved) {
        Options.useAirTailCallCodeGenerator = tlsGuard.prevTail;
        Options.airValidateGreedRegAlloc = tlsGuard.prevValidate;
        Options.airRandomizeRegs = tlsGuard.prevRand;
        Options.airGreedyRegAllocSpillsEverything = tlsGuard.prevSpillAll;
        Options.coalesceSpillSlots = tlsGuard.prevCoalesce;
        Options.airRandomizeRegsSeed = tlsGuard.prevSeed;
        CPUFeatures_mask = tlsGuard.prevMask;
        tlsGuard.hasSaved = false;
    }
    if (tlsGuard.locked) {
        tlsGuard.locked = false;
        pthread_rwlock_unlock(&optionLock);
    }
}

static void lockRead(void)
{
    pthread_rwlock_rdlock(&optionLock);
    tlsGuard.locked = true;
}

static void lockWrite(void)
{
    pthread_rwlock_wrlock(&optionLock);
    tlsGuard.locked = true;
    tlsGuard.prevTail = Options.useAirTailCallCodeGenerator;
    tlsGuard.prevValidate = Options.airValidateGreedRegAlloc;
    tlsGuard.prevRand = Options.airRandomizeRegs;
    tlsGuard.prevSpillAll = Options.airGreedyRegAllocSpillsEverything;
    tlsGuard.prevCoalesce = Options.coalesceSpillSlots;
    tlsGuard.prevSeed = Options.airRandomizeRegsSeed;
    tlsGuard.prevMask = CPUFeatures_mask;
    tlsGuard.hasSaved = true;
}

#undef CHECK
#define CHECK(x) ((x) ? (void)0 : (releaseGuard(), Test_fail(__FILE__, __LINE__, #x)))

static AirCode *newAir(Arena *arena, int optLevel, uint32_t numEntrypoints)
{
    Arena_begin(arena);
    B3Procedure *proc = Arena_allocate(arena, sizeof *proc);
    proc->arena = arena;
    proc->numEntrypoints = numEntrypoints;
    AirCode *c = AirCode_new(proc);
    AirCode_setNumEntrypoints(c, numEntrypoints);
    c->optLevel = (uint8_t)optLevel;
    return c;
}

static AirArg t(AirTmp tmp) { return AirArg_tmp(tmp); }
static AirArg regArg(Reg r) { return AirArg_tmp(AirTmp_fromReg(r)); }
static AirArg imm(int64_t v) { return AirArg_imm(v); }
static AirArg bigImm(int64_t v) { return AirArg_bigImm(v); }
static AirArg addr(AirTmp base, int32_t offset) { return AirArg_addr(base, offset); }
static AirArg slotArg(AirStackSlot *s, int32_t offset) { return AirArg_stack(s, offset); }
static AirFrequentedBlock freq(AirBasicBlock *b, FrequencyClass f) { return (AirFrequentedBlock){ b, f }; }

#define I(code, op, ...) AirInst_of((code), Air_##op, NULL, __VA_ARGS__)
#define I0(op) ((AirInst){ .opcode = Air_##op })

typedef struct AirEntry {
    void *address;
    ExecutableMemoryHandle *handle;
} AirEntry;

typedef struct CompiledAir {
    ExecutableMemoryHandle *handle;
    AirEntry entry;
    AirEntry entries[4];
    uint32_t numEntries;
    uint8_t *bytes;
    size_t byteSize;
} CompiledAir;

static CompiledAir compileAirWith(AirCode *c, bool copyBytes)
{
    MacroAssembler *jit = MacroAssembler_new(c->arena);
    Air_prepareForGeneration(c);
    Air_generateCode(c, jit);
    LinkBuffer *link = LinkBuffer_new(jit, NULL, Profile_FTL, JITCompilationMustSucceed);
    CHECK(link);
    CompiledAir result = { 0 };
    result.numEntries = c->entrypointLabels.size;
    if (result.numEntries > 4)
        result.numEntries = 4;
    for (uint32_t i = 0; i < result.numEntries; i++)
        result.entries[i].address = LinkBuffer_locationOf(link, c->entrypointLabels.data[i]);
    if (copyBytes) {
        result.byteSize = LinkBuffer_size(link);
        result.bytes = malloc(result.byteSize ? result.byteSize : 1);
        CHECK(result.bytes);
    }
    result.handle = LinkBuffer_finalizeCode(link, "testair");
    CHECK(result.handle);
    result.entry = (AirEntry){ result.handle->start, result.handle };
    for (uint32_t i = 0; i < result.numEntries; i++)
        result.entries[i].handle = result.handle;
    if (!result.numEntries) {
        result.entries[0] = result.entry;
        result.numEntries = 1;
    }
    if (copyBytes && result.byteSize)
        memcpy(result.bytes, result.handle->start, result.byteSize);
    return result;
}

static void releaseAir(CompiledAir *compiled)
{
    free(compiled->bytes);
    compiled->bytes = NULL;
    if (compiled->handle) {
        ExecutableMemoryHandle_deref(NULL, compiled->handle);
        compiled->handle = NULL;
    }
}

#ifdef LOKMA_AIR_EMULATOR
#include "air/emulator.h"
static int64_t coldHelper(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, double, double);
static int64_t call3(AirEntry fn, int64_t a, int64_t b, int64_t c)
{
    return AirTest_emulate(fn.handle->start, fn.handle->size, fn.address, coldHelper, a, b, c);
}
static int64_t call1(AirEntry fn, int64_t a) { return call3(fn, a, 0, 0); }
static int64_t call2(AirEntry fn, int64_t a, int64_t b) { return call3(fn, a, b, 0); }
static void callPtr(AirEntry fn, void *p) { call1(fn, (intptr_t)p); }
#else
__attribute__((no_sanitize("function"))) static int64_t call1(AirEntry fn, int64_t a) { return ((int64_t (*)(int64_t))fn.address)(a); }
__attribute__((no_sanitize("function"))) static int64_t call2(AirEntry fn, int64_t a, int64_t b) { return ((int64_t (*)(int64_t, int64_t))fn.address)(a, b); }
__attribute__((no_sanitize("function"))) static int64_t call3(AirEntry fn, int64_t a, int64_t b, int64_t c) { return ((int64_t (*)(int64_t, int64_t, int64_t))fn.address)(a, b, c); }
__attribute__((no_sanitize("function"))) static void callPtr(AirEntry fn, void *p) { ((void (*)(void *))fn.address)(p); }
__attribute__((no_sanitize("function"))) static double callDouble2(AirEntry fn, double a, double b) { return ((double (*)(double, double))fn.address)(a, b); }
#endif

static AirOpcode moveForWidth(Bank bank, Width w)
{
    if (bank == GP)
        return w == Width32 ? Air_Move32 : Air_Move;
    return w == Width32 ? Air_MoveFloat : Air_MoveDouble;
}

typedef struct ShuffleSpec {
    uint32_t src, dst;
    Width width;
    bool srcIsImm;
    int64_t immValue;
} ShuffleSpec;

static void verifyShuffle(const ShuffleSpec *specs, uint32_t numSpecs, uint32_t nSlots, Bank bank, bool inMemory, int optLevel)
{
    Arena arena;
    AirCode *c = newAir(&arena, optLevel, 1);
    AirBasicBlock *root = AirCode_addBlock(c, 1.0);
    AirTmp base = AirCode_newTmp(c, GP);
    AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(base)));

    AirArg slots[16];
    CHECK(nSlots <= 16);
    for (uint32_t i = 0; i < nSlots; i++) {
        AirArg memory = addr(base, (int32_t)(i * 8));
        slots[i] = inMemory && (bank == GP || (i & 1)) ? memory : t(AirCode_newTmp(c, bank));
        if (slots[i].kind == AirArg_Tmp)
            AirBasicBlock_append(root, AirInst_of(c, moveForWidth(bank, Width64), NULL, memory, slots[i]));
    }

    AirShufflePair pairs[32];
    CHECK(numSpecs <= 32);
    for (uint32_t i = 0; i < numSpecs; i++) {
        AirArg from;
        if (specs[i].srcIsImm)
            from = AirArg_isValidImmForm(specs[i].immValue) ? imm(specs[i].immValue) : bigImm(specs[i].immValue);
        else
            from = slots[specs[i].src];
        AirArg to = slots[specs[i].dst];
        pairs[i] = (AirShufflePair){ from, to, specs[i].width };
        CHECK(AirShufflePair_bank(&pairs[i]) == bank);
    }
    AirBasicBlock_append(root, Air_createShuffle(c, NULL, pairs, numSpecs));

    for (uint32_t i = 0; i < nSlots; i++) {
        if (slots[i].kind == AirArg_Tmp)
            AirBasicBlock_append(root, AirInst_of(c, moveForWidth(bank, Width64), NULL, slots[i], addr(base, (int32_t)(i * 8))));
    }
    AirBasicBlock_append(root, I0(RetVoid));

    CompiledAir compiled = compileAirWith(c, false);

    uint64_t initial[16], actual[16], expected[16];
    for (uint32_t i = 0; i < nSlots; i++) {
        uint64_t v = UINT64_C(0x1122334455667700) + ((uint64_t)(i + 1) << 36) + (uint64_t)(i * 17 + 3);
        initial[i] = actual[i] = expected[i] = v;
    }
    for (uint32_t i = 0; i < numSpecs; i++) {
        uint64_t srcVal = specs[i].srcIsImm ? (uint64_t)specs[i].immValue : initial[specs[i].src];
        if (specs[i].width == Width32) {
            if (AirArg_isMemory(&slots[specs[i].dst])) {
                uint32_t lo = (uint32_t)srcVal;
                memcpy(&expected[specs[i].dst], &lo, 4);
            } else
                expected[specs[i].dst] = (uint32_t)srcVal;
        } else
            expected[specs[i].dst] = srcVal;
    }

    callPtr(compiled.entry, actual);
    for (uint32_t i = 0; i < nSlots; i++) {
        bool wroteReg32 = false;
        if (slots[i].kind == AirArg_Tmp) {
            for (uint32_t k = 0; k < numSpecs; k++)
                if (specs[k].dst == i && specs[k].width == Width32)
                    wroteReg32 = true;
        }
        if (wroteReg32)
            CHECK((uint32_t)actual[i] == (uint32_t)expected[i]);
        else
            CHECK(actual[i] == expected[i]);
    }

    releaseAir(&compiled);
    Arena_end(&arena);
}

static bool nextPermutation(uint32_t *a, uint32_t n)
{
    if (n < 2)
        return false;
    uint32_t i = n - 2;
    while (a[i] >= a[i + 1]) {
        if (!i)
            return false;
        i--;
    }
    uint32_t j = n - 1;
    while (a[j] <= a[i])
        j--;
    uint32_t tmp = a[i];
    a[i] = a[j];
    a[j] = tmp;
    for (uint32_t l = i + 1, r = n - 1; l < r; l++, r--) {
        tmp = a[l];
        a[l] = a[r];
        a[r] = tmp;
    }
    return true;
}

static void testShufflePermutations(void *a, void *b)
{
    Bank bank = (Bank)(intptr_t)a;
    Width width = (Width)(intptr_t)b;
    lockRead();
    int level = Test_optLevel();
    for (uint32_t n = 2; n <= 5; n++) {
        uint32_t perm[5] = { 0, 1, 2, 3, 4 };
        do {
            ShuffleSpec specs[5];
            for (uint32_t i = 0; i < n; i++)
                specs[i] = (ShuffleSpec){ .src = i, .dst = perm[i], .width = width };
            verifyShuffle(specs, n, n, bank, false, level);
        } while (nextPermutation(perm, n));
    }
    releaseGuard();
}

static void testShuffleMemoryAndMixed(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    int levels[3] = { 0, 1, 2 };
    for (int li = 0; li < 3; li++) {
        int lvl = levels[li];
        const ShuffleSpec chain[] = { { 0, 1, Width64 }, { 1, 2, Width64 }, { 2, 3, Width64 }, { 3, 4, Width64 } };
        verifyShuffle(chain, 4, 5, GP, true, lvl);
        verifyShuffle(chain, 4, 5, FP, true, lvl);

        const ShuffleSpec memSwap[] = { { 0, 1, Width64 }, { 1, 0, Width64 } };
        verifyShuffle(memSwap, 2, 2, GP, true, lvl);
        const ShuffleSpec memSwap32[] = { { 0, 1, Width32 }, { 1, 0, Width32 } };
        verifyShuffle(memSwap32, 2, 2, GP, true, lvl);

        const ShuffleSpec memRing3[] = { { 0, 1, Width64 }, { 1, 2, Width64 }, { 2, 0, Width64 } };
        verifyShuffle(memRing3, 3, 3, GP, true, lvl);
        verifyShuffle(memRing3, 3, 3, FP, true, lvl);

        const ShuffleSpec memRing5[] = { { 0, 1, Width64 }, { 1, 2, Width64 }, { 2, 3, Width64 }, { 3, 4, Width64 }, { 4, 0, Width64 } };
        verifyShuffle(memRing5, 5, 5, GP, true, lvl);

        const ShuffleSpec fanout[] = { { 0, 1, Width64 }, { 0, 2, Width64 }, { 0, 3, Width32 }, { 1, 4, Width64 } };
        verifyShuffle(fanout, 4, 5, GP, false, lvl);
        verifyShuffle(fanout, 4, 5, GP, true, lvl);

        const ShuffleSpec rotateWithFringe[] = {
            { 0, 1, Width64 }, { 1, 2, Width64 }, { 2, 0, Width64 },
            { 0, 3, Width64 }, { 3, 4, Width64 }, { 1, 5, Width32 },
        };
        verifyShuffle(rotateWithFringe, 6, 6, GP, false, lvl);
        verifyShuffle(rotateWithFringe, 6, 6, GP, true, lvl);

        const ShuffleSpec mixedWidths[] = {
            { 0, 1, Width64 }, { 1, 2, Width32 }, { 2, 0, Width64 },
            { 3, 4, Width32 }, { 4, 5, Width64 },
        };
        verifyShuffle(mixedWidths, 5, 6, GP, false, lvl);

        const ShuffleSpec withImms[] = {
            { 0, 1, Width64 }, { 1, 2, Width64 }, { 2, 0, Width64 },
            { .dst = 3, .width = Width64, .srcIsImm = true, .immValue = 42 },
            { .dst = 4, .width = Width32, .srcIsImm = true, .immValue = -17 },
            { .dst = 5, .width = Width64, .srcIsImm = true, .immValue = INT64_C(0x123456789abcdef0) },
        };
        verifyShuffle(withImms, 6, 6, GP, false, lvl);
        verifyShuffle(withImms, 6, 6, GP, true, lvl);
    }
    releaseGuard();
}

static void testShuffleMixedRegAndMem(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    for (int lvl = 0; lvl <= 2; lvl++) {
        Arena arena;
        AirCode *c = newAir(&arena, lvl, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp base = AirCode_newTmp(c, GP);
        AirTmp r0 = AirCode_newTmp(c, GP), r1 = AirCode_newTmp(c, GP), rt = AirCode_newTmp(c, GP);
        AirTmp f0 = AirCode_newTmp(c, FP), f1 = AirCode_newTmp(c, FP), ft = AirCode_newTmp(c, FP);
        AirStackSlot *slotGP = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
        AirStackSlot *slotFP = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);

        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(base)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 0), t(r0)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 8), t(rt)));
        AirBasicBlock_append(root, I(c, Move, t(rt), slotArg(slotGP, 0)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 16), t(r1)));
        AirBasicBlock_append(root, I(c, MoveDouble, addr(base, 32), t(f0)));
        AirBasicBlock_append(root, I(c, MoveDouble, addr(base, 40), t(ft)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(ft), slotArg(slotFP, 0)));
        AirBasicBlock_append(root, I(c, MoveDouble, addr(base, 48), t(f1)));

        AirShufflePair pairs[] = {
            { t(r0), slotArg(slotGP, 0), Width64 },
            { slotArg(slotGP, 0), t(r1), Width64 },
            { t(r1), addr(base, 24), Width64 },
            { addr(base, 24), t(r0), Width64 },
            { t(f0), slotArg(slotFP, 0), Width64 },
            { slotArg(slotFP, 0), t(f1), Width64 },
            { t(f1), addr(base, 56), Width64 },
            { addr(base, 56), t(f0), Width64 },
        };
        AirBasicBlock_append(root, Air_createShuffle(c, NULL, pairs, 8));

        AirBasicBlock_append(root, I(c, Move, t(r0), addr(base, 0)));
        AirBasicBlock_append(root, I(c, Move, slotArg(slotGP, 0), t(rt)));
        AirBasicBlock_append(root, I(c, Move, t(rt), addr(base, 8)));
        AirBasicBlock_append(root, I(c, Move, t(r1), addr(base, 16)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(f0), addr(base, 32)));
        AirBasicBlock_append(root, I(c, MoveDouble, slotArg(slotFP, 0), t(ft)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(ft), addr(base, 40)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(f1), addr(base, 48)));
        AirBasicBlock_append(root, I0(RetVoid));

        CompiledAir compiled = compileAirWith(c, false);
        uint64_t buf[8] = {
            UINT64_C(0x1000000000000001), UINT64_C(0x2000000000000002),
            UINT64_C(0x3000000000000003), UINT64_C(0x4000000000000004),
            UINT64_C(0x3ff0000000000000), UINT64_C(0x4000000000000000),
            UINT64_C(0x4008000000000000), UINT64_C(0x4010000000000000),
        };
        callPtr(compiled.entry, buf);
        CHECK(buf[0] == UINT64_C(0x4000000000000004));
        CHECK(buf[1] == UINT64_C(0x1000000000000001));
        CHECK(buf[2] == UINT64_C(0x2000000000000002));
        CHECK(buf[3] == UINT64_C(0x3000000000000003));
        CHECK(buf[4] == UINT64_C(0x4010000000000000));
        CHECK(buf[5] == UINT64_C(0x3ff0000000000000));
        CHECK(buf[6] == UINT64_C(0x4000000000000000));
        CHECK(buf[7] == UINT64_C(0x4008000000000000));
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    releaseGuard();
}

static void testShuffleZeroScratchPressure(void *a, void *b)
{
    Bank bank = (Bank)(intptr_t)a;
    (void)b;
    lockRead();
    for (int lvl = 1; lvl <= 2; lvl++) {
        Arena arena;
        AirCode *c = newAir(&arena, lvl, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp base = AirCode_newTmp(c, GP);
        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(base)));

        uint32_t count = c->regsInPriorityOrder[bank].size;
        if (bank == GP && count > 1)
            count--;
        CHECK(count >= 2 && count <= 32);
        AirTmp tmps[32];
        AirShufflePair pairs[32];
        AirOpcode mv = moveForWidth(bank, Width64);
        for (uint32_t i = 0; i < count; i++) {
            tmps[i] = AirCode_newTmp(c, bank);
            AirBasicBlock_append(root, AirInst_of(c, mv, NULL, addr(base, (int32_t)(i * 8)), t(tmps[i])));
        }
        for (uint32_t i = 0; i < count; i++)
            pairs[i] = (AirShufflePair){ t(tmps[i]), t(tmps[(i + 1) % count]), Width64 };
        AirBasicBlock_append(root, Air_createShuffle(c, NULL, pairs, count));
        for (uint32_t i = 0; i < count; i++)
            AirBasicBlock_append(root, AirInst_of(c, mv, NULL, t(tmps[i]), addr(base, (int32_t)(i * 8))));
        AirBasicBlock_append(root, I0(RetVoid));

        CompiledAir compiled = compileAirWith(c, false);
        uint64_t buf[32];
        for (uint32_t i = 0; i < count; i++)
            buf[i] = UINT64_C(0x5a5a000000000000) | (uint64_t)(i + 100);
        callPtr(compiled.entry, buf);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t from = (i + count - 1) % count;
            CHECK(buf[i] == (UINT64_C(0x5a5a000000000000) | (uint64_t)(from + 100)));
        }
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    releaseGuard();
}

static void testDirectEmitShuffleStackScratches(void *a, void *b)
{
    Bank bank = (Bank)(intptr_t)a;
    (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *root = AirCode_addBlock(c, 1.0);

    Reg regs[32];
    uint32_t n = 0;
    Vector_for(&c->regsInPriorityOrder[bank], i) {
        Reg r = c->regsInPriorityOrder[bank].data[i];
        if (bank == GP && r == argumentGPR0)
            continue;
        CHECK(n < 32);
        regs[n++] = r;
    }
    CHECK(n >= 4);

    AirStackSlot *baseSave = AirCode_addStackSlot(c, 8, StackSlotKind_Locked);
    AirStackSlot *s0 = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
    AirStackSlot *s1 = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
    AirOpcode mv = moveForWidth(bank, Width64);

    AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), slotArg(baseSave, 0)));
    for (uint32_t i = 0; i < n; i++)
        AirBasicBlock_append(root, AirInst_of(c, mv, NULL, addr(AirTmp_fromReg(argumentGPR0), (int32_t)(i * 8)), regArg(regs[i])));
    uint32_t shuffleAt = root->insts.size;
    AirBasicBlock_append(root, I0(Nop));
    AirBasicBlock_append(root, I(c, Move, slotArg(baseSave, 0), regArg(argumentGPR0)));
    for (uint32_t i = 0; i < n; i++)
        AirBasicBlock_append(root, AirInst_of(c, mv, NULL, regArg(regs[i]), addr(AirTmp_fromReg(argumentGPR0), (int32_t)(i * 8))));
    AirBasicBlock_append(root, I0(RetVoid));

    AirShufflePair pairs[32];
    for (uint32_t i = 0; i < n; i++)
        pairs[i] = (AirShufflePair){ regArg(regs[i]), regArg(regs[(i + 1) % n]), Width64 };
    AirArg scratches[2] = { slotArg(s0, 0), slotArg(s1, 0) };
    AirInsertionSet insertions = { .code = c };
    Air_emitShuffle(c, pairs, n, scratches, bank, NULL, &insertions, shuffleAt, 0);
    AirInsertionSet_execute(&insertions, root);

    CompiledAir compiled = compileAirWith(c, false);
    uint64_t buf[32];
    for (uint32_t i = 0; i < n; i++)
        buf[i] = UINT64_C(0x3f80000000000000) + ((uint64_t)(i + 1) << 12);
    callPtr(compiled.entry, buf);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t prev = (i + n - 1) % n;
        CHECK(buf[i] == UINT64_C(0x3f80000000000000) + ((uint64_t)(prev + 1) << 12));
    }
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void buildPressureCode(AirCode *c, uint32_t count)
{
    AirBasicBlock *entry = AirCode_addBlock(c, 1.0);
    AirBasicBlock *loop = AirCode_addBlock(c, 10.0);
    AirBasicBlock *done = AirCode_addBlock(c, 1.0);
    AirTmp base = AirCode_newTmp(c, GP);
    AirTmp iter = AirCode_newTmp(c, GP);
    AirTmp acc = AirCode_newTmp(c, GP);
    AirCode_addFastTmp(c, iter);
    AirCode_addFastTmp(c, acc);

    AirBasicBlock_append(entry, I(c, Move, regArg(argumentGPR0), t(base)));
    AirBasicBlock_append(entry, I(c, Move, regArg(argumentGPR1), t(iter)));
    AirBasicBlock_append(entry, I(c, Move, imm(0), t(acc)));

    AirTmp tmps[24];
    for (uint32_t i = 0; i < count; i++) {
        tmps[i] = AirCode_newTmp(c, GP);
        AirBasicBlock_append(entry, I(c, Move, addr(base, (int32_t)(i * 8)), t(tmps[i])));
    }
    AirBasicBlock_append(entry, I0(Jump));
    AirBasicBlock_setSuccessor(entry, freq(loop, FrequencyClass_Normal));

    for (uint32_t i = 0; i < count; i++) {
        AirBasicBlock_append(loop, I(c, Add64, t(tmps[i]), t(acc)));
        AirBasicBlock_append(loop, I(c, Add64, imm((int64_t)(i + 1)), t(tmps[i])));
    }
    AirBasicBlock_append(loop, I(c, Sub64, imm(1), t(iter)));
    AirBasicBlock_append(loop, I(c, Branch64, AirArg_relCond(GreaterThan), t(iter), imm(0)));
    AirBasicBlock_setSuccessors(loop, freq(loop, FrequencyClass_Normal), freq(done, FrequencyClass_Normal));

    for (uint32_t i = 0; i < count; i++)
        AirBasicBlock_append(done, I(c, Add64, t(tmps[i]), t(acc)));
    AirBasicBlock_append(done, I(c, Move, t(acc), regArg(returnValueGPR)));
    AirBasicBlock_append(done, I(c, Ret64, regArg(returnValueGPR)));
}

static int64_t expectedPressure(const int64_t *vals, uint32_t count, int64_t iters)
{
    int64_t local[24], acc = 0;
    memcpy(local, vals, count * sizeof *local);
    for (int64_t k = 0; k < iters; k++) {
        for (uint32_t i = 0; i < count; i++) {
            acc += local[i];
            local[i] += (int64_t)(i + 1);
        }
    }
    for (uint32_t i = 0; i < count; i++)
        acc += local[i];
    return acc;
}

static void testHighPressureGP(void *a, void *b)
{
    int level = (int)(intptr_t)a;
    (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, level, 1);
    buildPressureCode(c, 22);
    CompiledAir compiled = compileAirWith(c, false);

    CHECK(!(c->frameSize % 16));
    int64_t vals[22];
    for (uint32_t i = 0; i < 22; i++)
        vals[i] = (int64_t)i * 13 - 50;
    int64_t got = call2(compiled.entry, (int64_t)(uintptr_t)vals, 5);
    CHECK(got == expectedPressure(vals, 22, 5));
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void testHighPressureFP(void *a, void *b)
{
    int level = (int)(intptr_t)a;
    (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, level, 1);
    AirBasicBlock *entry = AirCode_addBlock(c, 1.0);
    AirBasicBlock *loop = AirCode_addBlock(c, 10.0);
    AirBasicBlock *done = AirCode_addBlock(c, 1.0);
    AirTmp base = AirCode_newTmp(c, GP);
    AirTmp iter = AirCode_newTmp(c, GP);
    AirTmp sum = AirCode_newTmp(c, FP);
    AirTmp step = AirCode_newTmp(c, FP);

    AirBasicBlock_append(entry, I(c, Move, regArg(argumentGPR0), t(base)));
    AirBasicBlock_append(entry, I(c, Move, regArg(argumentGPR1), t(iter)));
    AirBasicBlock_append(entry, I(c, MoveDouble, addr(base, 0), t(sum)));
    AirBasicBlock_append(entry, I(c, MoveDouble, addr(base, 8), t(step)));

    enum { nFP = 20 };
    AirTmp f[nFP];
    for (uint32_t i = 0; i < nFP; i++) {
        f[i] = AirCode_newTmp(c, FP);
        AirBasicBlock_append(entry, I(c, MoveDouble, addr(base, (int32_t)((i + 2) * 8)), t(f[i])));
    }
    AirBasicBlock_append(entry, I0(Jump));
    AirBasicBlock_setSuccessor(entry, freq(loop, FrequencyClass_Normal));

    for (uint32_t i = 0; i < nFP; i++) {
        AirBasicBlock_append(loop, I(c, AddDouble, t(sum), t(f[i]), t(sum)));
        AirBasicBlock_append(loop, I(c, AddDouble, t(f[i]), t(step), t(f[i])));
    }
    AirBasicBlock_append(loop, I(c, Sub64, imm(1), t(iter)));
    AirBasicBlock_append(loop, I(c, Branch64, AirArg_relCond(GreaterThan), t(iter), imm(0)));
    AirBasicBlock_setSuccessors(loop, freq(loop, FrequencyClass_Normal), freq(done, FrequencyClass_Normal));

    AirBasicBlock_append(done, I(c, MoveDouble, t(sum), addr(base, 0)));
    AirBasicBlock_append(done, I0(RetVoid));

    CompiledAir compiled = compileAirWith(c, false);
    double vals[nFP + 2];
    vals[0] = 0.0;
    vals[1] = 0.25;
    for (uint32_t i = 0; i < nFP; i++)
        vals[i + 2] = (double)(i + 1) * 0.5;
    double expected = 0.0, local[nFP];
    memcpy(local, vals + 2, sizeof local);
    for (int k = 0; k < 4; k++) {
        for (uint32_t i = 0; i < nFP; i++) {
            expected += local[i];
            local[i] += 0.25;
        }
    }
    call2(compiled.entry, (int64_t)(uintptr_t)vals, 4);
    CHECK(vals[0] == expected);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void testGreedyValidateAndRandomize(void *a, void *b)
{
    (void)a, (void)b;
    lockWrite();
    bool prevValidate = Options.airValidateGreedRegAlloc;
    bool prevRandom = Options.airRandomizeRegs;
    bool prevSpillAll = Options.airGreedyRegAllocSpillsEverything;
    uint32_t prevSeed = Options.airRandomizeRegsSeed;

    Options.airValidateGreedRegAlloc = true;
    int64_t vals[22];
    for (uint32_t i = 0; i < 22; i++)
        vals[i] = (int64_t)(i * 7 - 19);
    int64_t want = expectedPressure(vals, 22, 3);

    Options.airRandomizeRegs = true;
    for (uint32_t seed = 1; seed <= 6; seed++) {
        Options.airRandomizeRegsSeed = seed;
        Arena arena;
        AirCode *c = newAir(&arena, 2, 1);
        buildPressureCode(c, 22);
        CompiledAir compiled = compileAirWith(c, false);
        CHECK(call2(compiled.entry, (int64_t)(uintptr_t)vals, 3) == want);
        releaseAir(&compiled);
        Arena_end(&arena);
    }

    Options.airRandomizeRegs = false;
    Options.airGreedyRegAllocSpillsEverything = true;
    {
        Arena arena;
        AirCode *c = newAir(&arena, 2, 1);
        buildPressureCode(c, 16);
        CompiledAir compiled = compileAirWith(c, false);
        CHECK(call2(compiled.entry, (int64_t)(uintptr_t)vals, 3) == expectedPressure(vals, 16, 3));
        releaseAir(&compiled);
        Arena_end(&arena);
    }

    Options.airValidateGreedRegAlloc = prevValidate;
    Options.airRandomizeRegs = prevRandom;
    Options.airGreedyRegAllocSpillsEverything = prevSpillAll;
    Options.airRandomizeRegsSeed = prevSeed;
    releaseGuard();
}

static void testStackSlotColoringAndLocked(void *a, void *b)
{
    (void)a, (void)b;
    lockWrite();
    bool prevCoalesce = Options.coalesceSpillSlots;

    for (int mode = 0; mode < 2; mode++) {
        Options.coalesceSpillSlots = mode == 0;
        Arena arena;
        AirCode *c = newAir(&arena, 2, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirStackSlot *spA = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
        AirStackSlot *spB = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
        AirStackSlot *spC = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
        AirStackSlot *spLive = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
        AirStackSlot *locked1 = AirCode_addStackSlot(c, 8, StackSlotKind_Locked);
        AirStackSlot *locked2 = AirCode_addStackSlot(c, 40, StackSlotKind_Locked);
        AirTmp t0 = AirCode_newTmp(c, GP), t1 = AirCode_newTmp(c, GP), tScratch = AirCode_newTmp(c, GP);
        AirTmp p1 = AirCode_newTmp(c, GP), p2 = AirCode_newTmp(c, GP);

        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), slotArg(spLive, 0)));
        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR1), slotArg(spA, 0)));
        AirBasicBlock_append(root, I(c, Move, slotArg(spA, 0), slotArg(spC, 0), t(tScratch)));
        AirBasicBlock_append(root, I(c, Move, slotArg(spC, 0), t(t0)));
        AirBasicBlock_append(root, I(c, Add64, imm(10), t(t0)));
        AirBasicBlock_append(root, I(c, Move, t(t0), slotArg(spB, 0)));
        AirBasicBlock_append(root, I(c, Lea64, slotArg(locked1, 0), t(p1)));
        AirBasicBlock_append(root, I(c, Lea64, slotArg(locked2, 0), t(p2)));
        AirBasicBlock_append(root, I(c, Move, imm(77), t(t0)));
        AirBasicBlock_append(root, I(c, Move, t(t0), addr(p1, 0)));
        AirBasicBlock_append(root, I(c, Move, imm(33), t(t0)));
        AirBasicBlock_append(root, I(c, Move, t(t0), addr(p2, 32)));
        AirBasicBlock_append(root, I(c, Move, slotArg(spB, 0), t(t1)));
        AirBasicBlock_append(root, I(c, Move, slotArg(spLive, 0), t(t0)));
        AirBasicBlock_append(root, I(c, Add64, t(t0), t(t1)));
        AirBasicBlock_append(root, I(c, Move, addr(p1, 0), t(t0)));
        AirBasicBlock_append(root, I(c, Add64, t(t0), t(t1)));
        AirBasicBlock_append(root, I(c, Move, addr(p2, 32), t(t0)));
        AirBasicBlock_append(root, I(c, Add64, t(t0), t(t1)));
        AirBasicBlock_append(root, I(c, Move, t(t1), regArg(returnValueGPR)));
        AirBasicBlock_append(root, I(c, Ret64, regArg(returnValueGPR)));

        AirCode_resetReachability(c);
        Air_allocateRegistersByGreedy(c);
        Air_allocateStackByGraphColoring(c);

        CHECK(spLive->offsetFromFP != spC->offsetFromFP);
        CHECK(spLive->offsetFromFP != spB->offsetFromFP);
        CHECK(spC->offsetFromFP != 0 && spC->offsetFromFP == spB->offsetFromFP);
        CHECK(locked1->offsetFromFP != locked2->offsetFromFP);
        CHECK((locked2->offsetFromFP & 15) == 0);
        CHECK(!(c->frameSize % 16));
        uint32_t stackToStackMoves = 0;
        Vector_for(&root->insts, i) {
            AirInst *inst = &root->insts.data[i];
            if (inst->opcode == Air_Move && inst->numArgs == 3 && inst->inlined[0].kind == AirArg_Stack && inst->inlined[1].kind == AirArg_Stack)
                stackToStackMoves++;
        }
        if (Options.coalesceSpillSlots) {
            CHECK(stackToStackMoves == 0);
            CHECK(spA->offsetFromFP == 0);
        } else {
            CHECK(spA->offsetFromFP != 0);
        }

        Air_lowerStackArgs(c);
        Air_lowerEntrySwitch(c);
        Air_optimizeBlockOrder(c);
        MacroAssembler *jit = MacroAssembler_new(c->arena);
        Air_generateCode(c, jit);
        LinkBuffer *link = LinkBuffer_new(jit, NULL, Profile_FTL, JITCompilationMustSucceed);
        ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, "stackColoring");
        CHECK(h);
        CHECK(call2(((AirEntry){ h->start, h }), 100, 200) == 100 + 200 + 10 + 77 + 33);
        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);
    }

    Options.coalesceSpillSlots = prevCoalesce;
    releaseGuard();
}

static void testFixObviousSpills(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *root = AirCode_addBlock(c, 1.0);
    AirStackSlot *slot = AirCode_addStackSlot(c, 8, StackSlotKind_Spill);
    Reg r0 = c->regsInPriorityOrder[GP].data[0];
    Reg r1 = c->regsInPriorityOrder[GP].data[1];
    Reg sum = c->regsInPriorityOrder[GP].data[2];
    AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), regArg(r0)));
    AirBasicBlock_append(root, I(c, Move, regArg(r0), regArg(sum)));
    AirBasicBlock_append(root, I(c, Move, regArg(r0), slotArg(slot, 0)));
    AirBasicBlock_append(root, I(c, Move, slotArg(slot, 0), regArg(r1)));
    AirBasicBlock_append(root, I(c, Add64, regArg(r1), regArg(sum)));
    AirBasicBlock_append(root, I(c, Move, slotArg(slot, 0), regArg(r1)));
    AirBasicBlock_append(root, I(c, Add64, regArg(r1), regArg(sum)));
    AirBasicBlock_append(root, I(c, Move, regArg(sum), regArg(returnValueGPR)));
    AirBasicBlock_append(root, I(c, Ret64, regArg(returnValueGPR)));

    AirCode_resetReachability(c);
    Air_fixObviousSpills(c);
    Vector_for(&root->insts, i) {
        AirInst *inst = &root->insts.data[i];
        if (inst->opcode == Air_Move)
            CHECK(AirInst_args(inst)[0].kind != AirArg_Stack);
    }
    CompiledAir compiled = compileAirWith(c, false);
    CHECK(call1(compiled.entry, 19) == 57);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void testEntrySwitchMultiEntry(void *a, void *b)
{
    int level = (int)(intptr_t)a;
    (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, level, 3);
    AirBasicBlock *shared = AirCode_addBlock(c, 1.0);
    AirBasicBlock *e0 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *e1 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *e2 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *join = AirCode_addBlock(c, 1.0);

    AirTmp x = AirCode_newTmp(c, GP);
    AirTmp y = AirCode_newTmp(c, GP);
    AirBasicBlock_append(shared, I(c, Move, regArg(argumentGPR0), t(x)));
    AirBasicBlock_append(shared, I(c, Add64, imm(10), t(x)));
    AirBasicBlock_append(shared, I0(EntrySwitch));
    Vector_append(shared->arena, &shared->successors, freq(e0, FrequencyClass_Normal));
    Vector_append(shared->arena, &shared->successors, freq(e1, FrequencyClass_Normal));
    Vector_append(shared->arena, &shared->successors, freq(e2, FrequencyClass_Rare));

    AirBasicBlock_append(e0, I(c, Move, t(x), t(y)));
    AirBasicBlock_append(e0, I(c, Add64, imm(1), t(y)));
    AirBasicBlock_append(e0, I0(Jump));
    AirBasicBlock_setSuccessor(e0, freq(join, FrequencyClass_Normal));

    AirBasicBlock_append(e1, I(c, Move, t(x), t(y)));
    AirBasicBlock_append(e1, I(c, Add64, t(x), t(y)));
    AirBasicBlock_append(e1, I0(Jump));
    AirBasicBlock_setSuccessor(e1, freq(join, FrequencyClass_Normal));

    AirBasicBlock_append(e2, I(c, Move, t(x), t(y)));
    AirBasicBlock_append(e2, I(c, Sub64, imm(5), t(y)));
    AirBasicBlock_append(e2, I0(Jump));
    AirBasicBlock_setSuccessor(e2, freq(join, FrequencyClass_Normal));

    AirBasicBlock_append(join, I(c, Move, t(y), regArg(returnValueGPR)));
    AirBasicBlock_append(join, I(c, Ret64, regArg(returnValueGPR)));

    CompiledAir compiled = compileAirWith(c, false);
    CHECK(compiled.numEntries == 3);
    CHECK(call1(compiled.entries[0], 7) == (7 + 10) + 1);
    CHECK(call1(compiled.entries[1], 7) == (7 + 10) * 2);
    CHECK(call1(compiled.entries[2], 7) == (7 + 10) - 5);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void testSimplifyCFGAndDCE(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *b0 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *b1 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *b2 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *dead = AirCode_addBlock(c, 0.1);
    AirTmp x = AirCode_newTmp(c, GP), unused = AirCode_newTmp(c, GP), ptr = AirCode_newTmp(c, GP);

    AirBasicBlock_append(b0, I(c, Move, regArg(argumentGPR0), t(x)));
    AirBasicBlock_append(b0, I(c, Move, regArg(argumentGPR1), t(ptr)));
    AirBasicBlock_append(b0, I(c, Add64, imm(999), t(x)));
    AirBasicBlock_append(b0, I(c, Move, imm(1234), t(unused)));
    AirBasicBlock_append(b0, I(c, Add64, imm(3210), t(unused)));
    AirTmp value = AirCode_newTmp(c, GP);
    AirBasicBlock_append(b0, I(c, Move, imm(777), t(value)));
    AirInst effectStore = I(c, Move, t(value), addr(ptr, 0));
    effectStore.effects = 1;
    AirBasicBlock_append(b0, effectStore);
    AirBasicBlock_append(b0, I(c, Branch64, AirArg_relCond(Equal), t(x), imm(0)));
    AirBasicBlock_setSuccessors(b0, freq(b1, FrequencyClass_Normal), freq(b1, FrequencyClass_Normal));

    AirBasicBlock_append(b1, I0(Jump));
    AirBasicBlock_setSuccessor(b1, freq(b2, FrequencyClass_Normal));

    AirBasicBlock_append(b2, I(c, Move, t(x), regArg(returnValueGPR)));
    AirBasicBlock_append(b2, I(c, Ret64, regArg(returnValueGPR)));

    AirBasicBlock_append(dead, I(c, Move, imm(-1), regArg(returnValueGPR)));
    AirBasicBlock_append(dead, I(c, Ret64, regArg(returnValueGPR)));

    AirCode_resetReachability(c);
    bool simplified = false;
    while (Air_simplifyCFG(c))
        simplified = true;
    CHECK(simplified);
    CHECK(Air_eliminateDeadCode(c));

    uint32_t liveBlocks = 0;
    AirCode_forEachBlock(c, blk) {
        liveBlocks++;
        Vector_for(&blk->insts, i) {
            AirInst *inst = &blk->insts.data[i];
            if (inst->opcode == Air_Move && inst->numArgs >= 2 && inst->inlined[0].kind == AirArg_Imm)
                CHECK(inst->inlined[0].value != 1234);
        }
    }
    CHECK(liveBlocks == 1);

    CompiledAir compiled = compileAirWith(c, false);
    int64_t sideEffect = 0;
    int64_t r = call2(compiled.entry, 1, (int64_t)(uintptr_t)&sideEffect);
    CHECK(r == 1000 && sideEffect == 777);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

typedef struct ClobberPatchSpecial {
    AirSpecial base;
    RegisterSet early, late;
    bool terminal;
} ClobberPatchSpecial;

static void clobberPatchForEachArg(AirSpecial *s, AirInst *i, AirArgCallback *f, void *data)
{
    ClobberPatchSpecial *p = (ClobberPatchSpecial *)s;
    AirArg *args = AirInst_args(i);
    if (p->terminal) {
        f(data, &args[1], AirArg_Use, GP, Width64);
        return;
    }
    f(data, &args[1], AirArg_Use, GP, Width64);
    f(data, &args[2], AirArg_Def, GP, Width64);
}
static bool clobberPatchIsValid(AirSpecial *s, AirInst *i)
{
    ClobberPatchSpecial *p = (ClobberPatchSpecial *)s;
    return p->terminal ? i->numArgs == 2 && AirArg_isGPTmp(&AirInst_args(i)[1])
                       : i->numArgs == 3 && AirArg_isGPTmp(&AirInst_args(i)[1]) && AirArg_isGPTmp(&AirInst_args(i)[2]);
}
static RegisterSet clobberPatchEarly(AirSpecial *s, AirInst *i) { (void)i; return ((ClobberPatchSpecial *)s)->early; }
static RegisterSet clobberPatchLate(AirSpecial *s, AirInst *i) { (void)i; return ((ClobberPatchSpecial *)s)->late; }
static bool clobberPatchIsTerminal(AirSpecial *s, AirInst *i) { (void)i; return ((ClobberPatchSpecial *)s)->terminal; }
static void clobberPatchDump(const AirSpecial *s, void (*print)(void *, const char *), void *data) { (void)s; print(data, "ClobberPatch"); }
static void clobberPatchReport(AirSpecial *s, AirInst *i, const RegisterSet *used) { (void)s, (void)i, (void)used; }

static Jump clobberPatchGenerate(AirSpecial *s, AirInst *i, MacroAssembler *jit, AirGenerationContext *context)
{
    ClobberPatchSpecial *p = (ClobberPatchSpecial *)s;
    AirArg *args = AirInst_args(i);
    Reg src = AirTmp_reg(args[1].base);
    if (p->terminal)
        return branch64_cri(jit, GreaterThan, src, TrustedImm(0));
    Reg dst = AirTmp_reg(args[2].base);
    for (uint64_t m = p->early.bits; m; m &= m - 1)
        move_ir(jit, TrustedImm(INT64_C(0xbad1bad1)), (Reg)__builtin_ctzll(m));
    move_rr(jit, src, dst);
    add64_ir(jit, TrustedImm(5), dst);
    for (uint64_t m = p->late.bits; m; m &= m - 1) {
        Reg r = (Reg)__builtin_ctzll(m);
        if (r != dst)
            move_ir(jit, TrustedImm(INT64_C(0xbad2bad2)), r);
    }
    (void)context;
    return (Jump){ 0 };
}

static bool clobberPatchFalseArg(AirSpecial *s, AirInst *i, uint32_t argIndex) { (void)s, (void)i, (void)argIndex; return false; }
static uint32_t clobberPatchNoAlias(AirSpecial *s, AirInst *i) { (void)s, (void)i; return UINT32_MAX; }
static bool clobberPatchFalse(AirSpecial *s, AirInst *i) { (void)s, (void)i; return false; }

static const AirSpecialType clobberPatchType = {
    .name = "ClobberPatch",
    .forEachArg = clobberPatchForEachArg,
    .isValid = clobberPatchIsValid,
    .admitsStack = clobberPatchFalseArg,
    .admitsExtendedOffsetAddr = clobberPatchFalseArg,
    .shouldTryAliasingDef = clobberPatchNoAlias,
    .reportUsedRegisters = clobberPatchReport,
    .generate = clobberPatchGenerate,
    .extraEarlyClobberedRegs = clobberPatchEarly,
    .extraClobberedRegs = clobberPatchLate,
    .isTerminal = clobberPatchIsTerminal,
    .hasNonArgEffects = clobberPatchIsTerminal,
    .hasNonArgNonControlEffects = clobberPatchFalse,
    .dump = clobberPatchDump,
    .deepDump = clobberPatchDump,
};

static void testPatchClobbersAndTerminal(void *a, void *b)
{
    int level = (int)(intptr_t)a;
    (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, level, 1);

    ClobberPatchSpecial *sp = Arena_allocate(&arena, sizeof *sp);
    sp->base.type = &clobberPatchType;
    sp->early = (RegisterSet){ RegisterSet_bit(c->regsInPriorityOrder[GP].data[0]) | RegisterSet_bit(c->regsInPriorityOrder[GP].data[1]), 0 };
    sp->late = (RegisterSet){ RegisterSet_bit(c->regsInPriorityOrder[GP].data[2]) | RegisterSet_bit(c->regsInPriorityOrder[GP].data[3]), 0 };
    AirArg patchArg = AirArg_special(AirCode_addSpecial(c, &sp->base));

    ClobberPatchSpecial *term = Arena_allocate(&arena, sizeof *term);
    term->base.type = &clobberPatchType;
    term->terminal = true;
    AirArg termArg = AirArg_special(AirCode_addSpecial(c, &term->base));

    AirBasicBlock *b0 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *pos = AirCode_addBlock(c, 1.0);
    AirBasicBlock *neg = AirCode_addBlock(c, 1.0);

    AirTmp v0 = AirCode_newTmp(c, GP), v1 = AirCode_newTmp(c, GP), v2 = AirCode_newTmp(c, GP), out = AirCode_newTmp(c, GP);
    AirBasicBlock_append(b0, I(c, Move, regArg(argumentGPR0), t(v0)));
    AirBasicBlock_append(b0, I(c, Move, regArg(argumentGPR1), t(v1)));
    AirBasicBlock_append(b0, I(c, Move, regArg(argumentGPR2), t(v2)));
    AirBasicBlock_append(b0, I(c, Patch, patchArg, t(v0), t(out)));
    AirBasicBlock_append(b0, I(c, Add64, t(v1), t(out)));
    AirBasicBlock_append(b0, I(c, Add64, t(v2), t(out)));
    AirBasicBlock_append(b0, I(c, Patch, termArg, t(v0)));
    AirBasicBlock_setSuccessors(b0, freq(pos, FrequencyClass_Normal), freq(neg, FrequencyClass_Normal));

    AirBasicBlock_append(pos, I(c, Add64, imm(1000), t(out)));
    AirBasicBlock_append(pos, I(c, Move, t(out), regArg(returnValueGPR)));
    AirBasicBlock_append(pos, I(c, Ret64, regArg(returnValueGPR)));

    AirBasicBlock_append(neg, I(c, Sub64, imm(1000), t(out)));
    AirBasicBlock_append(neg, I(c, Move, t(out), regArg(returnValueGPR)));
    AirBasicBlock_append(neg, I(c, Ret64, regArg(returnValueGPR)));

    CompiledAir compiled = compileAirWith(c, false);
    CHECK(call3(compiled.entry, 10, 20, 30) == 10 + 5 + 20 + 30 + 1000);
    CHECK(call3(compiled.entry, -10, 20, 30) == -10 + 5 + 20 + 30 - 1000);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static int64_t coldHelper(int64_t a, int64_t b, int64_t c, int64_t d, int64_t e, int64_t f, int64_t g, double x, double y)
{
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + (int64_t)(x * 10.0) + (int64_t)(y * 100.0);
}

static void testColdCCall(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    for (int lvl = 1; lvl <= 2; lvl++) {
        Arena arena;
        AirCode *c = newAir(&arena, lvl, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);

        B3CCallValue *callVal = Arena_allocate(&arena, sizeof *callVal);
        callVal->base.kind = B3Kind_make(B3_CCall);
        callVal->base.shape = B3VarArgs;
        callVal->base.type = B3_Int64;
        B3Type childTypes[10] = { B3_Int64, B3_Int64, B3_Int64, B3_Int64, B3_Int64, B3_Int64, B3_Int64, B3_Int64, B3_Double, B3_Double };
        for (int i = 0; i < 10; i++) {
            B3Value *ch = Arena_allocate(&arena, sizeof *ch);
            ch->type = childTypes[i];
            Vector_append(&arena, &callVal->base.list, ch);
        }

        AirTmp base = AirCode_newTmp(c, GP);
        AirTmp liveG0 = AirCode_newTmp(c, GP), liveG1 = AirCode_newTmp(c, GP), liveG2 = AirCode_newTmp(c, GP);
        AirTmp liveF0 = AirCode_newTmp(c, FP), liveF1 = AirCode_newTmp(c, FP);
        AirTmp callRes = AirCode_newTmp(c, GP);

        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(base)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 0), t(liveG0)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 8), t(liveG1)));
        AirBasicBlock_append(root, I(c, Move, addr(base, 16), t(liveG2)));
        AirBasicBlock_append(root, I(c, MoveDouble, addr(base, 24), t(liveF0)));
        AirBasicBlock_append(root, I(c, MoveDouble, addr(base, 32), t(liveF1)));

        AirArg callArgs[12] = {
            AirArg_special(AirCode_cCallSpecial(c)),
            bigImm((int64_t)(uintptr_t)&coldHelper),
            t(callRes),
            imm(1), imm(2), imm(3), imm(4), imm(5), imm(6), imm(7),
            t(liveF0), t(liveF1),
        };
        AirInst cold = AirInst_make(c, Air_ColdCCall, &callVal->base, 12, callArgs);
        AirBasicBlock_append(root, cold);

        AirBasicBlock_append(root, I(c, Add64, t(liveG0), t(callRes)));
        AirBasicBlock_append(root, I(c, Add64, t(liveG1), t(callRes)));
        AirBasicBlock_append(root, I(c, Add64, t(liveG2), t(callRes)));
        AirBasicBlock_append(root, I(c, AddDouble, t(liveF0), t(liveF1), t(liveF0)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(liveF0), addr(base, 40)));
        AirBasicBlock_append(root, I(c, Move, t(callRes), regArg(returnValueGPR)));
        AirBasicBlock_append(root, I(c, Ret64, regArg(returnValueGPR)));

        CompiledAir compiled = compileAirWith(c, false);
        struct { int64_t g0, g1, g2; double f0, f1, fOut; } data = { 1000, 2000, 3000, 1.5, 2.5, 0.0 };
        int64_t got = call1(compiled.entry, (int64_t)(uintptr_t)&data);
        int64_t expected = coldHelper(1, 2, 3, 4, 5, 6, 7, 1.5, 2.5) + 1000 + 2000 + 3000;
        CHECK(got == expected);
        CHECK(data.fOut == 4.0);
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    releaseGuard();
}

typedef struct DisassemblyCounts { size_t text, code; } DisassemblyCounts;

static void disasmCountBytes(void *data, const uint8_t *start, const uint8_t *end, const char *prefix)
{
    (void)prefix;
    CHECK(end >= start);
    ((DisassemblyCounts *)data)->code += (size_t)(end - start);
}

static void disasmSink(void *data, const char *text)
{
    ((DisassemblyCounts *)data)->text += strlen(text);
}

static void testDualCodegenParityAndDisassembler(void *a, void *b)
{
    (void)a, (void)b;
    lockWrite();
    bool prevTail = Options.useAirTailCallCodeGenerator;

    Arena a1, a2;
    AirCode *c1 = newAir(&a1, 2, 1);
    AirCode *c2 = newAir(&a2, 2, 1);
    buildPressureCode(c1, 14);
    buildPressureCode(c2, 14);

    Options.useAirTailCallCodeGenerator = true;
    CompiledAir tail = compileAirWith(c1, true);

    Options.useAirTailCallCodeGenerator = false;
    AirDisassembler *dis = AirDisassembler_new(c2);
    CompiledAir walk = compileAirWith(c2, true);

    CHECK(tail.byteSize > 0 && tail.byteSize == walk.byteSize);
    CHECK(!memcmp(tail.bytes, walk.bytes, tail.byteSize));

    DisassemblyCounts counts = { 0 };
    AirDisassembler_dump(dis, c2, walk.bytes, walk.byteSize, &(AirDisassemblerPrinter){
        .print = disasmSink, .disassemble = disasmCountBytes, .data = &counts, .airPrefix = "  ", .asmPrefix = "    ",
    });
    CHECK(counts.text > 0 && counts.code > 0);

    int64_t vals[14];
    for (uint32_t i = 0; i < 14; i++)
        vals[i] = (int64_t)(i + 3);
    CHECK(call2(tail.entry, (int64_t)(uintptr_t)vals, 4) == call2(walk.entry, (int64_t)(uintptr_t)vals, 4));

    releaseAir(&tail);
    releaseAir(&walk);
    Arena_end(&a1);
    Arena_end(&a2);
    Options.useAirTailCallCodeGenerator = prevTail;
    releaseGuard();
}

static void testAnalyses(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *b0 = AirCode_addBlock(c, 1.0);
    AirBasicBlock *b1 = AirCode_addBlock(c, 10.0);
    AirTmp x = AirCode_newTmp(c, GP), y = AirCode_newTmp(c, GP), z = AirCode_newTmp(c, GP);

    AirBasicBlock_append(b0, I(c, Move, imm(42), t(x)));
    AirBasicBlock_append(b0, I(c, Move, imm(99), t(y)));
    AirBasicBlock_append(b0, I0(Jump));
    AirBasicBlock_setSuccessor(b0, freq(b1, FrequencyClass_Normal));

    AirBasicBlock_append(b1, I(c, Move32, t(x), t(z)));
    AirBasicBlock_append(b1, I(c, Add32, imm(1), t(z)));
    AirBasicBlock_append(b1, I(c, Move, t(z), regArg(returnValueGPR)));
    AirBasicBlock_append(b1, I(c, Ret64, regArg(returnValueGPR)));
    AirCode_resetReachability(c);

    Liveness *live = AirLiveness_newForTmps(&arena, c, GP);
    LiveSet atB1Head = Liveness_liveAtHead(live, b1->index);
    CHECK(LiveSet_contains(&atB1Head, AirTmp_absoluteIndex(x)));
    CHECK(!LiveSet_contains(&atB1Head, AirTmp_absoluteIndex(y)));

    AirTmpWidth widths = { 0 };
    AirUseCounts counts = { 0 };
    Air_analyzeCode(&arena, c, &widths, &counts);
    CHECK(AirTmpWidth_defWidth(&widths, x) == Width8);
    CHECK(AirTmpWidth_useWidth(&widths, x) == Width32);
    CHECK(AirTmpWidth_width(&widths, x) == Width8);
    CHECK(BitVector_get(&counts.isConstDef[GP], AirTmp_absoluteIndex(x)));
    CHECK(counts.constants[GP][AirTmp_absoluteIndex(x)][0] == 42);
    CHECK(counts.warmUsesAndDefs[GP][AirTmp_absoluteIndex(z)] > counts.warmUsesAndDefs[GP][AirTmp_absoluteIndex(y)]);

    Arena_end(&arena);
    releaseGuard();
}

static void testPinnedRegister(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    Reg pinned = c->regsInPriorityOrder[GP].data[c->regsInPriorityOrder[GP].size - 1];
    AirCode_pinRegister(c, pinned);

    AirBasicBlock *root = AirCode_addBlock(c, 1.0);
    AirTmp acc = AirCode_newTmp(c, GP);
    AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(acc)));
    AirTmp tmps[16];
    for (int i = 0; i < 16; i++) {
        tmps[i] = AirCode_newTmp(c, GP);
        AirBasicBlock_append(root, I(c, Move, t(acc), t(tmps[i])));
        AirBasicBlock_append(root, I(c, Add64, imm(i + 1), t(tmps[i])));
    }
    for (int i = 0; i < 16; i++)
        AirBasicBlock_append(root, I(c, Add64, t(tmps[i]), t(acc)));
    AirBasicBlock_append(root, I(c, Move, t(acc), regArg(returnValueGPR)));
    AirBasicBlock_append(root, I(c, Ret64, regArg(returnValueGPR)));

    Air_prepareForGeneration(c);
    AirCode_forEachBlock(c, blk) {
        Vector_for(&blk->insts, i) {
            AirInst *inst = &blk->insts.data[i];
            AirArg *args = AirInst_args(inst);
            for (uint32_t k = 0; k < inst->numArgs; k++) {
                if (args[k].kind == AirArg_Tmp && AirTmp_isReg(args[k].base))
                    CHECK(AirTmp_reg(args[k].base) != pinned);
            }
        }
    }
    MacroAssembler *jit = MacroAssembler_new(c->arena);
    Air_generateCode(c, jit);
    LinkBuffer *link = LinkBuffer_new(jit, NULL, Profile_FTL, JITCompilationMustSucceed);
    ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, "pinned");
    CHECK(h);
    int64_t expected = 5;
    for (int i = 0; i < 16; i++)
        expected += 5 + i + 1;
    CHECK(call1(((AirEntry){ h->start, h }), 5) == expected);
    ExecutableMemoryHandle_deref(NULL, h);
    Arena_end(&arena);
    releaseGuard();
}

#if defined(__x86_64__) || defined(_M_X64)
static void testX64FixedRegisterOps(void *a, void *b)
{
    int level = (int)(intptr_t)a;
    (void)b;
    lockRead();
    {
        Arena arena;
        AirCode *c = newAir(&arena, level, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp val = AirCode_newTmp(c, GP), sh = AirCode_newTmp(c, GP), keep = AirCode_newTmp(c, GP);
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR0), t(val)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR1), t(sh)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR2), t(keep)));
        AirBasicBlock_append(root, I(c, Move32, t(sh), regArg(X86_ecx)));
        AirBasicBlock_append(root, I(c, Lshift32, regArg(X86_ecx), t(val)));
        AirBasicBlock_append(root, I(c, Add32, t(keep), t(val)));
        AirBasicBlock_append(root, I(c, Move32, t(val), regArg(returnValueGPR)));
        AirBasicBlock_append(root, I(c, Ret32, regArg(returnValueGPR)));

        CompiledAir compiled = compileAirWith(c, false);
        CHECK((int32_t)call3(compiled.entry, 7, 4, 100) == ((7 << 4) + 100));
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    {
        Arena arena;
        AirCode *c = newAir(&arena, level, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp dividend = AirCode_newTmp(c, GP), divisor = AirCode_newTmp(c, GP), extra = AirCode_newTmp(c, GP);
        AirTmp q = AirCode_newTmp(c, GP), r = AirCode_newTmp(c, GP);
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR0), t(dividend)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR1), t(divisor)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR2), t(extra)));
        AirBasicBlock_append(root, I(c, Move32, t(dividend), regArg(X86_eax)));
        AirBasicBlock_append(root, I(c, X86ConvertToDoubleWord32, regArg(X86_eax), regArg(X86_edx)));
        AirBasicBlock_append(root, I(c, X86Div32, regArg(X86_eax), regArg(X86_edx), t(divisor)));
        AirBasicBlock_append(root, I(c, Move32, regArg(X86_eax), t(q)));
        AirBasicBlock_append(root, I(c, Move32, regArg(X86_edx), t(r)));
        AirBasicBlock_append(root, I(c, Mul32, imm(1000), t(q), t(q)));
        AirBasicBlock_append(root, I(c, Add32, t(r), t(q)));
        AirBasicBlock_append(root, I(c, Add32, t(extra), t(q)));
        AirBasicBlock_append(root, I(c, Move32, t(q), regArg(returnValueGPR)));
        AirBasicBlock_append(root, I(c, Ret32, regArg(returnValueGPR)));

        CompiledAir compiled = compileAirWith(c, false);
        CHECK((int32_t)call3(compiled.entry, -107, 10, 5) == (-10 * 1000 + (-7) + 5));
        CHECK((int32_t)call3(compiled.entry, 123, 7, 1) == (17 * 1000 + 4 + 1));
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    {
        Arena arena;
        AirCode *c = newAir(&arena, level, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp ptr = AirCode_newTmp(c, GP), expected = AirCode_newTmp(c, GP), desired = AirCode_newTmp(c, GP), ok = AirCode_newTmp(c, GP);
        AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(ptr)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR1), t(expected)));
        AirBasicBlock_append(root, I(c, Move32, regArg(argumentGPR2), t(desired)));
        AirBasicBlock_append(root, I(c, Move32, t(expected), regArg(X86_eax)));
        AirBasicBlock_append(root, I(c, AtomicStrongCAS32, AirArg_statusCond(Success), regArg(X86_eax), t(desired), addr(ptr, 0), t(ok)));
        AirBasicBlock_append(root, I(c, Move32, t(ok), regArg(returnValueGPR)));
        AirBasicBlock_append(root, I(c, Ret32, regArg(returnValueGPR)));

        CompiledAir compiled = compileAirWith(c, false);
        int32_t cell = 42;
        CHECK((int32_t)call3(compiled.entry, (int64_t)(uintptr_t)&cell, 99, 77) == 0 && cell == 42);
        CHECK((int32_t)call3(compiled.entry, (int64_t)(uintptr_t)&cell, 42, 77) == 1 && cell == 77);
        releaseAir(&compiled);
        Arena_end(&arena);
    }
    releaseGuard();
}

static void testX64AVXAndDisassembly(void *a, void *b)
{
    (void)a, (void)b;
    for (int mode = 0; mode < 2; mode++) {
        lockWrite();
        if (mode == 0 && !(CPUFeatures_supported() & CPU_AVX)) {
            releaseGuard();
            continue;
        }
        CPUFeatures_mask = mode == 0 ? 0 : CPU_AVX;

        Arena arena;
        AirCode *c = newAir(&arena, 2, 1);
        AirBasicBlock *root = AirCode_addBlock(c, 1.0);
        AirTmp x = AirCode_newTmp(c, FP), y = AirCode_newTmp(c, FP), z = AirCode_newTmp(c, FP);
        AirBasicBlock_append(root, I(c, MoveDouble, regArg(firstFPRIndex + 0), t(x)));
        AirBasicBlock_append(root, I(c, MoveDouble, regArg(firstFPRIndex + 1), t(y)));
        AirBasicBlock_append(root, I(c, AddDouble, t(x), t(y), t(z)));
        AirBasicBlock_append(root, I(c, MoveDouble, t(z), regArg(returnValueFPR)));
        AirBasicBlock_append(root, I(c, RetDouble, regArg(returnValueFPR)));

        CompiledAir compiled = compileAirWith(c, true);
        CHECK(callDouble2(compiled.entry, 1.25, 2.5) == 3.75);
        uint8_t bytes[1024];
        CHECK(compiled.byteSize <= sizeof bytes);
        memcpy(bytes, compiled.bytes, compiled.byteSize);
        ExecutableMemoryHandle slice = { .start = bytes, .size = (uint32_t)compiled.byteSize };
        releaseAir(&compiled);
        Arena_end(&arena);
        releaseGuard();
        if (mode == 0) {
            CHECK(Test_usesInstruction(&slice, "vaddsd"));
            CHECK(!Test_usesInstruction(&slice, "addsd"));
        } else {
            CHECK(Test_usesInstruction(&slice, "addsd"));
            CHECK(!Test_usesInstruction(&slice, "vaddsd"));
        }
    }
}

static void testX64Load8ZeroExtension(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *root = AirCode_addBlock(c, 1.0);
    AirTmp ptr = AirCode_newTmp(c, GP), v = AirCode_newTmp(c, GP);
    AirBasicBlock_append(root, I(c, Move, regArg(argumentGPR0), t(ptr)));
    AirBasicBlock_append(root, I(c, Move, bigImm(INT64_C(0x1122334455667788)), t(v)));
    AirBasicBlock_append(root, I(c, Load8, addr(ptr, 0), t(v)));
    AirBasicBlock_append(root, I(c, Add32, imm(1), t(v)));
    AirBasicBlock_append(root, I(c, Move32, t(v), regArg(returnValueGPR)));
    AirBasicBlock_append(root, I(c, Ret32, regArg(returnValueGPR)));

    CompiledAir compiled = compileAirWith(c, false);
    uint8_t byte = 0xab;
    CHECK((uint32_t)call1(compiled.entry, (int64_t)(uintptr_t)&byte) == 0xac);
    releaseAir(&compiled);
    Arena_end(&arena);
    releaseGuard();
}

static void testX64PartialRegisterStalls(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    AirCode *c = newAir(&arena, 2, 1);
    AirBasicBlock *root = AirCode_addBlock(c, 1.0);
    AirArg dest = regArg(returnValueFPR);
    AirBasicBlock_append(root, I(c, MoveDouble, regArg(firstFPRIndex + 1), dest));
    AirBasicBlock_append(root, I(c, ConvertInt32ToDouble, regArg(argumentGPR0), dest));
    AirBasicBlock_append(root, I(c, RetDouble, dest));
    AirCode_resetReachability(c);
    Air_fixPartialRegisterStalls(c);
    CHECK(root->insts.size == 4);
    AirInst *clear = &root->insts.data[1];
    CHECK(clear->opcode == Air_MoveDouble && clear->numArgs == 2);
    AirArg *args = AirInst_args(clear);
    CHECK(args[0].kind == AirArg_FPImm64 && !args[0].value);
    CHECK(args[1].kind == AirArg_Tmp && args[1].base == dest.base);
    CHECK(root->insts.data[2].opcode == Air_ConvertInt32ToDouble);
    Arena_end(&arena);
    releaseGuard();
}
#endif

static void addAll(void)
{
    Test_add("shuffle/gp64-perms", testShufflePermutations, (void *)(intptr_t)GP, (void *)(intptr_t)Width64);
    Test_add("shuffle/gp32-perms", testShufflePermutations, (void *)(intptr_t)GP, (void *)(intptr_t)Width32);
    Test_add("shuffle/fp64-perms", testShufflePermutations, (void *)(intptr_t)FP, (void *)(intptr_t)Width64);
    Test_add("shuffle/fp32-perms", testShufflePermutations, (void *)(intptr_t)FP, (void *)(intptr_t)Width32);
    Test_add("shuffle/memory-and-mixed", testShuffleMemoryAndMixed, NULL, NULL);
    Test_add("shuffle/reg-and-mem-both-banks", testShuffleMixedRegAndMem, NULL, NULL);
    Test_add("shuffle/zero-scratch-gp", testShuffleZeroScratchPressure, (void *)(intptr_t)GP, NULL);
    Test_add("shuffle/zero-scratch-fp", testShuffleZeroScratchPressure, (void *)(intptr_t)FP, NULL);
    Test_add("shuffle/direct-stack-scratches-gp", testDirectEmitShuffleStackScratches, (void *)(intptr_t)GP, NULL);
    Test_add("shuffle/direct-stack-scratches-fp", testDirectEmitShuffleStackScratches, (void *)(intptr_t)FP, NULL);

    Test_add("regalloc/pressure-gp-O0", testHighPressureGP, (void *)(intptr_t)0, NULL);
    Test_add("regalloc/pressure-gp-O1", testHighPressureGP, (void *)(intptr_t)1, NULL);
    Test_add("regalloc/pressure-gp-O2", testHighPressureGP, (void *)(intptr_t)2, NULL);
    Test_add("regalloc/pressure-fp-O0", testHighPressureFP, (void *)(intptr_t)0, NULL);
    Test_add("regalloc/pressure-fp-O1", testHighPressureFP, (void *)(intptr_t)1, NULL);
    Test_add("regalloc/pressure-fp-O2", testHighPressureFP, (void *)(intptr_t)2, NULL);
    Test_add("regalloc/greedy-validate-and-randomize", testGreedyValidateAndRandomize, NULL, NULL);
    Test_add("regalloc/pinned-register", testPinnedRegister, NULL, NULL);

    Test_add("stack/coloring-and-locked", testStackSlotColoringAndLocked, NULL, NULL);
    Test_add("stack/fix-obvious-spills", testFixObviousSpills, NULL, NULL);

    Test_add("cfg/entry-switch-O0", testEntrySwitchMultiEntry, (void *)(intptr_t)0, NULL);
    Test_add("cfg/entry-switch-O1", testEntrySwitchMultiEntry, (void *)(intptr_t)1, NULL);
    Test_add("cfg/entry-switch-O2", testEntrySwitchMultiEntry, (void *)(intptr_t)2, NULL);
    Test_add("cfg/simplify-and-dce", testSimplifyCFGAndDCE, NULL, NULL);

    Test_add("patch/clobbers-and-terminal-O0", testPatchClobbersAndTerminal, (void *)(intptr_t)0, NULL);
    Test_add("patch/clobbers-and-terminal-O1", testPatchClobbersAndTerminal, (void *)(intptr_t)1, NULL);
    Test_add("patch/clobbers-and-terminal-O2", testPatchClobbersAndTerminal, (void *)(intptr_t)2, NULL);
    Test_add("ccall/cold-ccall", testColdCCall, NULL, NULL);

    Test_add("codegen/dual-path-parity-and-disasm", testDualCodegenParityAndDisassembler, NULL, NULL);
    Test_add("analysis/liveness-width-usecounts", testAnalyses, NULL, NULL);

#if defined(__x86_64__) || defined(_M_X64)
    Test_add("x64/fixed-reg-ops-O0", testX64FixedRegisterOps, (void *)(intptr_t)0, NULL);
    Test_add("x64/fixed-reg-ops-O1", testX64FixedRegisterOps, (void *)(intptr_t)1, NULL);
    Test_add("x64/fixed-reg-ops-O2", testX64FixedRegisterOps, (void *)(intptr_t)2, NULL);
    Test_add("x64/avx-and-disassembly", testX64AVXAndDisassembly, NULL, NULL);
    Test_add("x64/load8-zero-extension", testX64Load8ZeroExtension, NULL, NULL);
    Test_add("x64/partial-register-stalls", testX64PartialRegisterStalls, NULL, NULL);
#endif
}

int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
