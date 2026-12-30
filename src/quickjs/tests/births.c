#include "harness.h"

/// Memory runs out where compiled code makes something, behind a function that stood in place of its call and has ended. Runs `births/births.js` in the interpreter, in the first JIT and
/// in the second compiler, each in a runtime of its own whose allocations can be made to fail, and compares: machine code may not say anything that the interpreter never says. Which
/// allocation fails is another one in each of them, so fewer lines are no fault. Without a JIT there is nothing to compare, and only the script itself is tried.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char births[] = {
#embed "births/births.js"
    , 0
};

static long fails_in = -1;
static bool fails_on;
static bool refused(void)
{
    if (fails_in < 0 || fails_in-- > 0)
        return false;
    fails_in = fails_on ? 0 : -1;
    return true;
}
static void *test_calloc(void *opaque, size_t count, size_t size) { return refused() ? NULL : calloc(count, size); }
static void *test_malloc(void *opaque, size_t size) { return refused() ? NULL : malloc(size); }
static void test_free(void *opaque, void *ptr) { free(ptr); }
static void *test_realloc(void *opaque, void *ptr, size_t size) { return refused() ? NULL : realloc(ptr, size); }
static size_t test_usable_size(const void *ptr) { return malloc_usable_size((void *)ptr); }
static const JSMallocFunctions test_functions = { test_calloc, test_malloc, test_free, test_realloc, test_usable_size };

static JSValue arm(JSContext *c, JSValueConst self, int argc, JSValueConst *argv, int all)
{
    int32_t number = 0;
    JS_ToInt32(c, &number, argv[0]);
    fails_on = all;
    fails_in = number;
    return JS_UNDEFINED;
}
static JSValue calm(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    fails_in = -1;
    return JS_UNDEFINED;
}

/// What a run has said: each line with a newline in front and behind.
typedef struct Said {
    char text[1 << 16];
    size_t length;
    int lines;
} Said;
static Said *said;

static JSValue print(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *line = JS_ToCString(c, argv[0]);
    if (line) {
        said->length += snprintf(said->text + said->length, sizeof(said->text) - said->length, "%s\n", line);
        CHECK(said->length < sizeof(said->text));
        said->lines++;
    }
    JS_FreeCString(c, line);
    return JS_UNDEFINED;
}

static Said *what_is_said(int warm)
{
    said = calloc(1, sizeof(Said));
    said->text[said->length++] = '\n';
    JSRuntime *r = JS_NewRuntime2(&test_functions, NULL);
    JS_SetMaxStackSize(r, 1024 * 1024);
    JSContext *c = JS_NewContext(r);
    JSValue global = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, global, "arm", JS_NewCFunctionMagic(c, arm, "arm", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(c, global, "armAll", JS_NewCFunctionMagic(c, arm, "armAll", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(c, global, "calm", JS_NewCFunction(c, calm, "calm", 0));
    JS_SetPropertyStr(c, global, "print", JS_NewCFunction(c, print, "print", 1));
    JS_SetPropertyStr(c, global, "only", JS_UNDEFINED);
    JS_SetPropertyStr(c, global, "WARM", JS_NewInt32(c, warm));
    JS_FreeValue(c, global);
    JSValue v = JS_Eval(c, births, strlen(births), "births.js", JS_EVAL_TYPE_GLOBAL);
    fails_in = -1;
    CHECK(!JS_IsException(v));
    if (JS_IsException(v)) {
        JSValue error = JS_GetException(c);
        const char *text = JS_ToCString(c, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(c, text);
        JS_FreeValue(c, error);
    }
    JS_FreeValue(c, v);
    JS_FreeContext(c);
    JS_RunGC(r);
    CHECK(list_empty(&r->gc_obj_list));
    JS_FreeRuntime(r);
    return said;
}

#ifdef LOKMA_JIT
/// How many lines of `seen` the interpreter never says.
static int count_wrong(const Said *seen, const Said *right, const char *who)
{
    int wrong = 0;
    for (const char *line = seen->text; line[1]; line = strchr(line + 1, '\n')) {
        const int length = strchr(line + 1, '\n') - line + 1;
        char wanted[4096];
        snprintf(wanted, sizeof(wanted), "%.*s", length, line);
        if (!strstr(right->text, wanted) && wrong++ < 12)
            printf("     only %s says: %.*s\n", who, length - 2, line + 1);
    }
    return wrong;
}
#endif

static void who_is_not_born_says_where(void)
{
#ifdef LOKMA_JIT
    enum { WARM = 150 };
    const bool was_enabled = t2_enabled, was_on = j2_is_on;
    t2_enabled = false;
    Said *right = what_is_said(0);
    CHECK(right->lines > 200 && strstr(right->text, "\nliteral\tthrown RangeError: Out of memory literal "));
    t2_enabled = true;
    t2_calls_before = 1;
    t2_runs_before = 2;
    t2_runs_watched = t2_runs_apart = 1;
    t2_runs_waited = 4;
    j2_is_on = false;
    Said *first = what_is_said(WARM);
    CHECK(first->lines > 200);
    CHECK(count_wrong(first, right, "the first JIT") == 0);
    if (J2_IS_BUILT) {
        j2_is_on = true;
        j2_runs_before = 2;
        Said *second = what_is_said(WARM);
        CHECK(second->lines > 200);
        CHECK(count_wrong(second, right, "the second compiler") == 0);
        free(second);
    }
    t2_enabled = was_enabled;
    j2_is_on = was_on;
    free(first);
    free(right);
#else
    Said *right = what_is_said(0);
    CHECK(right->lines > 200 && strstr(right->text, "\nliteral\tthrown RangeError: Out of memory literal "));
    free(right);
#endif
}

RUN_TESTS({ "who is not born says where", who_is_not_born_says_where })
