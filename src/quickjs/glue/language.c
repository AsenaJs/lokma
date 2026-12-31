#include "../realm.h"

/// Parts of the language that the engine does not have: `ShadowRealm`.

LkValue LK_JS_CALL BunObject_getter_main(JSContext *ctx);

typedef enum LanguageCall {
    LANGUAGE_WRAPPED,
    LANGUAGE_IMPORTED,
    LANGUAGE_NOT_IMPORTED,
} LanguageCall;

/// A function of the realm `realm` that stands for something of the realm `other`. For `LANGUAGE_WRAPPED`, `value` is the
/// function that it calls, for `LANGUAGE_IMPORTED` the name of the export.
typedef struct LanguageFunction {
    JSContext *realm;
    JSContext *other;
    JSValue value;
    LanguageCall call;
} LanguageFunction;

typedef struct LanguageRuntime {
    JSClassID shadow_realm_class;
    JSClassID function_class;
} LanguageRuntime;

static const LkStateOps language_runtime_ops = { .size = sizeof(LanguageRuntime) };

static JSValue language_call(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags);

static void language_shadow_realm_finalizer(JSRuntime *rt, JSValueConst object)
{
    JSContext *realm = JS_GetOpaque(object, JS_GetClassID(object));
    if (realm)
        JS_FreeContext(realm);
}

static void language_shadow_realm_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    JSContext *realm = JS_GetOpaque(object, JS_GetClassID(object));
    if (realm)
        mark(rt, &realm->header);
}

static void language_function_finalizer(JSRuntime *rt, JSValueConst object)
{
    LanguageFunction *function = JS_GetOpaque(object, JS_GetClassID(object));
    if (!function)
        return;
    JS_FreeValueRT(rt, function->value);
    JS_FreeContext(function->realm);
    JS_FreeContext(function->other);
    js_free_rt(rt, function);
}

static void language_function_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *mark)
{
    LanguageFunction *function = JS_GetOpaque(object, JS_GetClassID(object));
    if (!function)
        return;
    JS_MarkValue(rt, function->value, mark);
    mark(rt, &function->realm->header);
    mark(rt, &function->other->header);
}

static LanguageRuntime *language_runtime(JSRuntime *rt)
{
    LanguageRuntime *state = lk_runtime_state(rt, LK_UNIT_LANGUAGE, &language_runtime_ops);
    if (state->function_class)
        return state;
    JS_NewClassID(rt, &state->shadow_realm_class);
    JS_NewClassID(rt, &state->function_class);
    if (JS_NewClass(rt, state->shadow_realm_class, &(JSClassDef){
            .class_name = "ShadowRealm",
            .finalizer = language_shadow_realm_finalizer,
            .gc_mark = language_shadow_realm_mark,
        }) < 0
        || JS_NewClass(rt, state->function_class, &(JSClassDef){
               .class_name = "Function",
               .finalizer = language_function_finalizer,
               .gc_mark = language_function_mark,
               .call = language_call,
           }) < 0)
        abort();
    return state;
}

/// Takes `message` over.
static JSValue language_throw(JSContext *ctx, JSErrorEnum type, JSValue message)
{
    JSValue error = JS_MakeError2(ctx, type, true, "");
    if (JS_IsException(error) || JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        if (JS_IsException(error))
            JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

/// Puts a `TypeError` with this text in the place of the pending exception. The end of the program stays what it is.
static JSValue language_replace_exception(JSContext *ctx, const char *message)
{
    JSValue thrown = JS_GetException(ctx);
    if (JS_IsUncatchableError(thrown))
        return JS_Throw(ctx, thrown);
    JS_FreeValue(ctx, thrown);
    return JS_ThrowTypeError(ctx, "%s", message);
}

/// The pending exception is a value of another realm. It must not reach `ctx`, which gets a `TypeError` with its text.
/// `evaluate` takes the `message` of any object, a wrapped function only that of an error, and only a primitive one. To a
/// wrapped function a symbol and an empty text say nothing.
static JSValue language_throw_across(JSContext *ctx, bool is_of_evaluate)
{
    JSValue thrown = JS_GetException(ctx);
    if (JS_IsUncatchableError(thrown))
        return JS_Throw(ctx, thrown);
    const char *fallback = is_of_evaluate ? "Error encountered during evaluation" : "Type error";
    JSValue message = JS_UNDEFINED;
    bool is_found = false;
    if (!JS_IsObject(thrown)) {
        if (is_of_evaluate || !JS_IsSymbol(thrown)) {
            message = js_dup(thrown);
            is_found = true;
        }
    } else if (!JS_IsProxy(thrown) && (is_of_evaluate || JS_IsError(thrown))) {
        JSPropertyDescriptor descriptor;
        int has_message = JS_GetOwnProperty(ctx, &descriptor, thrown, JS_ATOM_message);
        if (has_message < 0)
            JS_FreeValue(ctx, JS_GetException(ctx));
        if (has_message > 0) {
            if (!(descriptor.flags & JS_PROP_GETSET) && (is_of_evaluate || (!JS_IsObject(descriptor.value) && !JS_IsSymbol(descriptor.value)))) {
                message = js_dup(descriptor.value);
                is_found = true;
            }
            js_free_desc(ctx, &descriptor);
        }
    }
    JS_FreeValue(ctx, thrown);
    if (is_found && !is_of_evaluate && JS_IsString(message) && !js_text_length(JS_VALUE_GET_STRING(message))) {
        JS_FreeValue(ctx, message);
        is_found = false;
    }
    if (!is_found)
        return JS_ThrowTypeError(ctx, "%s", fallback);
    JSValue text = JS_ToString(ctx, message);
    bool is_symbol = JS_IsSymbol(message);
    JS_FreeValue(ctx, message);
    if (JS_IsException(text))
        return is_symbol ? text : language_replace_exception(ctx, fallback);
    return language_throw(ctx, JS_TYPE_ERROR, text);
}

/// Takes no reference over.
static JSValue language_new_function(JSContext *ctx, JSContext *realm, JSContext *other, JSValueConst value, LanguageCall call)
{
    LanguageRuntime *state = language_runtime(ctx->rt);
    JSValue object = JS_NewObjectProtoClass(ctx, realm->function_proto, state->function_class);
    if (JS_IsException(object))
        return object;
    LanguageFunction *function = js_malloc(ctx, sizeof(*function));
    if (!function) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *function = (LanguageFunction){ .realm = JS_DupContext(realm), .other = JS_DupContext(other), .value = js_dup(value), .call = call };
    JS_SetOpaque(object, function);
    return object;
}

/// `length` and `name` of a wrapped function, as they are now.
static bool language_copy_name_and_length(JSContext *ctx, JSValueConst wrapped, JSValueConst target)
{
    double length = 0;
    int has_length = JS_GetOwnProperty(ctx, NULL, target, JS_ATOM_length);
    if (has_length < 0)
        return false;
    if (has_length) {
        JSValue value = JS_GetProperty(ctx, target, JS_ATOM_length);
        if (JS_IsException(value))
            return false;
        double number = 0;
        if (JS_IsNumber(value) && !JS_ToFloat64(ctx, &number, value) && number >= 1)
            length = trunc(number);
        JS_FreeValue(ctx, value);
    }
    JSValue name = JS_GetProperty(ctx, target, JS_ATOM_name);
    if (JS_IsException(name))
        return false;
    if (!JS_IsString(name)) {
        JS_FreeValue(ctx, name);
        name = JS_AtomToString(ctx, JS_ATOM_empty_string);
    }
    if (JS_DefinePropertyValue(ctx, wrapped, JS_ATOM_length, JS_NewFloat64(ctx, length), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, name);
        return false;
    }
    return JS_DefinePropertyValue(ctx, wrapped, JS_ATOM_name, name, JS_PROP_CONFIGURABLE) >= 0;
}

/// What the realm `destination` gets for a value of the realm `source`: a primitive as it is, a function wrapped. Errors
/// are of the realm `ctx`.
static JSValue language_wrap(JSContext *ctx, JSContext *destination, JSContext *source, JSValueConst value)
{
    if (!JS_IsObject(value))
        return js_dup(value);
    if (!JS_IsFunction(ctx, value))
        return JS_ThrowTypeError(ctx, "value passing between realms must be callable or primitive");
    JSValue wrapped = language_new_function(ctx, destination, source, value, LANGUAGE_WRAPPED);
    if (JS_IsException(wrapped) || language_copy_name_and_length(ctx, wrapped, value))
        return wrapped;
    JS_FreeValue(ctx, wrapped);
    return language_replace_exception(ctx, "wrapping returned function throws an error");
}

static JSValue language_call_wrapped(LanguageFunction *function, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSContext *caller = function->realm;
    JSContext *target = function->other;
    if (js_check_stack_overflow(caller->rt, 0))
        return JS_ThrowStackOverflow(caller);
    JSValue *arguments = argc ? js_malloc(caller, sizeof(JSValue) * argc) : NULL;
    if (argc && !arguments)
        return JS_EXCEPTION;
    JSValue result = JS_EXCEPTION;
    JSValue wrapped_this = JS_UNDEFINED;
    int wrapped = 0;
    while (wrapped < argc) {
        arguments[wrapped] = language_wrap(caller, target, caller, argv[wrapped]);
        if (JS_IsException(arguments[wrapped]))
            goto done;
        wrapped++;
    }
    wrapped_this = language_wrap(caller, target, caller, this_value);
    if (JS_IsException(wrapped_this))
        goto done;
    JSValue returned = JS_Call(target, function->value, wrapped_this, argc, vc(arguments));
    if (JS_IsException(returned)) {
        language_throw_across(caller, false);
    } else {
        result = language_wrap(caller, caller, target, returned);
        JS_FreeValue(caller, returned);
    }
done:
    while (wrapped)
        JS_FreeValue(caller, arguments[--wrapped]);
    JS_FreeValue(caller, wrapped_this);
    js_free(caller, arguments);
    return result;
}

static JSValue language_call_imported(LanguageFunction *function, JSValueConst namespace)
{
    JSContext *caller = function->realm;
    JSAtom name = JS_ValueToAtom(caller, function->value);
    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    int has_export = JS_GetOwnProperty(caller, NULL, namespace, name);
    JSValue value = has_export > 0 ? JS_GetProperty(caller, namespace, name) : JS_UNDEFINED;
    JS_FreeAtom(caller, name);
    if (has_export < 0 || JS_IsException(value))
        return language_throw_across(caller, false);
    if (!has_export)
        return JS_ThrowTypeError(caller, "%%ShadowRealm%%.importValue requires |exportName| to exist in the |specifier|");
    JSValue result = language_wrap(caller, caller, function->other, value);
    JS_FreeValue(caller, value);
    return result;
}

static JSValue language_call_not_imported(LanguageFunction *function, JSValueConst reason)
{
    JSContext *caller = function->realm;
    JSValue text = JS_ToString(caller, reason);
    if (JS_IsException(text))
        return language_replace_exception(caller, "Type error");
    return language_throw(caller, JS_TYPE_ERROR, text);
}

static JSValue language_call(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    LanguageFunction *function = JS_GetOpaque(callee, language_runtime(ctx->rt)->function_class);
    JSValueConst first = argc ? argv[0] : JS_UNDEFINED;
    switch (function->call) {
    case LANGUAGE_WRAPPED:
        return language_call_wrapped(function, this_value, argc, argv);
    case LANGUAGE_IMPORTED:
        return language_call_imported(function, first);
    case LANGUAGE_NOT_IMPORTED:
        return language_call_not_imported(function, first);
    }
    abort();
}

/// Compiles code of the realm of a `ShadowRealm`, as an indirect `eval` there. A relative `import()` in it starts from the
/// folder of the entry point. Code of the program has the name that `bun -e` gives to its text there, so that no source
/// map of a file is applied to its positions. The function behind `importValue` has the name of the entry point itself,
/// which a failed import tells.
static JSValue language_compile(JSContext *ctx, JSContext *realm, const char *source, size_t length, bool is_of_program)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue main = BunObject_getter_main(ctx);
    const char *path = main != LK_EMPTY ? JS_ToCString(ctx, lk_decode(main)) : NULL;
    lk_scope_close(runtime, mark);
    if (!path)
        JS_FreeValue(ctx, JS_GetException(ctx));
    const char *slash = path ? strrchr(path, '/') : NULL;
    size_t kept = slash ? (size_t)(slash - path) + 1 : 0;
    const char *file = "[eval]";
    if (!is_of_program && slash && slash[1]) {
        kept = strlen(path);
        file = "";
    }
    char *name = js_malloc(ctx, kept + strlen(file) + 1);
    if (!name) {
        JS_FreeCString(ctx, path);
        return JS_EXCEPTION;
    }
    if (kept)
        memcpy(name, path, kept);
    strcpy(name + kept, file);
    JS_FreeCString(ctx, path);
    JSValue program = JS_EvalInternal(realm, realm->global_obj, source, length, name, 1, JS_EVAL_TYPE_INDIRECT | JS_EVAL_FLAG_COMPILE_ONLY, -1);
    js_free(ctx, name);
    return program;
}

/// The realm of a `ShadowRealm` object, or NULL.
static JSContext *language_realm_of(JSContext *ctx, JSValueConst object)
{
    return JS_GetOpaque(object, language_runtime(ctx->rt)->shadow_realm_class);
}

/// The pending exception is one of code that `realm` could not make from text. `ctx` gets one of its own, of the class
/// `type`.
static JSValue language_throw_copy(JSContext *ctx, JSErrorEnum type)
{
    JSValue thrown = JS_GetException(ctx);
    if (JS_IsUncatchableError(thrown))
        return JS_Throw(ctx, thrown);
    JSValue message = JS_GetProperty(ctx, thrown, JS_ATOM_message);
    JS_FreeValue(ctx, thrown);
    return JS_IsException(message) ? JS_EXCEPTION : language_throw(ctx, type, message);
}

static JSValue language_evaluate(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSContext *realm = language_realm_of(ctx, this_value);
    if (!realm)
        return JS_ThrowTypeError(ctx, "`%%ShadowRealm%%.evaluate requires that |this| be a ShadowRealm instance");
    if (!JS_IsString(argv[0]))
        return JS_ThrowTypeError(ctx, "`%%ShadowRealm%%.evaluate requires that the |sourceText| argument be a string");
    JSCompileInfo info = { .type = JS_COMPILE_INDIRECT_EVAL, .code_string = argv[0], .body_string = argv[0], .body_arg = argv[0] };
    if (js_ensure_can_compile(realm, &info))
        return language_throw_copy(ctx, JS_EVAL_ERROR);
    size_t length;
    const char *source = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!source)
        return JS_EXCEPTION;
    JSValue program = language_compile(ctx, realm, source, length, true);
    JS_FreeCString(ctx, source);
    if (JS_IsException(program)) {
        JSValueConst thrown = ctx->rt->current_exception;
        bool is_syntax_error = JS_IsError(thrown) && JS_VALUE_GET_OBJ(thrown)->shape->proto == JS_VALUE_GET_OBJ(realm->native_error_proto[JS_SYNTAX_ERROR]);
        return is_syntax_error ? language_throw_copy(ctx, JS_SYNTAX_ERROR) : language_throw_across(ctx, true);
    }
    JSValue value = JS_EvalFunction(realm, program);
    if (JS_IsException(value))
        return language_throw_across(ctx, true);
    JSValue result = language_wrap(ctx, ctx, realm, value);
    JS_FreeValue(ctx, value);
    return result;
}

/// `import()` of the specifier, asked by code of the realm `realm`. Gives a promise of that realm.
static JSValue language_import(JSContext *ctx, JSContext *realm, JSValueConst specifier)
{
    static const char source[] = "(specifier) => import(specifier)";
    JSValue program = language_compile(ctx, realm, source, sizeof(source) - 1, false);
    if (JS_IsException(program))
        return program;
    JSValue importer = JS_EvalFunction(realm, program);
    if (JS_IsException(importer))
        return importer;
    JSValue promise = JS_Call(realm, importer, JS_UNDEFINED, 1, &specifier);
    JS_FreeValue(ctx, importer);
    return promise;
}

static JSValue language_import_value(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSContext *realm = language_realm_of(ctx, this_value);
    if (!realm)
        return JS_ThrowTypeError(ctx, "`%%ShadowRealm%%.importValue requires that |this| be a ShadowRealm instance");
    JSValue specifier = JS_ToString(ctx, argv[0]);
    if (JS_IsException(specifier))
        return specifier;
    if (!JS_IsString(argv[1])) {
        JS_FreeValue(ctx, specifier);
        return JS_ThrowTypeError(ctx, "`%%ShadowRealm%%.importValue requires that the |exportName| argument be a string");
    }
    JSValue imported = language_import(ctx, realm, specifier);
    JS_FreeValue(ctx, specifier);
    if (JS_IsException(imported))
        return language_throw_across(ctx, false);
    JSValue settle[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValue handlers[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValue promise = JS_NewPromiseCapability(ctx, settle);
    if (!JS_IsException(promise)) {
        handlers[0] = language_new_function(ctx, ctx, realm, argv[1], LANGUAGE_IMPORTED);
        handlers[1] = language_new_function(ctx, ctx, realm, JS_UNDEFINED, LANGUAGE_NOT_IMPORTED);
        if (JS_IsException(handlers[0]) || JS_IsException(handlers[1])
            || perform_promise_then(ctx, imported, vc(handlers), vc(settle)) < 0) {
            JS_FreeValue(ctx, promise);
            promise = JS_EXCEPTION;
        }
    }
    for (int i = 0; i < 2; i++) {
        JS_FreeValue(ctx, handlers[i]);
        JS_FreeValue(ctx, settle[i]);
    }
    JS_FreeValue(ctx, imported);
    return promise;
}

static JSValue language_shadow_realm(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return JS_ThrowTypeError(ctx, "calling ShadowRealm constructor without new is invalid");
    JSValue object = js_create_from_ctor(ctx, new_target, language_runtime(ctx->rt)->shadow_realm_class);
    if (JS_IsException(object))
        return object;
    JSContext *realm = lk_realm_create_shadow(ctx);
    if (!realm) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JS_SetOpaque(object, realm);
    return object;
}

static int language_define_method(JSContext *ctx, JSValueConst object, const char *name, int length, JSCFunction *method)
{
    JSValue function = JS_NewCFunction(ctx, method, name, length);
    if (JS_IsException(function))
        return -1;
    return JS_DefinePropertyValueStr(ctx, object, name, function, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

LkValue lk_shadow_realm_constructor(JSContext *ctx)
{
    LanguageRuntime *state = language_runtime(ctx->rt);
    JSValue prototype = JS_NewObject(ctx);
    JSValue constructor = JS_NewCFunction2(ctx, (JSCFunction *)(void (*)(void))language_shadow_realm, "ShadowRealm", 0, JS_CFUNC_constructor_or_func, 0);
    JSValue tag = JS_NewString(ctx, "ShadowRealm");
    if (JS_IsException(prototype) || JS_IsException(constructor) || JS_IsException(tag)
        || language_define_method(ctx, prototype, "evaluate", 1, language_evaluate) < 0
        || language_define_method(ctx, prototype, "importValue", 2, language_import_value) < 0
        || JS_SetConstructor(ctx, constructor, prototype) < 0
        || JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_toStringTag, js_dup(tag), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, tag);
        JS_FreeValue(ctx, prototype);
        JS_FreeValue(ctx, constructor);
        return LK_EMPTY;
    }
    JS_FreeValue(ctx, tag);
    JS_SetClassProto(ctx, state->shadow_realm_class, prototype);
    return lk_own(ctx, constructor);
}

/// `data`: the keys, and what resolves the promise of `Promise.allKeyed()` or `allSettledKeyed()`. The argument has the
/// values in the order of the keys. The walk of the async callers in `error.c` expects the resolving function at the end.
static JSValue language_keyed_finish(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    int64_t length;
    if (JS_GetLength(ctx, data[0], &length) < 0)
        return JS_EXCEPTION;
    JSValue object = JS_NewObjectProto(ctx, JS_NULL);
    for (uint32_t i = 0; !JS_IsException(object) && i < length; i++) {
        JSValue key = JS_GetPropertyUint32(ctx, data[0], i);
        JSAtom atom = JS_ValueToAtom(ctx, key);
        JS_FreeValue(ctx, key);
        if (atom == JS_ATOM_NULL || JS_DefinePropertyValue(ctx, object, atom, JS_GetPropertyUint32(ctx, argv[0], i), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, object);
            object = JS_EXCEPTION;
        }
        JS_FreeAtom(ctx, atom);
    }
    if (JS_IsException(object))
        return object;
    JSValue result = JS_Call(ctx, data[1], JS_UNDEFINED, 1, vc(&object));
    JS_FreeValue(ctx, object);
    return result;
}

/// What `Promise.allSettledKeyed()` gives to `then()` for a rejection. `data` is the function for the fulfillment, whose data
/// it uses, so that only the first call of the two counts.
static JSValue language_keyed_reject_element(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSCFunctionDataRecord *element = JS_GetOpaque(data[0], JS_CLASS_C_FUNCTION_DATA);
    return js_promise_all_resolve_element(ctx, this_value, argc, argv, magic, vc(element->data));
}

/// Takes one property of the argument: `data` is that of the engine's element function of `Promise.all()`.
static bool language_keyed_add(JSContext *ctx, JSValueConst constructor, JSValueConst promise_resolve, JSValueConst value, JSValueConst *data, JSValueConst reject, int magic)
{
    JSValue promise = JS_Call(ctx, promise_resolve, constructor, 1, vc(&value));
    if (JS_IsException(promise))
        return false;
    JSValue handlers[2];
    handlers[0] = JS_NewCFunctionData(ctx, js_promise_all_resolve_element, 1, magic, 5, data);
    handlers[1] = magic == PROMISE_MAGIC_allSettled ? JS_NewCFunctionData(ctx, language_keyed_reject_element, 1, magic | 4, 1, vc(handlers)) : js_dup(reject);
    bool is_added = !JS_IsException(handlers[0]) && !JS_IsException(handlers[1]) && remainingElementsCount_add(ctx, data[4], 1) >= 0;
    if (is_added) {
        JSValue result = JS_Invoke(ctx, promise, JS_ATOM_then, 2, vc(handlers));
        is_added = !JS_IsException(result);
        JS_FreeValue(ctx, result);
    }
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    JS_FreeValue(ctx, promise);
    return is_added;
}

/// PerformPromiseAllKeyed of the proposal "await dictionary". False with an exception that has to reject the promise.
static bool language_keyed_perform(JSContext *ctx, JSValueConst constructor, JSValueConst promises, JSValueConst resolve, JSValueConst reject, int magic)
{
    JSValue promise_resolve = JS_GetProperty(ctx, constructor, JS_ATOM_resolve);
    JSValue keys = JS_UNDEFINED, values = JS_UNDEFINED, remaining = JS_UNDEFINED, finish = JS_UNDEFINED;
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    bool succeeded = false;
    if (JS_IsException(promise_resolve))
        goto end;
    if (!JS_IsFunction(ctx, promise_resolve)) {
        JS_ThrowTypeError(ctx, "Promise resolve is not a function");
        goto end;
    }
    if (!JS_IsObject(promises)) {
        JS_ThrowTypeError(ctx, "Keyed promise combinators require that the first argument be an object");
        goto end;
    }
    keys = JS_NewArray(ctx);
    values = JS_NewArray(ctx);
    remaining = JS_NewArray(ctx);
    if (JS_IsException(keys) || JS_IsException(values) || JS_IsException(remaining))
        goto end;
    JSValueConst finish_data[] = { keys, resolve };
    finish = JS_NewCFunctionData(ctx, language_keyed_finish, 1, 0, 2, finish_data);
    if (JS_IsException(finish) || JS_DefinePropertyValueUint32(ctx, remaining, 0, js_int32(1), JS_PROP_C_W_E) < 0
        || JS_GetOwnPropertyNames(ctx, &names, &count, promises, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0)
        goto end;
    for (uint32_t i = 0, index = 0; i < count; i++) {
        JSPropertyDescriptor descriptor;
        int found = JS_GetOwnProperty(ctx, &descriptor, promises, names[i].atom);
        if (found < 0)
            goto end;
        if (!found)
            continue;
        js_free_desc(ctx, &descriptor);
        if (!(descriptor.flags & JS_PROP_ENUMERABLE))
            continue;
        JSValue value = JS_GetProperty(ctx, promises, names[i].atom);
        if (JS_IsException(value))
            goto end;
        JSValueConst data[] = { JS_FALSE, js_int32(index), values, finish, remaining };
        bool is_added = JS_DefinePropertyValueUint32(ctx, keys, index, JS_AtomToValue(ctx, names[i].atom), JS_PROP_C_W_E) >= 0
            && JS_DefinePropertyValueUint32(ctx, values, index, JS_UNDEFINED, JS_PROP_C_W_E) >= 0
            && language_keyed_add(ctx, constructor, promise_resolve, value, data, reject, magic);
        JS_FreeValue(ctx, value);
        if (!is_added)
            goto end;
        index++;
    }
    int is_done = remainingElementsCount_add(ctx, remaining, -1);
    if (is_done > 0) {
        JSValue result = JS_Call(ctx, finish, JS_UNDEFINED, 1, vc(&values));
        succeeded = !JS_IsException(result);
        JS_FreeValue(ctx, result);
    } else {
        succeeded = !is_done;
    }
end:
    JS_FreePropertyEnum(ctx, names, count);
    JS_FreeValue(ctx, finish);
    JS_FreeValue(ctx, remaining);
    JS_FreeValue(ctx, values);
    JS_FreeValue(ctx, keys);
    JS_FreeValue(ctx, promise_resolve);
    return succeeded;
}

static JSValue language_keyed(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic)
{
    if (!JS_IsObject(this_value))
        return JS_ThrowTypeError(ctx, "|this| is not an object");
    JSValue functions[2];
    JSValue promise = js_new_promise_capability(ctx, functions, this_value);
    if (JS_IsException(promise))
        return promise;
    if (!language_keyed_perform(ctx, this_value, argv[0], functions[0], functions[1], magic)) {
        JSValue error = JS_GetException(ctx);
        JSValue result = JS_Call(ctx, functions[1], JS_UNDEFINED, 1, vc(&error));
        JS_FreeValue(ctx, error);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, promise);
            promise = JS_EXCEPTION;
        }
        JS_FreeValue(ctx, result);
    }
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    return promise;
}

/// `Promise.allKeyed()` and `Promise.allSettledKeyed()`, which the engine does not have.
bool lk_language_define_keyed_promises(JSContext *ctx)
{
    static const char *const names[] = { "allKeyed", "allSettledKeyed" };
    for (int magic = PROMISE_MAGIC_all; magic <= PROMISE_MAGIC_allSettled; magic++) {
        JSValue function = JS_NewCFunctionMagic(ctx, language_keyed, names[magic], 1, JS_CFUNC_generic_magic, magic);
        if (JS_IsException(function)
            || JS_DefinePropertyValueStr(ctx, ctx->promise_ctor, names[magic], function, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            return false;
    }
    return true;
}
