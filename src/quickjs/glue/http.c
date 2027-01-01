#include "../realm.h"

LkValue JSC__JSValue__getIfPropertyExistsImpl(LkValue value, JSContext *ctx, const unsigned char *name, size_t length);

typedef struct HttpText {
    const char *characters;
    size_t length;
} HttpText;

#define HTTP_COUNT(table) (sizeof(table) / sizeof((table)[0]))
#define HTTP_TEXT(literal) { literal, sizeof(literal) - 1 }

static const HttpText http_methods[] = {
    HTTP_TEXT("ACL"),
    HTTP_TEXT("BIND"),
    HTTP_TEXT("CHECKOUT"),
    HTTP_TEXT("CONNECT"),
    HTTP_TEXT("COPY"),
    HTTP_TEXT("DELETE"),
    HTTP_TEXT("GET"),
    HTTP_TEXT("HEAD"),
    HTTP_TEXT("LINK"),
    HTTP_TEXT("LOCK"),
    HTTP_TEXT("M-SEARCH"),
    HTTP_TEXT("MERGE"),
    HTTP_TEXT("MKACTIVITY"),
    HTTP_TEXT("MKADDRESSBOOK"),
    HTTP_TEXT("MKCALENDAR"),
    HTTP_TEXT("MKCOL"),
    HTTP_TEXT("MOVE"),
    HTTP_TEXT("NOTIFY"),
    HTTP_TEXT("OPTIONS"),
    HTTP_TEXT("PATCH"),
    HTTP_TEXT("POST"),
    HTTP_TEXT("PROPFIND"),
    HTTP_TEXT("PROPPATCH"),
    HTTP_TEXT("PURGE"),
    HTTP_TEXT("PUT"),
    HTTP_TEXT("QUERY"),
    HTTP_TEXT("REBIND"),
    HTTP_TEXT("REPORT"),
    HTTP_TEXT("SEARCH"),
    HTTP_TEXT("SOURCE"),
    HTTP_TEXT("SUBSCRIBE"),
    HTTP_TEXT("TRACE"),
    HTTP_TEXT("UNBIND"),
    HTTP_TEXT("UNLINK"),
    HTTP_TEXT("UNLOCK"),
    HTTP_TEXT("UNSUBSCRIBE"),
};

static const HttpText http_common_strings[] = {
    HTTP_TEXT("IPv4"),
    HTTP_TEXT("IPv6"),
    HTTP_TEXT("127.0.0.1"),
    HTTP_TEXT("::"),
    HTTP_TEXT("ipv4"),
    HTTP_TEXT("ipv6"),
    HTTP_TEXT("default"),
    HTTP_TEXT("error"),
    HTTP_TEXT("include"),
    HTTP_TEXT("buffer"),
    HTTP_TEXT("arraybuffer"),
    HTTP_TEXT("uint8array"),
    HTTP_TEXT("unknown"),
    HTTP_TEXT("h2"),
    HTTP_TEXT("http/1.1"),
    HTTP_TEXT("utf-8"),
    HTTP_TEXT("abandoned"),
    HTTP_TEXT("acknowledged"),
    HTTP_TEXT("lost"),
    HTTP_TEXT("base64"),
    HTTP_TEXT("write"),
    HTTP_TEXT("compress"),
    HTTP_TEXT("decompress"),
    HTTP_TEXT("keepalive"),
    HTTP_TEXT("maxRedirects"),
    HTTP_TEXT("protocol"),
    HTTP_TEXT("proxy"),
    HTTP_TEXT("s3"),
    HTTP_TEXT("session"),
    HTTP_TEXT("timeout"),
    HTTP_TEXT("tls"),
    HTTP_TEXT("unix"),
    HTTP_TEXT("verbose"),
    HTTP_TEXT("basic"),
    HTTP_TEXT("mockedFunction"),
    HTTP_TEXT("return"),
    HTTP_TEXT("throw"),
    HTTP_TEXT("incomplete"),
};

static const HttpText http_cache_modes[] = {
    HTTP_TEXT("default"),
    HTTP_TEXT("no-store"),
    HTTP_TEXT("reload"),
    HTTP_TEXT("no-cache"),
    HTTP_TEXT("force-cache"),
    HTTP_TEXT("only-if-cached"),
};

static const HttpText http_redirects[] = {
    HTTP_TEXT("follow"),
    HTTP_TEXT("manual"),
    HTTP_TEXT("error"),
};

static const HttpText http_request_modes[] = {
    HTTP_TEXT("same-origin"),
    HTTP_TEXT("no-cors"),
    HTTP_TEXT("cors"),
    HTTP_TEXT("navigate"),
};

typedef struct HttpStrings {
    JSValue methods[HTTP_COUNT(http_methods)];
    JSValue common[HTTP_COUNT(http_common_strings)];
    JSValue cache_modes[HTTP_COUNT(http_cache_modes)];
    JSValue redirects[HTTP_COUNT(http_redirects)];
    JSValue request_modes[HTTP_COUNT(http_request_modes)];
    const LkClass *parser_binding;
} HttpStrings;

static void http_release_strings(JSRuntime *rt, JSValue *strings, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        JSValue string = strings[i];
        strings[i] = JS_UNDEFINED;
        JS_FreeValueRT(rt, string);
    }
}

static void http_strings_release(JSRuntime *rt, void *state)
{
    HttpStrings *strings = state;
    http_release_strings(rt, strings->methods, HTTP_COUNT(strings->methods));
    http_release_strings(rt, strings->common, HTTP_COUNT(strings->common));
    http_release_strings(rt, strings->cache_modes, HTTP_COUNT(strings->cache_modes));
    http_release_strings(rt, strings->redirects, HTTP_COUNT(strings->redirects));
    http_release_strings(rt, strings->request_modes, HTTP_COUNT(strings->request_modes));
}

static const LkStateOps http_strings_ops = {
    .size = sizeof(HttpStrings),
    .release = http_strings_release,
};

static HttpStrings *http_strings(JSContext *ctx)
{
    return lk_runtime_state(JS_GetRuntime(ctx), LK_UNIT_HTTP, &http_strings_ops);
}

static LkValue http_string(JSContext *ctx, JSValue *strings, const HttpText *texts, size_t count, uint8_t index)
{
    assert(index < count);
    JSValue *string = &strings[index];
    if (!JS_IsString(*string)) {
        JSAtom atom = JS_NewAtomLen(ctx, texts[index].characters, texts[index].length);
        if (atom == JS_ATOM_NULL)
            return LK_EMPTY;
        JSValue made = JS_AtomToString(ctx, atom);
        JS_FreeAtom(ctx, atom);
        if (JS_IsException(made))
            return LK_EMPTY;
        *string = made;
    }
    return lk_own(ctx, js_dup(*string));
}

LkValue Bun__HTTPMethod__toJS(uint8_t method, JSContext *ctx)
{
    return http_string(ctx, http_strings(ctx)->methods, http_methods, HTTP_COUNT(http_methods), method);
}

LkValue Bun__CommonStringsForRust__toJS(uint8_t name, JSContext *ctx)
{
    return http_string(ctx, http_strings(ctx)->common, http_common_strings, HTTP_COUNT(http_common_strings), name);
}

LkValue Bun__CommonStringsForRust__getProperty(LkValue object, JSContext *ctx, uint8_t name)
{
    assert(name < HTTP_COUNT(http_common_strings));
    const HttpText *text = &http_common_strings[name];
    return JSC__JSValue__getIfPropertyExistsImpl(object, ctx, (const unsigned char *)text->characters, text->length);
}

LkValue Bun__FetchCacheMode__toJS(uint8_t mode, JSContext *ctx)
{
    return http_string(ctx, http_strings(ctx)->cache_modes, http_cache_modes, HTTP_COUNT(http_cache_modes), mode);
}

LkValue Bun__FetchRedirect__toJS(uint8_t redirect, JSContext *ctx)
{
    return http_string(ctx, http_strings(ctx)->redirects, http_redirects, HTTP_COUNT(http_redirects), redirect);
}

LkValue Bun__FetchRequestMode__toJS(uint8_t mode, JSContext *ctx)
{
    return http_string(ctx, http_strings(ctx)->request_modes, http_request_modes, HTTP_COUNT(http_request_modes), mode);
}

static bool http_is_ascii(const uint8_t *bytes, size_t length)
{
    uint64_t seen = 0;
    size_t i = 0;
    for (; i + 8 <= length; i += 8) {
        uint64_t word;
        memcpy(&word, bytes + i, 8);
        seen |= word;
    }
    for (; i < length; i++)
        seen |= bytes[i];
    return !(seen & 0x8080808080808080ull);
}

static const uint8_t *http_latin1(JSValueConst v, size_t *length)
{
    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING)
        return NULL;
    JSString *string = JS_VALUE_GET_STRING(v);
    if (js_text_is_wide(string))
        return NULL;
    *length = js_text_length(string);
    return str8(string);
}

bool NodeHTTPServer__bytesOfChunk(LkValue chunk, const uint8_t **bytes, size_t *length)
{
    JSValueConst v = lk_decode(chunk);
    size_t found_length = 0;
    const uint8_t *found = http_latin1(v, &found_length);
    if (found) {
        if (!http_is_ascii(found, found_length))
            return false;
    } else if (JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT) {
        JSObject *view = JS_VALUE_GET_OBJ(v);
        if (js_class_of(view) != JS_CLASS_UINT8_ARRAY || typed_array_is_oob(view))
            return false;
        found = ((uint8_t *)js_view_memory(view));
        found_length = js_elements_length(view);
    }
    if (!found_length)
        return false;
    *bytes = found;
    *length = found_length;
    return true;
}

typedef struct HttpBytes {
    const uint8_t *bytes;
    size_t length;
} HttpBytes;

int64_t NodeHTTPServer__latin1TextsOf(LkValue array, HttpBytes *texts, size_t capacity)
{
    JSValue *values;
    uint32_t count;
    if (!js_get_fast_array(NULL, lk_decode(array), &values, &count))
        return -1;
    JSValue length = JS_VALUE_GET_OBJ(lk_decode(array))->prop[0].u.value;
    if (JS_VALUE_GET_TAG(length) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(length) != count)
        return -1;
    if (count > capacity)
        return count;
    for (uint32_t i = 0; i < count; i++) {
        texts[i].bytes = http_latin1(values[i], &texts[i].length);
        if (!texts[i].bytes)
            return -1;
    }
    return count;
}

#define HTTP_COPIED_ACCESSORS 3

typedef struct HttpAccessor {
    JSAtom name;
    JSValue getter;
    JSValue setter;
    int flags;
} HttpAccessor;

static JSValue http_accessor_half(JSObject *function)
{
    return function ? js_dup(JS_MKPTR(JS_TAG_OBJECT, function)) : JS_UNDEFINED;
}

void NodeHTTPServer__copyAccessors(JSContext *ctx, LkValue to, LkValue from)
{
    JSValueConst target = lk_decode(to), source = lk_decode(from);
    if (!JS_IsObject(target) || !JS_IsObject(source))
        return;
    JSObject *p = JS_VALUE_GET_OBJ(source);
    JSShapeProperty *properties = get_shape_prop(p->shape);
    HttpAccessor accessors[HTTP_COPIED_ACCESSORS];
    int count = 0;
    for (int i = 0; i < p->shape->prop_count && count < HTTP_COPIED_ACCESSORS; i++) {
        JSShapeProperty *property = &properties[i];
        if (property->atom == JS_ATOM_NULL || (property->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
            continue;
        accessors[count++] = (HttpAccessor){
            .name = JS_DupAtom(ctx, property->atom),
            .getter = http_accessor_half(p->prop[i].u.getset.getter),
            .setter = http_accessor_half(p->prop[i].u.getset.setter),
            .flags = property->flags & (JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
        };
    }
    int has = JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_THROW;
    bool failed = false;
    for (int i = 0; i < count; i++) {
        HttpAccessor *it = &accessors[i];
        if (!failed)
            failed = JS_DefineProperty(ctx, target, it->name, JS_UNDEFINED, it->getter, it->setter, it->flags | has) < 0;
        JS_FreeAtom(ctx, it->name);
        JS_FreeValue(ctx, it->getter);
        JS_FreeValue(ctx, it->setter);
    }
}

LkValue LK_JS_CALL Bun__HTTPParser__createMethods(JSContext *ctx);
LkValue LK_JS_CALL Bun__HTTPParser__createAllMethods(JSContext *ctx);
LkValue LK_JS_CALL Bun__HTTPParser__createConstructor(JSContext *ctx);
LkValue getConnectionsListConstructor(JSContext *ctx);

static LkValue http_parser_methods(JSContext *ctx)
{
    return Bun__HTTPParser__createMethods(ctx);
}

static LkValue http_parser_all_methods(JSContext *ctx)
{
    return Bun__HTTPParser__createAllMethods(ctx);
}

static LkValue http_parser_constructor(JSContext *ctx)
{
    return Bun__HTTPParser__createConstructor(ctx);
}

/// What `process.binding('http_parser')` gives, and what the client of `node:http` has its parser from. The object has a
/// class of its own for its name, and `lk_lazy_define` takes ordinary objects only, so the values are made at once.
LkValue ProcessBindingHTTPParser__create(JSContext *ctx)
{
    static const struct {
        const char *name;
        LkValue (*make)(JSContext *ctx);
    } properties[] = {
        { "methods", http_parser_methods },
        { "allMethods", http_parser_all_methods },
        { "HTTPParser", http_parser_constructor },
        { "ConnectionsList", getConnectionsListConstructor },
    };
    HttpStrings *state = http_strings(ctx);
    if (!state->parser_binding)
        state->parser_binding = lk_class_register(JS_GetRuntime(ctx), "ProcessBindingHTTPParser", 0, NULL);
    LkValue binding = lk_own(ctx, lk_instance_create(ctx, state->parser_binding, JS_NULL, NULL));
    if (binding == LK_EMPTY)
        return LK_EMPTY;
    for (size_t i = 0; i < HTTP_COUNT(properties); i++) {
        LkValue value = properties[i].make(ctx);
        if (value == LK_EMPTY || JS_DefinePropertyValueStr(ctx, lk_decode(binding), properties[i].name, lk_dup(value), JS_PROP_C_W_E) < 0)
            return LK_EMPTY;
    }
    return binding;
}
