/// The doors of `engine/doors_host_today.h` and the fields of WebAssembly behind WriteBarrier: each held against a number typed here, against what a script says, or against how many
/// objects live when a ring was let go.
#include "../../engine/quickjs.c"

static int checks, failures;
#define CHECK(...) do { checks++; if (!(__VA_ARGS__)) { failures++; printf("FAIL  %s:%d: %s\n", __func__, __LINE__, #__VA_ARGS__); } } while (0)

static JSRuntime *rt;
static JSContext *ctx;

static JSValue run(const char *source)
{
    JSValue v = JS_Eval(ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v)) {
        JSValue thrown = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, thrown);
        printf("threw: %s\n  in: %.90s\n", text, source);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, thrown);
        failures++;
        return JS_UNDEFINED;
    }
    return v;
}
static void run_away(const char *source) { JS_FreeValue(ctx, run(source)); }
static int number(const char *source)
{
    JSValue v = run(source);
    int32_t n = -1;
    JS_ToInt32(ctx, &n, v);
    JS_FreeValue(ctx, v);
    return n;
}
static int64_t living(void)
{
    JS_RunGC(rt);
    JS_RunGC(rt);
    return js_count_living(rt);
}

static void the_counter(void)
{
    int before = ctx->interrupt_counter;
    ctx->interrupt_counter = 3;
    CHECK(!js_count_down(ctx, 1) && !js_count_has_run_out(ctx));
    CHECK(!js_count_down(ctx, 1) && js_count_down(ctx, 1) && js_count_has_run_out(ctx));
    ctx->interrupt_counter = 100;
    CHECK(!js_count_down(ctx, 99) && js_count_down(ctx, 50) && ctx->interrupt_counter == -49);
    ctx->interrupt_counter = before;
}

static void the_bytes(void)
{
    size_t limit = rt->malloc_state.malloc_limit, before = rt->malloc_state.malloc_size;
    rt->malloc_state.malloc_limit = before + 1001;
    CHECK(js_native_bytes_take(rt, 600) && rt->malloc_state.malloc_size == before + 600);
    CHECK(!js_native_bytes_take(rt, 401) && rt->malloc_state.malloc_size == before + 600);
    CHECK(js_native_bytes_take(rt, 400) && !js_native_bytes_take(rt, 1));
    js_native_bytes_again(rt, 50);
    CHECK(rt->malloc_state.malloc_size == before + 1050);
    js_native_bytes_give(rt, 1050);
    CHECK(rt->malloc_state.malloc_size == before);
    rt->malloc_state.malloc_limit = limit;
}

static void a_frame(void)
{
    JSValue callee = run("(function named() {})");
    const CallFrame *outer = js_top_frame(rt);
    JSNativeFrame room;
    js_native_frame_begin(ctx, &room, callee, true);
    CHECK(js_top_frame(rt) == outer);
    js_native_frame_enter(ctx, &room);
    CHECK(js_top_frame(rt) == js_native_frame(&room) && js_caller_frame(js_top_frame(rt)) == outer);
    CHECK(JS_VALUE_GET_PTR(js_frame_function(js_top_frame(rt))) == JS_VALUE_GET_PTR(callee) && js_top_frame(rt)->is_constructor);
    js_native_frame_leave(ctx, &room);
    CHECK(js_top_frame(rt) == outer);
    JS_FreeValue(ctx, callee);
}

static void a_cell(void)
{
    int64_t before = living();
    JSValue v = JS_NewObject(ctx);
    void *cell = JS_VALUE_GET_PTR(v);
    CHECK(living() == before + 1);
    js_cell_hold(cell);
    CHECK(!js_cell_let_go(cell));
    CHECK(living() == before + 1);
    CHECK(js_cell_let_go(cell));
    js_cell_end(rt, v);
    CHECK(living() == before);
}

static int released;
static void *released_letters, *released_opaque;
static void release(JSRuntime *runtime, void *letters, void *opaque)
{
    released++;
    released_letters = letters;
    released_opaque = opaque;
}
static int wide_released;
static void *wide_letters, *wide_opaque;
static void other_release(JSRuntime *runtime, void *letters, void *opaque)
{
    wide_released++;
    wide_letters = letters;
    wide_opaque = opaque;
}

static void letters_of_somebody_else(void)
{
    static uint8_t narrow[] = "h\xe9llo";
    static uint16_t wide[] = { 0x4f60, 0x597d };
    JSReleaseLetters *by = other_release;
    void *letters = NULL, *opaque = NULL;
    JSValue global = JS_GetGlobalObject(ctx);
    JSString *text = js_text_from_outside(ctx, narrow, 5, false, release, &released);
    CHECK(js_text_length(text) == 5 && !js_text_is_wide(text) && js_text_letters(ctx, text) == narrow);
    CHECK(js_text_outside(text, &by, &letters, &opaque) && by == release && letters == narrow && opaque == &released);
    JS_SetPropertyStr(ctx, global, "outside", JS_MKPTR(JS_TAG_STRING, text));
    CHECK(number("outside === 'h\\xe9llo' && outside.length") == 5);
    text = js_text_from_outside(ctx, wide, 2, true, other_release, &wide_released);
    CHECK(js_text_is_wide(text) && js_text_letters(ctx, text) == wide);
    JS_SetPropertyStr(ctx, global, "wide", JS_MKPTR(JS_TAG_STRING, text));
    CHECK(number("wide === '\\u4f60\\u597d' && wide.length") == 2);
    JSValue own = run("'an own ' + 'text of the engine'.slice(3)");
    CHECK(JS_VALUE_GET_TAG(own) != JS_TAG_STRING || !js_text_outside(JS_VALUE_GET_STRING(own), &by, &letters, &opaque));
    JS_FreeValue(ctx, own);
    CHECK(released == 0 && wide_released == 0);
    run_away("delete globalThis.outside; delete globalThis.wide; 0");
    JS_RunGC(rt);
    CHECK(released == 1 && released_letters == narrow && released_opaque == &released);
    CHECK(wide_released == 1 && wide_letters == wide && wide_opaque == &wide_released);
    JS_FreeValue(ctx, global);
}

static void a_copied_realm(void)
{
    run_away("globalThis.mark = 7; Array.prototype.copied = 'yes'; 0");
    const char *source = "mark === 7 && [].copied === 'yes' && Object.getPrototypeOf([1].map(x => x)) === Array.prototype ? 1 : 0";
    CHECK(number(source) == 1);
    int64_t before = living();
    JSContext *copy = js_realm_copy(ctx, JS_UNDEFINED);
    CHECK(copy && copy != ctx && copy->rt == rt);
    CHECK(copy->interrupt_counter == ctx->interrupt_counter && copy->eval_internal == ctx->eval_internal);
    JSValue v = JS_Eval(copy, source, strlen(source), "copy.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_TAG(v) == JS_TAG_INT && JS_VALUE_GET_INT(v) == 1);
    JS_FreeValue(copy, v);
    JS_RunGC(rt);
    JS_FreeContext(copy);
    CHECK(living() == before);
    JSValue scope = JS_NewObject(ctx);
    copy = js_realm_copy(ctx, scope);
    CHECK(JS_VALUE_GET_PTR(copy->global_var_obj) == JS_VALUE_GET_PTR(scope) && JS_VALUE_GET_PTR(copy->global_obj) == JS_VALUE_GET_PTR(ctx->global_obj));
    JS_FreeContext(copy);
    JS_FreeValue(ctx, scope);
    CHECK(living() == before);
    run_away("delete Array.prototype.copied; delete globalThis.mark; 0");
}

static void the_edges(void)
{
    int64_t before = living();
    JSValue owner = JS_NewObject(ctx), to = JS_NewObject(ctx);
    js_edge_hold(rt, JS_VALUE_GET_PTR(owner), to);
    JS_FreeValue(ctx, to);
    CHECK(living() == before + 2);
    js_edge_drop(rt, to);
    CHECK(living() == before + 1);
    to = JS_NewObject(ctx);
    js_edge_take(rt, JS_VALUE_GET_PTR(owner), to);
    CHECK(living() == before + 2);
    js_edge_drop(rt, to);
    JSContext *realm = js_realm_edge_hold(JS_VALUE_GET_PTR(owner), ctx);
    CHECK(realm == ctx);
    js_realm_edge_drop(realm);
    JS_FreeValue(ctx, owner);
    CHECK(living() == before && !js_is_sweeping(rt));
}

#define FUNCTION "new Uint8Array([0,0x61,0x73,0x6d,1,0,0,0, 1,4,1,0x60,0,0, 3,2,1,0, 7,5,1,1,0x66,0,0, 10,4,1,2,0,11])"
#define IMPORTER "new Uint8Array([0,0x61,0x73,0x6d,1,0,0,0, 1,4,1,0x60,0,0, 2,7,1,1,0x6d,1,0x66,0,0, 7,5,1,1,0x67,0,0])"
#define INSTANCE "new WebAssembly.Instance(new WebAssembly.Module(" FUNCTION "))"

/// Each makes a ring through one kind of field and holds it by `ring`. The number is what the ring answers as long as somebody has it.
static const struct { const char *name, *make, *ask; int answer; } rings[] = {
    { "a value in a table", "ring = { n: 11 }; ring.table = new WebAssembly.Table({ element: 'externref', initial: 3 }); ring.table.set(1, ring)", "ring.table.get(1).n", 11 },
    { "a table that grows", "ring = { n: 12 }; ring.table = new WebAssembly.Table({ element: 'externref', initial: 1 }); ring.table.grow(40, ring)", "ring.table.get(40).table.get(1).n", 12 },
    { "a value put over another", "ring = { n: 13 }; ring.table = new WebAssembly.Table({ element: 'externref', initial: 1 }); ring.table.set(0, { old: 1 }); ring.table.set(0, ring)", "ring.table.get(0).n", 13 },
    { "a global", "ring = { n: 14 }; ring.global = new WebAssembly.Global({ value: 'externref', mutable: true }, ring)", "ring.global.value.n", 14 },
    { "a global that is written", "ring = { n: 15 }; ring.global = new WebAssembly.Global({ value: 'externref', mutable: true }, {}); ring.global.value = ring", "ring.global.value.n", 15 },
    { "the buffer of a memory", "ring = { n: 16, memory: new WebAssembly.Memory({ initial: 1 }) }; ring.memory.buffer.back = ring", "ring.memory.buffer.back.n", 16 },
    { "a memory that has grown", "ring = { n: 17, memory: new WebAssembly.Memory({ initial: 1 }) }; ring.memory.buffer.old = ring; ring.memory.grow(1); ring.memory.buffer.back = ring", "ring.memory.buffer.back.n + ring.memory.buffer.byteLength / 65536", 19 },
    { "a function in a table", "ring = { n: 18, table: new WebAssembly.Table({ element: 'anyfunc', initial: 2 }) }; (() => { const { f } = " INSTANCE ".exports; f.back = ring; ring.table.set(0, f) })()", "ring.table.get(0).back.n", 18 },
    { "a function by itself", "ring = { n: 19 }; ring.f = " INSTANCE ".exports.f; ring.f.back = ring", "ring.f() === undefined && ring.f.back.n", 19 },
    { "the exports of an instance", "ring = { n: 20 }; ring.instance = " INSTANCE "; ring.instance.back = ring", "typeof ring.instance.exports.f === 'function' && ring.instance.back.n", 20 },
    { "a function that is imported", "ring = { n: 21, calls: 0 }; (() => { const f = () => { ring.calls++ }; f.back = ring; ring.g = new WebAssembly.Instance(new WebAssembly.Module(" IMPORTER "), { m: { f } }).exports.g })()",
        "ring.g(), ring.g(), ring.calls + ring.n", 23 },
    { "one instance in another", "ring = { n: 24 }; (() => { const { f } = " INSTANCE ".exports; f.back = ring; ring.g = new WebAssembly.Instance(new WebAssembly.Module(" IMPORTER "), { m: { f } }).exports.g })()",
        "ring.g(), ring.g.back.n", 24 },
};

static void rings_through_webassembly(void)
{
    run_away("globalThis.ring = undefined; { const { f } = " INSTANCE ".exports; f(); new WebAssembly.Memory({ initial: 1 }).buffer; new WebAssembly.Global({ value: 'i32' }, 1); new WebAssembly.Table({ element: 'externref', initial: 1 }).set(0, 1) }");
    for (size_t i = 0; i < countof(rings); i++) {
        run_away(rings[i].make);
        run_away(rings[i].ask);
        run_away("ring = undefined; 0");
        living();
        int64_t before = living();
        run_away(rings[i].make);
        CHECK(living() > before);
        int answer = number(rings[i].ask);
        if (answer != rings[i].answer)
            printf("%s: %d and not %d\n", rings[i].name, answer, rings[i].answer);
        CHECK(answer == rings[i].answer);
        run_away("ring = undefined; 0");
        int64_t after = living();
        if (after != before)
            printf("%s: %d objects are left\n", rings[i].name, (int)(after - before));
        CHECK(after == before);
    }
}

static void the_name_that_waits(void)
{
    JSRuntime *other = JS_NewRuntime();
    JSContext *fresh = JS_NewContext(other);
    JSAtom name = JS_NewAtom(fresh, "WebAssembly");
    JSPlace place;
    CHECK(js_find_own(fresh, JS_VALUE_GET_OBJ(fresh->global_obj), name, &place) && js_place_is_of_wasm(place));
    JS_FreeValue(fresh, JS_GetProperty(fresh, fresh->global_obj, name));
    CHECK(js_find_own(fresh, JS_VALUE_GET_OBJ(fresh->global_obj), name, &place) && !js_place_is_of_wasm(place));
    JS_FreeAtom(fresh, name);
    JS_FreeContext(fresh);
    JS_FreeRuntime(other);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    rt = JS_NewRuntime();
    ctx = JS_NewContext(rt);
    JS_SetMaxStackSize(rt, 0);
    the_counter();
    the_bytes();
    a_frame();
    a_cell();
    letters_of_somebody_else();
    a_copied_realm();
    the_edges();
    rings_through_webassembly();
    the_name_that_waits();
    JS_RunGC(rt);
    js_runtime_begins_to_end(rt);
    CHECK(rt->in_free);
    rt->in_free = false;
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
