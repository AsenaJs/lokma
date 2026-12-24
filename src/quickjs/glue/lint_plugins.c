typedef struct LintPluginsSpan {
    const uint8_t *ptr;
    size_t len;
} LintPluginsSpan;

LintPluginsSpan Bun__Lint__ask(JSContext *ctx, uint32_t kind, const uint8_t *details, size_t details_length);

bool Bun__hasChangedRequireExtensions(JSContext *ctx);
bool Bun__Lint__isInKnownPackage(const uint8_t *path, size_t path_length);
void Bun__Lint__setWantsWhole(bool value);

typedef struct LintPluginsState {
    JSValue compute;
    JSValue hooks;
    JSValue all_lazy;
    bool has_started;
    bool imports;
} LintPluginsState;

static void lint_plugins_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    LintPluginsState *state = opaque;
    JS_MarkValue(rt, state->compute, mark);
    JS_MarkValue(rt, state->hooks, mark);
    JS_MarkValue(rt, state->all_lazy, mark);
}

static void lint_plugins_release(JSRuntime *rt, void *opaque)
{
    LintPluginsState *state = opaque;
    JSValue held[3] = { state->compute, state->hooks, state->all_lazy };
    state->compute = state->hooks = state->all_lazy = JS_UNDEFINED;
    state->has_started = false;
    for (int i = 0; i < 3; i++)
        JS_FreeValueRT(rt, held[i]);
}

static const LkStateOps lint_plugins_state_ops = {
    sizeof(LintPluginsState),
    lint_plugins_mark,
    lint_plugins_release,
    NULL,
};

static LintPluginsState *lint_plugins_state(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_LINT_PLUGINS, &lint_plugins_state_ops);
}

static bool lint_plugins_make_lazy(JSContext *ctx, JSValueConst object, JSAtom atom, JSHostAutoInitFunc *materialize)
{
    JSObject *native = JS_VALUE_GET_OBJ(object);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, native, atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || js_shape_prepare_update(ctx, native, &shape) < 0)
        return false;
    property = &native->prop[shape - get_shape_prop(native->shape)];
    JSValue value = property->u.value;
    shape->flags = (shape->flags & ~JS_PROP_TMASK) | JS_PROP_AUTOINIT;
    native->shape->has_other_kinds = 1;
    property->u.init.realm_and_id = (uintptr_t)JS_DupContext(ctx) | JS_AUTOINIT_ID_HOST;
    property->u.init.opaque = (void *)materialize;
    JS_FreeValue(ctx, value);
    return true;
}

static bool lint_plugins_is_unwritten(JSValueConst object, JSAtom atom)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    return shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && JS_IsUndefined(property->u.value);
}

static int lint_plugins_materialize(JSContext *ctx, JSValueConst object, JSAtom atom);

static int lint_plugins_materialize(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state || !JS_IsFunction(ctx, state->compute))
        return 0;
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key))
        return -1;
    JSValueConst arguments[2] = { object, key };
    JSValue compute = js_dup(state->compute);
    JSValue value = JS_Call(ctx, compute, JS_UNDEFINED, 2, arguments);
    JS_FreeValue(ctx, compute);
    JS_FreeValue(ctx, key);
    if (JS_IsException(value)) {
        if (lint_plugins_is_unwritten(object, atom))
            lint_plugins_make_lazy(ctx, object, atom, lint_plugins_materialize);
        return -1;
    }
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL) {
        JS_FreeValue(ctx, value);
        return 0;
    }
    js_write_value(ctx, JS_VALUE_GET_OBJ(object), property, value);
    return 0;
}

static JSValue lint_plugins_set_compute(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state)
        return JS_EXCEPTION;
    set_value(ctx, &state->compute, js_dup(argv[0]));
    return JS_UNDEFINED;
}

static JSValue lint_plugins_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "Expected an object");
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSProperty *property;
    int result = 0;
    if (!find_own_property(&property, JS_VALUE_GET_OBJ(argv[0]), atom))
        result = JS_DefineAutoInitProperty(ctx, argv[0], atom, JS_AUTOINIT_ID_HOST, (void *)lint_plugins_materialize,
            JS_ToBool(ctx, argv[2]) ? JS_PROP_ENUMERABLE : JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/// The answer to `argv[0]` with the details `argv[1]`, a string, a typed array or `undefined`. Its bytes are Rust's
/// memory, which stays until the call into the program is over, so the callers copy what they keep. `answer->ptr` is
/// null if nothing is being handled. False with an exception pending if the arguments are not as expected.
static bool lint_plugins_ask(JSContext *ctx, JSValueConst *argv, LintPluginsSpan *answer)
{
    uint32_t kind;
    if (!JS_IsNumber(argv[0]) || JS_ToUint32(ctx, &kind, argv[0])) {
        JS_ThrowTypeError(ctx, "Expected a number and a string");
        return false;
    }
    if (JS_IsUndefined(argv[1])) {
        *answer = Bun__Lint__ask(ctx, kind, NULL, 0);
        return true;
    }
    if (JS_IsString(argv[1])) {
        size_t length;
        const char *details = JS_ToCStringLen(ctx, &length, argv[1]);
        if (!details)
            return false;
        *answer = Bun__Lint__ask(ctx, kind, length ? (const uint8_t *)details : NULL, length);
        JS_FreeCString(ctx, details);
        return true;
    }
    size_t offset, length, unit, size;
    JSValue buffer = JS_GetTypedArrayBuffer(ctx, argv[1], &offset, &length, &unit);
    if (JS_IsException(buffer))
        return false;
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, buffer);
    JS_FreeValue(ctx, buffer);
    if (!bytes)
        return false;
    *answer = Bun__Lint__ask(ctx, kind, length ? bytes + offset : NULL, length);
    return true;
}

static bool lint_plugins_answer(JSContext *ctx, JSValueConst *argv, LintPluginsSpan *answer)
{
    if (!lint_plugins_ask(ctx, argv, answer))
        return false;
    if (answer->ptr)
        return true;
    JS_ThrowTypeError(ctx, "Nothing is being handled");
    return false;
}

static JSValue lint_plugins_ask_bytes(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_ask(ctx, argv, &answer))
        return JS_EXCEPTION;
    if (!answer.ptr)
        return JS_NULL;
    return JS_NewArrayBufferCopy(ctx, answer.ptr, answer.len);
}

static bool lint_plugins_index(JSContext *ctx, JSValueConst value, size_t limit, size_t *index)
{
    if (!JS_IsNumber(value))
        return true;
    uint32_t number;
    if (JS_ToUint32(ctx, &number, value))
        return false;
    *index = number < limit ? number : limit;
    return true;
}

static JSValue lint_plugins_ask_text(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_answer(ctx, argv, &answer))
        return JS_EXCEPTION;
    size_t start = 0, end = answer.len;
    if (!lint_plugins_index(ctx, argv[3], answer.len, &end) || !lint_plugins_index(ctx, argv[2], answer.len, &start))
        return JS_EXCEPTION;
    if (start > end)
        start = end;
    return lk_new_utf8(ctx, (const char *)answer.ptr + start, end - start);
}

static JSValue lint_plugins_ask_words(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    LintPluginsSpan answer;
    if (!lint_plugins_answer(ctx, argv, &answer))
        return JS_EXCEPTION;
    size_t count = 0;
    if (!lint_plugins_index(ctx, argv[2], answer.len / 4, &count))
        return JS_EXCEPTION;
    JSValue buffer = JS_NewArrayBufferCopy(ctx, answer.ptr, count * 4);
    if (JS_IsException(buffer))
        return buffer;
    JSValueConst arguments[3] = { buffer, JS_UNDEFINED, JS_UNDEFINED };
    JSValue words = JS_NewTypedArray(ctx, 3, arguments, JS_TYPED_ARRAY_UINT32);
    JS_FreeValue(ctx, buffer);
    return words;
}

static JSValue lint_plugins_hook(JSContext *ctx, uint32_t index, int argc, JSValueConst *argv)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    JSValue hook = JS_GetPropertyUint32(ctx, state->hooks, index);
    if (JS_IsException(hook))
        return hook;
    JSValue result = JS_Call(ctx, hook, JS_UNDEFINED, argc, argv);
    JS_FreeValue(ctx, hook);
    return result;
}

static int lint_plugins_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value)
{
    return JS_DefinePropertyValue(ctx, object, atom, js_dup(value), JS_PROP_C_W_E);
}

static JSValue lint_plugins_required_get(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data);

static bool lint_plugins_is_waiting(JSObject *object, JSAtom atom)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, object, atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
        return false;
    JSObject *getter = property->u.getset.getter;
    return getter && getter->class_id == JS_CLASS_C_FUNCTION_DATA
        && getter->u.c_function_data_record->func == lint_plugins_required_get;
}

/// What `object[key]`, the two of `data`, has while its module is in the middle of loading is not for good, so the
/// property is a getter until it is.
static JSValue lint_plugins_required_get(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSValue made = lint_plugins_hook(ctx, 0, 2, data);
    if (JS_IsException(made))
        return made;
    JSValue value = JS_GetPropertyUint32(ctx, made, 0);
    JSValue for_good = JS_GetPropertyUint32(ctx, made, 1);
    JS_FreeValue(ctx, made);
    if (JS_ToBoolFree(ctx, for_good) <= 0 || JS_IsException(value))
        return value;
    JSAtom atom = JS_ValueToAtom(ctx, data[1]);
    if (atom != JS_ATOM_NULL && lint_plugins_is_waiting(JS_VALUE_GET_OBJ(data[0]), atom)) {
        if (lint_plugins_define(ctx, data[0], atom, value) < 0) {
            JS_FreeValue(ctx, value);
            value = JS_EXCEPTION;
        }
    } else {
        JS_FreeValue(ctx, value);
        value = atom == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, data[0], atom);
    }
    JS_FreeAtom(ctx, atom);
    return value;
}

static JSValue lint_plugins_required_set(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSAtom atom = JS_ValueToAtom(ctx, data[1]);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    int defined = lint_plugins_define(ctx, data[0], atom, argv[0]);
    JS_FreeAtom(ctx, atom);
    return defined < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static int lint_plugins_wait(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    JSValue data[2] = { js_dup(object), JS_AtomToValue(ctx, atom) };
    JSValue getter = JS_NewCFunctionData(ctx, lint_plugins_required_get, 0, 0, 2, vc(data));
    JSValue setter = JS_NewCFunctionData(ctx, lint_plugins_required_set, 1, 0, 2, vc(data));
    JS_FreeValue(ctx, data[0]);
    JS_FreeValue(ctx, data[1]);
    if (JS_IsException(getter) || JS_IsException(setter)) {
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        return -1;
    }
    return JS_DefinePropertyGetSet(ctx, object, atom, getter, setter, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE) < 0 ? -1 : 0;
}

static int lint_plugins_materialize_required(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state->has_started)
        return 0;
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key))
        return -1;
    JSValueConst arguments[2] = { object, key };
    JSValue made = lint_plugins_hook(ctx, 0, 2, arguments);
    JS_FreeValue(ctx, key);
    JSValue value = JS_IsException(made) ? JS_EXCEPTION : JS_GetPropertyUint32(ctx, made, 0);
    JSValue for_good = JS_IsException(value) ? JS_FALSE : JS_GetPropertyUint32(ctx, made, 1);
    bool is_for_good = JS_ToBoolFree(ctx, for_good) > 0;
    JS_FreeValue(ctx, made);
    bool is_unwritten = lint_plugins_is_unwritten(object, atom);
    if (JS_IsException(value)) {
        if (is_unwritten)
            lint_plugins_make_lazy(ctx, object, atom, lint_plugins_materialize_required);
        return -1;
    }
    JSProperty *property;
    if (is_unwritten && !is_for_good) {
        JS_FreeValue(ctx, value);
        return lint_plugins_wait(ctx, object, atom);
    }
    if (is_unwritten && find_own_property(&property, JS_VALUE_GET_OBJ(object), atom))
        js_write_value(ctx, JS_VALUE_GET_OBJ(object), property, value);
    else
        JS_FreeValue(ctx, value);
    return 0;
}

static JSFunctionBytecode *lint_plugins_bytecode(JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) != JS_TAG_OBJECT)
        return NULL;
    JSObject *native = JS_VALUE_GET_OBJ(function);
    return js_class_has_bytecode(native->class_id) ? native->u.func.function_bytecode : NULL;
}

/// Whether it is a file of the program that runs, not one of Bun's own.
static bool lint_plugins_is_file_of_user(const char *file)
{
    size_t length = strlen(file);
    return (file[0] == '/' || !strncmp(file, "file:", 5)) && !(length >= 6 && !strcmp(file + length - 6, "[eval]"));
}

static bool lint_plugins_is_of_user(JSContext *ctx, const JSFunctionBytecode *bytecode)
{
    const char *file = bytecode ? JS_AtomToCString(ctx, bytecode->filename) : NULL;
    bool is_of_user = file && lint_plugins_is_file_of_user(file);
    JS_FreeCString(ctx, file);
    return is_of_user;
}

/// Whether the instruction before `pc` is in the body of a `try` that has a `catch`.
static bool lint_plugins_is_in_try(const JSFunctionBytecode *bytecode, const uint8_t *pc)
{
    const uint8_t *code = bytecode->byte_code_buf;
    int length = bytecode->byte_code_len;
    if (!pc || pc <= code || pc > code + length)
        return false;
    int target = (int)(pc - code);
    for (int at = 0; at < length; at += short_opcode_info(code[at]).size) {
        if (code[at] != OP_catch)
            continue;
        int64_t handler = (int64_t)at + 1 + (int32_t)get_u32(code + at + 1);
        if (at < target && target <= handler && handler + 5 < length && !(code[handler] == OP_gosub && code[handler + 5] == OP_throw))
            return true;
    }
    return false;
}

static JSValue lint_plugins_is_loading_changed(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_NewBool(ctx, lk_module_is_wrapped(ctx) || Bun__hasChangedRequireExtensions(ctx));
}

static JSValue lint_plugins_is_caught(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    bool is_caught = lint_plugins_state(ctx)->imports;
    for (JSStackFrame *frame = ctx->rt->current_stack_frame; frame && !is_caught; frame = frame->prev_frame) {
        JSFunctionBytecode *bytecode = lint_plugins_bytecode(frame->cur_func);
        is_caught = lint_plugins_is_of_user(ctx, bytecode) && lint_plugins_is_in_try(bytecode, frame->cur_pc);
    }
    return JS_NewBool(ctx, is_caught);
}

static JSValue lint_plugins_is_loading(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSAtom file = JS_ValueToAtom(ctx, argv[0]);
    if (file == JS_ATOM_NULL)
        return JS_EXCEPTION;
    bool is_loading = false;
    for (JSStackFrame *frame = ctx->rt->current_stack_frame; frame && !is_loading; frame = frame->prev_frame) {
        JSFunctionBytecode *bytecode = lint_plugins_bytecode(frame->cur_func);
        is_loading = bytecode && bytecode->arg_count >= 5 && bytecode->filename == file;
    }
    JS_FreeAtom(ctx, file);
    return JS_NewBool(ctx, is_loading);
}

static JSValue lint_plugins_is_of_known_package(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSFunctionBytecode *bytecode = lint_plugins_bytecode(argv[0]);
    const char *file = bytecode ? JS_AtomToCString(ctx, bytecode->filename) : NULL;
    bool is_known = file && Bun__Lint__isInKnownPackage((const uint8_t *)file, strlen(file));
    JS_FreeCString(ctx, file);
    return JS_NewBool(ctx, is_known);
}

static JSValue lint_plugins_texts_of_callees(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSFunctionBytecode *last = lint_plugins_bytecode(argv[0]);
    JSValue callees = JS_NewArray(ctx);
    uint32_t count = 0;
    for (JSStackFrame *frame = ctx->rt->current_stack_frame; frame && !JS_IsException(callees); frame = frame->prev_frame) {
        JSFunctionBytecode *bytecode = lint_plugins_bytecode(frame->cur_func);
        if (!bytecode)
            continue;
        if (bytecode == last)
            break;
        if (lint_plugins_is_of_user(ctx, bytecode) && JS_DefinePropertyValueUint32(ctx, callees, count++, js_dup(frame->cur_func), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, callees);
            callees = JS_EXCEPTION;
        }
    }
    for (uint32_t i = 0; i < count && !JS_IsException(callees); i++) {
        JSValue function = JS_GetPropertyUint32(ctx, callees, i);
        JSValue text = js_function_toString(ctx, function, 0, NULL);
        JS_FreeValue(ctx, function);
        if (JS_IsException(text) || JS_DefinePropertyValueUint32(ctx, callees, i, text, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, callees);
            callees = JS_EXCEPTION;
        }
    }
    return callees;
}

static bool lint_plugins_is_plain_object(JSValueConst value)
{
    return JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(value)->class_id == JS_CLASS_OBJECT;
}

static JSValue lint_plugins_make_property_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    bool is_made = false, has_failed = false;
    uint32_t index;
    if (lint_plugins_is_plain_object(argv[0]) && JS_VALUE_GET_OBJ(argv[0])->extensible && !JS_AtomIsArrayIndex(ctx, &index, atom)) {
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(argv[0]), atom);
        bool can_wait = shape && (shape->flags & (JS_PROP_C_W_E | JS_PROP_TMASK | JS_PROP_LENGTH)) == JS_PROP_C_W_E;
        is_made = can_wait && lint_plugins_make_lazy(ctx, argv[0], atom, lint_plugins_materialize_required);
        has_failed = can_wait && !is_made;
    }
    JS_FreeAtom(ctx, atom);
    return has_failed ? JS_EXCEPTION : JS_NewBool(ctx, is_made);
}

static bool lint_plugins_is_deferred(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    if (JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT)
        return false;
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state->has_started)
        return false;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    if (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(property) == JS_AUTOINIT_ID_HOST
        && property->u.init.opaque == (void *)lint_plugins_materialize_required)
        return true;
    if (lint_plugins_is_waiting(JS_VALUE_GET_OBJ(object), atom))
        return true;
    JSValueConst arguments[1] = { object };
    JSValue has = JS_Invoke(ctx, state->all_lazy, JS_ATOM_has, 1, arguments);
    if (JS_IsException(has)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    return JS_ToBoolFree(ctx, has) > 0;
}

static JSValue lint_plugins_is_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    bool is_lazy = lint_plugins_is_plain_object(argv[0]) && lint_plugins_is_deferred(ctx, argv[0], atom);
    JS_FreeAtom(ctx, atom);
    return JS_NewBool(ctx, is_lazy);
}

static JSValue lint_plugins_is_plain(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_NewBool(ctx, lint_plugins_is_plain_object(argv[0]));
}

static JSValue lint_plugins_make_all_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!lint_plugins_is_plain_object(argv[0]))
        return JS_UNDEFINED;
    JSValue added = JS_Invoke(ctx, lint_plugins_state(ctx)->all_lazy, JS_ATOM_add, 1, argv);
    if (JS_IsException(added))
        return added;
    JS_FreeValue(ctx, added);
    return JS_UNDEFINED;
}

static JSValue lint_plugins_set_wants_whole(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    Bun__Lint__setWantsWhole(JS_ToBool(ctx, argv[0]) > 0);
    return JS_UNDEFINED;
}

static bool lint_plugins_loaded(JSContext *ctx, JSValueConst file, JSValueConst module)
{
    if (!lint_plugins_state(ctx)->has_started)
        return true;
    JSValueConst arguments[2] = { file, module };
    JSValue noted = lint_plugins_hook(ctx, 2, 2, arguments);
    JS_FreeValue(ctx, noted);
    return !JS_IsException(noted);
}

/// What waits for the promise of an `import()` is not on the stack, so after one of a plugin all that is thrown may be
/// caught.
static void lint_plugins_imports(JSContext *ctx, const char *referrer)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (state->has_started && referrer)
        state->imports = state->imports || lint_plugins_is_file_of_user(referrer);
}

/// What the property has, or `JS_UNINITIALIZED` if to read it would load a module.
static JSValue lint_plugins_exported(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (!state->has_started || JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT)
        return JS_GetProperty(ctx, object, atom);
    if (!lint_plugins_is_deferred(ctx, object, atom)) {
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
        if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_GETSET)
            return JS_GetProperty(ctx, object, atom);
    }
    JSValue key = JS_AtomToValue(ctx, atom);
    JSValue if_loaded = JS_IsException(key) ? JS_EXCEPTION : JS_GetPropertyUint32(ctx, state->hooks, 1);
    if (JS_IsException(if_loaded)) {
        JS_FreeValue(ctx, key);
        return JS_EXCEPTION;
    }
    JSValueConst arguments[3] = { object, key, if_loaded };
    JSValue value = JS_Call(ctx, if_loaded, JS_UNDEFINED, 3, arguments);
    JS_FreeValue(ctx, key);
    if (!JS_IsException(value) && js_same_value(ctx, value, if_loaded)) {
        JS_FreeValue(ctx, value);
        value = JS_UNINITIALIZED;
    }
    JS_FreeValue(ctx, if_loaded);
    return value;
}

static const LkModuleObserver lint_plugins_observer = {
    .loaded = lint_plugins_loaded,
    .imports = lint_plugins_imports,
    .is_deferred = lint_plugins_is_deferred,
    .exported = lint_plugins_exported,
};

static const JSCFunctionListEntry lint_plugins_natives[] = {
    JS_CFUNC_DEF("isLoadingChanged", 0, lint_plugins_is_loading_changed),
    JS_CFUNC_DEF("isCaught", 0, lint_plugins_is_caught),
    JS_CFUNC_DEF("isLoading", 1, lint_plugins_is_loading),
    JS_CFUNC_DEF("isOfKnownPackage", 1, lint_plugins_is_of_known_package),
    JS_CFUNC_DEF("textsOfCallees", 1, lint_plugins_texts_of_callees),
    JS_CFUNC_DEF("makeLazy", 2, lint_plugins_make_property_lazy),
    JS_CFUNC_DEF("isLazy", 2, lint_plugins_is_lazy),
    JS_CFUNC_DEF("isPlain", 1, lint_plugins_is_plain),
    JS_CFUNC_DEF("makeAllLazy", 1, lint_plugins_make_all_lazy),
    JS_CFUNC_DEF("setWantsWhole", 1, lint_plugins_set_wants_whole),
};

/// Runs `source`, which is src/runtime/defer_require.js. False if that fails, with nothing left to throw.
bool Bun__Lint__deferRequires(JSContext *ctx, const uint8_t *source, size_t length)
{
    LintPluginsState *state = lint_plugins_state(ctx);
    if (state->has_started)
        return true;
    char *text = js_strndup(ctx, (const char *)source, length);
    JSValue program = text ? JS_Eval(ctx, text, length, "bun-lint-plugins.js", JS_EVAL_TYPE_GLOBAL) : JS_EXCEPTION;
    js_free(ctx, text);
    JSValue functions[countof(lint_plugins_natives)];
    int count = countof(lint_plugins_natives);
    bool has_natives = true;
    for (int i = 0; i < count; i++) {
        const JSCFunctionListEntry *entry = &lint_plugins_natives[i];
        functions[i] = JS_NewCFunction(ctx, entry->u.func.cfunc.generic, entry->name, entry->u.func.length);
        has_natives = has_natives && !JS_IsException(functions[i]);
    }
    JSValue hooks = JS_IsException(program) || !has_natives ? JS_EXCEPTION : JS_Call(ctx, program, JS_UNDEFINED, count, vc(functions));
    for (int i = 0; i < count; i++)
        JS_FreeValue(ctx, functions[i]);
    JS_FreeValue(ctx, program);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue constructor = JS_GetPropertyStr(ctx, global, "WeakSet");
    JSValue all_lazy = JS_IsException(constructor) ? JS_EXCEPTION : JS_CallConstructor(ctx, constructor, 0, NULL);
    JS_FreeValue(ctx, constructor);
    JS_FreeValue(ctx, global);
    if (JS_IsException(hooks) || JS_IsException(all_lazy)) {
        JS_FreeValue(ctx, hooks);
        JS_FreeValue(ctx, all_lazy);
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    set_value(ctx, &state->hooks, hooks);
    set_value(ctx, &state->all_lazy, all_lazy);
    state->has_started = true;
    lk_module_set_observer(ctx, &lint_plugins_observer);
    return true;
}

static const JSCFunctionListEntry lint_plugins_functions[] = {
    JS_CFUNC_DEF("ask", 2, lint_plugins_ask_bytes),
    JS_CFUNC_DEF("askText", 4, lint_plugins_ask_text),
    JS_CFUNC_DEF("askWords", 3, lint_plugins_ask_words),
    JS_CFUNC_DEF("setCompute", 1, lint_plugins_set_compute),
    JS_CFUNC_DEF("lazy", 3, lint_plugins_lazy),
};

LkValue Bun__Lint__nodeFunctions(JSContext *ctx)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    if (JS_SetPropertyFunctionList(ctx, object, lint_plugins_functions, countof(lint_plugins_functions))) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}
