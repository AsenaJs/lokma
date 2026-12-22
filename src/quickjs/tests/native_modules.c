#include "harness.h"
#include "../glue/native_modules.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static bool making_fails;

static LkValue exports_with(const char *source)
{
    return making_fails ? lk_own(ctx, JS_ThrowTypeError(ctx, "no")) : js(source);
}

LkValue Bun__NativeModule__utilTypes(JSContext *realm)
{
    return exports_with("({ default: { isDate: 1 }, isDate: 1 })");
}

LkValue Bun__NativeModule__constants(JSContext *realm)
{
    return exports_with("({ default: Object.freeze({ SIGINT: 2 }), SIGINT: 2 })");
}

LkValue Bun__NativeModule__abortController(JSContext *realm)
{
    return exports_with("({ default: class AbortController {}, __esModule: true })");
}

JSValue lk_realm_object(JSContext *realm, LkRealmObject object)
{
    if (making_fails)
        return JS_ThrowTypeError(realm, "no");
    return JS_NewString(realm, object == LK_REALM_PROCESS ? "process" : object == LK_REALM_BUN ? "Bun" : "?");
}

static void gives_the_default_export(void)
{
    give("types", lk_native_module_NodeUtilTypes(ctx));
    CHECK(holds("Object.keys(types).join() === 'isDate' && types.isDate === 1"));
    give("constants", lk_native_module_NodeConstants(ctx));
    CHECK(holds("Object.isFrozen(constants) && constants.SIGINT === 2"));
    give("controller", lk_native_module_AbortControllerModule(ctx));
    CHECK(holds("controller.name === 'AbortController'"));
    give("made", lk_native_module_NodeProcess(ctx));
    CHECK(holds("made === 'process'"));
    give("made", lk_native_module_BunObject(ctx));
    CHECK(holds("made === 'Bun'"));
}

static void passes_a_failure_on(void)
{
    static LkValue (*const makers[])(JSContext *) = { lk_native_module_NodeUtilTypes, lk_native_module_NodeConstants,
        lk_native_module_AbortControllerModule, lk_native_module_NodeProcess, lk_native_module_BunObject };
    making_fails = true;
    for (size_t i = 0; i < countof(makers); i++) {
        CHECK(makers[i](ctx) == LK_EMPTY);
        CHECK(threw("TypeError"));
    }
    making_fails = false;
}

static void nothing_was_compiled_ahead_of_time(void)
{
    BunString path = { .tag = LK_BUN_STRING_EMPTY };
    CHECK(!Bun__isCompiledProgramFile(&path) && !Bun__refusesCodeOutsideExecutable(ctx));
    CHECK(!lk_module_graph_context(ctx));
}

RUN_TESTS({ "gives the default export", gives_the_default_export },
    { "passes a failure on", passes_a_failure_on },
    { "nothing was compiled ahead of time", nothing_was_compiled_ahead_of_time })
