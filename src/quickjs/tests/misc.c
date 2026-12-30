#include "harness.h"
#include "../glue/misc.c"

#include <fcntl.h>
#include <sys/wait.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

volatile sig_atomic_t bun_stdio_modified[3];
intptr_t Bun__placeInRemovedCode[2];

static int exit_hooks;
static void (*exit_hook)(void);

void Bun__atexit(void (*function)(void))
{
    exit_hooks++;
    exit_hook = function;
}

char *__cxa_demangle(const char *name, char *buffer, size_t *length, int *status)
{
    return strcmp(name, "getppid") ? NULL : strdup("demangled_getppid()");
}

static MiscFeature feature_described = { .text = (const uint8_t *)"a part of Bun", .text_length = 13 };
static uint16_t feature_asked;

MiscFeature Bun__RemovableFeature__describe(uint16_t feature)
{
    feature_asked = feature;
    return feature_described;
}

static void describe(const char *name, const char *trim_name, uint8_t removal, bool is_trimmed)
{
    feature_described = (MiscFeature){
        .text = (const uint8_t *)name,
        .text_length = strlen(name),
        .trim_name = (const uint8_t *)trim_name,
        .trim_name_length = strlen(trim_name),
        .removal = removal,
        .is_trimmed = is_trimmed,
    };
}

static const char *value_that_keeps;

const char *Lokma__valueThatKeeps(uint16_t feature)
{
    (void)feature;
    return value_that_keeps;
}

static bool trimmed_by_itself;

bool Lokma__wasTrimmedByItself(void)
{
    return trimmed_by_itself;
}

static uint8_t code_from_disk_needs;

static char refused[256];

void lk_error_say_refused_file(const char *message)
{
    snprintf(refused, sizeof(refused), "%s", message);
}

uint8_t Lokma__whatCodeFromDiskNeeds(void)
{
    return code_from_disk_needs;
}

static uint16_t last_code;

LkValue Bun__createErrorWithCode(JSContext *context, uint16_t code, const BunString *message)
{
    last_code = code;
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValue(context, error, JS_ATOM_message, lk_from_bun(context, message), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    return lk_own(context, error);
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValue(context, error, JS_ATOM_message, JS_NewString(context, message), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

static bool code_generation_is_strict;

bool Bun__isCodeGenerationFromStringsStrictByFlags(void)
{
    return code_generation_is_strict;
}

LkValue Bun__createCodeGenerationFromStringsError(JSContext *context)
{
    return lk_own(context, JS_NewString(context, "no code from strings"));
}

static LkValue blob;

void *Bun__Bindgen__Blob__fromJS(LkValue value)
{
    return value == blob ? (void *)&blob : NULL;
}

static const char *left_out_module;
const LkBuiltin lk_builtin_modules[] = { { .name = "a module that was left out", .text = "q:word" } };

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    return left_out_module && strlen(left_out_module) == length && !memcmp(left_out_module, name, length) ? 0 : -1;
}

LkValue lk_streams_export(JSContext *context, const char *module, const char *name)
{
    char source[256];
    snprintf(source, sizeof(source), "brands['%s']?.['%s']", module, name);
    LkValue brand = lk_own(context, JS_Eval(context, source, strlen(source), "brands.js", JS_EVAL_TYPE_GLOBAL));
    return brand;
}

static LkValue text(const char *utf8)
{
    return lk_own(ctx, JS_NewString(ctx, utf8));
}

static EncodedSlice slice(const char *ascii)
{
    return (EncodedSlice){ (const unsigned char *)ascii, strlen(ascii) };
}

static bool answers(const char *expression, LkValue result)
{
    if (result == LK_EMPTY)
        return false;
    give("result", result);
    return holds(expression);
}

static void reads_what_a_function_is_bound_to(void)
{
    LkValue bound = js("globalThis.self = { tag: 1 }; (function () {}).bind(self)");
    CHECK(answers("result === self", Bun__JSBoundFunction__boundThis(bound)));
    CHECK(answers("result === 7", Bun__JSBoundFunction__boundThis(js("Math.max.bind(7)"))));
    CHECK(Bun__JSBoundFunction__boundThis(js("(function () {})")) == LK_UNDEFINED);
    CHECK(Bun__JSBoundFunction__boundThis(js("({})")) == LK_UNDEFINED);
    CHECK(Bun__JSBoundFunction__boundThis(js("5")) == LK_UNDEFINED);
}

static void sets_a_prototype_without_asking(void)
{
    LkValue object = js("globalThis.object = Object.preventExtensions({ own: 1 }); globalThis.proto = { inherited: 2 }; object");
    Bun__JSValue__setPrototypeDirect(object, js("proto"), ctx);
    CHECK(holds("Object.getPrototypeOf(object) === proto && object.inherited === 2 && object.own === 1"));
    CHECK(holds("!Object.isExtensible(object)"));
    Bun__JSValue__setPrototypeDirect(object, js("proto"), ctx);
    CHECK(holds("Object.getPrototypeOf(object) === proto"));
    Bun__JSValue__setPrototypeDirect(object, LK_NULL, ctx);
    CHECK(holds("Object.getPrototypeOf(object) === null && object.inherited === undefined"));
    js("globalThis.first = {}; globalThis.second = {}; first.shared = 1; second.shared = 1");
    Bun__JSValue__setPrototypeDirect(js("first"), js("proto"), ctx);
    CHECK(holds("Object.getPrototypeOf(first) === proto && Object.getPrototypeOf(second) === Object.prototype"));
    Bun__JSValue__setPrototypeDirect(js("Array.prototype"), js("({ 0: 'found', __proto__: Object.prototype })"), ctx);
    CHECK(holds("var [head] = []; head === undefined && Array.prototype[0] === 'found'"));
    Bun__JSValue__setPrototypeDirect(js("Array.prototype"), js("Object.prototype"), ctx);
    CHECK(!JS_HasException(ctx));
    js("delete globalThis.object; delete globalThis.proto; delete globalThis.first; delete globalThis.second");
}

static void tells_the_kind_of_a_wrapper(void)
{
    CHECK(Bun__JSValue__isBigIntObject(js("Object(1n)")));
    CHECK(!Bun__JSValue__isBigIntObject(js("1n")));
    CHECK(!Bun__JSValue__isBigIntObject(js("BigInt.prototype")));
    CHECK(!Bun__JSValue__isBigIntObject(js("Object(1)")));
    CHECK(Bun__JSValue__isSymbolObject(js("Object(Symbol())")));
    CHECK(!Bun__JSValue__isSymbolObject(js("Symbol()")));
    CHECK(!Bun__JSValue__isSymbolObject(js("Symbol.prototype")));
}

static void tells_the_kind_of_a_function(void)
{
    js("globalThis.a = async function () {}; globalThis.g = function* () {}; globalThis.ag = async function* () {}");
    CHECK(Bun__JSValue__isAsyncFunction(js("a")));
    CHECK(Bun__JSValue__isAsyncFunction(js("ag")));
    CHECK(Bun__JSValue__isAsyncFunction(js("(async () => 1)")));
    CHECK(Bun__JSValue__isAsyncFunction(js("({ async method() {} }).method")));
    CHECK(Bun__JSValue__isAsyncFunction(js("Object.setPrototypeOf(function () {}, a.__proto__)")));
    CHECK(Bun__JSValue__isAsyncFunction(js("Object.setPrototypeOf(async function* () {}, Function.prototype)")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("Object.setPrototypeOf(async function () {}, Function.prototype)")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("Object.setPrototypeOf(async function () {}, null)")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("a.bind(null)")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("new Proxy(a, {})")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("Object.setPrototypeOf(Math.max.bind(), a.__proto__)")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("(function () {})")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("g")));
    CHECK(!Bun__JSValue__isAsyncFunction(js("5")));

    CHECK(Bun__JSValue__isGeneratorFunction(js("g")));
    CHECK(Bun__JSValue__isGeneratorFunction(js("ag")));
    CHECK(Bun__JSValue__isGeneratorFunction(js("Object.setPrototypeOf(function* () {}, Function.prototype)")));
    CHECK(!Bun__JSValue__isGeneratorFunction(js("a")));
    CHECK(!Bun__JSValue__isGeneratorFunction(js("g.bind(null)")));
    CHECK(!Bun__JSValue__isGeneratorFunction(js("g()")));

    CHECK(Bun__JSValue__isGeneratorObject(js("g()")));
    CHECK(Bun__JSValue__isGeneratorObject(js("ag()")));
    CHECK(!Bun__JSValue__isGeneratorObject(js("[][Symbol.iterator]()")));
    CHECK(!Bun__JSValue__isGeneratorObject(js("g.prototype")));
    CHECK(!Bun__JSValue__isGeneratorObject(js("Object.create(g.prototype)")));
    CHECK(!Bun__JSValue__isGeneratorObject(js("g")));
    js("delete globalThis.a; delete globalThis.g; delete globalThis.ag");
}

static void knows_the_prototypes_of_every_realm(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue made = JS_Eval(other, "[Error.prototype, async function () {}]", 39, "other.js", JS_EVAL_TYPE_GLOBAL);
    give("made", lk_peek(made));
    JS_FreeValue(other, made);
    CHECK(Bun__JSValue__isErrorPrototype(js("made[0]")));
    CHECK(Bun__JSValue__isAsyncFunction(js("made[1]")));
    js("delete globalThis.made");
    lk_context_destroy(other);
}

static void tells_a_module_namespace(void)
{
    static const char source[] = "export const a = 1";
    JSValue compiled = JS_Eval(ctx, source, sizeof(source) - 1, "ns.js", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *module = JS_VALUE_GET_PTR(compiled);
    JS_FreeValue(ctx, JS_EvalFunction(ctx, compiled));
    jobs();
    LkValue namespace = lk_own(ctx, JS_GetModuleNamespace(ctx, module));
    CHECK(Bun__JSValue__isModuleNamespaceObject(namespace));
    CHECK(!Bun__JSValue__isModuleNamespaceObject(js("({})")));
    CHECK(!Bun__JSValue__isModuleNamespaceObject(js("1")));
    Bun__JSValue__freeze(ctx, namespace);
    CHECK(threw("TypeError"));
}

static void knows_what_makes_an_error(void)
{
    CHECK(Bun__JSValue__isErrorPrototype(js("Error.prototype")));
    CHECK(!Bun__JSValue__isErrorPrototype(js("TypeError.prototype")));
    CHECK(!Bun__JSValue__isErrorPrototype(js("AggregateError.prototype")));
    CHECK(!Bun__JSValue__isErrorPrototype(js("(class extends Error {}).prototype")));
    CHECK(!Bun__JSValue__isErrorPrototype(js("new Error()")));
    CHECK(!Bun__JSValue__isErrorPrototype(js("'Error'")));

    CHECK(Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: 'Error' })")));
    CHECK(Bun__JSValue__hasErrorToStringTag(ctx, js("Object.create({ [Symbol.toStringTag]: 'Error' })")));
    CHECK(Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: 'Er' + 'ror'.repeat(1) })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: 'Error\\0' })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: 'Errox' })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: 'Erro\\u011f' })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({ [Symbol.toStringTag]: new String('Error') })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({})")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("'x'")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("Math")));
    js("globalThis.ran = 0");
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("({ get [Symbol.toStringTag]() { ran++; return 'Error' } })")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("new Proxy({ [Symbol.toStringTag]: 'Error' }, {})")));
    CHECK(!Bun__JSValue__hasErrorToStringTag(ctx, js("Object.create(new Proxy({}, { get() { ran++ }, getOwnPropertyDescriptor() { ran++ }, getPrototypeOf() { ran++; return null } }))")));
    CHECK(holds("ran === 0"));
    js("String.prototype[Symbol.toStringTag] = 'Error'");
    CHECK(Bun__JSValue__hasErrorToStringTag(ctx, js("'x'")));
    js("delete String.prototype[Symbol.toStringTag]");
    CHECK(!JS_HasException(ctx));
}

static void unwraps_a_boxed_primitive(void)
{
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("Object(-0)")) == js("-0"));
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("new Number(1.5)")) == js("1.5"));
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("new Boolean(false)")) == LK_FALSE);
    CHECK(answers("result === 'w\\u011f'", Bun__JSValue__boxedPrimitiveValue(js("new String('w\\u011f')"))));
    CHECK(answers("result === 10n ** 30n", Bun__JSValue__boxedPrimitiveValue(js("Object(10n ** 30n)"))));
    CHECK(answers("result === Symbol.for('s')", Bun__JSValue__boxedPrimitiveValue(js("Object(Symbol.for('s'))"))));
    CHECK(answers("result === 'own'", Bun__JSValue__boxedPrimitiveValue(js("Object.assign(new String('own'), { toString: () => 'other' })"))));
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("Number.prototype")) == js("0"));
    CHECK(answers("result === ''", Bun__JSValue__boxedPrimitiveValue(js("String.prototype"))));
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("Boolean.prototype")) == LK_FALSE);
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("({})")) == LK_EMPTY);
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("5")) == LK_EMPTY);
    CHECK(Bun__JSValue__boxedPrimitiveValue(js("new Date()")) == LK_EMPTY);
}

static void prints_the_class_tag(void)
{
    CHECK(answers("result === '[object Array]'", Bun__JSValue__objectPrototypeToString(ctx, js("[]"))));
    CHECK(answers("result === '[object Undefined]'", Bun__JSValue__objectPrototypeToString(ctx, LK_UNDEFINED)));
    CHECK(answers("result === '[object \\u011f]'", Bun__JSValue__objectPrototypeToString(ctx, js("({ [Symbol.toStringTag]: '\\u011f' })"))));
    CHECK(Bun__JSValue__objectPrototypeToString(ctx, js("({ get [Symbol.toStringTag]() { throw new RangeError } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void freezes(void)
{
    LkValue object = js("globalThis.object = { a: 1, b: { c: 2 } }; object");
    Bun__JSValue__freeze(ctx, object);
    CHECK(holds("Object.isFrozen(object) && !Object.isFrozen(object.b)"));
    Bun__JSValue__freeze(ctx, js("new Proxy({}, { preventExtensions: () => false })"));
    CHECK(threw("TypeError"));
    js("delete globalThis.object");
}

static void defines_a_property_that_stays(void)
{
    LkValue object = js("globalThis.object = function () {}; object");
    EncodedSlice name = slice("Signal");
    Bun__JSObject__defineNonConfigurable(ctx, object, &name, js("'first'"));
    CHECK(holds("var d = Object.getOwnPropertyDescriptor(object, 'Signal'); d.value === 'first' && d.writable && d.enumerable && !d.configurable"));
    Bun__JSObject__defineNonConfigurable(ctx, object, &name, js("'second'"));
    CHECK(holds("object.Signal === 'second'"));
    static const uint16_t wide[] = { 'w', 0x11f };
    EncodedSlice wide_name = { (const unsigned char *)((uintptr_t)wide | LK_SLICE_UTF16), 2 };
    Bun__JSObject__defineNonConfigurable(ctx, object, &wide_name, js("3"));
    CHECK(holds("object['w\\u011f'] === 3"));
    EncodedSlice index = slice("4");
    Bun__JSObject__defineNonConfigurable(ctx, object, &index, js("5"));
    CHECK(holds("object[4] === 5"));
    EncodedSlice hidden = slice("TTY");
    Bun__JSObject__defineHiddenConstant(ctx, object, &hidden, js("7"));
    CHECK(holds("var h = Object.getOwnPropertyDescriptor(object, 'TTY'); h.value === 7 && !h.writable && !h.enumerable && !h.configurable"));
    CHECK(!JS_HasException(ctx));
    js("delete globalThis.object");
}

static LkValue inherits(LkValue function, int number, const char *value)
{
    LkValue arguments[] = { lk_peek(JS_NewInt32(ctx, number)), js(value) };
    return lk_call(ctx, function, LK_UNDEFINED, 2, arguments);
}

static void asks_what_class_a_value_is_of(void)
{
    LkValue function = lk_own(ctx, lk_new_host_function(ctx, "inherits", 1, jsFunctionInherits, false));
    blob = js("globalThis.blob = { blob: true }; blob");
    CHECK(inherits(function, 0, "blob") == LK_TRUE);
    CHECK(inherits(function, 0, "({ blob: true })") == LK_FALSE);
    CHECK(inherits(function, 0, "1") == LK_FALSE);

    js("globalThis.stream = {}; globalThis.sink = {}; globalThis.pair = {}; globalThis.asked = 0;"
       "const brand = found => ({ of: value => (asked++, value === found ? {} : undefined) });"
       "globalThis.brands = {"
       "  'internal:webstreams/readable': { readableBrand: brand(stream) },"
       "  'internal:webstreams/writable': { writableBrand: brand(sink) },"
       "  'internal:webstreams/transform': { transformBrand: brand(pair) },"
       "}");
    CHECK(inherits(function, 1, "stream") == LK_TRUE);
    CHECK(inherits(function, 1, "sink") == LK_FALSE);
    CHECK(inherits(function, 2, "sink") == LK_TRUE);
    CHECK(inherits(function, 2, "stream") == LK_FALSE);
    CHECK(inherits(function, 3, "pair") == LK_TRUE);
    CHECK(inherits(function, 3, "({})") == LK_FALSE);
    CHECK(holds("asked === 6"));
    CHECK(inherits(function, 1, "null") == LK_FALSE);
    CHECK(holds("asked === 6"));

    left_out_module = "internal:webstreams/readable";
    CHECK(inherits(function, 1, "stream") == LK_FALSE);
    CHECK(inherits(function, 2, "sink") == LK_TRUE);
    left_out_module = NULL;
    js("brands['internal:webstreams/transform'] = {}");
    CHECK(inherits(function, 3, "pair") == LK_EMPTY);
    CHECK(threw("TypeError"));
    js("brands['internal:webstreams/readable'].readableBrand.of = () => { throw new RangeError() }");
    CHECK(inherits(function, 1, "stream") == LK_EMPTY);
    CHECK(threw("RangeError"));

    CHECK(inherits(function, 4, "new ArrayBuffer(1)") == LK_TRUE);
    CHECK(inherits(function, 4, "new SharedArrayBuffer(1)") == LK_TRUE);
    CHECK(inherits(function, 4, "new (class extends ArrayBuffer {})(1)") == LK_TRUE);
    CHECK(inherits(function, 4, "new Uint8Array(1)") == LK_FALSE);
    CHECK(inherits(function, 4, "ArrayBuffer.prototype") == LK_FALSE);
    blob = LK_EMPTY;
    js("delete globalThis.brands; delete globalThis.blob; delete globalThis.stream; delete globalThis.sink; delete globalThis.pair");
}

static size_t captured_error_output(void (*write_to_error)(void), char *output, size_t capacity)
{
    int ends[2];
    CHECK(pipe(ends) == 0);
    fflush(stderr);
    int before = dup(STDERR_FILENO);
    dup2(ends[1], STDERR_FILENO);
    close(ends[1]);
    write_to_error();
    dup2(before, STDERR_FILENO);
    close(before);
    ssize_t length = read(ends[0], output, capacity - 1);
    close(ends[0]);
    output[length > 0 ? length : 0] = 0;
    return length > 0 ? (size_t)length : 0;
}

static void dump_two_addresses(void)
{
    void *stack[] = { (char *)dlsym(RTLD_DEFAULT, "getppid"), (void *)1 };
    WTF__DumpStackTrace(stack, 2);
}

static void dumps_a_stack(void)
{
    char output[512];
    captured_error_output(dump_two_addresses, output, sizeof(output));
    char expected[512];
    snprintf(expected, sizeof(expected), "1   %p demangled_getppid()\n2   %p ?\n", dlsym(RTLD_DEFAULT, "getppid"), (void *)1);
    CHECK(!strcmp(output, expected));
}

static struct termios terminal_of(int fd)
{
    struct termios termios;
    CHECK(tcgetattr(fd, &termios) == 0);
    return termios;
}

static bool is_cooked(int fd)
{
    struct termios termios = terminal_of(fd);
    return (termios.c_lflag & (ECHO | ICANON | ISIG)) == (ECHO | ICANON | ISIG);
}

static void sets_the_mode_of_a_terminal(void)
{
    CHECK(uv_tty_reset_mode() == 0);
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
    CHECK(slave >= 0);
    CHECK(is_cooked(slave));

    CHECK(Bun__ttyStateSize() == sizeof(MiscTtyState));
    char storage[sizeof(MiscTtyState) + 1] = { 0 };
    void *state = storage + 1;
    CHECK(Bun__ttySetMode(slave, 0, state, 1) == 0);
    CHECK(Bun__ttySetMode(slave, 1, state, 1) == 0);
    CHECK(exit_hooks == 1);
    struct termios raw = terminal_of(slave);
    CHECK(!(raw.c_lflag & (ECHO | ICANON | IEXTEN | ISIG)) && (raw.c_oflag & ONLCR) && raw.c_cc[VMIN] == 1);
    CHECK(Bun__ttySetMode(slave, 2, state, 0) == 0);
    CHECK(!(terminal_of(slave).c_oflag & OPOST));
    CHECK(Bun__ttySetMode(slave, 0, state, 1) == 0);
    CHECK(is_cooked(slave) && (terminal_of(slave).c_oflag & OPOST));
    CHECK(exit_hooks == 1);

    CHECK(Bun__ttySetMode(slave, 1, state, 0) == 0);
    CHECK(!is_cooked(slave));
    exit_hook();
    CHECK(is_cooked(slave));

    int saved = dup(STDIN_FILENO);
    dup2(slave, STDIN_FILENO);
    char on_input[sizeof(MiscTtyState)] = { 0 };
    CHECK(bun_stdio_modified[0] == 0);
    CHECK(Bun__ttySetMode(STDIN_FILENO, 1, on_input, 0) == 0);
    CHECK(bun_stdio_modified[0] == 1 && bun_stdio_modified[1] == 0);
    CHECK(Bun__ttySetMode(STDIN_FILENO, 0, on_input, 0) == 0);
    dup2(saved, STDIN_FILENO);
    close(saved);

    int file = open("/dev/null", O_RDWR);
    char none[sizeof(MiscTtyState)] = { 0 };
#ifdef __APPLE__
    CHECK(Bun__ttySetMode(file, 1, none, 1) == ENODEV);
#else
    CHECK(Bun__ttySetMode(file, 1, none, 1) == ENOTTY);
#endif
    CHECK(((MiscTtyState *)none)->mode == 0);
    close(file);
    close(slave);
    close(master);
    misc_termios_fd = -1;
}

static void throws_for_a_removed_feature(void)
{
    describe("console.table", "", 1, true);
    CHECK(Bun__throwForRemovedFeature(ctx, 130) == LK_EMPTY);
    CHECK(feature_asked == 130);
    CHECK(JS_HasException(ctx));
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.code === 'ERR_FEATURE_REMOVED' && thrown.message === 'console.table was removed by --trim because your code never uses it by name. A name known only at run time, as in object[key]() or eval(text), does not count. To keep it, use it by name somewhere in your code.'"));

    describe("Bun.sql", "sql", 1, true);
    CHECK(Bun__throwForRemovedFeature(ctx, 131) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.message.endsWith('does not count. To keep it, add \"sql\" to compile.trim.allow in Bun.build().')"));
    trimmed_by_itself = true;
    CHECK(Bun__throwForRemovedFeature(ctx, 131) == LK_EMPTY);
    trimmed_by_itself = false;
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.code === 'ERR_FEATURE_REMOVED' && thrown.message === 'Bun.sql was left out of this executable, because nothing in the program asks for it by name. A name known only at run time, as in object[key]() or eval(text), does not count. Build with --no-trim (trim: false in Bun.build()) to keep everything, or with --keep and its name to keep this.'"));

    describe("s3: URLs", "s3", 1, false);
    CHECK(Bun__throwForRemovedFeature(ctx, 211) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.code === 'ERR_FEATURE_REMOVED' && thrown.message === 'This executable was built without s3: URLs. To keep it, build with --keep=Bun.s3'"));

    describe("the command line", "", 1, false);
    CHECK(Bun__throwForRemovedFeature(ctx, 3) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.message === 'This executable was built without the command line.'"));

    describe("Bun.sql", "sql", MISC_REMOVAL_REQUESTED, true);
    CHECK(Bun__throwForRemovedFeature(ctx, 131) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.message === \"Bun.sql isn't in this executable: it was built with compile.trim.remove in Bun.build().\""));
}

static void names_the_option_that_keeps_a_feature(void)
{
    describe("Bun.build", "", 1, true);
    value_that_keeps = "Bun.build";
    CHECK(Bun__throwForRemovedFeature(ctx, 132) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.code === 'ERR_FEATURE_REMOVED' && thrown.message === \"Bun.build was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=Bun.build\""));
    value_that_keeps = "";
    CHECK(Bun__throwForRemovedFeature(ctx, 133) == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.message.endsWith('ask for it by name. To keep it, build with --no-trim and without --sealed.')"));
    value_that_keeps = NULL;
}

static void names_a_part_that_has_no_feature(void)
{
    CHECK(Lokma__throwForPart(ctx, "TLS", "q:tls") == LK_EMPTY);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown instanceof Error && thrown.code === 'ERR_FEATURE_REMOVED' && thrown.message === \"TLS was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=q:tls\""));
}

static void refuses_a_removed_module(void)
{
    static const uint8_t specifier[] = "node:w\xc4\x9f";
    describe("node:dns", "", MISC_REMOVAL_PRESENT, false);
    CHECK(!Bun__throwIfModuleIsRemoved(ctx, 5, specifier, sizeof(specifier) - 1, 9));
    CHECK(!JS_HasException(ctx));
    describe("node:dns", "", 1, true);
    CHECK(Bun__throwIfModuleIsRemoved(ctx, 5, specifier, sizeof(specifier) - 1, 9));
    CHECK(last_code == 9);
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    CHECK(holds("thrown.message === \"Cannot load 'node:w\\u011f': it isn't in this executable. Import it by name somewhere in your program to keep it.\""));
}

static LkValue not_compiled_in(const char *specifier)
{
    BunString string = { .tag = LK_BUN_STRING_STATIC, .impl.encoded = slice(specifier) };
    return Bun__createModuleNotCompiledInError(ctx, 11, &string);
}

static void says_that_a_module_is_not_in_the_executable(void)
{
    CHECK(answers("result.message === \"Cannot load 'left-pad': it isn't in this executable. Import it by name somewhere in your program to keep it.\"", not_compiled_in("left-pad")));
    CHECK(last_code == 11);
    CHECK(!JS_HasException(ctx));
    static const char *const paths[] = { "/a/b.js", "C:/a.js", "C:\\a.js", "data:text/javascript,1", "blob:x" };
    for (size_t i = 0; i < countof(paths); i++) {
        CHECK(answers("result.message.includes('only runs code that was compiled into it')", not_compiled_in(paths[i])));
    }
    CHECK(answers("result.message.includes('Import it by name')", not_compiled_in("C:")));
    CHECK(answers("result.message.includes('Import it by name')", not_compiled_in("")));
    static const uint16_t wide[] = { '/', 0x11f };
    BunString string = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)wide | LK_SLICE_UTF16), 2 } };
    CHECK(answers("result.message.startsWith(\"Cannot load '/\\u011f': it isn't\")", Bun__createModuleNotCompiledInError(ctx, 11, &string)));
    CHECK(answers("result.message.endsWith('or build with --aot-allow-code-from-disk.')", not_compiled_in("/a/b.js")));
    code_from_disk_needs = 1;
    CHECK(answers("result.message.endsWith('build with --keep=build:transpiler to load code from disk.')", Bun__createModuleNotCompiledInError(ctx, 11, &string)));
    last_code = 0;
    CHECK(answers("result.code === undefined", not_compiled_in("/_nowhere/a.toml")) && last_code == 11 && !*refused);
    static const char *const there[] = { "/etc/passwd", "/etc/passwd?raw", "/", "data:text/javascript,1", "blob:x" };
    for (size_t i = 0; i < countof(there); i++) {
        refused[0] = 0;
        last_code = 0;
        CHECK(answers("result.code === 'ERR_FEATURE_REMOVED' && result.message.includes('only runs code that was compiled into it')", not_compiled_in(there[i])));
        CHECK(last_code == 0 && strstr(refused, there[i]));
    }
    refused[0] = 0;
    code_from_disk_needs = 2;
    CHECK(answers("result.message.endsWith('or build with --aot-allow-code-from-disk.')", not_compiled_in("/etc/passwd")) && last_code == 11 && !*refused);
    CHECK(answers("result.message.endsWith('or build with --aot-allow-code-from-disk.')", not_compiled_in("/a/b.js")));
    code_from_disk_needs = 3;
    CHECK(answers("result.message.endsWith('build with --keep=build:transpiler and --aot-allow-code-from-disk to load code from disk.')", not_compiled_in("/a/b.js")));
    code_from_disk_needs = 0;
    code_generation_is_strict = true;
    CHECK(answers("result === 'no code from strings'", not_compiled_in("/a/b.js")));
    CHECK(answers("result.message.includes('Import it by name')", not_compiled_in("left-pad")));
    code_generation_is_strict = false;
}

static int output_of_abort(uint16_t feature, const char *variable, char *output, size_t capacity)
{
    int ends[2];
    CHECK(pipe(ends) == 0);
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        dup2(ends[1], STDERR_FILENO);
        unsetenv("BUN_BE_BUN");
        unsetenv("BUN_OPTIONS");
        if (variable)
            setenv(variable, "1", 1);
        Bun__abortForRemovedFeature(feature);
    }
    close(ends[1]);
    size_t length = 0;
    ssize_t count;
    while ((count = read(ends[0], output + length, capacity - 1 - length)) > 0)
        length += count;
    output[length] = 0;
    close(ends[0]);
    int status = 0;
    CHECK(waitpid(child, &status, 0) == child);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void ends_a_program_that_needs_removed_code(void)
{
    char output[1024];
    describe("the shell", "shell", 1, false);
    CHECK(output_of_abort(140, NULL, output, sizeof(output)) == 70);
    CHECK(!strcmp(output, "error: This executable doesn't include the shell, but the program needs it. This is a bug in Bun. Please report it with this number: 140\n"));
    describe("the shell", "shell", 1, true);
    Bun__placeInRemovedCode[0] = 0x1f;
    Bun__placeInRemovedCode[1] = -0x20;
    CHECK(output_of_abort(141, "BUN_OPTIONS", output, sizeof(output)) == 70);
    CHECK(!strcmp(output, "error: --trim removed the shell from this executable, but the program needs it. An option in BUN_OPTIONS may be the cause. If not, this is a bug in Bun. Please report it with this number: 141+0x1f-0x20\n"));
    Bun__placeInRemovedCode[0] = Bun__placeInRemovedCode[1] = 0;
    trimmed_by_itself = true;
    CHECK(output_of_abort(141, NULL, output, sizeof(output)) == 70);
    trimmed_by_itself = false;
    CHECK(!strcmp(output, "error: --trim removed the shell from this executable, but the program needs it. Build with --no-trim to keep everything. This is a bug in Bun. Please report it with this number: 141\n"));
    CHECK(output_of_abort(142, "BUN_BE_BUN", output, sizeof(output)) == 70);
    CHECK(!strcmp(output, "error: BUN_BE_BUN is set, but this executable doesn't include the shell. Run bun instead.\n"));
    describe("the shell", "shell", MISC_REMOVAL_REQUESTED, true);
    CHECK(output_of_abort(143, NULL, output, sizeof(output)) == 70);
    CHECK(!strcmp(output, "error: --trim removed the shell from this executable, but the program needs it. It is listed in compile.trim.remove.\n"));
}

RUN_TESTS({ "reads what a function is bound to", reads_what_a_function_is_bound_to },
    { "sets a prototype without asking", sets_a_prototype_without_asking },
    { "tells the kind of a wrapper", tells_the_kind_of_a_wrapper },
    { "tells the kind of a function", tells_the_kind_of_a_function },
    { "knows the prototypes of every realm", knows_the_prototypes_of_every_realm },
    { "tells a module namespace", tells_a_module_namespace },
    { "knows what makes an error", knows_what_makes_an_error },
    { "unwraps a boxed primitive", unwraps_a_boxed_primitive },
    { "prints the class tag", prints_the_class_tag },
    { "freezes", freezes },
    { "defines a property that stays", defines_a_property_that_stays },
    { "asks what class a value is of", asks_what_class_a_value_is_of },
    { "dumps a stack", dumps_a_stack },
    { "sets the mode of a terminal", sets_the_mode_of_a_terminal },
    { "throws for a removed feature", throws_for_a_removed_feature },
    { "names the option that keeps a feature", names_the_option_that_keeps_a_feature },
    { "refuses a removed module", refuses_a_removed_module },
    { "says that a module is not in the executable", says_that_a_module_is_not_in_the_executable },
    { "ends a program that needs removed code", ends_a_program_that_needs_removed_code })
