#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const struct { const char *source, *said; } cases[] = {
#include "cases.h"
};

static void errors_say_what_they_say_in_bun(void)
{
    js(
#include "run.h"
    );
    LkValue message_of = js("messageOf");
    for (size_t i = 0; i < countof(cases); i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue source = lk_own(ctx, JS_NewString(ctx, cases[i].source));
        LkValue said = lk_call(ctx, message_of, LK_UNDEFINED, 1, &source);
        const char *text = JS_ToCString(ctx, lk_decode(said));
        bool is_same = text && !strcmp(text, cases[i].said);
        if (!is_same)
            printf("     %s\n       Bun:    %s\n       engine: %s\n", cases[i].source, cases[i].said, text ? text : "?");
        CHECK(is_same);
        JS_FreeCString(ctx, text);
        lk_scope_close(runtime, mark);
    }
    js("delete globalThis.messageOf");
}

static void a_builtin_is_named_without_running_script(void)
{
    CHECK(holds("var ran = 0; Object.defineProperty(Array.prototype.map, 'name', { get() { ran++ }, configurable: true });"
                "try { [1].map() } catch (error) { ran === 0 && error.message === 'Array.prototype. callback must be a function' }"));
    js("Object.defineProperty(Array.prototype.map, 'name', { value: 'map', configurable: true }); delete globalThis.ran");
}

RUN_TESTS({ "errors say what they say in Bun", errors_say_what_they_say_in_bun },
    { "a builtin is named without running script", a_builtin_is_named_without_running_script })
