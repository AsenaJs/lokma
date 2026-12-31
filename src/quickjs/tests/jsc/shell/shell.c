//! The unit shell of lokma-jit (border testing.h), without the parts that need an engine (vm.c) or the table of operations (standins.c).
#include "testing.h"
#include "options.h"
#include "speculation.h"
#include "private.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static _Atomic bool refused;
static pthread_mutex_t refusal = PTHREAD_MUTEX_INITIALIZER;

_Noreturn void Shell_refuse(const char *format, ...)
{
    va_list arguments;
    pthread_mutex_lock(&refusal);
    refused = true;
    fflush(stdout);
    fputs("shell: ", stderr);
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
    fflush(stderr);
    _exit(1);
}

bool Shell_wait(pid_t process, int *status)
{
    pid_t waited;
    do {
        waited = waitpid(process, status, 0);
    } while (waited < 0 && errno == EINTR);
    return waited == process;
}

void Shell_temporaryFile(char *path, size_t size)
{
    const char *folder = getenv("TMPDIR");
    int length = snprintf(path, size, "%s/jsc-test.XXXXXX", folder && *folder ? folder : ".");
    CHECK(length > 0 && (size_t)length < size);
    int descriptor = mkstemp(path);
    CHECK(descriptor >= 0);
    CHECK(!close(descriptor));
}

const char *Shell_executable(const char *argument)
{
#ifdef __linux__
    if (!strchr(argument, '/'))
        return "/proc/self/exe";
#endif
    static char path[PATH_MAX];
    CHECK(realpath(argument, path));
    return path;
}

static void *grown(void *items, size_t count, size_t *capacity, size_t size)
{
    if (count < *capacity)
        return items;
    *capacity = *capacity ? *capacity * 2 : 64;
    items = realloc(items, *capacity * size);
    if (!items)
        Shell_refuse("no memory");
    return items;
}

static char *copy(const char *text)
{
    char *result = strdup(text);
    if (!result)
        Shell_refuse("no memory");
    return result;
}

const int8_t int8Operands[9] = { 0, 1, -1, 42, -42, INT8_MAX, INT8_MIN, (int8_t)UINT8_MAX, 0 };
const int16_t int16Operands[9] = { 0, 1, -1, 42, -42, INT16_MAX, INT16_MIN, (int16_t)UINT16_MAX, 0 };
const int32_t int32Operands[9] = { 0, 1, -1, 42, -42, INT32_MAX, INT32_MIN, (int32_t)UINT32_MAX, 0 };
#define INTEGERS 0, 1, 2, 3, 4, 24, 42, 15887, 65534, 65535, 65536, -1, -2, -3, -4, -24, -42, -15887, -65534, -65535, -65536
const int32_t int32OperandsMore[25] = { INTEGERS, INT32_MAX, INT32_MIN, (int32_t)UINT32_MAX, 0 };
#define EDGES_OF_INT64 INT64_MAX, INT64_MIN, INT32_MAX, INT32_MIN, (int64_t)UINT64_MAX, 0, UINT32_MAX, 0
const int64_t int64Operands[13] = { 0, 1, -1, 42, -42, EDGES_OF_INT64 };
const int64_t int64OperandsMore[29] = { INTEGERS, EDGES_OF_INT64 };
#define FRACTIONS(type, prefix) { 0., (type)-0., (type)0.5, (type)-0.5, (type)0.5, (type)-0.5, (type)0.6, (type)-0.6, 1, -1, (type)1.1, (type)-1.1, 2, -2, \
    (type)3.14159265358979323846, (type)-3.14159265358979323846, prefix##_MIN, prefix##_MAX, -prefix##_MAX, prefix##_EPSILON, __builtin_inff(), -__builtin_inff(), __builtin_nanf("") }
const double doubleOperands[23] = FRACTIONS(double, DBL);
const float floatOperands[23] = FRACTIONS(float, FLT);

static int optLevel = 2;
int Test_optLevel(void) { return optLevel; }

typedef struct Entry { TestCase test; char *name; } Entry;
static Entry *tests;
static size_t testCount, testCapacity;

void Test_add(const char *name, void (*run)(void *a, void *b), void *a, void *b)
{
    tests = grown(tests, testCount, &testCapacity, sizeof(*tests));
    tests[testCount].name = copy(name);
    tests[testCount].test = (TestCase){ tests[testCount].name, run, a, b };
    testCount++;
}

typedef struct Kept { struct Kept *next; void *vm; void (*release)(void *vm); } Kept;
typedef struct Running { jmp_buf back; const char *name; Kept *kept; } Running;
static _Thread_local Running threadState;
static _Thread_local Running *running;
static unsigned threadCount = 1;
static _Atomic bool runningInParallel;
static _Atomic size_t nextTest;
static _Atomic uint32_t failures;

bool Shell_runsBesideOthers(void) { return atomic_load(&runningInParallel); }

void Shell_keep(void *vm, void (*release)(void *vm))
{
    if (!running)
        return;
    Kept *kept = malloc(sizeof(*kept));
    if (!kept)
        Shell_refuse("no memory");
    *kept = (Kept){ running->kept, vm, release };
    running->kept = kept;
}

static void forget(Running *state, bool release)
{
    while (state->kept) {
        Kept *kept = state->kept;
        state->kept = kept->next;
        if (release)
            kept->release(kept->vm);
        free(kept);
    }
}

_Noreturn void Test_fail(const char *file, int line, const char *what)
{
    printf("FAIL %s: %s:%d: %s\n", running ? running->name : "(outside of a test)", file, line, what);
    fflush(stdout);
#if __has_feature(thread_sanitizer)
    _exit(1);
#endif
    if (running)
        longjmp(running->back, 1);
    exit(1);
}

static void *work(void *unused)
{
    size_t i;
    while ((i = atomic_fetch_add(&nextTest, 1)) < testCount) {
        threadState.name = tests[i].name;
        threadState.kept = NULL;
        running = &threadState;
        if (!setjmp(threadState.back)) {
            tests[i].test.run(tests[i].test.a, tests[i].test.b);
            forget(&threadState, true);
        } else {
            atomic_fetch_add(&failures, 1);
            forget(&threadState, false);
        }
        running = NULL;
    }
    return NULL;
}

static void sayWhoDied(void)
{
    if (!running)
        return;
    const char *parts[] = { "FAIL ", running->name, ": the process died in this test\n" };
    for (int i = 0; i < 3; i++) {
        if (write(2, parts[i], strlen(parts[i])) < 0)
            return;
    }
}

static void died(int signal_number)
{
    sayWhoDied();
    signal(signal_number, SIG_DFL);
    raise(signal_number);
}

__attribute__((weak)) void __sanitizer_set_death_callback(void (*callback)(void));

static void watchForDeath(void)
{
    static const int fatal[] = { SIGILL, SIGTRAP, SIGABRT, SIGSEGV, SIGBUS, SIGFPE };
    size_t count = 6;
    if (__sanitizer_set_death_callback) {
        __sanitizer_set_death_callback(sayWhoDied);
        count = 3;
    }
    for (size_t i = 0; i < count; i++)
        signal(fatal[i], died);
}

FuzzState fuzzStates[numberOfFuzzPoints];
static const char *const fuzzNames[numberOfFuzzPoints] = { "Exception", "OSRExit", "OSRExitStatic", "ExecutableAllocation",
    "HeapAllocation", "Collection", "Trap", "PlanReady" };
static uint64_t fuzzSeed;
static bool fuzzAsked;

int Shell_fuzzPoints(void) { return numberOfFuzzPoints; }
const char *Shell_fuzzName(int point) { return fuzzNames[point]; }
uint32_t Shell_fuzzCount(int point) { return atomic_load(&fuzzStates[point].count); }

static uint64_t mix(uint64_t x)
{
    x += UINT64_C(0x9e3779b97f4a7c15);
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

bool Fuzz_fires(FuzzPoint point)
{
    FuzzState *state = &fuzzStates[point];
    uint32_t n = atomic_fetch_add(&state->count, 1) + 1;
    if (state->fireAt && n == state->fireAt)
        return true;
    if (state->fireAtOrAfter && n >= state->fireAtOrAfter)
        return true;
    if (state->probability > 0) {
        uint64_t r = mix(mix(state->seed ^ ((uint64_t)point << 32)) + n);
        return (double)(r >> 11) * 0x1p-53 < state->probability;
    }
    return false;
}

static void reseedAgent(void);

static uint64_t number(const char *text, const char *what)
{
    if (!text || !(text[0] >= '0' && text[0] <= '9'))
        Shell_refuse("%s needs a number, not \"%s\"", what, text ? text : "");
    char *end = NULL;
    errno = 0;
    unsigned long long value = strtoull(text, &end, 10);
    if (errno == ERANGE || *end)
        Shell_refuse("%s needs a number, not \"%s\"", what, text);
    return (uint64_t)value;
}

static uint32_t positiveNumber32(const char *text, const char *what)
{
    uint64_t value = number(text, what);
    if (!value || value > UINT32_MAX)
        Shell_refuse("%s needs a number between 1 and %" PRIu32 ", not \"%s\"", what, UINT32_MAX, text);
    return (uint32_t)value;
}

void Fuzz_configure(const char *specification)
{
    char *all = copy(specification), *outer = NULL;
    bool seedSet = false;
    for (char *part = strtok_r(all, ";", &outer); part; part = strtok_r(NULL, ";", &outer)) {
        if (!strncmp(part, "seed=", 5)) {
            fuzzSeed = number(part + 5, "seed");
            seedSet = true;
            continue;
        }
        char *colon = strchr(part, ':');
        if (!colon)
            Shell_refuse("fuzz: \"%s\" is neither seed=N nor a point with a colon", part);
        *colon = 0;
        int point = 0;
        while (point < numberOfFuzzPoints && strcmp(fuzzNames[point], part))
            point++;
        if (point == numberOfFuzzPoints)
            Shell_refuse("fuzz: there is no point \"%s\"", part);
        char *inner = NULL;
        bool any = false;
        for (char *item = strtok_r(colon + 1, ",", &inner); item; item = strtok_r(NULL, ",", &inner)) {
            any = true;
            if (!strncmp(item, "at=", 3))
                fuzzStates[point].fireAt = positiveNumber32(item + 3, "at");
            else if (!strncmp(item, "from=", 5))
                fuzzStates[point].fireAtOrAfter = positiveNumber32(item + 5, "from");
            else if (!strncmp(item, "p=", 2)) {
                char *end = NULL;
                errno = 0;
                double p = strtod(item + 2, &end);
                if (!item[2] || isspace((unsigned char)item[2]) || *end || errno == ERANGE || !(p >= 0 && p <= 1))
                    Shell_refuse("fuzz: p=%s is not between 0 and 1", item + 2);
                fuzzStates[point].probability = p;
            } else
                Shell_refuse("fuzz: \"%s\" is not at=, from= or p=", item);
            fuzzAsked = true;
        }
        if (!any)
            Shell_refuse("fuzz: \"%s\" has no at=, from= or p=", part);
    }
    for (int point = 0; point < numberOfFuzzPoints; point++)
        fuzzStates[point].seed = fuzzSeed;
    if (seedSet)
        reseedAgent();
    free(all);
}

static const char *const evidenceNames[numberOfEvidenceKinds] = { "NodeLowered", "ExitTaken", "InlineCacheHit", "OperationCalled",
    "FunctionEntered", "LoopEntered", "CompileFinished", "CompileFailed", "RegExpCompiled", "TrapServed", "StandIn" };
static pthread_mutex_t evidenceLock = PTHREAD_MUTEX_INITIALIZER;
static EvidenceRow *rows;
static size_t rowCount, rowCapacity;
static uint32_t *slots;
static size_t slotCount;
static FILE *evidenceFile;
static bool flushed, atExitSet;

static size_t rowHash(const EvidenceRow *row)
{
    return (size_t)mix(mix((uint64_t)row->what << 32 | row->bytecodeIndex) ^ (uintptr_t)row->code
        ^ (uint64_t)row->kind << 16 ^ (uint64_t)row->tier << 8 ^ row->detail);
}

static bool sameRow(const EvidenceRow *a, const EvidenceRow *b)
{
    return a->kind == b->kind && a->tier == b->tier && a->detail == b->detail && a->what == b->what
        && a->bytecodeIndex == b->bytecodeIndex && a->code == b->code;
}

static void growSlots(void)
{
    size_t count = slotCount ? slotCount * 2 : 256;
    uint32_t *bigger = calloc(count, sizeof(*bigger));
    if (!bigger)
        Shell_refuse("no memory");
    for (size_t r = 0; r < rowCount; r++) {
        size_t i = rowHash(&rows[r]) & (count - 1);
        while (bigger[i])
            i = (i + 1) & (count - 1);
        bigger[i] = (uint32_t)r + 1;
    }
    free(slots);
    slots = bigger;
    slotCount = count;
}

static void flushAtExit(void) { Evidence_flush(); }

static void setAtExit(void)
{
    if (!atExitSet) {
        atExitSet = true;
        atexit(flushAtExit);
    }
}

void Evidence_note(VM *vm, EvidenceKind kind, uint32_t what, uint8_t tier, uint8_t detail, const CodeBlock *code, uint32_t bytecodeIndex)
{
    if ((unsigned)kind >= numberOfEvidenceKinds)
        Shell_refuse("evidence of a kind that does not exist: %u", (unsigned)kind);
    EvidenceRow row = { kind, tier, detail, what, bytecodeIndex, code, 1 };
    pthread_mutex_lock(&evidenceLock);
    setAtExit();
    if (rowCount * 2 >= slotCount)
        growSlots();
    size_t i = rowHash(&row) & (slotCount - 1);
    for (; slots[i]; i = (i + 1) & (slotCount - 1)) {
        if (sameRow(&rows[slots[i] - 1], &row)) {
            rows[slots[i] - 1].hits++;
            pthread_mutex_unlock(&evidenceLock);
            return;
        }
    }
    rows = grown(rows, rowCount, &rowCapacity, sizeof(*rows));
    rows[rowCount++] = row;
    slots[i] = (uint32_t)rowCount;
    pthread_mutex_unlock(&evidenceLock);
}

uint64_t Evidence_hits(EvidenceKind kind, uint32_t what)
{
    uint64_t hits = 0;
    pthread_mutex_lock(&evidenceLock);
    for (size_t r = 0; r < rowCount; r++) {
        if (rows[r].kind == kind && rows[r].what == what)
            hits += rows[r].hits;
    }
    pthread_mutex_unlock(&evidenceLock);
    return hits;
}

static FILE *evidenceOutput(void)
{
    if (evidenceFile)
        return evidenceFile;
    const char *path = getenv("LOKMA_EVIDENCE");
    if (!path || !*path)
        return evidenceFile = stdout;
    evidenceFile = fopen(path, "a");
    if (!evidenceFile)
        Shell_refuse("LOKMA_EVIDENCE: %s cannot be written", path);
    return evidenceFile;
}

static void quoted(FILE *out, const char *text)
{
    fputc('"', out);
    for (const char *c = text; *c; c++) {
        if (*c == '"' || *c == '\\')
            fprintf(out, "\\%c", *c);
        else if ((unsigned char)*c < 32)
            fprintf(out, "\\u%04x", *c);
        else
            fputc(*c, out);
    }
    fputc('"', out);
}

void Evidence_flush(void)
{
    if (refused)
        return;
    pthread_mutex_lock(&evidenceLock);
    if (!flushed) {
        flushed = true;
        FILE *out = evidenceOutput();
        for (size_t r = 0; r < rowCount; r++) {
            const EvidenceRow *row = &rows[r];
            fprintf(out, "{\"evidence\":\"%s\",\"what\":%" PRIu32 ",\"tier\":%u,\"detail\":%u,\"code\":\"%p\",\"bytecodeIndex\":%" PRIu32
                         ",\"hits\":%" PRIu64 "}\n",
                evidenceNames[row->kind], row->what, row->tier, row->detail, (const void *)row->code, row->bytecodeIndex, row->hits);
        }
        for (int point = 0; point < numberOfFuzzPoints; point++) {
            uint32_t count = atomic_load(&fuzzStates[point].count);
            if (count)
                fprintf(out, "{\"fuzz\":\"%s\",\"count\":%" PRIu32 "}\n", fuzzNames[point], count);
        }
        bool failed = ferror(out) || fflush(out) != 0;
        pthread_mutex_unlock(&evidenceLock);
        if (failed)
            Shell_refuse("LOKMA_EVIDENCE: write failed");
        return;
    }
    pthread_mutex_unlock(&evidenceLock);
}

static bool hasOptions = true;

__attribute__((weak)) void Options_initialize(void) { }
__attribute__((weak)) void Options_dump(void (*line)(void *opaque, const char *name, const char *value), void *opaque)
{
    hasOptions = false;
}
__attribute__((weak)) bool Options_setOption(const char *name, const char *value)
{
    hasOptions = false;
    return false;
}

static const char *library = "none";
void Test_setLibrary(const char *name) { library = copy(name); }

static const char *const agentNames[] = { "None", "Randomizing", "DoublePrediction", "WideningNumberPrediction",
    "NarrowingNumberPrediction", "FromFile", "WritesFile" };
static FuzzerAgentKind agent = Agent_None;

typedef struct OptionLine { FILE *out; bool first; } OptionLine;

static void optionLine(void *opaque, const char *name, const char *value)
{
    OptionLine *state = opaque;
    fputs(state->first ? "{" : ",", state->out);
    state->first = false;
    quoted(state->out, name);
    fputc(':', state->out);
    quoted(state->out, value);
}

static void manifest(FILE *out)
{
#if defined(__x86_64__)
    const char *processor = "x86_64";
#elif defined(__aarch64__)
    const char *processor = "arm64";
#else
    const char *processor = "other";
#endif
#if defined(__APPLE__)
    const char *system = "macos";
#elif defined(__linux__)
    const char *system = "linux";
#else
    const char *system = "other";
#endif
    fprintf(out, "{\"manifest\":{\"processor\":\"%s\",\"system\":\"%s\",\"build\":", processor, system);
    quoted(out, "clang " __clang_version__
#if __has_feature(address_sanitizer)
        " asan"
#endif
#if __has_feature(thread_sanitizer)
        " tsan"
#endif
#if __has_feature(undefined_behavior_sanitizer)
        " ubsan"
#endif
#ifdef FORCE_GC_AT_MALLOC
        " forced-collections"
#endif
#ifndef NDEBUG
        " assertions"
#endif
    );
    fputs(",\"library\":", out);
    quoted(out, library);
    fprintf(out, ",\"seed\":%" PRIu64 ",\"agent\":\"%s\",\"options\":", fuzzSeed, agentNames[agent]);
    OptionLine state = { out, true };
    hasOptions = true;
    Options_dump(optionLine, &state);
    if (!hasOptions)
        fputs("null", out);
    else
        fputs(state.first ? "{}" : "}", out);
    fputs("}}\n", out);
}

void Evidence_printManifest(VM *vm)
{
    pthread_mutex_lock(&evidenceLock);
    setAtExit();
    manifest(stdout);
    FILE *out = evidenceOutput();
    bool failed = false;
    if (out != stdout) {
        manifest(out);
        failed = ferror(out) || fflush(out) != 0;
    }
    fflush(stdout);
    pthread_mutex_unlock(&evidenceLock);
    if (failed)
        Shell_refuse("LOKMA_EVIDENCE: write failed");
}

_Noreturn static void standInDied(const char *before, const char *name, uint32_t what, uint8_t detail)
{
    fflush(stdout);
    fprintf(stderr, "stand-in: %s%s has no body in this unit: the run proves nothing\n", before, name);
    Evidence_note(NULL, Evidence_StandIn, what, 0, detail, NULL, 0);
    Evidence_flush();
    _exit(SHELL_STAND_IN_EXIT);
}

_Noreturn void Shell_standInDied(int operation) { standInDied("operation", jitOperations[operation].name, (uint32_t)operation, 0); }
_Noreturn void Shell_dollarVMStandInDied(const char *name, int number) { standInDied("$vm.", name, (uint32_t)number, 1); }

#define LOKMA_ONE(name, what) #name,
const char *const Shell_dollarVMNames[] = { DOLLAR_VM(LOKMA_ONE) };
#undef LOKMA_ONE
const int Shell_dollarVMCount = (int)(sizeof(Shell_dollarVMNames) / sizeof(*Shell_dollarVMNames));

static pthread_mutex_t agentLock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t agentState[2];
static FuzzerAgentKeyFunction *keyFunction;
typedef struct Prediction { char *key; uint64_t value; } Prediction;
static Prediction *predictions;
static size_t predictionCount;
static FILE *predictionFile;

static void reseedAgent(void)
{
    pthread_mutex_lock(&agentLock);
    agentState[0] = mix(fuzzSeed);
    agentState[1] = mix(agentState[0]);
    pthread_mutex_unlock(&agentLock);
}

void FuzzerAgent_setKeyFunction(FuzzerAgentKeyFunction *function)
{
    pthread_mutex_lock(&agentLock);
    keyFunction = function;
    pthread_mutex_unlock(&agentLock);
}

void FuzzerAgent_select(FuzzerAgentKind kind, const char *path)
{
    if ((unsigned)kind > Agent_WritesFile)
        Shell_refuse("no such agent: %u", (unsigned)kind);
    Prediction *loaded = NULL;
    size_t loadedCount = 0, loadedCapacity = 0;
    FILE *newFile = NULL;
    pthread_mutex_lock(&agentLock);
    if (kind == Agent_FromFile || kind == Agent_WritesFile) {
        if (!path || !*path)
            Shell_refuse("agent %s needs a path", agentNames[kind]);
        FILE *file = fopen(path, kind == Agent_FromFile ? "r" : "w");
        if (!file)
            Shell_refuse("agent: %s cannot be opened", path);
        if (kind == Agent_WritesFile)
            newFile = file;
        else {
            char line[4096];
            while (fgets(line, sizeof(line), file)) {
                line[strcspn(line, "\r\n")] = 0;
                if (!*line)
                    continue;
                char *colon = strrchr(line, ':'), *end = NULL;
                errno = 0;
                uint64_t value = colon && isxdigit((unsigned char)colon[1]) ? strtoull(colon + 1, &end, 16) : 0;
                if (!colon || !isxdigit((unsigned char)colon[1]) || errno == ERANGE || *end) {
                    fclose(file);
                    Shell_refuse("agent: %s has a line that is not text:hexadecimal: %s", path, line);
                }
                *colon = 0;
                loaded = grown(loaded, loadedCount, &loadedCapacity, sizeof(*loaded));
                loaded[loadedCount++] = (Prediction){ copy(line), value };
            }
            bool readFailed = ferror(file) != 0;
            fclose(file);
            if (readFailed)
                Shell_refuse("agent: %s cannot be read", path);
        }
    }
    Prediction *oldPredictions = predictions;
    size_t oldCount = predictionCount;
    FILE *oldFile = predictionFile;
    predictions = loaded;
    predictionCount = loadedCount;
    predictionFile = newFile;
    agent = kind;
    agentState[0] = mix(fuzzSeed);
    agentState[1] = mix(agentState[0]);
    pthread_mutex_unlock(&agentLock);
    for (size_t i = 0; i < oldCount; i++)
        free(oldPredictions[i].key);
    free(oldPredictions);
    if (oldFile)
        fclose(oldFile);
}

static uint32_t randomBits(void)
{
    uint64_t x = agentState[0], y = agentState[1];
    agentState[0] = y;
    x ^= x << 23;
    x ^= x >> 17;
    x ^= y ^ (y >> 26);
    agentState[1] = x;
    return (uint32_t)((x + y) >> 32);
}

static uint32_t randomBelow(uint32_t limit)
{
    return (uint32_t)(((uint64_t)randomBits() * limit) >> 32);
}

static uint64_t takeOne(SpeculatedType *list, uint32_t *count)
{
    uint32_t i = randomBelow(*count);
    SpeculatedType taken = list[i];
    memmove(&list[i], &list[i + 1], (*count - i - 1) * sizeof(*list));
    (*count)--;
    return taken;
}

uint64_t FuzzerAgent_getPrediction(VM *vm, CodeBlock *code, uint32_t bytecodeIndex, uint64_t original)
{
    static const SpeculatedType numbers[] = { SpecBoolInt32, SpecNonBoolInt32, SpecNonIntAsDouble, SpecAnyIntAsDouble, SpecDoublePureNaN };
    SpeculatedType list[5];
    uint32_t count = 0;
    uint64_t result = original;
    pthread_mutex_lock(&agentLock);
    bool isNumber = original && !(original & ~(uint64_t)SpecBytecodeNumber);
    switch (agent) {
    case Agent_None:
        break;
    case Agent_Randomizing: {
        uint64_t high = randomBits(), low = randomBits();
        result = (high << 32 | low) & SpecFullTop;
        break;
    }
    case Agent_DoublePrediction:
        if (isNumber)
            result = SpecBytecodeDouble;
        break;
    case Agent_WideningNumberPrediction: {
        if (!isNumber || original == SpecBytecodeNumber)
            break;
        for (int i = 0; i < 5; i++) {
            if (!(numbers[i] & original))
                list[count++] = numbers[i];
        }
        uint32_t add = randomBelow(count + 1);
        for (uint32_t i = 0; i < add; i++)
            result |= takeOne(list, &count);
        break;
    }
    case Agent_NarrowingNumberPrediction: {
        if (!isNumber)
            break;
        for (int i = 0; i < 5; i++) {
            if (numbers[i] & original)
                list[count++] = numbers[i];
        }
        uint32_t keep = randomBelow(count) + 1;
        if (keep == count)
            break;
        result = SpecNone;
        for (uint32_t i = 0; i < keep; i++)
            result |= takeOne(list, &count);
        break;
    }
    case Agent_FromFile:
    case Agent_WritesFile: {
        if (!keyFunction) {
            FuzzerAgentKind kind = agent;
            pthread_mutex_unlock(&agentLock);
            standInDied("the key function (FuzzerAgent_setKeyFunction) of the agent ", agentNames[kind], kind, 2);
        }
        char key[2048];
        keyFunction(code, bytecodeIndex, key, sizeof(key));
        if (agent == Agent_WritesFile) {
            bool failed = fprintf(predictionFile, "%s:%" PRIx64 "\n", key, original) < 0 || fflush(predictionFile) != 0;
            pthread_mutex_unlock(&agentLock);
            if (failed)
                Shell_refuse("agent: write failed");
            return result;
        }
        for (size_t i = 0; i < predictionCount; i++) {
            if (!strcmp(predictions[i].key, key)) {
                result = predictions[i].value;
                break;
            }
        }
        break;
    }
    }
    pthread_mutex_unlock(&agentLock);
    return result;
}

static FuzzerAgentKind parseAgent(const char *text, const char **pathOut)
{
    const char *colon = strchr(text, ':');
    size_t length = colon ? (size_t)(colon - text) : strlen(text);
    for (int i = 0; i <= Agent_WritesFile; i++) {
        if (strlen(agentNames[i]) == length && !strncmp(agentNames[i], text, length)) {
            const char *path = colon ? colon + 1 : NULL;
            if ((i == Agent_FromFile || i == Agent_WritesFile) && (!path || !*path))
                Shell_refuse("agent %s needs a path", agentNames[i]);
            if (pathOut)
                *pathOut = path;
            return (FuzzerAgentKind)i;
        }
    }
    Shell_refuse("no agent \"%s\"", text);
}

JITStatistics jitStatistics;

bool Test_usesInstruction(const ExecutableMemoryHandle *code, const char *mnemonic)
{
    CHECK(code && (code->start || !code->size) && mnemonic);
    const char *tool = getenv("LOKMA_LLVM_MC"), *folder = getenv("TMPDIR");
    if (!tool || !*tool)
        tool = "llvm-mc";
    char path[1024], line[512];
    int pathLen = snprintf(path, sizeof(path), "%s/instructions.XXXXXX", folder && *folder ? folder : ".");
    CHECK(pathLen > 0 && (size_t)pathLen < sizeof(path));
    int descriptor = mkstemp(path);
    CHECK(descriptor >= 0);
    FILE *file = fdopen(descriptor, "w");
    if (!file) {
        close(descriptor);
        unlink(path);
        Test_fail(__FILE__, __LINE__, "fdopen failed");
    }
    for (uint32_t i = 0; i < code->size; i++)
        fprintf(file, "0x%02x%c", code->start[i], i + 1 < code->size ? ' ' : '\n');
    bool writeFailed = ferror(file) != 0;
    if (fclose(file) != 0 || writeFailed) {
        unlink(path);
        Test_fail(__FILE__, __LINE__, "failed to write instruction bytes");
    }
#if defined(__aarch64__)
    const char *triple = "--triple=aarch64";
#else
    const char *triple = "--triple=x86_64";
#endif
    int ends[2];
    if (pipe(ends) != 0) {
        unlink(path);
        Test_fail(__FILE__, __LINE__, "pipe failed");
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    pid_t process = fork();
    if (process < 0) {
        close(ends[0]);
        close(ends[1]);
        unlink(path);
        Test_fail(__FILE__, __LINE__, "fork failed");
    }
    if (!process) {
        dup2(ends[1], 1);
        dup2(ends[1], 2);
        close(ends[0]);
        close(ends[1]);
        char *const arguments[] = { (char *)tool, "--disassemble", (char *)triple, path, NULL };
        execvp(tool, arguments);
        _exit(127);
    }
    close(ends[1]);
    FILE *out = fdopen(ends[0], "r");
    if (!out) {
        close(ends[0]);
        bool waited = Shell_wait(process, NULL);
        unlink(path);
        CHECK(waited);
        Test_fail(__FILE__, __LINE__, "fdopen failed");
    }
    bool found = false, bad = false, atStart = true;
    size_t wanted = strlen(mnemonic);
    bool prefix = wanted && mnemonic[wanted - 1] == '*';
    while (fgets(line, sizeof(line), out)) {
        bool lineStart = atStart;
        size_t lineLen = strlen(line);
        atStart = lineLen && line[lineLen - 1] == '\n';
        if (strstr(line, "warning:") || strstr(line, "error:")) {
            bad = true;
            fputs(line, stdout);
            continue;
        }
        if (!lineStart)
            continue;
        const char *start = line + strspn(line, " \t");
        size_t length = strcspn(start, " \t\r\n");
        if (!length || *start == '.')
            continue;
        if (prefix ? length >= wanted - 1 && !strncmp(start, mnemonic, wanted - 1) : length == wanted && !strncmp(start, mnemonic, wanted))
            found = true;
    }
    fclose(out);
    int status;
    bool waited = Shell_wait(process, &status);
    unlink(path);
    CHECK(waited);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || bad)
        Test_fail(__FILE__, __LINE__, "the disassembler did not read the code (LOKMA_LLVM_MC names it)");
    return found;
}

int Test_main(int argc, char **argv, void (*addAll)(void))
{
    const char *filter = NULL, *environment = getenv("LOKMA_FUZZ");
    const char *selectedAgentPath = NULL;
    FuzzerAgentKind selectedAgent = Agent_None;
    bool agentRequested = false;
    bool list = false;
    Options_initialize();
    if (environment)
        Fuzz_configure(environment);
    for (int i = 1; i < argc; i++) {
        const char *word = argv[i];
        if (!strcmp(word, "-O0") || !strcmp(word, "-O1") || !strcmp(word, "-O2"))
            optLevel = word[2] - '0';
        else if (!strcmp(word, "--list"))
            list = true;
        else if (!strncmp(word, "--fuzz=", 7))
            Fuzz_configure(word + 7);
        else if (!strncmp(word, "--agent=", 8)) {
            selectedAgent = parseAgent(word + 8, &selectedAgentPath);
            agentRequested = true;
        } else if (!strncmp(word, "--", 2) && strchr(word, '=')) {
            char *name = copy(word + 2), *value = strchr(name, '=');
            *value++ = 0;
            if (!Options_setOption(name, value))
                Shell_refuse("no option \"%s\" with the value \"%s\" in this build", name, value);
            free(name);
        } else if (word[0] == '-')
            Shell_refuse("no switch \"%s\"", word);
        else if (filter)
            Shell_refuse("one filter only");
        else
            filter = word;
    }
    addAll();
    size_t kept = 0;
    for (size_t i = 0; i < testCount; i++) {
        if (!filter || strstr(tests[i].name, filter))
            tests[kept++] = tests[i];
        else
            free(tests[i].name);
    }
    testCount = kept;
    if (!testCount)
        Shell_refuse("no test matches: nothing was tried");
    if (list) {
        for (size_t i = 0; i < testCount; i++) {
            puts(tests[i].name);
            free(tests[i].name);
        }
        free(tests);
        tests = NULL;
        testCount = testCapacity = 0;
        return 0;
    }
    const char *asked = getenv("TEST_THREADS");
    long processors = sysconf(_SC_NPROCESSORS_ONLN);
    if (asked && *asked) {
        uint64_t parsed = number(asked, "TEST_THREADS");
        threadCount = parsed > 64 ? 64 : (unsigned)parsed;
    } else
        threadCount = processors < 1 ? 1 : processors < 4 ? (unsigned)processors : 4;
    if (agentRequested)
        FuzzerAgent_select(selectedAgent, selectedAgentPath);
    if (!threadCount || filter || fuzzAsked || agent != Agent_None)
        threadCount = 1;
    if (threadCount > testCount)
        threadCount = (unsigned)testCount;
    Evidence_printManifest(NULL);
    watchForDeath();
    if (threadCount == 1)
        work(NULL);
    else {
        pthread_t threads[64];
        if (threadCount > 64)
            threadCount = 64;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 8 << 20);
        atomic_store(&runningInParallel, true);
        for (unsigned t = 0; t < threadCount; t++) {
            if (pthread_create(&threads[t], &attributes, work, NULL))
                Shell_refuse("no thread");
        }
        for (unsigned t = 0; t < threadCount; t++)
            pthread_join(threads[t], NULL);
        atomic_store(&runningInParallel, false);
        pthread_attr_destroy(&attributes);
    }
    Evidence_flush();
    uint32_t failed = atomic_load(&failures);
    printf("%zu tests, %" PRIu32 " failed\n", testCount, failed);
    fflush(stdout);
    for (size_t i = 0; i < testCount; i++)
        free(tests[i].name);
    free(tests);
    tests = NULL;
    testCount = testCapacity = 0;
    return failed ? 1 : 0;
}
