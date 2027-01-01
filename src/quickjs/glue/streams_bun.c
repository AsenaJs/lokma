#include "../builtins.h"

/// Bun's layer of the web streams: what Rust asks and tells a ReadableStream, and what the modules `native`, `direct`,
/// `consumers` and `sink` of src/js/internal/webstreams need from native code.
///
/// The questions of Rust read the fields of the stream's internal part and run no script. Everything that changes a
/// stream is a call of `entry.ts`.

extern size_t Bun__stringSyntheticAllocationLimit;

void JSGlobalObject__throwOutOfMemoryError(JSContext *ctx);
LkValue JSGlobalObject__tryTakeException(JSContext *ctx);
bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx);
bool JSC__VM__executionForbidden(JSRuntime *rt);
bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx);
void *JSC__JSArrayBufferView__bytes(LkValue view, size_t *length);
JSValue json_parse(JSContext *ctx, JSValueConst value);
LkValue lk_streams_export(JSContext *ctx, const char *module, const char *name);

/// Of Rust.
size_t Bun__encoding__byteLengthLatin1AsUTF8(const uint8_t *text, size_t length);
size_t Bun__encoding__byteLengthUTF16AsUTF8(const uint16_t *text, size_t length);
size_t Bun__encoding__writeLatin1(const uint8_t *text, size_t length, uint8_t *to, size_t capacity, uint8_t encoding);
size_t Bun__encoding__writeUTF16(const uint16_t *text, size_t length, uint8_t *to, size_t capacity, uint8_t encoding);
void Bun__Process__queueNextTick2(JSContext *ctx, LkValue function, LkValue first, LkValue second);
void Body__finishBlobOfStream(JSContext *ctx, LkValue blob, LkValue content_type, uint8_t facts);
void Bun__FileReader__resume(void *source);
void Bun__ByteStream__onReaderLockChanged(void *source, bool is_locked);
void Bun__ByteStream__setNextPullLimit(void *source, size_t limit);
size_t Bun__ByteBlobLoader__remaining(void *source);
uint8_t Bun__ByteBlobLoader__bodyFacts(const void *source);
void Bun__ByteBlobLoader__setBodyFacts(void *source, uint8_t facts);
void *CompressionStreamCoder__create(uint8_t format, bool is_decoder, size_t high_water_mark, bool has_level, int32_t level);
void CompressionStreamCoder__destroy(void *coder);
LkValue CompressionStreamCoder__transform(void *coder, JSContext *ctx, const uint8_t *input, size_t length, bool is_last, bool *more);
LkValue CompressionStreamCoder__transformInto(void *coder, JSContext *ctx, const uint8_t *input, size_t length, bool is_last, const void *sink, bool *more);
void CompressionStreamCoder__transformAsync(void *coder, JSContext *ctx, LkValue cell, LkValue chunk, const uint8_t *input, size_t length, bool is_last);
LkValue CompressionStreamCoder__takeOutput(JSContext *ctx, void *owner);

/// What bindgen makes of ReadableStream.bind.ts and Sink.bind.ts.
#if defined(_WIN32) && defined(__x86_64__)
#define STREAMS_BUN_BINDGEN_CALL __attribute__((sysv_abi))
#else
#define STREAMS_BUN_BINDGEN_CALL
#endif
void *Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(LkValue value);
void *Bun__Bindgen__FileInternalReadableStreamSource__fromJS(LkValue value);
void *Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(LkValue value);
void *Bun__Bindgen__ReadableSinkController__fromJS(LkValue value);
LkValue Bun__Bindgen__internalField(LkValue object, uint32_t offset);
void Bun__Bindgen__setInternalField(JSContext *ctx, LkValue object, uint32_t offset, LkValue value);
JSContext *Bun__Bindgen__globalObjectOf(LkValue object);
LkValue getArrayBufferSinkConstructor(JSContext *ctx);
LkValue bindgen_ReadableSinkController_close(JSContext *ctx, LkValue sink, LkValue error);
LkValue bindgen_ReadableSinkController_end(JSContext *ctx, LkValue sink);
LkValue bindgen_ReadableSinkController_write(JSContext *ctx, LkValue sink, LkValue chunk);
STREAMS_BUN_BINDGEN_CALL bool Bun__Bindgen__ReadableSinkControllerMemberFunction__isDetached(JSContext *ctx, LkValue sink);
STREAMS_BUN_BINDGEN_CALL LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__closeWithError(JSContext *ctx, LkValue sink, LkValue error);
STREAMS_BUN_BINDGEN_CALL LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__startWithHighWaterMark(JSContext *ctx, LkValue sink, double mark);

/// `Encoding::Utf8` in src/runtime/node/types.rs.
#define STREAMS_BUN_UTF8 0

/// The fields of a generated class follow each other in the cell, from here on and in the order of its `internalFields`.
#define STREAMS_BUN_FIELD(index) (24 + 8 * (uint32_t)(index))

typedef enum StreamsBunSourceField {
    STREAMS_BUN_PENDING_PROMISE,
    STREAMS_BUN_CLOSE_ADAPTER,
    STREAMS_BUN_OWNER,
    STREAMS_BUN_SINK_OWNER,
    /// A Blob source has none.
    STREAMS_BUN_LOCKED_STREAM,
} StreamsBunSourceField;

typedef enum StreamsBunSinkField {
    STREAMS_BUN_SOURCE,
    STREAMS_BUN_CLOSE_PROMISE,
    STREAMS_BUN_FAIL_REASON,
    STREAMS_BUN_READABLE_STREAM,
    STREAMS_BUN_PIPE_STREAM,
    STREAMS_BUN_PIPE_DONE,
} StreamsBunSinkField;

/// `ReadableStreamTag` in ReadableStream.rs.
typedef enum StreamsBunTag {
    STREAMS_BUN_NO_STREAM = -1,
    STREAMS_BUN_JAVASCRIPT = 0,
    STREAMS_BUN_BLOB = 1,
    STREAMS_BUN_FILE = 2,
    STREAMS_BUN_BYTES = 4,
} StreamsBunTag;

/// `Taker` in readable.ts.
enum {
    STREAMS_BUN_TAKEN_BY_NOBODY,
    STREAMS_BUN_TAKEN_AS_BODY,
    STREAMS_BUN_TAKEN_BY_NODE_STREAM,
};

/// The fields of `Readable` in readable.ts, and `handle` and `isText` of its `native`.
#define STREAMS_BUN_NAMES(X) \
    X(state)                 \
    X(reader)                \
    X(storedError)           \
    X(isDisturbed)           \
    X(isLockedWithoutReader) \
    X(lazySource)            \
    X(bodyFacts)             \
    X(native)                \
    X(taker)                 \
    X(handle)                \
    X(isText)

typedef enum StreamsBunName {
#define X(name) STREAMS_BUN_NAME_##name,
    STREAMS_BUN_NAMES(X)
#undef X
    STREAMS_BUN_NAME_COUNT,
} StreamsBunName;

/// The exports of entry.ts.
#define STREAMS_BUN_ENTRIES(X) \
    X(createNativeStream)      \
    X(awaken)                  \
    X(createFromAsyncIterable) \
    X(createClosed)            \
    X(createUsed)              \
    X(createErrored)           \
    X(createOfText)            \
    X(textStream)              \
    X(tee)                     \
    X(abort)                   \
    X(cancel)                  \
    X(error)                   \
    X(close)                   \
    X(closeConsumed)           \
    X(sourceClosed)            \
    X(assignToStream)          \
    X(sinkClosed)              \
    X(sinkReady)               \
    X(codecDelivered)          \
    X(toText)                  \
    X(toArray)                 \
    X(toArrayBuffer)           \
    X(toBytes)                 \
    X(toJSON)                  \
    X(toBlob)                  \
    X(toFormData)              \
    X(toBodyBlob)

typedef enum StreamsBunEntry {
#define X(name) STREAMS_BUN_ENTRY_##name,
    STREAMS_BUN_ENTRIES(X)
#undef X
    STREAMS_BUN_ENTRY_COUNT,
} StreamsBunEntry;

/// Of a realm. `brand` is the private name under which a stream has its internal part, JS_ATOM_NULL until the realm has
/// loaded readable.ts: there is no stream before that. `sleeper` is the public object of a stream, as those
/// that sleep are made, and `taken` stands in one whose bytes Rust has taken.
typedef struct StreamsBunRealm {
    struct StreamsBunRealm *next;
    JSRuntime *rt;
    JSAtom brand;
    JSValue sleeper;
    JSValue taken;
    JSValue entries[STREAMS_BUN_ENTRY_COUNT];
} StreamsBunRealm;

typedef struct StreamsBunRuntime {
    StreamsBunRealm *realms;
    const LkClass *coder_class;
    JSAtom names[STREAMS_BUN_NAME_COUNT];
} StreamsBunRuntime;

static void streams_bun_runtime_release(JSRuntime *rt, void *opaque)
{
    StreamsBunRuntime *state = opaque;
    for (int i = 0; i < STREAMS_BUN_NAME_COUNT; i++) {
        JS_FreeAtomRT(rt, state->names[i]);
        state->names[i] = JS_ATOM_NULL;
    }
}

static const LkStateOps streams_bun_runtime_ops = {
    .size = sizeof(StreamsBunRuntime),
    .release = streams_bun_runtime_release,
};

static StreamsBunRuntime *streams_bun_runtime(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_STREAMS, &streams_bun_runtime_ops);
}

static void streams_bun_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    StreamsBunRealm *realm = opaque;
    if (!realm->rt)
        return;
    JS_MarkValue(rt, realm->sleeper, mark);
    JS_MarkValue(rt, realm->taken, mark);
    for (int i = 0; i < STREAMS_BUN_ENTRY_COUNT; i++)
        JS_MarkValue(rt, realm->entries[i], mark);
}

static void streams_bun_realm_release(JSRuntime *rt, void *opaque)
{
    StreamsBunRealm *realm = opaque;
    if (!realm->rt)
        return;
    JSValue sleeper = realm->sleeper, taken = realm->taken;
    realm->sleeper = JS_UNDEFINED;
    realm->taken = JS_UNDEFINED;
    JS_FreeValueRT(rt, sleeper);
    JS_FreeValueRT(rt, taken);
    for (int i = 0; i < STREAMS_BUN_ENTRY_COUNT; i++) {
        JSValue entry = realm->entries[i];
        realm->entries[i] = JS_UNDEFINED;
        JS_FreeValueRT(rt, entry);
    }
    for (StreamsBunRealm **link = &streams_bun_runtime(rt)->realms; *link; link = &(*link)->next) {
        if (*link == realm) {
            *link = realm->next;
            break;
        }
    }
    JS_FreeAtomRT(rt, realm->brand);
    realm->brand = JS_ATOM_NULL;
}

static const LkStateOps streams_bun_realm_ops = {
    .size = sizeof(StreamsBunRealm),
    .mark = streams_bun_realm_mark,
    .release = streams_bun_realm_release,
};

static StreamsBunRealm *streams_bun_realm(JSContext *ctx)
{
    StreamsBunRealm *realm = lk_state(ctx, LK_UNIT_STREAMS, &streams_bun_realm_ops);
    if (!realm->rt) {
        realm->rt = ctx->rt;
        realm->brand = JS_ATOM_NULL;
        realm->sleeper = JS_UNDEFINED;
        realm->taken = JS_UNDEFINED;
        for (int i = 0; i < STREAMS_BUN_ENTRY_COUNT; i++)
            realm->entries[i] = JS_UNDEFINED;
    }
    return realm;
}

static LkValue streams_bun_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

static JSObject *streams_bun_object(LkValue value)
{
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return NULL;
    return JS_VALUE_GET_OBJ(lk_decode(value));
}

/// `rememberReadableBrand(sample)` of readable.ts: the one property of `sample` is the brand of every stream.
LkValue streamsRememberReadableBrand(JSContext *ctx, LkCallFrame *frame)
{
    JSObject *sample = streams_bun_object(streams_bun_argument(frame, 0));
    if (!sample || sample->shape->prop_count != 1)
        return JS_ThrowTypeError(ctx, "not a sample of a stream"), LK_EMPTY;
    StreamsBunRuntime *state = streams_bun_runtime(ctx->rt);
    if (state->names[0] == JS_ATOM_NULL) {
        static const char *const names[] = {
#define X(name) #name,
            STREAMS_BUN_NAMES(X)
#undef X
        };
        for (int i = STREAMS_BUN_NAME_COUNT; i-- > 0;) {
            JSAtom atom = JS_NewAtom(ctx, names[i]);
            if (atom == JS_ATOM_NULL)
                return LK_EMPTY;
            JS_FreeAtomRT(ctx->rt, state->names[i]);
            state->names[i] = atom;
        }
    }
    StreamsBunRealm *realm = streams_bun_realm(ctx);
    JSAtom brand = JS_DupAtom(ctx, get_shape_prop(sample->shape)->atom);
    if (realm->brand == JS_ATOM_NULL) {
        realm->next = state->realms;
        state->realms = realm;
    } else {
        JS_FreeAtom(ctx, realm->brand);
    }
    realm->brand = brand;
    return LK_UNDEFINED;
}

/// The place of a data property that the object itself has.
static const JSValue *streams_bun_place(JSObject *object, JSAtom name)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, object, name);
    return shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? &property->u.value : NULL;
}

/// Whether an object has the layout of a public object with nothing but the brand, which lies first then.
static bool streams_bun_is_bare(const StreamsBunRealm *realm, const JSObject *object)
{
    return JS_IsObject(realm->sleeper) && object->shape == JS_VALUE_GET_OBJ(realm->sleeper)->shape && (get_shape_prop(object->shape)->flags & JS_PROP_TMASK) == JS_PROP_NORMAL;
}

/// The internal part of a ReadableStream, NULL for any other value.
static JSObject *streams_bun_internal(LkValue value)
{
    JSObject *object = streams_bun_object(value);
    if (!object)
        return NULL;
    for (StreamsBunRealm *realm = streams_bun_runtime(lk_thread_runtime->rt)->realms; realm; realm = realm->next) {
        const JSValue *internal = streams_bun_is_bare(realm, object) ? &object->prop->u.value : streams_bun_place(object, realm->brand);
        if (internal && JS_IsObject(*internal))
            return JS_VALUE_GET_OBJ(*internal);
    }
    return NULL;
}

/// `rememberSleeper(sample, taken)` of readable.ts: a public object with nothing but the brand, and what stands for bytes that were taken.
LkValue streamsRememberSleeper(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = streams_bun_argument(frame, 0);
    JSObject *sample = streams_bun_object(value);
    StreamsBunRealm *realm = streams_bun_realm(ctx);
    if (!sample || sample->shape->prop_count != 1 || get_shape_prop(sample->shape)->atom != realm->brand)
        return JS_ThrowTypeError(ctx, "not a sample of a stream"), LK_EMPTY;
    JS_FreeValue(ctx, realm->sleeper);
    JS_FreeValue(ctx, realm->taken);
    realm->sleeper = lk_dup(value);
    realm->taken = lk_dup(streams_bun_argument(frame, 1));
    return LK_UNDEFINED;
}

/// What stands in place of the internal part of a stream that sleeps: a native source that has all of its bytes, or the mark of one whose bytes Rust has taken. The source
/// is started by nobody: whatever starts, reads or locks a stream in JavaScript wakes it before (Readable.awaken). What JavaScript has made is a plain object, so any other
/// one is a source.
typedef enum StreamsBunSleep {
    STREAMS_BUN_AWAKE,
    STREAMS_BUN_ASLEEP,
    STREAMS_BUN_TAKEN,
} StreamsBunSleep;

static StreamsBunSleep streams_bun_sleep(JSObject *internal, void **source)
{
    if (!source && internal->class_id != JS_CLASS_OBJECT)
        return STREAMS_BUN_ASLEEP;
    void *found = Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(lk_peek(JS_MKPTR(JS_TAG_OBJECT, internal)));
    if (found) {
        if (source)
            *source = found;
        return STREAMS_BUN_ASLEEP;
    }
    for (StreamsBunRealm *realm = streams_bun_runtime(lk_thread_runtime->rt)->realms; realm; realm = realm->next)
        if (JS_IsObject(realm->taken) && JS_VALUE_GET_OBJ(realm->taken) == internal)
            return STREAMS_BUN_TAKEN;
    return STREAMS_BUN_AWAKE;
}

/// `bodyFactsOf(source)` of readable.ts.
LkValue streamsBodyFactsOfSource(JSContext *ctx, LkCallFrame *frame)
{
    void *source = Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(streams_bun_argument(frame, 0));
    return lk_own(ctx, js_int32(source ? Bun__ByteBlobLoader__bodyFacts(source) : 0));
}

/// A field that nothing has assigned to is one of the prototype of the class, not of the object.
static JSValueConst streams_bun_field(JSObject *internal, StreamsBunName name)
{
    JSAtom atom = streams_bun_runtime(lk_thread_runtime->rt)->names[name];
    for (JSObject *object = internal; object; object = object->shape->proto) {
        const JSValue *place = streams_bun_place(object, atom);
        if (place)
            return *place;
    }
    return JS_UNDEFINED;
}

/// `value` has no reference: a number or a boolean. A stream that is locked only in part is not safe to go on with, so
/// the program ends if there is no memory for the field.
static void streams_bun_set_field(JSObject *internal, StreamsBunName name, JSValue value)
{
    JSRuntime *rt = lk_thread_runtime->rt;
    JSAtom atom = streams_bun_runtime(rt)->names[name];
    JSContext *ctx = list_entry(rt->context_list.next, JSContext, link);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, internal, atom);
    if (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL) {
        js_write_value(ctx, internal, property, value);
        return;
    }
    property = add_property(ctx, internal, atom, JS_PROP_C_W_E);
    if (!property)
        abort();
    property->u.value = value;
}

static bool streams_bun_flag(JSObject *internal, StreamsBunName name)
{
    JSValueConst value = streams_bun_field(internal, name);
    return JS_IsBool(value) && JS_VALUE_GET_BOOL(value);
}

static int streams_bun_number(JSObject *internal, StreamsBunName name)
{
    JSValueConst value = streams_bun_field(internal, name);
    return JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : 0;
}

/// `r`eadable, `c`losed or `e`rrored.
static char streams_bun_state(JSObject *internal)
{
    LkStringView state;
    JSValueConst value = streams_bun_field(internal, STREAMS_BUN_NAME_state);
    if (!JS_IsString(value) || !lk_view(NULL, value, &state) || !state.length || state.is_16_bit)
        return 0;
    return *(const char *)state.characters;
}

static bool streams_bun_is_locked(JSObject *internal)
{
    return !JS_IsUndefined(streams_bun_field(internal, STREAMS_BUN_NAME_reader))
        || streams_bun_flag(internal, STREAMS_BUN_NAME_isLockedWithoutReader)
        || streams_bun_number(internal, STREAMS_BUN_NAME_taker) != STREAMS_BUN_TAKEN_BY_NOBODY;
}

/// `hasPendingNativeSource` of readable.ts.
static bool streams_bun_is_unstarted(JSObject *internal)
{
    JSValueConst native = streams_bun_field(internal, STREAMS_BUN_NAME_native);
    JSValueConst lazy = streams_bun_field(internal, STREAMS_BUN_NAME_lazySource);
    return JS_IsObject(native) && JS_IsObject(lazy) && JS_VALUE_GET_OBJ(native) == JS_VALUE_GET_OBJ(lazy)
        && streams_bun_state(internal) == 'r' && !streams_bun_is_locked(internal);
}

/// The object of the native source, LK_EMPTY if the stream has none.
static LkValue streams_bun_handle(JSObject *internal)
{
    JSValueConst native = streams_bun_field(internal, STREAMS_BUN_NAME_native);
    return JS_IsObject(native) ? lk_peek(streams_bun_field(JS_VALUE_GET_OBJ(native), STREAMS_BUN_NAME_handle)) : LK_EMPTY;
}

static StreamsBunTag streams_bun_tag_of_handle(LkValue handle, void **source)
{
    if (!streams_bun_object(handle))
        return STREAMS_BUN_JAVASCRIPT;
    void *found = Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(handle);
    if (found)
        return *source = found, STREAMS_BUN_BLOB;
    found = Bun__Bindgen__FileInternalReadableStreamSource__fromJS(handle);
    if (found)
        return *source = found, STREAMS_BUN_FILE;
    found = Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(handle);
    if (found)
        return *source = found, STREAMS_BUN_BYTES;
    return STREAMS_BUN_JAVASCRIPT;
}

/// A stream that has failed is one of JavaScript: its error is there, the native source does not have it.
static StreamsBunTag streams_bun_tag(JSObject *internal, void **source)
{
    const StreamsBunSleep sleep = streams_bun_sleep(internal, source);
    if (sleep != STREAMS_BUN_AWAKE)
        return sleep == STREAMS_BUN_ASLEEP ? STREAMS_BUN_BLOB : STREAMS_BUN_JAVASCRIPT;
    return streams_bun_state(internal) == 'e' ? STREAMS_BUN_JAVASCRIPT : streams_bun_tag_of_handle(streams_bun_handle(internal), source);
}

/// Calls an export of entry.ts. LK_EMPTY: it threw.
static LkValue streams_bun_call(JSContext *ctx, StreamsBunEntry entry, uint32_t argc, const LkValue *argv)
{
    static const char *const names[] = {
#define X(name) #name,
        STREAMS_BUN_ENTRIES(X)
#undef X
    };
    JSValue *place = &streams_bun_realm(ctx)->entries[entry];
    if (JS_IsUndefined(*place)) {
        LkValue function = lk_streams_export(ctx, "internal:webstreams/entry", names[entry]);
        if (function == LK_EMPTY)
            return LK_EMPTY;
        *place = lk_dup(function);
    }
    return lk_call(ctx, lk_peek(*place), LK_UNDEFINED, argc, argv);
}

/// The internal part of a stream for whoever changes it, awake. NULL for any other value, and after an exception.
static JSObject *streams_bun_awaken(JSContext *ctx, LkValue stream)
{
    JSObject *internal = streams_bun_internal(stream);
    if (!internal || streams_bun_sleep(internal, NULL) == STREAMS_BUN_AWAKE)
        return internal;
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_awaken, 1, &stream) == LK_EMPTY ? NULL : streams_bun_internal(stream);
}

int32_t ReadableStreamTag__taggedStream(LkValue value, void **source)
{
    JSObject *internal = streams_bun_internal(value);
    return internal ? streams_bun_tag(internal, source) : STREAMS_BUN_NO_STREAM;
}

/// The tag for a consumer that reads the native source itself.
int32_t ReadableStreamTag__unstarted(LkValue value, void **source)
{
    JSObject *internal = streams_bun_internal(value);
    if (!internal)
        return STREAMS_BUN_NO_STREAM;
    const StreamsBunSleep sleep = streams_bun_sleep(internal, source);
    if (sleep != STREAMS_BUN_AWAKE)
        return sleep == STREAMS_BUN_ASLEEP ? STREAMS_BUN_BLOB : STREAMS_BUN_JAVASCRIPT;
    return streams_bun_is_unstarted(internal) ? streams_bun_tag(internal, source) : STREAMS_BUN_JAVASCRIPT;
}

static bool streams_bun_is_async_generator_function(LkValue value)
{
    JSObject *object = streams_bun_object(value);
    return object && js_class_of(object) == JS_CLASS_ASYNC_GENERATOR_FUNCTION;
}

/// An async iterable or an async generator function is turned into a stream, which takes its place in `*possible`.
int32_t ReadableStreamTag__tagged(JSContext *ctx, LkValue *possible, void **source)
{
    LkValue value = *possible;
    if (!streams_bun_object(value))
        return STREAMS_BUN_NO_STREAM;
    JSObject *internal = streams_bun_internal(value);
    if (internal)
        return streams_bun_tag(internal, source);
    if (!streams_bun_is_async_generator_function(value)) {
        JSValue method = JS_GetProperty(ctx, lk_decode(value), JS_ATOM_Symbol_asyncIterator);
        if (JS_IsException(method))
            return STREAMS_BUN_NO_STREAM;
        bool is_iterable = JS_IsFunction(ctx, method);
        JS_FreeValue(ctx, method);
        if (!is_iterable)
            return STREAMS_BUN_NO_STREAM;
    }
    LkValue stream = streams_bun_call(ctx, STREAMS_BUN_ENTRY_createFromAsyncIterable, 1, &value);
    if (stream == LK_EMPTY)
        return STREAMS_BUN_NO_STREAM;
    *possible = stream;
    return STREAMS_BUN_JAVASCRIPT;
}

bool ReadableStream__tee(LkValue stream, JSContext *ctx, LkValue *first, LkValue *second)
{
    if (!streams_bun_internal(stream))
        return false;
    LkValue branches = streams_bun_call(ctx, STREAMS_BUN_ENTRY_tee, 1, &stream);
    if (branches == LK_EMPTY)
        return false;
    *first = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(branches), 0));
    *second = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(branches), 1));
    return *first != LK_EMPTY && *second != LK_EMPTY;
}

bool ReadableStream__is(LkValue value)
{
    return streams_bun_internal(value) != NULL;
}

/// What a generated function asks about a result that is declared as a ReadableStream.
bool Bun__Bindgen__isReadableStream(LkValue value)
{
    return streams_bun_internal(value) != NULL;
}

bool ReadableStream__isDisturbed(LkValue stream, JSContext *ctx)
{
    JSObject *internal = streams_bun_internal(stream);
    if (!internal)
        return false;
    const StreamsBunSleep sleep = streams_bun_sleep(internal, NULL);
    return sleep == STREAMS_BUN_AWAKE ? streams_bun_flag(internal, STREAMS_BUN_NAME_isDisturbed) : sleep == STREAMS_BUN_TAKEN;
}

bool ReadableStream__isLocked(LkValue stream, JSContext *ctx)
{
    JSObject *internal = streams_bun_internal(stream);
    if (!internal)
        return false;
    const StreamsBunSleep sleep = streams_bun_sleep(internal, NULL);
    return sleep == STREAMS_BUN_AWAKE ? streams_bun_is_locked(internal) : sleep == STREAMS_BUN_TAKEN;
}

void ReadableStream__cancel(LkValue stream, JSContext *ctx)
{
    if (streams_bun_internal(stream))
        streams_bun_call(ctx, STREAMS_BUN_ENTRY_abort, 1, &stream);
}

void ReadableStream__cancelWithReason(LkValue stream, JSContext *ctx, LkValue reason)
{
    if (streams_bun_internal(stream))
        streams_bun_call(ctx, STREAMS_BUN_ENTRY_cancel, 2, (LkValue[]){ stream, reason });
}

void ReadableStream__error(LkValue stream, JSContext *ctx, LkValue reason)
{
    if (streams_bun_internal(stream))
        streams_bun_call(ctx, STREAMS_BUN_ENTRY_error, 2, (LkValue[]){ stream, reason });
}

uint8_t ReadableStream__bodyFacts(LkValue stream)
{
    JSObject *internal = streams_bun_internal(stream);
    void *source;
    if (!internal)
        return 0;
    const StreamsBunSleep sleep = streams_bun_sleep(internal, &source);
    if (sleep != STREAMS_BUN_AWAKE)
        return sleep == STREAMS_BUN_ASLEEP ? Bun__ByteBlobLoader__bodyFacts(source) : 0;
    return streams_bun_number(internal, STREAMS_BUN_NAME_bodyFacts);
}

void ReadableStream__setBodyFacts(LkValue stream, uint8_t facts)
{
    JSObject *internal = streams_bun_internal(stream);
    void *source;
    if (!internal)
        return;
    const StreamsBunSleep sleep = streams_bun_sleep(internal, &source);
    if (sleep == STREAMS_BUN_AWAKE)
        streams_bun_set_field(internal, STREAMS_BUN_NAME_bodyFacts, js_int32(facts));
    else if (sleep == STREAMS_BUN_ASLEEP)
        Bun__ByteBlobLoader__setBodyFacts(source, facts);
}

/// The queue was empty when the stream was closed, so no byte can come out of it.
bool ReadableStream__isClosedUnread(LkValue stream, JSContext *ctx)
{
    JSObject *internal = streams_bun_internal(stream);
    return internal && streams_bun_sleep(internal, NULL) == STREAMS_BUN_AWAKE && streams_bun_state(internal) == 'c' && !streams_bun_flag(internal, STREAMS_BUN_NAME_isDisturbed) && !streams_bun_is_locked(internal);
}

/// LK_EMPTY unless the stream has failed.
LkValue ReadableStream__storedError(LkValue stream)
{
    JSObject *internal = streams_bun_internal(stream);
    if (!internal || streams_bun_sleep(internal, NULL) != STREAMS_BUN_AWAKE || streams_bun_state(internal) != 'e')
        return LK_EMPTY;
    return lk_own_runtime(lk_thread_runtime, js_dup(streams_bun_field(internal, STREAMS_BUN_NAME_storedError)));
}

/// Lets go of what is pending for a caller that has no way to fail. A termination stays.
static void streams_bun_forget_exception(JSContext *ctx)
{
    if (JS_HasException(ctx))
        JSGlobalObject__tryTakeException(ctx);
}

/// A stream that sleeps is never awake again for Rust: the mark of taken bytes takes the place of its source, which dies with that.
static bool streams_bun_take_sleeper(LkValue stream)
{
    JSObject *facade = streams_bun_object(stream);
    JSObject *internal = streams_bun_internal(stream);
    const StreamsBunSleep sleep = internal ? streams_bun_sleep(internal, NULL) : STREAMS_BUN_AWAKE;
    if (sleep != STREAMS_BUN_ASLEEP)
        return sleep == STREAMS_BUN_TAKEN;
    for (StreamsBunRealm *realm = streams_bun_runtime(lk_thread_runtime->rt)->realms; realm; realm = realm->next) {
        JSProperty *property;
        JSShapeProperty *shape = JS_IsObject(realm->taken) ? find_own_property(&property, facade, realm->brand) : NULL;
        if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL)
            continue;
        js_write_value(list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link), facade, property, js_dup(realm->taken));
        return true;
    }
    return false;
}

void ReadableStream__markConsumedAsBody(LkValue stream, JSContext *ctx)
{
    JSObject *internal = streams_bun_awaken(ctx, stream);
    if (!internal) {
        streams_bun_forget_exception(ctx);
        return;
    }
    streams_bun_set_field(internal, STREAMS_BUN_NAME_isDisturbed, JS_TRUE);
    streams_bun_set_field(internal, STREAMS_BUN_NAME_taker, js_int32(STREAMS_BUN_TAKEN_AS_BODY));
}

/// The stream is marked first: Rust has its bytes, whatever becomes of the call.
void ReadableStream__closeConsumedAsBody(LkValue stream, JSContext *ctx)
{
    if (streams_bun_take_sleeper(stream))
        return;
    ReadableStream__markConsumedAsBody(stream, ctx);
    if (streams_bun_internal(stream) && streams_bun_call(ctx, STREAMS_BUN_ENTRY_closeConsumed, 1, &stream) == LK_EMPTY)
        streams_bun_forget_exception(ctx);
}

static bool streams_bun_has_locked_stream(LkValue handle)
{
    return Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(handle) || Bun__Bindgen__FileInternalReadableStreamSource__fromJS(handle);
}

/// Locks a stream for a native sink that reads its source. Returns false and changes nothing if it was started or locked.
bool ReadableStream__tryLockNative(LkValue stream, JSContext *ctx)
{
    JSObject *internal = streams_bun_awaken(ctx, stream);
    if (!internal)
        streams_bun_forget_exception(ctx);
    if (!internal || !streams_bun_is_unstarted(internal))
        return false;
    streams_bun_set_field(internal, STREAMS_BUN_NAME_isDisturbed, JS_TRUE);
    streams_bun_set_field(internal, STREAMS_BUN_NAME_isLockedWithoutReader, JS_TRUE);
    LkValue handle = streams_bun_handle(internal);
    if (streams_bun_object(handle) && streams_bun_has_locked_stream(handle))
        Bun__Bindgen__setInternalField(ctx, handle, STREAMS_BUN_FIELD(STREAMS_BUN_LOCKED_STREAM), stream);
    return true;
}

/// The source of a stream that `ReadableStream__tryLockNative` locked is done with its sink. `reason` is LK_EMPTY if it ended well.
void Bun__NativeStreamSource__endLockedStream(LkValue handle, JSContext *ctx, LkValue reason)
{
    if (!streams_bun_has_locked_stream(handle))
        return;
    LkValue stream = Bun__Bindgen__internalField(handle, STREAMS_BUN_FIELD(STREAMS_BUN_LOCKED_STREAM));
    if (!streams_bun_internal(stream))
        return;
    Bun__Bindgen__setInternalField(ctx, handle, STREAMS_BUN_FIELD(STREAMS_BUN_LOCKED_STREAM), LK_EMPTY);
    if (reason == LK_EMPTY)
        streams_bun_call(ctx, STREAMS_BUN_ENTRY_close, 1, &stream);
    else
        streams_bun_call(ctx, STREAMS_BUN_ENTRY_error, 2, (LkValue[]){ stream, reason });
}

LkValue ReadableStream__empty(JSContext *ctx)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createClosed, 0, NULL);
}

LkValue ReadableStream__used(JSContext *ctx, bool is_consumed)
{
    LkValue argument = lk_bool(is_consumed);
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createUsed, 1, &argument);
}

LkValue ReadableStream__errored(JSContext *ctx, LkValue reason)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createErrored, 1, &reason);
}

LkValue ReadableStream__fromDecodedText(JSContext *ctx, LkValue text)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createOfText, 1, &text);
}

LkValue ReadableStream__textDecodeFrom(JSContext *ctx, LkValue source)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_textStream, 1, &source);
}

/// A stream that sleeps, LK_EMPTY without an exception if there can be none: only bytes that are all there can sleep, and only a stream that keeps no async context.
static LkValue streams_bun_create_asleep(JSContext *ctx, LkValue handle)
{
    StreamsBunRealm *realm = streams_bun_realm(ctx);
    if (!JS_IsObject(realm->sleeper) || !JS_IsUndefined(ctx->rt->async_context) || !Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(handle))
        return LK_EMPTY;
    JSShape *shape = JS_VALUE_GET_OBJ(realm->sleeper)->shape;
    if (!shape->is_hashed || shape->prop_count != 1)
        return LK_EMPTY;
    JSValue internal = lk_dup(handle);
    return lk_own(ctx, js_new_object_of_values(ctx, shape, &internal));
}

LkValue ZigGlobalObject__createNativeReadableStream(JSContext *ctx, LkValue handle)
{
    LkValue asleep = streams_bun_create_asleep(ctx, handle);
    if (asleep != LK_EMPTY || JS_HasException(ctx))
        return asleep;
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createNativeStream, 2, (LkValue[]){ handle, LK_FALSE });
}

LkValue ZigGlobalObject__createNativeTextReadableStream(JSContext *ctx, LkValue handle)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_createNativeStream, 2, (LkValue[]){ handle, LK_TRUE });
}

/// The object in the `closeAdapter` field of a source learns in a microtask that the source has closed.
void Bun__NativeStreamSourceAdapter__onClose(JSContext *ctx, LkValue adapter)
{
    if (streams_bun_call(ctx, STREAMS_BUN_ENTRY_sourceClosed, 1, &adapter) == LK_EMPTY)
        streams_bun_forget_exception(ctx);
}

/// The consumers, for Rust with a stream and for a program with whatever it passes.
#define STREAMS_BUN_CONSUMER(name)                                                            \
    LkValue ZigGlobalObject__readableStreamTo##name(JSContext *ctx, LkValue stream)           \
    {                                                                                         \
        return streams_bun_call(ctx, STREAMS_BUN_ENTRY_to##name, 1, &stream);                 \
    }
STREAMS_BUN_CONSUMER(ArrayBuffer)
STREAMS_BUN_CONSUMER(Bytes)
STREAMS_BUN_CONSUMER(Text)
STREAMS_BUN_CONSUMER(JSON)
#undef STREAMS_BUN_CONSUMER

LkValue ZigGlobalObject__readableStreamToFormData(JSContext *ctx, LkValue stream, LkValue content_type)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_toFormData, 2, (LkValue[]){ stream, content_type });
}

LkValue ZigGlobalObject__readableStreamToBodyBlob(JSContext *ctx, LkValue stream, LkValue content_type)
{
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_toBodyBlob, 2, (LkValue[]){ stream, content_type });
}

/// `Bun.readableStreamToText` and those beside it.
#define STREAMS_BUN_FUNCTION(name)                                                                            \
    LkValue jsFunctionReadableStreamTo##name(JSContext *ctx, LkCallFrame *frame)                              \
    {                                                                                                         \
        LkValue arguments[] = { streams_bun_argument(frame, 0), streams_bun_argument(frame, 1) };             \
        return streams_bun_call(ctx, STREAMS_BUN_ENTRY_to##name, countof(arguments), arguments);              \
    }
STREAMS_BUN_FUNCTION(Text)
STREAMS_BUN_FUNCTION(Array)
STREAMS_BUN_FUNCTION(ArrayBuffer)
STREAMS_BUN_FUNCTION(Bytes)
STREAMS_BUN_FUNCTION(JSON)
STREAMS_BUN_FUNCTION(Blob)
STREAMS_BUN_FUNCTION(FormData)
#undef STREAMS_BUN_FUNCTION

/// Hands the native source of an unstarted stream to a `Readable` of node:stream. `undefined`: there is none to hand over.
LkValue jsFunctionTransferToNativeReadableStream(JSContext *ctx, LkCallFrame *frame)
{
    JSObject *internal = streams_bun_awaken(ctx, streams_bun_argument(frame, 0));
    if (!internal && JS_HasException(ctx))
        return LK_EMPTY;
    if (!internal || !streams_bun_is_unstarted(internal))
        return LK_UNDEFINED;
    JSObject *native = JS_VALUE_GET_OBJ(streams_bun_field(internal, STREAMS_BUN_NAME_native));
    LkValue handle = streams_bun_handle(internal);
    if (streams_bun_flag(native, STREAMS_BUN_NAME_isText) || !streams_bun_object(handle))
        return LK_UNDEFINED;
    streams_bun_set_field(internal, STREAMS_BUN_NAME_taker, js_int32(STREAMS_BUN_TAKEN_BY_NODE_STREAM));
    streams_bun_set_field(internal, STREAMS_BUN_NAME_isDisturbed, JS_TRUE);
    return lk_own(ctx, lk_dup(handle));
}

typedef struct StreamsBunMethod {
    const char *name;
    int length;
    LkHostFunction *function;
} StreamsBunMethod;

static LkValue streams_bun_create_binding(JSContext *ctx, const StreamsBunMethod *methods, size_t count)
{
    JSValue binding = JS_NewObjectProto(ctx, JS_NULL);
    for (size_t i = 0; i < count && !JS_IsException(binding); i++) {
        JSValue function = lk_new_host_function(ctx, methods[i].name, methods[i].length, methods[i].function, false);
        if (JS_IsException(function) || JS_DefinePropertyValueStr(ctx, binding, methods[i].name, function, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, binding);
            binding = JS_EXCEPTION;
        }
    }
    return lk_own(ctx, binding);
}

static LkValue streams_bun_set_close_adapter(JSContext *ctx, LkCallFrame *frame)
{
    Bun__Bindgen__setInternalField(ctx, frame->argv[0], STREAMS_BUN_FIELD(STREAMS_BUN_CLOSE_ADAPTER), frame->argv[1]);
    return LK_UNDEFINED;
}

static LkValue streams_bun_reader_attached(JSContext *ctx, LkCallFrame *frame)
{
    void *source = NULL;
    StreamsBunTag tag = streams_bun_tag_of_handle(frame->argv[0], &source);
    if (tag == STREAMS_BUN_FILE)
        Bun__FileReader__resume(source);
    else if (tag == STREAMS_BUN_BYTES)
        Bun__ByteStream__onReaderLockChanged(source, true);
    return LK_UNDEFINED;
}

static LkValue streams_bun_reader_released(JSContext *ctx, LkCallFrame *frame)
{
    void *source = Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(frame->argv[0]);
    if (source)
        Bun__ByteStream__onReaderLockChanged(source, false);
    return LK_UNDEFINED;
}

static LkValue streams_bun_blob_remaining(JSContext *ctx, LkCallFrame *frame)
{
    void *source = Bun__Bindgen__BlobInternalReadableStreamSource__fromJS(frame->argv[0]);
    return lk_peek(source ? js_int64(Bun__ByteBlobLoader__remaining(source)) : js_int32(-1));
}

static LkValue streams_bun_is_byte_stream(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(frame->argv[0]));
}

static LkValue streams_bun_set_next_pull_limit(JSContext *ctx, LkCallFrame *frame)
{
    void *source = Bun__Bindgen__BytesInternalReadableStreamSource__fromJS(frame->argv[0]);
    int64_t limit;
    if (JS_ToInt64(ctx, &limit, lk_decode(frame->argv[1])))
        return LK_EMPTY;
    if (source)
        Bun__ByteStream__setNextPullLimit(source, limit);
    return LK_UNDEFINED;
}

/// The bytes of a buffer or a view, none if it is detached. Returns false for any other value.
static bool streams_bun_bytes_of(LkValue value, const uint8_t **bytes, size_t *length)
{
    JSObject *object = streams_bun_object(value);
    *bytes = NULL;
    *length = 0;
    if (!object)
        return false;
    if (js_class_of(object) == JS_CLASS_ARRAY_BUFFER || js_class_of(object) == JS_CLASS_SHARED_ARRAY_BUFFER) {
        JSArrayBuffer *buffer = js_fields(object, array_buffer);
        if (!buffer->detached) {
            *bytes = buffer->data;
            *length = buffer->byte_length;
        }
        return true;
    }
    if (!is_typed_array(js_class_of(object)) && js_class_of(object) != JS_CLASS_DATAVIEW)
        return false;
    *bytes = JSC__JSArrayBufferView__bytes(value, length);
    return true;
}

static bool streams_bun_is_detached(LkValue value)
{
    JSObject *object = streams_bun_object(value);
    if (!object)
        return false;
    if (is_typed_array(js_class_of(object)) || js_class_of(object) == JS_CLASS_DATAVIEW)
        object = js_fields(object, typed_array)->buffer;
    return (js_class_of(object) == JS_CLASS_ARRAY_BUFFER || js_class_of(object) == JS_CLASS_SHARED_ARRAY_BUFFER) && js_fields(object, array_buffer)->detached;
}

/// -1 for a value without bytes.
static LkValue streams_bun_byte_length_of(JSContext *ctx, LkCallFrame *frame)
{
    const uint8_t *bytes;
    size_t length;
    return lk_peek(streams_bun_bytes_of(streams_bun_argument(frame, 0), &bytes, &length) ? js_int64(length) : js_int32(-1));
}

/// An ArrayBuffer whose `*memory` the caller fills. JS_EXCEPTION: there is not enough memory.
static JSValue streams_bun_new_buffer(JSContext *ctx, size_t length, uint8_t **memory)
{
    uint8_t *bytes = length > INT32_MAX ? NULL : js_malloc_rt(ctx->rt, length ? length : 1);
    if (!bytes) {
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return JS_EXCEPTION;
    }
    JSValue buffer = js_array_buffer_constructor3(ctx, JS_UNDEFINED, length, NULL, JS_CLASS_ARRAY_BUFFER, bytes, js_array_buffer_realloc, NULL, false);
    if (JS_IsException(buffer))
        js_free_rt(ctx->rt, bytes);
    *memory = bytes;
    return buffer;
}

static LkValue streams_bun_copy_of_bytes(JSContext *ctx, LkCallFrame *frame)
{
    const uint8_t *bytes;
    size_t length;
    int64_t count;
    if (!streams_bun_bytes_of(frame->argv[0], &bytes, &length) || JS_ToInt64(ctx, &count, lk_decode(frame->argv[1])))
        return LK_EMPTY;
    if ((size_t)count < length)
        length = count;
    uint8_t *memory;
    JSValue buffer = streams_bun_new_buffer(ctx, length, &memory);
    if (JS_IsException(buffer))
        return LK_EMPTY;
    if (length)
        memcpy(memory, bytes, length);
    JSValue view = JS_NewTypedArray(ctx, 1, vc(&buffer), JS_TYPED_ARRAY_UINT8);
    JS_FreeValue(ctx, buffer);
    return lk_own(ctx, view);
}

/// `NativeSourceBinding` of native.ts.
LkValue createNativeSourceBinding(JSContext *ctx)
{
    static const StreamsBunMethod methods[] = {
        { "setCloseAdapter", 2, streams_bun_set_close_adapter },
        { "readerAttached", 1, streams_bun_reader_attached },
        { "readerReleased", 1, streams_bun_reader_released },
        { "blobRemaining", 1, streams_bun_blob_remaining },
        { "isByteStream", 1, streams_bun_is_byte_stream },
        { "setNextPullLimit", 2, streams_bun_set_next_pull_limit },
        { "byteLengthOf", 1, streams_bun_byte_length_of },
        { "copyOfBytes", 2, streams_bun_copy_of_bytes },
    };
    return streams_bun_create_binding(ctx, methods, countof(methods));
}

/// A chunk that a consumer takes: a string, or something with bytes.
typedef struct StreamsBunChunk {
    LkStringView text;
    const uint8_t *bytes;
    size_t length;
    bool is_text;
} StreamsBunChunk;

/// Returns false for a value that is no chunk. `*failed`: with an exception pending. The `length` of a string is not set,
/// `streams_bun_measure` does that. Its characters live as long as the scope.
static bool streams_bun_read_chunk(JSContext *ctx, LkValue value, StreamsBunChunk *chunk, bool *failed)
{
    *failed = false;
    chunk->is_text = JS_IsString(lk_decode(value));
    if (!chunk->is_text)
        return streams_bun_bytes_of(value, &chunk->bytes, &chunk->length);
    if (!lk_view(ctx, lk_decode(value), &chunk->text)) {
        *failed = true;
        return false;
    }
    return true;
}

static size_t streams_bun_utf8_length(const LkStringView *text)
{
    if (!text->length)
        return 0;
    return text->is_16_bit
        ? Bun__encoding__byteLengthUTF16AsUTF8(text->characters, text->length)
        : Bun__encoding__byteLengthLatin1AsUTF8(text->characters, text->length);
}

/// How long the chunks are together as UTF-8. Sets the `length` of the strings.
static size_t streams_bun_measure(StreamsBunChunk *chunks, uint32_t count)
{
    size_t total = 0;
    for (uint32_t i = 0; i < count; i++) {
        StreamsBunChunk *chunk = &chunks[i];
        if (chunk->is_text)
            chunk->length = streams_bun_utf8_length(&chunk->text);
        total += chunk->length;
    }
    return total;
}

static void streams_bun_write_chunk(const StreamsBunChunk *chunk, uint8_t *to)
{
    if (!chunk->length)
        return;
    const LkStringView *text = &chunk->text;
    if (!chunk->is_text)
        memmove(to, chunk->bytes, chunk->length);
    else if (text->is_16_bit)
        Bun__encoding__writeUTF16(text->characters, text->length, to, chunk->length, STREAMS_BUN_UTF8);
    else
        Bun__encoding__writeLatin1(text->characters, text->length, to, chunk->length, STREAMS_BUN_UTF8);
}

/// The elements of an array of chunks. Returns false with an exception pending for any other value: a `then` of the
/// program can choose what a consumer gets.
static bool streams_bun_elements(JSContext *ctx, LkValue chunks, JSValue **elements, uint32_t *count)
{
    JSObject *array = streams_bun_object(chunks);
    if (!array || js_class_of(array) != JS_CLASS_ARRAY || !js_has_fast_elements(array)
        || JS_VALUE_GET_TAG(array->prop[0].u.value) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(array->prop[0].u.value) != js_elements_length(array)) {
        JS_ThrowTypeError(ctx, "Expected an array of chunks");
        return false;
    }
    *elements = array->u.array.u.values;
    *count = js_elements_length(array);
    return true;
}

/// Reads every chunk once, so that nothing can fail between measuring and copying them. The caller frees the result with
/// `js_free_rt`. NULL with an exception pending: `refusal` is for a value that is no chunk.
static StreamsBunChunk *streams_bun_read_chunks(JSContext *ctx, const JSValue *elements, uint32_t count, const char *refusal)
{
    StreamsBunChunk *chunks = js_malloc_rt(ctx->rt, (count ? count : 1) * sizeof(*chunks));
    if (!chunks) {
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return NULL;
    }
    for (uint32_t i = 0; i < count; i++) {
        bool failed;
        if (!streams_bun_read_chunk(ctx, lk_peek(elements[i]), &chunks[i], &failed)) {
            if (!failed)
                JS_ThrowTypeError(ctx, "%s", refusal);
            js_free_rt(ctx->rt, chunks);
            return NULL;
        }
    }
    return chunks;
}

/// `to` has room for what `streams_bun_measure` said. Shared memory can be written meanwhile, its length stays valid.
static void streams_bun_write_all(const StreamsBunChunk *chunks, uint32_t count, uint8_t *to)
{
    for (uint32_t i = 0; i < count; i++) {
        streams_bun_write_chunk(&chunks[i], to);
        to += chunks[i].length;
    }
}

static LkValue streams_bun_concatenate(JSContext *ctx, LkCallFrame *frame)
{
    JSValue *elements;
    uint32_t count;
    if (!streams_bun_elements(ctx, frame->argv[0], &elements, &count))
        return LK_EMPTY;
    StreamsBunChunk *chunks = streams_bun_read_chunks(ctx, elements, count, "Expected an ArrayBuffer, ArrayBufferView, or string chunk");
    if (!chunks)
        return LK_EMPTY;
    bool all_binary = true;
    bool is_detached = false;
    for (uint32_t i = 0; i < count; i++) {
        all_binary = all_binary && !chunks[i].is_text;
        is_detached = is_detached || streams_bun_is_detached(lk_peek(elements[i]));
    }
    if (count > 1 && all_binary && is_detached) {
        js_free_rt(ctx->rt, chunks);
        JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_STATE", "Invalid state: Cannot validate on a detached buffer"));
        return LK_EMPTY;
    }
    uint8_t *memory;
    JSValue buffer = streams_bun_new_buffer(ctx, streams_bun_measure(chunks, count), &memory);
    if (!JS_IsException(buffer))
        streams_bun_write_all(chunks, count, memory);
    js_free_rt(ctx->rt, chunks);
    return lk_own(ctx, buffer);
}

static size_t streams_bun_text_limit(void)
{
    size_t limit = __atomic_load_n(&Bun__stringSyntheticAllocationLimit, __ATOMIC_RELAXED);
    return limit < JS_STRING_LEN_MAX ? limit : JS_STRING_LEN_MAX;
}

static bool streams_bun_check_text_length(JSContext *ctx, double length)
{
    if (length <= streams_bun_text_limit())
        return true;
    JSGlobalObject__throwOutOfMemoryError(ctx);
    return false;
}

/// Joins strings without a way through UTF-8, so that a pair of surrogates in two chunks becomes one character.
static JSValue streams_bun_join(JSContext *ctx, const StreamsBunChunk *strings, uint32_t count)
{
    size_t length = 0;
    bool is_16_bit = false;
    for (uint32_t i = 0; i < count; i++) {
        length += strings[i].text.length;
        is_16_bit = is_16_bit || strings[i].text.is_16_bit;
    }
    if (!streams_bun_check_text_length(ctx, length))
        return JS_EXCEPTION;
    if (!length)
        return js_empty_string(ctx->rt);
    uint8_t *joined = js_malloc_rt(ctx->rt, length << is_16_bit);
    if (!joined) {
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return JS_EXCEPTION;
    }
    size_t at = 0;
    for (uint32_t i = 0; i < count; i++) {
        const LkStringView *text = &strings[i].text;
        if (text->is_16_bit == is_16_bit)
            memcpy(joined + (at << is_16_bit), text->characters, text->length << is_16_bit);
        else
            for (size_t j = 0; j < text->length; j++)
                ((uint16_t *)joined)[at + j] = ((const uint8_t *)text->characters)[j];
        at += text->length;
    }
    JSValue result = is_16_bit ? lk_new_utf16(ctx, (uint16_t *)joined, length) : lk_new_latin1(ctx, joined, length);
    js_free_rt(ctx->rt, joined);
    return result;
}

/// `text`, whose characters are `view`, without a byte order mark at its start. Takes over the reference.
static JSValue streams_bun_without_mark(JSContext *ctx, JSValue text, const LkStringView *view)
{
    if (!view->is_16_bit || !view->length || *(const uint16_t *)view->characters != 0xfeff)
        return text;
    JSValue rest = lk_new_utf16(ctx, (const uint16_t *)view->characters + 1, view->length - 1);
    JS_FreeValue(ctx, text);
    return rest;
}

static JSValue streams_bun_decode(JSContext *ctx, const uint8_t *bytes, size_t length)
{
    if (length >= 3 && !memcmp(bytes, "\xef\xbb\xbf", 3)) {
        bytes += 3;
        length -= 3;
    }
    return length ? lk_new_utf8(ctx, (const char *)bytes, length) : js_empty_string(ctx->rt);
}

/// The text of chunks. A buffer keeps the strings around it apart, also one without bytes. Strings that follow each other
/// are joined before they become UTF-8. It writes over `chunks`.
static JSValue streams_bun_text_of_chunks(JSContext *ctx, StreamsBunChunk *chunks, uint32_t count)
{
    uint32_t strings = 0;
    while (strings < count && chunks[strings].is_text)
        strings++;
    if (strings == count) {
        JSValue joined = streams_bun_join(ctx, chunks, count);
        LkStringView view;
        return !JS_IsException(joined) && lk_view(ctx, joined, &view) ? streams_bun_without_mark(ctx, joined, &view) : joined;
    }
    uint32_t kept = 0;
    for (uint32_t i = 0, next; i < count; i = next) {
        next = i + 1;
        while (chunks[i].is_text && next < count && chunks[next].is_text)
            next++;
        if (next - i == 1) {
            chunks[kept++] = chunks[i];
            continue;
        }
        JSValue joined = streams_bun_join(ctx, chunks + i, next - i);
        bool failed;
        if (JS_IsException(joined) || !streams_bun_read_chunk(ctx, lk_own(ctx, joined), &chunks[kept++], &failed))
            return JS_EXCEPTION;
    }
    size_t length = streams_bun_measure(chunks, kept);
    if (!streams_bun_check_text_length(ctx, length))
        return JS_EXCEPTION;
    if (kept == 1)
        return streams_bun_decode(ctx, chunks[0].bytes, length);
    uint8_t *bytes = js_malloc_rt(ctx->rt, length ? length : 1);
    if (!bytes) {
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return JS_EXCEPTION;
    }
    streams_bun_write_all(chunks, kept, bytes);
    JSValue text = streams_bun_decode(ctx, bytes, length);
    js_free_rt(ctx->rt, bytes);
    return text;
}

/// `textOf(chunks, keepsEmpty)`. Buffers without bytes, detached ones too, do not keep two strings apart, unless
/// `keepsEmpty` says that each of them had bytes when it was written.
static LkValue streams_bun_text_of(JSContext *ctx, LkCallFrame *frame)
{
    JSValue *elements;
    uint32_t count;
    if (!streams_bun_elements(ctx, frame->argv[0], &elements, &count))
        return LK_EMPTY;
    if (count == 1 && JS_IsString(elements[0])) {
        LkStringView view;
        if (!lk_view(ctx, elements[0], &view) || !streams_bun_check_text_length(ctx, view.length))
            return LK_EMPTY;
        return lk_own(ctx, streams_bun_without_mark(ctx, js_dup(elements[0]), &view));
    }
    StreamsBunChunk *chunks = streams_bun_read_chunks(ctx, elements, count, "Expected text, ArrayBuffer or ArrayBufferView");
    if (!chunks)
        return LK_EMPTY;
    bool keeps_empty = frame->argc > 1 && JS_ToBool(ctx, lk_decode(frame->argv[1])) > 0;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count; i++)
        if (keeps_empty || chunks[i].is_text || chunks[i].length)
            chunks[kept++] = chunks[i];
    JSValue text = streams_bun_text_of_chunks(ctx, chunks, kept);
    js_free_rt(ctx->rt, chunks);
    return lk_own(ctx, text);
}

static LkValue streams_bun_utf8_length_of(JSContext *ctx, LkCallFrame *frame)
{
    StreamsBunChunk chunk;
    bool failed;
    if (!streams_bun_read_chunk(ctx, frame->argv[0], &chunk, &failed))
        return LK_EMPTY;
    return lk_peek(js_int64(streams_bun_measure(&chunk, 1)));
}

static LkValue streams_bun_write_into(JSContext *ctx, LkCallFrame *frame)
{
    const uint8_t *buffer;
    size_t capacity;
    int64_t offset;
    StreamsBunChunk chunk;
    bool failed;
    if (JS_ToInt64(ctx, &offset, lk_decode(frame->argv[1])) || !streams_bun_read_chunk(ctx, frame->argv[2], &chunk, &failed))
        return LK_EMPTY;
    streams_bun_bytes_of(frame->argv[0], &buffer, &capacity);
    streams_bun_measure(&chunk, 1);
    if (offset < 0 || (size_t)offset > capacity || chunk.length > capacity - offset)
        return JS_ThrowRangeError(ctx, "there is no room for the chunk"), LK_EMPTY;
    streams_bun_write_chunk(&chunk, (uint8_t *)buffer + offset);
    return LK_UNDEFINED;
}

static LkValue streams_bun_check_text_length_of(JSContext *ctx, LkCallFrame *frame)
{
    double length;
    if (JS_ToFloat64(ctx, &length, lk_decode(frame->argv[0])) || !streams_bun_check_text_length(ctx, length))
        return LK_EMPTY;
    return LK_UNDEFINED;
}

static LkValue streams_bun_tells_async_generator_function(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(streams_bun_is_async_generator_function(streams_bun_argument(frame, 0)));
}

/// Gives a pending promise its value without a look at a `then` of it.
static LkValue streams_bun_fulfill(JSContext *ctx, LkCallFrame *frame)
{
    fulfill_or_reject_promise(ctx, lk_decode(frame->argv[0]), lk_decode(frame->argv[1]), false);
    return LK_UNDEFINED;
}

static LkValue streams_bun_next_tick(JSContext *ctx, LkCallFrame *frame)
{
    Bun__Process__queueNextTick2(ctx, frame->argv[0], frame->argv[1], LK_UNDEFINED);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

/// `ChunkBinding` of direct.ts.
LkValue createChunkBinding(JSContext *ctx)
{
    static const StreamsBunMethod methods[] = {
        { "concatenate", 1, streams_bun_concatenate },
        { "textOf", 1, streams_bun_text_of },
        { "utf8LengthOf", 1, streams_bun_utf8_length_of },
        { "writeInto", 3, streams_bun_write_into },
        { "byteLengthOf", 1, streams_bun_byte_length_of },
        { "checkTextLength", 1, streams_bun_check_text_length_of },
        { "isAsyncGeneratorFunction", 1, streams_bun_tells_async_generator_function },
        { "nextTick", 2, streams_bun_next_tick },
        { "fulfill", 2, streams_bun_fulfill },
    };
    return streams_bun_create_binding(ctx, methods, countof(methods));
}

static LkValue streams_bun_parse_json(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, json_parse(ctx, lk_decode(streams_bun_argument(frame, 0))));
}

static LkValue streams_bun_finish_body_blob(JSContext *ctx, LkCallFrame *frame)
{
    int32_t facts;
    if (JS_ToInt32(ctx, &facts, lk_decode(frame->argv[2])))
        return LK_EMPTY;
    Body__finishBlobOfStream(ctx, frame->argv[0], frame->argv[1], facts);
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue streams_bun_create_array_buffer_sink(JSContext *ctx, LkCallFrame *frame)
{
    LkValue constructor = getArrayBufferSinkConstructor(ctx);
    return constructor == LK_EMPTY ? LK_EMPTY : lk_construct(ctx, constructor, 0, NULL);
}

/// `ConsumerBinding` of consumers.ts.
LkValue createConsumerBinding(JSContext *ctx)
{
    static const StreamsBunMethod methods[] = {
        { "parseJSON", 1, streams_bun_parse_json },
        { "finishBodyBlob", 3, streams_bun_finish_body_blob },
        { "createArrayBufferSink", 0, streams_bun_create_array_buffer_sink },
    };
    return streams_bun_create_binding(ctx, methods, countof(methods));
}

/// LK_EMPTY if the field is empty.
static LkValue streams_bun_sink_field(LkValue sink, StreamsBunSinkField field)
{
    return Bun__Bindgen__internalField(sink, STREAMS_BUN_FIELD(field));
}

static void streams_bun_set_sink_field(LkValue sink, StreamsBunSinkField field, LkValue value)
{
    Bun__Bindgen__setInternalField(Bun__Bindgen__globalObjectOf(sink), sink, STREAMS_BUN_FIELD(field), value);
}

static LkValue streams_bun_take_sink_field(LkValue sink, StreamsBunSinkField field)
{
    LkValue value = streams_bun_sink_field(sink, field);
    streams_bun_set_sink_field(sink, field, LK_EMPTY);
    return value;
}

static LkValue streams_bun_or_undefined(LkValue value)
{
    return value == LK_EMPTY ? LK_UNDEFINED : value;
}

static LkValue streams_bun_sink_is_detached(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(Bun__Bindgen__ReadableSinkControllerMemberFunction__isDetached(ctx, frame->argv[0]));
}

static LkValue streams_bun_sink_start(JSContext *ctx, LkCallFrame *frame)
{
    double mark;
    if (JS_ToFloat64(ctx, &mark, lk_decode(frame->argv[1])))
        return LK_EMPTY;
    return Bun__Bindgen__ReadableSinkControllerMemberFunction__startWithHighWaterMark(ctx, frame->argv[0], mark);
}

static LkValue streams_bun_sink_write(JSContext *ctx, LkCallFrame *frame)
{
    return bindgen_ReadableSinkController_write(ctx, frame->argv[0], frame->argv[1]);
}

static LkValue streams_bun_sink_end(JSContext *ctx, LkCallFrame *frame)
{
    return bindgen_ReadableSinkController_end(ctx, frame->argv[0]);
}

static LkValue streams_bun_sink_close(JSContext *ctx, LkCallFrame *frame)
{
    return bindgen_ReadableSinkController_close(ctx, frame->argv[0], frame->argv[1]);
}

static LkValue streams_bun_sink_close_with_error(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__ReadableSinkControllerMemberFunction__closeWithError(ctx, frame->argv[0], frame->argv[1]);
}

static LkValue streams_bun_sink_connect(JSContext *ctx, LkCallFrame *frame)
{
    LkValue sink = frame->argv[0];
    if (Bun__Bindgen__ReadableSinkControllerMemberFunction__isDetached(ctx, sink))
        return JS_ThrowTypeError(ctx, "Cannot start stream with closed controller"), LK_EMPTY;
    streams_bun_set_sink_field(sink, STREAMS_BUN_READABLE_STREAM, frame->argv[1]);
    streams_bun_set_sink_field(sink, STREAMS_BUN_SOURCE, frame->argv[2]);
    return LK_UNDEFINED;
}

static LkValue streams_bun_sink_set_close_promise(JSContext *ctx, LkCallFrame *frame)
{
    streams_bun_set_sink_field(frame->argv[0], STREAMS_BUN_CLOSE_PROMISE, frame->argv[1]);
    return LK_UNDEFINED;
}

static LkValue streams_bun_sink_take_close_promise(JSContext *ctx, LkCallFrame *frame)
{
    return streams_bun_or_undefined(streams_bun_take_sink_field(frame->argv[0], STREAMS_BUN_CLOSE_PROMISE));
}

static LkValue streams_bun_sink_fail_reason(JSContext *ctx, LkCallFrame *frame)
{
    return streams_bun_or_undefined(streams_bun_sink_field(frame->argv[0], STREAMS_BUN_FAIL_REASON));
}

static LkValue streams_bun_sink_clear_pipe_stream(JSContext *ctx, LkCallFrame *frame)
{
    streams_bun_set_sink_field(frame->argv[0], STREAMS_BUN_PIPE_STREAM, LK_EMPTY);
    return LK_UNDEFINED;
}

/// `SinkBinding` of sink.ts.
LkValue createSinkBinding(JSContext *ctx)
{
    static const StreamsBunMethod methods[] = {
        { "isDetached", 1, streams_bun_sink_is_detached },
        { "start", 2, streams_bun_sink_start },
        { "write", 2, streams_bun_sink_write },
        { "end", 1, streams_bun_sink_end },
        { "close", 2, streams_bun_sink_close },
        { "closeWithError", 2, streams_bun_sink_close_with_error },
        { "connect", 3, streams_bun_sink_connect },
        { "setClosePromise", 2, streams_bun_sink_set_close_promise },
        { "takeClosePromise", 1, streams_bun_sink_take_close_promise },
        { "failReason", 1, streams_bun_sink_fail_reason },
        { "clearPipeStream", 1, streams_bun_sink_clear_pipe_stream },
    };
    return streams_bun_create_binding(ctx, methods, countof(methods));
}

/// `calledFromRust` of ReadableSinkController in Sink.bind.ts. A failure is returned as its exception and is not pending.
LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__assignToStream(JSContext *ctx, LkValue self, LkValue stream)
{
    LkValue result = streams_bun_call(ctx, STREAMS_BUN_ENTRY_assignToStream, 2, (LkValue[]){ self, stream });
    if (result != LK_EMPTY)
        return result;
    LkValue exception = JSGlobalObject__tryTakeException(ctx);
    Bun__VM__takeTerminationOutsideScript(ctx);
    return exception;
}

/// Whether script may still hear of the sink. A runtime that has to stop runs none.
static bool streams_bun_runs_script(JSContext *ctx)
{
    return !JSC__JSGlobalObject__hasPendingTerminationException(ctx) && !JSC__VM__executionForbidden(ctx->rt);
}

/// `is_sink_gone`: the sink closed because the other end went away, not because the source ended or closed it.
bool Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(JSContext *ctx, LkValue self, LkValue reason, bool is_sink_gone)
{
    LkValue source = streams_bun_take_sink_field(self, STREAMS_BUN_SOURCE);
    LkValue closed = streams_bun_take_sink_field(self, STREAMS_BUN_CLOSE_PROMISE);
    LkValue stream = streams_bun_take_sink_field(self, STREAMS_BUN_READABLE_STREAM);
    if (source == LK_EMPTY || !streams_bun_runs_script(ctx))
        return true;
    LkValue arguments[] = {
        self,
        source,
        streams_bun_or_undefined(closed),
        streams_bun_or_undefined(stream),
        streams_bun_or_undefined(reason),
        lk_bool(is_sink_gone),
    };
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_sinkClosed, countof(arguments), arguments) != LK_EMPTY;
}

bool Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(JSContext *ctx, LkValue self)
{
    LkValue source = streams_bun_sink_field(self, STREAMS_BUN_SOURCE);
    if (source == LK_EMPTY || !streams_bun_runs_script(ctx))
        return true;
    LkValue stream = streams_bun_or_undefined(streams_bun_sink_field(self, STREAMS_BUN_READABLE_STREAM));
    return streams_bun_call(ctx, STREAMS_BUN_ENTRY_sinkReady, 2, (LkValue[]){ source, stream }) != LK_EMPTY;
}

void Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipeDone(LkValue self, LkValue done)
{
    bool is_promise = streams_bun_object(done) && JS_IsPromise(lk_decode(done));
    streams_bun_set_sink_field(self, STREAMS_BUN_PIPE_DONE, is_promise ? done : LK_EMPTY);
}

void Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipe(LkValue self, LkValue stream, LkValue done)
{
    streams_bun_set_sink_field(self, STREAMS_BUN_PIPE_STREAM, streams_bun_internal(stream) ? stream : LK_EMPTY);
    Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipeDone(self, done);
}

/// The stream of the pipe, or else the one that the source of the sink still has: it is the same.
LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(LkValue self)
{
    LkValue stream = streams_bun_sink_field(self, STREAMS_BUN_PIPE_STREAM);
    return stream == LK_EMPTY ? streams_bun_sink_field(self, STREAMS_BUN_READABLE_STREAM) : stream;
}

void Bun__Bindgen__ReadableSinkControllerMemberFunction__clearPipeStream(LkValue self)
{
    streams_bun_set_sink_field(self, STREAMS_BUN_PIPE_STREAM, LK_EMPTY);
}

LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeDone(LkValue self)
{
    return streams_bun_sink_field(self, STREAMS_BUN_PIPE_DONE);
}

LkValue Bun__Bindgen__ReadableSinkControllerMemberFunction__takePipeDone(LkValue self)
{
    return streams_bun_take_sink_field(self, STREAMS_BUN_PIPE_DONE);
}

/// The first reason stays.
void Bun__Bindgen__ReadableSinkControllerMemberFunction__setFailReason(LkValue self, LkValue reason)
{
    if (streams_bun_sink_field(self, STREAMS_BUN_FAIL_REASON) == LK_EMPTY)
        streams_bun_set_sink_field(self, STREAMS_BUN_FAIL_REASON, reason);
}

/// An object around a coder of Rust. Without one while a step runs on another thread, and once it is released. The slot has
/// the codec of codec.ts while such a step runs.
static const LkClass *streams_bun_coder_class(JSRuntime *rt)
{
    StreamsBunRuntime *state = streams_bun_runtime(rt);
    if (!state->coder_class)
        state->coder_class = lk_class_register(rt, "CompressionStreamCoder", 1, CompressionStreamCoder__destroy);
    return state->coder_class;
}

static LkInstance *streams_bun_coder_of(JSContext *ctx, LkValue value)
{
    LkInstance *coder = streams_bun_object(value) ? lk_instance_of(lk_decode(value), streams_bun_coder_class(ctx->rt)) : NULL;
    if (!coder || !coder->native) {
        JS_ThrowTypeError(ctx, "the coder is not there");
        return NULL;
    }
    return coder;
}

static LkValue streams_bun_create_coder(JSContext *ctx, LkCallFrame *frame)
{
    int32_t format, level = 0;
    double mark;
    bool has_level = frame->argv[3] != LK_UNDEFINED;
    if (JS_ToInt32(ctx, &format, lk_decode(frame->argv[0])) || JS_ToFloat64(ctx, &mark, lk_decode(frame->argv[2]))
        || (has_level && JS_ToInt32(ctx, &level, lk_decode(frame->argv[3]))))
        return LK_EMPTY;
    size_t high_water_mark = mark >= (double)SIZE_MAX ? SIZE_MAX : (size_t)mark;
    void *native = CompressionStreamCoder__create(format, frame->argv[1] == LK_TRUE, high_water_mark, has_level, level);
    if (!native)
        return LK_UNDEFINED;
    JSValue coder = lk_instance_create(ctx, streams_bun_coder_class(ctx->rt), JS_NULL, native);
    if (JS_IsException(coder))
        CompressionStreamCoder__destroy(native);
    return lk_own(ctx, coder);
}

static LkValue streams_bun_codec_step(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *coder = streams_bun_coder_of(ctx, frame->argv[0]);
    if (!coder)
        return LK_EMPTY;
    const uint8_t *bytes;
    size_t length;
    bool more = false;
    bool is_last = frame->argv[2] == LK_TRUE;
    void *sink = Bun__Bindgen__ReadableSinkController__fromJS(frame->argv[3]);
    streams_bun_bytes_of(frame->argv[1], &bytes, &length);
    LkValue output = sink
        ? CompressionStreamCoder__transformInto(coder->native, ctx, bytes, length, is_last, sink, &more)
        : CompressionStreamCoder__transform(coder->native, ctx, bytes, length, is_last, &more);
    if (output == LK_EMPTY || JS_SetPropertyUint32(ctx, lk_decode(frame->argv[4]), 0, js_bool(more)) < 0)
        return LK_EMPTY;
    return output;
}

static LkValue streams_bun_codec_step_off_thread(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *coder = streams_bun_coder_of(ctx, frame->argv[0]);
    if (!coder)
        return LK_EMPTY;
    const uint8_t *bytes;
    size_t length;
    streams_bun_bytes_of(frame->argv[2], &bytes, &length);
    void *native = coder->native;
    coder->native = NULL;
    lk_instance_set_slot(lk_runtime(ctx), coder, 0, lk_dup(frame->argv[1]));
    CompressionStreamCoder__transformAsync(native, ctx, frame->argv[0], frame->argv[2], bytes, length, frame->argv[3] == LK_TRUE);
    return LK_UNDEFINED;
}

/// The end of a step on another thread. `cell` is the object around the coder, which gets `native` back. `owner` has the
/// `length` bytes of output, `error` is LK_EMPTY if there is none.
void Bun__CompressionStream__deliverAsync(JSContext *ctx, LkValue cell, void *native, const uint8_t *output, size_t length, void *owner, bool more, LkValue error)
{
    LkInstance *coder = lk_instance_of(lk_decode(cell), streams_bun_coder_class(ctx->rt));
    coder->native = native;
    LkValue codec = lk_own(ctx, js_dup(coder->slots[0]));
    lk_instance_set_slot(lk_runtime(ctx), coder, 0, JS_UNDEFINED);
    LkValue bytes = LK_UNDEFINED;
    bool has_failed = error != LK_EMPTY;
    if (!has_failed && length) {
        bytes = CompressionStreamCoder__takeOutput(ctx, owner);
        if (bytes == LK_EMPTY) {
            JSValue thrown = JS_GetException(ctx);
            if (JS_IsUncatchableError(thrown)) {
                JS_Throw(ctx, thrown);
                Bun__VM__takeTerminationOutsideScript(ctx);
                return;
            }
            error = lk_own(ctx, thrown);
            has_failed = true;
            bytes = LK_UNDEFINED;
        }
    }
    LkValue arguments[] = { codec, bytes, lk_bool(more), lk_bool(has_failed), streams_bun_or_undefined(error) };
    if (streams_bun_call(ctx, STREAMS_BUN_ENTRY_codecDelivered, countof(arguments), arguments) == LK_EMPTY) {
        streams_bun_forget_exception(ctx);
        Bun__VM__takeTerminationOutsideScript(ctx);
    }
}

static LkValue streams_bun_codec_release(JSContext *ctx, LkCallFrame *frame)
{
    LkInstance *coder = streams_bun_coder_of(ctx, frame->argv[0]);
    if (!coder)
        return LK_EMPTY;
    void *native = coder->native;
    coder->native = NULL;
    CompressionStreamCoder__destroy(native);
    return LK_UNDEFINED;
}

static LkValue streams_bun_without_open_pair(JSContext *ctx, LkCallFrame *frame)
{
    LkStringView text;
    if (!lk_view(ctx, lk_decode(frame->argv[0]), &text))
        return LK_EMPTY;
    const uint16_t *units = text.characters;
    if (!text.is_16_bit || !text.length || !is_hi_surrogate(units[text.length - 1]))
        return frame->argv[0];
    return lk_own(ctx, lk_new_utf16(ctx, units, text.length - 1));
}

/// `CodecBinding` of codec.ts.
LkValue createCodecBinding(JSContext *ctx)
{
    static const StreamsBunMethod methods[] = {
        { "createCoder", 4, streams_bun_create_coder },
        { "step", 5, streams_bun_codec_step },
        { "stepOffThread", 4, streams_bun_codec_step_off_thread },
        { "release", 1, streams_bun_codec_release },
        { "withoutOpenPair", 1, streams_bun_without_open_pair },
    };
    return streams_bun_create_binding(ctx, methods, countof(methods));
}

/// The constructors for the table of `globalThis`.
#define STREAMS_BUN_CONSTRUCTOR(name)                                       \
    LkValue get##name##Constructor(JSContext *ctx)                          \
    {                                                                       \
        return lk_streams_export(ctx, "internal:webstreams/codec", #name);  \
    }
STREAMS_BUN_CONSTRUCTOR(CompressionStream)
STREAMS_BUN_CONSTRUCTOR(DecompressionStream)
STREAMS_BUN_CONSTRUCTOR(TextEncoderStream)
STREAMS_BUN_CONSTRUCTOR(TextDecoderStream)
#undef STREAMS_BUN_CONSTRUCTOR
