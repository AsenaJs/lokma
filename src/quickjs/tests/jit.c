#include "harness.h"

#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char programs[] = {
#embed "jit/random.js"
    , 0
};

/// A build that is not optimized gets fewer, so that `run.sh --quick` stays quick.
#ifdef __OPTIMIZE__
enum { PROGRAMS = 150 };
#else
enum { PROGRAMS = 25 };
#endif
enum { NEVER = 0 };

/// Translates what is made from now on after so many calls.
static void translate_after(uint32_t calls)
{
    t2_enabled = calls != NEVER;
    t2_calls_before = calls == NEVER ? 1 : calls;
}

/// What random.js prints, in a realm of its own, or NULL.
static char *seen_by(uint32_t calls, uint32_t first, int count)
{
    char arguments[200];
    char *seen = NULL;
    translate_after(calls);
    JSContext *realm = JS_NewContext(rt);
    snprintf(arguments, sizeof(arguments),
             "globalThis.lines = []; globalThis.process = { argv: ['', '', '%u', '%d'], env: {} };"
             "globalThis.console = { log: (...words) => { lines.push(words.join(' ')); } };",
             first, count);
    JSValue made = JS_Eval(realm, arguments, strlen(arguments), "before.js", JS_EVAL_TYPE_GLOBAL);
    JS_FreeValue(realm, made);
    JSValue ran = JS_Eval(realm, programs, sizeof(programs) - 1, "random.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(ran)) {
        JSValue error = JS_GetException(realm);
        const char *text = JS_ToCString(realm, error);
        printf("     random.js threw %s\n", text ? text : "?");
        JS_FreeCString(realm, text);
        JS_FreeValue(realm, error);
    } else {
        JSValue lines = JS_Eval(realm, "lines.join('\\n')", strlen("lines.join('\\n')"), "after.js", JS_EVAL_TYPE_GLOBAL);
        const char *text = JS_ToCString(realm, lines);
        seen = text ? strdup(text) : NULL;
        JS_FreeCString(realm, text);
        JS_FreeValue(realm, lines);
    }
    JS_FreeValue(realm, ran);
    JS_FreeContext(realm);
    JS_RunGC(rt);
    return seen;
}

/// The first line that differs. `random.js <number> 1` with SHOW=1 prints the program of that line.
static void say_difference(const char *a, const char *b)
{
    while (*a && *b) {
        size_t m = strcspn(a, "\n"), n = strcspn(b, "\n");
        if (m != n || memcmp(a, b, m)) {
            printf("     interpreter: %.*s, translated: %.*s\n", (int)m, a, (int)n, b);
            return;
        }
        a += m + (a[m] != 0);
        b += n + (b[n] != 0);
    }
}

static void same_programs(uint32_t first)
{
    static const uint32_t settings[] = { 1, 2, 7 };
    char *expected = seen_by(NEVER, first, PROGRAMS);
    CHECK(expected != NULL);
    for (size_t i = 0; expected && i < countof(settings); i++) {
        char *seen = seen_by(settings[i], first, PROGRAMS);
        bool is_same = seen && !strcmp(seen, expected);
        CHECK(is_same);
        if (seen && !is_same)
            say_difference(expected, seen);
        free(seen);
    }
    free(expected);
    translate_after(1);
}

static void the_programs_of_every_run(void)
{
    same_programs(0);
}

static void programs_that_no_run_had_before(void)
{
    uint32_t first = (uint32_t)time(NULL) % 1000000000;
    int before = failures;
    same_programs(first);
    if (failures != before)
        printf("     programs from %u on\n", first);
}

static bool maps_have(const char *rights)
{
    FILE *maps = fopen("/proc/self/maps", "r");
    char line[512];
    bool found = false;
    while (maps && fgets(line, sizeof(line), maps))
        found |= strstr(line, rights) != NULL;
    if (maps)
        fclose(maps);
    return found;
}

static const char *const hot = "globalThis.add = (a, b) => a + b; let sum = 0; for (let i = 0; i < 2000; i++) sum = add(sum, i); sum === 1999000";

static void functions_and_loops_are_translated(void)
{
    JS_SetMaxStackSize(rt, 6 << 20);
    CHECK(holds(hot));
    JSFunctionBytecode *add = JS_VALUE_GET_OBJ(lk_decode(js("add")))->u.func.function_bytecode;
    CHECK(add->t2 != NULL && t2_is_on());
    CHECK(!maps_have("rwx"));
}

static void code_goes_with_the_last_function(void)
{
    for (int i = 0; i < 40; i++) {
        T2Region ours = t2_region;
        t2_region = (T2Region){ 0 };
        JSRuntime *other = JS_NewRuntime();
        JSContext *realm = JS_NewContext(other);
        JSValue is_right = JS_Eval(realm, "let f = n => n + 1; f(1) + f(2) === 5", strlen("let f = n => n + 1; f(1) + f(2) === 5"), "other.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(is_right) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(is_right));
        CHECK(t2_region.start != NULL);
        JS_FreeContext(realm);
        JS_FreeRuntime(other);
        CHECK(t2_region.start == NULL);
        t2_region = ours;
    }
}

/// Where a system refuses to make memory executable, the interpreter does all of it.
static void without_new_code(void)
{
    enum { SET_MDWE = 65, REFUSE_EXEC_GAIN = 1, CANNOT = 2 };
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        t2_region = (T2Region){ 0 };
        if (prctl(SET_MDWE, REFUSE_EXEC_GAIN, 0, 0, 0))
            _exit(CANNOT);
        bool is_off = !t2_is_on() && holds("(function later(n) { return n ? later(n - 1) + 1 : 0 })(50) === 50") && !t2_region.start;
        _exit(is_off ? 0 : 1);
    }
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) != 1);
}

RUN_TESTS(
    { "functions and loops are translated", functions_and_loops_are_translated },
    { "code goes with the last function", code_goes_with_the_last_function },
    { "without new code", without_new_code },
    { "the programs of every run", the_programs_of_every_run },
    { "programs that no run had before", programs_that_no_run_had_before })
