#include "../realm.h"

/// `FfiSlice<u8>` of src/bun_core/ffi.rs.
typedef struct ProcessEnvBytes {
    const char *data;
    size_t length;
} ProcessEnvBytes;

/// `FfiSlice<[SharedString; 2]>`: names and values.
typedef struct ProcessEnvPairs {
    LkStringImpl *const (*data)[2];
    size_t length;
} ProcessEnvPairs;

size_t Bun__getEnvCount(JSContext *ctx);
ProcessEnvBytes Bun__getEnvKeyAt(JSContext *ctx, size_t index);
void Bun__getEnvValueAt(JSContext *ctx, size_t index, EncodedSlice *value);
void Bun__setEnvValue(JSContext *ctx, const BunString *name, const BunString *value);
void Bun__setTLSRejectUnauthorizedValue(int32_t value);
void Bun__setVerboseFetchValue(int32_t value);
void Bun__VM__restoreTestTimeZone(void *bun_vm);
bool JSGlobalObject__setTimeZone(JSContext *ctx, const EncodedSlice *time_zone);
bool Bun__isMainThreadVM(void);
void Bun__Process__emitWarning(JSContext *ctx, LkValue warning, LkValue type, LkValue code, LkValue ctor);
JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message);
extern bool Bun__Node__ProcessPendingDeprecation;
extern bool isBunTest;

/// The variables that native code follows. From PROCESS_ENV_FIRST_PROXY on `fetch` reads them, from the map of Rust.
enum {
    PROCESS_ENV_TIME_ZONE,
    PROCESS_ENV_REJECT_UNAUTHORIZED,
    PROCESS_ENV_VERBOSE_FETCH,
    PROCESS_ENV_FIRST_PROXY,
    PROCESS_ENV_FOLLOWED_COUNT = PROCESS_ENV_FIRST_PROXY + 8,
};

static const char *const process_env_followed[PROCESS_ENV_FOLLOWED_COUNT] = {
    "TZ", "NODE_TLS_REJECT_UNAUTHORIZED", "BUN_CONFIG_VERBOSE_FETCH",
    "ALL_PROXY", "all_proxy", "HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "NO_PROXY", "no_proxy",
};

/// NULL stands for an empty text.
typedef struct ProcessEnvVariable {
    LkStringImpl *name;
    LkStringImpl *value;
} ProcessEnvVariable;

/// The variables of the threads that `SHARE_ENV` joins, in the order they were first set. The threads end in any order.
typedef struct SharedEnvStore {
    _Atomic uint32_t references;
    js_mutex_t lock;
    ProcessEnvVariable *variables;
    size_t count;
    size_t capacity;
} SharedEnvStore;

/// An object `process.env`.
///
/// The engine writes to an ordinary property without asking the class. So the variables are the properties of `values`,
/// an object that script never gets. With a `store` they are there, and `values` has only what is no variable.
typedef struct ProcessEnv {
    JSValue values;
    SharedEnvStore *store;
    /// Whether a write to BUN_CONFIG_VERBOSE_FETCH still changes what `fetch` prints: until it is deleted.
    bool follows_verbose_fetch;
    /// The new property that the prototypes are being asked about, so that its creation does not ask them again.
    JSAtom passed_on;
} ProcessEnv;

typedef struct ProcessEnvRuntime {
    bool ready;
    JSClassID class_id;
    JSAtom followed[PROCESS_ENV_FOLLOWED_COUNT];
} ProcessEnvRuntime;

typedef struct ProcessEnvRealm {
    bool ready;
    JSValue object;
    bool has_warned;
} ProcessEnvRealm;

static LkStringImpl *process_env_ref(LkStringImpl *text)
{
    if (text)
        lk_impl_ref(text);
    return text;
}

static void process_env_deref(LkStringImpl *text)
{
    if (text)
        lk_impl_deref(text);
}

/// A copy that every thread may read. A text that is not ASCII can still be all 8-bit.
static LkStringImpl *process_env_copy(LkStringView view)
{
    if (!view.length)
        return NULL;
    LkStringImpl *copy = lk_impl_create(view.characters, view.length, view.is_16_bit);
    if (!copy)
        abort();
    return copy;
}

static bool process_env_is(const LkStringImpl *text, LkStringView view)
{
    size_t length = text ? text->length : 0;
    if (length != view.length)
        return false;
    if (!length)
        return true;
    bool is_16_bit = !(atomic_load_explicit(&text->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT);
    if (is_16_bit == view.is_16_bit)
        return !memcmp(text->characters, view.characters, length << is_16_bit);
    const uint8_t *narrow = is_16_bit ? view.characters : text->characters;
    const uint16_t *wide = is_16_bit ? text->characters : view.characters;
    for (size_t i = 0; i < length; i++)
        if (narrow[i] != wide[i])
            return false;
    return true;
}

static JSValue process_env_text(JSContext *ctx, const LkStringImpl *text)
{
    if (!text)
        return js_empty_string(ctx->rt);
    bool is_8_bit = atomic_load_explicit(&text->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT;
    return is_8_bit ? lk_new_latin1(ctx, text->characters, text->length) : lk_new_utf16(ctx, text->characters, text->length);
}

static SharedEnvStore *process_env_store_create(void)
{
    SharedEnvStore *store = calloc(1, sizeof(*store));
    if (!store)
        abort();
    atomic_init(&store->references, 1);
    js_mutex_init(&store->lock);
    return store;
}

static void process_env_store_ref(SharedEnvStore *store)
{
    atomic_fetch_add_explicit(&store->references, 1, memory_order_relaxed);
}

void Bun__SharedEnvStore__deref(SharedEnvStore *store)
{
    if (atomic_fetch_sub_explicit(&store->references, 1, memory_order_acq_rel) != 1)
        return;
    for (size_t i = 0; i < store->count; i++) {
        process_env_deref(store->variables[i].name);
        process_env_deref(store->variables[i].value);
    }
    free(store->variables);
    js_mutex_destroy(&store->lock);
    free(store);
}

/// With the lock held.
static ProcessEnvVariable *process_env_store_find(SharedEnvStore *store, LkStringView name)
{
    for (size_t i = 0; i < store->count; i++)
        if (process_env_is(store->variables[i].name, name))
            return &store->variables[i];
    return NULL;
}

/// False if there is no such variable. The caller owns the value.
static bool process_env_store_get(SharedEnvStore *store, LkStringView name, LkStringImpl **value)
{
    js_mutex_lock(&store->lock);
    ProcessEnvVariable *found = process_env_store_find(store, name);
    if (found)
        *value = process_env_ref(found->value);
    bool is_found = found;
    js_mutex_unlock(&store->lock);
    return is_found;
}

static void process_env_store_set(SharedEnvStore *store, LkStringView name, LkStringView value)
{
    LkStringImpl *copy = process_env_copy(value);
    LkStringImpl *previous = NULL;
    js_mutex_lock(&store->lock);
    ProcessEnvVariable *found = process_env_store_find(store, name);
    if (found) {
        previous = found->value;
        found->value = copy;
    } else {
        if (store->count == store->capacity) {
            store->capacity = store->capacity ? store->capacity * 2 : 32;
            store->variables = realloc(store->variables, sizeof(*store->variables) * store->capacity);
            if (!store->variables)
                abort();
        }
        store->variables[store->count++] = (ProcessEnvVariable){ process_env_copy(name), copy };
    }
    js_mutex_unlock(&store->lock);
    process_env_deref(previous);
}

static bool process_env_store_remove(SharedEnvStore *store, LkStringView name)
{
    ProcessEnvVariable removed = { 0 };
    js_mutex_lock(&store->lock);
    ProcessEnvVariable *found = process_env_store_find(store, name);
    if (found) {
        removed = *found;
        size_t after = store->variables + store->count - (found + 1);
        memmove(found, found + 1, sizeof(*found) * after);
        store->count--;
    }
    bool is_found = found;
    js_mutex_unlock(&store->lock);
    process_env_deref(removed.name);
    process_env_deref(removed.value);
    return is_found;
}

static void process_env_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ProcessEnvRealm *realm = opaque;
    if (realm->ready)
        JS_MarkValue(rt, realm->object, mark);
}

static void process_env_realm_release(JSRuntime *rt, void *opaque)
{
    ProcessEnvRealm *realm = opaque;
    if (!realm->ready)
        return;
    JSValue object = realm->object;
    realm->object = JS_UNDEFINED;
    JS_FreeValueRT(rt, object);
}

static const LkStateOps process_env_realm_ops = {
    .size = sizeof(ProcessEnvRealm),
    .mark = process_env_realm_mark,
    .release = process_env_realm_release,
};

static ProcessEnvRealm *process_env_realm(JSContext *ctx)
{
    ProcessEnvRealm *realm = lk_state(lk_realm_default(ctx), LK_UNIT_PROCESS_ENV, &process_env_realm_ops);
    if (!realm->ready) {
        realm->ready = true;
        realm->object = JS_UNDEFINED;
    }
    return realm;
}

static void process_env_runtime_release(JSRuntime *rt, void *opaque)
{
    ProcessEnvRuntime *state = opaque;
    for (int i = 0; i < PROCESS_ENV_FOLLOWED_COUNT; i++) {
        JS_FreeAtomRT(rt, state->followed[i]);
        state->followed[i] = JS_ATOM_NULL;
    }
}

static const LkStateOps process_env_runtime_ops = {
    .size = sizeof(ProcessEnvRuntime),
    .release = process_env_runtime_release,
};

static ProcessEnvRuntime *process_env_runtime(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_PROCESS_ENV, &process_env_runtime_ops);
}

/// NULL for another object.
static ProcessEnv *process_env_of(JSRuntime *rt, JSValueConst object)
{
    ProcessEnvRuntime *state = process_env_runtime(rt);
    return state->ready ? JS_GetOpaque(object, state->class_id) : NULL;
}

/// `process.env` takes no accessor from a program, but `spyOn()` puts one on a variable and takes it away again. True if
/// this wrote the property: `object` is the `process.env` of a thread that shares no variables, and the property is an
/// accessor or becomes one.
bool lk_process_env_force(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (!env || env->store)
        return false;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, env->values, name);
    if (found < 0)
        return true;
    bool was_accessor = found && (descriptor.flags & JS_PROP_GETSET);
    if (found)
        js_free_desc(ctx, &descriptor);
    if (!was_accessor && !(flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)))
        return false;
    JS_DefineProperty(ctx, env->values, name, value, getter, setter, flags);
    return true;
}

/// The place in `process_env_followed`, or PROCESS_ENV_FOLLOWED_COUNT.
static int process_env_followed_index(JSRuntime *rt, JSAtom name)
{
    ProcessEnvRuntime *state = process_env_runtime(rt);
    int index = 0;
    while (index < PROCESS_ENV_FOLLOWED_COUNT && state->followed[index] != name)
        index++;
    return index;
}

static bool process_env_text_is(const LkStringView *text, const char *expected)
{
    return !text->is_16_bit && text->length == strlen(expected) && !memcmp(text->characters, expected, text->length);
}

static EncodedSlice process_env_slice(LkStringView text)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)text.characters | (text.is_16_bit ? LK_SLICE_UTF16 : 0)), text.length };
}

/// The time zone is that of all threads, so a worker does not change it.
static bool process_env_tell(JSContext *ctx, int index, JSValueConst value)
{
    bool is_deleted = JS_IsUndefined(value);
    LkStringView text = { "", 0, false };
    if (!is_deleted && !lk_view(ctx, value, &text))
        return false;
    if (index == PROCESS_ENV_TIME_ZONE) {
        if (!Bun__isMainThreadVM())
            return true;
        if (is_deleted && isBunTest) {
            Bun__VM__restoreTestTimeZone(lk_context(ctx)->bun_vm);
        } else if (text.length < 32) {
            EncodedSlice zone = process_env_slice(text);
            JSGlobalObject__setTimeZone(ctx, &zone);
        }
    } else if (index == PROCESS_ENV_REJECT_UNAUTHORIZED) {
        Bun__setTLSRejectUnauthorizedValue(!process_env_text_is(&text, "0"));
    } else if (index == PROCESS_ENV_VERBOSE_FETCH) {
        bool is_on = process_env_text_is(&text, "1") || process_env_text_is(&text, "true");
        Bun__setVerboseFetchValue(is_on ? 1 : process_env_text_is(&text, "curl") ? 2 : 0);
    } else {
        const char *literal = process_env_followed[index];
        BunString name = { .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)literal, strlen(literal) } };
        BunString written = { .tag = is_deleted ? LK_BUN_STRING_DEAD : LK_BUN_STRING_EMPTY };
        if (text.length)
            written = (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = process_env_slice(text) };
        Bun__setEnvValue(ctx, &name, &written);
    }
    return !JS_HasException(ctx);
}

/// What native code does when a variable that it follows changes. `value` is a string, or `undefined` for one that is
/// deleted. False with an exception pending.
static bool process_env_apply(JSContext *ctx, int index, JSValueConst value)
{
    if (index == PROCESS_ENV_FOLLOWED_COUNT)
        return true;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool is_told = process_env_tell(ctx, index, value);
    lk_scope_close(runtime, mark);
    return is_told;
}

/// `value` as the string that a variable holds. The warning of `--pending-deprecation` comes once in a realm.
static JSValue process_env_coerce(JSContext *ctx, JSValueConst value)
{
    ProcessEnvRealm *realm = process_env_realm(ctx);
    if (Bun__Node__ProcessPendingDeprecation && !realm->has_warned && !JS_IsString(value) && !JS_IsNumber(value) && !JS_IsBool(value)) {
        static const char message[] = "Assigning any value other than a string, number, or boolean to a process.env property is deprecated. Please make sure to convert the value to a string before setting process.env with it.";
        realm->has_warned = true;
        LkRuntime *runtime = lk_runtime(ctx);
        size_t mark = lk_scope_open(runtime);
        LkValue text = lk_own(ctx, JS_NewString(ctx, message));
        LkValue type = lk_own(ctx, JS_NewString(ctx, "DeprecationWarning"));
        LkValue code = lk_own(ctx, JS_NewString(ctx, "DEP0104"));
        if (text != LK_EMPTY && type != LK_EMPTY && code != LK_EMPTY)
            Bun__Process__emitWarning(lk_realm_default(ctx), text, type, code, LK_UNDEFINED);
        lk_scope_close(runtime, mark);
        if (JS_HasException(ctx))
            return JS_EXCEPTION;
    }
    if (JS_IsSymbol(value))
        return JS_ThrowTypeError(ctx, "Cannot convert a symbol to a string");
    return JS_ToString(ctx, value);
}

static bool process_env_is_variable(JSContext *ctx, JSAtom name)
{
    return JS_AtomGetKind(ctx, name) == JS_ATOM_KIND_STRING;
}

/// The characters live as long as `*text`, which the caller owns.
static bool process_env_view(JSContext *ctx, JSAtom name, JSValue *text, LkStringView *view)
{
    *text = JS_AtomToString(ctx, name);
    if (JS_IsException(*text))
        return false;
    if (lk_view(ctx, *text, view))
        return true;
    JS_FreeValue(ctx, *text);
    return false;
}

static int process_env_get_own(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (env->store && process_env_is_variable(ctx, name)) {
        JSValue text;
        LkStringView view;
        LkStringImpl *value;
        if (!process_env_view(ctx, name, &text, &view))
            return -1;
        bool found = process_env_store_get(env->store, view, &value);
        JS_FreeValue(ctx, text);
        if (found) {
            JSValue made = descriptor ? process_env_text(ctx, value) : JS_UNDEFINED;
            process_env_deref(value);
            if (JS_IsException(made))
                return -1;
            if (descriptor)
                *descriptor = (JSPropertyDescriptor){ .flags = JS_PROP_C_W_E, .value = made, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED };
            return true;
        }
    }
    return JS_GetOwnProperty(ctx, descriptor, env->values, name);
}

/// The names of `store`, and then `*length` that are in `*names` already.
static int process_env_add_names_of_store(JSContext *ctx, SharedEnvStore *store, JSPropertyEnum **names, uint32_t *length)
{
    js_mutex_lock(&store->lock);
    size_t count = store->count;
    LkStringImpl **shared = malloc(sizeof(*shared) * (count + 1));
    if (!shared)
        abort();
    for (size_t i = 0; i < count; i++)
        shared[i] = process_env_ref(store->variables[i].name);
    js_mutex_unlock(&store->lock);
    JSPropertyEnum *all = js_mallocz(ctx, sizeof(*all) * (count + *length + 1));
    uint32_t filled = 0;
    bool is_complete = all;
    for (size_t i = 0; i < count; i++) {
        JSValue text = is_complete ? process_env_text(ctx, shared[i]) : JS_UNDEFINED;
        process_env_deref(shared[i]);
        if (!is_complete)
            continue;
        JSAtom atom = JS_IsException(text) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, text);
        JS_FreeValue(ctx, text);
        is_complete = atom != JS_ATOM_NULL;
        if (is_complete)
            all[filled++].atom = atom;
    }
    free(shared);
    if (!is_complete) {
        JS_FreePropertyEnum(ctx, all, filled);
        JS_FreePropertyEnum(ctx, *names, *length);
        return -1;
    }
    uint32_t total = filled;
    for (uint32_t i = 0; i < *length; i++) {
        uint32_t same = 0;
        while (same < filled && all[same].atom != (*names)[i].atom)
            same++;
        if (same < filled)
            JS_FreeAtom(ctx, (*names)[i].atom);
        else
            all[total++] = (*names)[i];
    }
    js_free(ctx, *names);
    *names = all;
    *length = total;
    return 0;
}

static int process_env_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *length, JSValueConst object)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (JS_GetOwnPropertyNames(ctx, names, length, env->values, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_PRIVATE_MASK) < 0)
        return -1;
    return env->store ? process_env_add_names_of_store(ctx, env->store, names, length) : 0;
}

static int process_env_delete(JSContext *ctx, JSValueConst object, JSAtom name)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    int index = process_env_followed_index(ctx->rt, name);
    if (index == PROCESS_ENV_VERBOSE_FETCH)
        env->follows_verbose_fetch = false;
    else if (!process_env_apply(ctx, index, JS_UNDEFINED))
        return -1;
    if (env->store && process_env_is_variable(ctx, name)) {
        JSValue text;
        LkStringView view;
        if (!process_env_view(ctx, name, &text, &view))
            return -1;
        process_env_store_remove(env->store, view);
        JS_FreeValue(ctx, text);
    }
    return JS_DeleteProperty(ctx, env->values, name, 0);
}

/// A new property meets what lies above `process.env`, as any new property does: a setter or a Proxy there takes the
/// value, and a read-only property refuses it. When nothing does, the engine creates the property on `object`, which
/// comes back through `process_env_define`.
static int process_env_pass_on(JSContext *ctx, ProcessEnv *env, JSValueConst object, JSAtom name, JSValueConst value, int flags)
{
    JSValue above = js_dup(JS_MKPTR(JS_TAG_OBJECT, JS_VALUE_GET_OBJ(object)->shape->proto));
    JSAtom outer = env->passed_on;
    env->passed_on = name;
    int result = JS_SetPropertyInternal2(ctx, above, name, js_dup(value), object, flags);
    env->passed_on = outer;
    JS_FreeValue(ctx, above);
    return result;
}

static int process_env_store_value(JSContext *ctx, SharedEnvStore *store, JSAtom name, JSValueConst value)
{
    JSValue text;
    LkStringView name_view;
    LkStringView value_view = { "", 0, false };
    if (!process_env_view(ctx, name, &text, &name_view))
        return -1;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool is_viewed = JS_IsUndefined(value) || lk_view(ctx, value, &value_view);
    if (is_viewed)
        process_env_store_set(store, name_view, value_view);
    lk_scope_close(runtime, mark);
    JS_FreeValue(ctx, text);
    return is_viewed ? true : -1;
}

/// `process.env[name] = value`, where `value` is a string already.
static int process_env_put(JSContext *ctx, JSValueConst object, ProcessEnv *env, JSAtom name, JSValueConst value, int flags, bool asks_above)
{
    int index = process_env_followed_index(ctx->rt, name);
    if (env->store)
        return process_env_apply(ctx, index, value) ? process_env_store_value(ctx, env->store, name, value) : -1;
    int exists = JS_GetOwnProperty(ctx, NULL, env->values, name);
    if (exists < 0)
        return -1;
    bool is_ordinary = index == PROCESS_ENV_FOLLOWED_COUNT || index == PROCESS_ENV_VERBOSE_FETCH;
    if (!exists && is_ordinary) {
        if (asks_above && JS_VALUE_GET_OBJ(object)->shape->proto)
            return process_env_pass_on(ctx, env, object, name, value, flags);
        if (!js_is_extensible(JS_VALUE_GET_OBJ(object)))
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "object is not extensible");
    }
    bool is_verbose_fetch = index == PROCESS_ENV_VERBOSE_FETCH;
    bool is_followed = !is_verbose_fetch || env->follows_verbose_fetch;
    if (is_followed && !process_env_apply(ctx, index, value))
        return -1;
    int attributes = JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE;
    if (is_verbose_fetch && is_followed && exists)
        attributes = JS_PROP_HAS_VALUE;
    return JS_DefineProperty(ctx, env->values, name, value, JS_UNDEFINED, JS_UNDEFINED, attributes);
}

/// With shared variables a symbol is an ordinary property of this thread, with the value as given.
static int process_env_assign_symbol(JSContext *ctx, JSValueConst object, ProcessEnv *env, JSAtom name, JSValueConst value, int flags)
{
    int exists = JS_GetOwnProperty(ctx, NULL, env->values, name);
    if (exists < 0)
        return -1;
    if (exists)
        return JS_SetPropertyInternal2(ctx, env->values, name, js_dup(value), env->values, flags);
    if (JS_VALUE_GET_OBJ(object)->shape->proto)
        return process_env_pass_on(ctx, env, object, name, value, flags);
    if (!js_is_extensible(JS_VALUE_GET_OBJ(object)))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "object is not extensible");
    return JS_DefinePropertyValue(ctx, env->values, name, js_dup(value), JS_PROP_C_W_E);
}

static int process_env_assign(JSContext *ctx, JSValueConst object, ProcessEnv *env, JSAtom name, JSValueConst value, int flags, bool asks_above)
{
    if (!process_env_is_variable(ctx, name)) {
        if (env->store)
            return process_env_assign_symbol(ctx, object, env, name, value, flags);
        JS_ThrowTypeError(ctx, "Cannot convert a symbol to a string");
        return -1;
    }
    if (name == JS_ATOM_empty_string && !env->store)
        return true;
    JSValue text = process_env_coerce(ctx, value);
    if (JS_IsException(text))
        return -1;
    int result = process_env_put(ctx, object, env, name, text, flags, asks_above);
    JS_FreeValue(ctx, text);
    return result;
}

/// A write to an object that only inherits from `process.env` is that object's: with the value as given, and without an
/// effect on the process.
static int process_env_set(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object)) {
        JSPropertyDescriptor held;
        int is_held = JS_GetOwnProperty(ctx, &held, env->values, name);
        if (is_held < 0)
            return -1;
        if (is_held) {
            bool is_spied_on = (held.flags & JS_PROP_GETSET) && process_env_followed_index(ctx->rt, name) == PROCESS_ENV_FOLLOWED_COUNT;
            js_free_desc(ctx, &held);
            if (is_spied_on) {
                JSValue text = process_env_coerce(ctx, value);
                return JS_IsException(text) ? -1 : JS_SetPropertyInternal2(ctx, env->values, name, text, receiver, flags);
            }
        }
        return process_env_assign(ctx, object, env, name, value, flags, true);
    }
    JSPropertyDescriptor descriptor;
    int found = process_env_get_own(ctx, &descriptor, object, name);
    if (found < 0)
        return -1;
    if (found) {
        bool is_writable = descriptor.flags & JS_PROP_WRITABLE;
        js_free_desc(ctx, &descriptor);
        if (!is_writable)
            return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    }
    JSObject *parent = found ? NULL : JS_VALUE_GET_OBJ(object)->shape->proto;
    JSValue next = parent ? js_dup(JS_MKPTR(JS_TAG_OBJECT, parent)) : JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(next))
        return -1;
    int result = JS_SetPropertyInternal2(ctx, next, name, js_dup(value), receiver, flags);
    JS_FreeValue(ctx, next);
    return result;
}

static int process_env_refuse(JSContext *ctx, const char *message)
{
    JSValue error = lk_error_with_code(ctx, "ERR_INVALID_OBJECT_DEFINE_PROPERTY", message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return -1;
}

/// Shared variables take a descriptor without a value: what it describes is a property of this thread then.
static int process_env_define_beside_store(JSContext *ctx, JSValueConst object, ProcessEnv *env, JSAtom name, JSValueConst value, int flags)
{
    if (process_env_is_variable(ctx, name)) {
        JSValue text;
        LkStringView view;
        LkStringImpl *existing;
        if (!process_env_view(ctx, name, &text, &view))
            return -1;
        bool found = process_env_store_get(env->store, view, &existing);
        if (found)
            process_env_store_remove(env->store, view);
        JS_FreeValue(ctx, text);
        if (found) {
            JSValue moved = process_env_text(ctx, existing);
            process_env_deref(existing);
            if (JS_IsException(moved) || JS_DefinePropertyValue(ctx, env->values, name, moved, JS_PROP_C_W_E) < 0)
                return -1;
        }
    }
    int exists = JS_GetOwnProperty(ctx, NULL, env->values, name);
    if (exists < 0)
        return -1;
    if (!exists && !js_is_extensible(JS_VALUE_GET_OBJ(object)))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "object is not extensible");
    return JS_DefineProperty(ctx, env->values, name, value, JS_UNDEFINED, JS_UNDEFINED, flags);
}

static int process_env_define(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET))
        return process_env_refuse(ctx, "'process.env' does not accept an accessor(getter/setter) descriptor");
    if (env->store) {
        if (!process_env_is_variable(ctx, name) || !(flags & JS_PROP_HAS_VALUE))
            return process_env_define_beside_store(ctx, object, env, name, value, flags);
    } else {
        const int wanted = JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE;
        if ((flags & wanted) != wanted)
            return process_env_refuse(ctx, "'process.env' only accepts a configurable, writable, and enumerable data descriptor");
    }
    return process_env_assign(ctx, object, env, name, value, flags, name != env->passed_on);
}

/// A variable whose setter alone is spied on has no getter and reads as `undefined`: without this function the engine would
/// call the getter that is missing.
static JSValue process_env_get(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst receiver)
{
    JSPropertyDescriptor descriptor;
    int found = process_env_get_own(ctx, &descriptor, object, name);
    if (found < 0)
        return JS_EXCEPTION;
    if (!found) {
        JSObject *parent = JS_VALUE_GET_OBJ(object)->shape->proto;
        if (!parent)
            return JS_UNDEFINED;
        JSValue above = js_dup(JS_MKPTR(JS_TAG_OBJECT, parent));
        JSValue inherited = JS_GetPropertyInternal(ctx, above, name, receiver, false);
        JS_FreeValue(ctx, above);
        return inherited;
    }
    if (!(descriptor.flags & JS_PROP_GETSET))
        return descriptor.value;
    JS_FreeValue(ctx, descriptor.setter);
    return JS_IsUndefined(descriptor.getter) ? JS_UNDEFINED : JS_CallFree(ctx, descriptor.getter, receiver, 0, NULL);
}

static const JSClassExoticMethods process_env_methods = {
    .get_own_property = process_env_get_own,
    .get_own_property_names = process_env_names,
    .delete_property = process_env_delete,
    .define_own_property = process_env_define,
    .get_property = process_env_get,
    .set_property = process_env_set,
};

static void process_env_finalizer(JSRuntime *rt, JSValueConst object)
{
    JSClassID id;
    ProcessEnv *env = JS_GetAnyOpaque(object, &id);
    if (!env)
        return;
    JS_FreeValueRT(rt, env->values);
    if (env->store)
        Bun__SharedEnvStore__deref(env->store);
    js_free_rt(rt, env);
}

static void process_env_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    JSClassID id;
    ProcessEnv *env = JS_GetAnyOpaque(object, &id);
    if (env)
        JS_MarkValue(rt, env->values, mark);
}

static JSClassID process_env_class(JSContext *ctx)
{
    ProcessEnvRuntime *state = process_env_runtime(ctx->rt);
    if (state->ready)
        return state->class_id;
    for (int i = 0; i < PROCESS_ENV_FOLLOWED_COUNT; i++) {
        state->followed[i] = JS_NewAtom(ctx, process_env_followed[i]);
        if (state->followed[i] == JS_ATOM_NULL)
            abort();
    }
    lk_register_internal_class(lk_runtime_of(ctx->rt), &state->class_id, &(JSClassDef){
        .class_name = "Object",
        .finalizer = process_env_finalizer,
        .gc_mark = process_env_mark,
        .exotic = (JSClassExoticMethods *)&process_env_methods,
    });
    state->ready = true;
    return state->class_id;
}

static JSValue process_env_create(JSContext *ctx, SharedEnvStore *store)
{
    JSContext *realm = lk_realm_default(ctx);
    ProcessEnv *env = js_mallocz(realm, sizeof(*env));
    if (!env)
        return JS_EXCEPTION;
    JSClassID class_id = process_env_class(realm);
    env->values = JS_NewObjectProto(realm, JS_NULL);
    JSValue object = JS_IsException(env->values) ? JS_EXCEPTION : JS_NewObjectProtoClass(realm, realm->class_proto[JS_CLASS_OBJECT], class_id);
    if (JS_IsException(object)) {
        JS_FreeValue(realm, env->values);
        js_free(realm, env);
        return object;
    }
    if (store)
        process_env_store_ref(store);
    env->store = store;
    JS_SetOpaque(object, env);
    return object;
}

/// Takes over `value`. The first of two variables with one name counts: names that are not UTF-8 can become the same text.
static bool process_env_add(JSContext *ctx, ProcessEnv *env, JSAtom name, JSValue value, int flags)
{
    int found = JS_IsException(value) || name == JS_ATOM_NULL ? -1 : JS_GetOwnProperty(ctx, NULL, env->values, name);
    if (found) {
        JS_FreeValue(ctx, value);
        return found > 0;
    }
    return JS_DefinePropertyValue(ctx, env->values, name, value, flags) >= 0;
}

/// The variables of the process. The three that native code follows in another way than the proxies come last, and are
/// there without being listed if the process does not have them. One that is empty reads as `undefined` until it is set.
static bool process_env_fill(JSContext *ctx, ProcessEnv *env)
{
    JSValue followed[PROCESS_ENV_FIRST_PROXY] = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    bool is_set[PROCESS_ENV_FIRST_PROXY] = { false };
    bool is_filled = true;
    size_t count = Bun__getEnvCount(ctx);
    for (size_t i = 0; is_filled && i < count; i++) {
        ProcessEnvBytes bytes = Bun__getEnvKeyAt(ctx, i);
        JSValue text = lk_new_utf8(ctx, bytes.data, bytes.length);
        JSAtom name = JS_IsException(text) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, text);
        JS_FreeValue(ctx, text);
        EncodedSlice slice = { NULL, 0 };
        Bun__getEnvValueAt(ctx, i, &slice);
        int index = process_env_followed_index(ctx->rt, name);
        if (index < PROCESS_ENV_FIRST_PROXY) {
            is_set[index] = true;
            followed[index] = slice.len ? lk_from_slice(ctx, slice) : JS_UNDEFINED;
            is_filled = !JS_IsException(followed[index]);
        } else {
            is_filled = process_env_add(ctx, env, name, lk_from_slice(ctx, slice), JS_PROP_C_W_E);
        }
        JS_FreeAtom(ctx, name);
    }
    for (int i = 0; i < PROCESS_ENV_FIRST_PROXY; i++) {
        JSAtom name = process_env_runtime(ctx->rt)->followed[i];
        int flags = JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | (is_set[i] ? JS_PROP_ENUMERABLE : 0);
        if (is_filled)
            is_filled = process_env_add(ctx, env, name, followed[i], flags);
        else
            JS_FreeValue(ctx, followed[i]);
    }
    env->follows_verbose_fetch = true;
    return is_filled;
}

/// `process.env`, which is made if nothing has read it yet. The caller owns the value.
JSValue lk_process_env(JSContext *ctx)
{
    ProcessEnvRealm *realm = process_env_realm(ctx);
    if (JS_IsUndefined(realm->object)) {
        JSContext *owner = lk_realm_default(ctx);
        JSValue object = process_env_create(owner, NULL);
        if (JS_IsException(object))
            return object;
        if (!process_env_fill(owner, process_env_of(ctx->rt, object))) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
        realm->object = object;
    }
    return js_dup(realm->object);
}

/// LK_EMPTY if nothing has read `process.env` yet.
LkValue Bun__ProcessEnv__ifCreated(JSContext *ctx)
{
    ProcessEnvRealm *realm = process_env_realm(ctx);
    return JS_IsUndefined(realm->object) ? LK_EMPTY : lk_own(ctx, js_dup(realm->object));
}

LkValue Bun__Process__getEnvObjectIfCreated(JSContext *ctx)
{
    return Bun__ProcessEnv__ifCreated(ctx);
}

/// Of a worker that was given its variables. They stand for those of the process: native code follows none of them until
/// it is written to.
void Bun__ProcessEnv__createFrom(JSContext *ctx, ProcessEnvPairs variables)
{
    ProcessEnvRealm *realm = process_env_realm(ctx);
    JSValue object = process_env_create(ctx, NULL);
    if (JS_IsException(object))
        return;
    ProcessEnv *env = process_env_of(ctx->rt, object);
    for (size_t i = 0; i < variables.length; i++) {
        JSValue text = process_env_text(ctx, variables.data[i][0]);
        JSAtom name = JS_IsException(text) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, text);
        JS_FreeValue(ctx, text);
        bool is_added = process_env_add(ctx, env, name, process_env_text(ctx, variables.data[i][1]), JS_PROP_C_W_E);
        JS_FreeAtom(ctx, name);
        if (!is_added)
            break;
    }
    JSValue previous = realm->object;
    realm->object = object;
    JS_FreeValue(ctx, previous);
}

/// Every variable of `env` that is listed, in a store of its own.
static SharedEnvStore *process_env_found_store(JSContext *ctx, ProcessEnv *env)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, env->values, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return NULL;
    SharedEnvStore *store = process_env_store_create();
    bool is_complete = true;
    for (uint32_t i = 0; is_complete && i < count; i++) {
        JSValue value = JS_GetProperty(ctx, env->values, names[i].atom);
        is_complete = !JS_IsException(value) && process_env_store_value(ctx, store, names[i].atom, value) >= 0;
        JS_FreeValue(ctx, value);
    }
    JS_FreePropertyEnum(ctx, names, count);
    if (is_complete)
        return store;
    Bun__SharedEnvStore__deref(store);
    return NULL;
}

/// The store that a worker with `SHARE_ENV` joins: that of this thread, or a new one with what its `process.env` has.
/// The object stays the same, so everything that holds it sees the shared variables. NULL with an exception pending.
SharedEnvStore *Bun__SharedEnvStore__ensure(JSContext *ctx)
{
    JSValue object = lk_process_env(ctx);
    if (JS_IsException(object))
        return NULL;
    ProcessEnv *env = process_env_of(ctx->rt, object);
    if (!env->store) {
        JSValue values = JS_NewObjectProto(ctx, JS_NULL);
        SharedEnvStore *store = JS_IsException(values) ? NULL : process_env_found_store(ctx, env);
        if (store) {
            JSValue previous = env->values;
            env->values = values;
            env->store = store;
            JS_FreeValue(ctx, previous);
        } else {
            JS_FreeValue(ctx, values);
        }
    }
    SharedEnvStore *store = env->store;
    if (store)
        process_env_store_ref(store);
    JS_FreeValue(ctx, object);
    return store;
}

void Bun__SharedEnvStore__join(SharedEnvStore *store, JSContext *ctx)
{
    ProcessEnvRealm *realm = process_env_realm(ctx);
    JSValue object = process_env_create(ctx, store);
    if (JS_IsException(object))
        abort();
    JSValue previous = realm->object;
    realm->object = object;
    JS_FreeValue(ctx, previous);
}

/// The realm of the next test file stays with the variables that its thread shares.
void lk_process_share_env(JSContext *to, JSContext *from)
{
    ProcessEnvRealm *realm = process_env_realm(from);
    ProcessEnv *env = JS_IsUndefined(realm->object) ? NULL : process_env_of(from->rt, realm->object);
    if (env && env->store)
        Bun__SharedEnvStore__join(env->store, to);
}

/// Whether the value is a `process.env`, which counts as a plain object where one is asked for.
bool lk_is_process_env(LkValue value)
{
    JSValueConst object = lk_decode(value);
    return JS_IsObject(object) && process_env_of(lk_thread_runtime->rt, object);
}
