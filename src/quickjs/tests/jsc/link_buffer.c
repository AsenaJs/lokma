#undef NDEBUG
#include <assert.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ExecutableAllocator.h"
#include "LinkBuffer.h"
#include "operations.h"
#if !defined(__x86_64__) && !defined(_M_X64)
#include "ARM64Assembler.h"
#endif

struct JSRuntime {
    VMExecutableMemory executableMemory;
};

VMExecutableMemory *VM_executableMemory(VM *vm) { return &vm->executableMemory; }

_Noreturn void Shell_standInDied(int operation)
{
    fprintf(stderr, "unexpected stand-in call %d\n", operation);
    abort();
}

_Noreturn void Shell_refuse(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
    abort();
}

bool Shell_runsBesideOthers(void) { return false; }

static int64_t operationCalls = 0;

JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operationThrowIteratorResultIsNotObject(JSGlobalObject *ctx)
{
    operationCalls++;
    return (ExceptionOperationVoidResult){ (JSCell *)((uintptr_t)ctx + 0x100u) };
}

static int64_t nonOperationHelper(int64_t x) { return x + 1; }

static void emitPrologueForCall(MacroAssembler *jit)
{
#if defined(__x86_64__) || defined(_M_X64)
    push_r(jit, callFrameRegister);
#else
    ARM64Assembler_loadStorePair(jit, Pair_64, false, PreIndex, callFrameRegister, linkRegister, ARM64_sp, -16);
#endif
}

static void emitEpilogueForCall(MacroAssembler *jit)
{
#if defined(__x86_64__) || defined(_M_X64)
    pop_r(jit, callFrameRegister);
#else
    ARM64Assembler_loadStorePair(jit, Pair_64, true, PostIndex, callFrameRegister, linkRegister, ARM64_sp, 16);
#endif
}

static void verifyWXMappingOnLinux(const void *addr, bool usingTwoAddresses)
{
#if defined(__linux__)
    FILE *maps = fopen("/proc/self/maps", "r");
    assert(maps != NULL);
    uintptr_t target = (uintptr_t)addr;
    bool matched = false;
    char line[512];
    while (fgets(line, sizeof line, maps)) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = { 0 };
        if (sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) == 3) {
            if (target >= (uintptr_t)lo && target < (uintptr_t)hi) {
                if (usingTwoAddresses)
                    assert(perms[0] == 'r' && perms[1] == '-' && perms[2] == 'x' && perms[3] == 's');
                else
                    assert(perms[0] == 'r' && perms[3] == 'p' && !(perms[1] == 'w' && perms[2] == 'x'));
                matched = true;
                break;
            }
        }
    }
    fclose(maps);
    assert(matched);
#else
    (void)addr;
    (void)usingTwoAddresses;
#endif
}

typedef int64_t (*Fn1)(int64_t);
typedef uint64_t (*Fn0)(void);
typedef uintptr_t (*FnPtr)(void *);

__attribute__((no_sanitize("function"))) static int64_t callJit1(void *entry, int64_t arg)
{
    return ((Fn1)(uintptr_t)entry)(arg);
}

__attribute__((no_sanitize("function"))) static uint64_t callJit0(void *entry)
{
    return ((Fn0)(uintptr_t)entry)();
}

__attribute__((no_sanitize("function"))) static uintptr_t callJitPtr(void *entry, void *arg)
{
    return ((FnPtr)(uintptr_t)entry)(arg);
}

static void testOperationTargets(void)
{
    assert(JITOperation_find(NULL) == NULL);
    assert(JITOperation_find((const void *)(uintptr_t)&nonOperationHelper) == NULL);
    for (int i = 0; i < numberOfJITOperations; i++) {
        assert(jitOperations[i].name != NULL && jitOperations[i].name[0] != '\0');
        assert(jitOperations[i].address != NULL);
        const JITOperationInfo *found = JITOperation_find(jitOperations[i].address);
        assert(found == &jitOperations[i]);
    }
    const JITOperationInfo *info = JITOperation_find((const void *)(uintptr_t)&operationThrowIteratorResultIsNotObject);
    assert(info == &jitOperations[operationIDThrowIteratorResultIsNotObject]);
    assert(strcmp(info->name, "ThrowIteratorResultIsNotObject") == 0);
    assert(info->declaredThrowing == 1);
    assert(info->resultKind == ResultIsVOID);
    assert(info->argumentCount == 1);
}

static void testAllocatorAndTeardown(VM *vm1, bool usingTwoAddresses)
{
    assert(ExecutableAllocator_isValid(vm1));
    void *poolStart = startOfFixedExecutableMemoryPool();
    void *poolEnd = endOfFixedExecutableMemoryPool();
    assert(poolStart != NULL && poolEnd != NULL && (uintptr_t)poolStart < (uintptr_t)poolEnd);
    verifyWXMappingOnLinux(poolStart, usingTwoAddresses);

    ExecutableMemoryHandle *h1 = ExecutableAllocator_allocate(vm1, 32, JITCompilationCanFail);
    assert(h1 != NULL && isJITPC(h1->start) && h1->size == 32 && h1->refCount == 1);
    size_t afterH1 = ExecutableAllocator_bytesTaken();
    assert(afterH1 >= 65536);

    ExecutableMemoryHandle *h2 = ExecutableAllocator_allocate(vm1, 96, JITCompilationCanFail);
    assert(h2 != NULL && h2->start != h1->start && h2->size == 96);
    ExecutableMemoryHandle_shrink(vm1, h2, 32);
    assert(h2->size == 32);
    ExecutableMemoryHandle_shrink(vm1, h2, SIZE_MAX);
    assert(h2->size == 32);

    h1->refCount++;
    ExecutableMemoryHandle_deref(vm1, h1);
    assert(h1->refCount == 1);
    ExecutableMemoryHandle_deref(vm1, h1);
    ExecutableMemoryHandle_deref(vm1, h2);

    ExecutableMemoryHandle *big = ExecutableAllocator_allocate(vm1, 128u << 10, JITCompilationCanFail);
    assert(big != NULL && big->size == (128u << 10));
    assert(ExecutableAllocator_bytesTaken() >= afterH1 + (128u << 10));
    ExecutableMemoryHandle_deref(vm1, big);
    assert(ExecutableAllocator_bytesTaken() == afterH1);

    VMExecutableMemory_setLimit(&vm1->executableMemory, 128);
    ExecutableMemoryHandle *lim1 = ExecutableAllocator_allocate(vm1, 64, JITCompilationCanFail);
    assert(lim1 != NULL);
    assert(ExecutableAllocator_allocate(vm1, 96, JITCompilationCanFail) == NULL);
    assert(!ExecutableAllocator_underMemoryPressure(vm1));
    assert(ExecutableAllocator_memoryPressureMultiplier(vm1, 0) > 1.0);
    ExecutableMemoryHandle *lim2 = ExecutableAllocator_allocate(vm1, 32, JITCompilationCanFail);
    assert(lim2 != NULL);
    assert(ExecutableAllocator_underMemoryPressure(vm1));
    ExecutableMemoryHandle *must = ExecutableAllocator_allocate(vm1, 96, JITCompilationMustSucceed);
    assert(must != NULL);
    ExecutableMemoryHandle_deref(vm1, lim1);
    ExecutableMemoryHandle_deref(vm1, lim2);
    ExecutableMemoryHandle_deref(vm1, must);

    VMExecutableMemory_setLimit(&vm1->executableMemory, 0);
    assert(!ExecutableAllocator_isValid(vm1));
    assert(ExecutableAllocator_allocate(vm1, 32, JITCompilationCanFail) == NULL);
    VMExecutableMemory_setLimit(&vm1->executableMemory, SIZE_MAX);
    assert(ExecutableAllocator_isValid(vm1));

    VM vm2;
    VMExecutableMemory_initialize(&vm2.executableMemory);
    size_t beforeVm2 = ExecutableAllocator_bytesTaken();
    ExecutableMemoryHandle *v2a = ExecutableAllocator_allocate(&vm2, 64, JITCompilationCanFail);
    ExecutableMemoryHandle *v2b = ExecutableAllocator_allocate(&vm2, 128u << 10, JITCompilationCanFail);
    assert(v2a != NULL && v2b != NULL);
    assert(ExecutableAllocator_bytesTaken() >= beforeVm2 + (192u << 10));
    ExecutableMemoryHandle_deref(&vm2, v2a);
    ExecutableMemoryHandle_deref(&vm2, v2b);
    assert(ExecutableAllocator_bytesTaken() == beforeVm2 + 65536);
    VMExecutableMemory_destroy(&vm2.executableMemory);
    assert(ExecutableAllocator_bytesTaken() == beforeVm2);

    VM vm3;
    VMExecutableMemory_initialize(&vm3.executableMemory);
    ExecutableMemoryHandle *liveOnTeardown = ExecutableAllocator_allocate(&vm3, 96u << 10, JITCompilationCanFail);
    assert(liveOnTeardown != NULL);
    assert(ExecutableAllocator_bytesTaken() >= beforeVm2 + (128u << 10));
    VMExecutableMemory_destroy(&vm3.executableMemory);
    assert(ExecutableAllocator_bytesTaken() == beforeVm2);
    free(liveOnTeardown);
}

static void testLinkBufferSuite(VM *vm)
{
    LinkBuffer_clearProfileStatistics();
    for (int p = 0; p < numberOfProfiles; p++) {
        const char *name = LinkBuffer_profileName((LinkBufferProfile)p);
        assert(name != NULL && name[0] != '\0');
        LinkBufferProfileStatistics stats = LinkBuffer_profileStatistics((LinkBufferProfile)p);
        assert(stats.size == 0 && stats.count == 0);
    }
    assert(strcmp(LinkBuffer_profileName(Profile_Baseline), "Baseline") == 0);

    Arena arena;
    Arena_begin(&arena);

    MacroAssembler *emptyJit = MacroAssembler_new(&arena);
    LinkBuffer *emptyLink = LinkBuffer_new(emptyJit, vm, Profile_Uncategorized, JITCompilationCanFail);
    assert(emptyLink != NULL && LinkBuffer_size(emptyLink) == 0);
    ExecutableMemoryHandle *emptyHandle = LinkBuffer_finalizeCode(emptyLink, "empty");
    assert(emptyHandle != NULL);
    ExecutableMemoryHandle_deref(vm, emptyHandle);

    MacroAssembler *discardJit = MacroAssembler_new(&arena);
    move32_ir(discardJit, TrustedImm(1), returnValueGPR);
    ret(discardJit);
    LinkBuffer *discardLink = LinkBuffer_new(discardJit, vm, Profile_DFG, JITCompilationCanFail);
    assert(discardLink != NULL);
    LinkBuffer_destroy(discardLink);
    assert(LinkBuffer_profileStatistics(Profile_DFG).count == 0);

    MacroAssembler *addJit = MacroAssembler_new(&arena);
    move_rr(addJit, argumentGPR0, returnValueGPR);
    add64_ir(addJit, TrustedImm(42), returnValueGPR);
    ret(addJit);
    LinkBuffer *addLink = LinkBuffer_new(addJit, vm, Profile_Baseline, JITCompilationCanFail);
    assert(addLink != NULL && LinkBuffer_size(addLink) >= 4);
    ExecutableMemoryHandle *addHandle = LinkBuffer_finalizeCode(addLink, "add42");
    assert(addHandle != NULL);
    LinkBuffer_destroy(addLink);
    void *addEntry = LinkBuffer_entrypoint(addLink);
    assert(callJit1(addEntry, 100) == 142 && callJit1(addEntry, -42) == 0);
    LinkBufferProfileStatistics baselineStats = LinkBuffer_profileStatistics(Profile_Baseline);
    assert(baselineStats.count == 1 && baselineStats.size == LinkBuffer_size(addLink));

    MacroAssembler *tooBig = MacroAssembler_new(&arena);
    emitNops(tooBig, (uint32_t)LinkBuffer_size(addLink) + 64);
    assert(LinkBuffer_newRewriting(tooBig, addEntry, LinkBuffer_size(addLink), Profile_Baseline) == NULL);

    MacroAssembler *rewriteJit = MacroAssembler_new(&arena);
    move_rr(rewriteJit, argumentGPR0, returnValueGPR);
    add64_ir(rewriteJit, TrustedImm(100), returnValueGPR);
    ret(rewriteJit);
    LinkBuffer *rewriteLink = LinkBuffer_newRewriting(rewriteJit, addEntry, LinkBuffer_size(addLink), Profile_Baseline);
    assert(rewriteLink != NULL);
    assert(LinkBuffer_finalizeCode(rewriteLink, "add100") == NULL);
    assert(callJit1(addEntry, 100) == 200 && callJit1(addEntry, -50) == 50);

    MacroAssembler *jumpJit = MacroAssembler_new(&arena);
    Jump isZero = branch64_cri(jumpJit, Equal, argumentGPR0, TrustedImm(0));
    JumpList negList = { 0 };
    JumpList_append(jumpJit, &negList, branch64_cri(jumpJit, LessThan, argumentGPR0, TrustedImm(0)));
    Jump isLarge = branchTestBit64_cri(jumpJit, NonZero, argumentGPR0, TrustedImm(8));

    GPRReg counter = regT2;
    move_rr(jumpJit, argumentGPR0, counter);
    move_ir(jumpJit, TrustedImm(0), returnValueGPR);
    Label loopTop = MacroAssembler_label(jumpJit);
    add64_rr(jumpJit, counter, returnValueGPR);
    sub64_ir(jumpJit, TrustedImm(1), counter);
    Jump loopBack = branch64_cri(jumpJit, GreaterThan, counter, TrustedImm(0));
    Jump_linkTo(jumpJit, loopBack, loopTop);
    ret(jumpJit);

    Jump_link(jumpJit, isZero);
    move_ir(jumpJit, TrustedImm(10), returnValueGPR);
    ret(jumpJit);

    JumpList_link(jumpJit, &negList);
    move_ir(jumpJit, TrustedImm(-1), returnValueGPR);
    ret(jumpJit);

    emitNops(jumpJit, 40960);

    Jump_link(jumpJit, isLarge);
    move_ir(jumpJit, TrustedImm(999), returnValueGPR);
    ret(jumpJit);

    LinkBuffer *jumpLink = LinkBuffer_new(jumpJit, vm, Profile_DFG, JITCompilationCanFail);
    assert(jumpLink != NULL);
    ExecutableMemoryHandle *jumpHandle = LinkBuffer_finalizeCode(jumpLink, "classify");
    assert(jumpHandle != NULL);
    void *classifyEntry = LinkBuffer_entrypoint(jumpLink);
    assert(callJit1(classifyEntry, 0) == 10);
    assert(callJit1(classifyEntry, -7) == -1);
    assert(callJit1(classifyEntry, 256) == 999);
    assert(callJit1(classifyEntry, 10) == 55);
#if !defined(__x86_64__) && !defined(_M_X64)
    LinkStatistics stats = LinkBuffer_linkStatistics();
    assert(stats.initialSize > stats.finalSize && stats.shortJumps > 0 && stats.jumps > stats.shortJumps);
#endif

    MacroAssembler *dblJit = MacroAssembler_new(&arena);
    move_rr(dblJit, argumentGPR0, returnValueGPR);
    add64_rr(dblJit, returnValueGPR, returnValueGPR);
    ret(dblJit);
    LinkBuffer *dblLink = LinkBuffer_new(dblJit, vm, Profile_Thunk, JITCompilationCanFail);
    assert(dblLink != NULL);
    ExecutableMemoryHandle *dblHandle = LinkBuffer_finalizeCode(dblLink, "doubleIt");
    assert(dblHandle != NULL);
    void *dblEntry = LinkBuffer_entrypoint(dblLink);

    MacroAssembler *tripleJit = MacroAssembler_new(&arena);
    GPRReg tripleSaved = regT2;
    move_rr(tripleJit, argumentGPR0, tripleSaved);
    move_rr(tripleJit, tripleSaved, returnValueGPR);
    add64_rr(tripleJit, tripleSaved, returnValueGPR);
    add64_rr(tripleJit, tripleSaved, returnValueGPR);
    ret(tripleJit);
    LinkBuffer *tripleLink = LinkBuffer_new(tripleJit, vm, Profile_Thunk, JITCompilationCanFail);
    assert(tripleLink != NULL);
    ExecutableMemoryHandle *tripleHandle = LinkBuffer_finalizeCode(tripleLink, "tripleIt");
    assert(tripleHandle != NULL);
    void *tripleEntry = LinkBuffer_entrypoint(tripleLink);

    MacroAssembler *callerJit = MacroAssembler_new(&arena);
    emitPrologueForCall(callerJit);
    Call nearCallSite = MacroAssembler_nearCall(callerJit);
    add64_ir(callerJit, TrustedImm(7), returnValueGPR);
    emitEpilogueForCall(callerJit);
    ret(callerJit);
    LinkBuffer *callerLink = LinkBuffer_new(callerJit, vm, Profile_Baseline, JITCompilationCanFail);
    assert(callerLink != NULL);
    LinkBuffer_link(callerLink, nearCallSite, dblEntry);
    ExecutableMemoryHandle *callerHandle = LinkBuffer_finalizeCode(callerLink, "caller");
    assert(callerHandle != NULL);
    assert(callJit1(LinkBuffer_entrypoint(callerLink), 20) == 47);

    MacroAssembler *patchCallJit = MacroAssembler_new(&arena);
    emitPrologueForCall(patchCallJit);
    Call patchCallSite = MacroAssembler_threadSafePatchableNearCall(patchCallJit);
    emitEpilogueForCall(patchCallJit);
    ret(patchCallJit);
    LinkBuffer *patchCallLink = LinkBuffer_new(patchCallJit, vm, Profile_InlineCache, JITCompilationCanFail);
    assert(patchCallLink != NULL);
    LinkBuffer_link(patchCallLink, patchCallSite, dblEntry);
    void *patchCallLoc = LinkBuffer_locationOf(patchCallLink, patchCallSite);
    ExecutableMemoryHandle *patchCallHandle = LinkBuffer_finalizeCode(patchCallLink, "patchCall");
    assert(patchCallHandle != NULL);
    void *patchCallEntry = LinkBuffer_entrypoint(patchCallLink);
    assert(callJit1(patchCallEntry, 15) == 30);
    MacroAssembler_repatchNearCall(patchCallLoc, tripleEntry);
    assert(callJit1(patchCallEntry, 15) == 45);

    MacroAssembler *tailJit = MacroAssembler_new(&arena);
    Call tailSite = MacroAssembler_nearTailCall(tailJit);
    LinkBuffer *tailLink = LinkBuffer_new(tailJit, vm, Profile_Thunk, JITCompilationCanFail);
    assert(tailLink != NULL);
    LinkBuffer_link(tailLink, tailSite, dblEntry);
    ExecutableMemoryHandle *tailHandle = LinkBuffer_finalizeCode(tailLink, "tail");
    assert(tailHandle != NULL);
    assert(callJit1(LinkBuffer_entrypoint(tailLink), 21) == 42);

    MacroAssembler *thunkJit = MacroAssembler_new(&arena);
    Jump toDouble = branch64_cri(thunkJit, GreaterThan, argumentGPR0, TrustedImm(0));
    JumpList negOrZero = { 0 };
    JumpList_append(thunkJit, &negOrZero, branch64_cri(thunkJit, Equal, argumentGPR0, TrustedImm(0)));
    JumpList_append(thunkJit, &negOrZero, MacroAssembler_jump(thunkJit));
    Jump_linkThunk(thunkJit, toDouble, dblEntry);
    JumpList_linkThunk(thunkJit, &negOrZero, tripleEntry);
    LinkBuffer *thunkLink = LinkBuffer_new(thunkJit, vm, Profile_Thunk, JITCompilationCanFail);
    assert(thunkLink != NULL);
    ExecutableMemoryHandle *thunkHandle = LinkBuffer_finalizeCode(thunkLink, "thunkJumps");
    assert(thunkHandle != NULL);
    void *thunkEntry = LinkBuffer_entrypoint(thunkLink);
    assert(callJit1(thunkEntry, 11) == 22 && callJit1(thunkEntry, 0) == 0 && callJit1(thunkEntry, -4) == -12);

    MacroAssembler *extJumpJit = MacroAssembler_new(&arena);
    Jump extDirect = branch64_cri(extJumpJit, Equal, argumentGPR0, TrustedImm(5));
    JumpList extList = { 0 };
    JumpList_append(extJumpJit, &extList, MacroAssembler_jump(extJumpJit));
    LinkBuffer *extJumpLink = LinkBuffer_new(extJumpJit, vm, Profile_JumpIsland, JITCompilationCanFail);
    assert(extJumpLink != NULL);
    LinkBuffer_linkJump(extJumpLink, extDirect, dblEntry);
    LinkBuffer_linkJumpList(extJumpLink, &extList, tripleEntry);
    ExecutableMemoryHandle *extJumpHandle = LinkBuffer_finalizeCode(extJumpLink, "extJump");
    assert(extJumpHandle != NULL);
    void *extJumpEntry = LinkBuffer_entrypoint(extJumpLink);
    assert(callJit1(extJumpEntry, 5) == 10 && callJit1(extJumpEntry, 6) == 18);

    MacroAssembler *ptrAndOrderJit = MacroAssembler_new(&arena);
    DataLabelPtr pLabel = MacroAssembler_moveWithPatch(ptrAndOrderJit, 0x2222u, returnValueGPR);
    ret(ptrAndOrderJit);
    LinkBuffer *ptrLink = LinkBuffer_new(ptrAndOrderJit, vm, Profile_FTL, JITCompilationCanFail);
    assert(ptrLink != NULL);
    LinkBuffer_patch(ptrLink, pLabel, UINT64_C(0x123456789abc));
    void *pLoc = LinkBuffer_locationOf(ptrLink, pLabel);
    assert((uint8_t *)pLoc == (uint8_t *)LinkBuffer_entrypoint(ptrLink) + LinkBuffer_offsetOf(ptrLink, pLabel));
    ExecutableMemoryHandle *ptrHandle = LinkBuffer_finalizeCode(ptrLink, "patchPtr");
    assert(ptrHandle != NULL);
    void *ptrEntry = LinkBuffer_entrypoint(ptrLink);
    assert(callJit0(ptrEntry) == UINT64_C(0x123456789abc));
    MacroAssembler_repatchPointer(pLoc, UINT64_C(0x42424242));
    assert(callJit0(ptrEntry) == UINT64_C(0x42424242));

    MacroAssembler *opJit = MacroAssembler_new(&arena);
    const void *opTarget = (const void *)(uintptr_t)&operationThrowIteratorResultIsNotObject;
    assert(JITOperation_find(opTarget) == &jitOperations[operationIDThrowIteratorResultIsNotObject]);
    emitPrologueForCall(opJit);
    MacroAssembler_callOperation(opJit, opTarget);
    emitEpilogueForCall(opJit);
    ret(opJit);
    LinkBuffer *opLink = LinkBuffer_new(opJit, vm, Profile_Baseline, JITCompilationCanFail);
    assert(opLink != NULL);
    ExecutableMemoryHandle *opHandle = LinkBuffer_finalizeCode(opLink, "callOp");
    assert(opHandle != NULL);
    operationCalls = 0;
    uintptr_t opResult = callJitPtr(LinkBuffer_entrypoint(opLink), (void *)(uintptr_t)0x5000u);
    assert(operationCalls == 1 && opResult == 0x5100u);

    ExecutableMemoryHandle_deref(vm, addHandle);
    ExecutableMemoryHandle_deref(vm, jumpHandle);
    ExecutableMemoryHandle_deref(vm, dblHandle);
    ExecutableMemoryHandle_deref(vm, tripleHandle);
    ExecutableMemoryHandle_deref(vm, callerHandle);
    ExecutableMemoryHandle_deref(vm, patchCallHandle);
    ExecutableMemoryHandle_deref(vm, tailHandle);
    ExecutableMemoryHandle_deref(vm, thunkHandle);
    ExecutableMemoryHandle_deref(vm, extJumpHandle);
    ExecutableMemoryHandle_deref(vm, ptrHandle);
    ExecutableMemoryHandle_deref(vm, opHandle);
    Arena_end(&arena);
}

typedef struct OrderTask {
    int id;
    int expected;
    int *counter;
    int *log;
} OrderTask;

static void runOrderTask(LinkBuffer *l, void *data)
{
    assert(LinkBuffer_entrypoint(l) != NULL);
    const OrderTask *t = data;
    int idx = (*t->counter)++;
    assert(idx == t->expected);
    t->log[idx] = t->id;
}

static void testLinkTaskOrder(VM *vm)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    move32_ir(jit, TrustedImm(123), returnValueGPR);
    ret(jit);
    int counter = 0;
    int log[4] = { 0 };
    OrderTask late1 = { 30, 2, &counter, log };
    OrderTask early1 = { 10, 0, &counter, log };
    OrderTask late2 = { 40, 3, &counter, log };
    OrderTask early2 = { 20, 1, &counter, log };
    MacroAssembler_addLateLinkTask(jit, runOrderTask, &late1, sizeof late1);
    MacroAssembler_addLinkTask(jit, runOrderTask, &early1, sizeof early1);
    MacroAssembler_addLateLinkTask(jit, runOrderTask, &late2, sizeof late2);
    MacroAssembler_addLinkTask(jit, runOrderTask, &early2, sizeof early2);
    LinkBuffer *link = LinkBuffer_new(jit, vm, Profile_FTL, JITCompilationCanFail);
    assert(link != NULL && counter == 0);
    ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, "taskOrder");
    assert(h != NULL);
    assert(counter == 4 && log[0] == 10 && log[1] == 20 && log[2] == 30 && log[3] == 40);
    assert(callJit0(LinkBuffer_entrypoint(link)) == 123);
    ExecutableMemoryHandle_deref(vm, h);
    Arena_end(&arena);
}

static void runTwoAddressMode(void)
{
    assert(ExecutableAllocator_useTwoAddresses());
    VM vm1;
    VMExecutableMemory_initialize(&vm1.executableMemory);
    assert(ExecutableAllocator_isValid(&vm1));
    bool usingTwoAddresses = ExecutableAllocator_useTwoAddresses();
    testOperationTargets();
    testAllocatorAndTeardown(&vm1, usingTwoAddresses);
    testLinkBufferSuite(&vm1);
    testLinkTaskOrder(&vm1);

    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        if (usingTwoAddresses) {
            if (ExecutableAllocator_isValid(&vm1))
                _exit(2);
            if (ExecutableAllocator_allocate(&vm1, 32, JITCompilationCanFail) != NULL)
                _exit(3);
        } else {
            if (!ExecutableAllocator_isValid(&vm1))
                _exit(4);
        }
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);

    VMExecutableMemory_destroy(&vm1.executableMemory);
    assert(ExecutableAllocator_bytesTaken() == 0);
}

static void runOneAddressMode(void)
{
    VM vm;
    VMExecutableMemory_initialize(&vm.executableMemory);
    assert(ExecutableAllocator_isValid(&vm));
    assert(!ExecutableAllocator_useTwoAddresses());

    size_t pageSize = (size_t)sysconf(_SC_PAGESIZE);
    assert(!isCompilationThread());
    assert(!exchangeIsCompilationThread(true));
    assert(isCompilationThread());
    ExecutableMemoryHandle *compHandle = ExecutableAllocator_allocate(&vm, 32, JITCompilationCanFail);
    assert(compHandle != NULL && compHandle->size == pageSize && ((uintptr_t)compHandle->start % pageSize) == 0);
    assert(exchangeIsCompilationThread(false));
    assert(!isCompilationThread());
    ExecutableMemoryHandle_shrink(&vm, compHandle, 32);
    assert(compHandle->size == pageSize);
    ExecutableMemoryHandle_deref(&vm, compHandle);

    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    DataLabelPtr label = MacroAssembler_moveWithPatch(jit, 0x777u, returnValueGPR);
    ret(jit);
    LinkBuffer *link = LinkBuffer_new(jit, &vm, Profile_Baseline, JITCompilationCanFail);
    assert(link != NULL);
    LinkBuffer_patch(link, label, UINT64_C(0xabcdef1234));
    void *loc = LinkBuffer_locationOf(link, label);
    ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, "oneAddr");
    assert(h != NULL);
    void *oneAddrEntry = LinkBuffer_entrypoint(link);
    assert(callJit0(oneAddrEntry) == UINT64_C(0xabcdef1234));
    MacroAssembler_repatchPointer(loc, UINT64_C(0x9876543210));
    assert(callJit0(oneAddrEntry) == UINT64_C(0x9876543210));
    ExecutableMemoryHandle_deref(&vm, h);
    Arena_end(&arena);

    VMExecutableMemory_destroy(&vm.executableMemory);
    assert(ExecutableAllocator_bytesTaken() == 0);
}

static void runProcessLimitZeroMode(void)
{
    ExecutableAllocator_setProcessLimit(0);
    assert(!ExecutableAllocator_isValid(NULL));
    assert(startOfFixedExecutableMemoryPool() == NULL);
    assert(endOfFixedExecutableMemoryPool() == NULL);
    assert(ExecutableAllocator_allocate(NULL, 32, JITCompilationCanFail) == NULL);

    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    ret(jit);
    assert(LinkBuffer_new(jit, NULL, Profile_Baseline, JITCompilationCanFail) == NULL);
    Arena_end(&arena);
}

static void runProcessLimitReserveMode(void)
{
    assert(ExecutableAllocator_useTwoAddresses());
    ExecutableAllocator_setProcessLimit(512u << 10);
    VM vm;
    VMExecutableMemory_initialize(&vm.executableMemory);
    ExecutableMemoryHandle *handles[5] = { 0 };
    for (int i = 0; i < 4; i++) {
        handles[i] = ExecutableAllocator_allocate(&vm, 64u << 10, JITCompilationCanFail);
        assert(handles[i] != NULL);
    }
    assert(ExecutableAllocator_allocate(&vm, 64u << 10, JITCompilationCanFail) == NULL);
    handles[4] = ExecutableAllocator_allocate(&vm, 64u << 10, JITCompilationMustSucceed);
    assert(handles[4] != NULL);
    for (int i = 0; i < 5; i++)
        ExecutableMemoryHandle_deref(&vm, handles[i]);
    VMExecutableMemory_destroy(&vm.executableMemory);
    assert(ExecutableAllocator_bytesTaken() == 0);
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "two-address";
    if (strcmp(mode, "two-address") == 0)
        runTwoAddressMode();
    else if (strcmp(mode, "one-address") == 0)
        runOneAddressMode();
    else if (strcmp(mode, "process-limit-zero") == 0)
        runProcessLimitZeroMode();
    else if (strcmp(mode, "process-limit-reserve") == 0)
        runProcessLimitReserveMode();
    else {
        fprintf(stderr, "unknown mode: %s\n", mode);
        return 2;
    }
    return 0;
}
