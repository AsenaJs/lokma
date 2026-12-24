#include "harness.h"
#include "../glue/bun_object.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__FetchResponse_finalize(void *context)
{
}

static bool sql_is_missing;
static const char *main_value = "/entry.js";
static char main_given[64];

static int define_accessor(JSContext *context, JSValueConst object, const LkLazyProperty *property)
{
    JSAtom name = JS_NewAtom(context, property->name);
    JSValue getter = lk_new_host_function(context, "get", 0, property->accessor.get, false);
    JSValue setter = lk_new_host_function(context, "set", 1, property->accessor.set, false);
    int result = JS_DefinePropertyGetSet(context, object, name, getter, setter, property->flags & ~JS_PROP_WRITABLE);
    JS_FreeAtom(context, name);
    return result;
}

/// Stands in for unit vm: every property is made at once. What is made when is the test of that unit.
int lk_lazy_list_as_read(JSContext *context, JSValueConst object, const char *tag)
{
    return JS_DefinePropertyValue(context, object, JS_ATOM_Symbol_toStringTag, JS_NewString(context, tag), JS_PROP_CONFIGURABLE);
}

int lk_lazy_define(JSContext *context, JSValueConst object, const LkLazyProperty *properties, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        const LkLazyProperty *property = &properties[i];
        LkValue value = LK_EMPTY;
        switch (property->kind) {
        case LK_LAZY_VALUE:
            value = property->value(context);
            break;
        case LK_LAZY_VALUE_OF_HOLDER:
            value = property->value_of_holder(context, lk_peek(object));
            break;
        case LK_LAZY_FUNCTION:
            value = lk_own(context, lk_new_host_function(context, property->name, property->length, property->function, false));
            break;
        case LK_LAZY_ACCESSOR:
            if (define_accessor(context, object, property) < 0)
                return -1;
            continue;
        default:
            abort();
        }
        if (value == LK_EMPTY || JS_DefinePropertyValueStr(context, object, property->name, lk_dup(value), property->flags) < 0)
            return -1;
    }
    return 0;
}

static LkValue text(JSContext *context, const char *characters)
{
    return lk_own(context, JS_NewString(context, characters));
}

static LkValue object_from(JSContext *context, const char *name)
{
    JSValue object = JS_NewObject(context);
    JS_SetPropertyStr(context, object, "from", JS_NewString(context, name));
    return lk_own(context, object);
}

#define STAND_IN_VALUE(name)                  \
    LkValue name(JSContext *context)          \
    {                                         \
        return object_from(context, #name);   \
    }
BUN_OBJECT_GENERATED_VALUES(STAND_IN_VALUE)

#define STAND_IN_FUNCTION(name)                           \
    LkValue name(JSContext *context, LkCallFrame *frame)  \
    {                                                     \
        return text(context, #name);                      \
    }
BUN_OBJECT_GENERATED_FUNCTIONS(STAND_IN_FUNCTION)
BUN_OBJECT_GLUE_FUNCTIONS(STAND_IN_FUNCTION)

LkValue getWebViewConstructor(JSContext *context)
{
    static const char source[] = "(() => {"
                                 "  const made = function WebView() {};"
                                 "  made.prototype = { constructor: made, close() {}, [Symbol.dispose]() {},"
                                 "    [Symbol.toStringTag]: 'WebView' };"
                                 "  return made;"
                                 "})()";
    return lk_own(context, JS_Eval(context, source, sizeof(source) - 1, "web-view.js", JS_EVAL_TYPE_GLOBAL));
}

LkValue lk_module_graph_constructor(JSContext *context)
{
    return object_from(context, "moduleGraph");
}

LkValue lk_plugin_function(JSContext *context)
{
    return object_from(context, "plugin");
}

STAND_IN_FUNCTION(lk_profiler_heap_snapshot)

LkValue lk_jsonl_object(JSContext *context)
{
    return object_from(context, "jsonl");
}

#define STAND_IN_GETTER(name)                                                \
    LkValue LK_JS_CALL BunObject_lazyPropCb_##name(JSContext *context, LkValue object) \
    {                                                                        \
        return JS_IsObject(lk_decode(object)) ? text(context, "rust:" #name) : LK_EMPTY; \
    }
BUN_OBJECT_RUST_GETTERS(STAND_IN_GETTER)

LkValue BunObject__createBunStdin(JSContext *context)
{
    return text(context, "stdin");
}

LkValue BunObject__createBunStderr(JSContext *context)
{
    return text(context, "stderr");
}

LkValue BunObject__createBunStdout(JSContext *context)
{
    return text(context, "stdout");
}

LkValue LK_JS_CALL BunObject_getter_main(JSContext *context)
{
    return text(context, main_value);
}

bool LK_JS_CALL BunObject_setter_main(JSContext *context, LkValue value)
{
    const char *given = JS_ToCString(context, lk_decode(value));
    snprintf(main_given, sizeof(main_given), "%s", given ? given : "?");
    JS_FreeCString(context, given);
    return true;
}

uint64_t Bun__readOriginTimer(void *bun_vm)
{
    return bun_vm == (void *)0x1234567890ull ? 5000000000ull : 0;
}

LkValue Bun__Process__environment(JSContext *context)
{
    return object_from(context, "environment");
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    if (!strcmp(name, "createBunShellTemplateFunction"))
        return js("globalThis.shellFactory ||= function (interpreter, parser) {"
                  "  if (globalThis.shellResult !== undefined) return globalThis.shellResult;"
                  "  class ShellError extends Error {}"
                  "  const shell = function BunShell(strings) {};"
                  "  shell.interpreter = interpreter; shell.parser = parser;"
                  "  Object.defineProperties(shell, { ShellError: { value: ShellError, enumerable: true } });"
                  "  return shell;"
                  "}");
    if (!strcmp(name, "peek"))
        return js("globalThis.peekFunction ||= function peek(value) { return value; }");
    if (!strcmp(name, "peekStatus"))
        return js("globalThis.peekStatusFunction ||= function peekStatus(value) { return 'fulfilled'; }");
    JS_ThrowInternalError(context, "there is no built-in function %s", name);
    return LK_EMPTY;
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    return !sql_is_missing && length == 7 && !memcmp(name, "bun:sql", 7) ? 3 : -1;
}

LkValue lk_builtin_module(JSContext *context, uint32_t id)
{
    return js("globalThis.sqlModule ||= { default: function sql(a, b) {}, SQL: function SQL() {} }");
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

static void install(void)
{
    LkValue bun = createBunObject(ctx);
    CHECK(bun != LK_EMPTY);
    give("Bun", bun);
}

/// The table of src/jsc/bindings/BunObject.cpp as Bun shows it (`e`numerable, `c`onfigurable, `w`ritable), without
/// what no unit provides: ModuleGraph.
static void test_properties_order_and_attributes(void)
{
    install();
    CHECK(holds("Reflect.ownKeys(Bun).map(k => {"
                "  const d = Object.getOwnPropertyDescriptor(Bun, k);"
                "  return String(k) + ' ' + (d.enumerable ? 'e' : '-') + (d.configurable ? 'c' : '-') + (d.writable ? 'w' : '-');"
                "}).join(', ') === ["
                "'$ e-w', 'Archive e-w', 'ArrayBufferSink e-w', 'Cookie e--', 'CookieMap e--', 'CryptoHasher e-w', 'FFI e-w',"
                "'FetchSession e-w', 'FileSystemRouter e-w', 'Glob e-w', 'Image e-w', 'MD4 e-w', 'MD5 e-w', 'ModuleGraph e--', 'SHA1 e-w',"
                "'SHA224 e-w', 'SHA256 e-w', 'SHA384 e-w', 'SHA512 e-w', 'SHA512_256 e-w', 'JSONC e-w', 'JSON5 e-w', 'JSONL e--',"
                "'markdown e-w', 'TOML e-w', 'XML e-w', 'YAML e-w', 'Transpiler e-w', 'embeddedFiles e-w', 'S3Client e-w',"
                "'s3 e-w', 'CSRF e-w', 'allocUnsafe e-w', 'argv e-w', 'build e-w', 'concatArrayBuffers e-w', 'connect e-w',"
                "'cron e-w', 'cwd --w', 'color e-w', 'deepEquals e-w', 'deepMatch e-w', 'deflateSync e-w', 'diff e-w', 'dns e--', 'enableANSIColors e-w',"
                "'env e--', 'escapeHTML e-w', 'fetch e--', 'file e-w', 'fileURLToPath e-w', 'gc e-w', 'generateHeapSnapshot e-w', 'gunzipSync e-w',"
                "'gzipSync e-w', 'hash e-w', 'indexOfLine e-w', 'inflateSync e-w', 'inspect e-w', 'isMainThread e--',"
                "'isStandaloneExecutable e--', 'jest --w', 'listen e-w', 'udpSocket e-w', 'main e--', 'mmap e-w',"
                "'nanoseconds e-w', 'openInEditor e-w', 'origin ---', 'version_with_sha ---', 'password e-w',"
                "'pathToFileURL e-w', 'peek e-w', 'plugin e--', 'randomUUIDv7 e-w', 'randomUUIDv5 e-w',"
                "'readableStreamToArray e-w', 'readableStreamToArrayBuffer e-w', 'readableStreamToBytes e-w',"
                "'readableStreamToBlob e-w', 'readableStreamToFormData e-w', 'readableStreamToJSON e-w',"
                "'readableStreamToText e-w', 'registerMacro --w', 'resolve e-w',"
                "'resolveSync e-w', 'revision e--', 'semver e--', 'sql e-w', 'postgres e-w', 'SQL e-w', 'serve e-w', 'sha e-w',"
                "'shrink e-w', 'sliceAnsi e-w', 'sleep e-w', 'sleepSync e-w', 'spawn e-w', 'spawnSync e-w', 'stderr e-w',"
                "'stdin e-w', 'stdout e-w', 'stringWidth e-w', 'stripANSI e-w', 'wrapAnsi e-w', 'Terminal e-w', 'unsafe e-w',"
                "'version e--', 'WebView e--', 'which e-w', 'RedisClient e-w', 'redis e-w', 'secrets e-w', 'write e-w', 'zstdCompressSync e-w',"
                "'zstdDecompressSync e-w', 'zstdCompress e-w', 'zstdDecompress e-w', 'Symbol(Symbol.toStringTag) -c-'"
                "].join(', ')"));
    CHECK(holds("Object.prototype.toString.call(Bun) === '[object Bun]' && Object.getPrototypeOf(Bun) === Object.prototype"));
}

static void test_web_view_prototype_is_as_in_bun(void)
{
    install();
    CHECK(holds("Reflect.ownKeys(Bun.WebView.prototype).map(String).join() === 'close,constructor,"
                "Symbol(Symbol.toStringTag),Symbol(Symbol.dispose),Symbol(Symbol.asyncDispose)'"));
    CHECK(holds("Bun.WebView.prototype[Symbol.dispose] === Bun.WebView.prototype[Symbol.asyncDispose]"));
    CHECK(holds("[Symbol.dispose, Symbol.asyncDispose].every(key => {"
                "  const d = Object.getOwnPropertyDescriptor(Bun.WebView.prototype, key);"
                "  return !d.writable && !d.enumerable && d.configurable && typeof d.value === 'function';"
                "})"));
}

static void test_every_property_leads_to_its_function(void)
{
    install();
    CHECK(holds("Object.entries({"
                "  Archive: 'getArchiveConstructor', ArrayBufferSink: 'getArrayBufferSinkConstructor',"
                "  Cookie: 'getCookieConstructor', CookieMap: 'getCookieMapConstructor',"
                "  CryptoHasher: 'getCryptoHasherConstructor', FetchSession: 'getFetchSessionConstructor',"
                "  FileSystemRouter: 'getFileSystemRouterConstructor', Glob: 'getGlobConstructor',"
                "  Image: 'getImageConstructor', MD4: 'getMD4Constructor', MD5: 'getMD5Constructor',"
                "  SHA1: 'getSHA1Constructor', SHA224: 'getSHA224Constructor',"
                "  SHA256: 'getSHA256Constructor', SHA384: 'getSHA384Constructor',"
                "  SHA512: 'getSHA512Constructor', SHA512_256: 'getSHA512_256Constructor',"
                "  JSONC: 'JSONCObject_createJSONC', JSON5: 'JSON5Object_createJSON5', markdown: 'MarkdownObject_createMarkdown',"
                "  TOML: 'TOMLObject_createTOML', XML: 'XMLObject_createXML', YAML: 'YAMLObject_createYAML',"
                "  Transpiler: 'getTranspilerConstructor', S3Client: 'getS3ClientConstructor',"
                "  CSRF: 'CsrfJsc_createCSRF', diff: 'DiffObject_createDiff', hash: 'HashObject_createHash',"
                "  password: 'PasswordObject_createPassword', semver: 'SemverObject_createSemver',"
                "  Terminal: 'getTerminalConstructor', unsafe: 'UnsafeObject_createUnsafe',"
                "  RedisClient: 'getRedisClientConstructor', secrets: 'Secrets_createSecrets',"
                "}).every(([key, name]) => Bun[key].from === (name.startsWith('get') ? name : 'bindgen_' + name))"));
    CHECK(holds("Object.entries({"
                "  allocUnsafe: 'BunObject_jsAllocUnsafe', build: 'JSBundler_jsBuild', connect: 'Listener_jsConnect',"
                "  color: 'ColorJs_jsColor', deflateSync: 'BunObject_jsDeflateSync', escapeHTML: 'TextObject_jsEscapeHTML',"
                "  file: 'Blob_jsFile', fileURLToPath: 'DOMURL_jsFileURLToPath', gc: 'BunObject_jsGc',"
                "  gunzipSync: 'BunObject_jsGunzipSync', gzipSync: 'BunObject_jsGzipSync', indexOfLine: 'BunObject_jsIndexOfLine',"
                "  inflateSync: 'BunObject_jsInflateSync', jest: 'Jest_jsJest', listen: 'Listener_jsListen',"
                "  udpSocket: 'UdpSocket_jsUdpSocket', mmap: 'BunObject_jsMmap', openInEditor: 'BunObject_jsOpenInEditor',"
                "  pathToFileURL: 'DOMURL_jsPathToFileURL', randomUUIDv7: 'Crypto_jsRandomUUIDv7',"
                "  randomUUIDv5: 'Crypto_jsRandomUUIDv5', registerMacro: 'BunObjectInternals_jsRegisterMacro',"
                "  resolve: 'BunObject_jsResolve', resolveSync: 'BunObject_jsResolveSync', serve: 'BunObject_jsServe',"
                "  sha: 'CryptoHasher_jsSha', shrink: 'BunObject_jsShrink', sliceAnsi: 'TextObject_jsSliceAnsi',"
                "  sleep: 'BunObject_jsSleep', sleepSync: 'BunObject_jsSleepSync', spawn: 'JsBunSpawnBindings_jsSpawn',"
                "  spawnSync: 'JsBunSpawnBindings_jsSpawnSync', stringWidth: 'TextObject_jsStringWidth',"
                "  stripANSI: 'TextObject_jsStripANSI', wrapAnsi: 'TextObject_jsWrapAnsi', which: 'BunObject_jsWhich',"
                "  write: 'Blob_jsWrite', zstdCompressSync: 'BunObject_jsZstdCompressSync',"
                "  zstdDecompressSync: 'BunObject_jsZstdDecompressSync', zstdCompress: 'BunObject_jsZstdCompress',"
                "  zstdDecompress: 'BunObject_jsZstdDecompress',"
                "}).every(([key, name]) => Bun[key]() === 'bindgen_' + name)"));
    CHECK(holds("Object.entries({ FFI: 'FFI', argv: 'argv', cron: 'cron', cwd: 'cwd', embeddedFiles: 'embeddedFiles',"
                "  enableANSIColors: 'enableANSIColors', inspect: 'inspect', isMainThread: 'isMainThread',"
                "  isStandaloneExecutable: 'isStandaloneExecutable', origin: 'origin', revision: 'revision', s3: 's3',"
                "  redis: 'valkey', version: 'version', version_with_sha: 'version_with_sha',"
                "}).every(([key, name]) => Bun[key] === 'rust:' + name)"));
    CHECK(holds("Bun.deepEquals() === 'functionBunDeepEquals' && Bun.deepMatch() === 'functionBunDeepMatch'"));
    CHECK(holds("['Array', 'ArrayBuffer', 'Bytes', 'Blob', 'FormData', 'JSON', 'Text'].every(kind =>"
                "  Bun['readableStreamTo' + kind]() === 'jsFunctionReadableStreamTo' + kind)"));
    CHECK(holds("Bun.plugin.from === 'plugin' && Bun.ModuleGraph.from === 'moduleGraph'"));
    CHECK(holds("Bun.stdin === 'stdin' && Bun.stdout === 'stdout' && Bun.stderr === 'stderr'"));
    CHECK(holds("Bun.env.from === 'environment'"));
}

static void test_names_and_lengths(void)
{
    install();
    CHECK(holds("Object.entries({ allocUnsafe: 1, build: 1, concatArrayBuffers: 3, connect: 1, color: 2, deepEquals: 2, deepMatch: 2,"
                "  deflateSync: 1, readableStreamToArray: 1, readableStreamToArrayBuffer: 1, readableStreamToBytes: 1,"
                "  readableStreamToBlob: 1, readableStreamToFormData: 1, readableStreamToJSON: 1, readableStreamToText: 1,"
                "  escapeHTML: 2, file: 1, fileURLToPath: 1, gc: 1, gunzipSync: 1, gzipSync: 1, indexOfLine: 1,"
                "  inflateSync: 1, jest: 1, listen: 1, udpSocket: 1, mmap: 1, nanoseconds: 0, openInEditor: 1,"
                "  pathToFileURL: 1, randomUUIDv7: 2, randomUUIDv5: 3, registerMacro: 1, resolve: 1, resolveSync: 1,"
                "  serve: 1, sha: 1, shrink: 0, sliceAnsi: 5, sleep: 1, sleepSync: 1, spawn: 1, spawnSync: 1,"
                "  stringWidth: 2, stripANSI: 1, wrapAnsi: 3, which: 1, write: 1, zstdCompressSync: 1,"
                "  zstdDecompressSync: 1, zstdCompress: 1, zstdDecompress: 1, fetch: 1,"
                "}).every(([key, length]) => Bun[key].name === key && Bun[key].length === length)"));
}

static void test_dns_and_fetch(void)
{
    install();
    CHECK(holds("Reflect.ownKeys(Bun.dns).join() === 'lookup,resolve,resolveSrv,resolveTlsa,resolveTxt,resolveSoa,resolveNaptr,"
                "resolveMx,resolveCaa,resolveNs,resolvePtr,resolveCname,resolveAny,getServers,setServers,reverse,lookupService,"
                "prefetch,getCacheStats,ADDRCONFIG,ALL,V4MAPPED'"));
    CHECK(holds("Reflect.ownKeys(Bun.dns).every(key => {"
                "  const d = Object.getOwnPropertyDescriptor(Bun.dns, key);"
                "  return d.enumerable && d.writable && !d.configurable;"
                "})"));
    CHECK(holds("Bun.dns.lookup() === 'bindgen_Dns_jsLookup' && Bun.dns.resolve() === 'bindgen_DnsInternals_jsGlobalResolve'"));
    CHECK(holds("Object.entries({ Srv: 'Srv', Tlsa: 'Tlsa', Txt: 'Txt', Soa: 'Soa', Naptr: 'Naptr', Mx: 'Mx', Caa: 'Caa',"
                "  Ns: 'Ns', Ptr: 'Ptr', Cname: 'Cname', Any: 'Any' }).every(([key, name]) =>"
                "    Bun.dns['resolve' + key]() === 'bindgen_DnsInternals_jsGlobalResolve' + name)"));
    CHECK(holds("Bun.dns.getServers() === 'bindgen_DnsInternals_jsGetGlobalServers'"
                " && Bun.dns.setServers() === 'bindgen_DnsInternals_jsSetGlobalServers'"
                " && Bun.dns.reverse() === 'bindgen_DnsInternals_jsGlobalReverse'"
                " && Bun.dns.lookupService() === 'bindgen_DnsInternals_jsGlobalLookupService'"
                " && Bun.dns.prefetch() === 'bindgen_Dns_jsPrefetch' && Bun.dns.prefetch.length === 1"
                " && Bun.dns.getCacheStats() === 'bindgen_Dns_jsGetCacheStats' && Bun.dns.getCacheStats.length === 0"));
    CHECK(holds("typeof Bun.dns.ADDRCONFIG === 'number' && typeof Bun.dns.ALL === 'number' && typeof Bun.dns.V4MAPPED === 'number'"));

    CHECK(holds("Bun.fetch() === 'bindgen_Fetch_jsFetch' && Bun.fetch.preconnect() === 'bindgen_Fetch_jsPreconnect'"));
    CHECK(holds("Reflect.ownKeys(Bun.fetch).sort().join() === 'length,name,preconnect'"));
    CHECK(holds("(d => d.enumerable && !d.writable && !d.configurable)(Object.getOwnPropertyDescriptor(Bun.fetch, 'preconnect'))"));
    LkValue other = constructBunFetchObject(ctx);
    give("other", other);
    CHECK(holds("other !== Bun.fetch && other.name === 'fetch'"));
}

static void test_shell(void)
{
    install();
    CHECK(holds("Bun.$.name === 'BunShell' && Bun.$.interpreter() === 'bindgen_Interpreter_jsCreateShellInterpreter'"));
    CHECK(holds("Bun.$.interpreter.name === 'createShellInterpreter' && Bun.$.interpreter.length === 1"));
    CHECK(holds("Bun.$.parser() === 'bindgen_ParsedShellScript_jsCreateParsedShellScript' && Bun.$.parser.length === 2"));
    CHECK(holds("Bun.$.braces() === 'bindgen_BunObject_jsBraces' && Bun.$.escape() === 'bindgen_BunObject_jsShellEscape'"));
    CHECK(holds("['braces', 'escape', 'ShellError'].every(key => (d => d.enumerable && !d.writable && !d.configurable)("
                "Object.getOwnPropertyDescriptor(Bun.$, key)))"));
    js("globalThis.shellResult = 1");
    CHECK(bun_object_shell(ctx) == LK_EMPTY && threw("TypeError"));
    js("globalThis.shellResult = {}");
    CHECK(bun_object_shell(ctx) == LK_EMPTY && threw("TypeError"));
    js("delete globalThis.shellResult");
}

static void test_peek_sql_and_main(void)
{
    install();
    CHECK(holds("Bun.peek(1) === 1 && Bun.peek.name === '' && Bun.peek.status.name === '' && Bun.peek.status() === 'fulfilled'"));
    CHECK(holds("(d => d.enumerable && !d.writable && !d.configurable)(Object.getOwnPropertyDescriptor(Bun.peek, 'status'))"));
    CHECK(holds("Bun.sql === Bun.postgres && Bun.sql === sqlModule.default && Bun.SQL === sqlModule.SQL"));
    sql_is_missing = true;
    CHECK(bun_object_sql(ctx) == LK_EMPTY && threw("Error"));
    CHECK(bun_object_sql_constructor(ctx) == LK_EMPTY && threw("Error"));
    sql_is_missing = false;

    CHECK(holds("Bun.main === '/entry.js'"));
    CHECK(holds("(d => d.get.call() === '/entry.js' && typeof d.set === 'function')(Object.getOwnPropertyDescriptor(Bun, 'main'))"));
    js("Bun.main = '/other.js'");
    CHECK(!strcmp(main_given, "/other.js"));
    js("Object.create(Bun).main = '/child.js'");
    CHECK(!strcmp(main_given, "/child.js"));
}

static void test_nanoseconds(void)
{
    install();
    CHECK(holds("Bun.nanoseconds() === 5000000000"));
}

static void test_concat_array_buffers(void)
{
    install();
    js("var c = Bun.concatArrayBuffers, a = new Uint8Array([1, 2, 3]), b = new Uint8Array([4, 5]).buffer;"
       "var of = r => r.constructor.name + ' ' + [...new Uint8Array(r.buffer ?? r, r.byteOffset ?? 0, r.byteLength)];"
       "var failure = f => { try { f(); } catch (e) { return e.constructor.name + ' ' + (e.code ?? '-') + ' ' + e.message; } };");
    CHECK(holds("of(c([a, b])) === 'ArrayBuffer 1,2,3,4,5'"));
    CHECK(holds("of(c([a, b], Infinity, true)) === 'Uint8Array 1,2,3,4,5'"));
    CHECK(holds("of(c([a, b], 4)) === 'ArrayBuffer 1,2,3,4'"));
    CHECK(holds("of(c([a, b], 0, true)) === 'Uint8Array '"));
    CHECK(holds("of(c([a, b], 2 ** 32 + 1)) === 'ArrayBuffer 1'"));
    CHECK(holds("of(c([a, b], 2.9)) === 'ArrayBuffer 1,2'"));
    CHECK(holds("of(c([a, b], -0)) === 'ArrayBuffer '"));
    CHECK(holds("of(c([a, b], '1')) === 'ArrayBuffer 1,2,3,4,5'"));
    CHECK(holds("of(c([a], undefined, 1)) === 'Uint8Array 1,2,3'"));
    CHECK(holds("of(c(undefined, 1, true)) === 'ArrayBuffer ' && of(c(null)) === 'ArrayBuffer ' && of(c([])) === 'ArrayBuffer '"));
    CHECK(holds("of(c([], 1, true)) === 'Uint8Array '"));
    CHECK(holds("of(c(new (class X extends Array {})(1).fill(a))) === 'ArrayBuffer 1,2,3'"));
    CHECK(holds("of(c([new DataView(b, 1), new Uint16Array([0x0201])])) === 'ArrayBuffer 5,1,2'"));
    CHECK(holds("of(c([new SharedArrayBuffer(2), a])) === 'ArrayBuffer 0,0,1,2,3'"));
    CHECK(holds("var resizable = new ArrayBuffer(4, { maxByteLength: 8 }), fixed = new Uint8Array(resizable, 0, 4);"
                "var tracking = new Uint8Array(resizable), view = new DataView(resizable, 1);"
                "resizable.resize(2), of(c([fixed, a])) === 'ArrayBuffer 1,2,3' && c([tracking]).byteLength === 2"
                " && c([view]).byteLength === 1 && (resizable.resize(0), c([view, tracking]).byteLength === 0)"));
    CHECK(holds("var made = c([a]); new Uint8Array(made)[0] = 9; a[0] === 1"));

    CHECK(holds("var list = 'TypeError - Bun.concatArrayBuffers() expects an array of ArrayBuffers and typed arrays';"
                "failure(() => c()) === list && failure(() => c({ length: 0 })) === list"
                " && failure(() => c(new Proxy([], {}))) === list && failure(() => c(1)) === list"));
    CHECK(holds("var range = 'RangeError - Bun.concatArrayBuffers() expects maxLength to be a number >= 0';"
                "failure(() => c([a], -1)) === range && failure(() => c([a], NaN)) === range && failure(() => c(1, -1)) === range"));
    CHECK(holds("var element = 'TypeError - Expected an ArrayBuffer or a typed array';"
                "failure(() => c([a, 1])) === element && failure(() => c([a, , a])) === element"
                " && failure(() => c([new Proxy(a, {})])) === element"));
    CHECK(holds("var gone = new ArrayBuffer(2), seen = new Uint8Array(gone); gone.transfer();"
                "var detached = 'Error ERR_INVALID_STATE Invalid state: Cannot validate on a detached buffer';"
                "failure(() => c([gone])) === detached && failure(() => c([seen])) === detached"
                " && failure(() => c([new DataView(b.slice(0)), gone, 1])) === detached"
                " && failure(() => c([1, gone])) === element"));
    CHECK(holds("var held = new ArrayBuffer(4);"
                "failure(() => c(Object.defineProperty([new Uint8Array(held), 0], 1,"
                "  { get() { held.transfer(); return a; } }))) === detached"));
    CHECK(holds("failure(() => c(Object.defineProperty([a, 0], 1, { get() { throw new SyntaxError('from the getter'); } })))"
                " === 'SyntaxError - from the getter'"));
    CHECK(holds("var shrunk = [0, b];"
                "Object.defineProperty(shrunk, 0, { get() { shrunk.length = 1; return b; } });"
                "failure(() => c(shrunk)) === element"));
    CHECK(holds("var grown = [0, new Uint8Array([2, 3])];"
                "Object.defineProperty(grown, 0, { get() { grown.push(new Uint8Array([4])); return new Uint8Array([1]); } });"
                "of(c(grown)) === 'ArrayBuffer 1,2,3'"));
    CHECK(holds("var huge = []; huge.length = 2 ** 31; failure(() => c(huge)) === 'RangeError - Out of memory'"));
}

static void test_has_property_value(void)
{
    LkValue object = js("({ own: 1, __proto__: { inherited: 2 }, get thrown() { throw 1; } })");
    CHECK(JSC__JSValue__hasPropertyValue(object, ctx, text(ctx, "own")));
    CHECK(JSC__JSValue__hasPropertyValue(object, ctx, text(ctx, "inherited")));
    CHECK(JSC__JSValue__hasPropertyValue(object, ctx, text(ctx, "thrown")));
    CHECK(!JSC__JSValue__hasPropertyValue(object, ctx, text(ctx, "absent")));
    CHECK(!JSC__JSValue__hasPropertyValue(object, ctx, text(ctx, "ａ")));
    LkValue proxy = js("new Proxy({}, { has() { throw new SyntaxError('has'); } })");
    CHECK(!JSC__JSValue__hasPropertyValue(proxy, ctx, text(ctx, "own")));
    CHECK(threw("SyntaxError"));
    LkValue bad_key = js("({ toString() { throw new RangeError('key'); } })");
    CHECK(!JSC__JSValue__hasPropertyValue(object, ctx, bad_key));
    CHECK(threw("RangeError"));
}

RUN_TESTS(
    { "properties, their order and attributes", test_properties_order_and_attributes },
    { "the prototype of WebView is as in Bun", test_web_view_prototype_is_as_in_bun },
    { "every property leads to its function", test_every_property_leads_to_its_function },
    { "names and lengths", test_names_and_lengths },
    { "dns and fetch", test_dns_and_fetch },
    { "shell", test_shell },
    { "peek, sql and main", test_peek_sql_and_main },
    { "nanoseconds", test_nanoseconds },
    { "concatArrayBuffers", test_concat_array_buffers },
    { "has a property", test_has_property_value }, )
