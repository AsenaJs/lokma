#include "harness.h"
#include <pthread.h>
#include "../glue/rust.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int finalized;

static void count_finalized(void *native)
{
    finalized++;
}

static const char *make_watched = "(() => { const made = {}; weak = new WeakRef(made); return made })()";

static void a_scope_lets_go_of_its_values(void)
{
    size_t mark = Lokma__Scope__open();
    js(make_watched);
    CHECK(holds("weak.deref() !== undefined"));
    Lokma__Scope__close(mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
}

static void a_scope_hands_one_value_out(void)
{
    uint32_t depth = runtime->depth;
    size_t before = runtime->length;
    size_t mark = Lokma__Scope__open();
    js("({ name: 'other' })");
    LkValue kept = Lokma__Scope__closeWith(mark, js("({ name: 'kept' })"));
    CHECK(runtime->depth == depth);
    CHECK(runtime->length == before + 1);
    collect();
    give("kept", kept);
    CHECK(holds("kept.name === 'kept'"));
    js("kept = undefined");
    mark = Lokma__Scope__open();
    CHECK(Lokma__Scope__closeWith(mark, LK_EMPTY) == LK_EMPTY);
    mark = Lokma__Scope__open();
    CHECK(Lokma__Scope__closeWith(mark, LK_TRUE) == LK_TRUE);
    CHECK(runtime->depth == depth);
}

static void an_inner_scope_can_finalize(void)
{
    const LkClass *class_info = lk_class_register(rt, "Counted", 0, count_finalized);
    size_t outer = Lokma__Scope__open();
    size_t mark = Lokma__Scope__open();
    lk_own(ctx, lk_instance_create(ctx, class_info, JS_NULL, NULL));
    Lokma__Scope__close(mark);
    let_the_unheld_die();
    CHECK(finalized == 0);
    mark = Lokma__Scope__open();
    lk_own(ctx, lk_instance_create(ctx, class_info, JS_NULL, NULL));
    Lokma__Scope__closeAndFinalize(mark);
    let_the_unheld_die_and_settle();
    CHECK(finalized == 2);
    Lokma__Scope__close(outer);
}

static void a_retained_value_outlives_its_scope(void)
{
    size_t mark = Lokma__Scope__open();
    LkValue value = js(make_watched);
    Lokma__JSValue__retain(value);
    Lokma__Scope__close(mark);
    collect();
    CHECK(holds("weak.deref() !== undefined"));
    mark = Lokma__Scope__open();
    LkValue read = Lokma__JSValue__own(value);
    Lokma__JSValue__release(value);
    let_the_unheld_die();
    CHECK(read == value);
    CHECK(holds("weak.deref() !== undefined"));
    Lokma__Scope__close(mark);
    let_the_unheld_die();
    CHECK(holds("weak.deref() === undefined"));
}

static void what_is_no_heap_value_is_not_counted(void)
{
    const LkValue values[] = { LK_EMPTY, LK_UNDEFINED, LK_NULL, LK_TRUE, js("1"), js("1.5"), js("5n") };
    size_t before = runtime->length;
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        Lokma__JSValue__retain(values[i]);
        CHECK(Lokma__JSValue__own(values[i]) == values[i]);
        Lokma__JSValue__release(values[i]);
    }
    CHECK(runtime->length == before);
}

static void the_global_object_and_its_realm(void)
{
    LkValue global = Lokma__JSGlobalObject__toJSValue(ctx);
    CHECK(global == js("globalThis"));
    CHECK(Lokma__JSGlobalObject__fromJSValue(global) == ctx);
    CHECK(Lokma__JSGlobalObject__fromJSValue(js("({})")) == NULL);
    CHECK(Lokma__JSGlobalObject__fromJSValue(LK_EMPTY) == NULL);
    JSContext *other = lk_context_create(rt, NULL);
    LkValue other_global = Lokma__JSGlobalObject__toJSValue(other);
    CHECK(other_global != global);
    CHECK(Lokma__JSGlobalObject__fromJSValue(other_global) == other);
    lk_context_destroy(other);
}

static uintptr_t slice_bits(EncodedSlice slice)
{
    return (uintptr_t)slice.ptr;
}

static void characters_are_read_in_place(void)
{
    EncodedSlice slice;
    CHECK(Lokma__JSString__flatCharacters(js("'caf\\u00e9'"), &slice));
    CHECK(slice.len == 4 && !(slice_bits(slice) & LK_SLICE_UTF16));
    CHECK(memcmp(slice.ptr, "caf\xe9", 4) == 0);
    CHECK(Lokma__JSString__flatCharacters(js("'\\u011f1'"), &slice));
    CHECK(slice.len == 2 && (slice_bits(slice) & LK_SLICE_UTF16));
    const uint16_t *units = (const uint16_t *)(slice_bits(slice) & LK_SLICE_POINTER);
    CHECK(units[0] == 0x11f && units[1] == '1');
    CHECK(Lokma__JSString__flatCharacters(js("''"), &slice));
    CHECK(slice.len == 0);
    CHECK(Lokma__JSString__flatCharacters(js("'0123456789'.repeat(2000).slice(5, 9000)"), &slice));
    CHECK(slice.len == 8995 && memcmp(slice.ptr, "56789012", 8) == 0);
    CHECK(!Lokma__JSString__flatCharacters(js("({})"), &slice));
    CHECK(!Lokma__JSString__flatCharacters(js("1"), &slice));
}

static void a_rope_has_none_until_it_is_viewed(void)
{
    EncodedSlice slice;
    LkValue rope = js("globalThis.rope = 'a'.repeat(9000) + 'b'.repeat(9000)");
    CHECK((rope & LK_KIND_MASK) == LK_KIND_ROPE);
    CHECK(!Lokma__JSString__flatCharacters(rope, &slice));
    LkStringView view;
    CHECK(lk_view(ctx, lk_decode(rope), &view));
    CHECK(Lokma__JSString__flatCharacters(rope, &slice));
    CHECK(slice.len == 18000 && slice.ptr[8999] == 'a' && slice.ptr[9000] == 'b');
    js("globalThis.rope = undefined");
}

static void *without_an_engine(void *result)
{
    size_t mark = Lokma__Scope__open();
    Lokma__JSValue__release(LK_TRUE);
    Lokma__Scope__close(mark);
    Lokma__Scope__closeAndFinalize(mark);
    *(bool *)result = lk_thread_runtime == NULL && Lokma__Scope__closeWith(mark, LK_TRUE) == LK_TRUE;
    return NULL;
}

static void a_thread_without_an_engine_has_no_scope(void)
{
    pthread_t thread;
    bool result = false;
    CHECK(pthread_create(&thread, NULL, without_an_engine, &result) == 0);
    pthread_join(thread, NULL);
    CHECK(result);
}

typedef struct Teardown {
    int64_t left;
    int finalized;
} Teardown;

static _Thread_local int finalized_here;

static void count_finalized_here(void *native)
{
    finalized_here++;
}

static void *destroys_its_engine_inside_scopes(void *opaque)
{
    Teardown *result = opaque;
    JSRuntime *own = lk_runtime_create(NULL);
    size_t outer = Lokma__Scope__open();
    JSContext *own_ctx = lk_context_create(own, NULL);
    lk_own(own_ctx, JS_NewObject(own_ctx));
    size_t inner = Lokma__Scope__open();
    const LkClass *class_info = lk_class_register(own, "Counted", 0, count_finalized_here);
    lk_own(own_ctx, lk_instance_create(own_ctx, class_info, JS_NULL, NULL));
    JS_FreeContext(own_ctx);
    result->left = lk_runtime_destroy(own);
    result->finalized = finalized_here;
    Lokma__Scope__close(inner);
    Lokma__Scope__closeAndFinalize(outer);
    return NULL;
}

static void an_engine_goes_away_inside_scopes(void)
{
    pthread_t thread;
    Teardown result = { .left = -1 };
    CHECK(pthread_create(&thread, NULL, destroys_its_engine_inside_scopes, &result) == 0);
    pthread_join(thread, NULL);
    CHECK(result.left == 0);
    CHECK(result.finalized == 1);
}

RUN_TESTS({ "a scope lets go of its values", a_scope_lets_go_of_its_values },
    { "a scope hands one value out", a_scope_hands_one_value_out },
    { "an inner scope can finalize", an_inner_scope_can_finalize },
    { "a retained value outlives its scope", a_retained_value_outlives_its_scope },
    { "what is no heap value is not counted", what_is_no_heap_value_is_not_counted },
    { "the global object and its realm", the_global_object_and_its_realm },
    { "characters are read in place", characters_are_read_in_place },
    { "a rope has none until it is viewed", a_rope_has_none_until_it_is_viewed },
    { "a thread without an engine has no scope", a_thread_without_an_engine_has_no_scope },
    { "an engine goes away inside scopes", an_engine_goes_away_inside_scopes })
