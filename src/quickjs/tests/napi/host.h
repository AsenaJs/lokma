/// What `glue/napi.c` asks of the rest of Bun, for the tests of the units that load addons.
#ifndef LOKMA_TEST_NAPI_HOST_H
#define LOKMA_TEST_NAPI_HOST_H

typedef struct Queued {
    napi_env env;
    napi_finalize callback;
    void *data;
    void *hint;
} Queued;

static Queued queued[256];
static size_t queued_count;
static napi_env environments[64];
static size_t environment_count;
static bool script_is_allowed = true;
static bool addons_are_allowed = true;
static uint8_t code_generation;
static size_t reported_memory;
static int reported_errors;
static int untransferable;
_Atomic(size_t) Bun__napi_module_register_count;
_Atomic(size_t) Bun__process_dlopen_count;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    if (lk_impl_is_shared(impl)) {
        StringImplOwner *owner = (StringImplOwner *)impl;
        owner->owner.external.release(owner->owner.external.context, (void *)impl->characters, impl->length);
    }
    free(impl);
}

LkValue lk_private_symbol(JSRuntime *unused, LkPrivateName name)
{
    static JSValue symbols[LK_PRIVATE_COUNT];
    static bool made[LK_PRIVATE_COUNT];
    if (!made[name]) {
        symbols[name] = JS_NewPrivateSymbol(ctx, "private");
        made[name] = true;
    }
    return lk_peek(symbols[name]);
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    return bun_vm;
}

void Bun__VmHandle__release(const void *handle)
{
}

bool Bun__VmHandle__scriptAllowed(const void *handle)
{
    return script_is_allowed;
}

bool JSC__VM__executionForbidden(JSRuntime *unused)
{
    return false;
}

void JSC__VM__reportExtraMemory(JSRuntime *unused, size_t size)
{
    reported_memory += size;
}

void JSC__JSObject__markAsUntransferable(LkValue object, JSContext *context)
{
    untransferable++;
}

LkValue JSBuffer__prototype(JSContext *context)
{
    return js("Buffer.prototype");
}

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    reported_errors++;
}

void Bun__napi_register_cleanup_zig(napi_env env)
{
    environments[environment_count++] = env;
}

void Bun__napi_enqueue_finalizer(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback)
        return;
    NapiEnv__ref(env);
    queued[queued_count++] = (Queued){ env, callback, data, hint };
}

void Bun__napi_threadsafe_function_env_teardown(napi_env env, void *function)
{
    *(int *)function += 1;
}

void Bun__napi_run_finalizers_after_teardown_wait(napi_env env)
{
}

void Bun__napi_suppress_crash_on_abort_if_desired(void)
{
}

static size_t put_utf8(uint32_t point, uint8_t *out, size_t room)
{
    uint8_t bytes[4];
    size_t width = point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
    if (width > room)
        return 0;
    for (size_t i = width - 1; i > 0; i--, point >>= 6)
        bytes[i] = 0x80 | (point & 0x3f);
    bytes[0] = width == 1 ? point : (0xf00 >> width) | point;
    memcpy(out, bytes, width);
    return width;
}

static uint32_t next_point(const uint16_t *units, size_t length, size_t *at)
{
    uint32_t point = units[(*at)++];
    if (point >= 0xd800 && point <= 0xdfff) {
        if (point < 0xdc00 && *at < length && units[*at] >= 0xdc00 && units[*at] <= 0xdfff)
            point = 0x10000 + ((point - 0xd800) << 10) + (units[(*at)++] - 0xdc00);
        else
            point = 0xfffd;
    }
    return point;
}

size_t Bun__encoding__writeLatin1(const uint8_t *input, size_t length, uint8_t *out, size_t room, uint8_t encoding)
{
    size_t written = 0;
    for (size_t i = 0; i < length; i++) {
        if (encoding == NAPI_ENCODING_UTF8) {
            size_t width = put_utf8(input[i], out + written, room - written);
            if (!width)
                break;
            written += width;
        } else if (encoding == NAPI_ENCODING_UTF16LE) {
            if (written + 2 > room)
                break;
            out[written++] = input[i];
            out[written++] = 0;
        } else if (written < room) {
            out[written++] = input[i];
        }
    }
    return written;
}

size_t Bun__encoding__writeUTF16(const uint16_t *input, size_t length, uint8_t *out, size_t room, uint8_t encoding)
{
    size_t written = 0;
    if (encoding == NAPI_ENCODING_UTF16LE) {
        written = (length * 2 < room ? length * 2 : room) & ~(size_t)1;
        memcpy(out, input, written);
        return written;
    }
    for (size_t at = 0; at < length;) {
        if (encoding == NAPI_ENCODING_UTF8) {
            size_t width = put_utf8(next_point(input, length, &at), out + written, room - written);
            if (!width)
                break;
            written += width;
        } else {
            if (written == room)
                break;
            out[written++] = input[at++];
        }
    }
    return written;
}

size_t Bun__encoding__byteLengthLatin1AsUTF8(const uint8_t *input, size_t length)
{
    size_t size = length;
    for (size_t i = 0; i < length; i++)
        size += input[i] >> 7;
    return size;
}

size_t Bun__encoding__byteLengthUTF16AsUTF8(const uint16_t *input, size_t length)
{
    size_t size = 0;
    uint8_t scratch[4];
    for (size_t at = 0; at < length;)
        size += put_utf8(next_point(input, length, &at), scratch, sizeof(scratch));
    return size;
}

uint8_t Bun__codeGenerationFromStrings(void)
{
    return code_generation;
}

static bool is_main_thread = true;

bool Bun__isMainThreadVM(void)
{
    return is_main_thread;
}

int32_t Bun__addonNeedsGlibcOnMusl(const char *path, size_t path_length, uint8_t *soname, size_t soname_capacity)
{
    (void)path, (void)path_length, (void)soname, (void)soname_capacity;
    return 0;
}

bool Bun__VM__allowAddons(void *bun_vm)
{
    return addons_are_allowed;
}

bool Lokma__throwsWithoutNativeAddons(JSContext *ctx)
{
    (void)ctx;
    return false;
}

BunString Bun__resolveEmbeddedNodeFile(const BunString *path)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

bool Bun__loadLibrariesBesideAddon(const BunString *name, const BunString *written_path)
{
    return false;
}

BunString Bun__describeUnusableTmpdir(const BunString *path, bool is_written)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

BunString URL__pathFromFileURL(const BunString *url)
{
    const LkStringImpl *impl = url->impl.wtf;
    LkStringImpl *path = lk_impl_create((const char *)impl->characters + 7, impl->length - 7, false);
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = path };
}

void *CrashHandler__beginDlOpenAction(const char *path)
{
    return NULL;
}

void CrashHandler__endDlOpenAction(void *action)
{
}

bool Bun__JSValue__isAsyncContextFrame(LkValue value)
{
    return false;
}

LkValue lk_call_with_async_context(JSContext *context, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    return lk_call(context, function, this_value, argc, argv);
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "message", JS_NewString(context, message));
    JS_SetPropertyStr(context, error, "code", JS_NewString(context, code));
    return error;
}

static napi_status give_value(napi_env env, napi_value *result, JSValue value)
{
    *result = napi_hand(env, value);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_create_string_utf8(napi_env env, const char *characters, size_t length, napi_value *result)
{
    if (length == NAPI_AUTO_LENGTH)
        length = strlen(characters);
    return give_value(env, result, lk_new_utf8(env->ctx, characters, length));
}

napi_status napi_create_string_latin1(napi_env env, const char *characters, size_t length, napi_value *result)
{
    return give_value(env, result, lk_new_latin1(env->ctx, (const uint8_t *)characters, length));
}

napi_status napi_create_string_utf16(napi_env env, const char16_t *characters, size_t length, napi_value *result)
{
    return give_value(env, result, lk_new_utf16(env->ctx, characters, length));
}

napi_status napi_create_int32(napi_env env, int32_t value, napi_value *result)
{
    return give_value(env, result, JS_NewInt32(env->ctx, value));
}

napi_status napi_get_boolean(napi_env env, bool value, napi_value *result)
{
    return give_value(env, result, JS_NewBool(env->ctx, value));
}

napi_status napi_get_undefined(napi_env env, napi_value *result)
{
    return give_value(env, result, JS_UNDEFINED);
}

napi_status napi_create_array(napi_env env, napi_value *result)
{
    return give_value(env, result, JS_NewArray(env->ctx));
}

napi_status napi_open_handle_scope(napi_env env, napi_handle_scope *result)
{
    *result = NapiHandleScope__open(env, false);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_close_handle_scope(napi_env env, napi_handle_scope scope)
{
    NapiHandleScope__close(env, scope);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_open_escapable_handle_scope(napi_env env, napi_escapable_handle_scope *result)
{
    *result = NapiHandleScope__open(env, true);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_close_escapable_handle_scope(napi_env env, napi_escapable_handle_scope scope)
{
    NapiHandleScope__close(env, scope);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_escape_handle(napi_env env, napi_escapable_handle_scope scope, napi_value value, napi_value *result)
{
    if (!NapiHandleScope__escape(scope, (LkValue)(uintptr_t)value))
        return napi_set_last_error(env, napi_escape_called_twice);
    *result = value;
    return napi_set_last_error(env, napi_ok);
}

/// What the event loop does with the finalizers that wait.
static void run_queued(void)
{
    for (size_t i = 0; i < queued_count; i++) {
        Queued item = queued[i];
        void *scope = NapiHandleScope__open(item.env, false);
        item.callback(item.env, item.data, item.hint);
        Bun__napi_remove_finalizer(item.env, item.callback, item.hint, item.data);
        NapiHandleScope__close(item.env, scope);
        NapiEnv__deref(item.env);
    }
    queued_count = 0;
}

/// Collects, lets the notices run, and then what they have queued.
static void collect_and_finalize(void)
{
    for (int i = 0; i < 4; i++) {
        collect();
        size_t mark = lk_scope_open(runtime);
        lk_settle(runtime, mark);
        lk_scope_close(runtime, mark);
        run_queued();
    }
}

/// A function of the program that is called from the outermost scope, as the event loop calls one.
static bool program(const char *source)
{
    size_t mark = lk_scope_open(runtime);
    bool result = holds(source);
    lk_scope_close(runtime, mark);
    return result;
}

#endif
