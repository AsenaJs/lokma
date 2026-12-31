#include "harness.h"
#include "../glue/collections.c"

static int pins;
static bool refuse_pin;

bool JSC__JSValue__pinArrayBuffer(LkValue value)
{
    if (refuse_pin)
        return false;
    pins++;
    return true;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static uint64_t double_bits(double number)
{
    union { double number; uint64_t bits; } u = { .number = number };
    return u.bits;
}

static void creates_arrays(void)
{
    give("a", JSArray__constructEmptyArray(ctx, 3));
    CHECK(holds("Array.isArray(a) && a.length === 3 && !(0 in a) && Object.keys(a).length === 0"));
    give("a", JSC__JSValue__createEmptyArray(ctx, 0));
    CHECK(holds("Array.isArray(a) && a.length === 0"));
    give("a", JSC__JSArray__createWithHoles(ctx, 4000000000u, js("1"), true));
    CHECK(holds("a.length === 4000000000 && !(5 in a)"));
    CHECK(JSArray__constructEmptyArray(ctx, (size_t)UINT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(JSC__JSValue__createEmptyArray(ctx, (size_t)UINT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    give("pair", JSC__constructArrayPair(ctx, js("'name'"), js("'d\u011fer'")));
    CHECK(holds("pair.length === 2 && pair[0] === 'name' && pair[1] === 'd\u011fer'"));
}

static void pushes_and_puts(void)
{
    LkValue array = js("globalThis.a = [1]");
    JSC__JSValue__push(array, ctx, js("'two'"));
    JSC__JSValue__push(array, ctx, js("({ three: 3 })"));
    CHECK(holds("a.length === 3 && a[1] === 'two' && a[2].three === 3"));
    JSC__JSValue__push(js("Object.freeze([])"), ctx, js("1"));
    CHECK(threw("TypeError"));

    JSC__JSValue__putIndex(array, ctx, 0, js("'first'"));
    JSC__JSValue__putIndex(array, ctx, 3, js("4"));
    JSC__JSValue__putIndex(array, ctx, 100, js("5"));
    CHECK(holds("a[0] === 'first' && a[3] === 4 && a[100] === 5 && a.length === 101 && !(50 in a)"));
    js("Object.defineProperty(Array.prototype, 7, { set() { throw new Error('setter ran') }, configurable: true })");
    JSC__JSValue__putIndex(array, ctx, 7, js("8"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("a[7] === 8"));
    js("delete Array.prototype[7]");
    LkValue object = js("globalThis.o = {}");
    JSC__JSValue__putIndex(object, ctx, 4294967295u, js("'last'"));
    CHECK(holds("o['4294967295'] === 'last'"));
    JSC__JSValue__putIndex(js("Object.preventExtensions({})"), ctx, 0, js("1"));
    CHECK(threw("TypeError"));
}

static void reads_an_index(void)
{
    CHECK(JSC__JSObject__getIndex(js("[10, 20]"), ctx, 1) == js("20"));
    CHECK(JSC__JSObject__getIndex(js("[10, 20]"), ctx, 2) == LK_UNDEFINED);
    give("c", JSC__JSObject__getIndex(js("'abc'"), ctx, 1));
    CHECK(holds("c === 'b'"));
    give("c", JSC__JSObject__getIndex(js("'a\u011fc'"), ctx, 1));
    CHECK(holds("c === '\u011f'"));
    CHECK(JSC__JSObject__getIndex(js("Object.create([7, 8])"), ctx, 1) == js("8"));
    CHECK(JSC__JSObject__getIndex(js("({ get 3() { return this.x }, x: 9 })"), ctx, 3) == js("9"));
    CHECK(JSC__JSObject__getIndex(js("null"), ctx, 0) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(JSC__JSObject__getIndex(js("({ get 0() { throw new RangeError('no') } })"), ctx, 0) == LK_EMPTY);
    CHECK(threw("RangeError"));

    CHECK(JSC__JSValue__getDirectIndex(js("[10, 20]"), ctx, 0) == js("10"));
    CHECK(JSC__JSValue__getDirectIndex(js("[10]"), ctx, 1) == LK_EMPTY);
    CHECK(JSC__JSValue__getDirectIndex(js("[1, , 3]"), ctx, 1) == LK_EMPTY);
    CHECK(JSC__JSValue__getDirectIndex(js("Object.create([7])"), ctx, 0) == LK_EMPTY);
    CHECK(JSC__JSValue__getDirectIndex(js("({ get 0() { return 'got' } })"), ctx, 0) != LK_EMPTY);
    CHECK(JSC__JSValue__getDirectIndex(js("({ set 0(v) {} })"), ctx, 0) == LK_UNDEFINED);
    CHECK(JSC__JSValue__getDirectIndex(js("(function () { return arguments })(5)"), ctx, 0) == js("5"));
    CHECK(JSC__JSValue__getDirectIndex(js("new Proxy([], { get: () => 11 })"), ctx, 4) == js("11"));
    CHECK(JSC__JSValue__getDirectIndex(js("({ get 0() { throw new RangeError('no') } })"), ctx, 0) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(!JS_HasException(ctx));
    CHECK(JSC__JSValue__getDirectIndex(js("1"), ctx, 0) == LK_EMPTY);
}

static void knows_the_length_and_the_holes(void)
{
    CHECK(JSC__JSArray__length(js("[1, 2, 3]")) == 3);
    CHECK(JSC__JSArray__length(js("new Array(4294967295)")) == 4294967295u);
    CHECK(JSC__JSArray__isArray(ctx, js("[]")) && JSC__JSArray__isArray(ctx, js("new Proxy([], {})")));
    CHECK(!JSC__JSArray__isArray(ctx, js("({ length: 0 })")) && !JSC__JSArray__isArray(ctx, js("'text'")));
    LkValue revoked = js("const { proxy, revoke } = Proxy.revocable([], {}); revoke(); proxy");
    CHECK(!JSC__JSArray__isArray(ctx, revoked) && threw("TypeError"));
    CHECK(JSC__JSArray__vectorLength(js("[1, 2, 3]")) >= 3);
    CHECK(JSC__JSArray__vectorLength(js("const s = []; s[9] = 1; s")) == 0);

    CHECK(Bun__JSArray__nextPresentIndex(js("[1, 2]"), 1) == 1);
    CHECK(Bun__JSArray__nextPresentIndex(js("[1, 2]"), 2) == UINT64_MAX);
    CHECK(Bun__JSArray__nextPresentIndex(js("new Array(10)"), 0) == UINT64_MAX);
    LkValue sparse = js("const t = []; t[5] = 1; t[4000000000] = 2; t.name = 'x'; t");
    CHECK(Bun__JSArray__nextPresentIndex(sparse, 0) == 5);
    CHECK(Bun__JSArray__nextPresentIndex(sparse, 6) == 4000000000u);
    CHECK(Bun__JSArray__nextPresentIndex(sparse, 4000000001u) == UINT64_MAX);
    CHECK(Bun__JSArray__nextPresentIndex(js("const g = []; g[3000000000] = 1; g"), 0) == 3000000000u);

    CHECK(JSC__JSArray__skipHoles(js("[1, 2, 3]"), 1, 3) == 1);
    CHECK(JSC__JSArray__skipHoles(js("const h = [1]; h.length = 8; h"), 1, 8) == 8);
    CHECK(JSC__JSArray__skipHoles(sparse, 0, 100) == 5);
    CHECK(JSC__JSArray__skipHoles(sparse, 6, 100) == 100);
    CHECK(JSC__JSArray__skipHoles(sparse, 6, 4294967295u) == 4000000000u);
    CHECK(JSC__JSArray__skipHoles(sparse, 7, 7) == 7);
}

static void reads_elements_as_they_are_stored(void)
{
    LkValue dense = js("[1, 'two']");
    CHECK(JSC__JSObject__directElement(dense, 0) == js("1"));
    give("e", JSC__JSObject__directElement(dense, 1));
    CHECK(holds("e === 'two'"));
    CHECK(JSC__JSObject__directElement(dense, 2) == LK_EMPTY);
    CHECK(JSC__JSObject__directElement(js("Object.create([1])"), 0) == LK_EMPTY);
    CHECK(JSC__JSObject__directElement(js("({ 3000000000: 7 })"), 3000000000u) == js("7"));
    CHECK(JSC__JSObject__directElement(js("({ 3000000000: 7 })"), 3000000001u) == LK_EMPTY);
    CHECK(JSC__JSObject__directElement(js("const high = {}; high['\\u011f4000000000'.slice(1)] = 8; high"), 4000000000u) == js("8"));
    CHECK(JSC__JSObject__directElement(js("(function (a) { delete arguments[1]; a = 6; return arguments })(1, 2)"), 0) == js("6"));
    CHECK(JSC__JSObject__directElement(js("({ get x() { return 1 } })"), 0) == LK_EMPTY);
    CHECK(JSC__JSObject__directElement(js("({ 4294967295: 1 })"), UINT32_MAX) == LK_EMPTY);
    LkValue far = js("({ a: 1, 4294967294: 9 })");
    JS_SetMemoryLimit(rt, 1);
    LkValue found = JSC__JSObject__directElement(far, 4294967294u);
    LkValue missing = JSC__JSObject__directElement(far, 4000000000u);
    JS_SetMemoryLimit(rt, 0);
    CHECK(found == js("9") && missing == LK_EMPTY);
    CHECK(!JS_HasException(ctx));

    LkValue accessors = js("({ get 0() { throw new Error('ran') }, set 1(v) {} })");
    LkValue first = JSC__JSObject__directElement(accessors, 0);
    CHECK(!JS_HasException(ctx));
    JSValueConst getter, setter;
    CHECK(collections_accessor_of(lk_decode(first), &getter, &setter));
    CHECK(JS_IsFunction(ctx, getter) && JS_IsUndefined(setter));
    CHECK(collections_accessor_of(lk_decode(JSC__JSObject__directElement(accessors, 1)), &getter, &setter));
    CHECK(JS_IsUndefined(getter) && JS_IsFunction(ctx, setter));
    CHECK(!collections_accessor_of(lk_decode(dense), &getter, &setter));

    CHECK(JSC__JSObject__hasElements(dense));
    CHECK(!JSC__JSObject__hasElements(js("[]")));
    CHECK(!JSC__JSObject__hasElements(js("({ a: 1 })")));
    CHECK(JSC__JSObject__hasElements(js("({ a: 1, 5: 2 })")));
    CHECK(JSC__JSObject__endOfDenseElements(js("const d = [1, 2]; d.length = 9; d")) == 2);
    CHECK(JSC__JSObject__endOfDenseElements(js("({ 0: 1 })")) == 0);
}

static void lists_sparse_indices(void)
{
    uint32_t indices[8];
    LkValue object = js("const p = { a: 1, 7: 1, 3000000000: 2 }; Object.defineProperty(p, 2, { value: 1 }); p");
    CHECK(JSC__JSObject__sparseElementCount(object) >= 3);
    CHECK(JSC__JSObject__sparseElementCount(object) <= 8);
    uint32_t all = JSC__JSObject__copySparseIndices(object, false, indices);
    CHECK(all == 3);
    CHECK((uint64_t)indices[0] + indices[1] + indices[2] == 3000000009ull);
    CHECK(JSC__JSObject__copySparseIndices(object, true, indices) == 2);
    LkValue array = js("const q = []; q[9] = 1; q");
    CHECK(JSC__JSObject__sparseElementCount(array) == 1);
    CHECK(JSC__JSObject__copySparseIndices(array, false, indices) == 1 && indices[0] == 9);
    CHECK(JSC__JSObject__sparseElementCount(js("[1, 2]")) == 0);
    CHECK(JSC__JSObject__copySparseIndices(js("[1, 2]"), false, indices) == 0);
}

static void has_no_vector_of_handles(void)
{
    uint32_t length = 123;
    LkValue array = js("[1, 2]");
    CHECK(Bun__JSArray__getContiguousVector(array, &length) == NULL);
    CHECK(length == 123);
    CHECK(!Bun__JSArray__contiguousVectorIsStillValid(array, NULL, 0));
}

static void copies_the_vector(void)
{
    CollectionsElements elements = { 0 };
    CHECK(JSC__JSArray__vector(js("const ints = [1, -2]; ints.length = 3; ints"), &elements) == COLLECTIONS_VECTOR_INT32);
    CHECK(elements.length == 3);
    CHECK(elements.values[0] == (LK_NUMBER | 1) && elements.values[1] == (LK_NUMBER | 0xfffffffeu) && elements.values[2] == 0);
    CHECK(JSC__JSArray__vector(js("const f = [1.5, 2, -0]; f.length = 4; f"), &elements) == COLLECTIONS_VECTOR_DOUBLE);
    CHECK(elements.length == 4);
    CHECK(elements.values[0] == double_bits(1.5) && elements.values[1] == double_bits(2.0));
    CHECK(elements.values[2] == double_bits(-0.0));
    CHECK(elements.values[3] == double_bits(NAN));
    CHECK(JSC__JSArray__vector(js("[NaN, 1]"), &elements) == COLLECTIONS_VECTOR_CONTIGUOUS);
    LkValue mixed = js("[1, 'a', null]");
    CHECK(JSC__JSArray__vector(mixed, &elements) == COLLECTIONS_VECTOR_CONTIGUOUS);
    CHECK(elements.length == 3 && elements.values[2] == LK_NULL);
    CHECK(elements.values[1] == JSC__JSObject__directElement(mixed, 1));
    CHECK(JSC__JSArray__vector(js("[]"), &elements) == COLLECTIONS_VECTOR_OTHER);
    CHECK(JSC__JSArray__vector(js("new Array(10)"), &elements) == COLLECTIONS_VECTOR_OTHER);
    CHECK(JSC__JSArray__vector(js("const w = []; w[3] = 1; w"), &elements) == COLLECTIONS_VECTOR_OTHER);
    CHECK(JSC__JSArray__vector(js("const x = [1]; x.length = 1e7; x"), &elements) == COLLECTIONS_VECTOR_OTHER);
    CHECK(JSC__JSArray__vector(js("Array.from({ length: 100000 }, (_, i) => i)"), &elements) == COLLECTIONS_VECTOR_INT32);
    CHECK(elements.length == 100000 && elements.values[99999] == (LK_NUMBER | 99999));
    CHECK(JSC__JSArray__vector(js("[3]"), &elements) == COLLECTIONS_VECTOR_INT32);
    CHECK(elements.length == 1 && elements.values[0] == (LK_NUMBER | 3));
}

static void tells_what_it_holds(void)
{
    CHECK(JSC__JSArray__holdsNumbers(js("[1, 2.5]")));
    CHECK(!JSC__JSArray__holdsNumbers(js("[1, 'a']")));
    CHECK(!JSC__JSArray__holdsNumbers(js("[]")));
    CHECK(!JSC__JSArray__holdsNumbers(js("const y = []; y[2] = 1; y")));
    CHECK(JSC__JSArray__isContiguous(js("[{}]")));
    CHECK(!JSC__JSArray__isContiguous(js("[]")));
    CHECK(!JSC__JSArray__isContiguous(js("const z = []; z[2] = {}; z")));
}

static void tells_whether_iteration_is_observable(void)
{
    CHECK(JSC__JSArray__isIteratedUnobservably(js("[1, 2]")));
    CHECK(JSC__JSArray__isIteratedUnobservably(js("new Array(2)")));
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("const own = [1]; own[Symbol.iterator] = Array.prototype.values; own")));
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("class Sub extends Array {}; Sub.from([1])")));
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("Object.setPrototypeOf([1], null)")));
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("const u = []; u[3] = 1; u")));
    CHECK(JSC__JSArray__isIteratedUnobservably(js("for (const v of [1]) {}; [1]")));

    js("const values = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function () {}");
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("Array.prototype[Symbol.iterator] = values");
    CHECK(JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("const iterator = Object.getPrototypeOf([][Symbol.iterator]()); const next = iterator.next; iterator.next = function () {}");
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("iterator.next = next");
    CHECK(JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("Array.prototype[0] = 'inherited'");
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));
    CHECK(JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("delete Array.prototype[0]; Array.prototype.length = 0");
    CHECK(JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));

    js("Object.prototype[3000000000] = 1");
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));
    js("delete Object.prototype[3000000000]");
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue global = JS_GetGlobalObject(other);
    JS_SetPropertyStr(other, global, "theirs", lk_dup(js("Object.prototype")));
    JS_FreeValue(other, global);
    const char *source = "Object.defineProperty(theirs, 0, { get() { return 1 }, configurable: true })";
    JS_FreeValue(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));
    CHECK(JSC__JSArray__isIteratedUnobservably(js("[1]")));
    js("delete Object.prototype[0]");
    lk_context_destroy(other);

    js("Object.setPrototypeOf(Array.prototype, new Proxy({}, {}))");
    CHECK(!JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));
    js("Object.setPrototypeOf(Array.prototype, Object.prototype)");
    CHECK(JSC__JSArray__isIteratedUnobservably(js("new Array(1)")));
}

static void freezes(void)
{
    LkValue array = js("globalThis.a = [1, 2]");
    CHECK(JSC__JSArray__freeze(array, ctx));
    CHECK(holds("Object.isFrozen(a) && a[0] === 1"));
    CHECK(JSC__JSArray__freeze(js("[]"), ctx));
    LkValue empty = js("Object.freeze([])");
    CHECK(!JSC__JSArray__tryPutInContiguousVector(empty, ctx, 0, js("1")));
}

static void puts_into_a_new_array(void)
{
    LkValue array = JSC__JSArray__createWithHoles(ctx, 4, LK_EMPTY, false);
    give("a", array);
    CHECK(!JSC__JSArray__tryPutInContiguousVector(array, ctx, 1, js("'gap'")));
    CHECK(JSC__JSArray__tryPutInContiguousVector(array, ctx, 0, js("'s'")));
    CHECK(JSC__JSArray__tryPutInContiguousVector(array, ctx, 1, js("({ n: 1 })")));
    CHECK(JSC__JSArray__tryPutInContiguousVector(array, ctx, 0, js("'t'")));
    CHECK(JSC__JSArray__tryPutInInt32Vector(array, 2, -7));
    CHECK(JSC__JSArray__tryPutInDoubleVector(array, 3, 0.5));
    CHECK(JSC__JSArray__tryPutInInt32Vector(array, 1, 1));
    CHECK(!JSC__JSArray__tryPutInDoubleVector(array, 1, NAN));
    CHECK(!JSC__JSArray__tryPutInContiguousVector(array, ctx, 4, js("'past'")));
    CHECK(!JSC__JSArray__tryPutInInt32Vector(array, 4, 1));
    CHECK(holds("a.length === 4 && a[0] === 't' && a[1] === 1 && a[2] === -7 && a[3] === 0.5"));

    CHECK(JSC__JSArray__putDirectIndex(array, ctx, 9, js("'far'")));
    CHECK(holds("a.length === 10 && a[9] === 'far' && !(5 in a)"));
    CHECK(!JSC__JSArray__tryPutInContiguousVector(array, ctx, 5, js("1")));
    CHECK(!JSC__JSArray__putDirectIndex(js("Object.preventExtensions([])"), ctx, 0, js("1")));
    CHECK(threw("TypeError"));

    LkValue many = JSC__JSArray__createWithHoles(ctx, 1000, LK_EMPTY, false);
    for (int i = 0; i < 1000; i++)
        CHECK(JSC__JSArray__tryPutInInt32Vector(many, i, i));
    give("many", many);
    CHECK(holds("many.length === 1000 && many.every((v, i) => v === i)"));
}

static void lengthens(void)
{
    LkValue array = js("globalThis.a = [1]");
    JSC__JSArray__lengthenWithHoles(array, ctx, 3000000000u);
    CHECK(holds("a.length === 3000000000 && a[0] === 1 && !(1 in a)"));
    JSC__JSArray__lengthenWithHoles(array, ctx, 2);
    CHECK(holds("a.length === 3000000000"));
    array = js("globalThis.b = []; b[5] = 1; b");
    JSC__JSArray__lengthenWithHoles(array, ctx, 20);
    CHECK(holds("b.length === 20 && b[5] === 1"));
}

static void copies_arrays(void)
{
    give("source", js("globalThis.copied = [1, 'two', { k: 3 }]; copied.length = 5; copied"));
    give("copy", JSC__JSArray__tryCopy(js("copied"), ctx));
    CHECK(holds("copy !== source && copy.length === 5 && !(3 in copy) && copy[1] === 'two' && copy[2] === source[2]"));
    give("copy", JSC__JSArray__tryCopy(js("[]"), ctx));
    CHECK(holds("Array.isArray(copy) && copy.length === 0"));
    CHECK(JSC__JSArray__tryCopy(js("const r = []; r[3] = 1; r"), ctx) == LK_EMPTY);
    CHECK(JSC__JSArray__tryCopy(js("const long = [1]; long.length = 1e7; long"), ctx) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
}

static void creates_arrays_of_bytes(void)
{
    uint8_t unaligned[1 + 3 * sizeof(double)];
    int32_t integers[3] = { 1, -2, INT32_MAX };
    memcpy(unaligned + 1, integers, sizeof(integers));
    CollectionsBytes bytes = { unaligned + 1, sizeof(integers) };
    give("a", JSC__JSArray__tryCreateOfInt32(ctx, &bytes));
    CHECK(holds("a.join() === '1,-2,2147483647'"));
    bytes.length = 0;
    give("a", JSC__JSArray__tryCreateOfInt32(ctx, &bytes));
    CHECK(holds("a.length === 0"));

    double doubles[3] = { 1.5, -0.0, NAN };
    memcpy(unaligned + 1, doubles, sizeof(doubles));
    bytes.length = sizeof(doubles);
    give("a", JSC__JSArray__tryCreateOfDoubles(ctx, &bytes));
    CHECK(holds("a.length === 3 && a[0] === 1.5 && Object.is(a[1], -0) && !(2 in a)"));
    double interior[3] = { 1, NAN, 2 };
    memcpy(unaligned + 1, interior, sizeof(interior));
    CHECK(JSC__JSArray__tryCreateOfDoubles(ctx, &bytes) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));

    uint64_t many[] = { LK_NUMBER | 5, double_bits(2.5) + LK_DOUBLE_OFFSET, LK_TRUE, LK_FALSE, LK_NULL, LK_UNDEFINED, 0x1000, LK_BIGINT32 | 1, 0xfffe000100000000ull, 0 };
    CollectionsBytes values = { (const uint8_t *)many, sizeof(many) };
    give("a", JSC__JSArray__tryCreateOfImmediates(ctx, &values));
    CHECK(holds("a.length === 10 && !(9 in a) && a[0] === 5 && a[1] === 2.5 && a[2] === true && a[3] === false"));
    CHECK(holds("a[4] === null && a[5] === undefined && a[6] === undefined && a[7] === undefined && Number.isNaN(a[8])"));
    uint64_t holed[] = { 0, LK_TRUE };
    values = (CollectionsBytes){ (const uint8_t *)holed, sizeof(holed) };
    CHECK(JSC__JSArray__tryCreateOfImmediates(ctx, &values) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
}

static int spans;
static size_t span_bytes[8];
static void *span_data[8];

static void append_span(void *context, LkValue element, void *data, size_t byte_length, bool is_wasm_memory)
{
    CHECK(context == &spans);
    CHECK(!is_wasm_memory);
    CHECK(JS_IsObject(lk_decode(element)));
    span_data[spans] = data;
    span_bytes[spans++] = byte_length;
}

static void collects_buffer_spans(void)
{
    LkValue views = js("globalThis.buffer = new ArrayBuffer(32); [new Uint8Array(buffer, 1, 3), new Int32Array(buffer, 4, 2), new DataView(buffer, 8), new Float64Array(0)]");
    spans = 0;
    pins = 0;
    CHECK(Bun__JSArray__collectBufferSpans(ctx, views, true, &spans, append_span) == 0);
    CHECK(spans == 4 && pins == 4);
    CHECK(span_bytes[0] == 3 && span_bytes[1] == 8 && span_bytes[2] == 24 && span_bytes[3] == 0);
    CHECK((uint8_t *)span_data[1] - (uint8_t *)span_data[0] == 3);
    CHECK((uint8_t *)span_data[2] - (uint8_t *)span_data[0] == 7);

    spans = 0;
    pins = 0;
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("[new Uint8Array(1), 'no']"), false, &spans, append_span) == 1);
    CHECK(spans == 1 && pins == 0);
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("[]"), true, &spans, append_span) == 0);
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("({ length: 0 })"), true, &spans, append_span) == 1);
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("1"), true, &spans, append_span) == 1);
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("[, new Uint8Array(1)]"), true, &spans, append_span) == 1);

    spans = 0;
    LkValue getters = js("globalThis.log = []; const list = [1, 2]; "
                         "Object.defineProperty(list, 0, { get() { log.push(0); return new Uint8Array(5) } }); "
                         "Object.defineProperty(list, 1, { get() { log.push(1); return new Uint8Array(6) } }); list");
    CHECK(Bun__JSArray__collectBufferSpans(ctx, getters, false, &spans, append_span) == 0);
    CHECK(spans == 2 && span_bytes[0] == 5 && span_bytes[1] == 6);
    CHECK(holds("log.join() === '0,1'"));

    spans = 0;
    CHECK(Bun__JSArray__collectBufferSpans(ctx, js("const thrower = [1]; Object.defineProperty(thrower, 0, { get() { throw new RangeError('no') } }); thrower"), true, &spans, append_span) == -1);
    CHECK(threw("RangeError"));

    refuse_pin = true;
    CHECK(Bun__JSArray__collectBufferSpans(ctx, views, true, &spans, append_span) == 2);
    CHECK(spans == 0);
    refuse_pin = false;

    spans = 0;
    LkValue detached = js("const gone = new ArrayBuffer(8); const over = [new Uint8Array(gone), new DataView(gone)]; gone.transfer(); over");
    CHECK(Bun__JSArray__collectBufferSpans(ctx, detached, false, &spans, append_span) == 0);
    CHECK(spans == 2 && span_bytes[0] == 0 && span_bytes[1] == 0);

    spans = 0;
    LkValue tracking = js("const grows = new ArrayBuffer(4, { maxByteLength: 16 }); const both = [new Uint8Array(grows), new DataView(grows, 1)]; grows.resize(10); both");
    CHECK(Bun__JSArray__collectBufferSpans(ctx, tracking, false, &spans, append_span) == 0);
    CHECK(spans == 2 && span_bytes[0] == 10 && span_bytes[1] == 9);

    size_t mark = lk_scope_open(runtime);
    spans = 0;
    LkValue rejected = js("const mixed = [0, 'no']; Object.defineProperty(mixed, 0, { get() { const made = new Uint8Array(1); "
                          "globalThis.weakView = new WeakRef(made); return made } }); mixed");
    refuse_pin = true;
    CHECK(Bun__JSArray__collectBufferSpans(ctx, rejected, true, &spans, append_span) == 2);
    refuse_pin = false;
    let_the_unheld_die();
    CHECK(holds("weakView.deref() === undefined"));
    lk_scope_close(runtime, mark);
}

static void finds_the_realm(void)
{
    CHECK(JSC__JSObject__realmMayBeNull(js("({})")) == ctx);
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    const char *source = "[{}, function () {}, [], Math.max, (function () {}).bind(), new Proxy(function () {}, {}), globalThis, new Map(), async () => {}]";
    LkValue objects = lk_own(ctx, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
    for (uint32_t i = 0; i < 9; i++)
        CHECK(JSC__JSObject__realmMayBeNull(JSC__JSObject__getIndex(objects, ctx, i)) == other);
    CHECK(JSC__JSObject__realmMayBeNull(js("Object.create(null)")) == ctx);
    CHECK(JSC__JSObject__realmMayBeNull(lk_own(ctx, lk_new_host_function(ctx, "f", 0, NULL, false))) == ctx);
    lk_context_destroy(other);
}

#ifdef FORCE_GC_AT_MALLOC
#define PROXIES "3000"
#else
#define PROXIES "100000"
#endif

static void finds_the_realm_behind_any_number_of_proxies(void)
{
    size_t limit = rt->stack_size;
    JS_SetMaxStackSize(rt, 256 << 10);
    CHECK(JSC__JSObject__realmMayBeNull(js("{ let f = Math.max; for (let i = 0; i < " PROXIES "; i++) f = new Proxy(f, {}); f; }")) == ctx);
    JS_SetMaxStackSize(rt, limit);
}

static void keeps_values_in_slots(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue slots = JSC__JSCellButterfly__tryCreate(ctx, 3);
    CHECK(JSC__JSCellButterfly__length(slots) == 3);
    CHECK(JSC__JSCellButterfly__get(slots, 0) == LK_EMPTY);
    CHECK(JSC__JSCellButterfly__get(slots, 3) == LK_EMPTY);
    JSC__JSCellButterfly__set(slots, ctx, 0, js("(() => { const made = { n: 1 }; globalThis.weak = new WeakRef(made); return made })()"));
    JSC__JSCellButterfly__set(slots, ctx, 1, js("1.5"));
    LkValue *kept = malloc(sizeof(*kept));
    *kept = lk_peek(lk_dup(slots));
    lk_scope_close(runtime, mark);
    collect();
    CHECK(holds("weak.deref()?.n === 1"));
    LkValue value = JSC__JSCellButterfly__get(*kept, 0);
    CHECK(JSC__JSCellButterfly__get(*kept, 1) == js("1.5"));
    JSC__JSCellButterfly__set(*kept, ctx, 0, js("'other'"));
    give("value", value);
    CHECK(holds("value.n === 1"));
    JSC__JSCellButterfly__set(*kept, ctx, 0, JSC__JSCellButterfly__get(*kept, 0));
    give("value", JSC__JSCellButterfly__get(*kept, 0));
    CHECK(holds("value === 'other'"));
    JSC__JSCellButterfly__set(*kept, ctx, 2, *kept);
    JS_FreeValue(ctx, lk_decode(*kept));
    free(kept);
    js("value = undefined");
}

static void works_with_a_map(void)
{
    LkValue map = JSC__JSMap__create(ctx);
    give("map", map);
    CHECK(holds("map instanceof Map && map.size === 0"));
    CHECK(JSC__JSMap__size(map) == 0);
    JSC__JSMap__set(map, ctx, js("'a'"), js("1"));
    JSC__JSMap__set(map, ctx, js("'\u011f'.repeat(3)"), js("2"));
    JSC__JSMap__set(map, ctx, js("-0"), js("'zero'"));
    CHECK(JSC__JSMap__size(map) == 3);
    CHECK(holds("map.get('a') === 1 && map.get('\u011f\u011f\u011f') === 2 && map.get(0) === 'zero'"));
    CHECK(JSC__JSMap__get(map, ctx, js("'a'")) == js("1"));
    CHECK(JSC__JSMap__get(map, ctx, js("'x'.repeat(600) + 'y'")) == LK_UNDEFINED);
    CHECK(JSC__JSMap__get(map, ctx, js("0")) != LK_UNDEFINED);
    CHECK(JSC__JSMap__remove(map, ctx, js("'a'")));
    CHECK(!JSC__JSMap__remove(map, ctx, js("'a'")));
    CHECK(JSC__JSMap__size(map) == 2);
    JSC__JSMap__clear(map, ctx);
    CHECK(JSC__JSMap__size(map) == 0);
    CHECK(!JS_HasException(ctx));
    JSC__JSMap__set(js("new Set"), ctx, js("1"), js("1"));
    CHECK(threw("TypeError"));
}

static void asks_for_a_key_and_counts_a_set(void)
{
    LkValue map = js("globalThis.map = new Map([['a', undefined], ['\u011f', 1], [0, 2]]); map");
    CHECK(JSC__JSMap__has(map, ctx, js("'a'")));
    CHECK(JSC__JSMap__has(map, ctx, js("'\u011f'")));
    CHECK(JSC__JSMap__has(map, ctx, js("-0")));
    CHECK(!JSC__JSMap__has(map, ctx, js("'b'")));
    CHECK(!JS_HasException(ctx));
    CHECK(!JSC__JSMap__has(js("new Set"), ctx, js("1")));
    CHECK(threw("TypeError"));
    LkValue set = js("globalThis.set = new Set([1, 1, '\u011f', {}]); set");
    CHECK(JSC__JSSet__size(set) == 3);
    js("set.delete(1)");
    CHECK(JSC__JSSet__size(set) == 2);
    js("set.clear()");
    CHECK(JSC__JSSet__size(set) == 0);
    CHECK(JSC__JSSet__size(js("new (class extends Set {})([1, 2])")) == 2);
}

static void adds_many(void)
{
    LkValue map = JSC__JSMap__create(ctx);
    LkValue set = JSC__JSSet__create(ctx);
    give("map", map);
    give("set", set);
    CHECK(holds("set instanceof Set"));
    LkValue keys_and_values[] = { js("'a'"), js("1"), js("'b'"), js("2"), js("'a'"), js("3") };
    CollectionsValues entries = { keys_and_values, 6 };
    CHECK(JSC__JSMap__addAll(map, ctx, &entries));
    CHECK(holds("map.size === 2 && [...map].join() === 'a,3,b,2'"));
    CHECK(JSC__JSSet__addAll(set, ctx, &entries));
    CHECK(holds("[...set].join() === 'a,1,b,2,3'"));
    CHECK(!JSC__JSMap__addAll(js("new Set"), ctx, &entries));
    CHECK(threw("TypeError"));
    CHECK(!JSC__JSSet__addAll(js("new Map"), ctx, &entries));
    CHECK(threw("TypeError"));
}

static void copies_collections(void)
{
    give("source", js("globalThis.m = new Map([[1, 'a'], ['\u011f', 2n], [null, 10n ** 40n], [true, 2.5]])"));
    give("copy", JSC__JSMap__tryCopy(js("m"), ctx));
    CHECK(holds("copy !== source && copy instanceof Map && String([...copy]) === String([...source]) && copy.get(null) === 10n ** 40n"));
    give("copy", JSC__JSSet__tryCopy(js("const thinned = new Set([1, 'two']); thinned.delete(1); thinned"), ctx));
    CHECK(holds("copy instanceof Set && [...copy].join() === 'two'"));
    CHECK(JSC__JSMap__tryCopy(js("new Map([[1, {}]])"), ctx) == LK_EMPTY);
    CHECK(JSC__JSMap__tryCopy(js("new Map([[[], 1]])"), ctx) == LK_EMPTY);
    CHECK(JSC__JSSet__tryCopy(js("new Set([Symbol()])"), ctx) == LK_EMPTY);
    CHECK(JSC__JSSet__tryCopy(js("let rope = 'r'.repeat(5000); rope += 's'.repeat(5000); new Set([rope])"), ctx) == LK_EMPTY);
    CHECK(JSC__JSSet__tryCopy(js("new Set(['t'.repeat(5000).slice(1)])"), ctx) == LK_EMPTY);
    CHECK(JSC__JSSet__tryCopy(js("new Set(['u'.repeat(5000), '\u011f'.repeat(5000)])"), ctx) != LK_EMPTY);
    CHECK(!JS_HasException(ctx));
}

static void iterates(void)
{
    LkValue map = js("globalThis.m = new Map([['a', 1], ['b', 2], ['c', 3]])");
    LkValue iterator = JSC__JSMap__entries(map, ctx);
    give("i", iterator);
    CHECK(holds("i.toString() === '[object Map Iterator]'"));
    LkValue value = LK_EMPTY;
    LkValue key = JSC__JSMapOrSetIterator__next(iterator, ctx, &value);
    give("key", key);
    CHECK(holds("key === 'a'") && value == js("1"));
    js("m.delete('b')");
    key = JSC__JSMapOrSetIterator__next(iterator, ctx, &value);
    give("key", key);
    CHECK(holds("key === 'c'") && value == js("3"));
    js("m.set('d', 4)");
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) != LK_EMPTY && value == js("4"));
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) == LK_EMPTY);
    js("m.set('e', 5)");
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) == LK_EMPTY);

    give("i", JSC__JSMap__keys(map, ctx));
    CHECK(holds("[...i].join() === 'a,c,d,e'"));
    give("i", JSC__JSMap__values(map, ctx));
    CHECK(holds("[...i].join() === '1,3,4,5'"));

    LkValue set = js("new Set(['x', 'y'])");
    iterator = JSC__JSSet__keys(set, ctx);
    value = LK_EMPTY;
    give("key", JSC__JSMapOrSetIterator__next(iterator, ctx, &value));
    CHECK(holds("key === 'x'") && value == LK_EMPTY);
    iterator = js("new Set([7]).entries()");
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) == js("7") && value == LK_EMPTY);
}

static void looks_ahead(void)
{
    LkValue map = js("globalThis.m = new Map([['gone', 0], ['a', 1], ['b', 2], ['c', 3]]); m.delete('gone'); m");
    LkValue iterator = JSC__JSMap__entries(map, ctx);
    CollectionsUpcoming upcoming = { 0 };
    JSC__JSMapOrSetIterator__upcoming(iterator, ctx, &upcoming);
    CHECK(upcoming.count == 3 && upcoming.stride == 2 && upcoming.has_values && upcoming.first_entry == 0);
    CHECK(upcoming.first[0] != upcoming.deleted);
    give("key", upcoming.first[0]);
    CHECK(holds("key === 'a'") && upcoming.first[1] == js("1") && upcoming.first[5] == js("3"));
    JSC__JSMapOrSetIterator__moveTo(iterator, ctx, upcoming.storage, 2);
    LkValue value = LK_EMPTY;
    give("key", JSC__JSMapOrSetIterator__next(iterator, ctx, &value));
    CHECK(holds("key === 'c'") && value == js("3"));

    upcoming = (CollectionsUpcoming){ 0 };
    JSC__JSMapOrSetIterator__upcoming(iterator, ctx, &upcoming);
    CHECK(upcoming.count == 0 && upcoming.storage == 0);
    JSC__JSMapOrSetIterator__moveTo(iterator, ctx, upcoming.storage, 0);
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) == LK_EMPTY);
    JSC__JSMapOrSetIterator__upcoming(iterator, ctx, &upcoming);
    CHECK(upcoming.count == 0);

    LkValue big = js("new Set(Array.from({ length: 70000 }, (_, i) => i))");
    iterator = JSC__JSSet__keys(big, ctx);
    JSC__JSMapOrSetIterator__upcoming(iterator, ctx, &upcoming);
    CHECK(upcoming.count == COLLECTIONS_QUICK_ENTRIES && upcoming.stride == 1 && !upcoming.has_values);
    CHECK(upcoming.first[31] == js("31"));
    JSC__JSMapOrSetIterator__moveTo(iterator, ctx, upcoming.storage, upcoming.count);
    CHECK(JSC__JSMapOrSetIterator__next(iterator, ctx, &value) == js("32"));
}

static void what_was_looked_at_stays_alive(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue map = js("globalThis.held = new Map([1, 2].map(n => [{ n }, { twice: n * 2 }])); "
                     "globalThis.weaks = [...held].map(([, value]) => new WeakRef(value)); held");
    LkValue iterator = JSC__JSMap__entries(map, ctx);
    CollectionsUpcoming upcoming = { 0 };
    JSC__JSMapOrSetIterator__upcoming(iterator, ctx, &upcoming);
    CHECK(upcoming.count == 2);
    LkValue key = upcoming.first[0];
    LkValue value = upcoming.first[1];
    JSC__JSMap__clear(map, ctx);
    collect();
    CHECK(holds("weaks[0].deref()?.twice === 2 && weaks[1].deref()?.twice === 4"));
    JSC__JSMapOrSetIterator__moveTo(iterator, ctx, upcoming.storage, 1);
    collect();
    give("key", key);
    give("value", value);
    CHECK(holds("key.n === 1 && value.twice === 2"));
    CHECK(holds("weaks[1].deref() === undefined"));
    js("key = value = undefined");
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(holds("weaks[0].deref() === undefined"));
}

RUN_TESTS({ "creates arrays", creates_arrays },
    { "pushes and puts", pushes_and_puts },
    { "reads an index", reads_an_index },
    { "knows the length and the holes", knows_the_length_and_the_holes },
    { "reads elements as they are stored", reads_elements_as_they_are_stored },
    { "lists sparse indices", lists_sparse_indices },
    { "has no vector of handles", has_no_vector_of_handles },
    { "copies the vector", copies_the_vector },
    { "tells what it holds", tells_what_it_holds },
    { "tells whether iteration is observable", tells_whether_iteration_is_observable },
    { "freezes", freezes },
    { "puts into a new array", puts_into_a_new_array },
    { "lengthens", lengthens },
    { "copies arrays", copies_arrays },
    { "creates arrays of bytes", creates_arrays_of_bytes },
    { "collects buffer spans", collects_buffer_spans },
    { "finds the realm", finds_the_realm },
    { "finds the realm behind any number of proxies", finds_the_realm_behind_any_number_of_proxies },
    { "keeps values in slots", keeps_values_in_slots },
    { "works with a map", works_with_a_map },
    { "asks for a key and counts a set", asks_for_a_key_and_counts_a_set },
    { "adds many", adds_many },
    { "copies collections", copies_collections },
    { "iterates", iterates },
    { "looks ahead", looks_ahead },
    { "what was looked at stays alive", what_was_looked_at_stays_alive })
