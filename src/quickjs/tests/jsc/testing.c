//! The unit of the unit shell itself: every way to fail is planted in a child process, and the child has to say so. Numbers and names are typed from the documents, not read from the headers.
#include "testing.h"

#include "shell/private.h"
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
static const char *self;

typedef struct Ended { int code, signal; char *said; } Ended;

static bool hasPrefix(const char *entry, const char *name, size_t len)
{
    return !strncmp(entry, name, len) && entry[len] == '=';
}

static char **buildEnv(const char *environment)
{
    const char *eq = environment ? strchr(environment, '=') : NULL;
    size_t envKeyLen = eq ? (size_t)(eq - environment) : 0;
    size_t count = 0;
    for (char **e = environ; e && *e; e++)
        count++;
    char **envp = malloc((count + 4) * sizeof(*envp));
    CHECK(envp);
    size_t out = 0;
    for (char **e = environ; e && *e; e++) {
        if (hasPrefix(*e, "LOKMA_FUZZ", 10) || hasPrefix(*e, "LOKMA_EVIDENCE", 14) || hasPrefix(*e, "TEST_THREADS", 12))
            continue;
        if (envKeyLen && hasPrefix(*e, environment, envKeyLen))
            continue;
        envp[out++] = *e;
    }
    if (!(envKeyLen == 12 && !strncmp(environment, "TEST_THREADS", 12)))
        envp[out++] = "TEST_THREADS=1";
    if (environment)
        envp[out++] = (char *)environment;
    envp[out] = NULL;
    return envp;
}

static Ended child(const char *environment, const char *const *words)
{
    int ends[2];
    CHECK(!pipe(ends));
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    const char *arguments[12] = { self };
    int count = 1;
    for (; *words; words++) {
        CHECK(count < 11);
        arguments[count++] = *words;
    }
    char **envp = buildEnv(environment);
    pid_t process = fork();
    if (process < 0) {
        free(envp);
        close(ends[0]);
        close(ends[1]);
        CHECK(process >= 0);
    }
    if (!process) {
        dup2(ends[1], 1);
        dup2(ends[1], 2);
        close(ends[0]);
        close(ends[1]);
        execve(self, (char *const *)arguments, envp);
        _exit(99);
    }
    free(envp);
    close(ends[1]);
    size_t size = 0, capacity = 1 << 16;
    char *said = malloc(capacity);
    CHECK(said);
    ssize_t got;
    while ((got = read(ends[0], said + size, capacity - size - 1)) > 0 || (got < 0 && errno == EINTR)) {
        if (got < 0)
            continue;
        size += (size_t)got;
        if (capacity - size < 4096) {
            said = realloc(said, capacity *= 2);
            CHECK(said);
        }
    }
    said[size] = 0;
    close(ends[0]);
    int status;
    CHECK(Shell_wait(process, &status));
    return (Ended){ WIFEXITED(status) ? WEXITSTATUS(status) : -1, WIFSIGNALED(status) ? WTERMSIG(status) : 0, said };
}
#define CHILD(environment, ...) child(environment, (const char *const[]){ __VA_ARGS__, NULL })

static void expect(Ended ended, int code, const char *first, const char *second, const char *absent)
{
    bool right = (code >= 0 ? ended.code == code : ended.code != 0) && strstr(ended.said, first) && (!second || strstr(ended.said, second))
        && (!absent || !strstr(ended.said, absent));
    if (!right)
        printf("the child ended with %d, signal %d, and said:\n%s\n", ended.code, ended.signal, ended.said);
    CHECK(right);
    free(ended.said);
}

static void plantedPass(void *a, void *b) { }
static void plantedCheck(void *a, void *b) { CHECK(1 + 1 == 3); }
static void plantedCrash(void *a, void *b) { __builtin_trap(); }
static void plantedLeakOfMemory(void *a, void *b) { *(char *volatile *)a = malloc(77); *(char *volatile *)a = NULL; }
static void plantedReadBehind(void *a, void *b)
{
    char *volatile text = malloc(8);
    volatile char c = text[8];
    (void)c;
    free(text);
}
static void plantedStandIn(void *a, void *b) { operationValueAdd(NULL, 0, 0); }
static void plantedStandInDoubleResult(void *a, void *b) { operationDateNow(NULL); }
static void plantedLastStandIn(void *a, void *b)
{
    ((void (*)(void))jitOperations[numberOfJITOperations - 1].address)();
}
static void plantedExit(void *a, void *b) { Evidence_note(NULL, Evidence_ExitTaken, 5, 3, 1, NULL, 12); operationValueAdd(NULL, 0, 0); }
static void plantedNote(void *a, void *b)
{
    for (int i = 0; i < 3; i++)
        Evidence_note(NULL, Evidence_NodeLowered, 7, 2, 0, NULL, 40);
    Evidence_note(NULL, Evidence_NodeLowered, 7, 3, 0, NULL, 40);
    Fuzz_fires(Fuzz_Trap);
    Fuzz_fires(Fuzz_Trap);
}
static void plantedOperationOnThread(void *a, void *b) { Test_setOperation(operationIDValueAdd, plantedPass); }
static void *helperSetOperation(void *unused)
{
    Test_setOperation(operationIDValueAdd, plantedPass);
    return NULL;
}
static void plantedOperationOnHelperThread(void *a, void *b)
{
    pthread_t helper;
    CHECK(!pthread_create(&helper, NULL, helperSetOperation, NULL));
    pthread_join(helper, NULL);
}
static void plantedBadCode(void *a, void *b)
{
    static uint8_t bytes[] = { 0xff, 0xff, 0xff, 0xff };
    ExecutableMemoryHandle code = { bytes, 4, 1 };
    Test_usesInstruction(&code, "ret");
}
static void plantedAgent(void *a, void *b) { FuzzerAgent_getPrediction(NULL, NULL, 0, 1); }
static void plantedAgentSequence(void *a, void *b)
{
    printf("seq=%" PRIx64 ",%" PRIx64 "\n", FuzzerAgent_getPrediction(NULL, NULL, 0, 0), FuzzerAgent_getPrediction(NULL, NULL, 0, 0));
}
static void plantedKey(const CodeBlock *code, uint32_t bytecodeIndex, char *to, size_t size) { snprintf(to, size, "k|%u", bytecodeIndex); }
static void plantedAgentWrite(void *a, void *b)
{
    FuzzerAgent_setKeyFunction(plantedKey);
    FuzzerAgent_getPrediction(NULL, NULL, 1, 7);
}
static void *noteMany(void *unused)
{
    for (uint32_t i = 0; i < 20000; i++)
        Evidence_note(NULL, Evidence_CompileFinished, i % 1000, 1, 0, NULL, 0);
    return NULL;
}
static void plantedManyThreads(void *a, void *b)
{
    pthread_t threads[4];
    for (int i = 0; i < 4; i++)
        CHECK(!pthread_create(&threads[i], NULL, noteMany, NULL));
    for (int i = 0; i < 4; i++)
        pthread_join(threads[i], NULL);
    for (uint32_t i = 0; i < 1000; i++)
        CHECK(Evidence_hits(Evidence_CompileFinished, i) == 80);
    CHECK(!Evidence_hits(Evidence_CompileFailed, 1) && !Evidence_hits(Evidence_CompileFinished, 1000));
}
static void plantedHeld(void *a, void *b)
{
    for (int i = 1; i <= 6; i++) {
        if (Fuzz_fires(Fuzz_Exception))
            printf("fired at %d\n", i);
    }
}

static void plantedProbability(void *a, void *b)
{
    FuzzState *state = &fuzzStates[Fuzz_PlanReady];
    bool was[1000];
    int fired = 0, other = 0;
    state->probability = 0.1;
    state->seed = 11;
    state->count = 0;
    for (int i = 0; i < 1000; i++)
        fired += was[i] = Fuzz_fires(Fuzz_PlanReady);
    state->count = 0;
    for (int i = 0; i < 1000; i++)
        CHECK(Fuzz_fires(Fuzz_PlanReady) == was[i]);
    state->count = 0;
    state->seed = 12;
    for (int i = 0; i < 1000; i++)
        other += Fuzz_fires(Fuzz_PlanReady) != was[i];
    CHECK(fired > 60 && fired < 140 && other > 60);
}

static void *leaked;
static void addPlanted(void)
{
#define PLANT(name) Test_add(#name, name, &leaked, NULL)
    PLANT(plantedPass);
    PLANT(plantedCheck);
    PLANT(plantedCrash);
    PLANT(plantedLeakOfMemory);
    PLANT(plantedReadBehind);
    PLANT(plantedStandIn);
    PLANT(plantedStandInDoubleResult);
    PLANT(plantedLastStandIn);
    PLANT(plantedExit);
    PLANT(plantedNote);
    PLANT(plantedOperationOnThread);
    PLANT(plantedBadCode);
    PLANT(plantedAgent);
    PLANT(plantedAgentSequence);
    PLANT(plantedAgentWrite);
    PLANT(plantedManyThreads);
    PLANT(plantedHeld);
    PLANT(plantedProbability);
}

static void failuresAreSaid(void *a, void *b)
{
    expect(CHILD(NULL, "--planted", "plantedPass"), 0, "1 tests, 0 failed", NULL, "FAIL");
    expect(CHILD(NULL, "--planted", "plantedCheck"), 1, "FAIL plantedCheck: ", "1 + 1 == 3", NULL);
    expect(CHILD(NULL, "--planted", "plantedCrash"), -1, "FAIL plantedCrash: the process died in this test", NULL, "tests,");
    expect(CHILD(NULL, "--planted", "plantedNoSuchTest"), 1, "nothing was tried", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedPass", "--unknown"), 1, "no switch \"--unknown\"", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedPass", "plantedCheck"), 1, "one filter only", NULL, NULL);
    expect(CHILD(NULL, "--planted", "--list"), 0, "plantedCheck\n", "plantedNote\n", "failed");
    expect(CHILD(NULL, "--planted", "--list", "plantedNoSuchTest"), 1, "nothing was tried", NULL, NULL);
#if __has_feature(address_sanitizer)
    expect(CHILD(NULL, "--planted", "plantedReadBehind"), -1, "heap-buffer-overflow", "FAIL plantedReadBehind: the process died", NULL);
    expect(CHILD(NULL, "--planted", "plantedLeakOfMemory"), -1, "77 byte(s) leaked", NULL, NULL);
#endif
}

static void standInsSayTheirName(void *a, void *b)
{
    expect(CHILD(NULL, "--planted", "plantedStandIn"), 70, "stand-in: operationValueAdd has no body", "\"evidence\":\"StandIn\"", "failed");
    expect(CHILD(NULL, "--planted", "plantedStandInDoubleResult"), 70, "stand-in: operationDateNow has no body", NULL, "failed");
    char last[128];
    snprintf(last, sizeof(last), "stand-in: operation%s has no body", jitOperations[numberOfJITOperations - 1].name);
    expect(CHILD(NULL, "--planted", "plantedLastStandIn"), 70, last, NULL, "failed");
    expect(CHILD(NULL, "--planted", "plantedExit"), 70, "\"evidence\":\"ExitTaken\",\"what\":5,\"tier\":3,\"detail\":1", "StandIn", NULL);
    expect(CHILD(NULL, "--planted", "plantedAgent", "--agent=WritesFile:/dev/null"), 70, "stand-in: the key function", "WritesFile", NULL);
}

static uint64_t seen[8];
static double seenDouble;

JIT_OPERATION_ATTRIBUTES static ExceptionOperationResult six(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f)
{
    uint64_t all[] = { a, b, c, d, e, f };
    memcpy(seen, all, sizeof(all));
    return (ExceptionOperationResult){ 71, (JSCell *)(uintptr_t)72 };
}
JIT_OPERATION_ATTRIBUTES static double dateNow(JSGlobalObject *ctx) { return (void)ctx, 1.25; }
JIT_OPERATION_ATTRIBUTES static ExceptionOperationResult withDouble(JSGlobalObject *ctx, double value) { seenDouble = value; return (ExceptionOperationResult){ (uintptr_t)ctx, NULL }; }

JIT_OPERATION_ATTRIBUTES static UGPRPair onTheStack(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h, uint64_t i, uint64_t j)
{
    return (UGPRPair){ g * 1000 + h * 100 + i * 10 + j, (uintptr_t)__builtin_frame_address(0) & 15 };
}

static void operationsPassEverything(void *a, void *b)
{
    typedef ExceptionOperationResult Six(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    ExceptionOperationResult result = ((Six *)jitOperations[operationIDValueAdd].address)(1, 2, 3, 4, 5, UINT64_MAX);
    CHECK(result.value == 71 && result.exception == (JSCell *)(uintptr_t)72);
    CHECK(seen[0] == 1 && seen[1] == 2 && seen[2] == 3 && seen[3] == 4 && seen[4] == 5 && seen[5] == UINT64_MAX);
    CHECK(operationDateNow(NULL) == 1.25);
    typedef UGPRPair OnTheStack(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    UGPRPair pair = ((OnTheStack *)jitOperations[operationIDValueMul].address)(1, 2, 3, 4, 5, 6, 7, 8, 9, 1);
    CHECK(pair.first == 7891 && pair.second == 0);
    typedef ExceptionOperationResult WithDouble(JSGlobalObject *, double);
    CHECK(((WithDouble *)jitOperations[operationIDValueSub].address)((JSGlobalObject *)(uintptr_t)16, -2.5).value == 16 && seenDouble == -2.5);
}

static void operationsAreGuarded(void *a, void *b)
{
    expect(CHILD("TEST_THREADS=2", "--planted", "planted", "--two"), 1, "bodies are of the whole process", NULL, NULL);
    expect(CHILD("TEST_THREADS=2", "--planted", "planted", "--two-helper"), 1, "bodies are of the whole process", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedPass", "--own-body"), 1, "operationThrowIteratorResultIsNotObject has a body in this unit already", NULL, NULL);
}

JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operationThrowIteratorResultIsNotObject(JSGlobalObject *ctx)
{
    return (ExceptionOperationVoidResult){ (JSCell *)(uintptr_t)99 };
}

static void theTableIsTheDocuments(void *a, void *b)
{
    CHECK(numberOfJITOperations == 693);
    CHECK(!strcmp(jitOperations[0].name, "LookupExceptionHandler") && !strcmp(jitOperations[8].name, "GetByIdOptimize"));
    int noexcept = 0, floats = 0, pairs = 0, reads = 0;
    for (int i = 0; i < numberOfJITOperations; i++) {
        noexcept += !jitOperations[i].declaredThrowing;
        floats += jitOperations[i].resultKind == ResultIsFLOAT;
        pairs += jitOperations[i].resultKind == ResultIsPAIR;
        reads += jitOperationEffects[i].evidence == OperationEvidence_read;
        CHECK(JITOperation_find(jitOperations[i].address) == &jitOperations[i]);
    }
    CHECK(noexcept == 97 && floats == 4 && pairs == 10 && reads == 101);
    CHECK(jitOperations[operationIDDateNow].argumentCount == 1 && jitOperations[operationIDLookupExceptionHandler].argumentCount == 1);
    CHECK(jitOperations[operationIDGetByIdOptimize].argumentCount == 2 && jitOperations[operationIDInByValOptimize].argumentCount == 4);
    CHECK(jitOperations[operationIDDateNow].resultKind == ResultIsDOUBLE && jitOperations[operationIDMaterializeBoundFunctionTargetCode].resultKind == ResultIsPAIR);
    JITOperationEffects first = jitOperationEffects[operationIDLookupExceptionHandler];
    CHECK(first.frame == OperationFrame_traced && first.collects == OperationCollects_no && first.script == OperationScript_no);
    CHECK(first.exception == OperationException_pending && first.writes == OperationWrites_vm && first.evidence == OperationEvidence_read);
    CHECK(!JITOperation_find(&seen));
    CHECK(operationThrowIteratorResultIsNotObject(NULL).exception == (JSCell *)(uintptr_t)99);
    CHECK(jitOperations[operationIDThrowIteratorResultIsNotObject].address == (const void *)operationThrowIteratorResultIsNotObject);
}

static void fuzzCountsAndFires(void *a, void *b)
{
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:at=3"), 0, "fired at 3\n", "{\"fuzz\":\"Exception\",\"count\":6}", "fired at 4");
    expect(CHILD("LOKMA_FUZZ=Exception:from=5", "--planted", "plantedHeld"), 0, "fired at 5\nfired at 6\n", NULL, "fired at 4");
    expect(CHILD(NULL, "--planted", "plantedHeld"), 0, "\"count\":6", NULL, "fired");
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:p=1"), 0, "fired at 1\nfired at 2\n", "fired at 6", NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exeption:at=3"), 1, "there is no point \"Exeption\"", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:on=3"), 1, "is not at=, from= or p=", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:p=2"), 1, "not between 0 and 1", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=seed=x"), 1, "seed needs a number", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:at=4294967296"), 1, "between 1 and", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:at=0"), 1, "between 1 and", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:from=4294967296"), 1, "between 1 and", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:at=-1"), 1, "at needs a number", NULL, NULL);
    expect(CHILD(NULL, "--planted", "plantedHeld", "--fuzz=Exception:"), 1, "has no at=", NULL, NULL);

    expect(CHILD(NULL, "--planted", "plantedProbability"), 0, "1 tests, 0 failed", NULL, NULL);
}

static void evidenceIsCounted(void *a, void *b)
{
    int status;
    CHECK(!Shell_wait(getpid(), &status) && errno == ECHILD);
    char expectedRow[256];
    snprintf(expectedRow, sizeof(expectedRow),
        "{\"evidence\":\"NodeLowered\",\"what\":7,\"tier\":2,\"detail\":0,\"code\":\"%p\",\"bytecodeIndex\":40,\"hits\":3}\n", (const void *)NULL);
    expect(CHILD(NULL, "--planted", "plantedNote"), 0, expectedRow, "\"tier\":3", "Exception");
    expect(CHILD(NULL, "--planted", "plantedNote"), 0, "{\"fuzz\":\"Trap\",\"count\":2}\n", NULL, "StandIn");
    char path[PATH_MAX], variable[PATH_MAX + 32];
    Shell_temporaryFile(path, sizeof(path));
    snprintf(variable, sizeof(variable), "LOKMA_EVIDENCE=%s", path);
    expect(CHILD(variable, "--planted", "plantedNote"), 0, "0 failed", "{\"manifest\":", "NodeLowered");
    FILE *file = fopen(path, "r");
    CHECK(file);
    char line[1024];
    CHECK(fgets(line, sizeof(line), file) && !strncmp(line, "{\"manifest\":", 12));
    CHECK(fgets(line, sizeof(line), file) && strstr(line, "\"hits\":3"));
    fclose(file);
    unlink(path);
    expect(CHILD("LOKMA_EVIDENCE=/_nowhere/x", "--planted", "plantedNote"), 1, "cannot be written", NULL, NULL);
    if (!access("/dev/full", W_OK))
        expect(CHILD("LOKMA_EVIDENCE=/dev/full", "--planted", "plantedNote"), 1, "write failed", NULL, "0 failed");
}

static void evidenceOfManyThreads(void *a, void *b)
{
    expect(CHILD(NULL, "--planted", "plantedManyThreads"), 0, "1 tests, 0 failed", "\"hits\":80", NULL);
}

static void theManifestSaysWhatRan(void *a, void *b)
{
    Ended ended = CHILD(NULL, "--planted", "plantedPass", "--fuzz=seed=77", "--agent=DoublePrediction");
    CHECK(!strncmp(ended.said, "{\"manifest\":{\"processor\":\"", 26));
#if __has_feature(address_sanitizer)
    CHECK(strstr(ended.said, " asan"));
#endif
    expect(ended, 0, "\"library\":\"none\",\"seed\":77,\"agent\":\"DoublePrediction\"", "\"options\":", NULL);
    expect(CHILD(NULL, "--planted", "plantedPass", "--useNoSuchThing=1"), 1, "no option \"useNoSuchThing\"", NULL, "failed");
    expect(CHILD(NULL, "--planted", "plantedPass", "--agent=Nobody"), 1, "no agent \"Nobody\"", NULL, "failed");
    expect(CHILD(NULL, "--planted", "plantedPass", "--with-options", "--useJIT=0"), 0, "\"options\":{\"useJIT\":\"0\",\"seedOf\":\"1\"}", NULL, NULL);
}

static uint64_t predicted(uint64_t original) { return FuzzerAgent_getPrediction(NULL, NULL, 0, original); }

enum : uint64_t {
    boolInt = 1ull << 37, nonBoolInt = 1ull << 38, intDouble = 1ull << 41, fraction = 1ull << 42, pureNaN = 1ull << 43,
    bytecodeDouble = intDouble | fraction | pureNaN, bytecodeNumber = boolInt | nonBoolInt | bytecodeDouble, aString = 1ull << 32
};

static void key(const CodeBlock *code, uint32_t bytecodeIndex, char *to, size_t size) { snprintf(to, size, "file.js|op_add|%u", bytecodeIndex); }

static void *reselectAgent(void *path)
{
    for (int i = 0; i < 40; i++) {
        FuzzerAgent_select(Agent_FromFile, path);
        FuzzerAgent_select(Agent_None, NULL);
    }
    return NULL;
}

static void *writeAgent(void *path)
{
    for (int i = 0; i < 40; i++) {
        FuzzerAgent_select(Agent_WritesFile, path);
        FuzzerAgent_getPrediction(NULL, NULL, 4, 0xabc);
    }
    return NULL;
}

static void *readAgent(void *unused)
{
    for (int i = 0; i < 200; i++) {
        uint64_t value = FuzzerAgent_getPrediction(NULL, NULL, 4, 0x17);
        CHECK(value == 0xabc || value == 0x17);
    }
    return NULL;
}

static void agentsAnswer(void *a, void *b)
{
    FuzzerAgent_select(Agent_None, NULL);
    CHECK(predicted(boolInt) == boolInt);
    FuzzerAgent_select(Agent_DoublePrediction, NULL);
    CHECK(predicted(boolInt) == bytecodeDouble && predicted(0) == 0 && predicted(boolInt | aString) == (boolInt | aString));

    FuzzerAgent_select(Agent_WideningNumberPrediction, NULL);
    uint64_t all = 0, same = 0;
    for (int i = 0; i < 500; i++) {
        uint64_t p = predicted(nonBoolInt);
        CHECK((p & nonBoolInt) && !(p & ~(uint64_t)bytecodeNumber));
        all |= p;
        same += p == nonBoolInt;
    }
    CHECK(all == bytecodeNumber && same > 40 && same < 200);
    CHECK(predicted(aString) == aString && predicted(0) == 0 && predicted(bytecodeNumber) == bytecodeNumber);

    FuzzerAgent_select(Agent_NarrowingNumberPrediction, NULL);
    uint64_t lost = 0;
    for (int i = 0; i < 500; i++) {
        uint64_t p = predicted(bytecodeNumber);
        CHECK(p && !(p & ~(uint64_t)bytecodeNumber));
        lost |= bytecodeNumber & ~p;
    }
    CHECK(lost == bytecodeNumber && predicted(fraction) == fraction && predicted(aString | boolInt) == (aString | boolInt));

    FuzzerAgent_select(Agent_Randomizing, NULL);
    uint64_t first = predicted(0), second = predicted(0);
    CHECK(first != second && (first | second | predicted(0) | predicted(0)) >> 32);
    FuzzerAgent_select(Agent_Randomizing, NULL);
    CHECK(predicted(0) == first);

    Ended seedFirst = CHILD(NULL, "--planted", "plantedAgentSequence", "--fuzz=seed=77", "--agent=Randomizing");
    Ended agentFirst = CHILD(NULL, "--planted", "plantedAgentSequence", "--agent=Randomizing", "--fuzz=seed=77");
    CHECK(seedFirst.code == 0 && agentFirst.code == 0);
    const char *seqA = strstr(seedFirst.said, "seq="), *seqB = strstr(agentFirst.said, "seq=");
    CHECK(seqA && seqB && !strcmp(seqA, seqB));
    free(seedFirst.said);
    free(agentFirst.said);

    if (!access("/dev/full", W_OK))
        expect(CHILD(NULL, "--planted", "plantedAgentWrite", "--agent=WritesFile:/dev/full"), 1, "write failed", NULL, "0 failed");
    expect(CHILD(NULL, "--planted", "plantedPass", "--agent=FromFile:."), 1, "cannot be read", NULL, "0 failed");

    char keepPath[PATH_MAX], keepArg[PATH_MAX + 32];
    Shell_temporaryFile(keepPath, sizeof(keepPath));
    snprintf(keepArg, sizeof(keepArg), "--agent=WritesFile:%s", keepPath);
    FILE *keep = fopen(keepPath, "w");
    CHECK(keep && fputs("keep:1\n", keep) >= 0 && !fclose(keep));
    expect(CHILD(NULL, "--planted", "--list", keepArg), 0, "plantedPass\n", NULL, NULL);
    expect(CHILD(NULL, "--planted", keepArg, "plantedNoSuchTest"), 1, "nothing was tried", NULL, NULL);
    expect(CHILD(NULL, "--planted", keepArg, "--unknown"), 1, "no switch", NULL, NULL);
    expect(CHILD("TEST_THREADS=bad", "--planted", keepArg, "plantedPass"), 1, "TEST_THREADS needs a number", NULL, NULL);
    keep = fopen(keepPath, "r");
    char keptLine[32] = "";
    CHECK(keep && fgets(keptLine, sizeof(keptLine), keep) && !strcmp(keptLine, "keep:1\n") && !fclose(keep));
    unlink(keepPath);

    char path[PATH_MAX];
    Shell_temporaryFile(path, sizeof(path));
    FuzzerAgent_setKeyFunction(key);
    FuzzerAgent_select(Agent_WritesFile, path);
    CHECK(FuzzerAgent_getPrediction(NULL, NULL, 4, 0xabc) == 0xabc && FuzzerAgent_getPrediction(NULL, NULL, 9, 0x1) == 1);
    FuzzerAgent_select(Agent_FromFile, path);
    CHECK(FuzzerAgent_getPrediction(NULL, NULL, 4, 0) == 0xabc && FuzzerAgent_getPrediction(NULL, NULL, 5, 0x17) == 0x17);
    pthread_t writer, reader;
    CHECK(!pthread_create(&writer, NULL, reselectAgent, path));
    CHECK(!pthread_create(&reader, NULL, readAgent, NULL));
    pthread_join(writer, NULL);
    pthread_join(reader, NULL);
    CHECK(!pthread_create(&writer, NULL, writeAgent, path));
    writeAgent(path);
    CHECK(!pthread_join(writer, NULL));
    FuzzerAgent_select(Agent_FromFile, path);
    CHECK(FuzzerAgent_getPrediction(NULL, NULL, 4, 0) == 0xabc);
    FuzzerAgent_select(Agent_None, NULL);
    unlink(path);
}

static void instructionsAreRead(void *a, void *b)
{
#if defined(__x86_64__)
    static uint8_t bytes[] = { 0x48, 0x01, 0xd8, 0x90, 0xc3 };
    const char *add = "addq", *some = "add*", *absent = "mulq";
#else
    static uint8_t bytes[] = { 0x00, 0x00, 0x01, 0x8b, 0x1f, 0x20, 0x03, 0xd5 };
    const char *add = "add", *some = "ad*", *absent = "mul";
#endif
    ExecutableMemoryHandle code = { bytes, sizeof(bytes), 1 };
    CHECK(Test_usesInstruction(&code, add) && Test_usesInstruction(&code, some) && Test_usesInstruction(&code, "nop"));
    CHECK(!Test_usesInstruction(&code, absent) && !Test_usesInstruction(&code, "ad"));
    expect(CHILD(NULL, "--planted", "plantedBadCode"), 1, "the disassembler did not read the code", NULL, NULL);
    expect(CHILD("LOKMA_LLVM_MC=/_nowhere", "--planted", "plantedBadCode"), 1, "the disassembler did not read the code", NULL, NULL);
    expect(CHILD("LOKMA_LLVM_MC=/_nowhere/a'b", "--planted", "plantedBadCode"), 1, "the disassembler did not read the code", NULL, "Syntax error");
}

static void theOperandsAreThose(void *a, void *b)
{
    CHECK(int8Operands[3] == 42 && int8Operands[6] == -128 && int8Operands[7] == -1 && int16Operands[5] == 32767);
    CHECK(int32Operands[7] == -1 && int32OperandsMore[7] == 15887 && int32OperandsMore[20] == -65536 && int32OperandsMore[24] == 0);
    CHECK(int64Operands[7] == 2147483647 && int64Operands[9] == -1 && int64Operands[11] == 4294967295 && int64OperandsMore[27] == 4294967295);
    CHECK(__builtin_signbit(doubleOperands[1]) && doubleOperands[2] == 0.5 && doubleOperands[10] == 1.1 && doubleOperands[16] == 0x1p-1022);
    CHECK(doubleOperands[19] == 0x1p-52 && floatOperands[16] == 0x1p-126f && floatOperands[19] == 0x1p-23f && floatOperands[6] == 0.6f);
    CHECK(__builtin_isinf(floatOperands[21]) && floatOperands[21] < 0 && doubleOperands[22] != doubleOperands[22]);
}

static void addAll(void)
{
#define ADD(name) Test_add(#name, name, NULL, NULL)
    ADD(failuresAreSaid);
    ADD(standInsSayTheirName);
    ADD(operationsPassEverything);
    ADD(operationsAreGuarded);
    ADD(theTableIsTheDocuments);
    ADD(fuzzCountsAndFires);
    ADD(evidenceIsCounted);
    ADD(evidenceOfManyThreads);
    ADD(theManifestSaysWhatRan);
    ADD(agentsAnswer);
    ADD(instructionsAreRead);
    ADD(theOperandsAreThose);
    Test_setOperation(operationIDValueAdd, six);
    Test_setOperation(operationIDDateNow, dateNow);
    Test_setOperation(operationIDValueSub, withDouble);
    Test_setOperation(operationIDValueMul, onTheStack);
}

static bool withOptions;
static char useJIT[8] = "1";
void Options_dump(void (*line)(void *opaque, const char *name, const char *value), void *opaque)
{
    line(opaque, "useJIT", useJIT);
    line(opaque, "seedOf", "1");
}
bool Options_setOption(const char *name, const char *value)
{
    if (!withOptions || strcmp(name, "useJIT"))
        return false;
    snprintf(useJIT, sizeof(useJIT), "%s", value);
    return true;
}

static void addTwo(void)
{
    Test_add("planted one", plantedOperationOnThread, NULL, NULL);
    Test_add("planted two", plantedOperationOnThread, NULL, NULL);
}
static void addTwoHelper(void)
{
    Test_add("planted one", plantedOperationOnHelperThread, NULL, NULL);
    Test_add("planted two", plantedOperationOnHelperThread, NULL, NULL);
}
static void addOwnBody(void)
{
    addPlanted();
    Test_setOperation(operationIDThrowIteratorResultIsNotObject, six);
}

int main(int argc, char **argv)
{
    self = Shell_executable(argv[0]);
    if (argc < 2 || strcmp(argv[1], "--planted"))
        return Test_main(argc, argv, addAll);
    char *words[16] = { argv[0] };
    int count = 1;
    void (*add)(void) = addPlanted;
    for (int i = 2; i < argc && count < 15; i++) {
        if (!strcmp(argv[i], "--with-options"))
            withOptions = true;
        else if (!strcmp(argv[i], "--two"))
            add = addTwo;
        else if (!strcmp(argv[i], "--two-helper"))
            add = addTwoHelper;
        else if (!strcmp(argv[i], "--own-body"))
            add = addOwnBody;
        else
            words[count++] = argv[i];
    }
    if (add == addTwo || add == addTwoHelper)
        count = 1;
    return Test_main(count, words, add);
}
