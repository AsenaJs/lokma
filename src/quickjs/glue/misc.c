#include "../builtins.h"
#include "../module_live.h"

#include <dlfcn.h>
#include <inttypes.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>

LkValue lk_streams_export(JSContext *ctx, const char *module, const char *name);
void *Bun__Bindgen__Blob__fromJS(LkValue value);
LkValue Bun__createErrorWithCode(JSContext *ctx, uint16_t code, const BunString *message);
LkValue Bun__createCodeGenerationFromStringsError(JSContext *ctx);
bool Bun__isCodeGenerationFromStringsStrictByFlags(void);
char *__cxa_demangle(const char *name, char *buffer, size_t *length, int *status);
void Bun__atexit(void (*function)(void));
extern volatile sig_atomic_t bun_stdio_modified[3];

typedef struct MiscFeature {
    const uint8_t *text;
    size_t text_length;
    const uint8_t *trim_name;
    size_t trim_name_length;
    uint8_t removal;
    bool is_trimmed;
} MiscFeature;

enum {
    MISC_REMOVAL_PRESENT = 0,
    MISC_REMOVAL_REQUESTED = 2,
};

MiscFeature Bun__RemovableFeature__describe(uint16_t feature);
extern intptr_t Bun__placeInRemovedCode[2];
/// `src/jsc/embedded_modules.rs`. For a feature that a cut left out, the value of `--keep` that brings it back, or an empty
/// text. NULL for any other feature.
const char *Lokma__valueThatKeeps(uint16_t feature);
/// `src/runtime/cli/lokma_start.rs`
bool Lokma__wasTrimmedByItself(void);
/// `src/jsc/embedded_modules.rs`. What a build has to say so that this executable would load a module of the disk: bit 1 for
/// `--keep=build:transpiler`, bit 2 for `--aot-allow-code-from-disk`.
uint8_t Lokma__whatCodeFromDiskNeeds(void);

LkValue Bun__JSBoundFunction__boundThis(LkValue value)
{
    JSValueConst function = lk_decode(value);
    if (!JS_IsObject(function) || js_class_of(JS_VALUE_GET_OBJ(function)) != JS_CLASS_BOUND_FUNCTION)
        return LK_UNDEFINED;
    return lk_own_runtime(lk_thread_runtime, js_dup(WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(function), bound_function)->this_val)));
}

/// Sets the prototype of an object without asking it: no check that it is extensible, none for a cycle. Not for a function of a script: properties may
/// wait for it to be bound with the prototype that it has (js_make_all_bound).
void Bun__JSValue__setPrototypeDirect(LkValue value, LkValue prototype, JSContext *ctx)
{
    JSObject *object = JS_VALUE_GET_OBJ(lk_decode(value));
    JSValueConst next = lk_decode(prototype);
    JSObject *proto = JS_IsObject(next) ? JS_VALUE_GET_OBJ(next) : NULL;
    if (object->shape->proto == proto || js_shape_prepare_update(ctx, object, NULL))
        return;
    JSShape *shape = object->shape;
    if (proto) {
        js_dup(next);
        proto->is_prototype = true;
    }
    if (shape->proto)
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, shape->proto));
    shape->proto = proto;
    if (object->is_prototype) {
        js_check_std_array_iterator(ctx, object, JS_ATOM_NULL);
        if (js_class_of(object) == JS_CLASS_ARRAY)
            js_lose_std_array_prototype(ctx->rt, object);
    }
}

static JSObject *misc_object(LkValue value)
{
    JSValueConst object = lk_decode(value);
    return JS_IsObject(object) ? JS_VALUE_GET_OBJ(object) : NULL;
}

static bool misc_has_class(LkValue value, JSClassID class_id)
{
    JSObject *object = misc_object(value);
    return object && js_class_of(object) == class_id;
}

static bool misc_is_prototype_of_a_realm(JSObject *object, JSClassID class_id)
{
    struct list_head *el;
    list_for_each(el, &lk_thread_runtime->rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        JSValueConst prototype = realm->class_proto[class_id];
        if (JS_IsObject(prototype) && JS_VALUE_GET_OBJ(prototype) == object)
            return true;
    }
    return false;
}

bool Bun__JSValue__isBigIntObject(LkValue value)
{
    return misc_has_class(value, JS_CLASS_BIG_INT);
}

bool Bun__JSValue__isSymbolObject(LkValue value)
{
    return misc_has_class(value, JS_CLASS_SYMBOL);
}

/// An async generator, or a function of the program whose prototype is `AsyncFunction.prototype` at this moment.
bool Bun__JSValue__isAsyncFunction(LkValue value)
{
    JSObject *function = misc_object(value);
    if (!function)
        return false;
    switch (js_class_of(function)) {
    case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
        return true;
    case JS_CLASS_BYTECODE_FUNCTION:
    case JS_CLASS_GENERATOR_FUNCTION:
    case JS_CLASS_ASYNC_FUNCTION:
        return function->shape->proto && misc_is_prototype_of_a_realm(function->shape->proto, JS_CLASS_ASYNC_FUNCTION);
    default:
        return false;
    }
}

bool Bun__JSValue__isGeneratorFunction(LkValue value)
{
    return misc_has_class(value, JS_CLASS_GENERATOR_FUNCTION) || misc_has_class(value, JS_CLASS_ASYNC_GENERATOR_FUNCTION);
}

bool Bun__JSValue__isGeneratorObject(LkValue value)
{
    return misc_has_class(value, JS_CLASS_GENERATOR) || misc_has_class(value, JS_CLASS_ASYNC_GENERATOR);
}

bool Bun__JSValue__isModuleNamespaceObject(LkValue value)
{
    return misc_has_class(value, JS_CLASS_MODULE_NS) || lk_module_live_is(lk_decode(value)) || misc_has_class(value, JS_CLASS_DEFERRED_MODULE_NS);
}

/// `Error.prototype` of any realm. The prototypes of `TypeError` and the other kinds are not.
bool Bun__JSValue__isErrorPrototype(LkValue value)
{
    JSObject *object = misc_object(value);
    return object && misc_is_prototype_of_a_realm(object, JS_CLASS_ERROR);
}

static bool misc_is_text(JSContext *ctx, JSValueConst value, const char *ascii)
{
    LkStringView view;
    if (!JS_IsString(value) || !lk_view(ctx, value, &view) || view.length != strlen(ascii))
        return false;
    for (size_t i = 0; i < view.length; i++) {
        uint16_t unit = view.is_16_bit ? ((const uint16_t *)view.characters)[i] : ((const uint8_t *)view.characters)[i];
        if (unit != (uint8_t)ascii[i])
            return false;
    }
    return true;
}

/// Whether `@@toStringTag` is the string "Error", as far as that can be seen without running anything: a getter
/// is not called, and the search ends at a proxy.
bool Bun__JSValue__hasErrorToStringTag(JSContext *ctx, LkValue value)
{
    JSValue object = JS_ToObject(ctx, lk_decode(value));
    if (JS_IsException(object))
        return false;
    bool result = false;
    for (JSObject *p = JS_VALUE_GET_OBJ(object); p && js_class_of(p) != JS_CLASS_PROXY; p = p->shape->proto) {
        JSPropertyDescriptor descriptor;
        int found = JS_GetOwnPropertyInternal(ctx, &descriptor, p, JS_ATOM_Symbol_toStringTag);
        if (!found)
            continue;
        if (found > 0) {
            result = !(descriptor.flags & JS_PROP_GETSET) && misc_is_text(ctx, descriptor.value, "Error");
            js_free_desc(ctx, &descriptor);
        }
        break;
    }
    JS_FreeValue(ctx, object);
    return result;
}

LkValue Bun__JSValue__boxedPrimitiveValue(LkValue value)
{
    JSObject *object = misc_object(value);
    if (!object)
        return LK_EMPTY;
    switch (js_class_of(object)) {
    case JS_CLASS_NUMBER:
    case JS_CLASS_STRING:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_BIG_INT:
    case JS_CLASS_SYMBOL:
        return lk_own_runtime(lk_thread_runtime, js_dup(WriteBarrier_get(&js_fields(object, object_data))));
    default:
        return LK_EMPTY;
    }
}

LkValue Bun__JSValue__objectPrototypeToString(JSContext *ctx, LkValue value)
{
    return lk_own(ctx, JS_ToObjectString(ctx, lk_decode(value)));
}

void Bun__JSValue__freeze(JSContext *ctx, LkValue object)
{
    JS_FreezeObject(ctx, lk_decode(object));
}

static void misc_define_constant(JSContext *ctx, LkValue object, const EncodedSlice *name, LkValue value, int flags)
{
    JSValue text = lk_from_slice(ctx, *name);
    if (JS_IsException(text))
        return;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    if (atom == JS_ATOM_NULL)
        return;
    JS_DefinePropertyValue(ctx, lk_decode(object), atom, lk_dup(value), flags);
    JS_FreeAtom(ctx, atom);
}

void Bun__JSObject__defineNonConfigurable(JSContext *ctx, LkValue object, const EncodedSlice *name, LkValue value)
{
    misc_define_constant(ctx, object, name, value, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE);
}

/// Not writable, not enumerable and not configurable.
void Bun__JSObject__defineHiddenConstant(JSContext *ctx, LkValue object, const EncodedSlice *name, LkValue value)
{
    misc_define_constant(ctx, object, name, value, 0);
}

/// The order of src/jsc/bindings/js_classes.ts.
enum {
    MISC_CLASS_BLOB,
    MISC_CLASS_READABLE_STREAM,
    MISC_CLASS_WRITABLE_STREAM,
    MISC_CLASS_TRANSFORM_STREAM,
    MISC_CLASS_ARRAY_BUFFER,
};

/// The web streams are modules of src/js: a stream is what the brand of its module knows.
static LkValue misc_is_stream(JSContext *ctx, const char *module, const char *brand_name, LkValue value)
{
    int32_t id = lk_builtin_module_id(module, strlen(module));
    if (id >= 0 && !lk_builtin_modules[id].length)
        return LK_FALSE;
    LkValue brand = lk_streams_export(ctx, module, brand_name);
    if (brand == LK_EMPTY)
        return LK_EMPTY;
    JSValue of = JS_GetPropertyStr(ctx, lk_decode(brand), "of");
    if (JS_IsException(of))
        return LK_EMPTY;
    JSValueConst argument = lk_decode(value);
    JSValue internal = JS_Call(ctx, of, JS_UNDEFINED, 1, &argument);
    JS_FreeValue(ctx, of);
    if (JS_IsException(internal))
        return LK_EMPTY;
    bool result = !JS_IsUndefined(internal);
    JS_FreeValue(ctx, internal);
    return lk_bool(result);
}

/// `$inheritsBlob(value)` and its siblings.
LkValue jsFunctionInherits(JSContext *ctx, LkCallFrame *frame)
{
    LkValue which = frame->argc > 0 ? frame->argv[0] : LK_UNDEFINED;
    LkValue value = frame->argc > 1 ? frame->argv[1] : LK_UNDEFINED;
    if (!misc_object(value))
        return LK_FALSE;
    switch (JS_VALUE_GET_INT(lk_decode(which))) {
    case MISC_CLASS_BLOB:
        return lk_bool(Bun__Bindgen__Blob__fromJS(value) != NULL);
    case MISC_CLASS_READABLE_STREAM:
        return misc_is_stream(ctx, "internal:webstreams/readable", "readableBrand", value);
    case MISC_CLASS_WRITABLE_STREAM:
        return misc_is_stream(ctx, "internal:webstreams/writable", "writableBrand", value);
    case MISC_CLASS_TRANSFORM_STREAM:
        return misc_is_stream(ctx, "internal:webstreams/transform", "transformBrand", value);
    case MISC_CLASS_ARRAY_BUFFER:
        return lk_bool(misc_has_class(value, JS_CLASS_ARRAY_BUFFER) || misc_has_class(value, JS_CLASS_SHARED_ARRAY_BUFFER));
    default:
        abort();
    }
}

/// Writes one line per address to the standard error, numbered from 1, with the name of its symbol if the
/// executable exports one.
void WTF__DumpStackTrace(void *const *stack, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        Dl_info info;
        const char *name = dladdr(stack[i], &info) && info.dli_sname ? info.dli_sname : NULL;
        char *demangled = name ? __cxa_demangle(name, NULL, NULL, NULL) : NULL;
        dprintf(STDERR_FILENO, "%-3zu %p %s\n", i + 1, stack[i], demangled ? demangled : name ? name : "?");
        free(demangled);
    }
}

typedef struct MiscTtyState {
    int mode;
    struct termios orig_termios;
} MiscTtyState;

static int misc_termios_fd = -1;
static struct termios misc_termios;
static atomic_int misc_termios_lock;
static pthread_once_t misc_termios_reset_once = PTHREAD_ONCE_INIT;

static int misc_tcsetattr(int fd, int how, const struct termios *termios)
{
    int result;
    do
        result = tcsetattr(fd, how, termios);
    while (result == -1 && errno == EINTR);
    return result == -1 ? errno : 0;
}

/// Restores what the first change of this process found, as `uv_tty_reset_mode` of libuv does. Safe in a signal
/// handler. Native addons call it too.
__attribute__((visibility("default"), used)) int uv_tty_reset_mode(void)
{
    int saved_errno = errno;
    if (atomic_exchange(&misc_termios_lock, 1))
        return -EBUSY;
    int error = 0;
    if (misc_termios_fd != -1)
        error = -misc_tcsetattr(misc_termios_fd, TCSANOW, &misc_termios);
    atomic_store(&misc_termios_lock, 0);
    errno = saved_errno;
    return error;
}

static void misc_reset_tty(void)
{
    uv_tty_reset_mode();
}

static void misc_reset_tty_at_exit(void)
{
    Bun__atexit(misc_reset_tty);
}

static int misc_tty_set_mode(int fd, int mode, MiscTtyState *state, int action)
{
    if (state->mode == mode)
        return 0;

    if (state->mode == 0 && mode != 0) {
        int result;
        do
            result = tcgetattr(fd, &state->orig_termios);
        while (result == -1 && errno == EINTR);
        if (result == -1)
            return errno;

        int expected;
        do
            expected = 0;
        while (!atomic_compare_exchange_strong(&misc_termios_lock, &expected, 1));
        if (misc_termios_fd == -1) {
            misc_termios = state->orig_termios;
            misc_termios_fd = fd;
        }
        atomic_store(&misc_termios_lock, 0);
    }

    struct termios next = state->orig_termios;
    if (mode == 1) {
        next.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        next.c_oflag |= ONLCR;
        next.c_cflag |= CS8;
        next.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
        next.c_cc[VMIN] = 1;
        next.c_cc[VTIME] = 0;
    } else if (mode == 2) {
        cfmakeraw(&next);
    }
    if (mode == 1 || mode == 2)
        pthread_once(&misc_termios_reset_once, misc_reset_tty_at_exit);

    if (fd >= 0 && fd < 3)
        bun_stdio_modified[fd] = 1;

    int error = misc_tcsetattr(fd, action, &next);
    if (!error)
        state->mode = mode;
    return error;
}

size_t Bun__ttyStateSize(void)
{
    return sizeof(MiscTtyState);
}

/// Port of `uv_tty_set_mode` of libuv, Copyright Joyent, Inc. and other Node contributors (MIT, LICENSE.md).
/// `raw_state` points at `Bun__ttyStateSize()` zeroed bytes of any
/// alignment. `mode` is 0 for normal, 1 for raw, 2 for io. `drain` must be 0 for the master of a pseudo
/// terminal, where waiting for the output to drain deadlocks. Returns 0 or the `errno`.
int Bun__ttySetMode(int fd, int mode, void *raw_state, int drain)
{
    MiscTtyState state;
    memcpy(&state, raw_state, sizeof(state));
    int error = misc_tty_set_mode(fd, mode, &state, drain ? TCSADRAIN : TCSANOW);
    memcpy(raw_state, &state, sizeof(state));
    return error;
}

/// `prefix`, `middle` and `suffix` as the message of an error with a code. Takes `middle`.
static LkValue misc_error_about(JSContext *ctx, uint16_t code, const char *prefix, JSValue middle, const char *suffix)
{
    if (JS_IsException(middle))
        return LK_EMPTY;
    JSValue text = JS_ConcatString3(ctx, prefix, middle, suffix);
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, lk_decode(lk_own(ctx, text)), &view))
        return LK_EMPTY;
    BunString message = {
        .tag = LK_BUN_STRING_SLICE,
        .impl.encoded = {
            .ptr = (const unsigned char *)((uintptr_t)view.characters | (view.is_16_bit ? LK_SLICE_UTF16 : 0)),
            .len = view.length,
        },
    };
    return Bun__createErrorWithCode(ctx, code, &message);
}

#define MISC_NOT_IMPORTED "': it isn't in this executable. Import it by name somewhere in your program to keep it."

/// What `--keep` takes for a feature that a cut leaves out of some programs (`src/lokma/cut/features.rs`). A cut runtime
/// does not count as trimmed.
static const char *misc_name_to_keep(const MiscFeature *feature)
{
    return feature->trim_name_length == 2 && !memcmp(feature->trim_name, "s3", 2) ? "Bun.s3" : NULL;
}

LkValue Bun__throwForRemovedFeature(JSContext *ctx, uint16_t feature)
{
    MiscFeature described = Bun__RemovableFeature__describe(feature);
    int text_length = (int)described.text_length;
    int name_length = (int)described.trim_name_length;
    char *message = NULL;
    int length;
    const char *keep = Lokma__valueThatKeeps(feature);
    if (keep) {
        length = asprintf(&message, "%.*s was left out of this executable because the program doesn't ask for it by name.%s%s",
            text_length, described.text, *keep ? " To keep it, build with --keep=" : " To keep it, build with --no-trim and without --sealed.", keep);
    } else if (described.removal == MISC_REMOVAL_REQUESTED) {
        length = asprintf(&message, "%.*s isn't in this executable: it was built with compile.trim.remove in Bun.build().",
            text_length, described.text);
    } else if (!described.is_trimmed) {
        const char *name = misc_name_to_keep(&described);
        length = asprintf(&message, "This executable was built without %.*s.%s%s", text_length, described.text, name ? " To keep it, build with --keep=" : "", name ? name : "");
    } else if (Lokma__wasTrimmedByItself()) {
        length = asprintf(&message, "%.*s was left out of this executable, because nothing in the program asks for it by name. A name known only at run time, as in object[key]() or eval(text), does not count. Build with --no-trim (trim: false in Bun.build()) to keep everything, or with --keep and its name to keep this.",
            text_length, described.text);
    } else {
        length = asprintf(&message, "%.*s was removed by --trim because your code never uses it by name. A name known only at run time, as in object[key]() or eval(text), does not count. To keep it, %s%.*s%s",
            text_length, described.text,
            name_length ? "add \"" : "use it by name somewhere in your code.",
            name_length, described.trim_name,
            name_length ? "\" to compile.trim.allow in Bun.build()." : "");
    }
    if (length < 0) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    JSValue error = lk_error_with_code(ctx, "ERR_FEATURE_REMOVED", message);
    free(message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// Throws for a part that a cut left out and that has no feature: `part` is what the message calls it, `keep` the value of
/// `--keep` that brings it back.
LkValue Lokma__throwForPart(JSContext *ctx, const char *part, const char *keep)
{
    char *message = NULL;
    if (asprintf(&message, "%s was left out of this executable because the program doesn't ask for it by name. To keep it, build with --keep=%s", part, keep) < 0) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    JSValue error = lk_error_with_code(ctx, "ERR_FEATURE_REMOVED", message);
    free(message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

bool Bun__throwIfModuleIsRemoved(JSContext *ctx, uint16_t feature, const uint8_t *specifier, size_t length, uint16_t code)
{
    if (Bun__RemovableFeature__describe(feature).removal == MISC_REMOVAL_PRESENT)
        return false;
    LkValue error = misc_error_about(ctx, code, "Cannot load '", lk_new_utf8(ctx, (const char *)specifier, length), MISC_NOT_IMPORTED);
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
    return true;
}

static uint16_t misc_unit_at(const LkStringView *view, size_t i)
{
    if (i >= view->length)
        return 0;
    return view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
}

static bool misc_starts_with(const LkStringView *view, const char *ascii)
{
    for (size_t i = 0; ascii[i]; i++)
        if (misc_unit_at(view, i) != (uint8_t)ascii[i])
            return false;
    return true;
}

/// Whether there is something at this path, with or without a query behind it.
static bool misc_file_is_there(const char *path)
{
    if (!access(path, F_OK))
        return true;
    const char *query = strchr(path, '?');
    char *shorter = query ? strndup(path, query - path) : NULL;
    bool is_there = shorter && !access(shorter, F_OK);
    free(shorter);
    return is_there;
}

/// The error for a module that this executable does not load. A program takes the codes `MODULE_NOT_FOUND` and
/// `ERR_MODULE_NOT_FOUND` for "there is no such file" and goes on without it. So a file that is there, and code in a URL, has
/// another code if a build without its parser refuses it, and a line on stderr.
LkValue Bun__createModuleNotCompiledInError(JSContext *ctx, uint16_t code, const BunString *specifier)
{
    JSValue name = lk_from_bun(ctx, specifier);
    LkStringView view;
    if (JS_IsException(name) || !lk_view(ctx, lk_decode(lk_own(ctx, js_dup(name))), &view)) {
        JS_FreeValue(ctx, name);
        return LK_EMPTY;
    }
    bool is_path = misc_starts_with(&view, "/")
        || (view.length > 2 && misc_unit_at(&view, 1) == ':' && (misc_unit_at(&view, 2) == '/' || misc_unit_at(&view, 2) == '\\'));
    if (!is_path && !misc_starts_with(&view, "data:") && !misc_starts_with(&view, "blob:"))
        return misc_error_about(ctx, code, "Cannot load '", name, MISC_NOT_IMPORTED);
    if (Bun__isCodeGenerationFromStringsStrictByFlags()) {
        JS_FreeValue(ctx, name);
        return Bun__createCodeGenerationFromStringsError(ctx);
    }
    static const char *const misc_advice[] = {
        "': it isn't in this executable, which only runs code that was compiled into it. Pass the file to bun compile as another entry point, or build with --aot-allow-code-from-disk.",
        "': it isn't in this executable, which only runs code that was compiled into it. Pass the file to the build as another entry point, or build with --keep=build:transpiler to load code from disk.",
        "': it isn't in this executable, which only runs code that was compiled into it. Pass the file to bun compile as another entry point, or build with --aot-allow-code-from-disk.",
        "': it isn't in this executable, which only runs code that was compiled into it. Pass the file to the build as another entry point, or build with --keep=build:transpiler and --aot-allow-code-from-disk to load code from disk.",
    };
    int needs = Lokma__whatCodeFromDiskNeeds() & 3;
    const char *file = needs == 1 ? JS_ToCString(ctx, name) : NULL;
    bool is_refused = file && (!is_path || misc_file_is_there(file));
    JS_FreeCString(ctx, file);
    if (!is_refused)
        return misc_error_about(ctx, code, "Cannot load '", name, misc_advice[needs]);
    JSValue text = JS_ConcatString3(ctx, "Cannot load '", name, misc_advice[needs]);
    const char *message = JS_IsException(text) ? NULL : JS_ToCString(ctx, text);
    JS_FreeValue(ctx, text);
    if (!message)
        return LK_EMPTY;
    lk_error_say_refused_file(message);
    JSValue error = lk_error_with_code(ctx, "ERR_FEATURE_REMOVED", message);
    JS_FreeCString(ctx, message);
    return JS_IsException(error) ? LK_EMPTY : lk_own(ctx, error);
}

static void misc_write_error(const void *text, size_t length)
{
    struct pollfd standard_error = { STDERR_FILENO, POLLOUT, 0 };
    if (poll(&standard_error, 1, 0) > 0)
        (void)!write(STDERR_FILENO, text, length);
}

static void misc_write_error_text(const char *text)
{
    misc_write_error(text, strlen(text));
}

/// The end of a program that entered code which was removed from its executable.
__attribute__((noreturn)) void Bun__abortForRemovedFeature(uint16_t feature)
{
    MiscFeature described = Bun__RemovableFeature__describe(feature);
    const char *be_bun = getenv("BUN_BE_BUN");
    bool acts_as_bun = be_bun && *be_bun;
    misc_write_error_text(acts_as_bun ? "error: BUN_BE_BUN is set, but this executable doesn't include "
            : described.is_trimmed ? "error: --trim removed "
                                   : "error: This executable doesn't include ");
    misc_write_error(described.text, described.text_length);
    if (acts_as_bun) {
        misc_write_error_text(". Run bun instead.\n");
        _exit(70);
    }
    misc_write_error_text(described.is_trimmed ? " from this executable, but the program needs it." : ", but the program needs it.");
    if (described.is_trimmed && Lokma__wasTrimmedByItself())
        misc_write_error_text(" Build with --no-trim to keep everything.");
    if (described.removal == MISC_REMOVAL_REQUESTED) {
        misc_write_error_text(" It is listed in compile.trim.remove.\n");
        _exit(70);
    }
    misc_write_error_text(getenv("BUN_OPTIONS") ? " An option in BUN_OPTIONS may be the cause. If not, this is a bug in Bun." : " This is a bug in Bun.");
    misc_write_error_text(" Please report it with this number: ");
    char digits[24];
    snprintf(digits, sizeof(digits), "%u", feature);
    misc_write_error_text(digits);
    for (int i = 0; i < 2; i++) {
        intptr_t offset = Bun__placeInRemovedCode[i];
        if (!offset)
            continue;
        uintptr_t magnitude = offset < 0 ? -(uintptr_t)offset : (uintptr_t)offset;
        snprintf(digits, sizeof(digits), "%s%" PRIxPTR, offset < 0 ? "-0x" : "+0x", magnitude);
        misc_write_error_text(digits);
    }
    misc_write_error_text("\n");
    _exit(70);
}
