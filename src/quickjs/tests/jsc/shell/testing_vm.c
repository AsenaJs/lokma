//! The half of the shell with an engine: a VM of each test, `$vm`, collections at each birth (MODES=stress).
#include "today.h"

#include "private.h"
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
static const char *self;

static bool hasPrefix(const char *entry, const char *name, size_t len)
{
    return !strncmp(entry, name, len) && entry[len] == '=';
}

static char **buildEnv(const char *extra)
{
    const char *eq = extra ? strchr(extra, '=') : NULL;
    size_t extraLen = eq ? (size_t)(eq - extra) : 0;
    size_t count = 0;
    for (char **e = environ; e && *e; e++)
        count++;
    char **envp = malloc((count + 3) * sizeof(*envp));
    CHECK(envp);
    size_t out = 0;
    for (char **e = environ; e && *e; e++) {
        if (hasPrefix(*e, "LOKMA_EVIDENCE", 14) || hasPrefix(*e, "LOKMA_FUZZ", 10))
            continue;
        if (extraLen && hasPrefix(*e, extra, extraLen))
            continue;
        envp[out++] = *e;
    }
    if (extra)
        envp[out++] = (char *)extra;
    envp[out] = NULL;
    return envp;
}

static int64_t answer(JSContext *ctx, const char *source)
{
    JSValue value = JS_Eval(ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(value));
    int64_t result = -1;
    CHECK(!JS_ToInt64(ctx, &result, value));
    JS_FreeValue(ctx, value);
    return result;
}

static JSContext *world(void)
{
    JSContext *ctx = JS_NewContext(Test_newVM());
    CHECK(ctx);
    Test_installDollarVM(ctx);
    return ctx;
}

static void everyTestHasItsVM(void *a, void *b)
{
    static char marker;
    JSContext *ctx = world();
    JSRuntime *runtime = JS_GetRuntime(ctx);
    CHECK(!JS_GetRuntimeOpaque(runtime));
    JS_SetRuntimeOpaque(runtime, &marker);
    CHECK(answer(ctx, "globalThis.x = (globalThis.x || 0) + 1; let t = 0; for (const n of [1, 2, 3].map(n => ({ n }))) t += n.n; t * 10 + x") == 61);
    JS_FreeContext(ctx);
}

static JSValue nine(JSContext *ctx, JSValueConst thisValue, int argc, JSValueConst *argv) { return JS_NewInt32(ctx, 9 + argc); }

static void dollarVMAnswers(void *a, void *b)
{
    JSContext *ctx = world();
    CHECK(answer(ctx, "Object.keys($vm).length") == 23);
    CHECK(answer(ctx, "$vm.dfgTrue() === false && $vm.ftlTrue() === false && $vm.fuzzCounts().OSRExit === 0 && Object.keys($vm.fuzzCounts()).length === 8 ? 1 : 0") == 1);
    CHECK(answer(ctx, "(() => { let w; (() => { const a = {}, b = { a }; a.b = b; w = new WeakRef(a) })(); globalThis.w = w; return 1 })()") == 1);
    CHECK(answer(ctx, "$vm.gc(); w.deref() === undefined ? 1 : 0") == 1);
    CHECK(answer(ctx, "$vm.jitType(1, 2)") == 11);
    JS_FreeContext(ctx);
}

static int runChild(const char *extraEnv, const char *const *args, char *buf, size_t bufSize)
{
    int ends[2];
    CHECK(!pipe(ends));
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    char **envp = buildEnv(extraEnv);
    fflush(stdout);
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
        execve(self, (char *const *)args, envp);
        _exit(99);
    }
    free(envp);
    close(ends[1]);
    size_t used = 0;
    ssize_t got;
    char drain[512];
    while ((got = read(ends[0], buf && used + 1 < bufSize ? buf + used : drain, buf && used + 1 < bufSize ? bufSize - used - 1 : sizeof(drain))) > 0
        || (got < 0 && errno == EINTR)) {
        if (got > 0 && buf && used + 1 < bufSize)
            used += (size_t)got;
    }
    if (buf && bufSize)
        buf[used] = 0;
    close(ends[0]);
    int status = 0;
    CHECK(Shell_wait(process, &status));
    CHECK(WIFEXITED(status));
    return WEXITSTATUS(status);
}

static void ends(const char *source, int code)
{
    const char *args[] = { self, "--planted-eval", source, NULL };
    CHECK(runChild(NULL, args, NULL, 0) == code);
}

static void dollarVMStandsInAndStops(void *a, void *b)
{
    ends("$vm.gc(), 1", 0);
    ends("$vm.isRope('a'), 1", 70);
    ends("$vm.edenGC(), 1", 70);
}

static void evidenceIsNotContaminated(void *a, void *b)
{
    char path[PATH_MAX], env[PATH_MAX + 32];
    Shell_temporaryFile(path, sizeof(path));
    snprintf(env, sizeof(env), "LOKMA_EVIDENCE=%s", path);
    const char *args[] = { self, "dollarVMStandsInAndStops", NULL };
    CHECK(runChild(env, args, NULL, 0) == 0);
    FILE *file = fopen(path, "r");
    CHECK(file);
    char line[2048];
    int manifests = 0, standIns = 0;
    while (fgets(line, sizeof(line), file)) {
        if (!strncmp(line, "{\"manifest\":", 12))
            manifests++;
        if (strstr(line, "\"StandIn\""))
            standIns++;
    }
    fclose(file);
    unlink(path);
    CHECK(manifests == 1 && standIns == 0);
}

static void failedVMTestContinues(void *a, void *b)
{
    char said[4096];
    const char *args[] = { self, "--planted-fail", NULL };
    CHECK(runChild(NULL, args, said, sizeof(said)) == 1);
#if __has_feature(thread_sanitizer)
    CHECK(strstr(said, "FAIL plantedFailWithVM:") && !strstr(said, "tests,"));
#else
    CHECK(strstr(said, "FAIL plantedFailWithVM:") && strstr(said, "2 tests, 1 failed"));
#endif
}

static void dollarVMIsGuardedInParallel(void *a, void *b)
{
    char said[4096];
    const char *args[] = { self, "--planted-parallel", NULL };
    CHECK(runChild("TEST_THREADS=2", args, said, sizeof(said)) == 1);
    CHECK(strstr(said, "functions are of the whole process"));
}

static void plantedFailWithVM(void *a, void *b)
{
    JSContext *ctx = world();
    CHECK(ctx && 0);
}

static void plantedPassAfterVMFail(void *a, void *b)
{
    everyTestHasItsVM(a, b);
}

static void plantedSetDollarVM(void *a, void *b)
{
    Test_setDollarVM("jitType", nine);
}

static void addPlantedFail(void)
{
    Test_add("plantedFailWithVM", plantedFailWithVM, NULL, NULL);
    Test_add("plantedPassAfterVMFail", plantedPassAfterVMFail, NULL, NULL);
}

static void addPlantedParallel(void)
{
    Test_add("parallel one", plantedSetDollarVM, NULL, NULL);
    Test_add("parallel two", plantedSetDollarVM, NULL, NULL);
}

static void addAll(void)
{
    Test_add("a VM of its own, 1", everyTestHasItsVM, NULL, NULL);
    Test_add("a VM of its own, 2", everyTestHasItsVM, NULL, NULL);
    Test_add("dollarVMAnswers", dollarVMAnswers, NULL, NULL);
    Test_add("dollarVMStandsInAndStops", dollarVMStandsInAndStops, NULL, NULL);
    Test_add("evidenceIsNotContaminated", evidenceIsNotContaminated, NULL, NULL);
    Test_add("failedVMTestContinues", failedVMTestContinues, NULL, NULL);
    Test_add("dollarVMIsGuardedInParallel", dollarVMIsGuardedInParallel, NULL, NULL);
    Test_setDollarVM("jitType", nine);
}

int main(int argc, char **argv)
{
    self = Shell_executable(argv[0]);
    if (argc >= 3 && !strcmp(argv[1], "--planted-eval")) {
        JSContext *ctx = world();
        JSRuntime *rt = JS_GetRuntime(ctx);
        answer(ctx, argv[2]);
        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);
        return 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "--planted-fail")) {
        setenv("TEST_THREADS", "1", 1);
        char *words[] = { argv[0], NULL };
        return Test_main(1, words, addPlantedFail);
    }
    if (argc >= 2 && !strcmp(argv[1], "--planted-parallel")) {
        char *words[] = { argv[0], NULL };
        return Test_main(1, words, addPlantedParallel);
    }
    setenv("TEST_THREADS", "1", 1);
    return Test_main(argc, argv, addAll);
}
