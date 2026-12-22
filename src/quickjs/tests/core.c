#include "harness.h"

#include <pthread.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int finalized;
static bool finalized_inside_a_call;
static int calls_open;

static void count_finalizer(void *native)
{
    finalized++;
    if (calls_open)
        finalized_inside_a_call = true;
}

static LkValue add(JSContext *ctx, LkCallFrame *frame)
{
    int32_t left = (int32_t)frame->argv[0];
    int32_t right = (int32_t)frame->argv[1];
    return LK_NUMBER | (uint32_t)(left + right);
}

static void numbers_keep_their_bits(void)
{
    CHECK(js("1") == (LK_NUMBER | 1));
    CHECK(js("-1") == (LK_NUMBER | 0xffffffffull));
    CHECK(js("1.5") == 0x3ff8000000000000ull + LK_DOUBLE_OFFSET);
    CHECK(js("NaN") == 0x7ff8000000000000ull + LK_DOUBLE_OFFSET);
    CHECK(js("null") == LK_NULL && js("undefined") == LK_UNDEFINED);
    CHECK(js("true") == LK_TRUE && js("false") == LK_FALSE);
    give("value", js("-0"));
    CHECK(holds("Object.is(value, -0)"));
    give("value", js("12n"));
    CHECK(holds("value === 12n"));
    give("value", js("2n ** 70n"));
    CHECK(holds("value === 2n ** 70n"));
}

static void a_value_lives_as_long_as_its_scope(void)
{
    js("globalThis.weak = undefined");
    size_t mark = lk_scope_open(runtime);
    js("(() => { const made = {}; weak = new WeakRef(made); return made })()");
    CHECK(holds("weak.deref() !== undefined"));
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() === undefined"));
}

static void an_escaped_value_outlives_the_inner_scope(void)
{
    size_t mark = lk_scope_open(runtime);
    size_t before = runtime->length;
    LkValue made = js("({ name: 'escaped' })");
    js("'another ' + 'value'");
    LkValue kept = lk_scope_escape(runtime, mark, made);
    CHECK(runtime->length == before + 1);
    lk_scope_close(runtime, runtime->length);
    collect();
    give("kept", kept);
    CHECK(holds("kept.name === 'escaped'"));
    js("kept = undefined");
}

static void a_host_function_is_called(void)
{
    give("add", lk_own(ctx, lk_new_host_function(ctx, "add", 2, add, false)));
    CHECK(holds("add(2, 3) === 5"));
    CHECK(holds("add.name === 'add' && add.length === 2 && typeof add === 'function'"));
    js("new add(1, 2)");
    CHECK(threw("TypeError"));
    js("delete globalThis.add");
}

static LkValue its_global(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_GetGlobalObject(ctx));
}

static void a_host_function_runs_in_the_realm_it_was_made_in(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    JSValue function = lk_new_host_function(other, "itsGlobal", 0, its_global, false);
    JSValue global = JS_GetGlobalObject(other);
    give("itsGlobal", lk_peek(function));
    give("other", lk_peek(global));
    JS_FreeValue(other, function);
    JS_FreeValue(other, global);
    lk_context_destroy(other);
    CHECK(holds("itsGlobal() === other && other !== globalThis"));
    js("delete globalThis.itsGlobal; delete globalThis.other");
}

static LkValue makes_garbage(JSContext *ctx, LkCallFrame *frame)
{
    calls_open++;
    js("made = undefined");
    collect();
    CHECK(finalized == 0);
    calls_open--;
    return LK_UNDEFINED;
}

static void a_native_finalizer_waits_for_the_end_of_the_call(void)
{
    finalized = 0;
    finalized_inside_a_call = false;
    const LkClass *thing = lk_class_register(rt, "Thing", 1, count_finalizer);
    size_t mark = lk_scope_open(runtime);
    JSValue instance = lk_instance_create(ctx, thing, ctx->class_proto[JS_CLASS_OBJECT], (void *)0x10);
    lk_instance_set_slot(runtime, lk_instance_of(instance, thing), 0, js_dup(instance));
    CHECK(lk_instance_of(instance, thing)->native == (void *)0x10);
    give("made", lk_own(ctx, instance));
    give("makesGarbage", lk_own(ctx, lk_new_host_function(ctx, "makesGarbage", 0, makes_garbage, false)));
    lk_scope_close(runtime, mark);
    js("makesGarbage()");
    CHECK(!finalized_inside_a_call);
    js("delete globalThis.makesGarbage; delete globalThis.made");
}

static void the_waiting_finalizer_has_run(void)
{
    CHECK(finalized == 1);
}

static void strings_cross_in_both_encodings(void)
{
    static const uint16_t wide[] = { 'a', 0x131, 'b' };
    static const uint16_t narrow[] = { 'a', 0xe9, 'b' };
    give("text", lk_own(ctx, lk_new_utf16(ctx, wide, 3)));
    CHECK(holds("text === 'a\\u0131b'"));
    LkStringView view;
    CHECK(lk_view(ctx, lk_decode(lk_own(ctx, lk_new_utf16(ctx, narrow, 3))), &view) && !view.is_16_bit && view.length == 3);
    give("text", lk_own(ctx, lk_new_utf8(ctx, "\xc3\xa9\xc4\xb1", 4)));
    CHECK(holds("text === '\\u00e9\\u0131'"));
    BunString string = lk_to_bun(ctx, lk_decode(js("'left '.repeat(9000) + 'right '.repeat(9000)")));
    CHECK(string.tag == LK_BUN_STRING_IMPL && string.impl.wtf->length == 9000 * 11);
    give("text", lk_own(ctx, lk_from_bun(ctx, &string)));
    CHECK(holds("text === 'left '.repeat(9000) + 'right '.repeat(9000)"));
    lk_impl_deref(string.impl.wtf);
    string = lk_to_bun(ctx, lk_decode(js("''")));
    CHECK(string.tag == LK_BUN_STRING_EMPTY);
    js("delete globalThis.text");
}

static void *second_runtime(void *unused)
{
    JSRuntime *other_rt = lk_runtime_create(NULL);
    LkRuntime *other = lk_runtime_of(other_rt);
    JSContext *other_ctx = lk_context_create(other_rt, NULL);
    size_t mark = lk_scope_open(other);
    const LkClass *thing = lk_class_register(other_rt, "Other", 1, NULL);
    JSValue instance = lk_instance_create(other_ctx, thing, other_ctx->class_proto[JS_CLASS_OBJECT], NULL);
    JSValue function = lk_new_host_function(other_ctx, "add", 2, add, false);
    LkValue arguments[] = { LK_NUMBER | 4, LK_NUMBER | 5 };
    bool good = thing->id != other->host_function_class && lk_instance_of(instance, thing)
        && lk_call(other_ctx, lk_peek(function), LK_UNDEFINED, 2, arguments) == (LK_NUMBER | 9);
    JS_FreeValue(other_ctx, function);
    JS_FreeValue(other_ctx, instance);
    lk_scope_close(other, mark);
    lk_context_destroy(other_ctx);
    return (void *)(uintptr_t)(good && lk_runtime_destroy(other_rt) == 0);
}

static void every_thread_has_its_own_engine(void)
{
    pthread_t threads[4];
    for (int i = 0; i < 4; i++)
        CHECK(pthread_create(&threads[i], NULL, second_runtime, NULL) == 0);
    for (int i = 0; i < 4; i++) {
        void *good = NULL;
        pthread_join(threads[i], &good);
        CHECK(good);
    }
    CHECK(lk_thread_runtime == runtime);
}

RUN_TESTS({ "numbers keep their bits", numbers_keep_their_bits },
    { "a value lives as long as its scope", a_value_lives_as_long_as_its_scope },
    { "an escaped value outlives the inner scope", an_escaped_value_outlives_the_inner_scope },
    { "a host function is called", a_host_function_is_called },
    { "a host function runs in the realm it was made in", a_host_function_runs_in_the_realm_it_was_made_in },
    { "a native finalizer waits for the end of the call", a_native_finalizer_waits_for_the_end_of_the_call },
    { "the waiting finalizer has run", the_waiting_finalizer_has_run },
    { "strings cross in both encodings", strings_cross_in_both_encodings },
    { "every thread has its own engine", every_thread_has_its_own_engine })
