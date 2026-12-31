/// The first programs on the new core: `engine vm`, `engine realm`, `engine runtime`, `engine context`, `engine <script>`, `engine bare|library|whole <script>`, and
/// `engine batch <realm> <file>` for a whole list of programs, each in a process of its own that begins with the realm of the first one; `engine test262 whole <file>` the same for rows of test262.py. A door that nobody has written says its name and ends with 70.
#include "VM.h"
#include "JSGlobalObject.h"
#include "options.h"
#include "Interpreter.h"
#include "doors.h"
#include "ExecutableAllocator.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

__attribute__((weak)) void __sanitizer_print_stack_trace(void);
/// WHERE=1 shows who asked.
void DFGGate_leave(const char *kind, const char *what, int line);
_Noreturn void core_door(const char *name)
{
    if (getenv("WHERE") && __sanitizer_print_stack_trace)
        __sanitizer_print_stack_trace();
    fprintf(stderr, "no body yet: %s\n", name);
    fflush(NULL);
    _Exit(70);
}
_Noreturn void StandIn_stop(const char *name) { core_door(name); }

/// EVERY=n: a collection in front of every n-th birth, from the birth of the realm on. mend.py puts the call into LocalAllocator_allocate(). Every fourth one is full.
static uint32_t collectEvery, birthsUntilCollection, births, deferred, collections;
bool Heap_worldIsStopped(VM *vm);
/// EVERY=n in front of every n-th birth. ENDS=1: a birth in a deferral asks for a collection too, which comes when the deferral ends, as in a program.
void beforeBirth(VM *vm)
{
    if (isCompilationThread()) {
        fprintf(stderr, "A BIRTH ON A COMPILER THREAD\n");
        abort();
    }
    void DFGGate_serveCollections(VM *vm);
    if (!Heap_isDeferred(vm))
        DFGGate_serveCollections(vm);
    bool DFGGate_isCompiling(void);
    if (DFGGate_isCompiling())
        core_door("a birth while a compiler works");
    births++;
    if (!collectEvery)
        return;
    if (Heap_isDeferred(vm)) {
        deferred++;
        if (birthsUntilCollection)
            birthsUntilCollection--;
        else if (getenv("ENDS") && !Heap_worldIsStopped(vm)) {
            birthsUntilCollection = collectEvery - 1;
            collections++;
            Heap_collectNow(vm, CollectionScope_Eden);
        }
        return;
    }
    if (birthsUntilCollection) {
        birthsUntilCollection--;
        return;
    }
    birthsUntilCollection = collectEvery - 1;
    uint32_t every = collectEvery;
    collectEvery = 0;
    Heap_collectNow(vm, ++collections % 4 ? CollectionScope_Eden : CollectionScope_Full);
    collectEvery = every;
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "main.c:%d: %s\n", __LINE__, #x); exit(1); } } while (0)
/// Two things that no program shows yet: a callee holds its scope, and a value thrown from C goes over to the runtime.
static __attribute__((noinline)) JSCell *freshObject(JSContext *ctx, JSCallee **callee)
{
    JSValue object = JS_NewObject(ctx);
    if (callee) {
        *callee = JSCallee_create(JS_GetRuntime(ctx), ctx, (JSScope *)(void *)JSValue_asCell(object));
        Heap_protectCell(JS_GetRuntime(ctx), &(*callee)->object.cell);
        JS_FreeValue(ctx, object);
    } else {
        JS_Throw(ctx, object);
        JS_FreeValue(ctx, JS_GetException(ctx));
        VM_fields(JS_GetRuntime(ctx))->lastException = NULL;
    }
    return JSValue_asCell(object);
}
static __attribute__((noinline, no_sanitize("address"))) void wipeStack(void)
{
    volatile char rubbish[65536];
    for (size_t i = 0; i < sizeof rubbish; i++)
        rubbish[i] = 0;
}
static void checkEdges(JSContext *ctx)
{
    enum { count = 200 };
    static uintptr_t held[count], thrown[count];
    static JSCallee *callees[count];
    VM *vm = JS_GetRuntime(ctx);
    for (int i = 0; i < count; i++) {
        held[i] = ~(uintptr_t)freshObject(ctx, &callees[i]);
        thrown[i] = ~(uintptr_t)freshObject(ctx, NULL);
    }
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    int living = 0;
    for (int i = 0; i < count; i++) {
        CHECK(Heap_isMarked((void *)~held[i]));
        living += Heap_isMarked((void *)~thrown[i]);
        Heap_unprotectCell(vm, &callees[i]->object.cell);
    }
    CHECK(living < count / 10);
    puts("edges hold");
}

/// `library`: the steps of JS_NewContext() without those that make an object with destroy(), until errors are cells of the new core.
static JSContext *newRealm(JSRuntime *rt, const char *kind)
{
    if (!strcmp(kind, "whole"))
        return JS_NewContext(rt);
    JSContext *ctx = JS_NewContextRaw(rt);
    if (!strcmp(kind, "library")) {
        CHECK(!JS_AddIntrinsicBaseObjects(ctx) && !JS_AddIntrinsicDate(ctx) && !JS_AddIntrinsicEval(ctx) && !JS_AddIntrinsicRegExp(ctx) && !JS_AddIntrinsicJSON(ctx) && !JS_AddIntrinsicProxy(ctx));
        CHECK(!JS_AddIntrinsicMapSet(ctx) && !JS_AddIntrinsicTypedArrays(ctx) && !JS_AddIntrinsicPromise(ctx) && !JS_AddIntrinsicWeakRef(ctx) && !JS_AddPerformance(ctx));
        JSGlobalObject_readyScopes(ctx);
        JSGlobalObject_readyTypedArrays(ctx);
        JSGlobalObject_finishCreation(ctx);
        return ctx;
    }
    CHECK(!strcmp(kind, "bare"));
    JS_AddIntrinsicEval(ctx);
    static const JSClassID functions[] = { JS_CLASS_GENERATOR_FUNCTION, JS_CLASS_ASYNC_FUNCTION, JS_CLASS_ASYNC_GENERATOR_FUNCTION }, objects[] = { JS_CLASS_GENERATOR, JS_CLASS_ASYNC_GENERATOR };
    for (int i = 0; i < 3; i++)
        JS_SetClassProto(ctx, functions[i], JS_GetClassProto(ctx, JS_CLASS_BYTECODE_FUNCTION));
    for (int i = 0; i < 2; i++)
        JS_SetClassProto(ctx, objects[i], JS_GetClassProto(ctx, JS_CLASS_OBJECT));
    JSGlobalObject_readyScopes(ctx);
    return ctx;
}

/// The value of the script as a text, or what it left in the global `out` when its jobs are done. "throws ..." for an exception.
static void runProgram(JSContext *ctx, const char *source, size_t length, FILE *to)
{
    JSValue v = JS_Eval(ctx, source, length, "first.js", JS_EVAL_TYPE_GLOBAL);
    const bool isThrown = v == JS_EXCEPTION;
    JSValue thrown = isThrown ? JS_GetException(ctx) : JS_UNDEFINED;
    JSContext *whose;
    if (JS_IsJobPending(JS_GetRuntime(ctx)))
        while (JS_ExecutePendingJob(JS_GetRuntime(ctx), &whose))
            ;
    if (!isThrown) {
        JSValue global = JS_GetGlobalObject(ctx), out = JS_GetPropertyStr(ctx, global, "out");
        JS_FreeValue(ctx, global);
        if (out != JS_UNDEFINED && out != JS_EXCEPTION) {
            JS_FreeValue(ctx, v);
            v = out;
        }
    }
    if (v == JS_EXCEPTION) {
        fputs("throws ", to);
        v = isThrown ? thrown : JS_GetException(ctx);
    }
    const char *text = JS_ToCString(ctx, v);
    for (const char *c = text ? text : "no text"; *c; c++)
        fputs(*c == '\n' ? "\\n" : *c == '\t' ? "\\t" : (char[2]) { *c }, to);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, v);
}

/// For programs.sh, which refuses a run with EVERY that did not collect.
void Baseline_say(FILE *to), CacheJudge_say(void), CacheJudge_register(void);
static void sayCollections(void)
{
    CacheJudge_say();
    if (getenv("SAY")) {
        FILE *say = fopen(getenv("SAY"), "a");
        Baseline_say(say);
        fclose(say);
    }
    if (getenv("EVERY"))
        fprintf(stderr, "%u births, %u collections in front of them, %u births in a deferral\n", births, collections, deferred);
}

typedef struct Child { pid_t pid; int number; FILE *answer, *errors; } Child;
static uint32_t birthsBefore, collectionsBefore;
static uint64_t birthsOfAll, collectionsOfAll;
static void judge(Child *c, int status)
{
    char line[4096], answer[65536];
    size_t length = pread(fileno(c->answer), answer, sizeof answer - 1, 0);
    answer[length] = 0;
    char first[400] = "", *door = NULL;
    uint32_t born, collected;
    rewind(c->errors);
    while (fgets(line, sizeof line, c->errors)) {
        line[strcspn(line, "\n")] = 0;
        if (sscanf(line, "%u births, %u collections", &born, &collected) == 2)
            birthsOfAll += born - birthsBefore, collectionsOfAll += collected - collectionsBefore;
        if ((door = strstr(line, "no body yet: "))) {
            snprintf(first, sizeof first, "%s", door + strlen("no body yet: "));
            break;
        }
        if (!*first && (strstr(line, "ERROR") || strstr(line, "ssert") || strstr(line, "ASSERT") || strstr(line, "error:") || strstr(line, "heap:")))
            snprintf(first, sizeof first, "%s", line);
    }
    if (WIFEXITED(status) && !WEXITSTATUS(status))
        printf("%d\tran\t%s\n", c->number, answer);
    else if (WIFEXITED(status) && WEXITSTATUS(status) == 70)
        printf("%d\tdoor\t%s\n", c->number, first);
    else if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM)
        printf("%d\tslow\tno end\n", c->number);
    else
        printf("%d\tcrash\t%s %d %s\n", c->number, WIFSIGNALED(status) ? "signal" : "exit", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status), first);
    fclose(c->answer);
    fclose(c->errors);
    c->pid = 0;
}
static char *readFile(const char *path, size_t *length)
{
    FILE *f = fopen(path, "r");
    char *text = NULL;
    size_t room = 0;
    CHECK(f);
    ssize_t read = getdelim(&text, &room, -1, f);
    fclose(f);
    *length = read < 0 ? 0 : (size_t)read;
    if (read < 0 && text)
        *text = 0;
    return text;
}
typedef void RunLine(JSContext *ctx, const char *file, char *line, FILE *to);
/// A program; one that begins with '@' names a file beside the list.
static void runProgramLine(JSContext *ctx, const char *file, char *line, FILE *to)
{
    if (*line != '@') {
        runProgram(ctx, line, strlen(line), to);
        return;
    }
    char path[4096];
    const char *slash = strrchr(file, '/');
    snprintf(path, sizeof path, "%.*s%s", slash ? (int)(slash + 1 - file) : 0, file, line + 1);
    size_t length;
    char *source = readFile(path, &length);
    runProgram(ctx, source, length, to);
    free(source);
}
#include "test262.c"
/// Two beside each other, one for each line of the file.
static int runBatch(JSContext *ctx, const char *file, RunLine *run)
{
    enum { beside = 2 };
    Child children[beside] = { 0 };
    char *line = NULL;
    size_t size = 0;
    int number = 0, living = 0, status;
    unsigned seconds = getenv("SECONDS_EACH") ? (unsigned)atoi(getenv("SECONDS_EACH")) : 10;
    FILE *list = fopen(file, "r");
    CHECK(list);
    for (bool more = true;;) {
        if (!more || living == beside) {
            if (!living)
                break;
            pid_t ended = wait(&status);
            for (int i = 0; i < beside; i++)
                if (children[i].pid == ended)
                    judge(&children[i], status);
            living--;
            continue;
        }
        if (getline(&line, &size, list) < 0) {
            more = false;
            continue;
        }
        Child *c = children[0].pid ? &children[1] : &children[0];
        *c = (Child){ .number = ++number, .answer = tmpfile(), .errors = tmpfile() };
        CHECK(c->answer && c->errors);
        fflush(NULL);
        birthsBefore = births, collectionsBefore = collections;
        c->pid = fork();
        CHECK(c->pid >= 0);
        if (c->pid) {
            living++;
            continue;
        }
        alarm(seconds);
        char text[12];
        snprintf(text, sizeof text, "%u", (unsigned)number);
        setenv("PROGRAM", text, 1);
        dup2(fileno(c->errors), 2);
        line[strcspn(line, "\n")] = 0;
        run(ctx, file, line, c->answer);
        fflush(c->answer);
        free(line);
        fclose(list);
        JSRuntime *rt = JS_GetRuntime(ctx);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        return 0;
    }
    free(line);
    fclose(list);
    printf("0\tcounted\t%u births and %u collections of the realm, %llu births and %llu collections of the programs that ended\n", births, collections, (unsigned long long)birthsOfAll, (unsigned long long)collectionsOfAll);
    return 1;
}

/// Nothing set: the interpreter alone. BASELINE=0: every function is compiled at its first call, on the thread of the program; BASELINE=n: when its counter says n.
/// REGEXP_CODE=1: machine code for regular expressions, also with the interpreter alone. TIERUP=1: JavaScriptCore's thresholds, plans on threads of their own, running loops go on in machine code. No tier above Baseline.
static void chooseTiers(void)
{
    Options_initialize();
    const char *baseline = getenv("BASELINE");
    Options.useJIT = Options.useBaselineJIT = baseline || getenv("TIERUP");
    Options.useJIT |= getenv("REGEXP_CODE") != NULL;
    Options.useDFGJIT = Options.useFTLJIT = false;
    Options.useConcurrentJIT = !baseline;
    Options.useFTLJIT = getenv("FTL");
    if (getenv("FTL")) {
        Options.thresholdForFTLOptimizeAfterWarmUp = Options.thresholdForFTLOptimizeSoon = atoi(getenv("FTL"));
        Options.dumpDFGFTLGraphAtEachPhase = getenv("DUMPFTL");
        Options.dumpAirGraphAtEachPhase = getenv("DUMPAIR");
        if (getenv("B3LEVEL"))
            Options.defaultB3OptLevel = (unsigned)atoi(getenv("B3LEVEL"));
    }
    if (getenv("DFG")) {
        Options.useDFGJIT = true;
        Options.useConcurrentJIT = getenv("THREADS");
        if (strcmp(getenv("DFG"), "own"))
            Options.thresholdForOptimizeAfterWarmUp = Options.thresholdForOptimizeSoon = Options.thresholdForOptimizeAfterLongWarmUp = atoi(getenv("DFG"));
        Options.validateGraph = getenv("VALIDATE"), Options.validateGraphAtEachPhase = getenv("VALIDATE");
        Options.dumpDFGGraphAtEachPhase = getenv("DUMP");
    }
    if (baseline)
        Options.thresholdForJITAfterWarmUp = Options.thresholdForJITSoon = atoi(baseline);
}

/// `engine realms <n>`: how many structures are marked with one realm, and when n others have come and gone. A realm that never dies keeps some hundred of them.
static uint32_t structures;
static void countStructure(VM *vm, Structure *s) { (void)vm, (void)s, structures++; }
static uint32_t structuresNow(VM *vm)
{
    Heap_collectNow(vm, CollectionScope_Full);
    structures = 0;
    Heap_forEachMarkedStructure(vm, countStructure);
    return structures;
}
static int runRealms(int count)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    CHECK(ctx);
    uint32_t before = structuresNow(rt);
    for (int i = 0; i < count; i++) {
        JSContext *other = JS_NewContext(rt);
        CHECK(other);
        JS_FreeValue(other, JS_Eval(other, "[1,2].map(x=>x+1).join()+/a/.test('a')", 38, "realm.js", JS_EVAL_TYPE_GLOBAL));
        JS_FreeContext(other);
    }
    printf("%u structures with one realm, %u when %d others have gone\n", before, structuresNow(rt), count);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return 0;
}

#include "memory.c"

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "";
    if (!strcmp(what, "realms"))
        return chooseTiers(), runRealms(argc > 2 ? atoi(argv[2]) : 10);
    if (!strcmp(what, "vm") || !strcmp(what, "realm")) {
        VM *vm = VM_create(HeapType_Small);
        if (*what == 'r')
            JSGlobalObject_create(vm);
        VM_destroy(vm);
        puts("born and ended");
        return 0;
    }
    chooseTiers();
    if (getenv("EVERY"))
        CacheJudge_register();
    if (getenv("EVERY"))
        Options.scribbleFreeCells = Options.verifyGC = Options.verifyHeap = true;
    JSRuntime *rt = JS_NewRuntime();
    collectEvery = getenv("EVERY") ? (uint32_t)atoi(getenv("EVERY")) : 0;
    if (!strcmp(what, "runtime")) {
        JS_FreeRuntime(rt);
        puts("born and ended");
        return 0;
    }
    if (!strcmp(what, "memory") && argc > 2)
        _Exit(Memory_run(newRealm(rt, "whole"), argc - 2, argv + 2));
    bool isSuite = !strcmp(what, "test262") && argc > 3, isBatch = isSuite || !strcmp(what, "batch") && argc > 3;
    if (isBatch)
        argc--, argv++, what = argv[1];
    bool isNamed = !strcmp(what, "bare") || !strcmp(what, "library") || !strcmp(what, "whole");
    JSContext *ctx = newRealm(rt, isNamed ? what : "whole");
    if (isNamed)
        what = argc > 2 ? argv[2] : "context";
    if (isSuite)
        Test262_begin(ctx);
    else if (isBatch && !strcmp(argv[1], "whole")) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue runScript = JS_NewCFunction(ctx, Test262_evalScript, "runScript", 1);
        CHECK(!JS_IsException(runScript));
        CHECK(JS_DefinePropertyValueStr(ctx, global, "runScript", runScript, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) > 0);
        JS_FreeValue(ctx, global);
    }
    if (isBatch) {
        if (!runBatch(ctx, what, isSuite ? Test262_run : runProgramLine)) {
            sayCollections();
            return 0;
        }
        what = "context";
    }
    if (!strcmp(what, "edges"))
        checkEdges(ctx);
    else if (!strcmp(what, "context")) {
        if (!isBatch)
            puts("born and ended");
    }
    else {
        char *fromFile = NULL;
        size_t room = 0;
        FILE *f = *what == '@' ? fopen(what + 1, "r") : NULL;
        if (f) {
            CHECK(getdelim(&fromFile, &room, -1, f) > 0);
            fclose(f);
            what = fromFile;
        }
        runProgram(ctx, what, strlen(what), stdout);
        free(fromFile);
        putchar('\n');
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    sayCollections();
    return 0;
}
