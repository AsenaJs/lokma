#include "harness.h"
#include "../glue/node_buffer_module.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

JSValue lk_error_with_code(JSContext *realm, const char *code, const char *message)
{
    JSValue error = JS_MakeError2(realm, JS_TYPE_ERROR, true, message);
    JS_SetPropertyStr(realm, error, "code", JS_NewString(realm, code));
    return error;
}

LkValue jsFunctionMakeErrorWithCode(JSContext *realm, LkCallFrame *frame)
{
    give("parts", lk_own(realm, js_create_array(realm, 0, NULL)));
    for (uint32_t i = 1; i < frame->argc; i++) {
        give("part", frame->argv[i]);
        js("parts.push(part)");
    }
    give("code", frame->argv[0]);
    return js("Object.assign(new TypeError(), { parts, number: code })");
}

bool simdutf__validate_ascii(const uint8_t *bytes, size_t length)
{
    for (size_t i = 0; i < length; i++)
        if (bytes[i] > 0x7f)
            return false;
    return true;
}

bool simdutf__validate_utf8(const uint8_t *bytes, size_t length)
{
    for (size_t at = 0; at < length;) {
        const uint8_t *next;
        uint32_t point = utf8_decode_len(bytes + at, length - at, &next);
        if (point == 0xfffd && !(length - at >= 3 && !memcmp(bytes + at, "\xef\xbf\xbd", 3)))
            return false;
        at = next - bytes;
    }
    return true;
}

static bool making_fails;
static double inspect_max = 50;

static LkValue named(const char *source)
{
    return making_fails ? lk_own(ctx, JS_ThrowTypeError(ctx, "no")) : js(source);
}

LkValue lk_node_buffer_constructor(JSContext *realm)
{
    return named("Buffer");
}

LkValue JSBuffer__prototype(JSContext *realm)
{
    return named("Buffer.prototype");
}

LkValue getBlobConstructor(JSContext *realm)
{
    return named("Blob");
}

JSValue lk_realm_object(JSContext *realm, LkRealmObject object)
{
    CHECK(object == LK_REALM_FILE);
    return lk_dup(named("File"));
}

double JSBuffer__inspectMaxBytes(JSContext *realm)
{
    return inspect_max;
}

void lk_node_buffer_set_inspect_max_bytes(JSContext *realm, double max)
{
    inspect_max = max;
}

LkValue constructSlowBuffer(JSContext *realm, LkCallFrame *frame)
{
    return js("'slow'");
}

LkValue bindgen_ObjectURLRegistry_jsResolveObjectURL(JSContext *realm, LkCallFrame *frame)
{
    return js("'resolved'");
}

LkValue JSBuffer__bufferUninitialized(JSContext *realm, size_t length, uint8_t **bytes)
{
    uint8_t *zeros = calloc(length + 1, 1);
    JSValue array = JS_NewUint8ArrayCopy(realm, zeros, length);
    free(zeros);
    size_t size;
    if (bytes)
        *bytes = JS_GetUint8Array(realm, &size, array);
    return lk_own(realm, array);
}

static void install(void)
{
    js("globalThis.Buffer = class Buffer {}; globalThis.Blob = class Blob {}; globalThis.File = class File {}; globalThis.atob = () => 1; globalThis.btoa = () => 2;"
       "globalThis.hex = bytes => Array.from(bytes, byte => byte.toString(16).padStart(2, '0')).join('');"
       "globalThis.caught = f => { try { f() } catch (error) { return error } }");
    give("buffer", lk_native_module_NodeBuffer(ctx));
}

static void has_the_exports_of_bun(void)
{
    install();
    CHECK(holds("Object.keys(buffer).join() === 'Buffer,SlowBuffer,Blob,File,INSPECT_MAX_BYTES,kMaxLength,kStringMaxLength,constants,atob,btoa,transcode,resolveObjectURL,isAscii,isUtf8'"));
    CHECK(holds("buffer.Buffer === Buffer && buffer.Blob === Blob && buffer.File === File && buffer.atob === atob && buffer.btoa === btoa"));
    CHECK(holds("['SlowBuffer', 'transcode', 'resolveObjectURL', 'isAscii', 'isUtf8'].map(name => buffer[name].name + buffer[name].length).join() === 'SlowBuffer0,transcode3,resolveObjectURL1,isAscii1,isUtf81'"));
    CHECK(holds("const { value, writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(buffer.SlowBuffer, 'prototype'); value === Buffer.prototype && !writable && !enumerable && !configurable"));
    CHECK(holds("buffer.SlowBuffer(1) === 'slow' && buffer.resolveObjectURL() === 'resolved'"));
    CHECK(holds("buffer.kMaxLength === 2 ** 31 - 1 && buffer.kStringMaxLength === 2 ** 30 - 1 && JSON.stringify(buffer.constants) === '{\"MAX_LENGTH\":2147483647,\"MAX_STRING_LENGTH\":1073741823}'"));
    CHECK(holds("new ArrayBuffer(8).byteLength === 8 && caught(() => new ArrayBuffer(buffer.kMaxLength + 1)) instanceof RangeError"));
    CHECK(holds("caught(() => 'x'.repeat(buffer.kStringMaxLength + 1)) instanceof Error"));
    give("validate", lk_native_module_UTF8Validate(ctx));
    CHECK(holds("validate.name === 'utf8Validate' && validate.length === 1 && validate(new Uint8Array([0xc3, 0xa9])) && !validate(new Uint8Array([0xc3]))"));
    making_fails = true;
    CHECK(lk_native_module_NodeBuffer(ctx) == LK_EMPTY);
    CHECK(threw("TypeError"));
    making_fails = false;
}

static void sets_how_much_inspect_shows(void)
{
    CHECK(holds("(({ get, set, enumerable, configurable }) => get.name === 'get INSPECT_MAX_BYTES' && set.name === 'set INSPECT_MAX_BYTES' && set.length === 1 && enumerable && !configurable)(Object.getOwnPropertyDescriptor(buffer, 'INSPECT_MAX_BYTES'))"));
    CHECK(holds("buffer.INSPECT_MAX_BYTES === 50 && (buffer.INSPECT_MAX_BYTES = 7.5, buffer.INSPECT_MAX_BYTES === 7.5) && (buffer.INSPECT_MAX_BYTES = Infinity, buffer.INSPECT_MAX_BYTES === Infinity)"));
    give("wrong_type", lk_peek(js_int32(LK_ERR_INVALID_ARG_TYPE)));
    give("out_of_range", lk_peek(js_int32(LK_ERR_OUT_OF_RANGE)));
    CHECK(holds("['x', undefined].every(value => { const { number, parts } = caught(() => { buffer.INSPECT_MAX_BYTES = value }); return number === wrong_type && parts[0] === 'INSPECT_MAX_BYTES' && parts[1] === 'number' && parts[2] === value })"));
    CHECK(holds("[-1, NaN].every(value => { const { number, parts } = caught(() => { buffer.INSPECT_MAX_BYTES = value }); return number === out_of_range && parts[1] === '>= 0' && Object.is(parts[2], value) })"));
    CHECK(inspect_max == INFINITY);
}

static void validates_bytes(void)
{
    CHECK(holds("buffer.isAscii(new Uint8Array([97])) && !buffer.isAscii(new Uint8Array([233])) && buffer.isUtf8(new Uint8Array([0xc3, 0xa9])) && !buffer.isUtf8(new Uint8Array([233]))"));
    CHECK(holds("[new Uint8Array, new ArrayBuffer(4), new ArrayBuffer(0), new SharedArrayBuffer(2), new DataView(new ArrayBuffer(4), 1)].every(bytes => buffer.isAscii(bytes) && buffer.isUtf8(bytes))"));
    CHECK(holds("globalThis.bytes = new Uint8Array([233, 97, 98, 233]); buffer.isAscii(new DataView(bytes.buffer, 1, 2)) && buffer.isAscii(bytes.subarray(1, 3)) && !buffer.isAscii(new DataView(bytes.buffer, 1)) && !buffer.isAscii(bytes.buffer) && !buffer.isAscii(new Uint16Array(bytes.buffer, 2))"));
    CHECK(holds("globalThis.long = new ArrayBuffer(8, { maxByteLength: 16 }); globalThis.views = [new DataView(long, 4, 4), new Uint8Array(long, 4, 4), new DataView(long, 4), new Uint8Array(long, 4)]; new Uint8Array(long).fill(233); views.every(view => !buffer.isUtf8(view))"));
    CHECK(holds("long.resize(2); views.every(view => buffer.isUtf8(view)) && !buffer.isUtf8(long)"));
    CHECK(holds("globalThis.tracked = new ArrayBuffer(8, { maxByteLength: 16 }); globalThis.follows = new Uint8Array(tracked); follows.fill(97); tracked.resize(12); follows.fill(233, 8); !buffer.isAscii(follows) && !buffer.isUtf8(follows) && buffer.transcode(follows, 'latin1', 'utf8').length === 16"));
    CHECK(holds("tracked.resize(4); buffer.transcode(follows, 'latin1', 'utf8').length === 4 && buffer.isUtf8(follows) && buffer.isAscii(follows)"));
    CHECK(holds("globalThis.wide = new ArrayBuffer(4, { maxByteLength: 16 }); globalThis.units = new Uint16Array(wide); wide.resize(8); new Uint8Array(wide).fill(97); new Uint8Array(wide).fill(233, 6); !buffer.isAscii(units) && !buffer.isUtf8(units)"));
    CHECK(holds("wide.resize(2); buffer.isAscii(units) && buffer.isUtf8(units)"));
    CHECK(holds("[5, undefined, {}].every(value => { const error = caught(() => buffer.isUtf8(value)); return error.code === 'ERR_INVALID_ARG_TYPE' && error.message === 'First argument must be an ArrayBufferView' })"));
    give("invalid_state", lk_peek(js_int32(LK_ERR_INVALID_STATE)));
    CHECK(holds("globalThis.gone = new Uint8Array(4); globalThis.goneBuffer = gone.buffer; goneBuffer.transfer(); caught(() => buffer.isUtf8(gone)).message === 'ArrayBufferView is detached'"));
    CHECK(holds("[() => buffer.isAscii(gone), () => buffer.isAscii(goneBuffer), () => buffer.isUtf8(goneBuffer)].every(f => { const { number, parts } = caught(f); return number === invalid_state && parts[0] === 'Cannot validate on a detached buffer' })"));
}

/// What Bun on JavaScriptCore gives from and to ascii, latin1, utf8 and ucs2, in this order. `!`: U_INVALID_CHAR_FOUND.
static const char *const transcoded[][2] = {
    { "61e9ff", "613f3f 613f3f 61efbfbdefbfbd 6100e900ff00 613f3f 61e9ff 61c3a9c3bf 6100e900ff00 613f3f 613f3f 61efbfbdefbfbd ! 3f 3f eea5a1 61e9fdff" },
    { "61c3a9f09f9880e282ac", "613f3f3f3f3f3f3f3f3f 613f3f3f3f3f3f3f3f3f 61efbfbdefbfbdefbfbdefbfbdefbfbdefbfbdefbfbdefbfbdefbfbd 6100c300a900f0009f0098008000e2008200ac00 613f3f3f3f3f3f3f3f3f 61c3a9f09f9880e282ac 61c383c2a9c3b0c29fc298c280c3a2c282c2ac 6100c300a900f0009f0098008000e2008200ac00 613f3f3f 61e93f3f 61c3a9f09f9880e282ac 6100e9003dd800deac20 3f3f3f3f3f 3f3f3f3f3f ec8da1ef82a9e9a29fee8a80eab282 61c3a9f09f9880e282ac" },
    { "61ffe282", "613f3f3f 613f3f3f 61efbfbdefbfbdefbfbd 6100ff00e2008200 613f3f3f 61ffe282 61c3bfc3a2c282 6100ff00e2008200 613f3f 613f3f 61efbfbdefbfbd ! 3f3f 3f3f efbda1e88ba2 61ffe282" },
    { "61003dd800deac20e900", "61003d3f003f3f203f00 61003d3f003f3f203f00 61003defbfbd00efbfbdefbfbd20efbfbd00 610000003d00d8000000de00ac002000e9000000 61003d3f003f3f203f00 61003dd800deac20e900 61003dc39800c39ec2ac20c3a900 610000003d00d8000000de00ac002000e9000000 61003d3f003f203f00 61003d3f003f203f00 61003defbfbd00deac20efbfbd00 ! 613f3f3f 613f3fe9 61f09f9880e282acc3a9 61003dd800deac20e900" },
    { "3dd86100", "3d3f6100 3d3f6100 3defbfbd6100 3d00d80061000000 3d3f6100 3dd86100 3dc3986100 3d00d80061000000 3d3f6100 3d3f6100 3defbfbd6100 ! 3f61 3f61 ! fdff6100" },
    { "610062", "610062 610062 610062 610000006200 610062 610062 610062 610000006200 610062 610062 610062 610000006200 61 61 61 6100fdff" },
    { "61", "61 61 61 6100 61 61 61 6100 61 61 61 6100 - - ! fdff" },
};

static void transcodes_as_bun(void)
{
    js("globalThis.names = ['ascii', 'latin1', 'utf8', 'ucs2']; globalThis.all = make => names.flatMap(from => names.map(to => {"
       "  try { return hex(buffer.transcode(make(), from, to)) || '-' } catch (error) {"
       "    return error.code === 'U_INVALID_CHAR_FOUND' && error.errno === 10 && error.message === 'Unable to transcode Buffer [U_INVALID_CHAR_FOUND]' && Object.keys(error).join() === 'code,errno' ? '!' : error }"
       "})).join(' ')");
    for (size_t i = 0; i < countof(transcoded); i++) {
        size_t mark = lk_scope_open(runtime);
        give("source", lk_own(ctx, JS_NewString(ctx, transcoded[i][0])));
        give("wanted", lk_own(ctx, JS_NewString(ctx, transcoded[i][1])));
        js("globalThis.bytes = source.match(/../g).map(pair => parseInt(pair, 16))");
        CHECK(holds("all(() => new Uint8Array(bytes)) === wanted"));
        CHECK(holds("all(() => { const shared = new Uint8Array(new SharedArrayBuffer(bytes.length)); shared.set(bytes); return shared }) === wanted"));
        lk_scope_close(runtime, mark);
    }
}

static void reads_the_arguments_of_transcode(void)
{
    CHECK(holds("globalThis.a = new Uint8Array([97]); [[null, ''], [undefined, 'UTF-8'], ['UTF8', 'Binary'], ['latin1', 'ascii']].every(names => hex(buffer.transcode(a, ...names)) === '61')"));
    CHECK(holds("['utf-16le', 'UTF16LE', 'ucs-2'].every(name => hex(buffer.transcode(a, 'utf8', name)) === '6100')"));
    CHECK(holds("[['hex', 'utf8'], ['utf8', 'base64'], ['utf8\\0', 'utf8']].every(names => { const error = caught(() => buffer.transcode(a, ...names)); return error.code === 'U_ILLEGAL_ARGUMENT_ERROR' && error.errno === 1 })"));
    CHECK(holds("['x', undefined, new Uint16Array(2), new ArrayBuffer(2)].every(value => { const { number, parts } = caught(() => buffer.transcode(value, 'utf8', 'ucs2')); return number === wrong_type && parts[0] === 'source' && parts[1].join() === 'Buffer,Uint8Array' && parts[2] === value })"));
    CHECK(holds("buffer.transcode(gone, 'hex', 'hex').length === 0 && buffer.transcode(new Uint8Array(0), 'hex', 'hex').length === 0"));
    CHECK(holds("caught(() => buffer.transcode(a, Symbol(), 'utf8')) instanceof TypeError"));
    CHECK(holds("globalThis.leaves = new Uint8Array([1, 2]); buffer.transcode(leaves, { toString() { leaves.buffer.transfer(); return 'utf8' } }, 'ucs2').length === 0"));
}

RUN_TESTS({ "has the exports of Bun", has_the_exports_of_bun },
    { "sets how much inspect shows", sets_how_much_inspect_shows },
    { "validates bytes", validates_bytes },
    { "transcodes as Bun", transcodes_as_bun },
    { "reads the arguments of transcode", reads_the_arguments_of_transcode })
