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
    CHECK(js("new Float64Array(new BigUint64Array([0xfff8000000000000n]).buffer)[0]") == 0xfff8000000000000ull + LK_DOUBLE_OFFSET);
    CHECK(js("new Float64Array(new BigUint64Array([0x7ff0000000000001n]).buffer)[0]") == 0x7ff8000000000000ull + LK_DOUBLE_OFFSET);
    CHECK(js("new Float64Array(new BigUint64Array([0xffffffffffffffffn]).buffer)[0]") == 0x7ff8000000000000ull + LK_DOUBLE_OFFSET);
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
    let_the_unheld_die();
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

static bool work_throws;

static void works_after_the_call(JSContext *ctx, LkAfterCall *work)
{
    size_t mark = lk_scope_open(runtime);
    js("globalThis.filler = Array.from({ length: 100 }, (_, i) => ({ i }))");
    JS_RunGC(rt);
    lk_scope_close(runtime, mark);
    if (work_throws)
        JS_ThrowTypeError(ctx, "thrown by the work");
}

static LkValue leaves_work(JSContext *ctx, LkCallFrame *frame)
{
    static LkAfterCall work = { .run = works_after_the_call };
    LkValue made = js("(() => { const ring = { mine: 7 }; ring.itself = ring; return ring })()");
    CHECK(runtime->pool[runtime->length - 1] == made && lk_after_call_add(runtime, &work));
    return made;
}

/// Between the return and the caller a script can run and a collection can come. The result is held by nobody else then.
static void a_result_outlives_the_work_after_the_call(void)
{
    JSValue function = lk_new_host_function(ctx, "leavesWork", 0, leaves_work, false);
    for (int i = 0; i < 2; i++) {
        work_throws = i;
        size_t length = runtime->length;
        JSValue result = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
        CHECK(runtime->length == length && JS_IsException(result) == work_throws);
        if (work_throws) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            continue;
        }
        JSValue mine = JS_GetPropertyStr(ctx, result, "mine");
        CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(result)) == 2 && JS_VALUE_GET_TAG(mine) == JS_TAG_INT && JS_VALUE_GET_INT(mine) == 7);
        JS_FreeValue(ctx, result);
    }
    js("delete globalThis.filler");
    JS_FreeValue(ctx, function);
}

static int way_to_give_back;
static LkValue kept_by_the_host;

static LkValue gives_back(JSContext *ctx, LkCallFrame *frame)
{
    LkValue made = lk_own(ctx, JS_NewObject(ctx));
    switch (way_to_give_back) {
    case 0:
        return made;
    case 1:
        lk_own(ctx, JS_NewObject(ctx));
        return made;
    case 2:
        return frame->argv[0];
    case 3:
        return lk_own(ctx, lk_dup(frame->argv[0]));
    case 4:
        return frame->this_value;
    case 5:
        lk_own(ctx, lk_dup(made));
        lk_own(ctx, lk_dup(made));
        return made;
    case 6:
        lk_release(lk_runtime(ctx), kept_by_the_host);
        return kept_by_the_host;
    case 7:
        JS_ThrowTypeError(ctx, "thrown beside a value");
        return LK_EMPTY;
    case 8:
        return LK_EMPTY;
    default:
        return lk_own(ctx, JS_NewString(ctx, "text"));
    }
}

/// A result that lies last in the pool is handed over as it is, every other one is counted. Both ways each value has the same owners afterwards.
static void a_result_is_handed_over_once(void)
{
    JSValue function = lk_new_host_function(ctx, "givesBack", 1, gives_back, false);
    JSValue argument = JS_NewObject(ctx), self = JS_NewObject(ctx);
    for (way_to_give_back = 0; way_to_give_back < 10; way_to_give_back++) {
        size_t length = runtime->length;
        int of_argument = JS_REF_COUNT(JS_VALUE_GET_PTR(argument)), of_self = JS_REF_COUNT(JS_VALUE_GET_PTR(self));
        if (way_to_give_back == 6)
            kept_by_the_host = lk_peek(JS_NewObject(ctx));
        JSValue result = JS_Call(ctx, function, self, 1, vc(&argument));
        CHECK(runtime->length == length);
        if (way_to_give_back == 7) {
            CHECK(JS_IsException(result) && JS_HasException(ctx));
            JS_FreeValue(ctx, JS_GetException(ctx));
        } else if (way_to_give_back == 8) {
            CHECK(JS_IsUndefined(result) && !JS_HasException(ctx));
        } else if (way_to_give_back == 2 || way_to_give_back == 3) {
            CHECK(JS_VALUE_GET_PTR(result) == JS_VALUE_GET_PTR(argument) && JS_REF_COUNT(JS_VALUE_GET_PTR(argument)) == of_argument + 1);
        } else if (way_to_give_back == 4) {
            CHECK(JS_VALUE_GET_PTR(result) == JS_VALUE_GET_PTR(self) && JS_REF_COUNT(JS_VALUE_GET_PTR(self)) == of_self + 1);
        } else {
            CHECK(JS_VALUE_HAS_REF_COUNT(result) && JS_REF_COUNT(JS_VALUE_GET_PTR(result)) == 1);
        }
        JS_FreeValue(ctx, result);
        CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(argument)) == of_argument && JS_REF_COUNT(JS_VALUE_GET_PTR(self)) == of_self);
    }
    way_to_give_back = 2;
    static const char *const others[] = { "1", "1.5", "'text'", "null", "undefined", "true", "10n", "2n ** 80n", "Symbol()", "'a'.repeat(3) + 'b'" };
    for (size_t i = 0; i < countof(others); i++) {
        LkValue given = js(others[i]);
        JSValue plain = lk_decode(given), result = JS_Call(ctx, function, plain, 1, vc(&plain));
        CHECK(lk_peek(result) == given);
        JS_FreeValue(ctx, result);
    }
    JS_FreeValue(ctx, argument);
    JS_FreeValue(ctx, self);
    JS_FreeValue(ctx, function);
}

static int stops_asked, stop_at;

static int stop_at_the_right_time(JSContext *asked, void *opaque)
{
    return ++stops_asked == stop_at;
}

static JSValue the_function;

static LkValue drops_itself(JSContext *ctx, LkCallFrame *frame)
{
    JSValue last = the_function;
    the_function = JS_UNDEFINED;
    JS_FreeValue(ctx, last);
    return frame->argc ? frame->argv[0] : LK_NUMBER | 7;
}

/// Calls from C reach a function of the host without the interpreter: it is held while it runs, an interrupt is asked for, and what cannot be
/// called says so.
static void a_call_from_c_goes_to_the_class(void)
{
    the_function = lk_new_host_function(ctx, "dropsItself", 0, drops_itself, false);
    JSValue argument = JS_NewObject(ctx), result = JS_Call(ctx, the_function, JS_UNDEFINED, 1, vc(&argument));
    CHECK(JS_IsUndefined(the_function) && JS_VALUE_GET_PTR(result) == JS_VALUE_GET_PTR(argument));
    JS_FreeValue(ctx, result);
    give("argument", lk_own(ctx, argument));
    give("dropper", lk_own(ctx, lk_new_host_function(ctx, "dropsItself", 1, drops_itself, false)));
    size_t mark = lk_scope_open(runtime);
    the_function = js_dup(lk_decode(js("dropper.bind(null, { mine: 7 })")));
    lk_scope_close(runtime, mark);
    CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(the_function)) == 1);
    result = JS_Call(ctx, the_function, JS_UNDEFINED, 0, NULL);
    JSValue mine = JS_GetPropertyStr(ctx, result, "mine");
    CHECK(JS_IsUndefined(the_function) && JS_VALUE_GET_TAG(mine) == JS_TAG_INT && JS_VALUE_GET_INT(mine) == 7);
    JS_FreeValue(ctx, result);
    give("host", lk_own(ctx, lk_new_host_function(ctx, "add", 2, add, false)));
    CHECK(holds("[[3, 4]].map(([a, b]) => Reflect.apply(host, null, [a, b]))[0] === 7 && ({ get sum() { return host(1, 2) } }).sum === 3 && Object.defineProperty({}, 'x', { get: host.bind(null, 5, 6) }).x === 11"));
    static const char *const others[] = { "({})", "[]", "/x/", "new Map", "1", "undefined", "'text'", "Symbol()", "Object.create(host)" };
    for (size_t i = 0; i < countof(others); i++) {
        result = JS_Call(ctx, lk_decode(js(others[i])), JS_UNDEFINED, 0, NULL);
        CHECK(JS_IsException(result) && threw("TypeError"));
    }
    CHECK(holds("(() => { const p = new Proxy(host, {}); return p(1, 2) === 3 && Reflect.apply(p, null, [2, 2]) === 4 })()"));
    JSValue function = lk_new_host_function(ctx, "add", 2, add, false), two[2] = { js_int32(1), js_int32(2) };
    JS_SetInterruptHandler(rt, stop_at_the_right_time, NULL);
    stops_asked = 0;
    stop_at = 2;
    int calls = 0;
    do {
        result = JS_Call(ctx, function, JS_UNDEFINED, 2, vc(two));
        calls++;
    } while (!JS_IsException(result) && calls < 1000000);
    CHECK(JS_IsException(result) && stops_asked == 2 && calls > 100);
    JS_SetInterruptHandler(rt, NULL, NULL);
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, function);
    js("delete globalThis.host; delete globalThis.argument; delete globalThis.dropper");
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
    JSValue previous = JS_NewObject(ctx);
    size_t inner = lk_scope_open(runtime);
    lk_instance_set_slot(runtime, lk_instance_of(instance, thing), 0, js_dup(previous));
    lk_instance_set_slot(runtime, lk_instance_of(instance, thing), 0, js_dup(instance));
    CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(previous)) == 2);
    lk_scope_close(runtime, inner);
    CHECK(JS_REF_COUNT(JS_VALUE_GET_PTR(previous)) == 1);
    JS_FreeValue(ctx, previous);
    CHECK(lk_instance_of(instance, thing)->native == (void *)0x10);
    give("made", lk_own(ctx, instance));
    give("makesGarbage", lk_own(ctx, lk_new_host_function(ctx, "makesGarbage", 0, makes_garbage, false)));
    lk_scope_close(runtime, mark);
    js("makesGarbage()");
    CHECK(!finalized_inside_a_call);
    js("delete globalThis.makesGarbage; delete globalThis.made");
    let_the_unheld_die();
}

static void the_waiting_finalizer_has_run(void)
{
    CHECK(finalized == 1);
}

static void strings_cross_in_both_encodings(void)
{
    static const uint16_t wide[] = { 'a', 0x131, 'b' };
    static const uint16_t narrow[] = { 'a', 0xe9, 'b' };
    JSValue text = lk_new_utf16(ctx, wide, 3);
    CHECK(lk_cell(lk_peek(text)) == JS_VALUE_GET_PTR(text));
    give("text", lk_own(ctx, text));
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
    CHECK(JS_IsException(lk_new_latin1(ctx, (const uint8_t *)"x", (size_t)JS_STRING_LEN_MAX + 1)));
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.message === 'Out of memory'"));
    CHECK(JS_IsException(lk_new_utf16(ctx, wide, (size_t)JS_STRING_LEN_MAX + 1)));
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.message === 'Out of memory'"));
    js("delete globalThis.text");
}

static void latin1_goes_straight_into_a_string(void)
{
    LkStringView view;
    LkValue text = lk_text_of_latin1(ctx, (const uint8_t *)"a\0\xe9", 3);
    CHECK(lk_view(ctx, lk_decode(text), &view) && !view.is_16_bit && view.length == 3);
    give("text", text);
    CHECK(holds("text === 'a\\0\\u00e9'"));
    give("text", lk_text_of_latin1(ctx, (const uint8_t *)"", 0));
    CHECK(holds("text === ''"));
    CHECK(lk_text_of_latin1(ctx, (const uint8_t *)"x", (size_t)JS_STRING_LEN_MAX + 1) == LK_EMPTY && threw("RangeError"));
    js("delete globalThis.text");
}

static bool is_wiped(const LkStringImpl *impl, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++)
        if (((const char *)impl->characters)[i])
            return false;
    return true;
}

/// Only a string that nobody else holds: the characters of any other one are still read.
static void a_secret_is_wiped(void)
{
    static const uint16_t units[] = { 0x131, 'b', 0x132 };
    BunString narrow = { .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create("secret", 6, false) };
    BunString wide = { .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create(units, 3, true) };
    lk_impl_ref(narrow.impl.wtf);
    BunString__wipe(&narrow);
    CHECK(!memcmp(narrow.impl.wtf->characters, "secret", 6));
    lk_impl_deref(narrow.impl.wtf);
    BunString__wipe(&narrow);
    BunString__wipe(&wide);
    CHECK(is_wiped(narrow.impl.wtf, 6) && is_wiped(wide.impl.wtf, 6));
    lk_impl_deref(narrow.impl.wtf);
    lk_impl_deref(wide.impl.wtf);

    static char foreign[] = "of somebody else";
    LkStringImpl external = { .length = 16, .characters = foreign };
    atomic_init(&external.ref_count, LK_IMPL_REF);
    atomic_init(&external.hash_and_flags, LK_IMPL_EXTERNAL | LK_IMPL_8_BIT);
    BunString__wipe(&(BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = &external });
    CHECK(!strcmp(foreign, "of somebody else"));
    BunString__wipe(&(BunString){ .tag = LK_BUN_STRING_EMPTY });
}

static void viewing_a_rope_keeps_its_count(void)
{
    LkValue rope = js("globalThis.rope = 'left '.repeat(9000) + 'right '.repeat(9000)");
    CHECK((rope & LK_KIND_MASK) == LK_KIND_ROPE);
    JSStringRope *cell = JS_VALUE_GET_STRING_ROPE(lk_decode(rope));
    int before = JS_REF_COUNT(cell);
    for (int i = 0; i < 3; i++) {
        size_t mark = lk_scope_open(runtime);
        LkStringView view;
        CHECK(lk_view(ctx, lk_decode(rope), &view) && view.length == 9000 * 11 && !view.is_16_bit);
        lk_scope_close(runtime, mark);
    }
    CHECK(JS_REF_COUNT(cell) == before);
    js("delete globalThis.rope");
}

typedef struct CoreTestState {
    LkValue kept;
} CoreTestState;

static int states_destroyed;

static void core_test_state_mark(JSRuntime *rt, void *state, JS_MarkFunc *mark)
{
    JS_MarkValue(rt, lk_decode(((CoreTestState *)state)->kept), mark);
}

static void core_test_state_release(JSRuntime *rt, void *state)
{
    JS_FreeValueRT(rt, lk_decode(((CoreTestState *)state)->kept));
}

static void core_test_state_destroy(JSRuntime *rt, void *state)
{
    states_destroyed++;
}

static const LkStateOps core_test_state_ops = {
    .size = sizeof(CoreTestState),
    .mark = core_test_state_mark,
    .release = core_test_state_release,
    .destroy = core_test_state_destroy,
};

static LkValue keep(JSContext *ctx, LkCallFrame *frame)
{
    CoreTestState *state = lk_state(ctx, LK_UNIT_MISC, &core_test_state_ops);
    LkValue previous = state->kept ? state->kept : LK_UNDEFINED;
    state->kept = lk_peek(lk_dup(frame->argv[0]));
    return lk_own(ctx, lk_decode(previous));
}

static void the_state_of_a_realm_lives_as_long_as_the_realm(void)
{
    states_destroyed = 0;
    size_t mark = lk_scope_open(runtime);
    JSContext *other = lk_context_create(rt, NULL);
    JSValue function = lk_new_host_function(other, "keep", 1, keep, false);
    give("keep", lk_peek(function));
    JS_FreeValue(other, function);
    CHECK(holds("keep(keep) === undefined"));
    lk_context_destroy(other);
    CHECK(holds("keep(keep) === keep"));
    CHECK(states_destroyed == 0);
    js("delete globalThis.keep");
    lk_scope_close(runtime, mark);
    collect();
    CHECK(states_destroyed == 1);
}

static void a_waiting_job_keeps_its_realm(void)
{
    states_destroyed = 0;
    size_t mark = lk_scope_open(runtime);
    js("globalThis.settled = []; new Promise(resolve => { globalThis.resolve = resolve }).then(value => settled.push(value))");
    JSContext *other = lk_context_create(rt, NULL);
    lk_state(other, LK_UNIT_MISC, &core_test_state_ops);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "resolve", lk_dup(js("resolve")));
    JS_FreeValue(other, global);
    const char *source = "resolve(5)";
    JS_FreeValue(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    lk_context_destroy(other);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(JS_IsJobPending(rt) && states_destroyed == 0);
    CHECK(JS_GetPendingJobContext(rt) == other);
    jobs();
    CHECK(holds("settled.join() === '5'"));
    collect();
    CHECK(states_destroyed == 1);
    js("delete globalThis.settled; delete globalThis.resolve");
}

static JSValue adds_to_a_count(JSContext *job_ctx, int argc, JSValueConst *argv)
{
    states_destroyed += JS_VALUE_GET_INT(argv[0]);
    return JS_UNDEFINED;
}

static void a_job_can_be_the_last_to_hold_a_realm(void)
{
    JSContext *other = JS_NewContextRaw(rt);
    JSValueConst one = JS_MKVAL(JS_TAG_INT, 1);
    states_destroyed = 0;
    CHECK(JS_EnqueueJob(other, adds_to_a_count, 1, &one) == 0);
    JS_FreeContext(other);
    collect();
    JSContext *ran = other;
    CHECK(JS_ExecutePendingJob(rt, &ran) == 1 && states_destroyed == 1);
    CHECK(ran == other);
    JS_RunGC(rt);
    other = JS_NewContextRaw(rt);
    JS_EnqueueJob(other, adds_to_a_count, 1, &one);
    JS_FreeContext(other);
    lk_drop_jobs(rt);
    CHECK(!JS_IsJobPending(rt) && states_destroyed == 1);
}

static JSValue lets_go_of_its_realm(JSContext *job_ctx, int argc, JSValueConst *argv)
{
    set_value(job_ctx, &job_ctx->function_proto, JS_NULL);
    for (int i = 0; i < rt->class_count; i++)
        set_value(job_ctx, &job_ctx->class_proto[i], JS_NULL);
    for (int i = 0; i < JS_NATIVE_ERROR_COUNT; i++)
        set_value(job_ctx, &job_ctx->native_error_proto[i], JS_NULL);
    set_value(job_ctx, &job_ctx->global_obj, JS_NULL);
    set_value(job_ctx, &job_ctx->global_var_obj, JS_NULL);
    CHECK(JS_REF_COUNT(job_ctx) == 1);
    return JS_UNDEFINED;
}

static void a_job_that_held_the_last_reference_reports_no_realm(void)
{
    JSContext *other = JS_NewContextRaw(rt);
    CHECK(JS_EnqueueJob(other, lets_go_of_its_realm, 0, NULL) == 0);
    JS_FreeContext(other);
    JSContext *ran = other;
    CHECK(JS_ExecutePendingJob(rt, &ran) == 1);
    CHECK(ran == NULL);
}

static void a_dying_realm_gets_no_cleanup_job(void)
{
    size_t mark = lk_scope_open(runtime);
    js("globalThis.cleaned = 0; globalThis.cleanup = () => { cleaned++ }; undefined");
    JSContext *other = lk_context_create(rt, NULL);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "cleanup", lk_dup(js("cleanup")));
    JS_FreeValue(other, global);
    const char *source = "var target = {}; var registry = new FinalizationRegistry(cleanup); registry.register(target, 1); undefined";
    JS_FreeValue(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    lk_context_destroy(other);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(!JS_IsJobPending(rt));
    jobs();
    CHECK(holds("cleaned === 0"));
    js("delete globalThis.cleaned; delete globalThis.cleanup");
}

static void a_registry_keeps_its_realm(void)
{
    states_destroyed = 0;
    size_t mark = lk_scope_open(runtime);
    js("globalThis.cleaned = 0; globalThis.cleanup = () => { cleaned++ }; undefined");
    JSContext *other = lk_context_create(rt, NULL);
    lk_state(other, LK_UNIT_MISC, &core_test_state_ops);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "cleanup", lk_dup(js("cleanup")));
    JS_FreeValue(other, global);
    const char *source = "Object.setPrototypeOf(new FinalizationRegistry(cleanup), null)";
    JSValue registry = JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL);
    give("registry", lk_own(ctx, registry));
    lk_context_destroy(other);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(states_destroyed == 0);
    mark = lk_scope_open(runtime);
    js("FinalizationRegistry.prototype.register.call(registry, {}, 1); undefined");
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    jobs();
    CHECK(holds("cleaned === 1"));
    js("delete globalThis.registry; delete globalThis.cleaned; delete globalThis.cleanup");
    collect();
    CHECK(states_destroyed == 1);
    other = lk_context_create(rt, NULL);
    lk_state(other, LK_UNIT_MISC, &core_test_state_ops);
    source = "globalThis.own = new FinalizationRegistry(() => {}); undefined";
    JS_FreeValue(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    lk_context_destroy(other);
    collect();
    CHECK(states_destroyed == 2);
}

static void an_engine_without_our_layer_frees_the_realms_of_its_jobs(void)
{
    JSRuntime *plain = JS_NewRuntime();
    JSContext *plain_ctx = JS_NewContext(plain);
    const char *source = "Promise.resolve(1).then(value => value)";
    JS_FreeValue(plain_ctx, JS_Eval(plain_ctx, source, strlen(source), "plain.js", JS_EVAL_TYPE_GLOBAL));
    CHECK(JS_IsJobPending(plain));
    JS_FreeContext(plain_ctx);
    JS_FreeRuntime(plain);
}

static bool succeeds_on_a_thread(void *(*body)(void *))
{
    pthread_t thread;
    void *good = NULL;
    return pthread_create(&thread, NULL, body, NULL) == 0 && pthread_join(thread, &good) == 0 && good;
}

static void *leaves_work_behind(void *unused)
{
    JSRuntime *other_rt = lk_runtime_create(NULL);
    LkRuntime *other = lk_runtime_of(other_rt);
    JSContext *other_ctx = lk_context_create(other_rt, NULL);
    size_t mark = lk_scope_open(other);
    const char *source = "Promise.resolve({ held: globalThis }).then(value => value.held); undefinedName";
    lk_own(other_ctx, JS_Eval(other_ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL));
    bool good = JS_HasException(other_ctx) && JS_IsJobPending(other_rt);
    lk_scope_close(other, mark);
    lk_context_destroy(other_ctx);
    return (void *)(uintptr_t)(good && lk_runtime_destroy(other_rt) == 0);
}

static void *leaves_scopes_open(void *unused)
{
    JSRuntime *other_rt = lk_runtime_create(NULL);
    LkRuntime *other = lk_runtime_of(other_rt);
    JSContext *other_ctx = lk_context_create(other_rt, NULL);
    const LkClass *thing = lk_class_register(other_rt, "Thing", 0, NULL);
    lk_scope_open(other);
    lk_scope_open(other);
    bool good = lk_is_heap(lk_own(other_ctx, lk_instance_create(other_ctx, thing, other_ctx->class_proto[JS_CLASS_OBJECT], NULL)));
    lk_context_destroy(other_ctx);
    return (void *)(uintptr_t)(good && lk_runtime_destroy(other_rt) == 0);
}

static void an_engine_with_open_scopes_goes_away(void)
{
    CHECK(succeeds_on_a_thread(leaves_scopes_open));
}

static void an_engine_with_waiting_jobs_and_an_error_goes_away(void)
{
    CHECK(succeeds_on_a_thread(leaves_work_behind));
}

static void lets_go_of_a_value(void *native)
{
    LkValue *held = native;
    lk_release(lk_thread_runtime, *held);
    free(held);
}

static void a_cycle_behind_a_native_object_goes_away_at_exit(void)
{
    const LkClass *holder = lk_class_register(rt, "Holder", 1, lets_go_of_a_value);
    LkValue *held = malloc(sizeof(*held));
    *held = lk_peek(lk_dup(js("(() => { const made = {}; made.itself = made; return made })()")));
    JSValue instance = lk_instance_create(ctx, holder, ctx->class_proto[JS_CLASS_OBJECT], held);
    lk_instance_set_slot(runtime, lk_instance_of(instance, holder), 0, instance);
    CHECK(*held != LK_EMPTY);
}

static void the_object_prototype_of_another_realm_stays(void)
{
    size_t mark = lk_scope_open(runtime);
    JSContext *other = lk_context_create(rt, NULL);
    give("foreign", lk_peek(other->class_proto[JS_CLASS_OBJECT]));
    CHECK(holds("!Reflect.setPrototypeOf(foreign, {}) && !Reflect.setPrototypeOf(Object.prototype, {}) && Reflect.setPrototypeOf(foreign, null)"));
    CHECK(js("Object.setPrototypeOf(foreign, {})") == LK_EMPTY && threw("TypeError"));
    CHECK(holds("Reflect.setPrototypeOf(Object.create(foreign), {})"));
    js("delete globalThis.foreign; delete globalThis.thrown; delete globalThis.expected");
    lk_context_destroy(other);
    lk_scope_close(runtime, mark);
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
    int started = 0;
    while (started < 4 && pthread_create(&threads[started], NULL, second_runtime, NULL) == 0)
        started++;
    CHECK(started == 4);
    for (int i = 0; i < started; i++) {
        void *good = NULL;
        CHECK(pthread_join(threads[i], &good) == 0 && good);
    }
    CHECK(lk_thread_runtime == runtime);
}

static int iterators_of_arrays(void)
{
    int count = 0;
    struct list_head *at;
    list_for_each(at, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(at, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_JS_OBJECT && ((JSObject *)header)->class_id == JS_CLASS_ARRAY_ITERATOR)
            count++;
    }
    return count;
}

static LkValue count_iterators(JSContext *realm, LkCallFrame *frame)
{
    (void)realm;
    (void)frame;
    return lk_peek(JS_NewInt32(ctx, iterators_of_arrays()));
}

static void a_loop_over_an_array_makes_no_iterator(void)
{
    give("iterators", lk_own(ctx, lk_new_host_function(ctx, "iterators", 0, count_iterators, false)));
    CHECK(ctx->std_array_iterator);
    CHECK(holds("(() => { for (const k of new Map([[1, 2]]).keys()) k; for (const v of (function* () { yield 1; })()) v; for (const v of new Set([1])) v;"
                " return Object.getPrototypeOf(Object.getPrototypeOf([].values()))[Symbol.iterator].call(5) === 5; })()"));
    CHECK(ctx->std_array_iterator);
    CHECK(holds("(() => { let n = 0; for (const x of [1, 2]) { if (iterators() !== 0) return false; n++; } return n === 2; })()"));
    CHECK(holds("(() => { let n = 0; for (const x of [1, 2].values()) { if (iterators() !== 1) return false; n++; } return n === 2; })()"));
    CHECK(holds("(() => { delete Object.getPrototypeOf(Object.getPrototypeOf([].values()))[Symbol.iterator]; let n = 0; for (const x of [1]) { if (iterators() !== 1) return false; n++; } return n === 1; })()"));
    CHECK(!ctx->std_array_iterator);
}

static bool holds_in(JSContext *realm, const char *source)
{
    JSValue result = JS_Eval(realm, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL);
    bool is_true = JS_IsBool(result) && JS_VALUE_GET_BOOL(result);
    JS_FreeValue(realm, result);
    return is_true;
}

static void a_shared_context_hears_of_elements_in_a_prototype(void)
{
    JSContext *host = lk_context_create(rt, NULL);
    JSContext *shared = lk_context_share(host, JS_UNDEFINED);
    CHECK(shared != NULL);
    CHECK(host->std_array_prototype && shared->std_array_prototype);
    CHECK(host->std_array_iterator && shared->std_array_iterator);
    CHECK(holds_in(shared, "(() => { const a = [1, 2, 3, 4]; a.length = 1; a[a.length] = 5; return a.length === 2 && a[1] === 5; })()"));
    CHECK(holds_in(host, "(() => { 'use strict'; const a = [1, 2, 3, 4]; a.length = 2; Object.defineProperty(a, 'length', { writable: false });"
                         " try { a[2] = 9; } catch (e) { return e instanceof TypeError && a.length === 2 && !(2 in a); } return false; })()"));
    CHECK(holds_in(host, "(() => { Object.defineProperty(Object.prototype, 1, { configurable: true, set(v) { this.caught = v; } }); return true; })()"));
    CHECK(!host->std_array_prototype && !shared->std_array_prototype);
    CHECK(ctx->std_array_prototype);
    CHECK(holds_in(shared, "(() => { const a = [1, 2, 3, 4]; a.length = 1; a[1] = 5; return a.length === 1 && a.caught === 5; })()"));
    CHECK(holds_in(shared, "(() => { Object.getPrototypeOf([].values()).next = () => ({ done: true }); return true; })()"));
    CHECK(!host->std_array_iterator && !shared->std_array_iterator);
    lk_context_release(shared);
    lk_context_destroy(host);
}

typedef struct NotedWork {
    LkAfterCall after_call;
    const char *message;
} NotedWork;

static int works_run;
static int works_run_inside;

static void run_noted(JSContext *context, LkAfterCall *self)
{
    const char *message = ((NotedWork *)self)->message;
    works_run++;
    set_value(context, &context->rt->async_context, JS_NewString(context, message ? message : "none"));
    if (message)
        JS_ThrowTypeError(context, "%s", message);
}

static LkValue leave_nothing(JSContext *context, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

/// Leaves work of its own, some of it from a scope inside, and calls a native function in between.
static LkValue leave_work(JSContext *context, LkCallFrame *frame)
{
    static NotedWork works[4];
    static const char *const messages[] = { NULL, "the first", "the second", "the third" };
    works_run = works_run_inside = 0;
    size_t inner = 0;
    for (int i = 0; i < 4; i++) {
        works[i] = (NotedWork){ .after_call.run = run_noted, .message = messages[i] };
        if (i == 2)
            inner = lk_scope_open(runtime);
        CHECK(lk_after_call_add(runtime, &works[i].after_call));
        if (i == 2)
            lk_scope_close(runtime, inner);
        JS_FreeValue(context, JS_Call(context, lk_decode(frame->argv[0]), JS_UNDEFINED, 0, NULL));
        works_run_inside += works_run;
        CHECK(!JS_HasException(context));
    }
    if (frame->argc > 1) {
        set_value(context, &context->rt->async_context, JS_NewString(context, "its own"));
        JS_ThrowTypeError(context, "its own");
        return LK_EMPTY;
    }
    return LK_UNDEFINED;
}

static bool is_text(JSValue value, const char *expected)
{
    const char *text = JS_ToCString(ctx, value);
    bool is_same = text && !strcmp(text, expected);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, value);
    return is_same;
}

static void work_after_a_call_belongs_to_that_call(void)
{
    JSValue outer = lk_new_host_function(ctx, "outer", 1, leave_work, false);
    JSValue inner = lk_new_host_function(ctx, "inner", 0, leave_nothing, false);
    JSValue between = js_dup(rt->async_context);
    JSValueConst arguments[] = { inner, JS_TRUE };
    for (int throws = 0; throws < 2; throws++) {
        const char *expected = throws ? "its own" : "the first";
        CHECK(JS_IsException(JS_Call(ctx, outer, JS_UNDEFINED, 1 + throws, arguments)));
        CHECK(works_run_inside == 0 && works_run == 4 && !runtime->after_call);
        CHECK(is_text(JS_GetExceptionAsyncContext(rt), expected));
        JSValue error = JS_GetException(ctx);
        CHECK(is_text(JS_GetPropertyStr(ctx, error, "message"), expected));
        JS_FreeValue(ctx, error);
    }
    CHECK(JS_IsUndefined(JS_Call(ctx, inner, JS_UNDEFINED, 0, NULL)));
    set_value(ctx, &rt->async_context, between);
    JS_FreeValue(ctx, inner);
    JS_FreeValue(ctx, outer);
}

RUN_TESTS({ "numbers keep their bits", numbers_keep_their_bits },
    { "work after a call belongs to that call", work_after_a_call_belongs_to_that_call },
    { "a value lives as long as its scope", a_value_lives_as_long_as_its_scope },
    { "an escaped value outlives the inner scope", an_escaped_value_outlives_the_inner_scope },
    { "a host function is called", a_host_function_is_called },
    { "a result outlives the work after the call", a_result_outlives_the_work_after_the_call },
    { "a result is handed over once", a_result_is_handed_over_once },
    { "a call from C goes to the class", a_call_from_c_goes_to_the_class },
    { "a host function runs in the realm it was made in", a_host_function_runs_in_the_realm_it_was_made_in },
    { "a native finalizer waits for the end of the call", a_native_finalizer_waits_for_the_end_of_the_call },
    { "the waiting finalizer has run", the_waiting_finalizer_has_run },
    { "strings cross in both encodings", strings_cross_in_both_encodings },
    { "Latin-1 goes straight into a string", latin1_goes_straight_into_a_string },
    { "a secret is wiped", a_secret_is_wiped },
    { "viewing a rope keeps its count", viewing_a_rope_keeps_its_count },
    { "the state of a realm lives as long as the realm", the_state_of_a_realm_lives_as_long_as_the_realm },
    { "a waiting job keeps its realm", a_waiting_job_keeps_its_realm },
    { "a job can be the last to hold a realm", a_job_can_be_the_last_to_hold_a_realm },
    { "a job that held the last reference reports no realm", a_job_that_held_the_last_reference_reports_no_realm },
    { "a dying realm gets no cleanup job", a_dying_realm_gets_no_cleanup_job },
    { "a registry keeps its realm", a_registry_keeps_its_realm },
    { "an engine without our layer frees the realms of its jobs", an_engine_without_our_layer_frees_the_realms_of_its_jobs },
    { "an engine with waiting jobs and an error goes away", an_engine_with_waiting_jobs_and_an_error_goes_away },
    { "an engine with open scopes goes away", an_engine_with_open_scopes_goes_away },
    { "a cycle behind a native object goes away at exit", a_cycle_behind_a_native_object_goes_away_at_exit },
    { "the object prototype of another realm stays", the_object_prototype_of_another_realm_stays },
    { "every thread has its own engine", every_thread_has_its_own_engine },
    { "a loop over an array makes no iterator", a_loop_over_an_array_makes_no_iterator },
    { "a shared context hears of elements in a prototype", a_shared_context_hears_of_elements_in_a_prototype })
