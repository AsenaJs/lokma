#include "harness.h"
#include "../glue/http.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#define ABSENT 0x4ull

LkValue JSC__JSValue__getIfPropertyExistsImpl(LkValue value, JSContext *ctx, const unsigned char *name, size_t length)
{
    JSAtom atom = JS_NewAtomLen(ctx, (const char *)name, length);
    int has = JS_HasProperty(ctx, lk_decode(value), atom);
    LkValue result = has < 0 ? LK_EMPTY : ABSENT;
    if (has > 0)
        result = lk_own(ctx, JS_GetProperty(ctx, lk_decode(value), atom));
    JS_FreeAtom(ctx, atom);
    return result;
}

typedef LkValue ToString(uint8_t value, JSContext *ctx);

static void check_strings(ToString *to_string, const char *expected)
{
    give("expected", js(expected));
    uint32_t count = JS_VALUE_GET_INT(lk_decode(js("expected.length")));
    for (uint32_t i = 0; i < count; i++) {
        LkValue first = to_string(i, ctx);
        give("actual", first);
        give("i", LK_NUMBER | i);
        CHECK(holds("actual === expected[i]"));
        CHECK(to_string(i, ctx) == first);
    }
}

static void names_methods(void)
{
    CHECK(HTTP_COUNT(http_methods) == 36);
    check_strings(Bun__HTTPMethod__toJS,
        "['ACL', 'BIND', 'CHECKOUT', 'CONNECT', 'COPY', 'DELETE', 'GET', 'HEAD', 'LINK', 'LOCK', 'M-SEARCH', 'MERGE',"
        " 'MKACTIVITY', 'MKADDRESSBOOK', 'MKCALENDAR', 'MKCOL', 'MOVE', 'NOTIFY', 'OPTIONS', 'PATCH', 'POST', 'PROPFIND',"
        " 'PROPPATCH', 'PURGE', 'PUT', 'QUERY', 'REBIND', 'REPORT', 'SEARCH', 'SOURCE', 'SUBSCRIBE', 'TRACE', 'UNBIND',"
        " 'UNLINK', 'UNLOCK', 'UNSUBSCRIBE']");
}

static void names_common_strings(void)
{
    CHECK(HTTP_COUNT(http_common_strings) == 38);
    check_strings(Bun__CommonStringsForRust__toJS,
        "['IPv4', 'IPv6', '127.0.0.1', '::', 'ipv4', 'ipv6', 'default', 'error', 'include', 'buffer', 'arraybuffer',"
        " 'uint8array', 'unknown', 'h2', 'http/1.1', 'utf-8', 'abandoned', 'acknowledged', 'lost', 'base64', 'write',"
        " 'compress', 'decompress', 'keepalive', 'maxRedirects', 'protocol', 'proxy', 's3', 'session', 'timeout', 'tls',"
        " 'unix', 'verbose', 'basic', 'mockedFunction', 'return', 'throw', 'incomplete']");
}

static void names_fetch_enumerations(void)
{
    check_strings(Bun__FetchCacheMode__toJS, "['default', 'no-store', 'reload', 'no-cache', 'force-cache', 'only-if-cached']");
    check_strings(Bun__FetchRedirect__toJS, "['follow', 'manual', 'error']");
    check_strings(Bun__FetchRequestMode__toJS, "['same-origin', 'no-cors', 'cors', 'navigate']");
}

static void keeps_a_string_without_a_scope(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue get = Bun__HTTPMethod__toJS(6, ctx);
    lk_scope_close(runtime, mark);
    collect();
    CHECK(Bun__HTTPMethod__toJS(6, ctx) == get);
    give("kept", get);
    CHECK(holds("kept === 'GET'"));
}

static void shares_strings_between_realms(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    CHECK(Bun__HTTPMethod__toJS(20, other) == Bun__HTTPMethod__toJS(20, ctx));
    lk_context_destroy(other);
    give("post", Bun__HTTPMethod__toJS(20, ctx));
    CHECK(holds("post === 'POST'"));
}

static void reads_a_property(void)
{
    CHECK(Bun__CommonStringsForRust__getProperty(js("({ proxy: 7 })"), ctx, 26) == js("7"));
    CHECK(Bun__CommonStringsForRust__getProperty(js("({})"), ctx, 26) == ABSENT);
    CHECK(Bun__CommonStringsForRust__getProperty(js("({ get tls() { throw new RangeError('no') } })"), ctx, 30) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static bool chunk_is(LkValue chunk, const char *expected)
{
    const uint8_t *bytes = NULL;
    size_t length = 0;
    return NodeHTTPServer__bytesOfChunk(chunk, &bytes, &length) && length == strlen(expected) && !memcmp(bytes, expected, length);
}

static bool chunk_is_refused(LkValue chunk)
{
    const uint8_t *bytes = (const uint8_t *)1;
    size_t length = 1;
    return !NodeHTTPServer__bytesOfChunk(chunk, &bytes, &length) && bytes == (const uint8_t *)1 && length == 1;
}

static void reads_a_chunk_in_place(void)
{
    CHECK(chunk_is(js("'hello'"), "hello"));
    CHECK(chunk_is(js("'a longer text, with more than one word of it'"), "a longer text, with more than one word of it"));
    CHECK(chunk_is(js("new Uint8Array([104, 105])"), "hi"));
    CHECK(chunk_is(js("new Uint8Array([0, 104, 105, 0]).subarray(1, 3)"), "hi"));
    CHECK(chunk_is(js("new (class Buffer extends Uint8Array {})([104, 105])"), "hi"));
    CHECK(chunk_is(js("(() => { const b = new ArrayBuffer(1, { maxByteLength: 4 }); const v = new Uint8Array(b); b.resize(2); v.set([104, 105]); return v })()"), "hi"));
}

static void refuses_a_chunk(void)
{
    CHECK(chunk_is_refused(js("''")));
    CHECK(chunk_is_refused(js("'caf\\u00e9'")));
    CHECK(chunk_is_refused(js("'0123456789abcde\\u00e9'")));
    CHECK(chunk_is_refused(js("'\\u011f'")));
    CHECK(chunk_is_refused(js("(() => { let s = 'x'.repeat(9000); s += 'y'.repeat(9000); return s })()")));
    CHECK(chunk_is_refused(js("new Uint8Array(0)")));
    CHECK(chunk_is_refused(js("new Uint8ClampedArray([104])")));
    CHECK(chunk_is_refused(js("new Uint16Array([104])")));
    CHECK(chunk_is_refused(js("(() => { const v = new Uint8Array([104]); v.buffer.transfer(); return v })()")));
    CHECK(chunk_is_refused(js("(() => { const b = new ArrayBuffer(4, { maxByteLength: 4 }); const v = new Uint8Array(b, 2, 2); b.resize(1); return v })()")));
    CHECK(chunk_is_refused(js("({})")));
    CHECK(chunk_is_refused(LK_UNDEFINED));
    CHECK(chunk_is_refused(js("1.5")));
    CHECK(chunk_is_refused(js("Symbol()")));
}

static void reads_header_texts_in_place(void)
{
    HttpBytes texts[4];
    LkValue pairs = js("globalThis.pairs = ['Content-Type', 'text/plain', 'X-Name', 'caf\\u00e9']");
    CHECK(NodeHTTPServer__latin1TextsOf(pairs, texts, 4) == 4);
    CHECK(texts[0].length == 12 && !memcmp(texts[0].bytes, "Content-Type", 12));
    CHECK(texts[1].length == 10 && !memcmp(texts[1].bytes, "text/plain", 10));
    CHECK(texts[3].length == 4 && !memcmp(texts[3].bytes, "caf\xe9", 4));
    texts[0].length = 99;
    CHECK(NodeHTTPServer__latin1TextsOf(pairs, texts, 3) == 4);
    CHECK(texts[0].length == 99);
    CHECK(NodeHTTPServer__latin1TextsOf(js("[]"), texts, 4) == 0);
    CHECK(NodeHTTPServer__latin1TextsOf(js("['', '']"), texts, 4) == 2);
    CHECK(texts[0].length == 0 && texts[1].length == 0);
}

static void refuses_header_texts(void)
{
    HttpBytes texts[4];
    CHECK(NodeHTTPServer__latin1TextsOf(js("['a', 1]"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("['a', '\\u011f']"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("['a', , 'b']"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("(() => { const a = ['a', 'b']; a.length = 4; return a })()"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("(() => { const a = ['a', 'b']; Object.defineProperty(a, 1, { get() { throw 1 } }); return a })()"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("({ length: 2, 0: 'a', 1: 'b' })"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("new Proxy(['a', 'b'], {})"), texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(LK_UNDEFINED, texts, 4) == -1);
    CHECK(NodeHTTPServer__latin1TextsOf(js("'ab'"), texts, 4) == -1);
    LkValue longer = js("globalThis.longer = ['a', 'b', 'c', 'd', '\\u011f', 'f']");
    CHECK(NodeHTTPServer__latin1TextsOf(longer, texts, 4) == 6);
    HttpBytes enough[6];
    CHECK(NodeHTTPServer__latin1TextsOf(longer, enough, 6) == -1);
}

static void copies_accessors(void)
{
    js("globalThis.from = { plain: 1, get a() { return this.x }, set a(v) { this.x = v }, get b() { return 2 }, set c(v) { this.y = v }, get d() { return 4 } };"
       "Object.defineProperty(from, 'b', { enumerable: false });"
       "globalThis.to = { x: 5 }");
    NodeHTTPServer__copyAccessors(ctx, js("to"), js("from"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("Object.getOwnPropertyNames(to).join() === 'x,a,b,c'"));
    CHECK(holds("to.a === 5 && (to.a = 6, to.x === 6) && to.b === 2 && (to.c = 7, to.y === 7) && to.c === undefined"));
    CHECK(holds("['a', 'b', 'c'].every(k => JSON.stringify(Object.getOwnPropertyDescriptor(to, k)) === JSON.stringify(Object.getOwnPropertyDescriptor(from, k)))"));
    CHECK(holds("Object.getOwnPropertyDescriptor(to, 'a').get === Object.getOwnPropertyDescriptor(from, 'a').get"));
    CHECK(holds("Object.getOwnPropertyDescriptor(to, 'c').get === undefined"));
}

static void copies_nothing(void)
{
    NodeHTTPServer__copyAccessors(ctx, LK_UNDEFINED, js("from"));
    NodeHTTPServer__copyAccessors(ctx, js("globalThis.untouched = {}"), js("1"));
    NodeHTTPServer__copyAccessors(ctx, js("untouched"), js("({ a: 1 })"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("Object.keys(untouched).length === 0"));
    NodeHTTPServer__copyAccessors(ctx, js("Object.freeze({})"), js("from"));
    CHECK(threw("TypeError"));
    NodeHTTPServer__copyAccessors(ctx, js("globalThis.sealed = Object.defineProperty({}, 'b', { value: 1 })"), js("from"));
    CHECK(threw("TypeError"));
    CHECK(holds("Object.getOwnPropertyNames(sealed).join() === 'b,a'"));
}

static bool fails_to_define;

int lk_lazy_define(JSContext *context, JSValueConst object, const LkLazyProperty *properties, uint32_t count)
{
    if (fails_to_define) {
        JS_ThrowRangeError(context, "refused");
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        CHECK(properties[i].kind == LK_LAZY_VALUE);
        if (JS_DefinePropertyValueStr(context, object, properties[i].name, lk_dup(properties[i].value(context)), properties[i].flags) < 0)
            return -1;
    }
    return 0;
}

#define NAMED(name, text)                                   \
    LkValue name(JSContext *context)                        \
    {                                                       \
        return lk_own(context, JS_NewString(context, text)); \
    }
NAMED(LK_JS_CALL Bun__HTTPParser__createMethods, "some")
NAMED(LK_JS_CALL Bun__HTTPParser__createAllMethods, "all")
NAMED(LK_JS_CALL Bun__HTTPParser__createConstructor, "parser")
NAMED(getConnectionsListConstructor, "list")

static void offers_the_parser(void)
{
    give("binding", ProcessBindingHTTPParser__create(ctx));
    CHECK(holds("Object.getPrototypeOf(binding) === null"));
    JSAtom name = JS_GetClassName(rt, JS_GetClassID(lk_decode(js("binding"))));
    give("name", lk_own(ctx, JS_AtomToString(ctx, name)));
    JS_FreeAtom(ctx, name);
    CHECK(holds("name === 'ProcessBindingHTTPParser'"));
    CHECK(holds("JSON.stringify(binding) === '{\"methods\":\"some\",\"allMethods\":\"all\",\"HTTPParser\":\"parser\",\"ConnectionsList\":\"list\"}'"));
    CHECK(holds("Object.values(Object.getOwnPropertyDescriptors(binding)).every(d => d.writable && d.configurable)"));
    fails_to_define = true;
    CHECK(ProcessBindingHTTPParser__create(ctx) == LK_EMPTY && threw("RangeError"));
    fails_to_define = false;
}

RUN_TESTS(
    { "names methods", names_methods },
    { "names common strings", names_common_strings },
    { "names fetch enumerations", names_fetch_enumerations },
    { "keeps a string without a scope", keeps_a_string_without_a_scope },
    { "shares strings between realms", shares_strings_between_realms },
    { "reads a property", reads_a_property },
    { "reads a chunk in place", reads_a_chunk_in_place },
    { "refuses a chunk", refuses_a_chunk },
    { "reads header texts in place", reads_header_texts_in_place },
    { "refuses header texts", refuses_header_texts },
    { "copies accessors", copies_accessors },
    { "copies nothing", copies_nothing },
    { "offers the parser", offers_the_parser },
)
