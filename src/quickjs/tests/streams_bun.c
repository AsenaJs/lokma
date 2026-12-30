#include "harness.h"
#include "../glue/buffer.c"
#include "../glue/streams_bun.c"

#define CHECK_FIELD CHECK
#include "streams/native.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

bool JSC__JSValue__canBeFreedWhilePinned(LkValue value)
{
    return false;
}

void EncodedSlice__freeGlobal(const unsigned char *bytes, size_t length)
{
    abort();
}

LkValue JSBuffer__prototype(JSContext *asked)
{
    abort();
}

static bool is_terminating;
static bool is_forbidden;
static int loads;

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *asked)
{
    return is_terminating;
}

bool JSC__VM__executionForbidden(JSRuntime *asked)
{
    return is_forbidden;
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *asked)
{
    return false;
}

void Bun__Process__queueNextTick2(JSContext *asked, LkValue function, LkValue first, LkValue second)
{
    CHECK(second == LK_UNDEFINED);
    give("ticked", function);
    give("tickArgument", first);
    js("if (tickArgument === 'refuse') throw new RangeError('no tick'); undefined");
}

void Body__finishBlobOfStream(JSContext *asked, LkValue blob, LkValue content_type, uint8_t facts)
{
    give("blob", blob);
    give("type", content_type);
    give("facts", lk_peek(js_int32(facts)));
    js("if (type === 'refuse') throw new TypeError('no type'); undefined");
}

LkValue getArrayBufferSinkConstructor(JSContext *asked)
{
    return js("if (globalThis.noSink) throw new TypeError('no sink'); (class ArrayBufferSink {})");
}

/// `entry.ts` is the global object `entry` here.
LkValue lk_streams_export(JSContext *asked, const char *module, const char *name)
{
    loads++;
    CHECK(!strcmp(module, "internal:webstreams/entry") || !strcmp(module, "internal:webstreams/codec"));
    give("entryName", lk_own(asked, JS_NewString(asked, name)));
    return js("if (globalThis.brokenEntry) throw new SyntaxError('broken module'); entry(entryName)");
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

static void remembers_the_brand(void)
{
    js("var stamp = function (object) { return object };"
       "var Branded = class extends stamp { #internal; constructor(object, internal) { super(object); this.#internal = internal } static replace(object, internal) { object.#internal = internal } };"
       "var create = internal => { var facade = {}; new Branded(facade, internal); return facade };"
       "var fields = more => ({ state: 'readable', reader: undefined, storedError: undefined, isDisturbed: false, isLockedWithoutReader: false,"
       "  lazySource: undefined, bodyFacts: 0, native: undefined, taker: 0, ...more });"
       "var nativeOf = (kind, isText = false) => { var native = { handle: { kind }, isText }; return fields({ native, lazySource: native }) };"
       "var internal = fields(); var stream = create(internal);");
    CHECK(!ReadableStream__is(js("stream")));
    LkValue nothing[] = { js("({})") };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = nothing };
    CHECK(streamsRememberReadableBrand(ctx, &frame) == LK_EMPTY);
    CHECK(threw("TypeError"));
    frame.argc = 0;
    CHECK(streamsRememberReadableBrand(ctx, &frame) == LK_EMPTY);
    CHECK(threw("TypeError"));
    LkValue sample[] = { js("create({})") };
    frame.argc = 1;
    frame.argv = sample;
    CHECK(streamsRememberReadableBrand(ctx, &frame) == LK_UNDEFINED);
    CHECK(streamsRememberReadableBrand(ctx, &frame) == LK_UNDEFINED);
    CHECK(ReadableStream__is(js("stream")));
    CHECK(ReadableStream__is(js("Object.freeze(create(internal))")));
    const char *others[] = { "undefined", "null", "1", "'text'", "Symbol()", "({})", "Object.create(stream)", "new Proxy(stream, {})", "[]" };
    for (size_t i = 0; i < countof(others); i++)
        CHECK(!ReadableStream__is(js(others[i])));
    CHECK(!ReadableStream__is(LK_EMPTY));
    CHECK(Bun__Bindgen__isReadableStream(js("stream")) && !Bun__Bindgen__isReadableStream(js("({})")));
}

static void answers_about_streams(void)
{
    LkValue stream = js("stream");
    CHECK(!ReadableStream__isDisturbed(stream, ctx) && !ReadableStream__isLocked(stream, ctx) && !ReadableStream__isClosedUnread(stream, ctx));
    CHECK(ReadableStream__storedError(stream) == LK_EMPTY);
    ReadableStream__setBodyFacts(stream, 129);
    CHECK(ReadableStream__bodyFacts(stream) == 129 && holds("internal.bodyFacts === 129"));

    CHECK(ReadableStream__isLocked(js("create(fields({ reader: {} }))"), ctx));
    CHECK(ReadableStream__isLocked(js("create(fields({ isLockedWithoutReader: true }))"), ctx));
    CHECK(ReadableStream__isLocked(js("create(fields({ taker: 2 }))"), ctx));
    CHECK(ReadableStream__isClosedUnread(js("create(fields({ state: 'closed' }))"), ctx));
    CHECK(!ReadableStream__isClosedUnread(js("create(fields({ state: 'closed', isDisturbed: true }))"), ctx));
    CHECK(!ReadableStream__isClosedUnread(js("create(fields({ state: 'closed', reader: {} }))"), ctx));
    give("stored", ReadableStream__storedError(js("create(fields({ state: 'errored', storedError: fields }))")));
    CHECK(holds("stored === fields"));
    CHECK(ReadableStream__storedError(js("create(fields({ state: 'errored' }))")) == LK_UNDEFINED);

    ReadableStream__markConsumedAsBody(stream, ctx);
    CHECK(holds("internal.isDisturbed === true && internal.taker === 1"));
    CHECK(ReadableStream__isDisturbed(stream, ctx) && ReadableStream__isLocked(stream, ctx));
}

static void tags_streams(void)
{
    static const struct {
        const char *source;
        int32_t tag;
        int32_t unstarted;
    } cases[] = {
        { "fields()", 0, 0 },
        { "nativeOf('blob')", 1, 1 },
        { "nativeOf('file')", 2, 2 },
        { "nativeOf('bytes')", 4, 4 },
        { "nativeOf('other')", 0, 0 },
        { "({ ...nativeOf('bytes'), lazySource: undefined })", 4, 0 },
        { "({ ...nativeOf('bytes'), taker: 1 })", 4, 0 },
        { "({ ...nativeOf('bytes'), isLockedWithoutReader: true })", 4, 0 },
        { "({ ...nativeOf('bytes'), state: 'closed' })", 4, 0 },
        { "({ ...nativeOf('bytes'), state: 'errored' })", 0, 0 },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        char text[128];
        snprintf(text, sizeof(text), "internal = %s; stream = create(internal)", cases[i].source);
        LkValue stream = js(text);
        void *source = NULL;
        CHECK(ReadableStreamTag__taggedStream(stream, &source) == cases[i].tag);
        CHECK(!source == !cases[i].tag);
        if (source) {
            give("source", native_object(source));
            CHECK(holds("source === internal.native.handle"));
        }
        source = NULL;
        CHECK(ReadableStreamTag__unstarted(stream, &source) == cases[i].unstarted);
        CHECK(!source == !cases[i].unstarted);
        LkValue possible = stream;
        CHECK(ReadableStreamTag__tagged(ctx, &possible, &source) == cases[i].tag && possible == stream);
    }
    void *source = NULL;
    CHECK(ReadableStreamTag__taggedStream(js("({})"), &source) == -1 && ReadableStreamTag__unstarted(LK_NULL, &source) == -1 && !source);
}

static void makes_streams_of_iterables(void)
{
    js("var seen = []; var entry = name => (...all) => (seen.push([name, ...all]), globalThis.result);"
       "var last = () => seen.splice(0).map(all => all.map(String).join(' ')).join();"
       "var result = { made: true };");
    void *source = NULL;
    const char *not_iterable[] = { "1", "undefined", "({})", "[]", "() => {}", "(function* () {})", "({ [Symbol.asyncIterator]: 1 })" };
    for (size_t i = 0; i < countof(not_iterable); i++) {
        LkValue value = js(not_iterable[i]);
        LkValue possible = value;
        CHECK(ReadableStreamTag__tagged(ctx, &possible, &source) == -1 && possible == value);
    }
    CHECK(holds("seen.length === 0"));
    const char *iterable[] = { "(async function* () {})", "(async function* () {})()", "({ [Symbol.asyncIterator]() {} })" };
    for (size_t i = 0; i < countof(iterable); i++) {
        LkValue possible = js(iterable[i]);
        CHECK(ReadableStreamTag__tagged(ctx, &possible, &source) == 0);
        give("made", possible);
        CHECK(holds("made === result && seen.length === 1 && seen.pop()[0] === 'createFromAsyncIterable'"));
    }
    LkValue possible = js("({ get [Symbol.asyncIterator]() { throw new RangeError('no') } })");
    CHECK(ReadableStreamTag__tagged(ctx, &possible, &source) == -1);
    CHECK(threw("RangeError"));
    CHECK(!source);
}

static void calls_the_entry(void)
{
    LkValue stream = js("internal = fields(); stream = create(internal); stream.toString = () => 'stream'; stream");
    LkValue reason = js("'reason'");
    ReadableStream__cancel(stream, ctx);
    ReadableStream__cancelWithReason(stream, ctx, reason);
    ReadableStream__error(stream, ctx, reason);
    ReadableStream__closeConsumedAsBody(stream, ctx);
    CHECK(holds("last() === 'abort stream,cancel stream reason,error stream reason,closeConsumed stream'"));
    LkValue other = js("({})");
    ReadableStream__cancel(other, ctx);
    ReadableStream__cancelWithReason(other, ctx, reason);
    ReadableStream__error(other, ctx, reason);
    ReadableStream__closeConsumedAsBody(other, ctx);
    ReadableStream__markConsumedAsBody(other, ctx);
    ReadableStream__setBodyFacts(other, 1);
    CHECK(!ReadableStream__bodyFacts(other) && !ReadableStream__isLocked(other, ctx) && !ReadableStream__isDisturbed(other, ctx));
    CHECK(holds("seen.length === 0"));

    CHECK(ReadableStream__empty(ctx) == js("result"));
    ReadableStream__used(ctx, true);
    ReadableStream__used(ctx, false);
    ReadableStream__errored(ctx, reason);
    ReadableStream__fromDecodedText(ctx, reason);
    ReadableStream__textDecodeFrom(ctx, stream);
    ZigGlobalObject__createNativeReadableStream(ctx, reason);
    ZigGlobalObject__createNativeTextReadableStream(ctx, reason);
    Bun__NativeStreamSourceAdapter__onClose(ctx, reason);
    CHECK(holds("last() === 'createClosed,createUsed true,createUsed false,createErrored reason,createOfText reason,textStream stream,"
                "createNativeStream reason false,createNativeStream reason true,sourceClosed reason'"));

    ZigGlobalObject__readableStreamToArrayBuffer(ctx, stream);
    ZigGlobalObject__readableStreamToBytes(ctx, stream);
    ZigGlobalObject__readableStreamToText(ctx, stream);
    ZigGlobalObject__readableStreamToJSON(ctx, stream);
    ZigGlobalObject__readableStreamToFormData(ctx, stream, reason);
    ZigGlobalObject__readableStreamToBodyBlob(ctx, stream, reason);
    CHECK(holds("last() === 'toArrayBuffer stream,toBytes stream,toText stream,toJSON stream,toFormData stream reason,toBodyBlob stream reason'"));
    LkValue arguments[] = { stream, reason };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 2, .argv = arguments };
    LkHostFunction *consumers[] = {
        jsFunctionReadableStreamToText, jsFunctionReadableStreamToArray, jsFunctionReadableStreamToArrayBuffer, jsFunctionReadableStreamToBytes,
        jsFunctionReadableStreamToJSON, jsFunctionReadableStreamToBlob, jsFunctionReadableStreamToFormData,
    };
    for (size_t i = 0; i < countof(consumers); i++)
        CHECK(consumers[i](ctx, &frame) == js("result"));
    CHECK(holds("seen.splice(0).map(([name, a, b]) => name + (a === stream) + b).join() === "
                "'toTexttruereason,toArraytruereason,toArrayBuffertruereason,toBytestruereason,toJSONtruereason,toBlobtruereason,toFormDatatruereason'"));
    frame.argc = 0;
    jsFunctionReadableStreamToText(ctx, &frame);
    CHECK(holds("seen.splice(0).join() === 'toText,,'"));

    LkValue (*constructors[])(JSContext *asked) = {
        getCompressionStreamConstructor, getDecompressionStreamConstructor, getTextEncoderStreamConstructor, getTextDecoderStreamConstructor,
    };
    const char *names[] = { "CompressionStream", "DecompressionStream", "TextEncoderStream", "TextDecoderStream" };
    for (size_t i = 0; i < countof(constructors); i++) {
        CHECK(constructors[i](ctx) != LK_EMPTY);
        give("asked", lk_own(ctx, JS_NewString(ctx, names[i])));
        CHECK(holds("entryName === asked"));
    }

    int before = loads;
    ReadableStream__empty(ctx);
    CHECK(loads == before);
    js("seen = []");
}

/// A stream over the bytes of a Blob sleeps: its public object has the source in place of the internal part until the entry wakes it.
static void lets_streams_sleep(void)
{
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 2 };
    LkValue wrong[] = { js("({ a: 1 })"), js("({})") };
    frame.argv = wrong;
    CHECK(streamsRememberSleeper(ctx, &frame) == LK_EMPTY);
    CHECK(threw("TypeError"));
    LkValue sample[] = { js("var taken = {}; var asleep = create(taken); asleep"), js("taken") };
    frame.argv = sample;
    CHECK(streamsRememberSleeper(ctx, &frame) == LK_UNDEFINED && streamsRememberSleeper(ctx, &frame) == LK_UNDEFINED);

    LkValue handle = js("var handle = { kind: 'blob' }; handle");
    LkValue stream = ZigGlobalObject__createNativeReadableStream(ctx, handle);
    give("stream", stream);
    CHECK(holds("seen.length === 0 && Object.getPrototypeOf(stream) === Object.prototype && Reflect.ownKeys(stream).length === 0"));
    void *source = NULL;
    CHECK(ReadableStream__is(stream) && ReadableStreamTag__taggedStream(stream, &source) == 1 && source == JS_VALUE_GET_PTR(lk_decode(handle)));
    source = NULL;
    CHECK(ReadableStreamTag__unstarted(stream, &source) == 1 && source == JS_VALUE_GET_PTR(lk_decode(handle)));
    CHECK(!ReadableStream__isDisturbed(stream, ctx) && !ReadableStream__isLocked(stream, ctx) && !ReadableStream__isClosedUnread(stream, ctx));
    CHECK(ReadableStream__storedError(stream) == LK_EMPTY);
    ReadableStream__setBodyFacts(stream, 5);
    CHECK(ReadableStream__bodyFacts(stream) == 5 && holds("handle.bodyFacts === 5"));
    LkValue fact[] = { handle };
    frame.argc = 1;
    frame.argv = fact;
    CHECK(streamsBodyFactsOfSource(ctx, &frame) == lk_peek(js_int32(5)));

    ReadableStream__closeConsumedAsBody(stream, ctx);
    ReadableStream__closeConsumedAsBody(stream, ctx);
    CHECK(holds("seen.length === 0"));
    CHECK(ReadableStream__is(stream) && ReadableStream__isDisturbed(stream, ctx) && ReadableStream__isLocked(stream, ctx) && !ReadableStream__isClosedUnread(stream, ctx));
    source = NULL;
    CHECK(ReadableStreamTag__taggedStream(stream, &source) == 0 && ReadableStreamTag__unstarted(stream, &source) == 0 && !source);
    ReadableStream__setBodyFacts(stream, 7);
    CHECK(!ReadableStream__bodyFacts(stream) && ReadableStream__storedError(stream) == LK_EMPTY);

    js("var usual = entry; entry = name => name !== 'awaken' ? usual(name) : stream => (seen.push([name]), Branded.replace(stream, internal = fields({ native: { handle } })))");
    stream = ZigGlobalObject__createNativeReadableStream(ctx, handle);
    give("stream", stream);
    ReadableStream__markConsumedAsBody(stream, ctx);
    CHECK(holds("last() === 'awaken' && internal.taker === 1 && internal.isDisturbed === true"));
    CHECK(ReadableStream__isDisturbed(stream, ctx) && ReadableStream__isLocked(stream, ctx));
    CHECK(!ReadableStream__tryLockNative(ZigGlobalObject__createNativeReadableStream(ctx, handle), ctx) && holds("last() === 'awaken'"));
    js("entry = usual; handle.toString = () => 'handle'");

    static const char *const others[] = { "({ kind: 'file' })", "({ kind: 'bytes' })", "({ kind: 'other' })" };
    for (size_t i = 0; i < countof(others); i++) {
        ZigGlobalObject__createNativeReadableStream(ctx, js(others[i]));
        CHECK(holds("last() === 'createNativeStream [object Object] false'"));
    }
    ZigGlobalObject__createNativeTextReadableStream(ctx, handle);
    CHECK(holds("last() === 'createNativeStream handle true'"));
    JS_SetAsyncContext(ctx->rt, lk_dup(js("({})")));
    ZigGlobalObject__createNativeReadableStream(ctx, handle);
    JS_SetAsyncContext(ctx->rt, JS_UNDEFINED);
    CHECK(holds("last() === 'createNativeStream handle false'"));
}

static void tees(void)
{
    LkValue first = LK_EMPTY, second = LK_EMPTY;
    js("result = ['left', 'right']");
    CHECK(ReadableStream__tee(js("stream"), ctx, &first, &second));
    give("first", first);
    give("second", second);
    CHECK(holds("first === 'left' && second === 'right'"));
    CHECK(!ReadableStream__tee(js("({})"), ctx, &first, &second) && !JS_HasException(ctx));
}

static void locks_for_native_sinks(void)
{
    const char *kinds[] = { "bytes", "file" };
    for (size_t i = 0; i < countof(kinds); i++) {
        give("kind", lk_own(ctx, JS_NewString(ctx, kinds[i])));
        LkValue stream = js("internal = nativeOf(kind); stream = create(internal)");
        CHECK(ReadableStream__tryLockNative(stream, ctx));
        CHECK(holds("internal.isDisturbed && internal.isLockedWithoutReader && internal.native.handle.field4 === stream"));
        CHECK(!ReadableStream__tryLockNative(stream, ctx));
        LkValue handle = js("seen = []; internal.native.handle");
        Bun__NativeStreamSource__endLockedStream(handle, ctx, i ? js("'reason'") : LK_EMPTY);
        CHECK(holds(i ? "seen.length === 1 && seen[0][0] === 'error' && seen[0][2] === 'reason'" : "seen.length === 1 && seen[0][0] === 'close'"));
        CHECK(holds("seen[0][1] === stream && !('field4' in internal.native.handle)"));
        Bun__NativeStreamSource__endLockedStream(handle, ctx, LK_EMPTY);
        CHECK(holds("seen.length === 1"));
    }
    CHECK(ReadableStream__tryLockNative(js("internal = nativeOf('blob'); create(internal)"), ctx));
    CHECK(holds("!('field4' in internal.native.handle)"));
    Bun__NativeStreamSource__endLockedStream(js("internal.native.handle"), ctx, LK_EMPTY);
    CHECK(!ReadableStream__tryLockNative(js("create(fields())"), ctx) && !ReadableStream__tryLockNative(js("({})"), ctx));
}

static void hands_sources_to_node_streams(void)
{
    LkValue arguments[] = { js("internal = nativeOf('file'); stream = create(internal)") };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = arguments };
    give("handle", jsFunctionTransferToNativeReadableStream(ctx, &frame));
    CHECK(holds("handle === internal.native.handle && internal.taker === 2 && internal.isDisturbed"));
    CHECK(jsFunctionTransferToNativeReadableStream(ctx, &frame) == LK_UNDEFINED);
    const char *others[] = { "create(nativeOf('file', true))", "create(fields())", "({})", "1" };
    for (size_t i = 0; i < countof(others); i++) {
        arguments[0] = js(others[i]);
        CHECK(jsFunctionTransferToNativeReadableStream(ctx, &frame) == LK_UNDEFINED);
    }
    frame.argc = 0;
    CHECK(jsFunctionTransferToNativeReadableStream(ctx, &frame) == LK_UNDEFINED);
}

static void binds_sources(void)
{
    give("native", createNativeSourceBinding(ctx));
    CHECK(holds("Object.getPrototypeOf(native) === null && Object.keys(native).join() === "
                "'setCloseAdapter,readerAttached,readerReleased,blobRemaining,isByteStream,setNextPullLimit,byteLengthOf,copyOfBytes'"));
    js("var calls = []; var sourceOf = kind => ({ kind, remaining: 7, resumed() { calls.push('resumed') },"
       "  lockChanged(is) { calls.push('locked ' + is) }, limited(size) { calls.push('limit ' + size) } });"
       "var [blobSource, file, bytes] = ['blob', 'file', 'bytes'].map(sourceOf);");
    CHECK(holds("var adapter = {}; native.setCloseAdapter(file, adapter); file.field1 === adapter"));
    CHECK(holds("native.setCloseAdapter(file, undefined); file.field1 === undefined"));
    js("for (var source of [blobSource, file, bytes]) { native.readerAttached(source); native.readerReleased(source); native.setNextPullLimit(source, 9) }");
    CHECK(holds("calls.join() === 'resumed,locked true,locked false,limit 9'"));
    CHECK(holds("native.blobRemaining(blobSource) === 7 && native.blobRemaining(file) === -1"));
    CHECK(holds("native.isByteStream(bytes) && !native.isByteStream(file)"));
    js("native.setNextPullLimit(bytes, Symbol())");
    CHECK(threw("TypeError"));

    CHECK(holds("var eight = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]); native.byteLengthOf(eight) === 8 && native.byteLengthOf(eight.buffer) === 8"));
    CHECK(holds("native.byteLengthOf(new DataView(eight.buffer, 2, 3)) === 3 && native.byteLengthOf(new Uint32Array(eight.buffer)) === 8"));
    CHECK(holds("native.byteLengthOf(new SharedArrayBuffer(4)) === 4"));
    CHECK(holds("[undefined, 'text', {}, [], 1].every(value => native.byteLengthOf(value) === -1) && native.byteLengthOf() === -1"));
    CHECK(holds("var gone = new Uint8Array(4); var goneBuffer = gone.buffer; goneBuffer.transfer(); native.byteLengthOf(gone) === 0 && native.byteLengthOf(goneBuffer) === 0"));
    CHECK(holds("var copy = native.copyOfBytes(eight.subarray(1), 3); copy.join() === '2,3,4' && copy.buffer !== eight.buffer && copy.buffer.byteLength === 3"));
    CHECK(holds("Object.getPrototypeOf(copy) === Uint8Array.prototype && native.copyOfBytes(eight, 99).length === 8 && native.copyOfBytes(eight, 0).length === 0"));
}

static void joins_chunks(void)
{
    give("chunks", createChunkBinding(ctx));
    CHECK(holds("Object.keys(chunks).join() === 'concatenate,textOf,utf8LengthOf,writeInto,byteLengthOf,checkTextLength,isAsyncGeneratorFunction,nextTick,fulfill'"));
    js("var bytesOf = list => [...new Uint8Array(chunks.concatenate(list))].join(); var u8 = (...all) => new Uint8Array(all);");
    CHECK(holds("chunks.concatenate([]) instanceof ArrayBuffer && bytesOf([]) === ''"));
    CHECK(holds("bytesOf(['a\\xe4', '\\u20ac', u8(1, 2).subarray(1), u8(3).buffer, new DataView(u8(4, 5).buffer, 1), '']) === '97,195,164,226,130,172,2,3,5'"));
    CHECK(holds("bytesOf(['\\ud83d\\ude00', '\\ud83d']) === '240,159,152,128,239,191,189'"));
    CHECK(holds("bytesOf([gone]) === '' && bytesOf([goneBuffer]) === '' && bytesOf(['a', gone, goneBuffer]) === '97'"));
    const char *detached[] = { "[gone, u8(7)]", "[u8(7), goneBuffer]", "[gone, goneBuffer]" };
    for (size_t i = 0; i < countof(detached); i++) {
        give("detached", js(detached[i]));
        js("chunks.concatenate(detached)");
        CHECK(threw("Error") && holds("thrown.code === 'ERR_INVALID_STATE'"));
    }
    CHECK(holds("var rope = 'x'.repeat(5000) + '\\u20ac'.repeat(5000); chunks.concatenate([rope, rope]).byteLength === 40000"));
    CHECK(holds("var source = u8(1); chunks.concatenate([source]) !== source.buffer"));
    js("chunks.concatenate(['a', 5])");
    CHECK(threw("TypeError") && holds("thrown.message === 'Expected an ArrayBuffer, ArrayBufferView, or string chunk'"));

    CHECK(holds("chunks.textOf([]) === '' && chunks.textOf(['']) === '' && chunks.textOf(['', '']) === '' && chunks.textOf([u8()]) === ''"));
    CHECK(holds("chunks.textOf(['a', 'b\\xe4']) === 'ab\\xe4' && chunks.textOf(['\\xe4', '\\u20ac', 'c']) === '\\xe4\\u20acc'"));
    CHECK(holds("chunks.textOf(['\\ud83d', '\\ude00']) === '\\ud83d\\ude00' && chunks.textOf(['\\ud83d']) === '\\ud83d'"));
    CHECK(holds("chunks.textOf(['\\ud83d', '\\ude00', u8(33)]) === '\\ud83d\\ude00!' && chunks.textOf(['\\ud83d', u8(33)]) === '\\ufffd!'"));
    CHECK(holds("chunks.textOf([u8(0xe2, 0x82), u8(0xac)]) === '\\u20ac' && chunks.textOf([u8(0xff, 65)]) === '\\ufffdA'"));
    CHECK(holds("chunks.textOf(['\\ufeffa']) === 'a' && chunks.textOf(['\\ufeff', '\\ufeffa']) === '\\ufeffa' && chunks.textOf(['\\ufeff']) === ''"));
    CHECK(holds("chunks.textOf([u8(0xef, 0xbb, 0xbf, 65)]) === 'A' && chunks.textOf([u8(0xef), u8(0xbb, 0xbf, 65)]) === 'A'"));
    CHECK(holds("chunks.textOf(['\\ufeff', u8(65)]) === 'A' && chunks.textOf([u8(65), '\\ufeff']) === 'A\\ufeff'"));
    CHECK(holds("chunks.textOf([rope]) === rope && chunks.textOf([rope, rope]) === rope + rope && chunks.textOf([gone, 'a']) === 'a'"));
    CHECK(holds("chunks.textOf(['\\ud83d', u8(), '\\ude00']) === '\\ud83d\\ude00'"));
    CHECK(holds("chunks.textOf(['\\ud83d', goneBuffer, gone, new DataView(u8().buffer), '\\ude00']) === '\\ud83d\\ude00'"));
    CHECK(holds("chunks.textOf(['\\ud83d', u8(), '\\ude00', u8(33)]) === '\\ud83d\\ude00!'"));
    CHECK(holds("chunks.textOf([u8(33), '\\ud83d', u8(), '\\ude00']) === '!\\ud83d\\ude00'"));
    CHECK(holds("chunks.textOf(['\\ud83d', u8()]) === '\\ud83d' && chunks.textOf([u8(), '\\ufeffa', u8()]) === 'a' && chunks.textOf([u8(), u8()]) === ''"));
    const char *wrong[] = { "[5]", "['a', 5]", "[u8(1), null]", "[{}]", "[u8(), 5]", "['a', u8(), {}]" };
    for (size_t i = 0; i < countof(wrong); i++) {
        give("wrong", js(wrong[i]));
        js("chunks.textOf(wrong)");
        CHECK(threw("TypeError") && holds("thrown.message === 'Expected text, ArrayBuffer or ArrayBufferView'"));
    }

    js("Object.defineProperty(Array.prototype, 0, { set() {}, configurable: true }); var joined = chunks.textOf(['a', 'b', u8(99)]); delete Array.prototype[0]");
    CHECK(holds("joined === 'abc'"));

    const char *no_arrays[] = {
        "undefined", "null", "1", "'ab'", "({})", "({ length: 1, 0: 'a' })", "var sparse = []; sparse[9] = 'a'; sparse", "new Proxy(['a'], {})",
    };
    const char *takers[] = { "chunks.textOf(other)", "chunks.concatenate(other)" };
    for (size_t i = 0; i < countof(no_arrays); i++) {
        give("other", js(no_arrays[i]));
        for (size_t j = 0; j < countof(takers); j++) {
            js(takers[j]);
            CHECK(threw("TypeError") && holds("thrown.message === 'Expected an array of chunks'"));
        }
    }

    js("var got; var thenable = { then(resolve) { resolve('looked') } }; var target = new Promise(() => {});"
       "target.then(value => { got = value === thenable }); chunks.fulfill(target, thenable)");
    jobs();
    CHECK(holds("got === true"));

    Bun__stringSyntheticAllocationLimit = 4;
    CHECK(holds("chunks.textOf(['ab', 'cd']) === 'abcd' && chunks.textOf([u8(65, 66, 67, 68)]) === 'ABCD'"));
    const char *long_ones[] = { "['ab', 'cde']", "['abcde']", "[u8(1, 2, 3, 4, 5)]", "['ab', u8(1, 2, 3)]" };
    for (size_t i = 0; i < countof(long_ones); i++) {
        give("long", js(long_ones[i]));
        js("chunks.textOf(long)");
        CHECK(threw("RangeError"));
    }
    js("chunks.checkTextLength(4)");
    CHECK(!JS_HasException(ctx));
    js("chunks.checkTextLength(5)");
    CHECK(threw("RangeError"));
    Bun__stringSyntheticAllocationLimit = SIZE_MAX;
    js("chunks.checkTextLength(2 ** 30 - 1)");
    CHECK(!JS_HasException(ctx));
    js("chunks.checkTextLength(2 ** 30)");
    CHECK(threw("RangeError"));
}

/// Gives `function` one more byte of the heap at a time, until it has all it needs.
static void runs_out_of_memory(LkHostFunction *function, const char *make)
{
    int failed = 0, made = 0;
    for (size_t room = 0; made < 3 && room < 1 << 20; room += 500) {
        size_t mark = lk_scope_open(runtime);
        LkValue list = js(make);
        LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = &list };
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        LkValue result = function(ctx, &frame);
        JS_SetMemoryLimit(rt, 0);
        if (result == LK_EMPTY) {
            failed++;
            CHECK(JS_HasException(ctx));
            JS_FreeValue(ctx, JS_GetException(ctx));
        } else {
            made++;
            CHECK(!JS_HasException(ctx));
            give("made", result);
            CHECK(holds("String(typeof made === 'string' ? made : new Uint8Array(made)) === expected"));
        }
        lk_scope_close(runtime, mark);
    }
    CHECK(failed && made == 3);
}

static void keeps_to_its_memory(void)
{
    js("var long = (a, b, count) => a.repeat(count) + b.repeat(count);"
       "var strings = () => [long('x', '\\u20ac', 9000), long('y', 'z', 1000), long('v', 'w', 4000)];"
       "var mixed = () => [...strings(), u8(33), long('a', 'b', 3000)];");
    js("var expected = String(chunks.textOf(strings()))");
    runs_out_of_memory(streams_bun_text_of, "strings()");
    js("expected = String(chunks.textOf(mixed()))");
    runs_out_of_memory(streams_bun_text_of, "mixed()");
    js("expected = String(new Uint8Array(chunks.concatenate(mixed())))");
    runs_out_of_memory(streams_bun_concatenate, "mixed()");
}

static void writes_chunks(void)
{
    CHECK(holds("chunks.utf8LengthOf('') === 0 && chunks.utf8LengthOf('a\\xe4') === 3 && chunks.utf8LengthOf('\\ud83d\\ude00\\ud83d') === 7"));
    CHECK(holds("var target = new ArrayBuffer(6); chunks.writeInto(target, 1, '\\u20ac'); chunks.writeInto(target, 4, u8(7, 8)); chunks.writeInto(target, 6, '');"
                "[...new Uint8Array(target)].join() === '0,226,130,172,7,8'"));
    js("chunks.writeInto(target, 5, 'ab')");
    CHECK(threw("RangeError"));
    js("chunks.writeInto(target, 7, '')");
    CHECK(threw("RangeError"));
    js("chunks.writeInto(target, -1, 'a')");
    CHECK(threw("RangeError"));
    js("chunks.writeInto(goneBuffer, 0, 'a')");
    CHECK(threw("RangeError"));

    CHECK(holds("chunks.isAsyncGeneratorFunction(async function* () {}) && !chunks.isAsyncGeneratorFunction(async () => {})"));
    CHECK(holds("!chunks.isAsyncGeneratorFunction(function* () {}) && !chunks.isAsyncGeneratorFunction({}) && !chunks.isAsyncGeneratorFunction()"));
    CHECK(holds("chunks.nextTick(u8, 5); ticked === u8 && tickArgument === 5"));
    js("chunks.nextTick(u8, 'refuse')");
    CHECK(threw("RangeError"));
}

static void binds_consumers(void)
{
    give("consumers", createConsumerBinding(ctx));
    CHECK(holds("Object.keys(consumers).join() === 'parseJSON,finishBodyBlob,createArrayBufferSink'"));
    CHECK(holds("consumers.parseJSON('{\"a\":[1]}').a[0] === 1"));
    js("consumers.parseJSON('{')");
    CHECK(threw("SyntaxError"));
    CHECK(holds("consumers.finishBodyBlob(u8, 'text/plain', 6); blob === u8 && type === 'text/plain' && facts === 6"));
    js("consumers.finishBodyBlob(u8, 'refuse', 6)");
    CHECK(threw("TypeError"));
    CHECK(holds("consumers.createArrayBufferSink().constructor.name === 'ArrayBufferSink'"));
    js("var noSink = true; consumers.createArrayBufferSink()");
    CHECK(threw("TypeError"));
}

static void binds_sinks(void)
{
    give("sinks", createSinkBinding(ctx));
    CHECK(holds("Object.keys(sinks).join() === 'isDetached,start,write,end,close,closeWithError,connect,setClosePromise,takeClosePromise,failReason,clearPipeStream'"));
    js("var done = []; var refuse = name => value => { if (value === 'refuse') throw new RangeError(name); done.push(name + ' ' + value); return name };"
       "var sink = { kind: 'sink', isDetached: false, doStart: refuse('start'), doWrite: refuse('write'), doEnd: refuse('end'), doClose: refuse('close'),"
       "  doCloseWithError: refuse('fail') };");
    CHECK(holds("sinks.write(sink, 'chunk') === 'write' && sinks.end(sink) === 'end'"));
    js("sinks.start(sink, 8.5); sinks.close(sink, undefined); sinks.closeWithError(sink, 'why')");
    CHECK(holds("done.join() === 'write chunk,end undefined,start 8.5,close undefined,fail why'"));
    const char *refused[] = { "sinks.write(sink, 'refuse')", "sinks.close(sink, 'refuse')", "sinks.closeWithError(sink, 'refuse')" };
    for (size_t i = 0; i < countof(refused); i++) {
        js(refused[i]);
        CHECK(threw("RangeError"));
    }
    js("sinks.start(sink, Symbol())");
    CHECK(threw("TypeError"));

    CHECK(holds("sinks.connect(sink, stream, u8); sink.field3 === stream && sink.field0 === u8"));
    CHECK(holds("!sinks.isDetached(sink) && sinks.isDetached({ kind: 'sink', isDetached: true })"));
    js("sinks.connect({ kind: 'sink', isDetached: true }, stream, u8)");
    CHECK(threw("TypeError") && holds("thrown.message === 'Cannot start stream with closed controller'"));
    CHECK(holds("var closed = Promise.resolve(); sinks.setClosePromise(sink, closed); sinks.takeClosePromise(sink) === closed && sinks.takeClosePromise(sink) === undefined"));
    CHECK(holds("sinks.failReason(sink) === undefined"));
    LkValue sink = js("sink");
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setFailReason(sink, js("'first'"));
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setFailReason(sink, js("'second'"));
    CHECK(holds("sinks.failReason(sink) === 'first'"));
}

static void binds_codecs(void)
{
    give("codecs", createCodecBinding(ctx));
    CHECK(holds("Object.keys(codecs).join() === 'createCoder,step,stepOffThread,release,withoutOpenPair'"));
    js("var coder = codecs.createCoder(2, false, 3, 7); var more = [false];");
    CHECK(native_coders == 1 && native_last_level == 7);
    CHECK(holds("Object.getPrototypeOf(coder) === null"));
    CHECK(holds("codecs.step(coder, u8(1, 2, 3, 4), false, undefined, more).join() === '1,2,3' && more[0] === true"));
    CHECK(holds("codecs.step(coder, undefined, false, undefined, more).join() === '4' && more[0] === false"));
    js("codecs.step(coder, u8(255), false, undefined, more)");
    CHECK(threw("TypeError") && holds("thrown.message === 'bad data'"));
    CHECK(holds("var into = { kind: 'sink', doWrite: view => 'wrote ' + view }; codecs.step(coder, u8(5).buffer, true, into, more) === 'wrote 5'"));
    CHECK(holds("codecs.step(coder, undefined, true, into, more) === undefined"));
    js("codecs.release(coder)");
    CHECK(!JS_HasException(ctx) && native_coders == 0);
    const char *released[] = { "codecs.release(coder)", "codecs.step(coder, u8(1), false, undefined, more)", "codecs.stepOffThread(coder, {}, u8(1), false)", "codecs.release({})" };
    for (size_t i = 0; i < countof(released); i++) {
        js(released[i]);
        CHECK(threw("TypeError"));
    }
    js("codecs.createCoder(0, true, Infinity, undefined)");
    CHECK(native_last_level == -1);
    js("codecs.createCoder(Symbol(), true, 1, undefined)");
    CHECK(threw("TypeError"));
    native_refuses_coders = true;
    CHECK(js("codecs.createCoder(0, true, 1, undefined)") == LK_UNDEFINED);
    native_refuses_coders = false;

    js("seen = []; var codec = {}; coder = codecs.createCoder(0, false, 700, undefined); codecs.stepOffThread(coder, codec, u8(1, 2), false)");
    js("codecs.step(coder, u8(1), false, undefined, more)");
    CHECK(threw("TypeError"));
    CHECK(native_run_coder_job(ctx));
    CHECK(holds("var [name, ...told] = seen.pop(); name === 'codecDelivered' && told[0] === codec && told[1].join() === '1,2' && told[2] === false && told[3] === false && told[4] === undefined"));
    js("codecs.stepOffThread(coder, codec, undefined, true)");
    CHECK(native_run_coder_job(ctx) && holds("told = seen.pop(); told[2] === undefined && told[4] === false"));
    js("codecs.stepOffThread(coder, codec, u8(255), false)");
    CHECK(native_run_coder_job(ctx) && holds("told = seen.pop(); told[2] === undefined && told[4] === true && told[5].message === 'bad data'"));
    js("codecs.stepOffThread(coder, codec, new Uint8Array(666), false)");
    CHECK(native_run_coder_job(ctx) && holds("told = seen.pop(); told[2] === undefined && told[4] === true && told[5].message === 'Out of memory'"));
    js("codecs.release(coder)");
    CHECK(!native_run_coder_job(ctx) && !JS_HasException(ctx));

    CHECK(holds("['', 'a', '\\xe4', '\\u20ac', '\\ud83d\\ude00', '\\ude00'].every(text => codecs.withoutOpenPair(text) === text)"));
    CHECK(holds("codecs.withoutOpenPair('\\ud83d') === '' && codecs.withoutOpenPair('a\\ud83d') === 'a' && codecs.withoutOpenPair('\\ude00\\ud83d') === '\\ude00'"));
}

static void keeps_the_pipe(void)
{
    LkValue sink = js("sink = { kind: 'sink', isDetached: false }");
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(sink) == LK_EMPTY);
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipe(sink, js("stream"), js("closed"));
    CHECK(holds("sink.field4 === stream && sink.field5 === closed"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(sink) == js("stream"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeDone(sink) == js("closed"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__takePipeDone(sink) == js("closed"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__takePipeDone(sink) == LK_EMPTY);
    Bun__Bindgen__ReadableSinkControllerMemberFunction__clearPipeStream(sink);
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(sink) == LK_EMPTY);
    js("sinks.connect(sink, stream, u8)");
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(sink) == js("stream"));
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipe(sink, js("({})"), js("({ then() {} })"));
    CHECK(holds("!('field4' in sink) && !('field5' in sink)"));
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipe(sink, js("stream"), LK_UNDEFINED);
    js("sinks.clearPipeStream(sink)");
    CHECK(holds("!('field4' in sink)"));
}

static void tells_the_source_of_a_sink(void)
{
    js("seen = []; result = 'assigned'; sink = { kind: 'sink', isDetached: false }; sinks.connect(sink, stream, u8); sinks.setClosePromise(sink, closed)");
    LkValue sink = js("sink");
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__assignToStream(ctx, sink, js("stream")) == js("result"));
    CHECK(holds("seen.length === 1 && seen[0][0] === 'assignToStream' && seen[0][1] === sink && seen.pop()[2] === stream"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, sink));
    CHECK(holds("seen.length === 1 && seen[0][0] === 'sinkReady' && seen[0][1] === u8 && seen.pop()[2] === stream"));

    is_forbidden = true;
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, sink));
    is_forbidden = false;
    is_terminating = true;
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, sink));
    is_terminating = false;
    CHECK(holds("seen.length === 0"));

    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(ctx, sink, js("'why'"), true));
    CHECK(holds("var [name, ...told] = seen.pop(); name === 'sinkClosed' && told.length === 6 && told[0] === sink && told[1] === u8 && told[2] === closed && told[3] === stream"
                " && told[4] === 'why' && told[5] === true"));
    CHECK(holds("[0, 1, 3].every(i => !(`field${i}` in sink))"));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(ctx, sink, LK_UNDEFINED, false));
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, sink));
    CHECK(holds("seen.length === 0"));

    js("sinks.connect(sink, stream, u8)");
    is_forbidden = true;
    CHECK(Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(ctx, sink, LK_EMPTY, false));
    is_forbidden = false;
    CHECK(holds("seen.length === 0 && !('field0' in sink)"));
}

/// Runs last: from here on every entry throws.
static void passes_on_errors(void)
{
    js("var throwing = () => { throw new RangeError('in the entry') }; entry = () => throwing");
    JSContext *other = lk_context_create(rt, NULL);
    JSContext *before = ctx;
    ctx = other;
    js("var brokenEntry = true");
    CHECK(ReadableStream__empty(ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    js("brokenEntry = false; var throwing = () => { throw new RangeError('in the entry') }; var entry = () => throwing;"
       "var stamp = function (object) { return object };"
       "var Branded = class extends stamp { #internal; constructor(object, internal) { super(object); this.#internal = internal } };"
       "var stream = {}; new Branded(stream, { state: 'readable', bodyFacts: 3, isDisturbed: false, taker: 0 })");
    LkValue sample[] = { js("stream") };
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = sample };
    CHECK(!ReadableStream__is(sample[0]));
    CHECK(streamsRememberReadableBrand(ctx, &frame) == LK_UNDEFINED);
    CHECK(ReadableStream__is(sample[0]) && ReadableStream__bodyFacts(sample[0]) == 3);

    LkValue stream = sample[0];
    LkValue first, second;
    void *source = NULL;
    ReadableStream__cancel(stream, ctx);
    CHECK(threw("RangeError"));
    ReadableStream__error(stream, ctx, LK_UNDEFINED);
    CHECK(threw("RangeError"));
    CHECK(!ReadableStream__tee(stream, ctx, &first, &second));
    CHECK(threw("RangeError"));
    CHECK(!ReadableStream__isDisturbed(stream, ctx) && !ReadableStream__isLocked(stream, ctx));
    ReadableStream__closeConsumedAsBody(stream, ctx);
    CHECK(!JS_HasException(ctx));
    CHECK(ReadableStream__isDisturbed(stream, ctx) && ReadableStream__isLocked(stream, ctx));
    Bun__NativeStreamSourceAdapter__onClose(ctx, LK_UNDEFINED);
    CHECK(!JS_HasException(ctx));
    LkValue possible = js("(async function* () {})");
    CHECK(ReadableStreamTag__tagged(ctx, &possible, &source) == -1);
    CHECK(threw("RangeError"));
    CHECK(ZigGlobalObject__readableStreamToText(ctx, stream) == LK_EMPTY);
    CHECK(threw("RangeError"));

    LkValue sink = js("var sink = { kind: 'sink', isDetached: false, field0: 1 }; sink");
    give("failure", Bun__Bindgen__ReadableSinkControllerMemberFunction__assignToStream(ctx, sink, stream));
    CHECK(!JS_HasException(ctx) && holds("failure.message === 'in the entry'"));
    CHECK(!Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, sink));
    CHECK(threw("RangeError"));
    CHECK(!Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(ctx, sink, LK_UNDEFINED, true));
    CHECK(threw("RangeError"));

    ctx = before;
    lk_context_destroy(other);
    CHECK(ReadableStream__is(js("stream")));
}

RUN_TESTS(
    { "remembers the brand", remembers_the_brand },
    { "answers about streams", answers_about_streams },
    { "tags streams", tags_streams },
    { "makes streams of iterables", makes_streams_of_iterables },
    { "calls the entry", calls_the_entry },
    { "lets streams sleep", lets_streams_sleep },
    { "tees", tees },
    { "locks for native sinks", locks_for_native_sinks },
    { "hands sources to node streams", hands_sources_to_node_streams },
    { "binds sources", binds_sources },
    { "joins chunks", joins_chunks },
    { "keeps to its memory", keeps_to_its_memory },
    { "writes chunks", writes_chunks },
    { "binds consumers", binds_consumers },
    { "binds sinks", binds_sinks },
    { "binds codecs", binds_codecs },
    { "keeps the pipe", keeps_the_pipe },
    { "tells the source of a sink", tells_the_source_of_a_sink },
    { "passes on errors", passes_on_errors })
