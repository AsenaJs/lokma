/// What JavaScript sees: the object `WebAssembly` and its classes. The texts of the errors are those of the stock `bun`. The object is
/// made when a script asks for it for the first time.

static void JS_PRINTF_FORMAT_ATTR(4, 5) wasm_throw(JSContext *ctx, int class_id, bool with_place, const char *format, ...)
{
    JSRuntime *rt = ctx->rt;
    const CallFrame *frame = js_top_frame(rt);
    char text[512];
    JSThrowSite site;
    DynBuf message;
    JSValue error, string;
    va_list args;

    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, text);
    if (with_place) {
        size_t size = message.size;
        js_find_throw_site(ctx, &site);
        dbuf_putstr(&message, " (evaluating '");
        if (js_put_site_text(ctx, &site, &message))
            dbuf_putstr(&message, "')");
        else
            message.size = size;
    }
    if (dbuf_error(&message)) {
        dbuf_free(&message);
        JS_ThrowOutOfMemory(ctx);
        return;
    }
    error = JS_NewObjectProtoClass(ctx, ctx->class_proto[class_id], JS_CLASS_ERROR);
    if (JS_IsException(error)) {
        dbuf_free(&message);
        return;
    }
    string = JS_NewStringLen(ctx, (const char *)message.buf, message.size);
    dbuf_free(&message);
    if (JS_IsException(string) || JS_DefinePropertyValue(ctx, error, JS_ATOM_message, string, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return;
    }
    if ((!frame || !JS_GetFunctionBytecode(js_frame_function(frame))) && build_backtrace(ctx, error, JS_UNDEFINED, NULL, 0, 0, 0)) {
        JS_FreeValue(ctx, error);
        return;
    }
    JS_Throw(ctx, error);
}

static void *wasm_opaque(JSValueConst value, int class_id)
{
    return JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT && js_class_of(JS_VALUE_GET_OBJ(value)) == class_id ? js_fields(JS_VALUE_GET_OBJ(value), opaque) : NULL;
}

static const WasmFuncType *wasm_type_of(const WasmInstance *in, uint32_t index)
{
    return &WASM_LIST(in->module, types, WasmFuncType)[index];
}

/// The module goes when nobody uses it any more.
static void wasm_free_module(JSRuntime *rt, WasmModule *module)
{
    if (!module)
        return;
    if (module->is_shared) {
        JS_FreeWasmModule(module);
    } else if (--module->uses == 0) {
        js_free_rt(rt, module);
    }
}

static WasmModule *wasm_use_module(WasmModule *module)
{
    if (module->is_shared)
        __atomic_fetch_add(&module->uses, 1, __ATOMIC_RELAXED);
    else
        module->uses++;
    return module;
}

void JS_FreeWasmModule(JSWasmModule *module)
{
    if (module && __atomic_sub_fetch(&module->uses, 1, __ATOMIC_ACQ_REL) == 0)
        free(module);
}

static void wasm_module_finalizer(JSRuntime *rt, JSValueConst value)
{
    wasm_free_module(rt, js_fields(JS_VALUE_GET_OBJ(value), opaque));
}

static void wasm_instance_finalizer(JSRuntime *rt, JSValueConst value)
{
    JSObject *exports = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (exports)
        js_edge_drop(rt, JS_MKPTR(JS_TAG_OBJECT, exports));
}

static void wasm_instance_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    JSObject *exports = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (exports)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, exports), mark);
}

static void wasm_memory_finalizer(JSRuntime *rt, JSValueConst value)
{
    WasmMemory *memory = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (memory) {
        memory->object = NULL;
        WriteBarrier_destroy(rt, &memory->buffer);
        WriteBarrier_initialize(&memory->buffer, JS_UNDEFINED);
        wasm_release_memory(rt, memory, memory->room > 0);
    }
}

static void wasm_memory_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    WasmMemory *memory = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (memory)
        WriteBarrier_mark(rt, &memory->buffer, mark);
}

static void wasm_table_finalizer(JSRuntime *rt, JSValueConst value)
{
    WasmTable *table = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (!table)
        return;
    for (uint32_t i = 0; i < table->count; i++) {
        if (table->type != WASM_FUNCREF)
            WriteBarrier_destroy(rt, &table->u.values[i]);
        else if (table->u.funcs[i])
            wasm_drop_func(rt, table->u.funcs[i]);
    }
    js_free_rt(rt, table->u.funcs);
    js_free_rt(rt, table);
}

static void wasm_table_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const WasmTable *table = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (!table)
        return;
    for (uint32_t i = 0; i < table->count; i++) {
        if (table->type != WASM_FUNCREF)
            WriteBarrier_mark(rt, &table->u.values[i], mark);
        else if (table->u.funcs[i])
            JS_MarkValue(rt, wasm_self(table->u.funcs[i]->in), mark);
    }
}

static void wasm_global_finalizer(JSRuntime *rt, JSValueConst value)
{
    WasmGlobal *global = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (global) {
        if (wasm_is_reference(global->type))
            WriteBarrier_destroy(rt, &global->u.value);
        js_free_rt(rt, global);
    }
}

static void wasm_global_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const WasmGlobal *global = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (global && wasm_is_reference(global->type))
        WriteBarrier_mark(rt, &global->u.value, mark);
}

static void wasm_function_finalizer(JSRuntime *rt, JSValueConst value)
{
    WasmFunc *func = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (func) {
        if (!func->stays)
            func->object = NULL;
        wasm_drop_func(rt, func);
    }
}

static void wasm_function_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const WasmFunc *func = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (func)
        JS_MarkValue(rt, wasm_self(func->in), mark);
}

static void wasm_store_finalizer(JSRuntime *rt, JSValueConst value)
{
    WasmInstance *in = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (!in)
        return;
    for (uint32_t i = 0; i < in->held_count; i++)
        WriteBarrier_destroy(rt, &in->held[i]);
    for (uint32_t i = 0; i < in->module->imported_funcs; i++)
        WriteBarrier_destroy(rt, &in->links[i].callee);
    for (uint32_t i = 0; i < in->module->refs; i++)
        if (in->funcs[i].stays && in->funcs[i].object)
            js_edge_drop(rt, JS_MKPTR(JS_TAG_OBJECT, in->funcs[i].object));
    wasm_free_module(rt, in->module);
    js_realm_edge_drop(in->ctx);
    wasm_free_instance_block(rt, in);
}

static void wasm_store_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const WasmInstance *in = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    if (!in)
        return;
    for (uint32_t i = 0; i < in->held_count; i++)
        WriteBarrier_mark(rt, &in->held[i], mark);
    for (uint32_t i = 0; i < in->module->imported_funcs; i++)
        WriteBarrier_mark(rt, &in->links[i].callee, mark);
    for (uint32_t i = 0; i < in->module->refs; i++)
        if (in->funcs[i].stays && in->funcs[i].object)
            JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, in->funcs[i].object), mark);
    js_realm_edge_mark(rt, in->ctx, mark);
}

/// A call of an exported function by a script. It has no frame of its own.
static JSValue wasm_function_call(JSContext *ctx, JSValueConst object, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    WasmFunc *func = js_fields(JS_VALUE_GET_OBJ(object), opaque);
    WasmCall call = { .argc = argc, .argv = argv, .result = JS_UNDEFINED };

    return wasm_run(func->in, &func->in->defs[func->index], NULL, &call) ? JS_EXCEPTION : call.result;
}

/// The function object for a reference. There is one at a time, so that a function is equal to itself.
static JSValue wasm_function_object(WasmFunc *func)
{
    WasmInstance *in = func->in;
    JSContext *ctx = in->ctx;
    JSValue object, name;
    char digits[16];

    if (func->object)
        return js_dup(JS_MKPTR(JS_TAG_OBJECT, func->object));
    object = JS_NewObjectProtoClass(ctx, ctx->function_proto, JS_CLASS_WASM_FUNCTION);
    if (JS_IsException(object))
        return object;
    snprintf(digits, sizeof(digits), "%u", func->index);
    js_fields(JS_VALUE_GET_OBJ(object), opaque) = NULL;
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_length, js_int32(wasm_type_of(in, in->defs[func->index].type)->params), JS_PROP_CONFIGURABLE) < 0)
        goto fail;
    name = JS_NewString(ctx, digits);
    if (JS_IsException(name) || JS_DefinePropertyValue(ctx, object, JS_ATOM_name, name, JS_PROP_CONFIGURABLE) < 0)
        goto fail;
    js_fields(JS_VALUE_GET_OBJ(object), opaque) = func;
    wasm_hold_func(JS_VALUE_GET_OBJ(object), func);
    func->object = JS_VALUE_GET_OBJ(object);
    if (func->stays)
        js_edge_hold(ctx->rt, in->self, object);
    return object;
fail:
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

/// The value of a number. A NaN becomes the one that JavaScript has.
static JSValue wasm_number(JSContext *ctx, uint8_t type, uint64_t bits)
{
    double number;

    switch (type) {
    case WASM_I32:
        return js_int32((int32_t)bits);
    case WASM_I64:
        return JS_NewBigInt64(ctx, bits);
    case WASM_F32:
        number = wasm_f32(bits);
        break;
    default:
        number = wasm_f64(bits);
        break;
    }
    return js_number(number == number ? number : NAN);
}

/// What a slot holds, for JavaScript.
static JSValue wasm_to_js(WasmInstance *in, uint8_t type, uint64_t bits)
{
    if (type == WASM_FUNCREF)
        return bits ? wasm_function_object((WasmFunc *)(uintptr_t)bits) : JS_NULL;
    if (type == WASM_EXTERNREF)
        return js_dup(wasm_held(in->ctx->rt, bits));
    return wasm_number(in->ctx, type, bits);
}

static int wasm_number_from_js(JSContext *ctx, uint8_t type, JSValueConst value, uint64_t *bits)
{
    int32_t number32;
    int64_t number64;
    double number;

    switch (type) {
    case WASM_I32:
        if (JS_ToInt32(ctx, &number32, value))
            return -1;
        *bits = (uint32_t)number32;
        return 0;
    case WASM_I64:
        if (JS_ToBigInt64(ctx, &number64, value))
            return -1;
        *bits = number64;
        return 0;
    default:
        if (JS_ToFloat64(ctx, &number, value))
            return -1;
        *bits = type == WASM_F32 ? wasm_bits32((float)number) : wasm_bits64(number);
        return 0;
    }
}

/// The function that a value refers to. Not every value does: -1 with an exception.
static int wasm_func_from_js(JSContext *ctx, JSValueConst value, WasmFunc **func)
{
    *func = wasm_opaque(value, JS_CLASS_WASM_FUNCTION);
    if (*func || JS_IsNull(value))
        return 0;
    JS_ThrowTypeError(ctx, "Argument value did not match the reference type");
    return -1;
}

/// Writes a value of JavaScript into a slot of a piece that runs.
static int wasm_from_js(JSContext *ctx, WasmInstance *in, uint8_t type, JSValueConst value, uint64_t *bits)
{
    if (type == WASM_EXTERNREF)
        return wasm_hold(ctx, value, bits);
    if (type == WASM_FUNCREF) {
        WasmFunc *func;
        if (wasm_func_from_js(ctx, value, &func))
            return -1;
        *bits = (uintptr_t)func;
        return wasm_keep(in, func);
    }
    return wasm_number_from_js(ctx, type, value, bits);
}

/// An integer from 0 to 2^32 - 1, or a TypeError.
static int wasm_to_u32(JSContext *ctx, JSValueConst value, uint32_t *number)
{
    double given;

    if (JS_ToFloat64(ctx, &given, value))
        return -1;
    given = trunc(given);
    if (!(given >= 0 && given <= UINT32_MAX)) {
        JS_ThrowTypeError(ctx, "Expect an integer argument in the range: [0, 2^32 - 1]");
        return -1;
    }
    *number = given;
    return 0;
}

/// Reads a limit from a descriptor. Gives 1 if it is there, 0 if it is `undefined`.
static int wasm_read_limit(JSContext *ctx, JSValueConst descriptor, const char *name, uint32_t *number)
{
    JSValue value = JS_GetPropertyStr(ctx, descriptor, name);
    int status;

    if (JS_IsException(value))
        return -1;
    if (JS_IsUndefined(value))
        return 0;
    status = wasm_to_u32(ctx, value, number);
    JS_FreeValue(ctx, value);
    return status ? -1 : 1;
}

/// Memories and tables are counted with 32 bits. A descriptor may say so.
static int wasm_check_address(JSContext *ctx, JSValueConst descriptor, const char *of)
{
    JSValue value = JS_GetPropertyStr(ctx, descriptor, "address");
    const char *name;
    size_t length;
    bool is_known;

    if (JS_IsException(value))
        return -1;
    if (JS_IsUndefined(value))
        return 0;
    name = JS_ToCStringLen(ctx, &length, value);
    JS_FreeValue(ctx, value);
    if (!name)
        return -1;
    is_known = length == 3 && !memcmp(name, "i32", 3);
    if (!is_known)
        JS_ThrowTypeError(ctx, length == 3 && !memcmp(name, "i64", 3) ? "%s 'address' cannot be 'i64': memory64 is not supported" : "%s 'address' must be a string of value 'i32' or 'i64'", of);
    JS_FreeCString(ctx, name);
    return is_known ? 0 : -1;
}

/// `initial`, or `minimum` in its place, and `maximum`.
static int wasm_read_descriptor(JSContext *ctx, JSValueConst descriptor, const char *of, WasmLimits *limits)
{
    int has_initial = wasm_read_limit(ctx, descriptor, "initial", &limits->initial), has_minimum, has_maximum;
    uint32_t minimum;

    if (has_initial < 0)
        return -1;
    has_minimum = wasm_read_limit(ctx, descriptor, "minimum", &minimum);
    if (has_minimum < 0)
        return -1;
    if (has_minimum) {
        if (has_initial) {
            JS_ThrowTypeError(ctx, "%s 'initial' and 'minimum' options are specified at the same time", of);
            return -1;
        }
        limits->initial = minimum;
    } else if (!has_initial) {
        JS_ThrowTypeError(ctx, "Expect an integer argument in the range: [0, 2^32 - 1]");
        return -1;
    }
    has_maximum = wasm_read_limit(ctx, descriptor, "maximum", &limits->maximum);
    limits->has_maximum = has_maximum > 0;
    return has_maximum < 0 ? -1 : 0;
}

/// An object of one of the classes, empty until its state is in it.
static JSValue wasm_new_object(JSContext *ctx, JSValueConst new_target, int class_id)
{
    JSValue object = js_create_from_ctor(ctx, new_target, class_id);
    if (!JS_IsException(object))
        js_fields(JS_VALUE_GET_OBJ(object), opaque) = NULL;
    return object;
}

static JSValue wasm_new_module_object(JSContext *ctx, JSValueConst new_target, WasmModule *module)
{
    JSValue object = wasm_new_object(ctx, new_target, JS_CLASS_WASM_MODULE);

    if (JS_IsException(object)) {
        wasm_free_module(ctx->rt, module);
        return object;
    }
    js_fields(JS_VALUE_GET_OBJ(object), opaque) = module;
    return object;
}

static JSValue wasm_new_memory(JSContext *ctx, JSValueConst new_target, const WasmLimits *limits)
{
    JSValue object = wasm_new_object(ctx, new_target, JS_CLASS_WASM_MEMORY);
    WasmMemory *memory;

    if (JS_IsException(object))
        return object;
    memory = js_mallocz(ctx, sizeof(*memory));
    if (!memory)
        goto fail;
    *memory = (WasmMemory){ .data = wasm_nothing, .maximum = limits->maximum, .has_maximum = limits->has_maximum, .uses = 1 };
    WriteBarrier_initialize(&memory->buffer, JS_UNDEFINED);
    memory->object = JS_VALUE_GET_OBJ(object);
    js_fields(memory->object, opaque) = memory;
    if (limits->initial > WASM_MOST_PAGES || wasm_grow_memory(ctx, memory, limits->initial) < 0) {
        JS_ThrowOutOfMemory(ctx);
        goto fail;
    }
    memory->has_grown = false;
    wasm_charge(ctx, memory->size, WASM_BYTES);
    return object;
fail:
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

static JSValue wasm_new_table(JSContext *ctx, JSValueConst new_target, const WasmLimits *limits, uint8_t type, WasmFunc *func, JSValueConst value)
{
    JSValue object = wasm_new_object(ctx, new_target, JS_CLASS_WASM_TABLE);
    WasmTable *table;

    if (JS_IsException(object))
        return object;
    table = js_mallocz(ctx, sizeof(*table));
    if (!table)
        goto fail;
    table->object = JS_VALUE_GET_OBJ(object);
    table->type = type;
    table->has_maximum = limits->has_maximum;
    table->maximum = limits->maximum;
    js_fields(JS_VALUE_GET_OBJ(object), opaque) = table;
    if (wasm_grow_table(ctx->rt, table, limits->initial, func, value) < 0) {
        JS_ThrowOutOfMemory(ctx);
        goto fail;
    }
    wasm_charge(ctx, limits->initial, WASM_ENTRIES);
    return object;
fail:
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

/// Takes `value` over, which is the value of a reference, or whatever a number came from.
static JSValue wasm_new_global(JSContext *ctx, JSValueConst new_target, uint8_t type, bool is_mutable, uint64_t bits, JSValue value)
{
    JSValue object = wasm_new_object(ctx, new_target, JS_CLASS_WASM_GLOBAL);
    WasmGlobal *global;

    if (JS_IsException(object)) {
        JS_FreeValue(ctx, value);
        return object;
    }
    global = js_mallocz(ctx, sizeof(*global));
    if (!global) {
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    global->object = JS_VALUE_GET_OBJ(object);
    global->type = type;
    global->is_mutable = is_mutable;
    js_fields(JS_VALUE_GET_OBJ(object), opaque) = global;
    if (wasm_is_reference(type)) {
        WriteBarrier_initialize(&global->u.value, JS_UNDEFINED);
        WriteBarrier_setOwned(ctx->rt, &global->u.value, global->object, value);
    } else {
        global->u.number.bits = bits;
        JS_FreeValue(ctx, value);
    }
    return object;
}

typedef struct WasmBytes {
    const uint8_t *data;
    size_t size;
    uint8_t *copy;
} WasmBytes;

static int wasm_check_bytes(JSContext *ctx, JSValueConst value)
{
    JSClassID id = JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT ? js_class_of(JS_VALUE_GET_OBJ(value)) : 0;

    if (id == JS_CLASS_ARRAY_BUFFER || id == JS_CLASS_SHARED_ARRAY_BUFFER || id == JS_CLASS_DATAVIEW || is_typed_array(id))
        return 0;
    js_throw_evaluating(ctx, "first argument must be an ArrayBufferView or an ArrayBuffer");
    return -1;
}

/// The bytes of an ArrayBuffer or a view. Memory that another thread can write is copied first.
static int wasm_get_bytes(JSContext *ctx, JSValueConst value, WasmBytes *bytes)
{
    JSObject *p = JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(value) : NULL;
    const JSArrayBuffer *buffer = NULL;

    *bytes = (WasmBytes){ 0 };
    if (wasm_check_bytes(ctx, value))
        return -1;
    if (p && (js_class_of(p) == JS_CLASS_ARRAY_BUFFER || js_class_of(p) == JS_CLASS_SHARED_ARRAY_BUFFER)) {
        buffer = js_fields(p, array_buffer);
        bytes->data = buffer->data;
        bytes->size = buffer->byte_length;
    } else if (p && is_typed_array(js_class_of(p))) {
        buffer = js_fields(js_fields(p, typed_array)->buffer, array_buffer);
        if (!typed_array_is_oob(p)) {
            bytes->data = buffer->data + js_fields(p, typed_array)->offset;
            bytes->size = (size_t)js_elements_length(p) << typed_array_size_log2(js_class_of(p));
        }
    } else {
        const JSTypedArray *view = js_fields(p, typed_array);
        buffer = js_fields(view->buffer, array_buffer);
        if (!dataview_is_oob(p)) {
            bytes->data = buffer->data + view->offset;
            bytes->size = view->track_rab ? (size_t)buffer->byte_length - view->offset : view->length;
        }
    }
    if (buffer->shared && bytes->size) {
        bytes->copy = js_malloc(ctx, bytes->size);
        if (!bytes->copy)
            return -1;
        memcpy(bytes->copy, bytes->data, bytes->size);
        bytes->data = bytes->copy;
    }
    return 0;
}

/// Whether the host lets this realm make code. If not, there is an exception.
static bool wasm_may_compile(JSContext *ctx)
{
    if (likely(!ctx->wasm_is_forbidden))
        return true;
    wasm_throw(ctx, JS_CLASS_WASM_COMPILE_ERROR, true, "Wasm code generation disallowed by embedder");
    return false;
}

/// What a module is compiled with. `constants` is the name of the module whose imports are strings, or NULL, and belongs to this if `is_own`.
typedef struct WasmOptions {
    const char *constants;
    size_t size;
    bool is_own;
    /// The functions on strings are asked for. We do not have them, so they are imports like others, but their types are checked.
    bool wants_strings;
    bool has_twice;
    bool has_others;
} WasmOptions;

static void wasm_free_options(JSContext *ctx, WasmOptions *options)
{
    if (options->is_own)
        JS_FreeCStringRT(ctx->rt, options->constants);
}

/// One name of the list `builtins`. Sets that nobody here knows are no mistake. What is no string is one, but only at the end of the list, as in the
/// stock `bun`.
static int wasm_read_builtin(JSContext *ctx, JSValue value, void *opaque)
{
    WasmOptions *options = opaque;
    const char *name;
    size_t size;

    if (!JS_IsString(value)) {
        JS_FreeValue(ctx, value);
        options->has_others = true;
        return 0;
    }
    name = JS_ToCStringLen(ctx, &size, value);
    JS_FreeValue(ctx, value);
    if (!name)
        return -1;
    if (size == 9 && !memcmp(name, "js-string", 9)) {
        options->has_twice |= options->wants_strings;
        options->wants_strings = true;
    }
    JS_FreeCString(ctx, name);
    return 0;
}

/// Reads the options of `function`, which are its argument number `place`. A list `builtins` that is no object asks for nothing, as in the stock
/// `bun`.
static int wasm_read_options(JSContext *ctx, JSValueConst value, const char *place, const char *function, WasmOptions *options)
{
    char text[100];
    JSValue constants, builtins;
    int status;

    *options = (WasmOptions){ 0 };
    if (JS_IsUndefined(value))
        return 0;
    if (!JS_IsObject(value)) {
        snprintf(text, sizeof(text), "%s argument to WebAssembly.%s must be undefined or an Object", place, function);
        js_throw_evaluating(ctx, text);
        return -1;
    }
    constants = JS_GetPropertyStr(ctx, value, "importedStringConstants");
    if (JS_IsException(constants))
        return -1;
    if (!JS_IsUndefined(constants)) {
        options->constants = JS_IsString(constants) ? JS_ToCStringLen(ctx, &options->size, constants) : NULL;
        options->is_own = options->constants != NULL;
        if (!options->constants && !JS_HasException(ctx))
            JS_ThrowTypeError(ctx, "importedStringConstants option value must be a string");
        JS_FreeValue(ctx, constants);
        if (!options->constants)
            return -1;
    }
    builtins = JS_GetPropertyStr(ctx, value, "builtins");
    status = JS_IsException(builtins) ? -1 : JS_IsObject(builtins) ? wasm_iterate(ctx, builtins, wasm_read_builtin, options) : 0;
    if (!status && options->has_others) {
        JS_ThrowTypeError(ctx, "builtins list option values must be strings");
        status = -1;
    }
    JS_FreeValue(ctx, builtins);
    if (status)
        wasm_free_options(ctx, options);
    return status;
}

/// Whether an import of the functions on strings has the type that it should have. Those that give a string that is never null have a type that no
/// module here can write.
static bool wasm_is_string_function(const WasmModule *module, const WasmImport *import)
{
    static const struct { const char *name; const char *types; } functions[] = {
        { "test", "\x01\x01\x6f\x7f" }, { "length", "\x01\x01\x6f\x7f" }, { "equals", "\x02\x01\x6f\x6f\x7f" }, { "compare", "\x02\x01\x6f\x6f\x7f" },
        { "charCodeAt", "\x02\x01\x6f\x7f\x7f" }, { "codePointAt", "\x02\x01\x6f\x7f\x7f" },
        { "cast", "" }, { "concat", "" }, { "substring", "" }, { "fromCharCode", "" }, { "fromCodePoint", "" }, { "fromCharCodeArray", "" }, { "intoCharCodeArray", "" },
    };
    const uint8_t *bytes = WASM_LIST(module, bytes, uint8_t);

    for (size_t i = 0; i < countof(functions); i++) {
        const char *types = functions[i].types;
        const WasmFuncType *type;
        if (strlen(functions[i].name) != import->name.size || memcmp(functions[i].name, bytes + import->name.at, import->name.size))
            continue;
        if (import->kind != WASM_FUNC || !*types)
            return false;
        type = &WASM_LIST(module, types, WasmFuncType)[WASM_LIST(module, funcs, WasmFuncDef)[import->index].type];
        return type->params == types[0] && type->results == types[1] && !memcmp(WASM_LIST(module, type_bytes, uint8_t) + type->at, types + 2, types[0] + types[1]);
    }
    return true;
}

static int wasm_length(WasmText text)
{
    return min_uint32(text.size, 200);
}

/// The names of an import, for a message.
#define WASM_NAMES(import) wasm_length((import)->module), (const char *)bytes + (import)->module.at, wasm_length((import)->name), (const char *)bytes + (import)->name.at

static bool wasm_is_named(const uint8_t *bytes, WasmText text, const char *name, size_t size)
{
    return text.size == size && !memcmp(bytes + text.at, name, size);
}

/// Applies the options to a module that nobody else has yet. False with the reason in `error`.
static bool wasm_apply_options(WasmModule *module, const WasmOptions *options, char *error, size_t room)
{
    const uint8_t *bytes = WASM_LIST(module, bytes, uint8_t);
    WasmImport *imports = (WasmImport *)WASM_LIST(module, imports, WasmImport);

    if (options->has_twice) {
        snprintf(error, room, "the list of builtin set names contains duplicates");
        return false;
    }
    for (uint32_t i = 0; i < module->imports.count; i++) {
        WasmImport *import = &imports[i];
        if (options->constants && wasm_is_named(bytes, import->module, options->constants, options->size)) {
            const WasmGlobalDef *global = import->kind == WASM_GLOBAL ? &WASM_LIST(module, globals, WasmGlobalDef)[import->index] : NULL;
            if (!global || global->type != WASM_EXTERNREF || global->is_mutable) {
                snprintf(error, room, global ? "imported string constant %.*s:%.*s is not an immutable external reference" : "imported string constant %.*s:%.*s is not a global", WASM_NAMES(import));
                return false;
            }
            import->is_constant = true;
        } else if (options->wants_strings && wasm_is_named(bytes, import->module, "wasm:js-string", 14) && !wasm_is_string_function(module, import)) {
            snprintf(error, room, "builtin import %.*s:%.*s has an unexpected signature", WASM_NAMES(import));
            return false;
        }
    }
    return true;
}

/// Like wasm_compile(), with options.
static WasmModule *wasm_compile_with(JSContext *ctx, const uint8_t *bytes, size_t size, const WasmOptions *options, char *error, size_t room)
{
    WasmModule *module = wasm_compile(ctx, bytes, size, error, room);

    if (module && !wasm_apply_options(module, options, error, room)) {
        wasm_free_module(ctx->rt, module);
        module = NULL;
    }
    return module;
}

static WasmModule *wasm_compile_bytes(JSContext *ctx, const uint8_t *bytes, size_t size, const WasmOptions *options)
{
    char error[512];
    WasmModule *module = wasm_compile_with(ctx, bytes, size, options, error, sizeof(error));

    if (!module) {
        if (*error)
            wasm_throw(ctx, JS_CLASS_WASM_COMPILE_ERROR, true, "%s", error);
        else if (!JS_HasException(ctx))
            JS_ThrowOutOfMemory(ctx);
    }
    return module;
}

static WasmModule *wasm_compile_value(JSContext *ctx, JSValueConst value, const WasmOptions *options)
{
    WasmModule *module;
    WasmBytes bytes;

    if (wasm_get_bytes(ctx, value, &bytes))
        return NULL;
    module = wasm_compile_bytes(ctx, bytes.data, bytes.size, options);
    js_free(ctx, bytes.copy);
    return module;
}

/// `new Module(bytes, options)` and `compile(bytes, options)`. The bytes are looked at first and taken after the options were read, which can run a
/// script.
static WasmModule *wasm_compile_arguments(JSContext *ctx, int argc, JSValueConst *argv, const char *function)
{
    WasmOptions options;
    WasmModule *module;

    if (wasm_check_bytes(ctx, argv[0]) || wasm_read_options(ctx, argc > 1 ? argv[1] : JS_UNDEFINED, "second", function, &options))
        return NULL;
    module = wasm_compile_value(ctx, argv[0], &options);
    wasm_free_options(ctx, &options);
    return module;
}

static JSValue wasm_text(JSContext *ctx, const WasmModule *module, WasmText text)
{
    return JS_NewStringLen(ctx, (const char *)WASM_LIST(module, bytes, uint8_t) + text.at, text.size);
}

/// Reads the value of a constant expression, which the decoder has validated: a number in `bits`, two for a vector, or a reference.
static int wasm_evaluate(WasmInstance *in, uint32_t place, uint64_t bits[2], JSValue *value)
{
    const WasmModule *module = in->module;
    WasmParser reader = { .ctx = in->ctx, .start = WASM_LIST(module, bytes, uint8_t) };
    uint64_t few[16], *stack = few;
    uint32_t height = 0, index;
    int64_t number;
    uint8_t op;

    reader.at = reader.start + place;
    reader.end = reader.start + module->bytes.count;
    *value = JS_NULL;
    few[0] = few[1] = 0;
    while (!wasm_read_byte(&reader, &op) && op != 0x0b) {
        if (height == countof(few) && stack == few) {
            stack = js_malloc(in->ctx, sizeof(*stack) * ((size_t)module->constant_depth + 1));
            if (!stack)
                return -1;
            memcpy(stack, few, sizeof(few));
        }
        switch (op) {
        case 0x23:
            wasm_read_u32(&reader, &index);
            const WasmGlobalDef *def = &WASM_LIST(module, globals, WasmGlobalDef)[index];
            const WasmGlobal *cell = def->cell ? (const WasmGlobal *)(uintptr_t)in->globals[index] : NULL;
            if (wasm_is_reference(def->type))
                *value = js_dup(WriteBarrier_get(&cell->u.value));
            else
                stack[height] = cell ? cell->u.number.bits : in->globals[index];
            if (def->type == WASM_V128)
                stack[height + 1] = cell->u.number.high;
            height++;
            break;
        case 0x41:
            wasm_read_signed(&reader, 32, &number);
            stack[height++] = (uint32_t)number;
            break;
        case 0x42:
            wasm_read_signed(&reader, 64, &number);
            stack[height++] = number;
            break;
        case 0x43:
            wasm_read_fixed(&reader, 4, &stack[height++]);
            break;
        case 0x44:
            wasm_read_fixed(&reader, 8, &stack[height++]);
            break;
        case 0xfd:
            wasm_read_u32(&reader, &index);
            wasm_read_fixed(&reader, 8, &stack[height]);
            wasm_read_fixed(&reader, 8, &stack[height + 1]);
            height++;
            break;
        case 0xd0:
            wasm_read_byte(&reader, &op);
            break;
        case 0xd2:
            wasm_read_u32(&reader, &index);
            *value = wasm_function_object(wasm_func_of(in, index));
            break;
        default: {
            uint64_t a, b;
            b = stack[--height];
            a = stack[height - 1];
            a = op == 0x6a || op == 0x7c ? a + b : op == 0x6b || op == 0x7d ? a - b : a * b;
            stack[height - 1] = op < 0x7c ? (uint32_t)a : a;
        }
        }
    }
    bits[0] = stack[0];
    bits[1] = stack[1];
    if (stack != few)
        js_free(in->ctx, stack);
    return JS_IsException(*value) ? -1 : 0;
}

/// Whether a table or memory has the size that an import asks for.
static int wasm_check_limits(JSContext *ctx, const char *kind, const WasmImport *import, const uint8_t *bytes, const WasmLimits *wanted, uint32_t size, bool has_maximum, uint32_t maximum)
{
    bool is_table = kind[0] == 'T';

    if (size < wanted->initial) {
        if (is_table)
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Table import %.*s:%.*s provided an 'initial' that is too small", WASM_NAMES(import));
        else
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Memory import %.*s:%.*s provided a 'size' that is smaller than the module's declared 'initial' import memory size", WASM_NAMES(import));
        return -1;
    }
    if (wanted->has_maximum && !has_maximum) {
        wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "%s import %.*s:%.*s %s not have a 'maximum' but the module requires that it does", kind, WASM_NAMES(import), is_table ? "does" : "did");
        return -1;
    }
    if (wanted->has_maximum && maximum > wanted->maximum) {
        if (is_table)
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Imported Table %.*s:%.*s 'maximum' is larger than the module's expected 'maximum'", WASM_NAMES(import));
        else
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Memory import %.*s:%.*s provided a 'maximum' that is larger than the module's declared 'maximum' import memory size", WASM_NAMES(import));
        return -1;
    }
    return 0;
}

/// Puts one imported value into its place.
static int wasm_link_import(WasmInstance *in, const WasmImport *import, JSValueConst value)
{
    JSContext *ctx = in->ctx;
    const WasmModule *module = in->module;
    const uint8_t *bytes = WASM_LIST(module, bytes, uint8_t);

    switch (import->kind) {
    case WASM_FUNC: {
        WasmFunc *func = wasm_opaque(value, JS_CLASS_WASM_FUNCTION);
        if (!func && !JS_IsFunction(ctx, value)) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "import function %.*s:%.*s must be callable", WASM_NAMES(import));
            return -1;
        }
        if (func && !wasm_same_type(module, in->defs[import->index].type, func->in->module, func->in->defs[func->index].type)) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "imported function %.*s:%.*s signature doesn't match the provided WebAssembly function's signature", WASM_NAMES(import));
            return -1;
        }
        in->links[import->index].func = func;
        WriteBarrier_set(ctx->rt, &in->links[import->index].callee, in->self, value);
        return 0;
    }
    case WASM_TABLE: {
        const WasmTableDef *def = &WASM_LIST(module, tables, WasmTableDef)[import->index];
        WasmTable *table = wasm_opaque(value, JS_CLASS_WASM_TABLE);
        if (!table) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Table import %.*s:%.*s is not an instance of WebAssembly.Table", WASM_NAMES(import));
            return -1;
        }
        if (wasm_check_limits(ctx, "Table", import, bytes, &def->limits, table->count, table->has_maximum, table->maximum))
            return -1;
        if (table->type != def->type) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Table import %.*s:%.*s provided a 'type' that is wrong", WASM_NAMES(import));
            return -1;
        }
        in->tables[import->index] = table;
        WriteBarrier_set(ctx->rt, &in->held[1 + import->index], in->self, value);
        return 0;
    }
    case WASM_MEMORY: {
        WasmMemory *memory = wasm_opaque(value, JS_CLASS_WASM_MEMORY);
        if (!memory) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "Memory import %.*s:%.*s is not an instance of WebAssembly.Memory", WASM_NAMES(import));
            return -1;
        }
        if (wasm_check_limits(ctx, "Memory", import, bytes, &module->memory, memory->size / WASM_PAGE, memory->has_maximum, memory->maximum))
            return -1;
        in->memory = memory;
        WriteBarrier_set(ctx->rt, &in->held[0], in->self, value);
        return 0;
    }
    default: {
        const WasmGlobalDef *def = &WASM_LIST(module, globals, WasmGlobalDef)[import->index];
        WasmGlobal *global = wasm_opaque(value, JS_CLASS_WASM_GLOBAL);
        JSValue object;
        uint64_t bits = 0;
        const char *wants = NULL;
        if (global) {
            if (global->type != def->type)
                wants = "a same type";
            else if (global->is_mutable != def->is_mutable)
                wants = "a same mutability";
            else if (!def->cell) {
                in->globals[import->index] = global->u.number.bits;
                return 0;
            }
            object = js_dup(value);
        } else {
            object = JS_UNDEFINED;
            if (def->type == WASM_V128) {
                wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "imported global %.*s:%.*s cannot be v128", WASM_NAMES(import));
                return -1;
            }
            if (def->is_mutable)
                wants = "a WebAssembly.Global object since it is mutable";
            else if (def->type == WASM_I64 && !JS_IsBigInt(value))
                wants = "a BigInt";
            else if (def->type == WASM_FUNCREF && !JS_IsNull(value) && !wasm_opaque(value, JS_CLASS_WASM_FUNCTION))
                wants = "a wasm exported function or null";
            else if (!wasm_is_reference(def->type) && def->type != WASM_I64 && !JS_IsNumber(value))
                wants = "a number";
            else if (!wasm_is_reference(def->type) && wasm_number_from_js(ctx, def->type, value, &bits))
                return -1;
            if (!wants && !def->cell) {
                in->globals[import->index] = bits;
                return 0;
            }
            if (!wants) {
                object = wasm_new_global(ctx, JS_UNDEFINED, def->type, false, bits, js_dup(value));
                if (JS_IsException(object))
                    return -1;
                global = js_fields(JS_VALUE_GET_OBJ(object), opaque);
            }
        }
        if (wants) {
            JS_FreeValue(ctx, object);
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "imported global %.*s:%.*s must be %s", WASM_NAMES(import), wants);
            return -1;
        }
        in->globals[import->index] = (uintptr_t)global;
        WriteBarrier_setOwned(ctx->rt, &in->held[1 + module->tables.count + in->cells++], in->self, object);
        return 0;
    }
    }
}

static int wasm_link_imports(WasmInstance *in, JSValueConst imports)
{
    JSContext *ctx = in->ctx;
    const WasmModule *module = in->module;
    const uint8_t *bytes = WASM_LIST(module, bytes, uint8_t);

    for (uint32_t i = 0; i < module->imports.count; i++) {
        const WasmImport *import = &WASM_LIST(module, imports, WasmImport)[i];
        JSAtom name;
        JSValue value;
        int status;
        if (import->is_constant) {
            value = wasm_text(ctx, module, import->name);
            status = JS_IsException(value) ? -1 : wasm_link_import(in, import, value);
            JS_FreeValue(ctx, value);
            if (status || js_poll_interrupts(ctx))
                return -1;
            continue;
        }
        if (js_poll_interrupts(ctx))
            return -1;
        name = JS_NewAtomLen(ctx, (const char *)bytes + import->module.at, import->module.size);
        if (name == JS_ATOM_NULL)
            return -1;
        value = JS_GetProperty(ctx, imports, name);
        JS_FreeAtom(ctx, name);
        if (JS_IsException(value))
            return -1;
        if (!JS_IsObject(value)) {
            char text[480];
            JS_FreeValue(ctx, value);
            snprintf(text, sizeof(text), "import %.*s:%.*s must be an object", WASM_NAMES(import));
            js_throw_evaluating(ctx, text);
            return -1;
        }
        name = JS_NewAtomLen(ctx, (const char *)bytes + import->name.at, import->name.size);
        if (name == JS_ATOM_NULL) {
            JS_FreeValue(ctx, value);
            return -1;
        }
        JSValue object = value;
        value = JS_GetProperty(ctx, object, name);
        JS_FreeAtom(ctx, name);
        JS_FreeValue(ctx, object);
        if (JS_IsException(value))
            return -1;
        status = wasm_link_import(in, import, value);
        JS_FreeValue(ctx, value);
        if (status)
            return -1;
    }
    return 0;
}

/// Makes what the module defines itself, and writes its segments.
static int wasm_fill_instance(WasmInstance *in)
{
    JSContext *ctx = in->ctx;
    const WasmModule *module = in->module;
    uint64_t bits[2], entries = 0;
    JSValue value;

    for (uint32_t i = module->imported_tables; i < module->tables.count; i++) {
        const WasmTableDef *def = &WASM_LIST(module, tables, WasmTableDef)[i];
        entries += def->limits.initial;
        if (entries > WASM_MOST_ENTRIES) {
            wasm_throw(ctx, JS_CLASS_WASM_LINK_ERROR, true, "couldn't create Table");
            return -1;
        }
        value = wasm_new_table(ctx, JS_UNDEFINED, &def->limits, def->type, NULL, JS_NULL);
        if (JS_IsException(value))
            return -1;
        WriteBarrier_setOwned(ctx->rt, &in->held[1 + i], in->self, value);
        in->tables[i] = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    }
    if (module->has_memory && in->memory == &wasm_no_memory) {
        value = wasm_new_memory(ctx, JS_UNDEFINED, &module->memory);
        if (JS_IsException(value))
            return -1;
        WriteBarrier_setOwned(ctx->rt, &in->held[0], in->self, value);
        in->memory = js_fields(JS_VALUE_GET_OBJ(value), opaque);
    }
    for (uint32_t i = module->imported_globals; i < module->globals.count; i++) {
        const WasmGlobalDef *def = &WASM_LIST(module, globals, WasmGlobalDef)[i];
        if (js_poll_interrupts(ctx) || wasm_evaluate(in, def->init, bits, &value))
            return -1;
        if (!def->cell) {
            in->globals[i] = bits[0];
            continue;
        }
        value = wasm_new_global(ctx, JS_UNDEFINED, def->type, def->is_mutable, bits[0], value);
        if (JS_IsException(value))
            return -1;
        WriteBarrier_setOwned(ctx->rt, &in->held[1 + module->tables.count + in->cells++], in->self, value);
        in->globals[i] = (uintptr_t)js_fields(JS_VALUE_GET_OBJ(value), opaque);
        if (def->type == WASM_V128)
            ((WasmGlobal *)(uintptr_t)in->globals[i])->u.number.high = bits[1];
    }
    for (uint32_t i = 0; i < module->elements.count; i++) {
        const WasmElements *elements = &WASM_LIST(module, elements, WasmElements)[i];
        if (elements->mode == WASM_PASSIVE)
            continue;
        if (elements->mode == WASM_ACTIVE) {
            WasmTable *table = in->tables[elements->table];
            if (wasm_evaluate(in, elements->offset, bits, &value))
                return -1;
            if (!wasm_fits(bits[0], elements->count, table->count)) {
                wasm_throw(ctx, JS_CLASS_WASM_RUNTIME_ERROR, true, "Element is trying to set an out of bounds table index");
                return -1;
            }
            if (wasm_write_elements(in, table, bits[0], elements, 0, elements->count))
                return -1;
        }
        in->dropped[i] = 1;
    }
    for (uint32_t i = 0; i < module->datas.count; i++) {
        const WasmData *data = &WASM_LIST(module, datas, WasmData)[i];
        if (data->mode == WASM_PASSIVE)
            continue;
        if (wasm_evaluate(in, data->offset, bits, &value))
            return -1;
        if (!wasm_fits(bits[0], data->bytes.size, in->memory->size)) {
            wasm_throw(ctx, JS_CLASS_WASM_RUNTIME_ERROR, true, "Invalid data segment initialization: segment of %u bytes memory of %llu bytes, at offset %u, segment writes outside of memory",
                       data->bytes.size, (unsigned long long)in->memory->size, (uint32_t)bits[0]);
            return -1;
        }
        if (wasm_write_data(in, bits[0], i, 0, data->bytes.size))
            return -1;
        in->dropped[module->elements.count + i] = 1;
    }
    if (module->start != WASM_NONE) {
        WasmCall call = { .result = JS_UNDEFINED };
        return wasm_run(in, &in->defs[module->start], NULL, &call);
    }
    return 0;
}

static JSValue wasm_make_exports(WasmInstance *in)
{
    JSContext *ctx = in->ctx;
    const WasmModule *module = in->module;
    JSValue exports = JS_NewObjectProto(ctx, JS_NULL);

    if (JS_IsException(exports))
        return exports;
    for (uint32_t i = 0; i < module->exports.count; i++) {
        const WasmExport *export = &WASM_LIST(module, exports, WasmExport)[i];
        JSAtom name = JS_NewAtomLen(ctx, (const char *)WASM_LIST(module, bytes, uint8_t) + export->name.at, export->name.size);
        JSValue value = JS_EXCEPTION;
        int status = -1;
        if (name == JS_ATOM_NULL)
            goto fail;
        if (js_poll_interrupts(ctx)) {
            JS_FreeAtom(ctx, name);
            goto fail;
        }
        switch (export->kind) {
        case WASM_FUNC:
            value = wasm_function_object(wasm_func_of(in, export->index));
            break;
        case WASM_TABLE:
            value = js_dup(WriteBarrier_get(&in->held[1 + export->index]));
            break;
        case WASM_MEMORY:
            value = js_dup(WriteBarrier_get(&in->held[0]));
            break;
        case WASM_GLOBAL:
            value = js_dup(JS_MKPTR(JS_TAG_OBJECT, ((const WasmGlobal *)(uintptr_t)in->globals[export->index])->object));
            break;
        }
        if (!JS_IsException(value))
            status = JS_DefinePropertyValue(ctx, exports, name, value, JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, name);
        if (status < 0)
            goto fail;
    }
    if (JS_PreventExtensions(ctx, exports) < 0)
        goto fail;
    return exports;
fail:
    JS_FreeValue(ctx, exports);
    return JS_EXCEPTION;
}

static uint32_t wasm_count_cells(const WasmModule *module)
{
    uint32_t cells = 0;

    for (uint32_t i = 0; i < module->globals.count; i++)
        cells += WASM_LIST(module, globals, WasmGlobalDef)[i].cell;
    return cells;
}

/// Makes an instance and gives it what it imports. The result is the object that owns it, which no script sees.
static JSValue wasm_link(JSContext *ctx, WasmModule *module, JSValueConst imports)
{
    uint32_t held = 1 + module->tables.count + wasm_count_cells(module);
    size_t globals_at = sizeof(WasmInstance), tables_at = globals_at + sizeof(uint64_t) * module->globals.count;
    size_t funcs_at = tables_at + sizeof(WasmTable *) * module->tables.count, links_at = funcs_at + sizeof(WasmFunc) * module->refs;
    size_t held_at = links_at + sizeof(WasmLink) * module->imported_funcs, dropped_at = held_at + sizeof(JSValue) * held;
    JSValue store;
    WasmInstance *in;

    if (JS_IsUndefined(imports)) {
        if (module->imports.count)
            return JS_ThrowTypeError(ctx, "can't make WebAssembly.Instance because there is no imports Object and the WebAssembly.Module requires imports");
    } else if (!JS_IsObject(imports)) {
        return js_throw_evaluating(ctx, "second argument to WebAssembly.Instance must be undefined or an Object");
    }
    if (!wasm_state(ctx->rt))
        return JS_ThrowOutOfMemory(ctx);
    store = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_WASM_STORE);
    if (JS_IsException(store))
        return store;
    js_fields(JS_VALUE_GET_OBJ(store), opaque) = NULL;
    in = js_mallocz(ctx, dropped_at + module->elements.count + module->datas.count);
    if (!in) {
        JS_FreeValue(ctx, store);
        return JS_EXCEPTION;
    }
    in->ctx = js_realm_edge_hold(JS_VALUE_GET_OBJ(store), ctx);
    in->module = wasm_use_module(module);
    in->code = WASM_LIST(module, code, uint64_t);
    in->defs = WASM_LIST(module, funcs, WasmFuncDef);
    in->memory = &wasm_no_memory;
    in->globals = (uint64_t *)((char *)in + globals_at);
    in->tables = (WasmTable **)((char *)in + tables_at);
    in->funcs = (WasmFunc *)((char *)in + funcs_at);
    in->links = (WasmLink *)((char *)in + links_at);
    in->held = (WriteBarrier *)((char *)in + held_at);
    in->held_count = held;
    in->dropped = (uint8_t *)in + dropped_at;
    in->self = JS_VALUE_GET_OBJ(store);
    in->uses = 1;
    for (uint32_t i = 0; i < held; i++)
        WriteBarrier_initialize(&in->held[i], JS_UNDEFINED);
    for (uint32_t i = 0; i < module->imported_funcs; i++)
        WriteBarrier_initialize(&in->links[i].callee, JS_UNDEFINED);
    for (uint32_t i = 0; module->refs && i < module->funcs.count; i++)
        if (in->defs[i].ref != WASM_NONE)
            in->funcs[in->defs[i].ref] = (WasmFunc){ .in = in, .index = i, .stays = in->defs[i].stays };
    js_fields(JS_VALUE_GET_OBJ(store), opaque) = in;
    Heap_writeBarrierOwner(ctx->rt, in->self);
    if (wasm_link_imports(in, imports)) {
        JS_FreeValue(ctx, store);
        return JS_EXCEPTION;
    }
    return store;
}

/// Fills an instance, runs its start function and makes the object that a script gets.
static JSValue wasm_finish(JSContext *ctx, JSValueConst new_target, JSValueConst store)
{
    WasmInstance *in = js_fields(JS_VALUE_GET_OBJ(store), opaque);
    JSValue exports, object;

    if (wasm_fill_instance(in))
        return JS_EXCEPTION;
    exports = wasm_make_exports(in);
    if (JS_IsException(exports))
        return JS_EXCEPTION;
    object = wasm_new_object(ctx, new_target, JS_CLASS_WASM_INSTANCE);
    if (JS_IsException(object))
        JS_FreeValue(ctx, exports);
    else {
        js_fields(JS_VALUE_GET_OBJ(object), opaque) = JS_VALUE_GET_OBJ(exports);
        js_edge_take(ctx->rt, JS_VALUE_GET_OBJ(object), exports);
    }
    return object;
}

static JSValue js_wasm_module_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    WasmModule *module = wasm_may_compile(ctx) ? wasm_compile_arguments(ctx, argc, argv, "Module") : NULL;
    return module ? wasm_new_module_object(ctx, new_target, module) : JS_EXCEPTION;
}

static JSValue js_wasm_instance_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    WasmModule *module = wasm_opaque(argv[0], JS_CLASS_WASM_MODULE);
    JSValue store, object;

    if (!module)
        return js_throw_evaluating(ctx, "first argument to WebAssembly.Instance must be a WebAssembly.Module");
    if (!wasm_may_compile(ctx))
        return JS_EXCEPTION;
    store = wasm_link(ctx, module, argc > 1 ? argv[1] : JS_UNDEFINED);
    if (JS_IsException(store))
        return store;
    object = wasm_finish(ctx, new_target, store);
    JS_FreeValue(ctx, store);
    return object;
}

static JSValue js_wasm_instance_exports(JSContext *ctx, JSValueConst this_value)
{
    JSObject *exports = wasm_opaque(this_value, JS_CLASS_WASM_INSTANCE);

    if (!exports)
        return JS_ThrowTypeError(ctx, "expected |this| value to be an instance of WebAssembly.Instance");
    return js_dup(JS_MKPTR(JS_TAG_OBJECT, exports));
}

static int wasm_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    if (JS_IsException(value))
        return -1;
    return JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) < 0 ? -1 : 0;
}

enum { WASM_ASKS_EXPORTS, WASM_ASKS_IMPORTS, WASM_ASKS_CUSTOM };

/// `Module.exports()`, `imports()` and `customSections()`. The host can share the module whenever a script or the host itself runs, and that moves it if
/// nobody but its object uses it. So its address is read again after the name was turned into a string, and while the list is made there is a use more.
static JSValue js_wasm_module_list(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic)
{
    static const char *const names[] = { "exports", "imports", "customSections" }, *const kinds[] = { "function", "table", "memory", "global" };
    WasmModule *module = wasm_opaque(argv[0], JS_CLASS_WASM_MODULE);
    const char *name = NULL;
    size_t name_size = 0;
    uint32_t count, at = 0;
    JSValue list;

    if (!module)
        return JS_ThrowTypeError(ctx, "WebAssembly.Module.%s called with non WebAssembly.Module argument", names[magic]);
    if (magic == WASM_ASKS_CUSTOM) {
        if (argc < 2)
            return JS_ThrowTypeError(ctx, "Not enough arguments");
        name = JS_ToCStringLen(ctx, &name_size, argv[1]);
        if (!name)
            return JS_EXCEPTION;
        module = wasm_opaque(argv[0], JS_CLASS_WASM_MODULE);
    }
    wasm_use_module(module);
    list = JS_NewArray(ctx);
    count = magic == WASM_ASKS_EXPORTS ? module->exports.count : magic == WASM_ASKS_IMPORTS ? module->imports.count : module->customs.count;
    for (uint32_t i = 0; i < count && !JS_IsException(list); i++) {
        JSValue item;
        if (js_poll_interrupts(ctx)) {
            JS_FreeValue(ctx, list);
            list = JS_EXCEPTION;
            break;
        }
        if (magic == WASM_ASKS_CUSTOM) {
            const WasmCustom *custom = &WASM_LIST(module, customs, WasmCustom)[i];
            const uint8_t *bytes = WASM_LIST(module, bytes, uint8_t);
            if (custom->name.size != name_size || memcmp(bytes + custom->name.at, name, name_size))
                continue;
            item = JS_NewArrayBufferCopy(ctx, bytes + custom->content.at, custom->content.size);
            wasm_charge(ctx, custom->content.size, WASM_BYTES);
        } else {
            const WasmImport *import = magic == WASM_ASKS_IMPORTS ? &WASM_LIST(module, imports, WasmImport)[i] : NULL;
            if (import && import->is_constant)
                continue;
            const WasmExport *export = import ? NULL : &WASM_LIST(module, exports, WasmExport)[i];
            item = JS_NewObject(ctx);
            if (!JS_IsException(item)
                && ((import && wasm_define(ctx, item, "module", wasm_text(ctx, module, import->module)))
                    || wasm_define(ctx, item, "name", wasm_text(ctx, module, import ? import->name : export->name))
                    || wasm_define(ctx, item, "kind", JS_NewString(ctx, kinds[import ? import->kind : export->kind])))) {
                JS_FreeValue(ctx, item);
                item = JS_EXCEPTION;
            }
        }
        if (JS_IsException(item) || JS_DefinePropertyValueUint32(ctx, list, at++, item, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, list);
            list = JS_EXCEPTION;
        }
    }
    JS_FreeCString(ctx, name);
    wasm_free_module(ctx->rt, module);
    return list;
}

static JSValue js_wasm_memory_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    WasmLimits limits = { 0 };
    JSValue shared;

    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Memory expects its first argument to be an object");
    if (wasm_check_address(ctx, argv[0], "WebAssembly.Memory") || wasm_read_descriptor(ctx, argv[0], "WebAssembly.Memory", &limits))
        return JS_EXCEPTION;
    if (limits.initial > WASM_MOST_DECLARED_PAGES)
        return JS_ThrowRangeError(ctx, "WebAssembly.Memory 'initial' page count is too large");
    if (limits.has_maximum && limits.maximum > WASM_MOST_DECLARED_PAGES)
        return JS_ThrowRangeError(ctx, "WebAssembly.Memory 'maximum' page count is too large");
    if (limits.has_maximum && limits.maximum < limits.initial)
        return JS_ThrowRangeError(ctx, "'maximum' page count must be greater than or equal to the 'initial' page count");
    shared = JS_GetPropertyStr(ctx, argv[0], "shared");
    if (JS_IsException(shared))
        return JS_EXCEPTION;
    if (JS_ToBoolFree(ctx, shared))
        return JS_ThrowTypeError(ctx, "Shared memory is not supported");
    return wasm_new_memory(ctx, new_target, &limits);
}

static bool js_is_wasm_memory(JSReallocArrayBufferDataFunc *func)
{
    return func == wasm_free_buffer;
}

static void js_forget_wasm_memory(JSRuntime *rt, struct WasmMemory *memory)
{
    wasm_release_memory(rt, memory, false);
}

static WasmMemory *wasm_this_memory(JSContext *ctx, JSValueConst this_value)
{
    WasmMemory *memory = wasm_opaque(this_value, JS_CLASS_WASM_MEMORY);

    if (!memory)
        JS_ThrowTypeError(ctx, "WebAssembly.Memory.prototype.buffer getter called with non WebAssembly.Memory |this| value");
    return memory;
}

static JSValue js_wasm_memory_buffer(JSContext *ctx, JSValueConst this_value)
{
    WasmMemory *memory = wasm_this_memory(ctx, this_value);
    JSValue buffer, old;

    if (!memory)
        return JS_EXCEPTION;
    old = WriteBarrier_get(&memory->buffer);
    if (JS_IsObject(old) && !js_fields(JS_VALUE_GET_OBJ(old), array_buffer)->detached)
        return js_dup(old);
    buffer = JS_NewArrayBuffer(ctx, memory->data, memory->size, 0, wasm_free_buffer, memory, false);
    if (JS_IsException(buffer))
        return buffer;
    js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer)->wasm_memory = memory;
    memory->uses += 2;
    memory->owners += memory->room > 0;
    WriteBarrier_set(ctx->rt, &memory->buffer, memory->object, buffer);
    return buffer;
}

static JSValue js_wasm_memory_grow(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmMemory *memory = wasm_this_memory(ctx, this_value);
    uint32_t pages;
    int64_t old;

    if (!memory || wasm_to_u32(ctx, argv[0], &pages))
        return JS_EXCEPTION;
    old = wasm_grow_memory(ctx, memory, pages);
    wasm_charge(ctx, memory->size, WASM_BYTES);
    if (old >= 0)
        return js_int32(old);
    if (memory->size / WASM_PAGE + pages > WASM_MOST_DECLARED_PAGES)
        return JS_ThrowRangeError(ctx, "WebAssembly.Memory.grow expects the grown size to be a valid page count");
    if (memory->size / WASM_PAGE + pages > (memory->has_maximum ? memory->maximum : WASM_MOST_DECLARED_PAGES))
        return JS_ThrowRangeError(ctx, "WebAssembly.Memory.grow would exceed the memory's declared maximum size");
    return JS_ThrowOutOfMemory(ctx);
}

/// A type by its name, 0 if there is none.
static int wasm_type_from_js(JSContext *ctx, JSValueConst value, uint8_t *type)
{
    static const struct { const char *name; uint8_t type; } types[] = {
        { "i32", WASM_I32 }, { "i64", WASM_I64 }, { "f32", WASM_F32 }, { "f64", WASM_F64 },
        { "anyfunc", WASM_FUNCREF }, { "funcref", WASM_FUNCREF }, { "externref", WASM_EXTERNREF },
    };
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, value);

    if (!name)
        return -1;
    *type = 0;
    for (size_t i = 0; i < countof(types); i++)
        if (strlen(types[i].name) == length && !memcmp(name, types[i].name, length))
            *type = types[i].type;
    JS_FreeCString(ctx, name);
    return 0;
}

static int wasm_read_type_name(JSContext *ctx, JSValueConst descriptor, const char *property, uint8_t *type)
{
    JSValue value = JS_GetPropertyStr(ctx, descriptor, property);
    int status;

    if (JS_IsException(value))
        return -1;
    status = wasm_type_from_js(ctx, value, type);
    JS_FreeValue(ctx, value);
    return status;
}

static JSValue js_wasm_table_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    WasmLimits limits = { 0 };
    WasmFunc *func = NULL;
    JSValueConst value = argc > 1 ? argv[1] : JS_UNDEFINED;
    uint8_t type;

    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Table expects its first argument to be an object");
    if (wasm_check_address(ctx, argv[0], "WebAssembly.Table") || wasm_read_type_name(ctx, argv[0], "element", &type))
        return JS_EXCEPTION;
    if (!wasm_is_reference(type))
        return JS_ThrowTypeError(ctx, "WebAssembly.Table expects its 'element' field to be the string 'funcref' or 'externref'");
    if (wasm_read_descriptor(ctx, argv[0], "WebAssembly.Table", &limits))
        return JS_EXCEPTION;
    if (limits.has_maximum && limits.maximum < limits.initial)
        return JS_ThrowRangeError(ctx, "'maximum' property must be greater than or equal to the 'initial' property");
    if (limits.initial > WASM_MOST_ENTRIES)
        return JS_ThrowRangeError(ctx, "WebAssembly.Table 'initial' value is above the upper bound 10000000");
    if (type == WASM_FUNCREF && argc > 1 && !JS_IsNull(value)) {
        func = wasm_opaque(value, JS_CLASS_WASM_FUNCTION);
        if (!func)
            return JS_ThrowTypeError(ctx, "WebAssembly.Table.prototype.constructor expects the second argument to be null or an instance of WebAssembly.Function");
    }
    return wasm_new_table(ctx, new_target, &limits, type, func, value);
}

static WasmTable *wasm_this_table(JSContext *ctx, JSValueConst this_value)
{
    WasmTable *table = wasm_opaque(this_value, JS_CLASS_WASM_TABLE);

    if (!table)
        JS_ThrowTypeError(ctx, "expected |this| value to be an instance of WebAssembly.Table");
    return table;
}

static JSValue js_wasm_table_length(JSContext *ctx, JSValueConst this_value)
{
    const WasmTable *table = wasm_this_table(ctx, this_value);

    return table ? js_uint32(table->count) : JS_EXCEPTION;
}

/// The function for a table out of an argument that may be missing.
static int wasm_func_argument(JSContext *ctx, const WasmTable *table, int argc, JSValueConst *argv, int i, WasmFunc **func)
{
    *func = NULL;
    return table->type == WASM_FUNCREF && argc > i ? wasm_func_from_js(ctx, argv[i], func) : 0;
}

static JSValue js_wasm_table_grow(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmTable *table = wasm_this_table(ctx, this_value);
    WasmFunc *func;
    uint32_t more;
    int64_t old;

    if (!table || wasm_to_u32(ctx, argv[0], &more) || wasm_func_argument(ctx, table, argc, argv, 1, &func))
        return JS_EXCEPTION;
    old = wasm_grow_table(ctx->rt, table, more, func, argc > 1 ? argv[1] : JS_UNDEFINED);
    wasm_charge(ctx, more, WASM_ENTRIES);
    if (old < 0)
        return JS_ThrowRangeError(ctx, "WebAssembly.Table.prototype.grow could not grow the table");
    return js_uint32(old);
}

static int wasm_table_place(JSContext *ctx, const WasmTable *table, JSValueConst value, const char *name, uint32_t *i)
{
    if (wasm_to_u32(ctx, value, i))
        return -1;
    if (*i < table->count)
        return 0;
    JS_ThrowRangeError(ctx, "WebAssembly.Table.prototype.%s expects an integer less than the length of the table", name);
    return -1;
}

static JSValue js_wasm_table_get(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmTable *table = wasm_this_table(ctx, this_value);
    uint32_t i;

    if (!table || wasm_table_place(ctx, table, argv[0], "get", &i))
        return JS_EXCEPTION;
    if (table->type != WASM_FUNCREF)
        return js_dup(WriteBarrier_get(&table->u.values[i]));
    return table->u.funcs[i] ? wasm_function_object(table->u.funcs[i]) : JS_NULL;
}

static JSValue js_wasm_table_set(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmTable *table = wasm_this_table(ctx, this_value);
    WasmFunc *func;
    uint32_t i;

    if (!table || wasm_table_place(ctx, table, argv[0], "set", &i) || wasm_func_argument(ctx, table, argc, argv, 1, &func))
        return JS_EXCEPTION;
    if (table->type == WASM_FUNCREF)
        wasm_put_func(ctx->rt, table, i, func);
    else
        wasm_put_value(ctx->rt, table, i, argc > 1 ? argv[1] : JS_UNDEFINED);
    return JS_UNDEFINED;
}

/// Turns a value into that of a global: a number in `bits`, or a reference that is checked and stays what it is.
static int wasm_global_from_js(JSContext *ctx, uint8_t type, JSValueConst value, uint64_t *bits)
{
    WasmFunc *func;

    if (type == WASM_EXTERNREF)
        return 0;
    return type == WASM_FUNCREF ? wasm_func_from_js(ctx, value, &func) : wasm_number_from_js(ctx, type, value, bits);
}

static JSValue js_wasm_global_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    JSValueConst value = argc > 1 ? argv[1] : JS_UNDEFINED;
    JSValue is_mutable;
    uint64_t bits = 0;
    uint8_t type;

    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "WebAssembly.Global expects its first argument to be an object");
    is_mutable = JS_GetPropertyStr(ctx, argv[0], "mutable");
    if (JS_IsException(is_mutable))
        return JS_EXCEPTION;
    is_mutable = js_bool(JS_ToBoolFree(ctx, is_mutable));
    if (wasm_read_type_name(ctx, argv[0], "value", &type))
        return JS_EXCEPTION;
    if (!type)
        return JS_ThrowTypeError(ctx, "WebAssembly.Global expects its 'value' field to be the string 'i32', 'i64', 'f32', 'f64', 'anyfunc', 'funcref', or 'externref'");
    if (JS_IsUndefined(value) && type == WASM_FUNCREF)
        value = JS_NULL;
    if (!JS_IsUndefined(value) && wasm_global_from_js(ctx, type, value, &bits))
        return JS_EXCEPTION;
    return wasm_new_global(ctx, new_target, type, JS_VALUE_GET_BOOL(is_mutable), bits, wasm_is_reference(type) ? js_dup(value) : JS_UNDEFINED);
}

static WasmGlobal *wasm_this_global(JSContext *ctx, JSValueConst this_value)
{
    WasmGlobal *global = wasm_opaque(this_value, JS_CLASS_WASM_GLOBAL);

    if (!global)
        JS_ThrowTypeError(ctx, "expected |this| value to be an instance of WebAssembly.Global");
    return global;
}

static JSValue js_wasm_global_value(JSContext *ctx, JSValueConst this_value)
{
    const WasmGlobal *global = wasm_this_global(ctx, this_value);

    if (!global)
        return JS_EXCEPTION;
    if (global->type == WASM_V128)
        return JS_ThrowTypeError(ctx, "Cannot get value of v128 global");
    return wasm_is_reference(global->type) ? js_dup(WriteBarrier_get(&global->u.value)) : wasm_number(ctx, global->type, global->u.number.bits);
}

static JSValue js_wasm_global_value_of(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_wasm_global_value(ctx, this_value);
}

static JSValue js_wasm_global_set_value(JSContext *ctx, JSValueConst this_value, JSValueConst value)
{
    WasmGlobal *global = wasm_this_global(ctx, this_value);
    uint64_t bits;

    if (!global)
        return JS_EXCEPTION;
    if (!global->is_mutable)
        return JS_ThrowTypeError(ctx, "WebAssembly.Global.prototype.value attempts to modify immutable global value");
    if (global->type == WASM_V128)
        return JS_ThrowTypeError(ctx, "Cannot set value of v128 global");
    if (wasm_global_from_js(ctx, global->type, value, &bits))
        return JS_EXCEPTION;
    if (wasm_is_reference(global->type)) {
        WriteBarrier_set(ctx->rt, &global->u.value, global->object, value);
    } else {
        global->u.number.bits = bits;
    }
    return JS_UNDEFINED;
}

static JSValue js_wasm_validate(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmModule *module;
    WasmOptions options;
    WasmBytes bytes;
    char error[512];

    if (wasm_check_bytes(ctx, argv[0]) || wasm_read_options(ctx, argc > 1 ? argv[1] : JS_UNDEFINED, "second", "validate", &options))
        return JS_EXCEPTION;
    if (wasm_get_bytes(ctx, argv[0], &bytes)) {
        wasm_free_options(ctx, &options);
        return JS_EXCEPTION;
    }
    module = wasm_compile_with(ctx, bytes.data, bytes.size, &options, error, sizeof(error));
    js_free(ctx, bytes.copy);
    wasm_free_options(ctx, &options);
    if (!module && !*error)
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_ThrowOutOfMemory(ctx);
    wasm_free_module(ctx->rt, module);
    return js_bool(module != NULL);
}

/// The host runs `job` later, from its event loop: true if it has taken it. Without a host the promises of `compile` are
/// settled at once and the second half of `instantiate` is a job of the engine.
__attribute__((weak)) bool lk_web_assembly_run_later(JSContext *ctx, JSJobFunc *job, int argc, JSValueConst *argv);

/// Calls the first argument with the second.
static JSValue wasm_call_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 1, argv + 1);
}

/// What the stock `bun` rejects from its event loop: a `CompileError` of the bytes, unlike a wrong argument.
static bool wasm_is_compile_error(JSContext *ctx, JSValueConst error)
{
    return JS_IsObject(error) && js_proto_of(JS_VALUE_GET_OBJ(error)) == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_WASM_COMPILE_ERROR]);
}

/// A promise for `value`, or one that is rejected with the pending exception. What no script may catch goes on as it is.
/// The host settles a value and a `CompileError` later.
static JSValue wasm_promise(JSContext *ctx, JSValue value)
{
    bool is_reject = JS_IsException(value);
    JSValue promise;

    if (is_reject) {
        if (JS_IsUncatchableError(js_exception_get(ctx->rt)))
            return JS_EXCEPTION;
        value = JS_GetException(ctx);
    }
    if (lk_web_assembly_run_later && (!is_reject || wasm_is_compile_error(ctx, value))) {
        JSValue functions[2];
        promise = JS_NewPromiseCapability(ctx, functions);
        if (!JS_IsException(promise)) {
            JSValueConst call[] = { functions[is_reject], value };
            if (!lk_web_assembly_run_later(ctx, wasm_call_job, countof(call), call))
                JS_FreeValue(ctx, wasm_call_job(ctx, countof(call), call));
            JS_FreeValue(ctx, functions[0]);
            JS_FreeValue(ctx, functions[1]);
        }
    } else {
        promise = JS_NewSettledPromise(ctx, is_reject, value);
    }
    JS_FreeValue(ctx, value);
    return promise;
}

static JSValue js_wasm_compile(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    WasmModule *module = wasm_may_compile(ctx) ? wasm_compile_arguments(ctx, argc, argv, "compile") : NULL;

    return wasm_promise(ctx, module ? wasm_new_module_object(ctx, JS_UNDEFINED, module) : JS_EXCEPTION);
}

/// The second half of `instantiate`: the module and the imports, or `undefined` and an instance that has them already. Behind them the two
/// functions of the promise.
static JSValue wasm_instantiate_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    WasmModule *module = wasm_opaque(argv[0], JS_CLASS_WASM_MODULE);
    JSValue store = module ? wasm_link(ctx, module, argv[1]) : js_dup(argv[1]), result = store, answer;
    bool is_reject;

    if (!JS_IsException(store)) {
        result = wasm_finish(ctx, JS_UNDEFINED, store);
        JS_FreeValue(ctx, store);
    }
    if (!JS_IsException(result) && module) {
        JSValue pair = JS_NewObject(ctx);
        if (JS_IsException(pair) || wasm_define(ctx, pair, "module", js_dup(argv[0]))) {
            JS_FreeValue(ctx, result);
            JS_FreeValue(ctx, pair);
            pair = JS_EXCEPTION;
        } else if (wasm_define(ctx, pair, "instance", result)) {
            JS_FreeValue(ctx, pair);
            pair = JS_EXCEPTION;
        }
        result = pair;
    }
    is_reject = JS_IsException(result);
    if (is_reject) {
        if (JS_IsUncatchableError(js_exception_get(ctx->rt)))
            return JS_EXCEPTION;
        result = JS_GetException(ctx);
    }
    answer = JS_Call(ctx, argv[2 + is_reject], JS_UNDEFINED, 1, vc(&result));
    JS_FreeValue(ctx, result);
    return answer;
}

static JSValue js_wasm_instantiate(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValueConst imports = argc > 1 ? argv[1] : JS_UNDEFINED;
    WasmModule *given, *compiled;
    JSValue module = JS_UNDEFINED, store = JS_UNDEFINED, promise, functions[2];
    WasmOptions options;
    int status;

    if (!wasm_may_compile(ctx))
        return wasm_promise(ctx, JS_EXCEPTION);
    if (!JS_IsUndefined(imports) && !JS_IsObject(imports)) {
        js_throw_evaluating(ctx, "second argument to WebAssembly.instantiate must be undefined or an Object");
        return wasm_promise(ctx, JS_EXCEPTION);
    }
    if (wasm_read_options(ctx, argc > 2 ? argv[2] : JS_UNDEFINED, "third", "instantiate", &options))
        return wasm_promise(ctx, JS_EXCEPTION);
    given = wasm_opaque(argv[0], JS_CLASS_WASM_MODULE);
    if (given) {
        store = wasm_link(ctx, given, imports);
        wasm_free_options(ctx, &options);
    } else {
        compiled = wasm_compile_value(ctx, argv[0], &options);
        wasm_free_options(ctx, &options);
        module = compiled ? wasm_new_module_object(ctx, JS_UNDEFINED, compiled) : JS_EXCEPTION;
    }
    if (JS_IsException(module) || JS_IsException(store))
        return wasm_promise(ctx, JS_EXCEPTION);
    promise = JS_NewPromiseCapability(ctx, functions);
    if (JS_IsException(promise)) {
        JS_FreeValue(ctx, module);
        JS_FreeValue(ctx, store);
        return promise;
    }
    JSValueConst args[] = { module, given ? (JSValueConst)store : imports, functions[0], functions[1] };
    status = lk_web_assembly_run_later && lk_web_assembly_run_later(ctx, wasm_instantiate_job, countof(args), args)
        ? 0 : JS_EnqueueJob(ctx, wasm_instantiate_job, countof(args), args);
    JS_FreeValue(ctx, module);
    JS_FreeValue(ctx, store);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    if (status) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    return promise;
}

static const JSCFunctionListEntry js_wasm_module_functions[] = {
    JS_CFUNC_MAGIC_DEF("customSections", 2, js_wasm_module_list, WASM_ASKS_CUSTOM),
    JS_CFUNC_MAGIC_DEF("imports", 1, js_wasm_module_list, WASM_ASKS_IMPORTS),
    JS_CFUNC_MAGIC_DEF("exports", 1, js_wasm_module_list, WASM_ASKS_EXPORTS),
};
#define WASM_METHOD(name, length, func) JS_CFUNC_DEF2(name, length, func, JS_PROP_C_W_E)
#define WASM_TAG(name) JS_PROP_STRING_DEF("[Symbol.toStringTag]", name, JS_PROP_CONFIGURABLE)
static const JSCFunctionListEntry js_wasm_module_proto[] = {
    WASM_TAG("WebAssembly.Module"),
};
static const JSCFunctionListEntry js_wasm_instance_proto[] = {
    JS_CGETSET_DEF2("exports", js_wasm_instance_exports, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    WASM_TAG("WebAssembly.Instance"),
};
static const JSCFunctionListEntry js_wasm_memory_proto[] = {
    WASM_METHOD("grow", 1, js_wasm_memory_grow),
    JS_CGETSET_DEF2("buffer", js_wasm_memory_buffer, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    WASM_TAG("WebAssembly.Memory"),
};
static const JSCFunctionListEntry js_wasm_table_proto[] = {
    JS_CGETSET_DEF2("length", js_wasm_table_length, NULL, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    WASM_METHOD("grow", 1, js_wasm_table_grow),
    WASM_METHOD("get", 1, js_wasm_table_get),
    WASM_METHOD("set", 1, js_wasm_table_set),
    WASM_TAG("WebAssembly.Table"),
};
static const JSCFunctionListEntry js_wasm_global_proto[] = {
    WASM_METHOD("valueOf", 0, js_wasm_global_value_of),
    JS_CGETSET_DEF2("value", js_wasm_global_value, js_wasm_global_set_value, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    WASM_TAG("WebAssembly.Global"),
};
static const JSCFunctionListEntry js_wasm_compile_error_proto[] = {
    JS_PROP_STRING_DEF("name", "CompileError", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
    JS_PROP_STRING_DEF("message", "", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_link_error_proto[] = {
    JS_PROP_STRING_DEF("name", "LinkError", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
    JS_PROP_STRING_DEF("message", "", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_runtime_error_proto[] = {
    JS_PROP_STRING_DEF("name", "RuntimeError", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
    JS_PROP_STRING_DEF("message", "", JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
};
static const JSCFunctionListEntry js_wasm_functions[] = {
    WASM_METHOD("compile", 1, js_wasm_compile),
    WASM_METHOD("instantiate", 1, js_wasm_instantiate),
    WASM_METHOD("validate", 1, js_wasm_validate),
    WASM_TAG("WebAssembly"),
};
#undef WASM_METHOD
#undef WASM_TAG

typedef struct WasmClass {
    const char *name;
    int class_id;
    JSCFunction *constructor;
    const JSCFunctionListEntry *fields;
    int field_count;
    const JSCFunctionListEntry *proto;
    int proto_count;
    bool is_error;
} WasmClass;

#define WASM_ERROR(name, id, proto) { name, id, NULL, NULL, 0, proto, countof(proto), true }
#define WASM_CLASS(name, id, constructor, proto) { name, id, constructor, NULL, 0, proto, countof(proto), false }
static const WasmClass wasm_classes[] = {
    WASM_ERROR("CompileError", JS_CLASS_WASM_COMPILE_ERROR, js_wasm_compile_error_proto),
    WASM_CLASS("Global", JS_CLASS_WASM_GLOBAL, js_wasm_global_constructor, js_wasm_global_proto),
    WASM_CLASS("Instance", JS_CLASS_WASM_INSTANCE, js_wasm_instance_constructor, js_wasm_instance_proto),
    WASM_ERROR("LinkError", JS_CLASS_WASM_LINK_ERROR, js_wasm_link_error_proto),
    WASM_CLASS("Memory", JS_CLASS_WASM_MEMORY, js_wasm_memory_constructor, js_wasm_memory_proto),
    { "Module", JS_CLASS_WASM_MODULE, js_wasm_module_constructor, js_wasm_module_functions, countof(js_wasm_module_functions),
      js_wasm_module_proto, countof(js_wasm_module_proto), false },
    WASM_ERROR("RuntimeError", JS_CLASS_WASM_RUNTIME_ERROR, js_wasm_runtime_error_proto),
    WASM_CLASS("Table", JS_CLASS_WASM_TABLE, js_wasm_table_constructor, js_wasm_table_proto),
};
#undef WASM_ERROR
#undef WASM_CLASS

static const struct { int class_id; JSClassDef def; } wasm_class_defs[] = {
    { JS_CLASS_WASM_MODULE, { "WebAssembly.Module", .finalizer = wasm_module_finalizer } },
    { JS_CLASS_WASM_INSTANCE, { "WebAssembly.Instance", .finalizer = wasm_instance_finalizer, .gc_mark = wasm_instance_mark } },
    { JS_CLASS_WASM_MEMORY, { "WebAssembly.Memory", .finalizer = wasm_memory_finalizer, .gc_mark = wasm_memory_mark } },
    { JS_CLASS_WASM_TABLE, { "WebAssembly.Table", .finalizer = wasm_table_finalizer, .gc_mark = wasm_table_mark } },
    { JS_CLASS_WASM_GLOBAL, { "WebAssembly.Global", .finalizer = wasm_global_finalizer, .gc_mark = wasm_global_mark } },
    { JS_CLASS_WASM_FUNCTION, { "Function", .finalizer = wasm_function_finalizer, .gc_mark = wasm_function_mark, .call = wasm_function_call } },
    { JS_CLASS_WASM_STORE, { "WebAssembly", .finalizer = wasm_store_finalizer, .gc_mark = wasm_store_mark } },
    { JS_CLASS_WASM_COMPILE_ERROR, { "CompileError" } },
    { JS_CLASS_WASM_LINK_ERROR, { "LinkError" } },
    { JS_CLASS_WASM_RUNTIME_ERROR, { "RuntimeError" } },
};

/// Makes the object `WebAssembly` of a realm. The prototypes stay with the realm, whatever a script does to the object. The lists of functions do not
/// say when one of them found no memory, but then there is an exception.
static JSValue wasm_make_namespace(JSContext *ctx)
{
    JSCFunctionType error = { .constructor_magic = js_error_constructor };
    bool had_exception = JS_HasException(ctx);
    JSValue namespace;

    for (size_t i = 0; i < countof(wasm_class_defs); i++)
        if (!JS_IsRegisteredClass(ctx->rt, wasm_class_defs[i].class_id) && JS_NewClass(ctx->rt, wasm_class_defs[i].class_id, &wasm_class_defs[i].def) < 0)
            return JS_ThrowOutOfMemory(ctx);
    namespace = JS_NewObject(ctx);
    if (JS_IsException(namespace))
        return namespace;
    for (size_t i = 0; i < countof(wasm_classes); i++) {
        const WasmClass *class = &wasm_classes[i];
        JSValue constructor = JS_NewCConstructor(ctx, class->class_id, class->name, class->is_error ? error.generic : class->constructor, 1,
                                                 class->is_error ? JS_CFUNC_constructor_or_func_magic : JS_CFUNC_constructor, class->is_error ? -class->class_id : 0,
                                                 class->is_error ? (JSValueConst)ctx->error_ctor : JS_UNDEFINED, class->fields, class->field_count,
                                                 class->proto, class->proto_count, JS_NEW_CTOR_NO_GLOBAL);
        if (JS_IsException(constructor)
            || JS_DefinePropertyValueStr(ctx, namespace, class->name, constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            goto fail;
    }
    if (JS_SetPropertyFunctionList(ctx, namespace, js_wasm_functions, countof(js_wasm_functions)) || (JS_HasException(ctx) && !had_exception))
        goto fail;
    ctx->has_wasm = true;
    return namespace;
fail:
    JS_FreeValue(ctx, namespace);
    return JS_EXCEPTION;
}

/// Without memory the property goes on waiting, and the next script that reads it tries again.
static JSValue js_wasm_autoinit(JSContext *ctx, JSObject *p, JSAtom atom, void *opaque)
{
    return wasm_make_namespace(ctx);
}

/// The classes of a realm for the host, which may ask before any script does. If the object `WebAssembly` still waits to be made it is made now. What a
/// script has put in its place is not asked, for the host may hold the bytes of a buffer.
static int js_load_wasm(JSContext *ctx)
{
    JSAtom name;
    JSPlace place;
    JSValue namespace;

    if (ctx->has_wasm)
        return 0;
    name = JS_NewAtom(ctx, "WebAssembly");
    if (name == JS_ATOM_NULL)
        return -1;
    if (js_find_own(ctx, JS_VALUE_GET_OBJ(ctx->global_obj), name, &place) && js_place_is_of_wasm(place))
        namespace = JS_GetProperty(ctx, ctx->global_obj, name);
    else
        namespace = wasm_make_namespace(ctx);
    JS_FreeAtom(ctx, name);
    JS_FreeValue(ctx, namespace);
    return JS_IsException(namespace) ? -1 : 0;
}

int JS_AddIntrinsicWebAssembly(JSContext *ctx)
{
    JSAtom name = JS_NewAtom(ctx, "WebAssembly");
    int status;

    if (name == JS_ATOM_NULL)
        return -1;
    status = JS_DefineAutoInitProperty(ctx, ctx->global_obj, name, JS_AUTOINIT_ID_WASM, NULL, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, name);
    return status < 0 ? -1 : 0;
}

JSValue JS_CompileWasmModule(JSContext *ctx, const uint8_t *bytes, size_t size)
{
    return JS_CompileWasmModule2(ctx, bytes, size, NULL);
}

JSValue JS_CompileWasmModule2(JSContext *ctx, const uint8_t *bytes, size_t size, const char *string_constants)
{
    WasmOptions options = { .constants = string_constants, .size = string_constants ? strlen(string_constants) : 0, .wants_strings = string_constants != NULL };
    WasmModule *module;

    if (js_load_wasm(ctx))
        return JS_EXCEPTION;
    module = wasm_compile_bytes(ctx, bytes, size, &options);
    return module ? wasm_new_module_object(ctx, JS_UNDEFINED, module) : JS_EXCEPTION;
}

JSValue JS_NewWasmModule(JSContext *ctx, JSWasmModule *module)
{
    if (js_load_wasm(ctx))
        return JS_EXCEPTION;
    return wasm_new_module_object(ctx, JS_UNDEFINED, wasm_use_module(module));
}

JSWasmModule *JS_ShareWasmModule(JSContext *ctx, JSValueConst object)
{
    WasmModule *module = wasm_opaque(object, JS_CLASS_WASM_MODULE), *shared;

    if (!module) {
        JS_ThrowTypeError(ctx, "expected a WebAssembly.Module");
        return NULL;
    }
    if (module->is_shared)
        return wasm_use_module(module);
    shared = malloc(module->size);
    if (!shared) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    memcpy(shared, module, module->size);
    shared->is_shared = true;
    shared->uses = 1;
    if (module->uses == 1) {
        shared->uses = 2;
        js_fields(JS_VALUE_GET_OBJ(object), opaque) = shared;
        js_free(ctx, module);
    }
    return shared;
}

int JS_SetWasmReservationLimit(JSRuntime *rt, uint64_t bytes)
{
    WasmState *state = wasm_state(rt);

    if (!state)
        return -1;
    state->reservation_limit = bytes;
    return 0;
}

void JS_SetWasmCodeGeneration(JSContext *ctx, bool allowed)
{
    ctx->wasm_is_forbidden = !allowed;
}

JSValue JS_GetWasmMemory(JSContext *ctx, JSValueConst buffer)
{
    const JSArrayBuffer *data = JS_GetOpaque(buffer, JS_CLASS_ARRAY_BUFFER);
    const WasmMemory *memory = data ? data->wasm_memory : NULL;

    return memory && memory->object ? js_dup(JS_MKPTR(JS_TAG_OBJECT, memory->object)) : JS_UNDEFINED;
}
