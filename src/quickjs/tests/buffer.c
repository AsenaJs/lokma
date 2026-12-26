#include "harness.h"
#include "../glue/buffer.c"
#include "../glue/json.c"

#include <pthread.h>

size_t Bun__stringSyntheticAllocationLimit = UINT32_MAX;

static int freed_globals;
static bool prototype_fails;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void EncodedSlice__freeGlobal(const unsigned char *bytes, size_t length)
{
    freed_globals++;
    free((void *)((uintptr_t)bytes & LK_SLICE_POINTER));
}

LkValue JSBuffer__prototype(JSContext *ctx)
{
    if (prototype_fails) {
        JS_ThrowTypeError(ctx, "no Buffer");
        return LK_EMPTY;
    }
    return js("globalThis.BufferPrototype ||= Object.create(Uint8Array.prototype, { isBuffer: { value: true } })");
}

bool JSC__JSValue__canBeFreedWhilePinned(LkValue value)
{
    JSObject *buffer = buffer_underlying(value);
    return buffer && !buffer->u.array_buffer->shared && array_buffer_is_resizable(buffer->u.array_buffer);
}

enum {
    int8_type = 51,
    uint8_type,
    clamped_type,
    int16_type,
    uint16_type,
    int32_type,
    uint32_type,
    float16_type,
    float32_type,
    float64_type,
    bigint64_type,
    biguint64_type,
    dataview_type,
};

static LkValue global(const char *name)
{
    return js(name);
}

static void forget(const char *name)
{
    JSValue object = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, object, name, JS_UNDEFINED);
    JS_FreeValue(ctx, object);
}

static void element_sizes(void)
{
    const uint64_t sizes[] = { 1, 1, 1, 2, 2, 4, 4, 2, 4, 8, 8, 8, 1 };
    for (int i = 0; i < 13; i++)
        CHECK(JSC__elementSize(int8_type + i) == sizes[i]);
    CHECK(JSC__elementSize(50) == 0);
    CHECK(JSC__elementSize(64) == 0);
}

static void array_buffer_properties(void)
{
    LkValue fixed = js("new ArrayBuffer(6)");
    CHECK(JSC__JSArrayBuffer__byteLength(fixed) == 6);
    CHECK(JSC__JSArrayBuffer__maxByteLength(fixed) == 0);
    CHECK(!JSC__JSArrayBuffer__isDetached(fixed));
    CHECK(!JSC__JSArrayBuffer__isShared(fixed));
    CHECK(!JSC__JSArrayBuffer__isResizableOrGrowableShared(fixed));
    LkValue resizable = js("new ArrayBuffer(2, { maxByteLength: 9 })");
    CHECK(JSC__JSArrayBuffer__maxByteLength(resizable) == 9);
    CHECK(JSC__JSArrayBuffer__isResizableOrGrowableShared(resizable));
    LkValue shared = js("new SharedArrayBuffer(3)");
    CHECK(JSC__JSArrayBuffer__isShared(shared));
    CHECK(JSC__JSArrayBuffer__byteLength(shared) == 3);
    LkValue growable = js("globalThis.growable = new SharedArrayBuffer(3, { maxByteLength: 8 })");
    CHECK(JSC__JSArrayBuffer__isShared(growable));
    CHECK(JSC__JSArrayBuffer__isResizableOrGrowableShared(growable));
    CHECK(JSC__JSArrayBuffer__maxByteLength(growable) == 8);
    CHECK(holds("growable.grow(8), growable.byteLength === 8 && new Uint8Array(growable)[7] === 0"));
    CHECK(JSC__JSArrayBuffer__byteLength(growable) == 8);
    LkValue detached = js("globalThis.gone = new ArrayBuffer(4); gone.transfer(); gone");
    CHECK(JSC__JSArrayBuffer__isDetached(detached));
    CHECK(JSC__JSArrayBuffer__byteLength(detached) == 0);
    forget("growable");
    forget("gone");
}

static void view_properties(void)
{
    LkValue view = js("globalThis.view = new Int16Array(new ArrayBuffer(12), 2, 3)");
    CHECK(JSC__JSArrayBufferView__byteOffsetRaw(view) == 2);
    CHECK(JSC__JSArrayBufferView__byteLengthRaw(view) == 6);
    CHECK(!JSC__JSArrayBufferView__isDetached(view));
    CHECK(!JSC__JSArrayBufferView__isShared(view));
    CHECK(!JSC__JSArrayBufferView__isResizableOrGrowableShared(view));
    CHECK(!JSC__JSArrayBufferView__isOutOfBounds(view));
    CHECK(!JSC__JSArrayBufferView__isAutoLength(view));
    CHECK(JSC__JSArrayBufferView__hasArrayBuffer(view));
    give("buffer", JSC__JSArrayBufferView__buffer(view, ctx));
    CHECK(holds("buffer === view.buffer"));
    size_t length = 0;
    void *bytes = JSC__JSArrayBufferView__bytes(view, &length);
    CHECK(length == 6);
    ((uint8_t *)bytes)[0] = 7;
    CHECK(holds("view[0] === 7"));
    CHECK(Bun__JSValue__getArrayBufferViewByteOffset(view) == 2);
    CHECK(Bun__JSValue__materializeArrayBufferViewBuffer(view));
    give("other", Bun__JSValue__getArrayBufferViewBuffer(view, ctx));
    CHECK(holds("other === view.buffer"));
    CHECK(Bun__JSValue__getArrayBufferViewBuffer(js("({})"), ctx) == LK_EMPTY);
    CHECK(Bun__JSValue__getArrayBufferViewBuffer(LK_NULL, ctx) == LK_EMPTY);
    CHECK(Bun__JSValue__materializeArrayBufferViewBuffer(LK_TRUE));
    CHECK(Bun__JSValue__getArrayBufferViewByteOffset(js("new ArrayBuffer(1)")) == 0);
    LkValue fresh = js("new Uint8Array(3)");
    CHECK(JSC__JSArrayBufferView__hasArrayBuffer(fresh));
    LkValue data = js("new DataView(new ArrayBuffer(8), 3, 4)");
    CHECK(JSC__JSArrayBufferView__byteOffsetRaw(data) == 3);
    CHECK(JSC__JSArrayBufferView__byteLengthRaw(data) == 4);
    LkValue shared = js("new Uint8Array(new SharedArrayBuffer(4))");
    CHECK(JSC__JSArrayBufferView__isShared(shared));
    forget("view");
    forget("buffer");
    forget("other");
}

static void views_that_lost_their_bytes(void)
{
    LkValue view = js("globalThis.view = new Uint32Array(new ArrayBuffer(8), 4); view");
    LkValue data = js("globalThis.data = new DataView(view.buffer, 4); data");
    js("view.buffer.transfer()");
    CHECK(JSC__JSArrayBufferView__isDetached(view));
    CHECK(JSC__JSArrayBufferView__isOutOfBounds(view));
    CHECK(JSC__JSArrayBufferView__byteOffsetRaw(view) == 0);
    CHECK(JSC__JSArrayBufferView__byteLengthRaw(view) == 0);
    CHECK(Bun__JSValue__getArrayBufferViewByteOffset(view) == 0);
    CHECK(JSC__JSArrayBufferView__isOutOfBounds(data));
    size_t length = 1;
    CHECK(JSC__JSArrayBufferView__bytes(data, &length) == NULL && length == 0);
    LkValue tracking = js("globalThis.rab = new ArrayBuffer(8, { maxByteLength: 16 }); new Uint16Array(rab, 2)");
    LkValue fixed = js("new Uint16Array(rab, 2, 3)");
    LkValue window = js("new DataView(rab, 2)");
    CHECK(JSC__JSArrayBufferView__isAutoLength(tracking));
    CHECK(JSC__JSArrayBufferView__isAutoLength(window));
    CHECK(!JSC__JSArrayBufferView__isAutoLength(fixed));
    CHECK(JSC__JSArrayBufferView__isResizableOrGrowableShared(tracking));
    CHECK(JSC__JSArrayBufferView__byteLengthRaw(tracking) == 0);
    JSC__JSArrayBufferView__bytes(tracking, &length);
    CHECK(length == 6);
    JSC__JSArrayBufferView__bytes(window, &length);
    CHECK(length == 6);
    js("rab.resize(3)");
    CHECK(!JSC__JSArrayBufferView__isOutOfBounds(tracking));
    CHECK(JSC__JSArrayBufferView__isOutOfBounds(fixed));
    CHECK(JSC__JSArrayBufferView__byteLengthRaw(fixed) == 6);
    CHECK(Bun__JSValue__getArrayBufferViewByteOffset(fixed) == 0);
    JSC__JSArrayBufferView__bytes(window, &length);
    CHECK(length == 1);
    js("rab.resize(1)");
    CHECK(JSC__JSArrayBufferView__isOutOfBounds(tracking));
    CHECK(JSC__JSArrayBufferView__isOutOfBounds(window));
    CHECK(JSC__JSArrayBufferView__bytes(window, &length) != NULL && length == 0);
    forget("view");
    forget("data");
    forget("rab");
}

static void buffer_sources(void)
{
    LkValue view = js("globalThis.all = new Uint8Array([1, 2, 3, 4, 5]); new Uint8Array(all.buffer, 1, 3)");
    LkValue buffer = js("all.buffer");
    BufferSpan span;
    JSC__BufferSource__contents(view, &span);
    CHECK(span.len == 3 && span.ptr[0] == 2);
    JSC__BufferSource__contents(buffer, &span);
    CHECK(span.len == 5 && span.ptr[4] == 5);
    uint8_t out[8] = { 0 };
    CHECK(JSC__BufferSource__copyBytes(view, out, sizeof(out)) == 3 && out[2] == 4 && out[3] == 0);
    CHECK(JSC__BufferSource__copyBytes(buffer, out, 2) == 2 && out[1] == 2);
    CHECK(JSC__BufferSource__copyBytes(buffer, out, 0) == 0);
    BufferContents *copy = JSC__BufferSource__tryCopyContents(view);
    CHECK(copy && JSC__ArrayBufferContents__byteLength(copy) == 3);
    js("all.fill(9)");
    give("copy", JSC__JSArrayBuffer__tryAdopt(ctx, copy));
    CHECK(holds("String(new Uint8Array(copy)) === '2,3,4'"));
    js("all.buffer.transfer()");
    JSC__BufferSource__contents(view, &span);
    CHECK(span.len == 0);
    JSC__BufferSource__contents(buffer, &span);
    CHECK(span.len == 0);
    CHECK(JSC__BufferSource__copyBytes(view, out, sizeof(out)) == 0);
    copy = JSC__BufferSource__tryCopyContents(view);
    CHECK(copy && JSC__ArrayBufferContents__byteLength(copy) == 0);
    JSC__ArrayBufferContents__delete(copy);
    forget("all");
    forget("copy");
}

static void contents_share_and_clone(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue shared = js("globalThis.shared = new SharedArrayBuffer(4, { maxByteLength: 6 }); shared");
    BufferContents *contents = JSC__JSArrayBuffer__tryShareContents(shared);
    CHECK(contents && JSC__ArrayBufferContents__byteLength(contents) == 4);
    BufferContents *clone = JSC__ArrayBufferContents__tryClone(contents);
    give("first", JSC__JSArrayBuffer__tryAdopt(ctx, contents));
    give("second", JSC__JSArrayBuffer__tryAdopt(ctx, clone));
    CHECK(holds("first instanceof SharedArrayBuffer && first !== shared && first.growable && first.maxByteLength === 6"));
    CHECK(holds("new Uint8Array(first)[1] = 8, new Uint8Array(shared)[1] === 8 && new Uint8Array(second)[1] === 8"));
    contents = JSC__JSArrayBuffer__tryShareContents(shared);
    js("shared = first = second = undefined");
    lk_scope_close(runtime, mark);
    collect();
    give("later", JSC__JSArrayBuffer__tryAdopt(ctx, contents));
    CHECK(holds("new Uint8Array(later)[1] === 8"));
    forget("later");
    CHECK(JSC__JSArrayBuffer__tryShareContents(js("new ArrayBuffer(2)")) == NULL);
    BufferContents *owned = JSC__BufferSource__tryCopyContents(js("new Uint8Array([5, 6])"));
    BufferContents *other = JSC__ArrayBufferContents__tryClone(owned);
    CHECK(JSC__ArrayBufferContents__byteLength(other) == 2);
    give("owned", JSC__JSArrayBuffer__tryAdopt(ctx, owned));
    give("other", JSC__JSArrayBuffer__tryAdopt(ctx, other));
    CHECK(holds("new Uint8Array(owned)[0] = 1, new Uint8Array(other)[0] === 5"));
    CHECK(holds("owned.transfer(4), new Uint8Array(other)[1] === 6"));
    forget("owned");
    forget("other");
}

static int releases;
static void *released_bytes;
static void *released_context;

static void count_release(void *bytes, void *context)
{
    releases++;
    released_bytes = bytes;
    released_context = context;
    free(bytes);
}

static void contents_transfer(void)
{
    LkValue engine = js("globalThis.engine = new Uint8Array([1, 2, 3]).buffer");
    BufferContents *contents = JSC__JSArrayBuffer__tryTransferContents(engine, ctx);
    CHECK(contents && holds("engine.detached"));
    give("moved", JSC__JSArrayBuffer__tryAdopt(ctx, contents));
    CHECK(holds("String(new Uint8Array(moved)) === '1,2,3'"));
    CHECK(JSC__JSArrayBuffer__tryTransferContents(engine, ctx) == NULL);
    CHECK(JSC__JSArrayBuffer__tryTransferContents(js("new SharedArrayBuffer(1)"), ctx) == NULL);
    CHECK(!JS_HasException(ctx));

    uint8_t *external = malloc(4);
    memcpy(external, "abcd", 4);
    releases = 0;
    LkValue wrapped = Bun__makeArrayBufferWithBytesNoCopy(ctx, external, 4, count_release, (void *)7);
    give("wrapped", wrapped);
    contents = JSC__JSArrayBuffer__tryTransferContents(wrapped, ctx);
    CHECK(holds("wrapped.detached") && releases == 0);
    LkValue adopted = JSC__JSArrayBuffer__tryAdopt(ctx, contents);
    give("adopted", adopted);
    BufferSpan span;
    JSC__BufferSource__contents(adopted, &span);
    CHECK(span.ptr == external && span.len == 4 && releases == 0);
    contents = JSC__JSArrayBuffer__tryTransferContents(adopted, ctx);
    JSC__ArrayBufferContents__delete(contents);
    CHECK(releases == 1 && released_context == (void *)7);

    LkValue resizable = js("globalThis.rab = new ArrayBuffer(2, { maxByteLength: 8 }); rab");
    contents = JSC__JSArrayBuffer__tryTransferContents(resizable, ctx);
    give("resized", JSC__JSArrayBuffer__tryAdopt(ctx, contents));
    CHECK(holds("rab.detached && resized.resizable && resized.maxByteLength === 8"));
    CHECK(holds("resized.resize(8), new Uint8Array(resized)[7] === 0 && resized.byteLength === 8"));
    CHECK(holds("resized.resize(0), resized.byteLength === 0"));

    static const char borrowed[] = "xy";
    LkValue view_of_static = Bun__makeArrayBufferWithBytesNoCopy(ctx, borrowed, 2, NULL, NULL);
    contents = JSC__JSArrayBuffer__tryTransferContents(view_of_static, ctx);
    give("copied", JSC__JSArrayBuffer__tryAdopt(ctx, contents));
    CHECK(holds("new Uint8Array(copied)[0] = 1, copied.byteLength === 2"));
    CHECK(borrowed[0] == 'x');
    forget("engine");
    forget("moved");
    forget("wrapped");
    forget("adopted");
    forget("rab");
    forget("resized");
    forget("copied");
}

typedef struct OtherThread {
    BufferContents *contents;
    bool saw;
    int64_t left;
} OtherThread;

static void *other_thread(void *argument)
{
    OtherThread *other = argument;
    JSRuntime *second = lk_runtime_create(NULL);
    LkRuntime *second_runtime = lk_runtime_of(second);
    JSContext *second_ctx = lk_context_create(second, NULL);
    size_t mark = lk_scope_open(second_runtime);
    LkValue buffer = JSC__JSArrayBuffer__tryAdopt(second_ctx, other->contents);
    BufferSpan span;
    JSC__BufferSource__contents(buffer, &span);
    other->saw = span.len == 4 && span.ptr[0] == 42;
    ((uint8_t *)span.ptr)[1] = 43;
    lk_scope_close(second_runtime, mark);
    lk_context_destroy(second_ctx);
    other->left = lk_runtime_destroy(second);
    return NULL;
}

static void shared_memory_crosses_threads(void)
{
    LkValue shared = js("globalThis.shared = new SharedArrayBuffer(4); new Uint8Array(shared)[0] = 42; shared");
    OtherThread other = { .contents = JSC__JSArrayBuffer__tryShareContents(shared), .left = -1 };
    pthread_t thread;
    int created = pthread_create(&thread, NULL, other_thread, &other);
    CHECK(created == 0);
    if (created) {
        JSC__ArrayBufferContents__delete(other.contents);
        return;
    }
    if (pthread_join(thread, NULL))
        abort();
    CHECK(other.saw);
    CHECK(other.left == 0);
    CHECK(holds("new Uint8Array(shared)[1] === 43"));
    forget("shared");
}

static void creating_and_copying_array_buffers(void)
{
    const uint8_t bytes[] = { 3, 1, 4 };
    BufferSpan span = { bytes, 3 };
    give("made", JSC__JSArrayBuffer__tryCreate(ctx, &span));
    CHECK(holds("made instanceof ArrayBuffer && !made.resizable && String(new Uint8Array(made)) === '3,1,4'"));
    BufferSpan empty = { NULL, 0 };
    give("none", JSC__JSArrayBuffer__tryCreate(ctx, &empty));
    CHECK(holds("none.byteLength === 0 && !none.detached"));
    BufferSpan huge = { bytes, (size_t)INT32_MAX + 1 };
    CHECK(JSC__JSArrayBuffer__tryCreate(ctx, &huge) == LK_EMPTY && !JS_HasException(ctx));

    give("resizable", JSC__JSArrayBuffer__tryCreateResizable(ctx, &span, 5));
    CHECK(holds("resizable.resizable && resizable.maxByteLength === 5 && String(new Uint8Array(resizable)) === '3,1,4'"));
    CHECK(holds("resizable.resize(5), String(new Uint8Array(resizable)) === '3,1,4,0,0'"));
    give("zero", JSC__JSArrayBuffer__tryCreateResizable(ctx, &empty, 0));
    CHECK(holds("zero.resizable && zero.maxByteLength === 0"));
    CHECK(JSC__JSArrayBuffer__tryCreateResizable(ctx, &span, 2) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(JSC__JSArrayBuffer__tryCreateResizable(ctx, &span, (uint64_t)INT32_MAX + 1) == LK_EMPTY && !JS_HasException(ctx));

    give("copy", JSC__JSArrayBuffer__tryCopy(js("resizable"), ctx));
    CHECK(holds("!copy.resizable && String(new Uint8Array(copy)) === '3,1,4,0,0'"));
    give("unshared", JSC__JSArrayBuffer__tryCopy(js("new SharedArrayBuffer(2)"), ctx));
    CHECK(holds("unshared instanceof ArrayBuffer && unshared.byteLength === 2"));
    give("empty", JSC__JSArrayBuffer__tryCopy(js("made.transfer(), made"), ctx));
    CHECK(holds("empty.byteLength === 0 && !empty.detached"));
    forget("made");
    forget("none");
    forget("resizable");
    forget("zero");
    forget("copy");
    forget("unshared");
    forget("empty");
}

static void adopting_shared_bytes(void)
{
    freed_globals = 0;
    uint8_t *bytes = malloc(3);
    memcpy(bytes, "abc", 3);
    BufferSpan span = { bytes, 3 };
    give("shared", JSC__JSArrayBuffer__adoptAsShared(ctx, &span, false));
    CHECK(freed_globals == 1);
    CHECK(holds("shared instanceof SharedArrayBuffer && String.fromCharCode(...new Uint8Array(shared)) === 'abc'"));
    bytes = malloc(2);
    memcpy(bytes, "hi", 2);
    span = (BufferSpan){ bytes, 2 };
    give("node", JSC__JSArrayBuffer__adoptAsShared(ctx, &span, true));
    CHECK(holds("node.isBuffer && node.buffer instanceof SharedArrayBuffer && node.length === 2 && node[0] === 104"));
    prototype_fails = true;
    bytes = malloc(2);
    span = (BufferSpan){ bytes, 2 };
    CHECK(JSC__JSArrayBuffer__adoptAsShared(ctx, &span, true) == LK_EMPTY);
    CHECK(threw("TypeError"));
    prototype_fails = false;
    CHECK(freed_globals == 3);
    forget("shared");
    forget("node");
}

static void creating_views(void)
{
    LkValue buffer = js("globalThis.base = new ArrayBuffer(32); base");
    const char *names[] = { "Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array", "Int32Array", "Uint32Array",
        "Float16Array", "Float32Array", "Float64Array", "BigInt64Array", "BigUint64Array", "DataView" };
    uint64_t two = 2;
    for (int i = 0; i < 13; i++) {
        size_t mark = lk_scope_open(runtime);
        give("made", JSC__JSArrayBufferView__create(ctx, int8_type + i, buffer, 8, &two));
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        CHECK(holds("made instanceof globalThis[name] && made.buffer === base && made.byteOffset === 8 && (made.length ?? made.byteLength) === 2"));
        lk_scope_close(runtime, mark);
    }
    uint64_t much = 7;
    CHECK(JSC__JSArrayBufferView__create(ctx, int32_type, buffer, 8, &much) == LK_NULL);
    CHECK(JSC__JSArrayBufferView__create(ctx, int32_type, buffer, 2, &two) == LK_NULL);
    CHECK(JSC__JSArrayBufferView__create(ctx, dataview_type, buffer, 33, &two) == LK_NULL);
    CHECK(JSC__JSArrayBufferView__create(ctx, dataview_type, buffer, 31, &two) == LK_NULL);
    uint64_t huge = UINT64_MAX;
    CHECK(JSC__JSArrayBufferView__create(ctx, uint8_type, buffer, 0, &huge) == LK_NULL);
    CHECK(!JS_HasException(ctx));

    LkValue rab = js("globalThis.rab = new ArrayBuffer(8, { maxByteLength: 32 }); rab");
    give("tracking", JSC__JSArrayBufferView__create(ctx, uint16_type, rab, 2, NULL));
    give("window", JSC__JSArrayBufferView__create(ctx, dataview_type, rab, 2, NULL));
    CHECK(holds("tracking.length === 3 && window.byteLength === 6"));
    CHECK(holds("rab.resize(12), tracking.length === 5 && window.byteLength === 10"));
    uint64_t eight = 8;
    give("beyond", JSC__JSArrayBufferView__create(ctx, uint16_type, rab, 8, &eight));
    CHECK(holds("beyond.length === 0 && beyond[0] === undefined"));
    CHECK(holds("rab.resize(32), beyond.length === 8"));
    CHECK(holds("rab.resize(4), tracking.length === 1"));
    give("behind", JSC__JSArrayBufferView__create(ctx, uint16_type, rab, 16, NULL));
    give("late", JSC__JSArrayBufferView__create(ctx, dataview_type, rab, 16, &eight));
    CHECK(holds("behind.length === 0 && behind[0] === undefined"));
    CHECK(holds("(() => { try { late.getUint8(0) } catch (error) { return error instanceof TypeError || error instanceof RangeError } return false })()"));
    CHECK(holds("rab.resize(32), behind.length === 8"));
    uint64_t past = 9;
    CHECK(JSC__JSArrayBufferView__create(ctx, uint16_type, rab, 16, &past) == LK_NULL);

    LkValue growable = js("globalThis.gsab = new SharedArrayBuffer(4, { maxByteLength: 8 }); gsab");
    give("sharedView", JSC__JSArrayBufferView__create(ctx, uint8_type, growable, 0, NULL));
    CHECK(holds("sharedView.length === 4 && (gsab.grow(8), sharedView.length === 8)"));
    CHECK(JSC__JSArrayBufferView__create(ctx, uint8_type, js("base.transfer(), base"), 0, &two) == LK_NULL);

    BufferContents *contents = JSC__BufferSource__tryCopyContents(js("new Uint8Array([1, 0, 2, 0])"));
    give("ofContents", JSC__JSArrayBufferView__createOfContents(ctx, uint16_type, contents, 0, 2));
    CHECK(holds("ofContents instanceof Uint16Array && String(ofContents) === '1,2'"));
    contents = JSC__BufferSource__tryCopyContents(js("new Uint8Array(4)"));
    CHECK(JSC__JSArrayBufferView__createOfContents(ctx, uint16_type, contents, 0, 3) == LK_NULL);
    contents = JSC__JSArrayBuffer__tryShareContents(growable);
    give("sharedContents", JSC__JSArrayBufferView__createOfContents(ctx, uint8_type, contents, 1, 2));
    CHECK(holds("sharedContents.buffer instanceof SharedArrayBuffer && sharedContents.length === 2"));
    forget("base");
    forget("made");
    forget("rab");
    forget("tracking");
    forget("window");
    forget("beyond");
    forget("behind");
    forget("late");
    forget("gsab");
    forget("sharedView");
    forget("ofContents");
    forget("sharedContents");
}

static void creating_typed_arrays(void)
{
    const uint8_t bytes[] = { 1, 0, 2, 0, 3 };
    BufferSpan span = { bytes, 5 };
    give("made", JSC__JSTypedArray__createFromBytes(ctx, uint16_type, &span));
    CHECK(holds("made instanceof Uint16Array && String(made) === '1,2' && made.buffer.byteLength === 4"));
    BufferSpan empty = { NULL, 0 };
    give("none", JSC__JSTypedArray__createFromBytes(ctx, float64_type, &empty));
    CHECK(holds("none instanceof Float64Array && none.length === 0"));
    BufferSpan huge = { bytes, (size_t)INT32_MAX + 1 };
    CHECK(JSC__JSTypedArray__createFromBytes(ctx, uint8_type, &huge) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.message === 'Out of memory'"));

    give("copy", JSC__JSTypedArray__copy(js("globalThis.source = new BigInt64Array([1n, -2n, 3n]).subarray(1)"), ctx));
    CHECK(holds("copy instanceof BigInt64Array && copy.buffer !== source.buffer && copy.byteOffset === 0 && String(copy) === '-2,3'"));
    give("gone", JSC__JSTypedArray__copy(js("source.buffer.transfer(), source"), ctx));
    CHECK(holds("gone instanceof BigInt64Array && gone.length === 0"));
    forget("made");
    forget("none");
    forget("copy");
    forget("source");
    forget("gone");
}

static void undetachable_buffers(void)
{
    BufferNative *native = JSC__ArrayBuffer__createUndetachable(ctx, 8);
    BufferDescription out;
    JSC__ArrayBuffer__asBunArrayBuffer(native, &out);
    CHECK(out.len == 8 && out.byte_len == 8 && out.cell_type == 50 && !out.shared && !out.resizable && !out.pinned && out._value == 0);
    CHECK(out.ptr[7] == 0);
    out.ptr[0] = 5;
    give("state", JSC__ArrayBuffer__toJS(native, ctx));
    CHECK(holds("state instanceof ArrayBuffer && new Uint8Array(state)[0] === 5"));
    CHECK(JSC__ArrayBuffer__toJS(native, ctx) == global("state"));
    BufferContents *contents = JSC__JSArrayBuffer__tryTransferContents(global("state"), ctx);
    CHECK(contents && holds("!state.detached"));
    JSC__ArrayBufferContents__delete(contents);
    js("globalThis.taken = state.transfer(2)");
    CHECK(out.ptr[0] == 5);
    CHECK(JSC__ArrayBuffer__toJS(native, ctx) != global("state"));
    give("again", JSC__ArrayBuffer__toJS(native, ctx));
    CHECK(holds("new Uint8Array(again)[0] === 5 && again.byteLength === 8"));
    JSC__ArrayBuffer__ref(native);
    JSC__ArrayBuffer__deref(native);
    out.ptr[1] = 6;
    CHECK(holds("new Uint8Array(again)[1] === 6"));
    JSC__ArrayBuffer__deref(native);
    CHECK(holds("new Uint8Array(again)[0] === 5"));

    BufferNative *empty = JSC__ArrayBuffer__createUndetachable(ctx, 0);
    give("nothing", JSC__ArrayBuffer__toJS(empty, ctx));
    CHECK(holds("nothing.byteLength === 0"));
    JSC__ArrayBuffer__deref(empty);
    BufferNative *kept = JSC__ArrayBuffer__createUndetachable(ctx, 4);
    CHECK(JSC__ArrayBuffer__toJS(kept, ctx) != LK_EMPTY);
    JSC__ArrayBuffer__deref(kept);
    CHECK(JSC__ArrayBuffer__createUndetachable(ctx, (size_t)INT32_MAX + 1) == NULL);
    CHECK(threw("RangeError"));

    void *start = NULL;
    BufferNative *filled = JSC__ArrayBuffer__tryCreateUninitialized(4, &start);
    memcpy(start, "\1\2\3\4", 4);
    give("filled", JSC__ArrayBuffer__toJS(filled, ctx));
    CHECK(holds("String(new Uint8Array(filled)) === '1,2,3,4'"));
    CHECK(JSC__ArrayBuffer__toJS(filled, ctx) == global("filled"));
    JSC__ArrayBuffer__deref(filled);
    CHECK(holds("new Uint8Array(filled)[3] === 4"));
    forget("filled");
    JSC__ArrayBuffer__deref(JSC__ArrayBuffer__tryCreateUninitialized(4, &start));
    CHECK(JSC__ArrayBuffer__tryCreateUninitialized((size_t)INT32_MAX + 1, &start) == NULL);
    forget("state");
    forget("taken");
    forget("again");
    forget("nothing");
}

static void array_buffers_that_native_code_holds(void)
{
    js("globalThis.held = new ArrayBuffer(4); new Uint8Array(held)[0] = 3");
    BufferNative *native = lk_array_buffer_ref(ctx, global("held"));
    BufferDescription out;
    JSC__ArrayBuffer__asBunArrayBuffer(native, &out);
    CHECK(out.len == 4 && out.byte_len == 4 && out.cell_type == 50 && !out.shared && !out.resizable && out.ptr[0] == 3);
    out.ptr[1] = 4;
    CHECK(holds("new Uint8Array(held)[1] === 4"));
    js("new Uint8Array(held)[2] = 5");
    CHECK(out.ptr[2] == 5);
    CHECK(JSC__ArrayBuffer__toJS(native, ctx) == global("held"));
    JSC__ArrayBuffer__ref(native);
    js("globalThis.moved = held.transfer()");
    JSC__ArrayBuffer__asBunArrayBuffer(native, &out);
    CHECK(out.len == 0 && out.byte_len == 0 && out.ptr == (char *)buffer_empty_byte);
    CHECK(JSC__ArrayBuffer__toJS(native, ctx) == global("held"));
    forget("held");
    give("back", JSC__ArrayBuffer__toJS(native, ctx));
    CHECK(holds("back.detached && back.byteLength === 0"));
    JSC__ArrayBuffer__deref(native);
    JSC__ArrayBuffer__deref(native);
    forget("back");
    forget("moved");
}

static void *a_runtime_that_ends(void *argument)
{
    BufferNative **held = argument;
    JSRuntime *own = lk_runtime_create(NULL);
    JSContext *realm = lk_context_create(own, NULL);
    size_t mark = lk_scope_open(lk_runtime_of(own));
    *held = lk_array_buffer_ref(realm, lk_own(realm, JS_NewArrayBufferCopy(realm, (const uint8_t *)"ab", 2)));
    lk_scope_close(lk_runtime_of(own), mark);
    lk_context_destroy(realm);
    return lk_runtime_destroy(own) ? argument : NULL;
}

static void an_array_buffer_reference_outlives_its_runtime(void)
{
    BufferNative *native = NULL;
    pthread_t thread;
    void *left = &thread;
    if (pthread_create(&thread, NULL, a_runtime_that_ends, &native) || pthread_join(thread, &left))
        abort();
    CHECK(!left);
    BufferDescription out;
    JSC__ArrayBuffer__asBunArrayBuffer(native, &out);
    CHECK(out.len == 0 && out.byte_len == 0 && out.ptr == (char *)buffer_empty_byte);
    JSC__ArrayBuffer__deref(native);
}

static void as_array_buffer(void)
{
    BufferDescription out;
    const char *names[] = { "Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array", "Int32Array", "Uint32Array",
        "Float16Array", "Float32Array", "Float64Array", "BigInt64Array", "BigUint64Array" };
    for (int i = 0; i < 12; i++) {
        size_t mark = lk_scope_open(runtime);
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        LkValue view = js("globalThis.view = new globalThis[name](new ArrayBuffer(32), 8, 2)");
        CHECK(JSC__JSValue__asArrayBuffer(view, ctx, &out));
        CHECK(out.cell_type == int8_type + i && out.len == 2 && out.byte_len == 2 * JSC__elementSize(int8_type + i));
        CHECK(out._value == (int64_t)view && !out.shared && !out.resizable && !out.pinned && out.ptr);
        lk_scope_close(runtime, mark);
    }
    CHECK(JSC__JSValue__asArrayBuffer(js("new DataView(new ArrayBuffer(8), 1)"), ctx, &out));
    CHECK(out.cell_type == dataview_type && out.len == 7 && out.byte_len == 7);
    CHECK(JSC__JSValue__asArrayBuffer(js("new ArrayBuffer(3)"), ctx, &out));
    CHECK(out.cell_type == 50 && out.len == 3 && out.byte_len == 3);
    CHECK(JSC__JSValue__asArrayBuffer(js("new SharedArrayBuffer(3, { maxByteLength: 4 })"), ctx, &out));
    CHECK(out.cell_type == 50 && out.shared && out.resizable);
    CHECK(JSC__JSValue__asArrayBuffer(js("class Own extends Uint8Array {}; new Own(2)"), ctx, &out));
    CHECK(out.cell_type == uint8_type && out.len == 2);
    CHECK(JSC__JSValue__asArrayBuffer(js("new Uint8Array(0)"), ctx, &out) && out.ptr && !out.len);
    CHECK(JSC__JSValue__asArrayBuffer(js("globalThis.gone = new Uint8Array(4); gone.buffer.transfer(); gone"), ctx, &out));
    CHECK(!out.ptr && !out.len && !out.byte_len);
    CHECK(JSC__JSValue__asArrayBuffer(js("gone.buffer"), ctx, &out) && !out.ptr && !out.len);
    CHECK(JSC__JSValue__asArrayBuffer(js("globalThis.rab = new ArrayBuffer(8, { maxByteLength: 8 }); globalThis.cut = new Uint8Array(rab, 4, 4); rab.resize(2); cut"), ctx, &out));
    CHECK(out.ptr && !out.len && out.resizable);
    const char *others[] = { "({})", "[1]", "'text'", "1", "null", "undefined", "(function () {})", "new Proxy(new Uint8Array(1), {})", "Symbol()", "10n" };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        size_t mark = lk_scope_open(runtime);
        CHECK(!JSC__JSValue__asArrayBuffer(js(others[i]), ctx, &out));
        lk_scope_close(runtime, mark);
    }
    CHECK(!JSC__JSValue__asArrayBuffer(LK_EMPTY, ctx, &out));
    CHECK(!JS_HasException(ctx));
    forget("view");
    forget("gone");
    forget("rab");
    forget("cut");
}

static void pins_keep_the_memory(void)
{
    LkValue view = js("globalThis.pinned = new Uint8Array([1, 2, 3]); pinned");
    LkValue buffer = js("pinned.buffer");
    BufferDescription out;
    JSC__JSValue__asArrayBuffer(view, ctx, &out);
    CHECK(JSC__JSValue__pinArrayBuffer(view));
    CHECK(JSC__JSValue__pinArrayBuffer(buffer));
    BufferContents *contents = JSC__JSArrayBuffer__tryTransferContents(buffer, ctx);
    CHECK(contents && holds("!pinned.buffer.detached"));
    JSC__ArrayBufferContents__delete(contents);
    CHECK(holds("pinned.buffer.transfer(0).byteLength === 0 && !pinned.buffer.detached && pinned.length === 3"));
    JS_DetachArrayBuffer(ctx, lk_decode(buffer));
    CHECK(holds("pinned.buffer.detached"));
    collect();
    CHECK(out.ptr[0] == 1 && out.ptr[2] == 3);
    out.ptr[0] = 9;
    JSC__JSValue__unpinArrayBuffer(buffer);
    CHECK(out.ptr[1] == 2);
    JSC__JSValue__unpinArrayBuffer(view);

    releases = 0;
    uint8_t *moved = malloc(2);
    memcpy(moved, "\4\5", 2);
    view = Bun__makeTypedArrayWithBytesNoCopy(ctx, 2, moved, 2, count_release, NULL);
    give("pinned", view);
    JSC__JSValue__asArrayBuffer(view, ctx, &out);
    CHECK(JSC__JSValue__pinArrayBuffer(view));
    js("globalThis.destination = pinned.buffer.transfer(64)");
    CHECK(holds("!pinned.buffer.detached && destination.byteLength === 64 && new Uint8Array(destination).join().startsWith('4,5,0')"));
    CHECK(holds("pinned[0] = 8, new Uint8Array(destination)[0] === 4"));
    LkValue destination = js("pinned.buffer");
    CHECK(JSC__JSValue__pinArrayBuffer(destination));
    JS_DetachArrayBuffer(ctx, lk_decode(destination));
    js("destination = undefined");
    collect();
    CHECK(releases == 0 && out.ptr[1] == 5);
    JSC__JSValue__unpinArrayBuffer(view);
    CHECK(releases == 0 && out.ptr[1] == 5);
    JSC__JSValue__unpinArrayBuffer(destination);
    CHECK(releases == 1);
    CHECK(JSC__JSValue__asArrayBuffer(view, ctx, &out) && !out.ptr);
    CHECK(!JSC__JSValue__pinArrayBuffer(view));
    JSC__JSValue__unpinArrayBuffer(view);

    view = js("globalThis.pinned = new Uint8Array([6, 7]); pinned");
    CHECK(JSC__JSValue__pinArrayBuffer(view));
    CHECK(holds("[pinned.buffer.transfer(), pinned.buffer.transferToFixedLength(1), pinned.buffer.transferToImmutable()].map(b => new Uint8Array(b).join()).join('|') === '6,7|6|6,7'"));
    CHECK(holds("!pinned.buffer.detached && !pinned.buffer.immutable"));
    JSC__JSValue__unpinArrayBuffer(view);
    CHECK(holds("globalThis.destination = pinned.buffer.transfer(), pinned.buffer.detached && new Uint8Array(destination).join() === '6,7'"));
    view = js("globalThis.pinned = new Uint8Array(new ArrayBuffer(2, { maxByteLength: 8 })); pinned");
    CHECK(JSC__JSValue__pinArrayBuffer(view));
    CHECK(holds("(b => b.resizable && b.maxByteLength === 8 && b.byteLength === 5)(pinned.buffer.transfer(5)) && pinned.length === 2"));
    js("pinned.buffer.transfer(9)");
    CHECK(threw("RangeError"));
    JSC__JSValue__unpinArrayBuffer(view);
    LkValue again = js("globalThis.kept = new Uint8Array([8]); kept");
    CHECK(JSC__JSValue__pinArrayBuffer(again));
    JSC__JSValue__unpinArrayBuffer(again);
    contents = JSC__JSArrayBuffer__tryTransferContents(js("kept.buffer"), ctx);
    CHECK(contents && holds("kept.buffer.detached"));
    JSC__ArrayBufferContents__delete(contents);

    releases = 0;
    uint8_t *external = malloc(2);
    memcpy(external, "ok", 2);
    LkValue wrapped = Bun__makeArrayBufferWithBytesNoCopy(ctx, external, 2, count_release, NULL);
    give("wrapped", wrapped);
    CHECK(JSC__JSValue__pinArrayBuffer(wrapped));
    js("wrapped.transfer(16)");
    CHECK(releases == 0 && external[0] == 'o');
    JSC__JSValue__unpinArrayBuffer(wrapped);
    CHECK(releases == 0 && holds("!wrapped.detached"));
    js("wrapped.transfer(16)");
    CHECK(releases == 1);

    CHECK(!JSC__JSValue__pinArrayBuffer(js("({})")));
    CHECK(!JSC__JSValue__pinArrayBuffer(LK_NULL));
    JSC__JSValue__unpinArrayBuffer(js("({})"));
    JSC__JSValue__unpinArrayBuffer(LK_UNDEFINED);
    JSC__JSValue__unpinArrayBuffer(js("new Uint8Array(1)"));
    forget("pinned");
    forget("destination");
    forget("kept");
    forget("wrapped");
}

static void pins_of_resizable_and_shared(void)
{
    LkValue view = js("globalThis.rab = new ArrayBuffer(4, { maxByteLength: 1024 }); globalThis.over = new Uint8Array(rab); over.set([1, 2, 3, 4]); over");
    BufferDescription out;
    JSC__JSValue__asArrayBuffer(view, ctx, &out);
    CHECK(JSC__JSValue__pinArrayBuffer(view));
    CHECK(holds("rab.resize(1024), over.length === 1024 && over[3] === 4 && over[1023] === 0"));
    CHECK(holds("rab.resize(2), over.length === 2 && over[1] === 2"));
    CHECK(holds("rab.resize(0), over.length === 0"));
    CHECK(holds("rab.resize(3), String(over) === '0,0,0'"));
    CHECK(out.ptr[3] == 4);
    JSC__JSValue__unpinArrayBuffer(view);
    CHECK(holds("rab.resize(600), over.length === 600"));

    LkValue shared = js("new Uint8Array(new SharedArrayBuffer(2))");
    CHECK(JSC__JSValue__pinArrayBuffer(shared));
    JSC__JSValue__unpinArrayBuffer(shared);
    for (int i = 0; i < 40; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue many = js("new Uint8Array(1)");
        CHECK(JSC__JSValue__pinArrayBuffer(many));
        if (i % 2)
            JSC__JSValue__unpinArrayBuffer(many);
        lk_scope_close(runtime, mark);
    }
    CHECK(JSC__JSValue__pinArrayBuffer(js("globalThis.leftPinned = new ArrayBuffer(1, { maxByteLength: 2 }); leftPinned")));
    CHECK(holds("leftPinned.resize(2), leftPinned.byteLength === 2"));
    forget("rab");
    forget("over");
    forget("leftPinned");
}

static void pins_outlive_the_value(void)
{
    const char *made[] = { "new Uint8Array(new ArrayBuffer(4))", "new DataView(new SharedArrayBuffer(4))", "new ArrayBuffer(4)", "new SharedArrayBuffer(4)" };
    for (int i = 0; i < 4; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue value = js(made[i]);
        CHECK(JSC__JSValue__pinArrayBuffer(value));
        CHECK(JSC__JSValue__pinArrayBuffer(value));
        lk_scope_close(runtime, mark);
        collect();
        JSC__JSValue__unpinArrayBuffer(value);
        JSC__JSValue__unpinArrayBuffer(value);
    }
}

static size_t retired_by(LkValue buffer)
{
    BufferGuard *guard = buffer_guard_of(buffer_storage(buffer));
    size_t count = 0;
    for (BufferRetired *retired = guard ? guard->retired : NULL; retired; retired = retired->next)
        count++;
    return count;
}

static void a_pin_retains_only_what_it_saw(void)
{
    LkValue buffer = js("globalThis.rab = new ArrayBuffer(4096, { maxByteLength: 8192 }); rab");
    BufferSpan first;
    CHECK(JSC__JSValue__pinArrayBuffer(buffer));
    JSC__BufferSource__contents(buffer, &first);
    ((uint8_t *)first.ptr)[0] = 1;
    js("for (let i = 0; i < 100; i++) rab.resize(i % 2 ? 4096 : 8192)");
    CHECK(retired_by(buffer) == 1);
    CHECK(first.ptr[0] == 1);
    CHECK(JSC__JSValue__pinArrayBuffer(buffer));
    BufferSpan second;
    JSC__BufferSource__contents(buffer, &second);
    js("for (let i = 0; i < 100; i++) rab.resize(i % 2 ? 4096 : 8192)");
    CHECK(retired_by(buffer) == 2);
    CHECK(first.ptr[0] == 1 && second.ptr[0] == 1);
    JSC__JSValue__unpinArrayBuffer(buffer);
    JSC__JSValue__unpinArrayBuffer(buffer);
    CHECK(retired_by(buffer) == 0);
    CHECK(holds("new Uint8Array(rab)[0] === 1"));
    forget("rab");
}

static void shared_memory_that_cannot_be_allocated(void)
{
    CHECK(lk_shared_alloc(SIZE_MAX) == NULL);
    CHECK(lk_engine_shared_alloc(rt, SIZE_MAX) == NULL);
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.message === 'Out of memory'"));
}

static bool fails_for_lack_of_memory(EncodedSlice slice)
{
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 32 * 1024);
    LkValue result = EncodedSlice__toJSONObject(&slice, ctx);
    JS_SetMemoryLimit(rt, 0);
    return result == LK_EMPTY && threw("RangeError") && holds("thrown.code === 'ERR_MEMORY_ALLOCATION_FAILED'");
}

static void json_without_the_memory_for_it(void)
{
    size_t length = 256 * 1024;
    uint8_t *narrow = malloc(length);
    memset(narrow, 0xe9, length);
    narrow[0] = narrow[length - 1] = '"';
    CHECK(fails_for_lack_of_memory((EncodedSlice){ narrow, length }));
    uint16_t *wide = malloc(length * sizeof(*wide));
    for (size_t i = 0; i < length; i++)
        wide[i] = 0x4e2d;
    wide[0] = wide[length - 1] = '"';
    CHECK(fails_for_lack_of_memory((EncodedSlice){ (const unsigned char *)((uintptr_t)wide | LK_SLICE_UTF16), length }));
    free(narrow);
    free(wide);
}

static void many_pins_at_once(void)
{
    enum { count = 3000 };
    static LkValue values[count];
    give("held", js("Array.from({ length: 3000 }, () => new Uint8Array(1))"));
    for (int i = 0; i < count; i++) {
        char source[32];
        snprintf(source, sizeof(source), "held[%d]", i);
        values[i] = js(source);
        CHECK(JSC__JSValue__pinArrayBuffer(values[i]));
    }
    BufferState *state = buffer_state(rt);
    size_t before = state->pin_count;
    CHECK(before >= count);
    for (int i = 0; i < count; i += 3)
        JSC__JSValue__unpinArrayBuffer(values[i]);
    CHECK(state->pin_count == before - 1000);
    bool all_found = true;
    for (int i = 0; i < count; i++)
        all_found &= (buffer_find_pin(state, values[i]) != NULL) == (i % 3 != 0);
    CHECK(all_found);
    for (int i = count; i-- > 0;)
        if (i % 3)
            JSC__JSValue__unpinArrayBuffer(values[i]);
    CHECK(state->pin_count == before - count);
    forget("held");
}

static void extents_and_borrows(void)
{
    uint8_t *bytes;
    size_t length;
    JSC__JSValue__arrayBufferExtent(js("new Uint8Array(new ArrayBuffer(8), 2, 3)"), &bytes, &length);
    CHECK(bytes && length == 3);
    JSC__JSValue__arrayBufferExtent(js("new ArrayBuffer(5)"), &bytes, &length);
    CHECK(bytes && length == 5);
    JSC__JSValue__arrayBufferExtent(js("globalThis.gone = new ArrayBuffer(5); gone.transfer(); gone"), &bytes, &length);
    CHECK(!bytes && !length);
    JSC__JSValue__arrayBufferExtent(js("globalThis.rab = new ArrayBuffer(8, { maxByteLength: 8 }); globalThis.cut = new Uint8Array(rab, 4, 4); rab.resize(2); cut"), &bytes, &length);
    CHECK(!bytes && !length);
    JSC__JSValue__arrayBufferExtent(js("({})"), &bytes, &length);
    CHECK(!bytes && !length);

    const uint8_t *borrowed;
    LkValue view = js("globalThis.lent = new Uint8Array([1, 2, 3]); lent");
    CHECK(JSC__JSValue__borrowBytesForOffThread(view, &borrowed, &length) == 2);
    CHECK(length == 3 && borrowed[2] == 3);
    js("lent.buffer.transfer(0)");
    CHECK(borrowed[2] == 3 && holds("lent.length === 3"));
    JSC__JSValue__unpinArrayBuffer(view);
    js("lent.buffer.transfer(0)");
    CHECK(JSC__JSValue__borrowBytesForOffThread(view, &borrowed, &length) == 0);
    LkValue buffer = js("new ArrayBuffer(2)");
    CHECK(JSC__JSValue__borrowBytesForOffThread(buffer, &borrowed, &length) == 2 && length == 2);
    JSC__JSValue__unpinArrayBuffer(buffer);
    CHECK(JSC__JSValue__borrowBytesForOffThread(js("gone"), &borrowed, &length) == 0);
    CHECK(JSC__JSValue__borrowBytesForOffThread(js("new ArrayBuffer(3, { maxByteLength: 4 })"), &borrowed, &length) == 1 && length == 3);
    CHECK(JSC__JSValue__borrowBytesForOffThread(js("new Uint8Array(rab)"), &borrowed, &length) == 1 && length == 2);
    LkValue shared = js("new SharedArrayBuffer(4)");
    CHECK(JSC__JSValue__borrowBytesForOffThread(shared, &borrowed, &length) == 2 && length == 4);
    JSC__JSValue__unpinArrayBuffer(shared);
    CHECK(JSC__JSValue__borrowBytesForOffThread(js("'text'"), &borrowed, &length) == 0);
    forget("gone");
    forget("rab");
    forget("cut");
    forget("lent");
}

static void arrays_for_rust(void)
{
    LkValue uninitialized = JSC__JSValue__createUninitializedUint8Array(ctx, 3);
    BufferSpan span;
    JSC__BufferSource__contents(uninitialized, &span);
    CHECK(span.len == 3);
    memset((void *)span.ptr, 7, 3);
    give("made", uninitialized);
    CHECK(holds("Object.getPrototypeOf(made) === Uint8Array.prototype && String(made) === '7,7,7'"));
    give("empty", JSC__JSValue__createUninitializedUint8Array(ctx, 0));
    CHECK(holds("empty.length === 0"));
    CHECK(JSC__JSValue__createUninitializedUint8Array(ctx, (size_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));

    void *bytes = NULL;
    give("uint8", Bun__allocUint8ArrayForCopy(ctx, 2, &bytes));
    memcpy(bytes, "\1\2", 2);
    CHECK(holds("!uint8.isBuffer && String(uint8) === '1,2'"));
    give("node", Bun__allocArrayBufferForCopy(ctx, 2, &bytes));
    memcpy(bytes, "\3\4", 2);
    CHECK(holds("node.isBuffer && node instanceof Uint8Array && String(node) === '3,4'"));
    CHECK(Bun__allocUint8ArrayForCopy(ctx, (size_t)INT32_MAX + 1, &bytes) == LK_EMPTY);
    CHECK(threw("RangeError"));

    give("plain", Bun__createArrayBufferForCopy(ctx, "\5\6", 2));
    CHECK(holds("plain instanceof ArrayBuffer && String(new Uint8Array(plain)) === '5,6'"));
    give("none", Bun__createArrayBufferForCopy(ctx, "", 0));
    CHECK(holds("none.byteLength === 0"));
    CHECK(Bun__createArrayBufferForCopy(ctx, "", (size_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));

    give("copy", Bun__createUint8ArrayForCopy(ctx, "\7\10", 2, false));
    CHECK(holds("!copy.isBuffer && String(copy) === '7,8'"));
    give("buffer", Bun__createUint8ArrayForCopy(ctx, "\11", 1, true));
    CHECK(holds("buffer.isBuffer && buffer[0] === 9"));
    prototype_fails = true;
    CHECK(Bun__createUint8ArrayForCopy(ctx, "\11", 1, true) == LK_EMPTY);
    CHECK(threw("TypeError"));
    prototype_fails = false;

    give("floats", Bun__createTypedArrayForCopy(ctx, 9, (const float[]){ 1.5f, -2 }, 8));
    CHECK(holds("floats instanceof Float32Array && String(floats) === '1.5,-2'"));
    give("odd", Bun__createTypedArrayForCopy(ctx, 5, "\1\0\2", 3));
    CHECK(holds("odd instanceof Uint16Array && odd.length === 1 && odd.buffer.byteLength === 3"));
    give("zeroed", Bun__createTypedArrayForCopy(ctx, 6, NULL, 4));
    CHECK(holds("zeroed instanceof Int32Array && zeroed[0] === 0"));
    CHECK(Bun__createTypedArrayForCopy(ctx, 2, "", (size_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    forget("made");
    forget("empty");
    forget("uint8");
    forget("node");
    forget("plain");
    forget("none");
    forget("copy");
    forget("buffer");
    forget("floats");
    forget("odd");
    forget("zeroed");
}

static void memory_without_a_copy(void)
{
    releases = 0;
    uint8_t *bytes = malloc(4);
    memcpy(bytes, "\1\2\3\4", 4);
    give("wrapped", Bun__makeArrayBufferWithBytesNoCopy(ctx, bytes, 4, count_release, (void *)11));
    CHECK(holds("String(new Uint8Array(wrapped)) === '1,2,3,4'"));
    bytes[0] = 8;
    CHECK(holds("new Uint8Array(wrapped)[0] === 8"));
    CHECK(releases == 0);
    forget("wrapped");

    uint16_t *units = malloc(6);
    units[0] = 1;
    units[1] = 2;
    units[2] = 3;
    size_t mark = lk_scope_open(runtime);
    give("typed", Bun__makeTypedArrayWithBytesNoCopy(ctx, 5, units, 6, count_release, (void *)12));
    CHECK(holds("typed instanceof Uint16Array && String(typed) === '1,2,3'"));
    lk_scope_close(runtime, mark);

    uint8_t *grown = malloc(2);
    memcpy(grown, "\5\6", 2);
    int before = releases;
    give("source", Bun__makeArrayBufferWithBytesNoCopy(ctx, grown, 2, count_release, (void *)13));
    CHECK(holds("globalThis.longer = source.transfer(5), String(new Uint8Array(longer)) === '5,6,0,0,0'"));
    CHECK(releases == before + 1 && released_context == (void *)13);

    uint8_t *odd = malloc(5);
    give("short", Bun__makeTypedArrayWithBytesNoCopy(ctx, 6, odd, 5, count_release, NULL));
    CHECK(holds("short.length === 1 && short.buffer.byteLength === 5"));

    static const uint8_t constant[2] = { 1, 2 };
    give("borrowed", Bun__makeArrayBufferWithBytesNoCopy(ctx, constant, 2, NULL, NULL));
    CHECK(holds("borrowed.transfer(3).byteLength === 3 && borrowed.detached"));

    before = releases;
    give("nothing", Bun__makeArrayBufferWithBytesNoCopy(ctx, NULL, 0, count_release, (void *)14));
    CHECK(holds("nothing.byteLength === 0 && !nothing.detached"));
    CHECK(holds("nothing.transfer(), true"));
    CHECK(releases == before + 1 && released_bytes == NULL && released_context == (void *)14);

    before = releases;
    uint8_t *large = malloc(1);
    CHECK(Bun__makeArrayBufferWithBytesNoCopy(ctx, large, (size_t)INT32_MAX + 1, count_release, (void *)15) == LK_EMPTY);
    CHECK(releases == before + 1 && released_context == (void *)15);
    CHECK(threw("RangeError"));
    large = malloc(1);
    CHECK(Bun__makeTypedArrayWithBytesNoCopy(ctx, 2, large, (size_t)INT32_MAX + 1, count_release, NULL) == LK_EMPTY);
    CHECK(releases == before + 2);
    CHECK(threw("RangeError"));
    CHECK(Bun__makeArrayBufferWithBytesNoCopy(ctx, constant, (size_t)INT32_MAX + 1, NULL, NULL) == LK_EMPTY);
    CHECK(threw("RangeError"));
    forget("typed");
    forget("source");
    forget("longer");
    forget("short");
    forget("borrowed");
    forget("nothing");
}

static void memory_without_a_copy_is_released(void)
{
    collect();
    CHECK(releases == 7);
}

static void default_allocator_bytes(void)
{
    freed_globals = 0;
    uint8_t *bytes = malloc(2);
    memcpy(bytes, "no", 2);
    give("uint8", JSUint8Array__fromDefaultAllocator(ctx, bytes, 2));
    CHECK(holds("Object.getPrototypeOf(uint8) === Uint8Array.prototype && uint8[0] === 110"));
    bytes = malloc(3);
    memcpy(bytes, "yes", 3);
    give("buffer", JSArrayBuffer__fromDefaultAllocator(ctx, bytes, 3));
    CHECK(holds("buffer instanceof ArrayBuffer && buffer.byteLength === 3"));
    give("emptyArray", JSUint8Array__fromDefaultAllocator(ctx, (uint8_t *)1, 0));
    give("emptyBuffer", JSArrayBuffer__fromDefaultAllocator(ctx, (uint8_t *)1, 0));
    CHECK(holds("emptyArray.length === 0 && emptyBuffer.byteLength === 0"));
    bytes = malloc(1);
    CHECK(JSUint8Array__fromDefaultAllocator(ctx, bytes, (size_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    bytes = malloc(1);
    CHECK(JSArrayBuffer__fromDefaultAllocator(ctx, bytes, (size_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(freed_globals == 2);
    forget("uint8");
    forget("buffer");
    forget("emptyArray");
    forget("emptyBuffer");
}

static void default_allocator_bytes_are_freed(void)
{
    collect();
    CHECK(freed_globals == 4);
}

static void shared_memfd(void)
{
    FILE *file = tmpfile();
    CHECK(file != NULL);
    if (!file)
        return;
    int fd = fileno(file);
    CHECK(write(fd, "0123456789", 10) == 10);
    give("bytes", ArrayBuffer__fromSharedMemfd(fd, ctx, 2, 3, 10, uint8_type));
    CHECK(holds("bytes instanceof Uint8Array && String.fromCharCode(...bytes) === '234'"));
    give("whole", ArrayBuffer__fromSharedMemfd(fd, ctx, 0, 10, 10, 50));
    CHECK(holds("whole instanceof ArrayBuffer && whole.byteLength === 10"));
    CHECK(holds("bytes[0] = 65, new Uint8Array(whole)[2] === 50"));
    CHECK(holds("whole.transfer(12).byteLength === 12"));
    CHECK(ArrayBuffer__fromSharedMemfd(-1, ctx, 0, 1, 1, uint8_type) == LK_EMPTY);
    CHECK(ArrayBuffer__fromSharedMemfd(fd, ctx, 0, (size_t)INT32_MAX + 1, 10, uint8_type) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    fclose(file);
    forget("bytes");
    forget("whole");
}

static EncodedSlice latin1(const void *characters, size_t length)
{
    return (EncodedSlice){ characters, length };
}

static EncodedSlice utf8(const void *characters, size_t length)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)characters | LK_SLICE_UTF8), length };
}

static EncodedSlice utf16(const void *characters, size_t length)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)characters | LK_SLICE_UTF16), length };
}

static bool decodes(const char *bytes, size_t length, const char *expected)
{
    EncodedSlice slice = utf8(bytes, length);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    give("expected", js(expected));
    return holds("text === expected");
}

static void slices_to_strings(void)
{
    EncodedSlice slice = latin1("caf\xe9", 4);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    CHECK(holds("text === 'caf\\xe9'"));
    const uint16_t wide[] = { 0x61, 0xd800, 0x4e2d };
    slice = utf16(wide, 3);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    CHECK(holds("text === 'a\\ud800\\u4e2d'"));
    CHECK(decodes("plain", 5, "'plain'"));
    CHECK(decodes("caf\xc3\xa9 \xf0\x9f\x98\x80", 10, "'caf\\xe9 \\u{1f600}'"));
    CHECK(decodes("\xe2\x82" "A", 3, "'\\ufffdA'"));
    CHECK(decodes("\xed\xa0\x80", 3, "'\\ufffd\\ufffd\\ufffd'"));
    CHECK(decodes("\xf4\x90\x80\x80", 4, "'\\ufffd\\ufffd\\ufffd\\ufffd'"));
    CHECK(decodes("\xc0\xaf", 2, "'\\ufffd\\ufffd'"));
    CHECK(decodes("\xf0\x9f\x98", 3, "'\\ufffd'"));
    CHECK(decodes("\xff", 1, "'\\ufffd'"));
    CHECK(decodes("\xe0\x80\x80", 3, "'\\ufffd\\ufffd\\ufffd'"));
    CHECK(decodes("\xf0\x80\x80\x80", 4, "'\\ufffd\\ufffd\\ufffd\\ufffd'"));
    CHECK(decodes("\xc3", 1, "'\\ufffd'"));
    CHECK(decodes("", 0, "''"));
    slice = latin1(NULL, 3);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    CHECK(holds("text === ''"));
    Bun__stringSyntheticAllocationLimit = 4;
    CHECK(decodes("12345", 5, "''"));
    CHECK(decodes("\xc3\xa9\xc3\xa9\xc3\xa9", 6, "'\\xe9\\xe9\\xe9'"));
    CHECK(decodes("\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 10, "''"));
    slice = latin1("123456", 6);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    CHECK(holds("text === '123456'"));
    Bun__stringSyntheticAllocationLimit = UINT32_MAX;
    slice = latin1("x", (size_t)JS_STRING_LEN_MAX + 1);
    give("text", EncodedSlice__toValueGC(&slice, ctx));
    CHECK(holds("text === ''") && !JS_HasException(ctx));
    forget("text");
}

typedef struct Released {
    int count;
    void *bytes;
    size_t length;
} Released;

static void release_external(void *context, void *bytes, size_t length)
{
    Released *released = context;
    released->count++;
    released->bytes = bytes;
    released->length = length;
}

static void external_strings(void)
{
    freed_globals = 0;
    char *narrow = malloc(3);
    memcpy(narrow, "h\xe9y", 3);
    EncodedSlice slice = latin1(narrow, 3);
    give("text", EncodedSlice__toExternalValue(&slice, ctx));
    CHECK(holds("text === 'h\\xe9y'") && freed_globals == 1);
    uint16_t *wide = malloc(4);
    wide[0] = 0x4e2d;
    wide[1] = 0x61;
    slice = utf16(wide, 2);
    give("text", EncodedSlice__toExternalValue(&slice, ctx));
    CHECK(holds("text === '\\u4e2da'") && freed_globals == 2);
    slice = latin1("", 0);
    give("text", EncodedSlice__toExternalValue(&slice, ctx));
    CHECK(holds("text === ''") && freed_globals == 2);
    char *huge = malloc(1);
    slice = latin1(huge, (size_t)JS_STRING_LEN_MAX + 1);
    CHECK(EncodedSlice__toExternalValue(&slice, ctx) == LK_EMPTY && freed_globals == 3);
    CHECK(threw("RangeError"));

    Released released = { 0 };
    slice = latin1("abc", 3);
    give("text", EncodedSlice__external(&slice, ctx, &released, release_external));
    CHECK(holds("text === 'abc'"));
    CHECK(released.count == 1 && released.length == 3 && !memcmp(released.bytes, "abc", 3));
    const uint16_t units[] = { 0x62, 0x4e2d };
    slice = utf16(units, 2);
    give("text", EncodedSlice__external(&slice, ctx, &released, release_external));
    CHECK(holds("text === 'b\\u4e2d'"));
    CHECK(released.count == 2 && released.bytes == units && released.length == 2);
    slice = latin1("x", (size_t)JS_STRING_LEN_MAX + 1);
    CHECK(EncodedSlice__external(&slice, ctx, &released, release_external) == LK_EMPTY && released.count == 3);
    CHECK(threw("RangeError"));
    forget("text");
}

static void json_from_slices(void)
{
    EncodedSlice slice = latin1("{\"a\":[1,\"\xe9\"]}", 13);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value.a[0] === 1 && value.a[1] === '\\xe9'"));
    slice = latin1("[true]", 6);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value[0] === true"));
    slice = utf8("\"\xc3\xa9 \xf0\x9f\x98\x80\"", 9);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === '\\xe9 \\u{1f600}'"));
    slice = utf8("\"a\xff" "b\"", 5);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === 'a\\ufffdb'"));
    const uint16_t wide[] = { '"', 0x4e2d, 0xd800, '"' };
    slice = utf16(wide, 4);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === '\\u4e2d\\ud800'"));
    slice = utf8("{\"__proto__\":1}trailing", 15);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("Object.keys(value)[0] === '__proto__'"));

    const char *broken[] = { "{", "1 2", "\xef\xbb\xbf" "1", "'a'", "[1,]" };
    for (size_t i = 0; i < 5; i++) {
        size_t mark = lk_scope_open(runtime);
        slice = utf8(broken[i], strlen(broken[i]));
        CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
        CHECK(threw("SyntaxError"));
        lk_scope_close(runtime, mark);
    }
    slice = latin1("", 0);
    CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    slice = latin1("[1,]", 4);
    CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(holds("thrown.message === 'JSON Parse error: Unexpected comma at the end of array expression'"));
    slice = latin1("1\0", 2);
    CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));

    Bun__stringSyntheticAllocationLimit = 3;
    slice = latin1("1234", 4);
    CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
    CHECK(threw("Error"));
    CHECK(holds("thrown.code === 'ERR_STRING_TOO_LONG' && thrown.message === 'Cannot parse a JSON string longer than 1073741823 characters'"));
    slice = utf8("\"\xc3\xa9\"", 4);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === '\\xe9'"));
    Bun__stringSyntheticAllocationLimit = UINT32_MAX;
    forget("value");
}

static void json_from_invalid_utf8(void)
{
    enum { count = 4096 };
    uint8_t *stray = malloc(count + 2);
    memset(stray, 0xff, count + 2);
    stray[0] = stray[count + 1] = '"';
    EncodedSlice slice = utf8((const char *)stray, count + 2);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === '\\ufffd'.repeat(4096)"));
    free(stray);

    static const char mixed[] = "\"\xff\xc3\xa9\xff\xe4\xb8\xad\x80\xf0\x9f\x98\x80\xfe\xff\"";
    char *exact = malloc(sizeof(mixed) - 1);
    memcpy(exact, mixed, sizeof(mixed) - 1);
    slice = utf8(exact, sizeof(mixed) - 1);
    give("value", EncodedSlice__toJSONObject(&slice, ctx));
    CHECK(holds("value === '\\ufffd\\xe9\\ufffd\\u4e2d\\ufffd\\u{1f600}\\ufffd\\ufffd'"));

    Bun__stringSyntheticAllocationLimit = 10;
    CHECK(EncodedSlice__toJSONObject(&slice, ctx) == LK_EMPTY);
    CHECK(threw("Error"));
    CHECK(holds("thrown.code === 'ERR_STRING_TOO_LONG'"));
    Bun__stringSyntheticAllocationLimit = UINT32_MAX;
    free(exact);
    forget("value");
}

static bool writes(size_t size, const void *characters, size_t count, bool wide, const char *expected, size_t length)
{
    char *text = malloc(size + 1);
    size_t written = buffer_utf8_write(text, size, characters, count, wide);
    bool matches = written == length && !memcmp(text, expected, length) && !text[length];
    free(text);
    return matches;
}

static void utf8_of_bytes_that_change_after_the_measure(void)
{
    static const uint8_t narrow[] = { 'a', 0xe9, 'b' };
    CHECK(writes(4, narrow, 3, false, "a\xc3\xa9" "b", 4));
    CHECK(writes(9, narrow, 3, false, "a\xc3\xa9" "b", 4));
    CHECK(writes(3, narrow, 3, false, "a\xc3\xa9", 3));
    CHECK(writes(2, narrow, 3, false, "a", 1));
    CHECK(writes(0, narrow, 3, false, "", 0));
    CHECK(writes(5, narrow, 0, false, "", 0));

    static const uint16_t wide[] = { 'a', 0xd83d, 0xde00, 0x4e2d, 0 };
    CHECK(writes(9, wide, 5, true, "a\xf0\x9f\x98\x80\xe4\xb8\xad\0", 9));
    CHECK(writes(32, wide, 5, true, "a\xf0\x9f\x98\x80\xe4\xb8\xad\0", 9));
    CHECK(writes(8, wide, 5, true, "a\xf0\x9f\x98\x80\xe4\xb8\xad", 8));
    CHECK(writes(7, wide, 5, true, "a\xf0\x9f\x98\x80", 5));
    CHECK(writes(4, wide, 5, true, "a", 1));
    CHECK(writes(0, wide, 5, true, "", 0));
}

/// Whether the sums of the runtime have grown by this much since `before`: what the engine's allocator holds, and all other memory.
static bool counted_since(const size_t before[2], size_t of_engine, size_t of_others)
{
    return rt->buffer_bytes[0] == before[0] + of_engine && rt->buffer_bytes[1] == before[1] + of_others;
}

/// A buffer that somebody holds stays in the memory of the engine until it changes its size meanwhile: then it goes on in memory of the host, also when it is
/// let go of. One that was only held stays the engine's, also when it is handed over.
static void a_held_buffer_is_counted_where_its_memory_is(void)
{
    collect();
    size_t before[2] = { rt->buffer_bytes[0], rt->buffer_bytes[1] }, mark = lk_scope_open(runtime);
    LkValue buffer = js("globalThis.held = new ArrayBuffer(1000, { maxByteLength: 8000 }); held");
    CHECK(counted_since(before, 1000, 0) && JSC__JSValue__pinArrayBuffer(buffer) && counted_since(before, 1000, 0));
    js("held.resize(4000)");
    CHECK(counted_since(before, 0, 4000));
    JSC__JSValue__unpinArrayBuffer(buffer);
    js("held.resize(2000)");
    CHECK(counted_since(before, 0, 2000));
    js("held = held.transfer()");
    CHECK(counted_since(before, 0, 2000));
    js("held = held.transfer(3000)");
    CHECK(counted_since(before, 0, 3000));
    buffer = js("held = new ArrayBuffer(1000, { maxByteLength: 8000 }); held");
    CHECK(JSC__JSValue__pinArrayBuffer(buffer));
    JSC__JSValue__unpinArrayBuffer(buffer);
    lk_scope_close(runtime, mark);
    collect();
    mark = lk_scope_open(runtime);
    js("held.resize(5000)");
    CHECK(counted_since(before, 5000, 0));
    js("held = held.transfer()");
    CHECK(counted_since(before, 5000, 0));
    js("held = held.transfer(6000)");
    CHECK(counted_since(before, 6000, 0));
    js("held = undefined");
    lk_scope_close(runtime, mark);
    collect();
    CHECK(counted_since(before, 0, 0));
}

RUN_TESTS({ "element sizes", element_sizes },
    { "a held buffer is counted where its memory is", a_held_buffer_is_counted_where_its_memory_is },
    { "array buffer properties", array_buffer_properties },
    { "view properties", view_properties },
    { "views that lost their bytes", views_that_lost_their_bytes },
    { "buffer sources", buffer_sources },
    { "contents share and clone", contents_share_and_clone },
    { "contents transfer", contents_transfer },
    { "shared memory crosses threads", shared_memory_crosses_threads },
    { "creating and copying array buffers", creating_and_copying_array_buffers },
    { "adopting shared bytes", adopting_shared_bytes },
    { "creating views", creating_views },
    { "creating typed arrays", creating_typed_arrays },
    { "undetachable buffers", undetachable_buffers },
    { "array buffers that native code holds", array_buffers_that_native_code_holds },
    { "an array buffer reference outlives its runtime", an_array_buffer_reference_outlives_its_runtime },
    { "as array buffer", as_array_buffer },
    { "pins keep the memory", pins_keep_the_memory },
    { "pins of resizable and shared buffers", pins_of_resizable_and_shared },
    { "pins outlive the value", pins_outlive_the_value },
    { "a pin retains only what it saw", a_pin_retains_only_what_it_saw },
    { "shared memory that cannot be allocated", shared_memory_that_cannot_be_allocated },
    { "JSON without the memory for it", json_without_the_memory_for_it },
    { "many pins at once", many_pins_at_once },
    { "extents and borrows", extents_and_borrows },
    { "arrays for Rust", arrays_for_rust },
    { "memory without a copy", memory_without_a_copy },
    { "memory without a copy is released", memory_without_a_copy_is_released },
    { "bytes of the default allocator", default_allocator_bytes },
    { "bytes of the default allocator are freed", default_allocator_bytes_are_freed },
    { "shared memfd", shared_memfd },
    { "slices to strings", slices_to_strings },
    { "external strings", external_strings },
    { "JSON from slices", json_from_slices },
    { "JSON from invalid UTF-8", json_from_invalid_utf8 },
    { "UTF-8 of bytes that change after the measure", utf8_of_bytes_that_change_after_the_measure })
