#include "../plugins.h"
#include "../realm.h"

#ifdef _WIN32
#include <ws2def.h>
#else
#include <netdb.h>
#endif

/// `globalThis.Bun` on quickjs-ng: the properties of the table in src/jsc/bindings/BunObject.cpp, in its order and with
/// its attributes, each made when it is first read.

/// The properties whose value the generated bindings make: a constructor or an object of functions.
#define BUN_OBJECT_GENERATED_VALUES(X)                                \
    X(getArchiveConstructor)                                          \
    X(getArrayBufferSinkConstructor)                                  \
    X(getCookieConstructor)                                           \
    X(getCookieMapConstructor)                                        \
    X(getCryptoHasherConstructor)                                     \
    X(getFetchSessionConstructor)                                     \
    X(getFileSystemRouterConstructor)                                 \
    X(getGlobConstructor)                                             \
    X(getImageConstructor)                                            \
    X(getMD4Constructor)                                              \
    X(getMD5Constructor)                                              \
    X(getSHA1Constructor)                                             \
    X(getSHA224Constructor)                                           \
    X(getSHA256Constructor)                                           \
    X(getSHA384Constructor)                                           \
    X(getSHA512Constructor)                                           \
    X(getSHA512_256Constructor)                                       \
    X(bindgen_JSONCObject_createJSONC)                                \
    X(bindgen_JSON5Object_createJSON5)                                \
    X(bindgen_MarkdownObject_createMarkdown)                          \
    X(bindgen_TOMLObject_createTOML)                                  \
    X(bindgen_XMLObject_createXML)                                    \
    X(bindgen_YAMLObject_createYAML)                                  \
    X(getTranspilerConstructor)                                       \
    X(getS3ClientConstructor)                                         \
    X(bindgen_CsrfJsc_createCSRF)                                     \
    X(bindgen_DiffObject_createDiff)                                  \
    X(bindgen_HashObject_createHash)                                  \
    X(bindgen_PasswordObject_createPassword)                          \
    X(bindgen_SemverObject_createSemver)                              \
    X(getTerminalConstructor)                                         \
    X(bindgen_UnsafeObject_createUnsafe)                              \
    X(getRedisClientConstructor)                                      \
    X(bindgen_Secrets_createSecrets)

/// The functions that the generated bindings define.
#define BUN_OBJECT_GENERATED_FUNCTIONS(X)             \
    X(bindgen_BunObject_jsAllocUnsafe)                \
    X(bindgen_JSBundler_jsBuild)                      \
    X(bindgen_Listener_jsConnect)                     \
    X(bindgen_ColorJs_jsColor)                        \
    X(bindgen_BunObject_jsDeflateSync)                \
    X(bindgen_TextObject_jsEscapeHTML)                \
    X(bindgen_Blob_jsFile)                            \
    X(bindgen_DOMURL_jsFileURLToPath)                 \
    X(bindgen_BunObject_jsGc)                         \
    X(bindgen_BunObject_jsGunzipSync)                 \
    X(bindgen_BunObject_jsGzipSync)                   \
    X(bindgen_BunObject_jsIndexOfLine)                \
    X(bindgen_BunObject_jsInflateSync)                \
    X(bindgen_Jest_jsJest)                            \
    X(bindgen_Listener_jsListen)                      \
    X(bindgen_UdpSocket_jsUdpSocket)                  \
    X(bindgen_BunObject_jsMmap)                       \
    X(bindgen_BunObject_jsOpenInEditor)               \
    X(bindgen_DOMURL_jsPathToFileURL)                 \
    X(bindgen_Crypto_jsRandomUUIDv7)                  \
    X(bindgen_Crypto_jsRandomUUIDv5)                  \
    X(bindgen_BunObjectInternals_jsRegisterMacro)     \
    X(bindgen_BunObject_jsResolve)                    \
    X(bindgen_BunObject_jsResolveSync)                \
    X(bindgen_BunObject_jsServe)                      \
    X(bindgen_CryptoHasher_jsSha)                     \
    X(bindgen_BunObject_jsShrink)                     \
    X(bindgen_TextObject_jsSliceAnsi)                 \
    X(bindgen_BunObject_jsSleep)                      \
    X(bindgen_BunObject_jsSleepSync)                  \
    X(bindgen_JsBunSpawnBindings_jsSpawn)             \
    X(bindgen_JsBunSpawnBindings_jsSpawnSync)         \
    X(bindgen_TextObject_jsStringWidth)               \
    X(bindgen_TextObject_jsStripANSI)                 \
    X(bindgen_TextObject_jsWrapAnsi)                  \
    X(bindgen_BunObject_jsWhich)                      \
    X(bindgen_Blob_jsWrite)                           \
    X(bindgen_BunObject_jsZstdCompressSync)           \
    X(bindgen_BunObject_jsZstdDecompressSync)         \
    X(bindgen_BunObject_jsZstdCompress)               \
    X(bindgen_BunObject_jsZstdDecompress)             \
    X(bindgen_Fetch_jsFetch)                          \
    X(bindgen_Fetch_jsPreconnect)                     \
    X(bindgen_Interpreter_jsCreateShellInterpreter)   \
    X(bindgen_ParsedShellScript_jsCreateParsedShellScript) \
    X(bindgen_BunObject_jsBraces)                     \
    X(bindgen_BunObject_jsShellEscape)                \
    X(bindgen_Dns_jsLookup)                           \
    X(bindgen_DnsInternals_jsGlobalResolve)           \
    X(bindgen_DnsInternals_jsGlobalResolveSrv)        \
    X(bindgen_DnsInternals_jsGlobalResolveTlsa)       \
    X(bindgen_DnsInternals_jsGlobalResolveTxt)        \
    X(bindgen_DnsInternals_jsGlobalResolveSoa)        \
    X(bindgen_DnsInternals_jsGlobalResolveNaptr)      \
    X(bindgen_DnsInternals_jsGlobalResolveMx)         \
    X(bindgen_DnsInternals_jsGlobalResolveCaa)        \
    X(bindgen_DnsInternals_jsGlobalResolveNs)         \
    X(bindgen_DnsInternals_jsGlobalResolvePtr)        \
    X(bindgen_DnsInternals_jsGlobalResolveCname)      \
    X(bindgen_DnsInternals_jsGlobalResolveAny)        \
    X(bindgen_DnsInternals_jsGetGlobalServers)        \
    X(bindgen_DnsInternals_jsSetGlobalServers)        \
    X(bindgen_DnsInternals_jsGlobalReverse)           \
    X(bindgen_DnsInternals_jsGlobalLookupService)     \
    X(bindgen_Dns_jsPrefetch)                         \
    X(bindgen_Dns_jsGetCacheStats)

/// The functions of glue/test_runner.c and glue/streams_bun.c.
#define BUN_OBJECT_GLUE_FUNCTIONS(X)              \
    X(functionBunDeepEquals)                      \
    X(functionBunDeepMatch)                       \
    X(jsFunctionReadableStreamToArray)            \
    X(jsFunctionReadableStreamToArrayBuffer)      \
    X(jsFunctionReadableStreamToBytes)            \
    X(jsFunctionReadableStreamToBlob)             \
    X(jsFunctionReadableStreamToFormData)         \
    X(jsFunctionReadableStreamToJSON)             \
    X(jsFunctionReadableStreamToText)

/// The getters that src/runtime/api/BunObject.rs exports, by the name in `BunObject_lazyPropCb_<name>`.
#define BUN_OBJECT_RUST_GETTERS(X) \
    X(FFI)                         \
    X(argv)                        \
    X(cron)                        \
    X(cwd)                         \
    X(embeddedFiles)               \
    X(enableANSIColors)            \
    X(inspect)                     \
    X(isMainThread)                \
    X(isStandaloneExecutable)      \
    X(origin)                      \
    X(revision)                    \
    X(s3)                          \
    X(valkey)                      \
    X(version)                     \
    X(version_with_sha)

#define BUN_OBJECT_DECLARE_VALUE(name) LkValue name(JSContext *ctx);
BUN_OBJECT_GENERATED_VALUES(BUN_OBJECT_DECLARE_VALUE)
#undef BUN_OBJECT_DECLARE_VALUE

#define BUN_OBJECT_DECLARE_FUNCTION(name) LkValue name(JSContext *ctx, LkCallFrame *frame);
BUN_OBJECT_GENERATED_FUNCTIONS(BUN_OBJECT_DECLARE_FUNCTION)
BUN_OBJECT_GLUE_FUNCTIONS(BUN_OBJECT_DECLARE_FUNCTION)
#undef BUN_OBJECT_DECLARE_FUNCTION

#define BUN_OBJECT_DECLARE_GETTER(name)                                              \
    LkValue LK_JS_CALL BunObject_lazyPropCb_##name(JSContext *ctx, LkValue object);  \
    static LkValue bun_object_rust_##name(JSContext *ctx, LkValue object)            \
    {                                                                                \
        return BunObject_lazyPropCb_##name(ctx, object);                             \
    }
BUN_OBJECT_RUST_GETTERS(BUN_OBJECT_DECLARE_GETTER)
#undef BUN_OBJECT_DECLARE_GETTER

LkValue lk_profiler_heap_snapshot(JSContext *ctx, LkCallFrame *frame);
LkValue lk_jsonl_object(JSContext *ctx);
LkValue BunObject__createBunStdin(JSContext *ctx);
LkValue BunObject__createBunStderr(JSContext *ctx);
LkValue BunObject__createBunStdout(JSContext *ctx);
LkValue LK_JS_CALL BunObject_getter_main(JSContext *ctx);
bool LK_JS_CALL BunObject_setter_main(JSContext *ctx, LkValue value);
uint64_t Bun__readOriginTimer(void *bun_vm);

LkValue Bun__Process__environment(JSContext *ctx);
LkValue lk_builtin_function(JSContext *ctx, const char *name);
int32_t lk_builtin_module_id(const char *name, size_t length);
LkValue lk_builtin_module(JSContext *ctx, uint32_t id);

static LkValue bun_object_function(JSContext *ctx, const char *name, int length, LkHostFunction *function)
{
    return lk_own(ctx, lk_new_host_function(ctx, name, length, function, false));
}

static bool bun_object_define(JSContext *ctx, LkValue object, const char *name, LkValue value, int flags)
{
    return value != LK_EMPTY && JS_DefinePropertyValueStr(ctx, lk_decode(object), name, lk_dup(value), flags) >= 0;
}

static LkValue bun_object_get(JSContext *ctx, LkValue object, const char *name)
{
    return lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(object), name));
}

static bool bun_object_is_object(LkValue value)
{
    return JS_IsObject(lk_decode(value));
}

/// `Bun.$`: the function of src/js/builtins/shell.ts around the two functions of Rust.
static LkValue bun_object_shell(JSContext *ctx)
{
    LkValue arguments[2] = {
        bun_object_function(ctx, "createShellInterpreter", 1, bindgen_Interpreter_jsCreateShellInterpreter),
        bun_object_function(ctx, "createParsedShellScript", 2, bindgen_ParsedShellScript_jsCreateParsedShellScript),
    };
    if (arguments[0] == LK_EMPTY || arguments[1] == LK_EMPTY)
        return LK_EMPTY;
    LkValue factory = lk_builtin_function(ctx, "createBunShellTemplateFunction");
    if (factory == LK_EMPTY)
        return LK_EMPTY;
    LkValue shell = lk_call(ctx, factory, LK_UNDEFINED, 2, arguments);
    if (shell == LK_EMPTY)
        return LK_EMPTY;
    if (!bun_object_is_object(shell)) {
        JS_ThrowTypeError(ctx, "Internal error: BunShell constructor did not return an object");
        return LK_EMPTY;
    }
    LkValue error = bun_object_get(ctx, shell, "ShellError");
    if (error == LK_EMPTY)
        return LK_EMPTY;
    if (!bun_object_is_object(error)) {
        JS_ThrowTypeError(ctx, "Internal error: BunShell.ShellError is not an object");
        return LK_EMPTY;
    }
    if (!bun_object_define(ctx, shell, "braces", bun_object_function(ctx, "braces", 1, bindgen_BunObject_jsBraces), JS_PROP_ENUMERABLE)
        || !bun_object_define(ctx, shell, "escape", bun_object_function(ctx, "escape", 1, bindgen_BunObject_jsShellEscape), JS_PROP_ENUMERABLE)
        || !bun_object_define(ctx, shell, "ShellError", error, JS_PROP_ENUMERABLE))
        return LK_EMPTY;
    return shell;
}

/// `Bun.dns`
static LkValue bun_object_dns(JSContext *ctx)
{
    static const struct {
        const char *name;
        uint8_t length;
        LkHostFunction *function;
    } functions[] = {
        { "lookup", 2, bindgen_Dns_jsLookup },
        { "resolve", 2, bindgen_DnsInternals_jsGlobalResolve },
        { "resolveSrv", 2, bindgen_DnsInternals_jsGlobalResolveSrv },
        { "resolveTlsa", 2, bindgen_DnsInternals_jsGlobalResolveTlsa },
        { "resolveTxt", 2, bindgen_DnsInternals_jsGlobalResolveTxt },
        { "resolveSoa", 2, bindgen_DnsInternals_jsGlobalResolveSoa },
        { "resolveNaptr", 2, bindgen_DnsInternals_jsGlobalResolveNaptr },
        { "resolveMx", 2, bindgen_DnsInternals_jsGlobalResolveMx },
        { "resolveCaa", 2, bindgen_DnsInternals_jsGlobalResolveCaa },
        { "resolveNs", 2, bindgen_DnsInternals_jsGlobalResolveNs },
        { "resolvePtr", 2, bindgen_DnsInternals_jsGlobalResolvePtr },
        { "resolveCname", 2, bindgen_DnsInternals_jsGlobalResolveCname },
        { "resolveAny", 2, bindgen_DnsInternals_jsGlobalResolveAny },
        { "getServers", 2, bindgen_DnsInternals_jsGetGlobalServers },
        { "setServers", 2, bindgen_DnsInternals_jsSetGlobalServers },
        { "reverse", 2, bindgen_DnsInternals_jsGlobalReverse },
        { "lookupService", 2, bindgen_DnsInternals_jsGlobalLookupService },
        { "prefetch", 1, bindgen_Dns_jsPrefetch },
        { "getCacheStats", 0, bindgen_Dns_jsGetCacheStats },
    };
    static const struct {
        const char *name;
        int value;
    } constants[] = {
        { "ADDRCONFIG", AI_ADDRCONFIG },
        { "ALL", AI_ALL },
        { "V4MAPPED", AI_V4MAPPED },
    };
    LkValue object = lk_own(ctx, JS_NewObject(ctx));
    if (object == LK_EMPTY)
        return LK_EMPTY;
    for (size_t i = 0; i < countof(functions); i++) {
        LkValue function = bun_object_function(ctx, functions[i].name, functions[i].length, functions[i].function);
        if (!bun_object_define(ctx, object, functions[i].name, function, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE))
            return LK_EMPTY;
    }
    for (size_t i = 0; i < countof(constants); i++) {
        LkValue value = lk_peek(JS_NewInt32(ctx, constants[i].value));
        if (!bun_object_define(ctx, object, constants[i].name, value, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE))
            return LK_EMPTY;
    }
    return object;
}

/// `Bun.fetch`, and `fetch` of the global object: a function of its own each time it is asked for.
LkValue constructBunFetchObject(JSContext *ctx)
{
    LkValue fetch = bun_object_function(ctx, "fetch", 1, bindgen_Fetch_jsFetch);
    LkValue preconnect = bun_object_function(ctx, "preconnect", 1, bindgen_Fetch_jsPreconnect);
    if (fetch == LK_EMPTY || !bun_object_define(ctx, fetch, "preconnect", preconnect, JS_PROP_ENUMERABLE))
        return LK_EMPTY;
    return fetch;
}

static LkValue bun_object_sql_export(JSContext *ctx, const char *name)
{
    int32_t id = lk_builtin_module_id("bun:sql", 7);
    if (id < 0) {
        JS_ThrowPlainError(ctx, "there is no built-in module bun:sql");
        return LK_EMPTY;
    }
    LkValue exports = lk_builtin_module(ctx, id);
    return exports == LK_EMPTY ? LK_EMPTY : bun_object_get(ctx, exports, name);
}

/// `Bun.sql` and `Bun.postgres`
static LkValue bun_object_sql(JSContext *ctx)
{
    return bun_object_sql_export(ctx, "default");
}

/// `Bun.SQL`
static LkValue bun_object_sql_constructor(JSContext *ctx)
{
    return bun_object_sql_export(ctx, "SQL");
}

/// `Bun.peek` with `Bun.peek.status`, the functions of src/js/builtins/Peek.ts, which have no name.
static LkValue bun_object_peek(JSContext *ctx)
{
    LkValue peek = lk_builtin_function(ctx, "peek");
    if (peek == LK_EMPTY)
        return LK_EMPTY;
    LkValue status = lk_builtin_function(ctx, "peekStatus");
    if (status == LK_EMPTY)
        return LK_EMPTY;
    LkValue empty = lk_own(ctx, JS_NewString(ctx, ""));
    if (!bun_object_define(ctx, peek, "name", empty, JS_PROP_CONFIGURABLE)
        || !bun_object_define(ctx, status, "name", empty, JS_PROP_CONFIGURABLE)
        || !bun_object_define(ctx, peek, "status", status, JS_PROP_ENUMERABLE))
        return LK_EMPTY;
    return peek;
}

static LkValue bun_object_stdin(JSContext *ctx)
{
    return BunObject__createBunStdin(ctx);
}

static LkValue bun_object_stderr(JSContext *ctx)
{
    return BunObject__createBunStderr(ctx);
}

static LkValue bun_object_stdout(JSContext *ctx)
{
    return BunObject__createBunStdout(ctx);
}

static LkValue bun_object_get_main(JSContext *ctx, LkCallFrame *frame)
{
    return BunObject_getter_main(ctx);
}

static LkValue bun_object_set_main(JSContext *ctx, LkCallFrame *frame)
{
    return BunObject_setter_main(ctx, frame->argc ? frame->argv[0] : LK_UNDEFINED) ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue bun_object_nanoseconds(JSContext *ctx, LkCallFrame *frame)
{
    uint64_t elapsed = Bun__readOriginTimer(lk_context(ctx)->bun_vm);
    return lk_peek(JS_NewInt64(ctx, (int64_t)elapsed));
}

typedef struct BunObjectBytes {
    const uint8_t *data;
    size_t length;
} BunObjectBytes;

/// The bytes of an ArrayBuffer or of a view of one. 1: these are they. 0: `value` is neither. -1: it is detached.
static int bun_object_bytes(JSValueConst value, BunObjectBytes *bytes)
{
    if (!JS_IsObject(value))
        return 0;
    JSObject *object = JS_VALUE_GET_OBJ(value);
    if (js_class_of(object) == JS_CLASS_ARRAY_BUFFER || js_class_of(object) == JS_CLASS_SHARED_ARRAY_BUFFER) {
        JSArrayBuffer *buffer = js_fields(object, array_buffer);
        if (buffer->detached)
            return -1;
        *bytes = (BunObjectBytes){ buffer->data, buffer->byte_length };
        return 1;
    }
    if (!is_typed_array(js_class_of(object)) && js_class_of(object) != JS_CLASS_DATAVIEW)
        return 0;
    JSTypedArray *view = js_fields(object, typed_array);
    JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
    if (buffer->detached)
        return -1;
    size_t length = 0;
    if (js_class_of(object) == JS_CLASS_DATAVIEW) {
        if (!dataview_is_oob(object))
            length = view->track_rab ? buffer->byte_length - view->offset : view->length;
    } else if (!typed_array_is_oob(object)) {
        length = (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
    }
    *bytes = (BunObjectBytes){ length ? buffer->data + view->offset : NULL, length };
    return 1;
}

typedef struct BunObjectElements {
    JSValue *values;
    size_t count;
    size_t capacity;
} BunObjectElements;

static void bun_object_elements_free(JSContext *ctx, BunObjectElements *elements)
{
    for (size_t i = 0; i < elements->count; i++)
        JS_FreeValue(ctx, elements->values[i]);
    js_free(ctx, elements->values);
}

/// Reads every element of the array before anything looks at one, as a getter can detach the buffer of another.
static bool bun_object_elements_read(JSContext *ctx, JSValueConst array, BunObjectElements *elements)
{
    int64_t length;
    if (JS_GetLength(ctx, array, &length) < 0)
        return false;
    if (length > 1 << 28) {
        JS_ThrowRangeError(ctx, "Out of memory");
        return false;
    }
    for (int64_t i = 0; i < length; i++) {
        if (elements->count == elements->capacity) {
            size_t capacity = elements->capacity ? elements->capacity * 2 : 8;
            JSValue *values = js_realloc(ctx, elements->values, capacity * sizeof(*values));
            if (!values)
                return false;
            elements->values = values;
            elements->capacity = capacity;
        }
        JSValue element = JS_GetPropertyUint32(ctx, array, (uint32_t)i);
        if (JS_IsException(element))
            return false;
        elements->values[elements->count++] = element;
    }
    return true;
}

/// The first `length` bytes of the elements, which have at least as many, as an ArrayBuffer or a Uint8Array.
static LkValue bun_object_join(JSContext *ctx, const BunObjectElements *elements, size_t length, bool as_uint8_array)
{
    if (length > INT32_MAX) {
        JS_ThrowTypeError(ctx, "Failed to allocate ArrayBuffer");
        return LK_EMPTY;
    }
    JSValue buffer = JS_NewArrayBufferCopy(ctx, NULL, length);
    if (JS_IsException(buffer)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_ThrowTypeError(ctx, "Failed to allocate ArrayBuffer");
        return LK_EMPTY;
    }
    uint8_t *head = js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer)->data;
    size_t remaining = length;
    for (size_t i = 0; i < elements->count && remaining; i++) {
        BunObjectBytes bytes;
        bun_object_bytes(elements->values[i], &bytes);
        size_t part = bytes.length < remaining ? bytes.length : remaining;
        if (part)
            memcpy(head, bytes.data, part);
        head += part;
        remaining -= part;
    }
    if (!as_uint8_array)
        return lk_own(ctx, buffer);
    JSValue array = JS_NewTypedArray(ctx, 1, (JSValueConst *)&buffer, JS_TYPED_ARRAY_UINT8);
    JS_FreeValue(ctx, buffer);
    return lk_own(ctx, array);
}

static LkValue bun_object_flatten(JSContext *ctx, JSValueConst array, size_t max_length, bool as_uint8_array)
{
    if (JS_IsUndefined(array) || JS_IsNull(array))
        return lk_own(ctx, JS_NewArrayBufferCopy(ctx, NULL, 0));
    if (!JS_IsObject(array) || js_class_of(JS_VALUE_GET_OBJ(array)) != JS_CLASS_ARRAY) {
        JS_ThrowTypeError(ctx, "Bun.concatArrayBuffers() expects an array of ArrayBuffers and typed arrays");
        return LK_EMPTY;
    }
    BunObjectElements elements = { 0 };
    LkValue result = LK_EMPTY;
    if (!bun_object_elements_read(ctx, array, &elements))
        goto done;
    size_t length = 0;
    for (size_t i = 0; i < elements.count; i++) {
        BunObjectBytes bytes;
        int found = bun_object_bytes(elements.values[i], &bytes);
        if (found < 0) {
            JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_STATE", "Invalid state: Cannot validate on a detached buffer"));
            goto done;
        }
        if (!found) {
            JS_ThrowTypeError(ctx, "Expected an ArrayBuffer or a typed array");
            goto done;
        }
        length += bytes.length;
    }
    result = bun_object_join(ctx, &elements, length < max_length ? length : max_length, as_uint8_array);
done:
    bun_object_elements_free(ctx, &elements);
    return result;
}

/// `Bun.concatArrayBuffers(buffers, maxLength, asUint8Array)`
static LkValue bun_object_concat_array_buffers(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc < 1) {
        JS_ThrowTypeError(ctx, "Bun.concatArrayBuffers() expects an array of ArrayBuffers and typed arrays");
        return LK_EMPTY;
    }
    size_t max_length = SIZE_MAX;
    if (frame->argc > 1 && JS_IsNumber(lk_decode(frame->argv[1]))) {
        JSValueConst given = lk_decode(frame->argv[1]);
        double number;
        uint32_t wrapped;
        if (JS_ToFloat64(ctx, &number, given) < 0 || JS_ToUint32(ctx, &wrapped, given) < 0)
            return LK_EMPTY;
        if (number != number || number < 0) {
            JS_ThrowRangeError(ctx, "Bun.concatArrayBuffers() expects maxLength to be a number >= 0");
            return LK_EMPTY;
        }
        if (!isinf(number))
            max_length = wrapped;
    }
    bool as_uint8_array = frame->argc > 2 && JS_ToBool(ctx, lk_decode(frame->argv[2])) > 0;
    return bun_object_flatten(ctx, lk_decode(frame->argv[0]), max_length, as_uint8_array);
}

/// `key in value`, for the object `value`.
bool JSC__JSValue__hasPropertyValue(LkValue value, JSContext *ctx, LkValue key)
{
    JSAtom name = JS_ValueToAtom(ctx, lk_decode(key));
    if (name == JS_ATOM_NULL)
        return false;
    int found = JS_HasProperty(ctx, lk_decode(value), name);
    JS_FreeAtom(ctx, name);
    return found > 0;
}

#define BUN_OBJECT_DONT_DELETE (JS_PROP_ENUMERABLE | JS_PROP_WRITABLE)
#define BUN_OBJECT_READ_ONLY JS_PROP_ENUMERABLE
#define BUN_OBJECT_HIDDEN JS_PROP_WRITABLE

#define BUN_VALUE(name, flags, make) { name, LK_LAZY_VALUE, flags, 0, .value = make }
#define BUN_FUNCTION(name, flags, length, call) { name, LK_LAZY_FUNCTION, flags, length, .function = call }
#define BUN_RUST(name, flags, getter) { name, LK_LAZY_VALUE_OF_HOLDER, flags, 0, .value_of_holder = bun_object_rust_##getter }

LkValue lk_module_graph_constructor(JSContext *ctx);
LkValue getWebViewConstructor(JSContext *ctx);

/// Defines `key` of `object` again, so that it comes after the keys that `object` has.
static bool bun_object_move_to_end(JSContext *ctx, JSValueConst object, JSAtom key, int flags)
{
    JSValue value = JS_GetProperty(ctx, object, key);
    if (JS_IsException(value))
        return false;
    if (JS_DeleteProperty(ctx, object, key, 0) < 0) {
        JS_FreeValue(ctx, value);
        return false;
    }
    return JS_DefinePropertyValue(ctx, object, key, value, flags) >= 0;
}

/// `Bun.WebView`, with what its schema cannot say: `constructor` comes after the members of the prototype, and
/// `Symbol.dispose` comes after `Symbol.toStringTag`, is read-only and is also `Symbol.asyncDispose`.
static LkValue bun_object_web_view(JSContext *ctx)
{
    LkValue constructor = getWebViewConstructor(ctx);
    if (constructor == LK_EMPTY)
        return LK_EMPTY;
    JSValue prototype = JS_GetProperty(ctx, lk_decode(constructor), JS_ATOM_prototype);
    if (JS_IsException(prototype))
        return LK_EMPTY;
    bool moved = bun_object_move_to_end(ctx, prototype, JS_ATOM_constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)
        && bun_object_move_to_end(ctx, prototype, JS_ATOM_Symbol_dispose, JS_PROP_CONFIGURABLE);
    if (moved) {
        JSValue dispose = JS_GetProperty(ctx, prototype, JS_ATOM_Symbol_dispose);
        moved = !JS_IsException(dispose)
            && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_asyncDispose, dispose, JS_PROP_CONFIGURABLE) >= 0;
    }
    JS_FreeValue(ctx, prototype);
    return moved ? constructor : LK_EMPTY;
}

static const LkLazyProperty bun_object_table[] = {
    BUN_VALUE("$", BUN_OBJECT_DONT_DELETE, bun_object_shell),
    BUN_VALUE("Archive", BUN_OBJECT_DONT_DELETE, getArchiveConstructor),
    BUN_VALUE("ArrayBufferSink", BUN_OBJECT_DONT_DELETE, getArrayBufferSinkConstructor),
    BUN_VALUE("Cookie", BUN_OBJECT_READ_ONLY, getCookieConstructor),
    BUN_VALUE("CookieMap", BUN_OBJECT_READ_ONLY, getCookieMapConstructor),
    BUN_VALUE("CryptoHasher", BUN_OBJECT_DONT_DELETE, getCryptoHasherConstructor),
    BUN_RUST("FFI", BUN_OBJECT_DONT_DELETE, FFI),
    BUN_VALUE("FetchSession", BUN_OBJECT_DONT_DELETE, getFetchSessionConstructor),
    BUN_VALUE("FileSystemRouter", BUN_OBJECT_DONT_DELETE, getFileSystemRouterConstructor),
    BUN_VALUE("Glob", BUN_OBJECT_DONT_DELETE, getGlobConstructor),
    BUN_VALUE("Image", BUN_OBJECT_DONT_DELETE, getImageConstructor),
    BUN_VALUE("MD4", BUN_OBJECT_DONT_DELETE, getMD4Constructor),
    BUN_VALUE("MD5", BUN_OBJECT_DONT_DELETE, getMD5Constructor),
    BUN_VALUE("ModuleGraph", BUN_OBJECT_READ_ONLY, lk_module_graph_constructor),
    BUN_VALUE("SHA1", BUN_OBJECT_DONT_DELETE, getSHA1Constructor),
    BUN_VALUE("SHA224", BUN_OBJECT_DONT_DELETE, getSHA224Constructor),
    BUN_VALUE("SHA256", BUN_OBJECT_DONT_DELETE, getSHA256Constructor),
    BUN_VALUE("SHA384", BUN_OBJECT_DONT_DELETE, getSHA384Constructor),
    BUN_VALUE("SHA512", BUN_OBJECT_DONT_DELETE, getSHA512Constructor),
    BUN_VALUE("SHA512_256", BUN_OBJECT_DONT_DELETE, getSHA512_256Constructor),
    BUN_VALUE("JSONC", BUN_OBJECT_DONT_DELETE, bindgen_JSONCObject_createJSONC),
    BUN_VALUE("JSON5", BUN_OBJECT_DONT_DELETE, bindgen_JSON5Object_createJSON5),
    BUN_VALUE("JSONL", BUN_OBJECT_READ_ONLY, lk_jsonl_object),
    BUN_VALUE("markdown", BUN_OBJECT_DONT_DELETE, bindgen_MarkdownObject_createMarkdown),
    BUN_VALUE("TOML", BUN_OBJECT_DONT_DELETE, bindgen_TOMLObject_createTOML),
    BUN_VALUE("XML", BUN_OBJECT_DONT_DELETE, bindgen_XMLObject_createXML),
    BUN_VALUE("YAML", BUN_OBJECT_DONT_DELETE, bindgen_YAMLObject_createYAML),
    BUN_VALUE("Transpiler", BUN_OBJECT_DONT_DELETE, getTranspilerConstructor),
    BUN_RUST("embeddedFiles", BUN_OBJECT_DONT_DELETE, embeddedFiles),
    BUN_VALUE("S3Client", BUN_OBJECT_DONT_DELETE, getS3ClientConstructor),
    BUN_RUST("s3", BUN_OBJECT_DONT_DELETE, s3),
    BUN_VALUE("CSRF", BUN_OBJECT_DONT_DELETE, bindgen_CsrfJsc_createCSRF),
    BUN_FUNCTION("allocUnsafe", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsAllocUnsafe),
    BUN_RUST("argv", BUN_OBJECT_DONT_DELETE, argv),
    BUN_FUNCTION("build", BUN_OBJECT_DONT_DELETE, 1, bindgen_JSBundler_jsBuild),
    BUN_FUNCTION("concatArrayBuffers", BUN_OBJECT_DONT_DELETE, 3, bun_object_concat_array_buffers),
    BUN_FUNCTION("connect", BUN_OBJECT_DONT_DELETE, 1, bindgen_Listener_jsConnect),
    BUN_RUST("cron", BUN_OBJECT_DONT_DELETE, cron),
    BUN_RUST("cwd", BUN_OBJECT_HIDDEN, cwd),
    BUN_FUNCTION("color", BUN_OBJECT_DONT_DELETE, 2, bindgen_ColorJs_jsColor),
    BUN_FUNCTION("deepEquals", BUN_OBJECT_DONT_DELETE, 2, functionBunDeepEquals),
    BUN_FUNCTION("deepMatch", BUN_OBJECT_DONT_DELETE, 2, functionBunDeepMatch),
    BUN_FUNCTION("deflateSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsDeflateSync),
    BUN_VALUE("diff", BUN_OBJECT_DONT_DELETE, bindgen_DiffObject_createDiff),
    BUN_VALUE("dns", BUN_OBJECT_READ_ONLY, bun_object_dns),
    BUN_RUST("enableANSIColors", BUN_OBJECT_DONT_DELETE, enableANSIColors),
    BUN_VALUE("env", BUN_OBJECT_READ_ONLY, Bun__Process__environment),
    BUN_FUNCTION("escapeHTML", BUN_OBJECT_DONT_DELETE, 2, bindgen_TextObject_jsEscapeHTML),
    BUN_VALUE("fetch", BUN_OBJECT_READ_ONLY, constructBunFetchObject),
    BUN_FUNCTION("file", BUN_OBJECT_DONT_DELETE, 1, bindgen_Blob_jsFile),
    BUN_FUNCTION("fileURLToPath", BUN_OBJECT_DONT_DELETE, 1, bindgen_DOMURL_jsFileURLToPath),
    BUN_FUNCTION("gc", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsGc),
    BUN_FUNCTION("generateHeapSnapshot", BUN_OBJECT_DONT_DELETE, 2, lk_profiler_heap_snapshot),
    BUN_FUNCTION("gunzipSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsGunzipSync),
    BUN_FUNCTION("gzipSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsGzipSync),
    BUN_VALUE("hash", BUN_OBJECT_DONT_DELETE, bindgen_HashObject_createHash),
    BUN_FUNCTION("indexOfLine", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsIndexOfLine),
    BUN_FUNCTION("inflateSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsInflateSync),
    BUN_RUST("inspect", BUN_OBJECT_DONT_DELETE, inspect),
    BUN_RUST("isMainThread", BUN_OBJECT_READ_ONLY, isMainThread),
    BUN_RUST("isStandaloneExecutable", BUN_OBJECT_READ_ONLY, isStandaloneExecutable),
    BUN_FUNCTION("jest", BUN_OBJECT_HIDDEN, 1, bindgen_Jest_jsJest),
    BUN_FUNCTION("listen", BUN_OBJECT_DONT_DELETE, 1, bindgen_Listener_jsListen),
    BUN_FUNCTION("udpSocket", BUN_OBJECT_DONT_DELETE, 1, bindgen_UdpSocket_jsUdpSocket),
    { "main", LK_LAZY_ACCESSOR, BUN_OBJECT_DONT_DELETE, 0, .accessor = { bun_object_get_main, bun_object_set_main } },
    BUN_FUNCTION("mmap", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsMmap),
    BUN_FUNCTION("nanoseconds", BUN_OBJECT_DONT_DELETE, 0, bun_object_nanoseconds),
    BUN_FUNCTION("openInEditor", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsOpenInEditor),
    BUN_RUST("origin", 0, origin),
    BUN_RUST("version_with_sha", 0, version_with_sha),
    BUN_VALUE("password", BUN_OBJECT_DONT_DELETE, bindgen_PasswordObject_createPassword),
    BUN_FUNCTION("pathToFileURL", BUN_OBJECT_DONT_DELETE, 1, bindgen_DOMURL_jsPathToFileURL),
    BUN_VALUE("peek", BUN_OBJECT_DONT_DELETE, bun_object_peek),
    BUN_VALUE("plugin", BUN_OBJECT_READ_ONLY, lk_plugin_function),
    BUN_FUNCTION("randomUUIDv7", BUN_OBJECT_DONT_DELETE, 2, bindgen_Crypto_jsRandomUUIDv7),
    BUN_FUNCTION("randomUUIDv5", BUN_OBJECT_DONT_DELETE, 3, bindgen_Crypto_jsRandomUUIDv5),
    BUN_FUNCTION("readableStreamToArray", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToArray),
    BUN_FUNCTION("readableStreamToArrayBuffer", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToArrayBuffer),
    BUN_FUNCTION("readableStreamToBytes", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToBytes),
    BUN_FUNCTION("readableStreamToBlob", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToBlob),
    BUN_FUNCTION("readableStreamToFormData", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToFormData),
    BUN_FUNCTION("readableStreamToJSON", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToJSON),
    BUN_FUNCTION("readableStreamToText", BUN_OBJECT_DONT_DELETE, 1, jsFunctionReadableStreamToText),
    BUN_FUNCTION("registerMacro", BUN_OBJECT_HIDDEN, 1, bindgen_BunObjectInternals_jsRegisterMacro),
    BUN_FUNCTION("resolve", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsResolve),
    BUN_FUNCTION("resolveSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsResolveSync),
    BUN_RUST("revision", BUN_OBJECT_READ_ONLY, revision),
    BUN_VALUE("semver", BUN_OBJECT_READ_ONLY, bindgen_SemverObject_createSemver),
    BUN_VALUE("sql", BUN_OBJECT_DONT_DELETE, bun_object_sql),
    BUN_VALUE("postgres", BUN_OBJECT_DONT_DELETE, bun_object_sql),
    BUN_VALUE("SQL", BUN_OBJECT_DONT_DELETE, bun_object_sql_constructor),
    BUN_FUNCTION("serve", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsServe),
    BUN_FUNCTION("sha", BUN_OBJECT_DONT_DELETE, 1, bindgen_CryptoHasher_jsSha),
    BUN_FUNCTION("shrink", BUN_OBJECT_DONT_DELETE, 0, bindgen_BunObject_jsShrink),
    BUN_FUNCTION("sliceAnsi", BUN_OBJECT_DONT_DELETE, 5, bindgen_TextObject_jsSliceAnsi),
    BUN_FUNCTION("sleep", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsSleep),
    BUN_FUNCTION("sleepSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsSleepSync),
    BUN_FUNCTION("spawn", BUN_OBJECT_DONT_DELETE, 1, bindgen_JsBunSpawnBindings_jsSpawn),
    BUN_FUNCTION("spawnSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_JsBunSpawnBindings_jsSpawnSync),
    BUN_VALUE("stderr", BUN_OBJECT_DONT_DELETE, bun_object_stderr),
    BUN_VALUE("stdin", BUN_OBJECT_DONT_DELETE, bun_object_stdin),
    BUN_VALUE("stdout", BUN_OBJECT_DONT_DELETE, bun_object_stdout),
    BUN_FUNCTION("stringWidth", BUN_OBJECT_DONT_DELETE, 2, bindgen_TextObject_jsStringWidth),
    BUN_FUNCTION("stripANSI", BUN_OBJECT_DONT_DELETE, 1, bindgen_TextObject_jsStripANSI),
    BUN_FUNCTION("wrapAnsi", BUN_OBJECT_DONT_DELETE, 3, bindgen_TextObject_jsWrapAnsi),
    BUN_VALUE("Terminal", BUN_OBJECT_DONT_DELETE, getTerminalConstructor),
    BUN_VALUE("unsafe", BUN_OBJECT_DONT_DELETE, bindgen_UnsafeObject_createUnsafe),
    BUN_RUST("version", BUN_OBJECT_READ_ONLY, version),
    BUN_VALUE("WebView", BUN_OBJECT_READ_ONLY, bun_object_web_view),
    BUN_FUNCTION("which", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsWhich),
    BUN_VALUE("RedisClient", BUN_OBJECT_DONT_DELETE, getRedisClientConstructor),
    BUN_RUST("redis", BUN_OBJECT_DONT_DELETE, valkey),
    BUN_VALUE("secrets", BUN_OBJECT_DONT_DELETE, bindgen_Secrets_createSecrets),
    BUN_FUNCTION("write", BUN_OBJECT_DONT_DELETE, 1, bindgen_Blob_jsWrite),
    BUN_FUNCTION("zstdCompressSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsZstdCompressSync),
    BUN_FUNCTION("zstdDecompressSync", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsZstdDecompressSync),
    BUN_FUNCTION("zstdCompress", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsZstdCompress),
    BUN_FUNCTION("zstdDecompress", BUN_OBJECT_DONT_DELETE, 1, bindgen_BunObject_jsZstdDecompress),
};

#undef BUN_VALUE
#undef BUN_FUNCTION
#undef BUN_RUST

LkValue createBunObject(JSContext *ctx)
{
    JSValue object = JS_NewObject(ctx);
    LkValue bun = lk_own(ctx, object);
    if (bun == LK_EMPTY || lk_lazy_define(ctx, object, bun_object_table, countof(bun_object_table)) < 0)
        return LK_EMPTY;
    JSValue tag = JS_NewString(ctx, "Bun");
    if (JS_IsException(tag) || JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, tag, JS_PROP_CONFIGURABLE) < 0)
        return LK_EMPTY;
    return bun;
}
