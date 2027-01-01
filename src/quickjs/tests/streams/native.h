/// What the C of streams_bun.c calls in Rust, in the generated code and in other units, for the two tests that include it.
/// The object of a native source or of a sink is any object with a property `kind`: `blob`, `file`, `bytes` or `sink`. Its
/// fields are the properties `field0`, `field1` and so on, which no program sees listed.

size_t Bun__stringSyntheticAllocationLimit = SIZE_MAX;

static JSValue native_call(JSContext *ctx, LkValue object, const char *name, int argc, const LkValue *argv)
{
    JSValue arguments[4];
    for (int i = 0; i < argc; i++)
        arguments[i] = lk_decode(argv[i]);
    JSAtom atom = JS_NewAtom(ctx, name);
    JSValue result = JS_Invoke(ctx, lk_decode(object), atom, argc, vc(arguments));
    JS_FreeAtom(ctx, atom);
    return result;
}

static bool native_is(LkValue value, const char *kind)
{
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return false;
    JSValue found = JS_GetPropertyStr(ctx, lk_decode(value), "kind");
    const char *text = JS_IsString(found) ? JS_ToCString(ctx, found) : NULL;
    bool is = text && !strcmp(text, kind);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, found);
    return is;
}

static void *native_payload(LkValue value, const char *kind)
{
    return native_is(value, kind) ? JS_VALUE_GET_PTR(lk_decode(value)) : NULL;
}

static LkValue native_object(void *payload)
{
    return lk_peek(JS_MKPTR(JS_TAG_OBJECT, payload));
}

void *Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(LkValue value)
{
    return native_payload(value, "blob");
}

void *Bun__Bindgen__FileInternalReadableStreamSource__fromJS(LkValue value)
{
    return native_payload(value, "file");
}

void *Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(LkValue value)
{
    return native_payload(value, "bytes");
}

static JSAtom native_field(uint32_t offset)
{
    char name[16];
    CHECK_FIELD(offset >= 24 && offset % 8 == 0);
    snprintf(name, sizeof(name), "field%u", (offset - 24) / 8);
    return JS_NewAtom(ctx, name);
}

LkValue Bun__Bindgen__internalField(LkValue object, uint32_t offset)
{
    JSAtom name = native_field(offset);
    JSValue value = JS_GetProperty(ctx, lk_decode(object), name);
    JS_FreeAtom(ctx, name);
    return JS_IsUndefined(value) ? LK_EMPTY : lk_own(ctx, value);
}

void Bun__Bindgen__setInternalField(JSContext *asked, LkValue object, uint32_t offset, LkValue value)
{
    JSAtom name = native_field(offset);
    if (value == LK_EMPTY)
        JS_DeleteProperty(ctx, lk_decode(object), name, 0);
    else
        JS_DefinePropertyValue(ctx, lk_decode(object), name, lk_dup(value), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_FreeAtom(ctx, name);
}

JSContext *Bun__Bindgen__globalObjectOf(LkValue object)
{
    return ctx;
}

void Bun__FileReader__resume(void *source)
{
    JS_FreeValue(ctx, native_call(ctx, native_object(source), "resumed", 0, NULL));
}

void Bun__ByteStream__onReaderLockChanged(void *source, bool is_locked)
{
    LkValue argument = lk_bool(is_locked);
    JS_FreeValue(ctx, native_call(ctx, native_object(source), "lockChanged", 1, &argument));
}

void Bun__ByteStream__setNextPullLimit(void *source, size_t limit)
{
    LkValue argument = lk_peek(js_int64(limit));
    JS_FreeValue(ctx, native_call(ctx, native_object(source), "limited", 1, &argument));
}

size_t Bun__ByteBlobLoader__remaining(void *source)
{
    JSValue remaining = JS_GetPropertyStr(ctx, lk_decode(native_object(source)), "remaining");
    int64_t result = 0;
    JS_ToInt64(ctx, &result, remaining);
    JS_FreeValue(ctx, remaining);
    return result;
}

uint8_t Bun__ByteBlobLoader__bodyFacts(const void *source)
{
    JSValue facts = JS_GetPropertyStr(ctx, lk_decode(native_object((void *)source)), "bodyFacts");
    int32_t result = 0;
    JS_ToInt32(ctx, &result, facts);
    JS_FreeValue(ctx, facts);
    return result;
}

void Bun__ByteBlobLoader__setBodyFacts(void *source, uint8_t facts)
{
    JS_SetPropertyStr(ctx, lk_decode(native_object(source)), "bodyFacts", js_int32(facts));
}

LkValue bindgen_ReadableSinkController_close(JSContext *ctx, LkValue sink, LkValue error)
{
    return lk_own(ctx, native_call(ctx, sink, "doClose", 1, &error));
}

LkValue bindgen_ReadableSinkController_end(JSContext *ctx, LkValue sink)
{
    return lk_own(ctx, native_call(ctx, sink, "doEnd", 0, NULL));
}

LkValue bindgen_ReadableSinkController_write(JSContext *ctx, LkValue sink, LkValue chunk)
{
    return lk_own(ctx, native_call(ctx, sink, "doWrite", 1, &chunk));
}

bool Bun__Bindgen__ReadableSinkControllerMemberFunction__isDetached(JSContext *ctx, LkValue sink)
{
    JSValue is = JS_GetPropertyStr(ctx, lk_decode(sink), "isDetached");
    bool is_detached = JS_VALUE_GET_TAG(is) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(is);
    JS_FreeValue(ctx, is);
    return is_detached;
}

LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__closeWithError(JSContext *ctx, LkValue sink, LkValue error)
{
    return lk_own(ctx, native_call(ctx, sink, "doCloseWithError", 1, &error));
}

LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__startWithHighWaterMark(JSContext *ctx, LkValue sink, double mark)
{
    LkValue argument = lk_peek(JS_NewFloat64(ctx, mark));
    return lk_own(ctx, native_call(ctx, sink, "doStart", 1, &argument));
}

/// Like the functions of Rust: a surrogate without its other half becomes U+FFFD. `to` can be absent.
static size_t native_encode(const void *text, size_t length, bool is_16_bit, uint8_t *to, size_t capacity)
{
    size_t written = 0;
    for (size_t i = 0; i < length; i++) {
        uint32_t c = is_16_bit ? ((const uint16_t *)text)[i] : ((const uint8_t *)text)[i];
        if (is_hi_surrogate(c) && i + 1 < length && is_lo_surrogate(((const uint16_t *)text)[i + 1]))
            c = from_surrogate(c, ((const uint16_t *)text)[++i]);
        else if (is_surrogate(c))
            c = 0xfffd;
        uint8_t encoded[UTF8_CHAR_LEN_MAX];
        size_t size = utf8_encode(encoded, c);
        if (to && written + size > capacity)
            abort();
        if (to)
            memcpy(to + written, encoded, size);
        written += size;
    }
    return written;
}

size_t Bun__encoding__byteLengthLatin1AsUTF8(const uint8_t *text, size_t length)
{
    return native_encode(text, length, false, NULL, 0);
}

size_t Bun__encoding__byteLengthUTF16AsUTF8(const uint16_t *text, size_t length)
{
    return native_encode(text, length, true, NULL, 0);
}

size_t Bun__encoding__writeLatin1(const uint8_t *text, size_t length, uint8_t *to, size_t capacity, uint8_t encoding)
{
    return native_encode(text, length, false, to, capacity);
}

size_t Bun__encoding__writeUTF16(const uint16_t *text, size_t length, uint8_t *to, size_t capacity, uint8_t encoding)
{
    return native_encode(text, length, true, to, capacity);
}

void JSGlobalObject__throwOutOfMemoryError(JSContext *ctx)
{
    JS_ThrowRangeError(ctx, "Out of memory");
}

LkValue JSGlobalObject__tryTakeException(JSContext *ctx)
{
    return lk_own(ctx, JS_GetException(ctx));
}

JSValue json_parse(JSContext *ctx, JSValueConst value)
{
    return js_json_parse(ctx, JS_UNDEFINED, 1, &value);
}

/// A coder that changes nothing. It gives out no more than its mark at a time, and fails at a byte 0xff.
typedef struct NativeCoder {
    uint8_t *bytes;
    size_t length;
    size_t mark;
    bool is_decoder;
} NativeCoder;

typedef struct NativeCoderJob {
    struct NativeCoderJob *next;
    NativeCoder *coder;
    LkValue cell;
    uint8_t *input;
    size_t length;
} NativeCoderJob;

static int native_coders;
static bool native_refuses_coders;
static int32_t native_last_level;
static NativeCoderJob *native_jobs;

void *CompressionStreamCoder__create(uint8_t format, bool is_decoder, size_t high_water_mark, bool has_level, int32_t level)
{
    native_last_level = has_level ? level : -1;
    if (native_refuses_coders)
        return NULL;
    NativeCoder *coder = calloc(1, sizeof(NativeCoder));
    coder->mark = high_water_mark ? high_water_mark : 1;
    coder->is_decoder = is_decoder;
    native_coders++;
    return coder;
}

void CompressionStreamCoder__destroy(void *opaque)
{
    NativeCoder *coder = opaque;
    if (!coder)
        return;
    native_coders--;
    free(coder->bytes);
    free(coder);
}

/// The output starts at `*output` and is the caller's. Returns false for input that is refused.
static bool native_step(NativeCoder *coder, const uint8_t *input, size_t length, uint8_t **output, size_t *size, bool *more)
{
    if (length && memchr(input, 0xff, length))
        return false;
    coder->bytes = realloc(coder->bytes, coder->length + length + 1);
    if (length)
        memcpy(coder->bytes + coder->length, input, length);
    coder->length += length;
    *size = coder->length < coder->mark ? coder->length : coder->mark;
    *output = malloc(*size + 1);
    memcpy(*output, coder->bytes, *size);
    coder->length -= *size;
    memmove(coder->bytes, coder->bytes + *size, coder->length);
    *more = coder->length > 0;
    return true;
}

static LkValue native_uint8_array(JSContext *ctx, const uint8_t *bytes, size_t size)
{
    JSValue buffer = JS_NewArrayBufferCopy(ctx, bytes, size);
    JSValue view = JS_NewTypedArray(ctx, 1, vc(&buffer), JS_TYPED_ARRAY_UINT8);
    JS_FreeValue(ctx, buffer);
    return lk_own(ctx, view);
}

LkValue CompressionStreamCoder__transform(void *coder, JSContext *ctx, const uint8_t *input, size_t length, bool is_last, bool *more)
{
    uint8_t *output;
    size_t size;
    if (!native_step(coder, input, length, &output, &size, more))
        return JS_ThrowTypeError(ctx, "bad data"), LK_EMPTY;
    LkValue view = native_uint8_array(ctx, output, size);
    free(output);
    return view;
}

LkValue CompressionStreamCoder__transformInto(void *coder, JSContext *ctx, const uint8_t *input, size_t length, bool is_last, const void *sink, bool *more)
{
    LkValue view = CompressionStreamCoder__transform(coder, ctx, input, length, is_last, more);
    size_t size;
    if (view == LK_EMPTY || (JSC__JSArrayBufferView__bytes(view, &size), !size))
        return view == LK_EMPTY ? LK_EMPTY : LK_UNDEFINED;
    return bindgen_ReadableSinkController_write(ctx, native_object((void *)sink), view);
}

void CompressionStreamCoder__transformAsync(void *coder, JSContext *ctx, LkValue cell, LkValue chunk, const uint8_t *input, size_t length, bool is_last)
{
    NativeCoderJob *job = calloc(1, sizeof(NativeCoderJob));
    job->coder = coder;
    job->cell = lk_peek(lk_dup(cell));
    job->input = malloc(length + 1);
    job->length = length;
    if (length)
        memcpy(job->input, input, length);
    NativeCoderJob **last = &native_jobs;
    while (*last)
        last = &(*last)->next;
    *last = job;
}

typedef struct NativeOutput {
    uint8_t *bytes;
    size_t size;
    bool is_taken;
} NativeOutput;

LkValue CompressionStreamCoder__takeOutput(JSContext *ctx, void *owner)
{
    NativeOutput *output = owner;
    output->is_taken = true;
    if (output->size == 666)
        return JS_ThrowRangeError(ctx, "Out of memory"), LK_EMPTY;
    return native_uint8_array(ctx, output->bytes, output->size);
}

/// Ends the first step that runs on another thread. Returns whether there was one.
static bool native_run_coder_job(JSContext *ctx)
{
    NativeCoderJob *job = native_jobs;
    if (!job)
        return false;
    native_jobs = job->next;
    NativeOutput output = { 0 };
    bool more = false;
    LkValue error = LK_EMPTY;
    if (!native_step(job->coder, job->input, job->length, &output.bytes, &output.size, &more)) {
        JS_ThrowTypeError(ctx, "bad data");
        error = lk_own(ctx, JS_GetException(ctx));
    }
    Bun__CompressionStream__deliverAsync(ctx, job->cell, job->coder, output.bytes, output.size, &output, more, error);
    JS_FreeValue(ctx, lk_decode(job->cell));
    free(output.bytes);
    free(job->input);
    free(job);
    return true;
}

void *Bun__Bindgen__ReadableSinkController__fromJS(LkValue value)
{
    return native_payload(value, "sink");
}
