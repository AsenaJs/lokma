#include "harness.h"
#include "../glue/node_buffer.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#define STAND_IN(symbol)                                                                          \
    LkValue symbol(JSContext *context, LkCallFrame *frame)                                        \
    {                                                                                             \
        return lk_own(context, JS_NewString(context, #symbol));                                   \
    }

#define X(name) STAND_IN(jsBufferPrototypeFunction_##name)
NODE_BUFFER_PROTOTYPE_METHODS(X)
#undef X

STAND_IN(jsBufferConstructorFunction_alloc)
STAND_IN(jsBufferConstructorFunction_allocUnsafe)
STAND_IN(jsBufferConstructorFunction_allocUnsafeSlow)
STAND_IN(jsBufferConstructorFunction_byteLength)
STAND_IN(jsBufferConstructorFunction_compare)
STAND_IN(jsBufferConstructorFunction_concat)
STAND_IN(jsBufferConstructorFunction_copyBytesFrom)
STAND_IN(jsBufferConstructorFunction_isEncoding)
STAND_IN(jsStringDecoderPrototypeFunction_write)
STAND_IN(jsStringDecoderPrototypeFunction_end)
STAND_IN(jsStringDecoderPrototypeFunction_text)

LkValue constructJSBuffer(JSContext *context, LkCallFrame *frame)
{
    return lk_own(context, JS_NewString(context, "constructed"));
}

LkValue callJSBuffer(JSContext *context, LkCallFrame *frame)
{
    return lk_own(context, JS_NewString(context, "called"));
}

int32_t Bun__StringDecoder__encoding(JSContext *context, LkValue value)
{
    if (value == LK_UNDEFINED || value == LK_NULL)
        return 0;
    static const char *const names[] = { "utf8", "ucs2", "utf16le", "latin1", "ascii", "base64", "base64url", "hex" };
    const char *text = JS_ToCString(context, lk_decode(value));
    if (!text)
        return -1;
    int32_t found = -1;
    for (size_t i = 0; i < countof(names); i++)
        if (!strcmp(text, names[i]))
            found = i;
    if (!strcmp(text, "ucs2"))
        found = 2;
    if (found < 0)
        JS_ThrowTypeError(context, "Unknown encoding: %s", text);
    JS_FreeCString(context, text);
    return found;
}

static JSValue decode_symbol;
static JSValue natives;

LkValue lk_private_symbol(JSRuntime *engine, LkPrivateName name)
{
    return lk_peek(name == LK_PRIVATE_decode ? decode_symbol : JS_UNDEFINED);
}

LkValue lk_builtins_natives(JSContext *context)
{
    return lk_peek(natives);
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    char source[128];
    snprintf(source, sizeof(source), "(function %s(a) { return [this, '%s', a] })", name, name);
    return lk_own(context, JS_Eval(context, source, strlen(source), "builtin.js", JS_EVAL_TYPE_GLOBAL));
}

typedef struct Adopted {
    void (*release)(void *bytes, void *context);
    void *context;
} Adopted;

static void *adopted_realloc(JSRuntime *engine, void *opaque, void *bytes, size_t size)
{
    Adopted *adopted = opaque;
    if (size)
        return NULL;
    if (adopted->release)
        adopted->release(bytes, adopted->context);
    free(adopted);
    return NULL;
}

LkValue Bun__makeArrayBufferWithBytesNoCopy(JSContext *context, const void *bytes, size_t length,
    void (*release)(void *bytes, void *context), void *opaque)
{
    Adopted *adopted = malloc(sizeof(*adopted));
    *adopted = (Adopted){ release, opaque };
    return lk_own(context, JS_NewArrayBuffer(context, (uint8_t *)bytes, length, 0, adopted_realloc, adopted, false));
}

static int released;
static void *released_context;

static void count_release(void *bytes, void *context)
{
    released++;
    released_context = context;
}

static void give_buffer(const char *name, LkValue v)
{
    give(name, v);
}

static void forget(const char *name)
{
    char source[64];
    snprintf(source, sizeof(source), "globalThis.%s = undefined", name);
    js(source);
}

static void the_prototype_is_that_of_node(void)
{
    decode_symbol = JS_NewPrivateSymbol(ctx, "decode");
    natives = JS_NewObject(ctx);
    give("Buffer", lk_node_buffer_constructor(ctx));
    CHECK(holds("Object.getPrototypeOf(Buffer.prototype) === Uint8Array.prototype"));
    CHECK(holds("Object.getPrototypeOf(Buffer) === Uint8Array"));
    CHECK(holds("Buffer.prototype.constructor === Buffer && Buffer.prototype[Symbol.species] === Buffer"));
    CHECK(holds(
        "describe = object => Reflect.ownKeys(object).map(key => {"
        "  const p = Object.getOwnPropertyDescriptor(object, key);"
        "  return String(key) + ':' + (p.writable ? 'w' : '') + (p.enumerable ? 'e' : '') + (p.configurable ? 'c' : '') + (p.get ? 'G' : '')"
        "    + (typeof p.value === 'function' && p.value.name ? ':' + p.value.name + '/' + p.value.length : '');"
        "}).join(' '); true"));
    CHECK(holds(
        "describe(Buffer.prototype).startsWith('asciiSlice:wec:asciiSlice/2 asciiWrite:wec:asciiWrite/3 base64Slice:wec:base64Slice/2 ')"));
    CHECK(holds("describe(Buffer.prototype).includes(' latin1Write:wec:latin1Write/3 offset:cG parent:cG readBigInt64:wec:readBigInt64/1 ')"));
    CHECK(holds("describe(Buffer.prototype).includes(' swap64:wec:swap64/0 toJSON:wec:toJSON/1 toLocaleString:wec:toString/4 toString:wec:toString/4 ucs2Slice:wec:ucs2Slice/2 ')"));
    CHECK(holds("describe(Buffer.prototype).includes(' writeUIntLE:wec:writeUIntLE/3 readUintBE:wec:readUIntBE/2 ')"));
    CHECK(holds("describe(Buffer.prototype).endsWith(' writeBigUint64LE:wec:writeBigUInt64LE/3 constructor:wc:Buffer/3 "
                "Symbol(Symbol.toStringTag):c Symbol(nodejs.util.inspect.custom):wec:inspect/2 Symbol(Symbol.species):e:Buffer/3')"));
    CHECK(holds("Reflect.ownKeys(Buffer.prototype).length === 113"));
    CHECK(holds("Buffer.prototype.toLocaleString === Buffer.prototype.toString"));
    CHECK(holds("Buffer.prototype.readUint8 === Buffer.prototype.readUInt8"));
    CHECK(holds("Buffer.prototype.subarray !== Buffer.prototype.slice && Buffer.prototype.subarray.name === 'subarray'"));
    CHECK(holds("Buffer.prototype[Symbol.for('nodejs.util.inspect.custom')] === Buffer.prototype.inspect"));
}

static void every_method_calls_its_function(void)
{
    CHECK(holds("Buffer.prototype.readBigInt64() === 'jsBufferPrototypeFunction_readBigInt64LE'"));
    CHECK(holds("Buffer.prototype.ucs2Write() === 'jsBufferPrototypeFunction_utf16leWrite'"));
    CHECK(holds("Buffer.prototype.subarray() === 'jsBufferPrototypeFunction_slice'"));
    CHECK(holds("Buffer.prototype.writeUint32() === 'jsBufferPrototypeFunction_writeUInt32LE'"));
    CHECK(holds("Buffer.concat() === 'jsBufferConstructorFunction_concat'"));
    CHECK(holds("Buffer.isEncoding('a') === 'jsBufferConstructorFunction_isEncoding'"));
    CHECK(holds("Buffer.prototype.toJSON.call(1)[1] === 'toJSON'"));
    CHECK(holds("Buffer.prototype.parent[1] === 'parent' && Buffer.prototype.offset[1] === 'offset'"));
    CHECK(holds("Buffer.from(2)[1] === 'from' && Buffer.isBuffer(3)[1] === 'isBuffer'"));
}

static void the_constructor_is_that_of_node(void)
{
    CHECK(holds("Object.getOwnPropertyNames(Buffer).join() === 'alloc,allocUnsafe,allocUnsafeSlow,byteLength,compare,concat,copyBytesFrom,from,isBuffer,isEncoding,length,name,prototype,poolSize'"));
    CHECK(holds("Buffer.name === 'Buffer' && Buffer.length === 3 && Buffer.poolSize === 8192"));
    CHECK(holds("Object.keys(Buffer).join() === 'alloc,allocUnsafe,allocUnsafeSlow,byteLength,compare,concat,copyBytesFrom,from,isBuffer,isEncoding,poolSize'"));
    CHECK(holds("const p = Object.getOwnPropertyDescriptor(Buffer, 'prototype'); !p.writable && !p.enumerable && !p.configurable"));
    CHECK(holds("Buffer(1) === 'called'"));
    CHECK(holds("String(Reflect.construct(Buffer, [1])) === 'constructed'"));
    CHECK(holds("new Buffer.alloc(1) === 'jsBufferConstructorFunction_alloc'"));
    CHECK(holds("let refused = false; try { new Buffer.byteLength('') } catch (e) { refused = e instanceof TypeError } refused"));
}

static void allocates_buffers(void)
{
    uint8_t *bytes = NULL;
    give_buffer("made", JSBuffer__bufferUninitialized(ctx, 4, &bytes));
    CHECK(bytes != NULL);
    memcpy(bytes, "abcd", 4);
    CHECK(holds("Object.getPrototypeOf(made) === Buffer.prototype && made.length === 4"));
    CHECK(holds("made.join() === '97,98,99,100' && Object.prototype.toString.call(made) === '[object Uint8Array]'"));
    CHECK(holds("made.buffer.byteLength === 4 && made.byteOffset === 0"));
    CHECK(holds("made.buffer.transfer(8).byteLength === 8 && made.length === 0"));

    give_buffer("zeroed", JSBuffer__bufferFromLength(ctx, 3));
    CHECK(holds("zeroed.join() === '0,0,0' && Object.getPrototypeOf(zeroed) === Buffer.prototype"));
    give_buffer("none", JSBuffer__bufferFromLength(ctx, 0));
    CHECK(holds("none.length === 0 && Object.getPrototypeOf(none) === Buffer.prototype"));

    CHECK(JSBuffer__bufferFromLength(ctx, -1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.code === 'ERR_OUT_OF_RANGE'"));
    CHECK(JSBuffer__bufferFromLength(ctx, (int64_t)INT32_MAX + 1) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(JSBuffer__bufferUninitialized(ctx, SIZE_MAX, &bytes) == LK_EMPTY);
    CHECK(threw("RangeError"));
    forget("made");
}

struct BufferNative {
    LkValue wrapper;
};

LkValue JSC__ArrayBuffer__toJS(struct BufferNative *native, JSContext *context)
{
    return native->wrapper == LK_EMPTY ? LK_EMPTY : lk_own(context, lk_dup(native->wrapper));
}

static void makes_buffers_of_native_stores(void)
{
    struct BufferNative native = { js("store = new Uint8Array([7, 8]).buffer") };
    give_buffer("over_store", JSBuffer__createWithArrayBuffer(ctx, &native));
    CHECK(holds("over_store.buffer === store && over_store.join() === '7,8'"));
    CHECK(holds("Object.getPrototypeOf(over_store) === Buffer.prototype"));
    native.wrapper = LK_EMPTY;
    CHECK(JSBuffer__createWithArrayBuffer(ctx, &native) == LK_EMPTY);
}

static void makes_views_of_array_buffers(void)
{
    LkValue source = js("source = new Uint8Array([1, 2, 3, 4, 5]).buffer");
    give_buffer("view", JSBuffer__bufferOfArrayBuffer(ctx, source, 1, 3));
    CHECK(holds("view.join() === '2,3,4' && view.buffer === source && view.byteOffset === 1"));
    CHECK(holds("Object.getPrototypeOf(view) === Buffer.prototype"));
    CHECK(holds("view[0] = 9; new Uint8Array(source)[1] === 9"));
    CHECK(JSBuffer__bufferOfArrayBuffer(ctx, source, 6, 0) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(JSBuffer__bufferOfArrayBuffer(ctx, source, 2, 4) == LK_EMPTY);
    CHECK(threw("RangeError"));

    LkValue resizable = js("resizable = new ArrayBuffer(4, { maxByteLength: 8 })");
    give_buffer("tracking", JSBuffer__bufferOfArrayBuffer(ctx, resizable, 1, SIZE_MAX));
    give_buffer("fixed", JSBuffer__bufferOfArrayBuffer(ctx, resizable, 1, 2));
    CHECK(holds("tracking.length === 3 && fixed.length === 2"));
    CHECK(holds("resizable.resize(8); tracking.length === 7 && fixed.length === 2"));
    CHECK(holds("resizable.resize(0); tracking.length === 0 && fixed.length === 0"));

    LkValue gone = js("gone = new ArrayBuffer(2); gone.transfer(); gone");
    CHECK(JSBuffer__bufferOfArrayBuffer(ctx, gone, 0, 0) == LK_EMPTY);
    CHECK(threw("TypeError"));
    LkValue shared = js("shared = new SharedArrayBuffer(4)");
    give_buffer("over_shared", JSBuffer__bufferOfArrayBuffer(ctx, shared, 0, 4));
    CHECK(holds("over_shared.buffer === shared && over_shared.length === 4"));
}

static void makes_views_of_views(void)
{
    LkValue source = js("source = new Uint8Array([1, 2, 3, 4, 5]).subarray(1)");
    give_buffer("part", JSBuffer__bufferOfView(ctx, source, 2, 2));
    CHECK(holds("part.join() === '3,4' && part.buffer === source.buffer && part.byteOffset === 2"));
    CHECK(holds("Object.getPrototypeOf(part) === Buffer.prototype"));
    CHECK(JSBuffer__bufferOfView(ctx, source, 4, 4) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("source.buffer.transfer(); true"));
    CHECK(JSBuffer__bufferOfView(ctx, source, 0, 0) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void copies_array_likes(void)
{
    give_buffer("copied", JSBuffer__bufferOfArrayLike(ctx, js("[1, 2.9, -1, 257, NaN, Infinity, , '7', { valueOf: () => 8 }]")));
    CHECK(holds("copied.join() === '1,2,255,1,0,0,0,7,8' && Object.getPrototypeOf(copied) === Buffer.prototype"));
    give_buffer("empty", JSBuffer__bufferOfArrayLike(ctx, js("[]")));
    CHECK(holds("empty.length === 0 && Object.getPrototypeOf(empty) === Buffer.prototype"));
    give_buffer("like", JSBuffer__bufferOfArrayLike(ctx, js("({ length: 2, 0: 5, 1: 6 })")));
    CHECK(holds("like.join() === '5,6' && Object.getPrototypeOf(like) === Buffer.prototype"));
    give_buffer("iterated", JSBuffer__bufferOfArrayLike(ctx, js("new Set([3, 4])")));
    CHECK(holds("iterated.join() === '3,4'"));
    give_buffer("wide", JSBuffer__bufferOfArrayLike(ctx, js("new Uint16Array([257, 2])")));
    CHECK(holds("wide.join() === '1,2' && Object.getPrototypeOf(wide) === Buffer.prototype"));
    CHECK(JSBuffer__bufferOfArrayLike(ctx, js("new BigInt64Array(1)")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(JSBuffer__bufferOfArrayLike(ctx, js("[1, { valueOf() { throw new SyntaxError('no') } }]")) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(JSBuffer__bufferOfArrayLike(ctx, js("[1n]")) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void adopts_bytes(void)
{
    static char bytes[] = "xyz";
    released = 0;
    size_t mark = lk_scope_open(runtime);
    give_buffer("adopted", JSBuffer__bufferFromPointerAndLengthAndDeinit(ctx, bytes, 3, &released, count_release));
    lk_scope_close(runtime, mark);
    CHECK(holds("adopted.join() === '120,121,122' && Object.getPrototypeOf(adopted) === Buffer.prototype"));
    CHECK(holds("adopted[0] = 65; true"));
    CHECK(bytes[0] == 'A');
    CHECK(released == 0);
    mark = lk_scope_open(runtime);
    forget("adopted");
    lk_scope_close(runtime, mark);
    collect();
    lk_scope_close(runtime, lk_scope_open(runtime));
    CHECK(released == 1);
    CHECK(released_context == &released);
    give_buffer("nothing", JSBuffer__bufferFromPointerAndLengthAndDeinit(ctx, bytes, 0, &released_context, count_release));
    CHECK(holds("nothing.length === 0 && Object.getPrototypeOf(nothing) === Buffer.prototype"));
    CHECK(released == 2);
    CHECK(released_context == &released_context);

    mark = lk_scope_open(runtime);
    give_buffer("borrowed", JSBuffer__bufferFromPointerInPlace(ctx, bytes, 3, NULL, NULL));
    lk_scope_close(runtime, mark);
    CHECK(holds("borrowed[0] === 65 && borrowed.length === 3"));
    forget("borrowed");
}

static void tells_buffers_from_the_rest(void)
{
    give_buffer("made", JSBuffer__bufferFromLength(ctx, 1));
    CHECK(JSBuffer__isBuffer(ctx, js("made")));
    CHECK(!JSBuffer__isBuffer(ctx, js("new Uint8Array(1)")));
    CHECK(!JSBuffer__isBuffer(ctx, js("Buffer.prototype")));
    CHECK(!JSBuffer__isBuffer(ctx, js("({ __proto__: Buffer.prototype })")));
    CHECK(!JSBuffer__isBuffer(ctx, js("Object.setPrototypeOf(new Uint8Array(1), { __proto__: Buffer.prototype })")));
    CHECK(JSBuffer__isBuffer(ctx, js("Object.setPrototypeOf(new Uint8Array(1), Buffer.prototype)")));
    CHECK(!JSBuffer__isBuffer(ctx, js("'text'")));
    CHECK(!JSBuffer__isBuffer(ctx, js("5")));
    CHECK(!JSBuffer__isBuffer(ctx, LK_EMPTY));
}

static void each_realm_has_its_own(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    size_t mark = lk_scope_open(runtime);
    LkValue prototype = JSBuffer__prototype(other);
    CHECK(prototype != LK_EMPTY);
    CHECK(prototype != JSBuffer__prototype(ctx));
    LkValue made = JSBuffer__bufferFromLength(other, 1);
    CHECK(JSBuffer__isBuffer(ctx, made));
    CHECK(JSBuffer__inspectMaxBytes(other) == 50);
    lk_node_buffer_set_inspect_max_bytes(other, 7);
    CHECK(JSBuffer__inspectMaxBytes(other) == 7);
    CHECK(JSBuffer__inspectMaxBytes(ctx) == 50);
    CHECK(lk_buffer_is_inspect_function(js("Buffer.prototype.inspect")));
    CHECK(lk_buffer_is_inspect_function(lk_own(other, JS_GetPropertyStr(other, lk_decode(prototype), "inspect"))));
    CHECK(!lk_buffer_is_inspect_function(js("Buffer.prototype.toString")));
    CHECK(!lk_buffer_is_inspect_function(js("(function inspect() {})")));
    CHECK(!lk_buffer_is_inspect_function(LK_UNDEFINED));
    CHECK(lk_node_buffer_string_decoder(other) != lk_node_buffer_string_decoder(ctx));
    lk_scope_close(runtime, mark);
    lk_context_destroy(other);
}

static void *registers_after_a_failure(void *seen)
{
    JSRuntime *small = lk_runtime_create(NULL);
    LkRuntime *small_runtime = lk_runtime_of(small);
    JSContext *other = lk_context_create(small, NULL);
    size_t mark = lk_scope_open(small_runtime);
    double max = JSBuffer__inspectMaxBytes(other);
    while (small->js_class_id_alloc < small->class_count) {
        JSClassID spent = 0;
        JS_NewClassID(small, &spent);
    }
    JS_SetMemoryLimit(small, 1);
    bool refused = JSBuffer__prototype(other) == LK_EMPTY;
    bool thrown = JS_HasException(other);
    JS_SetMemoryLimit(small, 0);
    JS_FreeValue(other, JS_GetException(other));
    bool made = JSBuffer__prototype(other) != LK_EMPTY && !JS_HasException(other);
    lk_scope_close(small_runtime, mark);
    lk_context_destroy(other);
    bool gone = lk_runtime_destroy(small) == 0;
    *(bool *)seen = max == 50 && refused && thrown && made && gone;
    return NULL;
}

static void a_failed_registration_can_be_tried_again(void)
{
    bool good = false;
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, registers_after_a_failure, &good) == 0 && pthread_join(thread, NULL) == 0);
    CHECK(good);
}

static void is_array_looks_through_proxies(void)
{
    CHECK(JSBuffer__isArray(ctx, js("[1]")));
    CHECK(JSBuffer__isArray(ctx, js("new Proxy([], {})")));
    CHECK(!JSBuffer__isArray(ctx, js("({ length: 0 })")));
    CHECK(!JSBuffer__isArray(ctx, js("'a'")));
    CHECK(!JS_HasException(ctx));
    CHECK(!JSBuffer__isArray(ctx, js("const made = Proxy.revocable([], {}); made.revoke(); made.proxy")));
    CHECK(threw("TypeError"));
}

static void lists_own_properties(void)
{
    LkValue view = js(
        "view = new Uint8Array(2); view[Symbol('mark')] = 'é'; view.first = 1;"
        "Object.defineProperty(view, 'hidden', { value: '☃' });"
        "Object.defineProperty(view, 'computed', { enumerable: true, get() { reads++; return this.length } });"
        "reads = 0; view.gone = 0; delete view.gone; view");
    give("listed", JSBuffer__ownProperties(ctx, view, false));
    CHECK(holds("reads === 0 && listed.map(String).join() === 'first,first,computed,computed,mark,Symbol(mark)'"));
    give("listed", JSBuffer__ownProperties(ctx, view, true));
    CHECK(holds("listed.map(String).join() === 'first,first,hidden,hidden,computed,computed,mark,Symbol(mark)'"));
    give("listed", JSBuffer__ownProperties(ctx, js("new Uint8Array(3)"), true));
    CHECK(holds("listed.length === 0"));
    give("read", JSBuffer__property(ctx, view, js("'computed'")));
    CHECK(holds("read === 2 && reads === 1"));
    give("read", JSBuffer__property(ctx, view, js("Object.getOwnPropertySymbols(view)[0]")));
    CHECK(holds("read === 'é'"));
    LkValue failing = js("failing = new Uint8Array(1); Object.defineProperty(failing, 'no', { get() { throw new EvalError('no') } }); failing");
    CHECK(JSBuffer__property(ctx, failing, js("'no'")) == LK_EMPTY);
    CHECK(threw("EvalError"));
}

static void names_encodings(void)
{
    give("name", WebCore_BufferEncodingType_toJS(ctx, 0));
    CHECK(holds("name === 'utf8'"));
    give("name", WebCore_BufferEncodingType_toJS(ctx, 6));
    CHECK(holds("name === 'base64url'"));
    give("name", WebCore_BufferEncodingType_toJS(ctx, 8));
    CHECK(holds("name === 'buffer'"));
}

static void the_decoder_is_that_of_node(void)
{
    give("StringDecoder", lk_node_buffer_string_decoder(ctx));
    CHECK(holds("describe(StringDecoder.prototype) === 'lastChar:eG lastNeed:eG lastTotal:eG encoding:eG write:wec:write/1 end:wec:end/1 text:wec:text/2 constructor:wc:StringDecoder/0 Symbol(Symbol.toStringTag):c'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(StringDecoder.prototype, 'lastNeed').get.name === 'get lastNeed'"));
    CHECK(holds("StringDecoder.name === 'StringDecoder' && StringDecoder.length === 0"));
    CHECK(holds("Object.getPrototypeOf(StringDecoder) === Function.prototype && Object.getPrototypeOf(StringDecoder.prototype) === Object.prototype"));
    CHECK(holds("decoder = new StringDecoder(); decoder.encoding === 'utf8' && decoder.lastNeed === 0 && decoder.lastTotal === 0"));
    CHECK(holds("decoder.lastChar.join() === '0,0,0,0' && Object.getPrototypeOf(decoder.lastChar) === Buffer.prototype && decoder.lastChar !== decoder.lastChar"));
    CHECK(holds("decoder instanceof StringDecoder && Object.prototype.toString.call(decoder) === '[object StringDecoder]'"));
    CHECK(holds("new StringDecoder('hex').encoding === 'hex' && StringDecoder('base64').encoding === 'base64'"));
    CHECK(holds("decoder.write() === 'jsStringDecoderPrototypeFunction_write' && decoder.text() === 'jsStringDecoderPrototypeFunction_text'"));
    CHECK(holds("class Sub extends StringDecoder {}; const sub = new Sub('ucs2'); sub instanceof Sub && sub.encoding === 'utf16le'"));
    CHECK(holds("Object.getPrototypeOf(Reflect.construct(StringDecoder, [], Object.assign(function () {}, { prototype: 1 }))) === StringDecoder.prototype"));
    CHECK(holds("let caught = ''; try { new StringDecoder('nope') } catch (e) { caught = e.message } caught === 'Unknown encoding: nope'"));
    CHECK(holds("let read = ''; try { StringDecoder.prototype.lastNeed } catch (e) { read = e.message } read === 'The StringDecoder.lastNeed getter can only be used on instances of StringDecoder'"));
    CHECK(JSStringDecoder__state(ctx, js("decoder")) != NULL);
    CHECK(JSStringDecoder__state(ctx, js("decoder"))->encoding == 0);
}

static void a_state_outlives_what_replaces_it(void)
{
    CHECK(holds("replaced = Object.create(StringDecoder.prototype); StringDecoder.call(replaced, 'hex'); true"));
    NodeBufferDecoder *state = JSStringDecoder__state(ctx, js("replaced"));
    CHECK(state != NULL);
    CHECK(holds("StringDecoder.call(replaced, 'base64'); true"));
    collect();
    lk_scope_close(runtime, lk_scope_open(runtime));
    CHECK(state->encoding == 7);
    CHECK(JSStringDecoder__state(ctx, js("replaced"))->encoding == 5);
}

static void a_foreign_new_target_gets_its_own_realm(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    size_t mark = lk_scope_open(runtime);
    give("OtherDecoder", lk_node_buffer_string_decoder(other));
    give("foreign", lk_own(other, JS_Eval(other, "(function () {})", 16, "other.js", JS_EVAL_TYPE_GLOBAL)));
    CHECK(holds("foreign.prototype = 1; Object.getPrototypeOf(Reflect.construct(StringDecoder, [], foreign)) === OtherDecoder.prototype"));
    CHECK(holds("OtherDecoder = undefined; foreign = undefined; true"));
    lk_scope_close(runtime, mark);
    lk_context_destroy(other);
}

static void a_decoder_can_hang_on_another_object(void)
{
    CHECK(holds("host = Object.create(StringDecoder.prototype); StringDecoder.call(host, 'hex') === host"));
    CHECK(holds("Reflect.ownKeys(host).join() === 'encoding' && host.encoding === 'hex'"));
    CHECK(holds("const d = Object.getOwnPropertyDescriptor(host, 'encoding'); d.writable && d.configurable && !d.enumerable"));
    NodeBufferDecoder *state = JSStringDecoder__state(ctx, js("host"));
    CHECK(state != NULL && state->encoding == 7);
    CHECK(JSStringDecoder__state(ctx, js("Object.create(host)")) == state);
    CHECK(holds("let getter = false; try { host.lastNeed } catch (e) { getter = e instanceof TypeError } getter"));
    CHECK(JSStringDecoder__state(ctx, js("({})")) == NULL);
    CHECK(JSStringDecoder__state(ctx, js("Object.create(StringDecoder.prototype)")) == NULL);
    CHECK(JSStringDecoder__state(ctx, js("5")) == NULL);
    CHECK(JSStringDecoder__state(ctx, LK_UNDEFINED) == NULL);
    CHECK(holds("touched = 0; true"));
    CHECK(JSStringDecoder__state(ctx, js("new Proxy(host, { get() { touched++ }, getPrototypeOf() { touched++; return null } })")) == NULL);
    CHECK(holds("touched === 0"));
    CHECK(holds("let frozen = false; try { StringDecoder.call(Object.freeze({})) } catch (e) { frozen = e instanceof TypeError } frozen"));
    CHECK(!JS_HasException(ctx));
}

static void offers_what_other_units_read(void)
{
    CHECK(lk_node_buffer_install(ctx));
    give("natives", lk_peek(natives));
    CHECK(holds("natives.Buffer === Buffer"));
    give("module", lk_native_module_NodeStringDecoder(ctx));
    CHECK(holds("Object.keys(module).join() === 'StringDecoder' && module.StringDecoder === StringDecoder"));
    CHECK(holds("natives = undefined; module = undefined; true"));
    JS_FreeValue(ctx, natives);
    JS_FreeValue(ctx, decode_symbol);
}

RUN_TESTS({ "the prototype is that of node", the_prototype_is_that_of_node },
    { "every method calls its function", every_method_calls_its_function },
    { "the constructor is that of node", the_constructor_is_that_of_node },
    { "allocates buffers", allocates_buffers },
    { "makes views of array buffers", makes_buffers_of_native_stores },
    { "makes views of array buffers", makes_views_of_array_buffers },
    { "makes views of views", makes_views_of_views },
    { "copies array likes", copies_array_likes },
    { "adopts bytes", adopts_bytes },
    { "tells buffers from the rest", tells_buffers_from_the_rest },
    { "each realm has its own", each_realm_has_its_own },
    { "a failed registration can be tried again", a_failed_registration_can_be_tried_again },
    { "isArray looks through proxies", is_array_looks_through_proxies },
    { "lists own properties", lists_own_properties },
    { "names encodings", names_encodings },
    { "the decoder is that of node", the_decoder_is_that_of_node },
    { "a decoder can hang on another object", a_decoder_can_hang_on_another_object },
    { "a state outlives what replaces it", a_state_outlives_what_replaces_it },
    { "a foreign new target gets its own realm", a_foreign_new_target_gets_its_own_realm },
    { "offers what other units read", offers_what_other_units_read })
