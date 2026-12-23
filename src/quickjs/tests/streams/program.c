#include "../harness.h"
#include "../../glue/promise.c"
#include "../../glue/builtins.c"
#include "../../glue/streams.c"
#include "../../glue/buffer.c"
#include "../../glue/streams_bun.c"

#define CHECK_FIELD(condition) \
    if (!(condition))          \
    abort()
#include "native.h"

static JSValue standins;

bool JSC__JSValue__canBeFreedWhilePinned(LkValue value)
{
    return false;
}

void EncodedSlice__freeGlobal(const unsigned char *bytes, size_t length)
{
    abort();
}

LkValue JSBuffer__prototype(JSContext *asked)
{
    abort();
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    return &standins;
}

void Bun__VmHandle__release(const void *released)
{
}

bool Bun__VmHandle__scriptAllowed(const void *asked)
{
    return true;
}

bool JSC__VM__executionForbidden(JSRuntime *asked)
{
    return false;
}

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *asked)
{
    return JS_IsUncatchableError(asked->rt->current_exception);
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *asked)
{
    return false;
}

void lk_module_forget_file_context(JSContext *asked)
{
}

void Bun__NativePromiseContext__destroy(void *native, uint8_t tag)
{
    abort();
}

/// `standins.awaited` is the last promise.
void Bun__attachAsyncStackFromPromise(JSContext *asked, LkValue error, LkValue promise)
{
    if (JS_SetPropertyStr(asked, standins, "awaited", lk_dup(promise)) < 0)
        abort();
}

static void drop_exception(void)
{
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static void print_error(const char *what)
{
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    if (!text)
        drop_exception();
    JSValue stack = JS_IsObject(error) ? JS_GetPropertyStr(ctx, error, "stack") : JS_UNDEFINED;
    if (JS_IsException(stack))
        drop_exception();
    const char *trace = JS_IsException(stack) ? NULL : JS_ToCString(ctx, stack);
    if (!trace && !JS_IsException(stack))
        drop_exception();
    fprintf(stderr, "%s: %s\n%s\n", what, text ? text : "(the error has no text)", trace ? trace : "(no stack)");
    JS_FreeCString(ctx, trace);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, error);
    failures++;
}

static JSValue call_global(const char *name, int argc, JSValueConst *argv)
{
    JSValue function = JS_GetPropertyStr(ctx, ctx->global_obj, name);
    if (JS_IsException(function)) {
        print_error(name);
        return JS_EXCEPTION;
    }
    JSValue result = JS_Call(ctx, function, JS_UNDEFINED, argc, argv);
    JS_FreeValue(ctx, function);
    if (JS_IsException(result))
        print_error(name);
    return result;
}

void Bun__reportUnhandledError(JSContext *asked, LkValue error)
{
    JSValueConst arguments[] = { lk_decode(error) };
    JS_FreeValue(ctx, call_global("onUncaughtError", 1, arguments));
}

void Bun__handleRejectedPromise(JSContext *asked, LkValue promise, LkValue owner)
{
    JSValueConst arguments[] = { lk_decode(JSC__JSPromise__result(promise, rt)) };
    JS_FreeValue(ctx, call_global("onUncaughtError", 1, arguments));
}

void Bun__handleHandledPromise(JSContext *asked, LkValue promise)
{
}

static JSValue standin(JSContext *ctx, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, standins, name);
    if (!JS_IsUndefined(value))
        return value;
    JSValue missing = JS_GetPropertyStr(ctx, standins, "missing");
    if (JS_IsException(missing))
        return missing;
    JSValue text = JS_NewString(ctx, name);
    value = JS_IsException(text) ? JS_EXCEPTION : JS_Call(ctx, missing, JS_UNDEFINED, 1, vc(&text));
    JS_FreeValue(ctx, text);
    JS_FreeValue(ctx, missing);
    return value;
}

static LkValue standin_value(JSContext *ctx, const char *name)
{
    JSValue value = standin(ctx, name);
    return JS_IsException(value) ? LK_EMPTY : lk_own(ctx, value);
}

static LkValue standin_call(JSContext *ctx, LkCallFrame *frame, const char *name)
{
    LkValue function = standin_value(ctx, name);
    return function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, frame->this_value, frame->argc, frame->argv);
}

#define VALUE(symbol) \
    LkValue symbol(JSContext *ctx) { return standin_value(ctx, #symbol); }
#define FUNCTION(symbol) \
    LkValue symbol(JSContext *ctx, LkCallFrame *frame) { return standin_call(ctx, frame, #symbol); }

#include "standins.inc"

/// What bindgen makes of the classes in EventTarget.bind.ts, on the AbortSignal of world.js.
static LkValue signal_call(const char *name, uint32_t argc, const LkValue *argv)
{
    LkValue function = standin_value(ctx, name);
    return function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, LK_UNDEFINED, argc, argv);
}

void *Bun__Bindgen__AbortSignal__fromJS(LkValue value)
{
    return signal_call("isAbortSignal", 1, &value) == LK_TRUE ? &standins : NULL;
}

bool Bun__Bindgen__AbortSignalMemberFunction__isAborted(JSContext *ctx, LkValue signal)
{
    return signal_call("isAborted", 1, &signal) == LK_TRUE;
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__abortReason(JSContext *ctx, LkValue signal)
{
    return signal_call("abortReason", 1, &signal);
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__addAbortAlgorithm(JSContext *ctx, LkValue signal, LkValue algorithm)
{
    return signal_call("addAbortAlgorithm", 2, (LkValue[]){ signal, algorithm });
}

LkValue Bun__Bindgen__AbortSignalMemberFunction__removeAbortAlgorithm(JSContext *ctx, LkValue signal, double id)
{
    return signal_call("removeAbortAlgorithm", 2, (LkValue[]){ signal, lk_own(ctx, JS_NewFloat64(ctx, id)) });
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__createForStream(JSContext *ctx)
{
    return signal_call("createForStream", 0, NULL);
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__abortForStream(JSContext *ctx, LkValue controller, LkValue reason)
{
    return signal_call("abortForStream", 2, (LkValue[]){ controller, reason });
}

LkValue Bun__Bindgen__AbortControllerMemberFunction__signal(JSContext *ctx, LkValue controller)
{
    return signal_call("signal", 1, &controller);
}

void Bun__Process__queueNextTick2(JSContext *ctx, LkValue function, LkValue first, LkValue second)
{
    signal_call("nextTick", 2, (LkValue[]){ function, first });
}

LkValue getArrayBufferSinkConstructor(JSContext *ctx)
{
    return standin_value(ctx, "ArrayBufferSink");
}

void Body__finishBlobOfStream(JSContext *ctx, LkValue blob, LkValue content_type, uint8_t facts)
{
    signal_call("finishBlobOfStream", 3, (LkValue[]){ blob, content_type, lk_peek(js_int32(facts)) });
}

/// The functions of streams_bun.c that Rust calls, for the scripts.
#define RUST_FUNCTIONS(X)                                                                                                    \
    X(isStream, lk_bool(ReadableStream__is(a)))                                                                              \
    X(isDisturbed, lk_bool(ReadableStream__isDisturbed(a, ctx)))                                                             \
    X(isLocked, lk_bool(ReadableStream__isLocked(a, ctx)))                                                                   \
    X(isClosedUnread, lk_bool(ReadableStream__isClosedUnread(a, ctx)))                                                       \
    X(bodyFacts, lk_peek(js_int32(ReadableStream__bodyFacts(a))))                                                            \
    X(setBodyFacts, (ReadableStream__setBodyFacts(a, (uint8_t)b), LK_UNDEFINED))                                             \
    X(markConsumedAsBody, (ReadableStream__markConsumedAsBody(a, ctx), LK_UNDEFINED))                                        \
    X(closeConsumedAsBody, (ReadableStream__closeConsumedAsBody(a, ctx), LK_UNDEFINED))                                      \
    X(tryLockNative, lk_bool(ReadableStream__tryLockNative(a, ctx)))                                                         \
    X(endLockedStream, after(ctx, (Bun__NativeStreamSource__endLockedStream(a, ctx, b == LK_UNDEFINED ? LK_EMPTY : b), 0)))  \
    X(storedError, streams_bun_or_undefined(ReadableStream__storedError(a)))                                                 \
    X(cancel, after(ctx, (ReadableStream__cancel(a, ctx), 0)))                                                               \
    X(cancelWithReason, after(ctx, (ReadableStream__cancelWithReason(a, ctx, b), 0)))                                        \
    X(errorStream, after(ctx, (ReadableStream__error(a, ctx, b), 0)))                                                        \
    X(emptyStream, ReadableStream__empty(ctx))                                                                               \
    X(usedStream, ReadableStream__used(ctx, a == LK_TRUE))                                                                   \
    X(erroredStream, ReadableStream__errored(ctx, a))                                                                        \
    X(fromDecodedText, ReadableStream__fromDecodedText(ctx, a))                                                              \
    X(textDecodeFrom, ReadableStream__textDecodeFrom(ctx, a))                                                                \
    X(createNative, ZigGlobalObject__createNativeReadableStream(ctx, a))                                                     \
    X(createNativeText, ZigGlobalObject__createNativeTextReadableStream(ctx, a))                                             \
    X(sourceClosed, (Bun__NativeStreamSourceAdapter__onClose(ctx, a), LK_UNDEFINED))                                         \
    X(toBodyBlob, ZigGlobalObject__readableStreamToBodyBlob(ctx, a, b))                                                      \
    X(assignToStream, Bun__Bindgen__ReadableSinkControllerMemberFunction__assignToStream(ctx, a, b))                         \
    X(sinkReady, succeeded(Bun__Bindgen__ReadableSinkControllerMemberFunction__onReady(ctx, a)))                             \
    X(sinkClosed, succeeded(Bun__Bindgen__ReadableSinkControllerMemberFunction__onClose(ctx, a, b, c == LK_TRUE)))           \
    X(setPipe, (Bun__Bindgen__ReadableSinkControllerMemberFunction__setPipe(a, b, c), LK_UNDEFINED))                         \
    X(pipeStream, streams_bun_or_undefined(Bun__Bindgen__ReadableSinkControllerMemberFunction__pipeStream(a)))               \
    X(takePipeDone, streams_bun_or_undefined(Bun__Bindgen__ReadableSinkControllerMemberFunction__takePipeDone(a)))           \
    X(setFailReason, (Bun__Bindgen__ReadableSinkControllerMemberFunction__setFailReason(a, b), LK_UNDEFINED))                \
    X(tagged, tag_and_stream(ctx, a))                                                                                        \
    X(taggedStream, tag_of(ReadableStreamTag__taggedStream, a))                                                              \
    X(unstarted, tag_of(ReadableStreamTag__unstarted, a))                                                                    \
    X(teeBody, branches(ctx, a))                                                                                             \
    X(readableStreamToText, jsFunctionReadableStreamToText(ctx, frame))                                                      \
    X(readableStreamToArray, jsFunctionReadableStreamToArray(ctx, frame))                                                    \
    X(readableStreamToArrayBuffer, jsFunctionReadableStreamToArrayBuffer(ctx, frame))                                        \
    X(readableStreamToBytes, jsFunctionReadableStreamToBytes(ctx, frame))                                                    \
    X(readableStreamToJSON, jsFunctionReadableStreamToJSON(ctx, frame))                                                      \
    X(readableStreamToBlob, jsFunctionReadableStreamToBlob(ctx, frame))                                                      \
    X(readableStreamToFormData, jsFunctionReadableStreamToFormData(ctx, frame))                                              \
    X(transferToNative, jsFunctionTransferToNativeReadableStream(ctx, frame))                                                \
    X(runCoderJob, lk_bool(native_run_coder_job(ctx)))                                                                       \
    X(coderCount, lk_peek(js_int32(native_coders)))                                                                          \
    X(lastLevel, lk_peek(js_int32(native_last_level)))                                                                       \
    X(refuseCoders, (native_refuses_coders = a == LK_TRUE, LK_UNDEFINED))

static LkValue after(JSContext *ctx, int done)
{
    return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
}

static LkValue succeeded(bool is_good)
{
    return is_good ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue array_of(JSContext *ctx, LkValue first, LkValue second)
{
    if (first == LK_EMPTY || second == LK_EMPTY)
        return LK_EMPTY;
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array))
        return LK_EMPTY;
    if (JS_DefinePropertyValueUint32(ctx, array, 0, lk_dup(first), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueUint32(ctx, array, 1, lk_dup(second), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, array);
        return LK_EMPTY;
    }
    return lk_own(ctx, array);
}

static LkValue tag_of(int32_t (*ask)(LkValue value, void **source), LkValue value)
{
    void *source = NULL;
    int32_t tag = ask(value, &source);
    return array_of(ctx, lk_peek(js_int32(tag)), source ? native_object(source) : LK_NULL);
}

static LkValue tag_and_stream(JSContext *ctx, LkValue value)
{
    void *source = NULL;
    int32_t tag = ReadableStreamTag__tagged(ctx, &value, &source);
    return JS_HasException(ctx) ? LK_EMPTY : array_of(ctx, lk_peek(js_int32(tag)), value);
}

static LkValue branches(JSContext *ctx, LkValue stream)
{
    LkValue first, second;
    if (ReadableStream__tee(stream, ctx, &first, &second))
        return array_of(ctx, first, second);
    return JS_HasException(ctx) ? LK_EMPTY : LK_FALSE;
}

#define X(name, result)                                                                              \
    static LkValue rust_##name(JSContext *ctx, LkCallFrame *frame)                                    \
    {                                                                                                \
        LkValue a = streams_bun_argument(frame, 0);                                                  \
        LkValue b = streams_bun_argument(frame, 1);                                                  \
        LkValue c = streams_bun_argument(frame, 2);                                                  \
        (void)a, (void)b, (void)c;                                                                   \
        return result;                                                                               \
    }
RUST_FUNCTIONS(X)
#undef X

static JSValue rust_functions(JSContext *ctx)
{
    JSValue object = JS_NewObject(ctx);
#define X(name, result) JS_SetPropertyStr(ctx, object, #name, lk_new_host_function(ctx, #name, 1, rust_##name, false));
    RUST_FUNCTIONS(X)
#undef X
    return object;
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, message), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    JS_DefinePropertyValueStr(context, error, "code", JS_NewString(context, code), JS_PROP_C_W_E);
    return error;
}

JSValue lk_error_inspected(JSContext *asked, LkValue value)
{
    LkValue text = signal_call("inspectValue", 1, &value);
    return text == LK_EMPTY ? JS_EXCEPTION : lk_dup(text);
}

static JSValue load(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!name)
        return JS_EXCEPTION;
    int32_t id = lk_builtin_module_id(name, length);
    JSValue module = id < 0 ? JS_ThrowReferenceError(ctx, "there is no module %s", name) : builtins_module(ctx, id);
    JS_FreeCString(ctx, name);
    return module;
}

static JSValue print(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    fwrite(text, 1, length, stdout);
    putchar('\n');
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue collect_garbage(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_RunGC(ctx->rt);
    return JS_UNDEFINED;
}

/// Bytes of the heap in use, after a collection.
static JSValue memory_used(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSMemoryUsage usage;
    JS_RunGC(ctx->rt);
    JS_ComputeMemoryUsage(ctx->rt, &usage);
    return JS_NewInt64(ctx, usage.malloc_size);
}

/// 0: no limit.
static JSValue set_text_limit(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int64_t length;
    if (JS_ToInt64(ctx, &length, argv[0]))
        return JS_EXCEPTION;
    Bun__stringSyntheticAllocationLimit = length ? (size_t)length : SIZE_MAX;
    return JS_UNDEFINED;
}

/// `withMemory(room, function)`: calls it while the heap may grow by that many bytes, and returns what it throws. No
/// script can catch the error of a full heap.
static JSValue with_memory(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int64_t room;
    if (argc < 2)
        return JS_ThrowTypeError(ctx, "withMemory takes a number of bytes and a function");
    if (JS_ToInt64(ctx, &room, argv[0]))
        return JS_EXCEPTION;
    JS_SetMemoryLimit(ctx->rt, ctx->rt->malloc_state.malloc_size + room);
    JSValue result = JS_Call(ctx, argv[1], JS_UNDEFINED, 0, NULL);
    JS_SetMemoryLimit(ctx->rt, 0);
    if (JS_IsException(result))
        return JS_GetException(ctx);
    JS_FreeValue(ctx, result);
    return JS_UNDEFINED;
}

static JSValue get_async_context(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_GetAsyncContext(ctx->rt);
}

static JSValue set_async_context(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_SetAsyncContext(ctx->rt, js_dup(argv[0]));
    return JS_UNDEFINED;
}

static JSValue closed_promise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_host_function(ctx, LK_BINDING_webStreamClosedPromise);
}

static JSValue controller_error(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_host_function(ctx, LK_BINDING_webStreamControllerError);
}

static JSValue run_file(const char *path)
{
    size_t length;
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    rewind(file);
    char *text = malloc(length + 1);
    if (fread(text, 1, length, file) != length)
        exit(2);
    text[length] = 0;
    fclose(file);
    JSValue result = JS_Eval(ctx, text, length, path, JS_EVAL_TYPE_GLOBAL);
    free(text);
    if (JS_IsException(result))
        print_error(path);
    return result;
}

/// The event loop: jobs, rejections that nobody handled, then the next timer of world.js. Its clock jumps.
static void run_waiting(void)
{
    bool more = true;
    while (more) {
        size_t mark = lk_scope_open(runtime);
        lk_run_jobs(rt);
        lk_report_rejections(ctx);
        JSValue result = call_global("runNextTimer", 0, NULL);
        more = JS_IsJobPending(rt) || (JS_IsBool(result) && JS_VALUE_GET_BOOL(result));
        JS_FreeValue(ctx, result);
        lk_scope_close(runtime, mark);
    }
}

/// What `onUncaughtError` collected and no test has taken.
static void report_uncaught(void)
{
    JSValue errors = call_global("takeUncaughtErrors", 0, NULL);
    int64_t count = 0;
    if (!JS_IsException(errors) && JS_GetLength(ctx, errors, &count))
        print_error("takeUncaughtErrors");
    for (int64_t i = 0; i < count; i++) {
        JS_Throw(ctx, JS_GetPropertyInt64(ctx, errors, i));
        print_error("nobody took");
    }
    JS_FreeValue(ctx, errors);
}

#define G(name, function) JS_SetPropertyStr(ctx, ctx->global_obj, name, JS_NewCFunction(ctx, function, name, 1))
#define X(name)                                                    \
    static JSValue define_##name(void)                             \
    {                                                              \
        LkValue constructor = get##name##Constructor(ctx);         \
        return constructor == LK_EMPTY ? JS_EXCEPTION : lk_dup(constructor); \
    }
#define STREAM_CLASSES(X)              \
    X(ByteLengthQueuingStrategy)       \
    X(CompressionStream)               \
    X(DecompressionStream)             \
    X(TextEncoderStream)               \
    X(TextDecoderStream)               \
    X(CountQueuingStrategy)            \
    X(ReadableByteStreamController)    \
    X(ReadableStream)                  \
    X(ReadableStreamBYOBReader)        \
    X(ReadableStreamBYOBRequest)       \
    X(ReadableStreamDefaultController) \
    X(ReadableStreamDefaultReader)     \
    X(TransformStream)                 \
    X(TransformStreamDefaultController) \
    X(WritableStream)                  \
    X(WritableStreamDefaultController) \
    X(WritableStreamDefaultWriter)
STREAM_CLASSES(X)
#undef X

/// `program <standins.js> <world.js> <file.js>…`: runs the files in one realm.
int main(int argc, char **argv)
{
    rt = lk_runtime_create(&failures);
    runtime = lk_runtime_of(rt);
    JS_SetMaxStackSize(rt, 4 << 20);
    lk_promise_install(rt);
    ctx = lk_context_create(rt, &failures);
    size_t mark = lk_scope_open(runtime);
    if (!lk_builtins_init(ctx))
        print_error("lk_builtins_init");
    G("load", load);
    G("print", print);
    G("collectGarbage", collect_garbage);
    G("memoryUsed", memory_used);
    G("setTextLimit", set_text_limit);
    G("withMemory", with_memory);
    G("getAsyncContext", get_async_context);
    G("setAsyncContext", set_async_context);
    G("closedPromiseFunction", closed_promise);
    G("controllerErrorFunction", controller_error);
    JS_SetPropertyStr(ctx, ctx->global_obj, "rust", rust_functions(ctx));
    JS_SetPropertyStr(ctx, ctx->global_obj, "natives", lk_dup(lk_builtins_natives(ctx)));
    standins = run_file(argv[1]);
    if (!JS_IsException(standins)) {
        JS_SetPropertyStr(ctx, ctx->global_obj, "standins", js_dup(standins));
        JS_FreeValue(ctx, run_file(argv[2]));
    }
#define X(name)                                                                                                    \
    if (!failures) {                                                                                               \
        JSValue constructor = define_##name();                                                                     \
        if (JS_IsException(constructor)                                                                            \
            || JS_DefinePropertyValueStr(ctx, ctx->global_obj, #name, constructor, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0) \
            print_error(#name);                                                                                    \
    }
    STREAM_CLASSES(X)
#undef X
    for (int i = 3; i < argc && !failures; i++) {
        JS_FreeValue(ctx, run_file(argv[i]));
        run_waiting();
        report_uncaught();
    }
    JS_FreeValue(ctx, standins);
    lk_scope_close(runtime, mark);
    lk_context_destroy(ctx);
    int64_t left = lk_runtime_destroy(rt);
    if (left) {
        fprintf(stderr, "%lld objects are left at exit\n", (long long)left);
        failures++;
    }
    return failures ? 1 : 0;
}
