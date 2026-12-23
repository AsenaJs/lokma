#include "../builtins.h"

JSValue lk_error_inspected(JSContext *ctx, LkValue value);

/// What the web streams of src/js/internal/webstreams need from native code, and what native code needs from them.

/// The functions that bindgen makes for `calledFromCpp` of AbortSignal and AbortController (EventTarget.bind.ts).
#if defined(_WIN32) && defined(__x86_64__)
#define STREAMS_BINDGEN_CALL __attribute__((sysv_abi))
#else
#define STREAMS_BINDGEN_CALL
#endif
void *Bun__Bindgen__AbortSignal__fromJS(LkValue value);
STREAMS_BINDGEN_CALL bool Bun__Bindgen__AbortSignalMemberFunction__isAborted(JSContext *ctx, LkValue signal);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortSignalMemberFunction__abortReason(JSContext *ctx, LkValue signal);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortSignalMemberFunction__addAbortAlgorithm(JSContext *ctx, LkValue signal, LkValue algorithm);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortSignalMemberFunction__removeAbortAlgorithm(JSContext *ctx, LkValue signal, double id);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortControllerMemberFunction__createForStream(JSContext *ctx);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortControllerMemberFunction__abortForStream(JSContext *ctx, LkValue controller, LkValue reason);
STREAMS_BINDGEN_CALL LkValue Bun__Bindgen__AbortControllerMemberFunction__signal(JSContext *ctx, LkValue controller);
void Bun__attachAsyncStackFromPromise(JSContext *ctx, LkValue error, LkValue promise);

static JSValue streams_rethrow(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_Throw(ctx, js_dup(argv[0]));
}

/// Hidden data 0 is the function that lets an error of a handler end the job, which reports it.
static JSValue streams_react(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    if (!JS_IsPromise(argv[0]))
        return JS_ThrowTypeError(ctx, "not a promise");
    JSValueConst settle[] = { JS_UNDEFINED, data[0] };
    return perform_promise_then(ctx, argv[0], argv + 1, settle) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue streams_deferred_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 2, argv + 1);
}

static JSValue streams_defer(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_EnqueueJob(ctx, streams_deferred_job, 3, argv) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/// Whether `prototype` still has the `then` that the engine gave it. The engine makes it when it is first read.
static bool streams_then_is_original(JSContext *ctx, JSObject *prototype)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, prototype, JS_ATOM_then);
    if (!shape)
        return false;
    if ((shape->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT)
        return true;
    if ((shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !JS_IsObject(property->u.value))
        return false;
    JSObject *then = JS_VALUE_GET_OBJ(property->u.value);
    return then->class_id == JS_CLASS_C_FUNCTION && then->u.cfunc.c_function.generic == js_promise_then;
}

static JSValue streams_is_plain_promise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsPromise(argv[0]))
        return JS_FALSE;
    JSObject *promise = JS_VALUE_GET_OBJ(argv[0]);
    JSObject *prototype = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_PROMISE]);
    return js_bool(promise->shape->proto == prototype && promise->shape->prop_count == 0 && streams_then_is_original(ctx, prototype));
}

/// In the last quarter of the stack a chain of streams goes on in a microtask. That leaves room for `pull()` or `cancel()`
/// of the program at the end of the chain.
static JSValue streams_is_stack_low(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSRuntime *rt = ctx->rt;
    return js_bool(rt->stack_limit && js_check_stack_overflow(rt, rt->stack_size / 4));
}

static LkValue streams_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

static LkValue streams_create_abort_controller(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__AbortControllerMemberFunction__createForStream(ctx);
}

static LkValue streams_abort(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__AbortControllerMemberFunction__abortForStream(ctx, streams_argument(frame, 0), streams_argument(frame, 1));
}

static LkValue streams_signal_of(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__AbortControllerMemberFunction__signal(ctx, streams_argument(frame, 0));
}

static LkValue streams_is_abort_signal(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = streams_argument(frame, 0);
    return lk_bool(JS_IsObject(lk_decode(value)) && Bun__Bindgen__AbortSignal__fromJS(value));
}

static LkValue streams_is_aborted(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(Bun__Bindgen__AbortSignalMemberFunction__isAborted(ctx, streams_argument(frame, 0)));
}

static LkValue streams_abort_reason(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__AbortSignalMemberFunction__abortReason(ctx, streams_argument(frame, 0));
}

static LkValue streams_add_abort_algorithm(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__Bindgen__AbortSignalMemberFunction__addAbortAlgorithm(ctx, streams_argument(frame, 0), streams_argument(frame, 1));
}

static LkValue streams_remove_abort_algorithm(JSContext *ctx, LkCallFrame *frame)
{
    double id;
    if (JS_ToFloat64(ctx, &id, lk_decode(streams_argument(frame, 1))))
        return LK_EMPTY;
    return Bun__Bindgen__AbortSignalMemberFunction__removeAbortAlgorithm(ctx, streams_argument(frame, 0), id);
}

static LkValue streams_attach_async_stack(JSContext *ctx, LkCallFrame *frame)
{
    LkValue error = streams_argument(frame, 0);
    LkValue promise = streams_argument(frame, 1);
    if (JS_IsError(lk_decode(error)) && JS_IsPromise(lk_decode(promise)))
        Bun__attachAsyncStackFromPromise(ctx, error, promise);
    return LK_UNDEFINED;
}

static LkValue streams_inspect_value(JSContext *ctx, LkCallFrame *frame)
{
    JSValue text = lk_error_inspected(ctx, streams_argument(frame, 0));
    return JS_IsException(text) ? LK_EMPTY : lk_own(ctx, text);
}

static JSValue streams_construct(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSValueConst new_target = ctx->rt->current_stack_frame->is_constructor ? this_value : JS_UNDEFINED;
    return JS_Call(ctx, data[0], new_target, argc, argv);
}

/// `constructorOf(body)`: a constructor with the name and the length of `body`, which gets `new.target` as `this`.
static JSValue streams_constructor_of(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int32_t length = 0;
    JSValue name_value = JS_GetPropertyStr(ctx, argv[0], "name");
    JSValue length_value = JS_GetPropertyStr(ctx, argv[0], "length");
    const char *name = JS_ToCString(ctx, name_value);
    JSValue constructor = JS_EXCEPTION;
    if (name && !JS_ToInt32(ctx, &length, length_value))
        constructor = JS_NewCFunctionData2(ctx, streams_construct, name, length, 0, 1, argv);
    if (!JS_IsException(constructor))
        JS_SetConstructorBit(ctx, constructor, true);
    JS_FreeCString(ctx, name);
    JS_FreeValue(ctx, name_value);
    JS_FreeValue(ctx, length_value);
    return constructor;
}

static bool streams_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

/// `WebStreamsBinding` of src/js/internal/webstreams/shared.ts.
LkValue createWebStreamsBinding(JSContext *ctx)
{
    static const struct {
        const char *name;
        int length;
        LkHostFunction *function;
    } host_functions[] = {
        { "createAbortController", 0, streams_create_abort_controller },
        { "abort", 2, streams_abort },
        { "signalOf", 1, streams_signal_of },
        { "isAbortSignal", 1, streams_is_abort_signal },
        { "isAborted", 1, streams_is_aborted },
        { "abortReason", 1, streams_abort_reason },
        { "addAbortAlgorithm", 2, streams_add_abort_algorithm },
        { "removeAbortAlgorithm", 2, streams_remove_abort_algorithm },
        { "inspectValue", 1, streams_inspect_value },
        { "attachAsyncStack", 2, streams_attach_async_stack },
    };
    JSValue rethrow = JS_NewCFunction(ctx, streams_rethrow, "", 1);
    JSValue binding = JS_IsException(rethrow) ? JS_EXCEPTION : JS_NewObjectProto(ctx, JS_NULL);
    bool is_made = !JS_IsException(binding)
        && streams_define(ctx, binding, "react", JS_NewCFunctionData(ctx, streams_react, 3, 0, 1, vc(&rethrow)))
        && streams_define(ctx, binding, "defer", JS_NewCFunction(ctx, streams_defer, "defer", 3))
        && streams_define(ctx, binding, "isPlainPromise", JS_NewCFunction(ctx, streams_is_plain_promise, "isPlainPromise", 1))
        && streams_define(ctx, binding, "isStackLow", JS_NewCFunction(ctx, streams_is_stack_low, "isStackLow", 0))
        && streams_define(ctx, binding, "constructorOf", JS_NewCFunction(ctx, streams_constructor_of, "constructorOf", 1))
        && streams_define(ctx, binding, "bind", JS_NewCFunction(ctx, js_function_bind, "bind", 1));
    for (size_t i = 0; is_made && i < countof(host_functions); i++) {
        JSValue function = lk_new_host_function(ctx, host_functions[i].name, host_functions[i].length, host_functions[i].function, false);
        is_made = streams_define(ctx, binding, host_functions[i].name, function);
    }
    JS_FreeValue(ctx, rethrow);
    if (!is_made) {
        JS_FreeValue(ctx, binding);
        return LK_EMPTY;
    }
    return lk_own(ctx, binding);
}

/// What a module of src/js/internal/webstreams exports under `name`. LK_EMPTY: loading the module threw.
LkValue lk_streams_export(JSContext *ctx, const char *module, const char *name)
{
    int32_t id = lk_builtin_module_id(module, strlen(module));
    assert(id >= 0 && "there is no such module");
    LkValue exports = lk_builtin_module(ctx, id);
    if (exports == LK_EMPTY)
        return LK_EMPTY;
    return lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(exports), name));
}

#define STREAMS_CONSTRUCTOR(name, module)                      \
    LkValue get##name##Constructor(JSContext *ctx)             \
    {                                                          \
        return lk_streams_export(ctx, "internal:webstreams/" module, #name); \
    }
STREAMS_CONSTRUCTOR(ByteLengthQueuingStrategy, "strategies")
STREAMS_CONSTRUCTOR(CountQueuingStrategy, "strategies")
STREAMS_CONSTRUCTOR(ReadableByteStreamController, "bytes")
STREAMS_CONSTRUCTOR(ReadableStream, "readable")
STREAMS_CONSTRUCTOR(ReadableStreamBYOBReader, "bytes")
STREAMS_CONSTRUCTOR(ReadableStreamBYOBRequest, "bytes")
STREAMS_CONSTRUCTOR(ReadableStreamDefaultController, "readable")
STREAMS_CONSTRUCTOR(ReadableStreamDefaultReader, "readable")
STREAMS_CONSTRUCTOR(TransformStream, "transform")
STREAMS_CONSTRUCTOR(TransformStreamDefaultController, "transform")
STREAMS_CONSTRUCTOR(WritableStream, "writable")
STREAMS_CONSTRUCTOR(WritableStreamDefaultController, "writable")
STREAMS_CONSTRUCTOR(WritableStreamDefaultWriter, "writable")
#undef STREAMS_CONSTRUCTOR

/// Calls an export of `node.ts` with the arguments of `frame`.
static LkValue streams_call_for_node(JSContext *ctx, const LkCallFrame *frame, const char *name)
{
    LkValue function = lk_streams_export(ctx, "internal:webstreams/node", name);
    return function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, LK_UNDEFINED, frame->argc, frame->argv);
}

/// `$webStreamClosedPromise(stream)`
LkValue jsWebStreamClosedPromise(JSContext *ctx, LkCallFrame *frame)
{
    return streams_call_for_node(ctx, frame, "closedPromise");
}

/// `$webStreamControllerError(stream, error)`
LkValue jsWebStreamControllerError(JSContext *ctx, LkCallFrame *frame)
{
    return streams_call_for_node(ctx, frame, "controllerError");
}
