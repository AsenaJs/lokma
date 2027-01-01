#include "../builtins.h"
#include "../module_env.h"
#include "../left_out.h"
#include "missing_part.h"
#include "ErrorCode.generated.h"
#include <poll.h>
#include <pthread.h>

typedef struct ErrorZigPosition {
    int32_t line;
    int32_t column;
    int32_t byte;
} ErrorZigPosition;

typedef struct ErrorZigFrame {
    BunString function_name;
    BunString source_url;
    ErrorZigPosition position;
    uint8_t code_type;
    bool is_async;
    bool remapped;
    bool is_of_throw;
    int32_t index;
} ErrorZigFrame;

typedef struct ErrorZigTrace {
    BunString *source_lines;
    int32_t *source_line_numbers;
    uint8_t source_lines_length;
    uint8_t source_lines_to_collect;
    ErrorZigFrame *frames;
    uint8_t frames_length;
    uint8_t frames_capacity;
    uint8_t frames_source;
    void *source_provider;
} ErrorZigTrace;

typedef struct ErrorZigException {
    uint8_t type;
    uint16_t runtime_type;
    int32_t errno_;
    BunString syscall;
    BunString system_code;
    BunString path;
    BunString name;
    BunString message;
    ErrorZigTrace stack;
    void *exception;
    bool remapped;
    int32_t fd;
    BunString browser_url;
} ErrorZigException;

typedef struct ErrorSystemError {
    int32_t errno_;
    BunString code;
    BunString message;
    BunString path;
    BunString syscall;
    BunString hostname;
    int32_t fd;
    BunString dest;
} ErrorSystemError;

typedef struct ErrorArguments {
    const LkValue *values;
    size_t length;
} ErrorArguments;

_Static_assert(sizeof(ErrorZigFrame) == 72, "the layout of ZigStackFrame in src/jsc/ZigStackFrame.rs");
_Static_assert(sizeof(ErrorZigTrace) == 48, "the layout of ZigStackTrace in src/jsc/ZigStackTrace.rs");
_Static_assert(offsetof(ErrorZigException, stack) == 128, "the layout of ZigException in src/jsc/ZigException.rs");
_Static_assert(sizeof(ErrorZigException) == 216, "the layout of ZigException in src/jsc/ZigException.rs");
_Static_assert(sizeof(ErrorSystemError) == 160, "the layout of SystemError in src/jsc/SystemError.rs");

void Bun__remapStackFramePositions(void *bun_vm, ErrorZigFrame *frames, size_t count);
void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
void Bun__reportError(JSContext *ctx, LkValue error);
BunString Bun__inspect_singleline(JSContext *ctx, LkValue value);
LkValue Bun__Process__getExecArgv(JSContext *ctx);
bool Bun__isCodeGenerationDisallowedByTrimming(void);
void lk_forbid_execution(JSRuntime *rt);

void JSC__JSGlobalObject__throwTerminationException(JSContext *ctx);

enum {
    ERROR_CODE_NONE = 0,
    ERROR_CODE_EVAL = 1,
    ERROR_CODE_MODULE = 2,
    ERROR_CODE_FUNCTION = 3,
    ERROR_CODE_GLOBAL = 4,
    ERROR_CODE_CONSTRUCTOR = 6,
};

enum {
    ERROR_FRAMES_NONE = 0,
    ERROR_FRAMES_OF_ERROR = 1,
    ERROR_FRAMES_OF_THROW = 2,
};

enum {
    ERROR_TYPE_ERROR = 0,
    ERROR_TYPE_SYNTAX = 4,
    ERROR_TYPE_AGGREGATE = 7,
    ERROR_TYPE_SUPPRESSED = 8,
    ERROR_TYPE_OUT_OF_MEMORY = 8,
    ERROR_TYPE_STACK_OVERFLOW = 253,
};

extern size_t Bun__stringSyntheticAllocationLimit;

#define ERROR_DEFAULT_LIMIT 10
#define ERROR_THROW_LIMIT 100
#define ERROR_STACK_OVERFLOW_TEXT "Maximum call stack size exceeded."
#define ERROR_TOO_LONG_TEXT "The error message exceeds the maximum string length"
#define ERROR_ABORT_TEXT "The operation was aborted"

typedef struct ErrorFrame {
    WriteBarrier function;
    uint32_t pc;
    uint8_t code_type;
    bool has_position;
    bool is_constructor;
    bool is_async;
    bool is_host;
    bool is_implicit;
} ErrorFrame;

typedef struct ErrorTrace {
    WriteBarrier thrown;
    WriteBarrier parsed_file;
    int parsed_line;
    int parsed_column;
    uint8_t type;
    bool stays_without_position;
    uint32_t count;
    ErrorFrame frames[];
} ErrorTrace;

typedef struct ErrorRuntime {
    JSClassID trace_class;
    const LkClass *exception_class;
    JSValue termination;
    JSValue termination_cell;
    _Atomic(bool) trap;
    bool has_termination_request;
    /// The request came from outside of the script that runs, so no run of `node:vm` may take it for its own.
    bool must_end;
    bool is_capturing;
    bool is_preparing;
    JSAtom call_site_data;
    char description[256];
} ErrorRuntime;

typedef struct ErrorRealm {
    WriteBarrier default_prepare;
    WriteBarrier prototypes[LK_ERROR_CODE_COUNT];
    bool initialized;
} ErrorRealm;

enum {
    ERROR_EXCEPTION_VALUE,
    ERROR_EXCEPTION_TRACE,
    ERROR_EXCEPTION_ASYNC_CONTEXT,
    ERROR_EXCEPTION_SLOTS,
};

static void error_runtime_release(JSRuntime *rt, void *opaque)
{
    ErrorRuntime *state = opaque;
    JS_FreeValueRT(rt, state->termination);
    JS_FreeValueRT(rt, state->termination_cell);
    state->termination = JS_UNDEFINED;
    state->termination_cell = JS_UNDEFINED;
    JS_FreeAtomRT(rt, state->call_site_data);
    state->call_site_data = JS_ATOM_NULL;
}

static const LkStateOps error_runtime_ops = {
    .size = sizeof(ErrorRuntime),
    .release = error_runtime_release,
};

static void error_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ErrorRealm *realm = opaque;
    if (!realm->initialized)
        return;
    WriteBarrier_mark(rt, &realm->default_prepare, mark);
    for (int i = 0; i < LK_ERROR_CODE_COUNT; i++)
        WriteBarrier_mark(rt, &realm->prototypes[i], mark);
}

static void error_realm_release(JSRuntime *rt, void *opaque)
{
    ErrorRealm *realm = opaque;
    if (!realm->initialized)
        return;
    lk_field_clear(rt, &realm->default_prepare);
    for (int i = 0; i < LK_ERROR_CODE_COUNT; i++)
        lk_field_clear(rt, &realm->prototypes[i]);
}

static const LkStateOps error_realm_ops = {
    .size = sizeof(ErrorRealm),
    .mark = error_realm_mark,
    .release = error_realm_release,
};

static void error_trace_free(JSRuntime *rt, ErrorTrace *trace)
{
    WriteBarrier_destroy(rt, &trace->thrown);
    WriteBarrier_destroy(rt, &trace->parsed_file);
    for (uint32_t i = 0; i < trace->count; i++)
        WriteBarrier_destroy(rt, &trace->frames[i].function);
    js_free_rt(rt, trace);
}

static void error_trace_finalizer(JSRuntime *rt, JSValueConst v)
{
    JSClassID id;
    ErrorTrace *trace = JS_GetAnyOpaque(v, &id);
    if (trace)
        error_trace_free(rt, trace);
}

static void error_trace_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    JSClassID id;
    ErrorTrace *trace = JS_GetAnyOpaque(v, &id);
    if (!trace)
        return;
    WriteBarrier_mark(rt, &trace->thrown, mark);
    WriteBarrier_mark(rt, &trace->parsed_file, mark);
    for (uint32_t i = 0; i < trace->count; i++)
        WriteBarrier_mark(rt, &trace->frames[i].function, mark);
}

static ErrorRuntime *error_runtime(JSRuntime *rt)
{
    ErrorRuntime *state = lk_runtime_state(rt, LK_UNIT_ERROR, &error_runtime_ops);
    if (!state->exception_class) {
        state->termination = JS_UNDEFINED;
        state->termination_cell = JS_UNDEFINED;
        lk_register_internal_class(lk_runtime_of(rt), &state->trace_class, &(JSClassDef){
            .class_name = "StackTrace",
            .finalizer = error_trace_finalizer,
            .gc_mark = error_trace_mark,
        });
        state->exception_class = lk_class_register(rt, "Exception", ERROR_EXCEPTION_SLOTS, NULL);
    }
    return state;
}

static ErrorTrace *error_trace_of(JSRuntime *rt, JSValueConst v)
{
    return JS_GetOpaque(v, error_runtime(rt)->trace_class);
}

static ErrorRealm *error_realm(JSContext *ctx)
{
    ErrorRealm *realm = lk_state(ctx, LK_UNIT_ERROR, &error_realm_ops);
    if (!realm->initialized) {
        realm->initialized = true;
        WriteBarrier_initialize(&realm->default_prepare, JS_UNDEFINED);
        for (int i = 0; i < LK_ERROR_CODE_COUNT; i++)
            WriteBarrier_initialize(&realm->prototypes[i], JS_UNDEFINED);
    }
    return realm;
}

static bool error_same_value(JSValueConst a, JSValueConst b)
{
    return lk_peek(a) == lk_peek(b);
}

static JSValueConst error_trace_of_throw(JSRuntime *rt, JSValueConst thrown)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        ErrorTrace *trace = error_trace_of(rt, ctx->error_back_trace);
        if (trace && error_same_value(WriteBarrier_get(&trace->thrown), thrown))
            return ctx->error_back_trace;
    }
    return JS_UNDEFINED;
}

static JSContext *error_realm_with_trace(JSRuntime *rt)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        if (error_trace_of(rt, ctx->error_back_trace))
            return ctx;
    }
    return NULL;
}

/// There is one pending exception, and the realm of the function that threw holds its frames. Letting go of them can end a realm,
/// so the search starts again each time.
static void error_forget_throw(JSRuntime *rt)
{
    JSContext *ctx;
    while ((ctx = error_realm_with_trace(rt))) {
        JSValue holder = ctx->error_back_trace;
        ctx->error_back_trace = JS_UNDEFINED;
        JS_FreeValueRT(rt, holder);
    }
}

/// Takes what is pending. The same value may be thrown again somewhere else, so the frames of this throw are forgotten.
static JSValue error_take_pending(JSContext *ctx)
{
    JSValue taken = JS_GetException(ctx);
    if (JS_IsObject(error_trace_of_throw(ctx->rt, taken)))
        error_forget_throw(ctx->rt);
    return taken;
}

static void error_drop_pending(JSContext *ctx)
{
    JS_FreeValue(ctx, error_take_pending(ctx));
}

static JSObject *error_object(JSValueConst v)
{
    return JS_IsError(v) ? JS_VALUE_GET_OBJ(v) : NULL;
}

/// The value of a data property that `object` has itself. Runs no JavaScript, and is borrowed.
static JSValueConst error_own_data(JSObject *object, JSAtom atom)
{
    return js_own_data(object, atom);
}

static bool error_has_text(JSValueConst v)
{
    return JS_IsString(v) && !JS_IsEmptyString(v);
}

/// The global object of any realm gets no `stack`, as in the stock Bun.
static bool error_is_global_object(JSRuntime *rt, JSValueConst value)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        if (JS_VALUE_GET_PTR(list_entry(el, JSContext, link)->global_obj) == JS_VALUE_GET_PTR(value))
            return true;
    }
    return false;
}

/// A callback that stands inside of a loop of the engine has no function object. A frame holds its code in place of it.
static JSCode *error_code_of(JSValueConst function)
{
    JSCode *code = js_value_code(function);
    return code ? code : js_function_code(function);
}

/// The name of a function in a stack: what the program sees without running a getter. Undefined if it has none.
static JSValue error_function_name(JSContext *ctx, JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) == JS_TAG_FUNCTION_BYTECODE) {
        JSAtom name = js_code_name(error_code_of(function));
        return name ? JS_AtomToString(ctx, name) : js_empty_string(ctx->rt);
    }
    if (JS_VALUE_GET_TAG(function) != JS_TAG_OBJECT)
        return JS_UNDEFINED;
    JSObject *object = JS_VALUE_GET_OBJ(function);
    if (js_class_of(object) == JS_CLASS_PROXY)
        return JS_UNDEFINED;
    JSAtom display_name = JS_NewAtom(ctx, "displayName");
    if (display_name == JS_ATOM_NULL) {
        error_drop_pending(ctx);
        return JS_UNDEFINED;
    }
    JSValueConst name = error_own_data(object, display_name);
    JS_FreeAtom(ctx, display_name);
    if (error_has_text(name))
        return js_dup(name);
    name = error_own_data(object, JS_ATOM_name);
    if (error_has_text(name))
        return js_dup(name);
    JSCode *code = js_function_code(function);
    if (!code || js_code_name(code) == JS_ATOM_NULL || js_code_name(code) == JS_ATOM_empty_string)
        return JS_UNDEFINED;
    JSValue text = JS_AtomToString(ctx, js_code_name(code));
    if (JS_IsException(text)) {
        error_drop_pending(ctx);
        return JS_UNDEFINED;
    }
    return text;
}

/// The name of a function that waits in a stack: as in the stock Bun, the one in its source, whatever `name` says now. The
/// engine keeps none for a method, src/js writes it to the private name `stackName` where that matters.
static JSValue error_waiting_name(JSContext *ctx, JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) == JS_TAG_OBJECT) {
        JSValueConst symbol = lk_decode(lk_private_symbol(ctx->rt, LK_PRIVATE_stackName));
        JSValueConst name = error_own_data(JS_VALUE_GET_OBJ(function), js_symbol_to_atom(ctx, symbol));
        if (error_has_text(name))
            return js_dup(name);
    }
    const JSCode *code = js_function_code(function);
    if (code && js_code_name(code) != JS_ATOM_NULL && js_code_name(code) != JS_ATOM_empty_string && js_code_name(code) != JS_ATOM__eval_) {
        JSValue name = JS_AtomToString(ctx, js_code_name(code));
        if (!JS_IsException(name))
            return name;
        error_drop_pending(ctx);
    }
    if (JS_VALUE_GET_TAG(function) == JS_TAG_OBJECT) {
        JSValueConst name = error_own_data(JS_VALUE_GET_OBJ(function), JS_ATOM_name);
        if (error_has_text(name))
            return js_dup(name);
    }
    return error_function_name(ctx, function);
}

static JSValueConst error_promise_of(JSValueConst resolve)
{
    if (js_promise_of(resolve))
        return resolve;
    JSPromiseFunctionData *data = JS_GetOpaque(resolve, JS_CLASS_PROMISE_RESOLVE_FUNCTION);
    return data ? WriteBarrier_get(&data->promise) : JS_UNDEFINED;
}

/// What resolves the promise of a combinator: `finish`, or for `Promise.allKeyed()` and `allSettledKeyed()` the last value
/// that `finish` holds.
static JSValueConst error_resolve_of_combinator(JSValueConst finish)
{
    JSCFunctionDataRecord *record = JS_GetOpaque(finish, JS_CLASS_C_FUNCTION_DATA);
    return record && record->data_len ? WriteBarrier_get(&record->data[record->data_len - 1]) : finish;
}

static bool error_is_module_body(JSValueConst function)
{
    const JSCode *code = js_function_code(function);
    return code && js_code_name(code) == JS_ATOM__eval_ && js_code_kind(code) == JS_FUNC_ASYNC;
}

static JSWaiting *error_unless_module_body(JSWaiting *waiting)
{
    JSValueConst function = js_waiting_function(waiting);
    return JS_IsUndefined(function) || error_is_module_body(function) ? NULL : waiting;
}

/// The suspended async function that goes on when `promise` settles. Follows `then()`, `return promise` and the
/// combinators. The top level of a module is none: as in the stock Bun, its `await` does not show in a stack.
static JSWaiting *error_awaiting(JSValueConst promise)
{
    for (int hops = 0; hops < 32; hops++) {
        JSPromiseData *data = js_promise_of(promise);
        if (!data || data->promise_state != JS_PROMISE_PENDING || !js_promise_first(data))
            return NULL;
        const JSJobEntry *reaction = js_promise_first(data);
        JSWaiting *waiting = js_async_handler_of(reaction);
        if (waiting)
            return error_unless_module_body(waiting);
        JSValueConst next = WriteBarrier_get(&reaction->argv[0]), handles = WriteBarrier_get(&reaction->argv[2]);
        if (JS_VALUE_GET_TAG(handles) == JS_TAG_OBJECT) {
            JSObject *handler = JS_VALUE_GET_OBJ(handles);
            if (js_class_of(handler) == JS_CLASS_ASYNC_FUNCTION_RESOLVE)
                return error_unless_module_body(js_fields(handler, async_function_data));
            if (js_class_of(handler) == JS_CLASS_PROMISE_RESOLVE_FUNCTION)
                next = handles;
            else if (js_class_of(handler) == JS_CLASS_C_FUNCTION_DATA && js_fields(handler, c_function_data_record)->func == js_promise_all_resolve_element)
                next = error_resolve_of_combinator(WriteBarrier_get(&js_fields(handler, c_function_data_record)->data[3]));
        }
        promise = error_promise_of(next);
    }
    return NULL;
}

/// `outermost_async` is the async function that lies furthest down on the stack. Below the stack, with `is_async`, the walk goes on over the functions that wait for each other.
typedef struct ErrorWalk {
    JSWalk at;
    JSWaiting *outermost_async;
    JSWaiting *waiting;
    JSWaiting *seen;
    size_t since_seen;
    size_t span;
    bool is_async;
} ErrorWalk;

static void error_walk_to_awaiting(ErrorWalk *walk, JSValueConst promise)
{
    walk->is_async = true;
    walk->waiting = error_awaiting(promise);
    if (walk->waiting)
        js_walk_to_waiting(&walk->at, walk->waiting);
    else
        js_walk_stop(&walk->at);
}

/// Promises that wait for each other make a chain of async callers without an end. It is cut soon after a function comes again.
static void error_walk_cut_cycle(ErrorWalk *walk)
{
    if (walk->waiting == walk->seen) {
        js_walk_stop(&walk->at);
    } else if (++walk->since_seen > walk->span) {
        walk->seen = walk->waiting;
        walk->span = walk->span * 2 + 1;
        walk->since_seen = 0;
    }
}

static bool error_keeps_tail_frames;

/// `BUN_JSC_useTailCalls=0`, for the whole process: a stack keeps the frames that wait for a call whose value they return.
void lk_error_keep_tail_frames(void)
{
    error_keeps_tail_frames = true;
}

/// A frame of strict code that waits for a call whose value it returns. JavaScriptCore has removed it from the stack by
/// then, so the stock Bun shows none. A constructor keeps its frame, and so does `return new C(...list)`. Only a
/// frame that has a callee can be asked.
static bool error_left_by_a_tail_call(const JSWalk *walk)
{
    return !error_keeps_tail_frames && js_walk_code(walk) && js_code_is(js_walk_code(walk), JSCodeFlag_strict) && !js_walk_is_constructor(walk) && js_walk_returns_result(walk);
}

static void error_walk_next(ErrorWalk *walk)
{
    if (walk->is_async) {
        error_walk_to_awaiting(walk, error_promise_of(js_waiting_resolver(walk->waiting)));
        error_walk_cut_cycle(walk);
        return;
    }
    JSWaiting *running = js_frame_waiting(js_walk_frame(&walk->at));
    if (running)
        walk->outermost_async = running;
    js_walk_next(&walk->at);
    while (!js_walk_is_over(&walk->at) && error_left_by_a_tail_call(&walk->at))
        js_walk_next(&walk->at);
    if (js_walk_is_over(&walk->at) && walk->outermost_async)
        error_walk_to_awaiting(walk, error_promise_of(js_waiting_resolver(walk->outermost_async)));
}

/// `Function.prototype.call`, `apply`, `Reflect.apply` and `Reflect.construct`, which have no frame in the stack of the stock Bun.
static bool error_only_forwards(JSValueConst function)
{
    const JSObject *object = JS_VALUE_GET_OBJ(function);
    return js_class_of(object) == JS_CLASS_C_FUNCTION
        && (js_fields(object, cfunc).c_function.generic == js_function_call || js_fields(object, cfunc).c_function.generic == js_reflect_apply
            || js_fields(object, cfunc).c_function.generic == js_reflect_construct || js_fields(object, cfunc).c_function.generic_magic == js_function_apply);
}

/// Native code emits an event of `process` by a call of its `emit`. The stock Bun calls the listeners from C++ then, and
/// their stack ends with them.
static bool error_is_emit_of_native_code(const JSWalk *walk)
{
    if (js_walk_code(walk) || js_caller_frame(js_walk_frame(walk)))
        return false;
    JSValueConst name = error_own_data(JS_VALUE_GET_OBJ(js_walk_function(walk)), JS_ATOM_name);
    if (JS_VALUE_GET_TAG(name) != JS_TAG_STRING)
        return false;
    JSString *text = JS_VALUE_GET_STRING(name);
    return !js_text_is_wide(text) && js_text_length(text) == 4 && !memcmp(str8(text), "emit", 4);
}

LkHostFunction jsFunctionMakeErrorWithCode;

/// `$makeErrorWithCode` has no name, and its frame is shown all the same: `at unknown`, as in Bun.
static bool error_is_maker_of_errors(JSValueConst function)
{
    JSObject *object = JS_VALUE_GET_OBJ(function);
    return js_class_of(object) == lk_thread_runtime->host_function_class
        && ((const LkHostFunctionData *)js_fields(object, opaque))->function == jsFunctionMakeErrorWithCode;
}

/// The engine's own closures have no name and are nothing that a program called.
static bool error_is_shown(const JSWalk *walk)
{
    JSValueConst function = js_walk_function(walk);
    if (js_walk_code(walk) && JS_IsUndefined(function))
        return true;
    if (!JS_IsObject(function) || error_only_forwards(function) || error_is_emit_of_native_code(walk))
        return false;
    return js_walk_code(walk) || error_is_maker_of_errors(function) || error_has_text(error_own_data(JS_VALUE_GET_OBJ(function), JS_ATOM_name));
}

static bool error_atom_is(JSContext *ctx, JSAtom atom, const char *text)
{
    char buffer[ATOM_GET_STR_BUF_SIZE];
    return atom != JS_ATOM_NULL && !strcmp(JS_AtomGetStr(ctx, buffer, sizeof(buffer), atom), text);
}

static uint8_t error_code_type(JSContext *ctx, const JSWalk *walk)
{
    const JSCode *code = js_walk_code(walk);
    if (js_code_name(code) != JS_ATOM__eval_)
        return js_walk_is_constructor(walk) ? ERROR_CODE_CONSTRUCTOR : ERROR_CODE_FUNCTION;
    if (js_code_kind(code) == JS_FUNC_ASYNC)
        return ERROR_CODE_MODULE;
    return error_atom_is(ctx, js_code_file(code), "<input>") ? ERROR_CODE_EVAL : ERROR_CODE_GLOBAL;
}

/// The constructor of a class that writes none is code of Bun, with a column of its own and no file. 0 for every other function.
static int error_implicit_column(const JSCode *code)
{
    switch (js_code_default_constructor(code)) {
    case JSDefaultConstructor_none: return 0;
    case JSDefaultConstructor_base: return 11;
    case JSDefaultConstructor_derived: return 28;
    }
    abort();
}

/// What a function that runs says about the script that runs, for the engine. Only for functions that have bytecode.
static int error_role_of_frame(const JSWalk *walk)
{
    if (error_left_by_a_tail_call(walk))
        return JS_FRAME_HAS_LEFT;
    return js_code_is(js_walk_code(walk), JSCodeFlag_builtin) || error_implicit_column(js_walk_code(walk)) ? JS_FRAME_OF_HOST : JS_FRAME_OF_SCRIPT;
}

/// The function of a walk, or its code if it has none.
static JSValueConst error_function_of(const JSWalk *walk)
{
    JSCode *code = js_walk_code(walk);
    return code && JS_IsUndefined(js_walk_function(walk)) ? js_code_value(code) : js_walk_function(walk);
}

/// What a trace keeps of a function that runs. Whoever has the frame lets go of it: error_trace_add() or error_frame_drop().
static ErrorFrame error_frame_of(JSContext *ctx, const ErrorWalk *walk)
{
    JSCode *code = js_walk_code(&walk->at);
    JSValueConst function = error_function_of(&walk->at);
    ErrorFrame frame = { .is_async = walk->is_async };
    WriteBarrier_initialize(&frame.function, function);
    frame.is_host = JS_GetOpaque(function, lk_runtime(ctx)->host_function_class) != NULL;
    if (!code)
        return frame;
    frame.code_type = error_code_type(ctx, &walk->at);
    frame.is_constructor = frame.code_type == ERROR_CODE_CONSTRUCTOR;
    int column = error_implicit_column(code);
    frame.is_implicit = column > 0;
    frame.has_position = frame.is_implicit || (js_walk_is_placed(&walk->at) && (js_code_line(code) > 0 || js_code_has_positions(code)));
    if (frame.is_implicit)
        frame.pc = column;
    else if (frame.has_position)
        frame.pc = js_walk_position(&walk->at);
    return frame;
}

static void error_frame_drop(JSContext *ctx, ErrorFrame *frame)
{
    WriteBarrier_destroy(ctx->rt, &frame->function);
}

/// The frame goes over. Nobody visits the trace yet, see error_trace_hold().
static void error_trace_add(ErrorTrace *trace, ErrorFrame frame)
{
    trace->frames[trace->count++] = frame;
}

/// Hands the trace to the object that holds it.
static void error_trace_hold(JSContext *ctx, JSValueConst holder, ErrorTrace *trace)
{
    JS_SetOpaque(holder, trace);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_PTR(holder));
}

/// The first frames are kept while they are counted. Only what lies below them is walked again.
static JSValue error_trace_create(JSContext *ctx, ErrorWalk start, size_t limit)
{
    enum { ERROR_USUAL_FRAMES = 16 };
    ErrorFrame usual[ERROR_USUAL_FRAMES];
    ErrorWalk below = { 0 };
    size_t count = 0;
    for (ErrorWalk walk = start; !js_walk_is_over(&walk.at) && count < limit; error_walk_next(&walk)) {
        if (!error_is_shown(&walk.at))
            continue;
        if (count < ERROR_USUAL_FRAMES)
            usual[count] = error_frame_of(ctx, &walk);
        else if (count == ERROR_USUAL_FRAMES)
            below = walk;
        count++;
    }
    ErrorTrace *trace = js_mallocz(ctx, sizeof(*trace) + sizeof(ErrorFrame) * count);
    if (!trace) {
        while (count)
            if (--count < ERROR_USUAL_FRAMES)
                error_frame_drop(ctx, &usual[count]);
        return JS_EXCEPTION;
    }
    WriteBarrier_initialize(&trace->thrown, JS_UNDEFINED);
    WriteBarrier_initialize(&trace->parsed_file, JS_UNDEFINED);
    while (trace->count < count && trace->count < ERROR_USUAL_FRAMES)
        error_trace_add(trace, usual[trace->count]);
    JSValue holder = JS_NewObjectProtoClass(ctx, JS_NULL, error_runtime(ctx->rt)->trace_class);
    if (JS_IsException(holder)) {
        error_trace_free(ctx->rt, trace);
        return holder;
    }
    for (ErrorWalk walk = below; !js_walk_is_over(&walk.at) && trace->count < count; error_walk_next(&walk))
        if (error_is_shown(&walk.at))
            error_trace_add(trace, error_frame_of(ctx, &walk));
    error_trace_hold(ctx, holder, trace);
    return holder;
}

static ErrorWalk error_walk_here(JSContext *ctx, bool skip_first)
{
    ErrorWalk walk = { .at = js_walk_begin(ctx->rt) };
    if (skip_first && !js_walk_is_over(&walk.at))
        error_walk_next(&walk);
    return walk;
}

/// `Error.stackTraceLimit`. Without a number there, an error gets no stack.
static bool error_stack_limit(JSContext *ctx, size_t *limit)
{
    if (!JS_IsObject(ctx->error_ctor))
        return false;
    JSValueConst value = error_own_data(JS_VALUE_GET_OBJ(ctx->error_ctor), JS_ATOM_stackTraceLimit);
    if (!JS_IsNumber(value))
        return false;
    double number = JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : JS_VALUE_GET_FLOAT64(value);
    if (!(number >= 1))
        *limit = 0;
    else
        *limit = number > INT32_MAX ? INT32_MAX : (size_t)number;
    return true;
}

static int error_materialize(JSContext *ctx, JSValueConst error, JSAtom atom);

static bool error_has_own(JSObject *object, JSAtom atom)
{
    return js_has_own(object, atom);
}

static void error_define_lazily(JSContext *ctx, JSValueConst error, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) {
        error_drop_pending(ctx);
        return;
    }
    JSObject *object = JS_VALUE_GET_OBJ(error);
    if (js_is_extensible(object) && !error_has_own(object, atom)
        && JS_DefineAutoInitProperty(ctx, error, atom, JS_AUTOINIT_ID_HOST, (void *)error_materialize, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        error_drop_pending(ctx);
    JS_FreeAtom(ctx, atom);
}

static bool error_trace_has_position(const ErrorTrace *trace)
{
    for (uint32_t i = 0; i < trace->count; i++)
        if (trace->frames[i].has_position)
            return true;
    return !JS_IsUndefined(WriteBarrier_get(&trace->parsed_file));
}

static const uint8_t error_type_numbers[JS_NATIVE_ERROR_COUNT] = {
    [JS_EVAL_ERROR] = 1,
    [JS_RANGE_ERROR] = 2,
    [JS_REFERENCE_ERROR] = 3,
    [JS_SYNTAX_ERROR] = ERROR_TYPE_SYNTAX,
    [JS_TYPE_ERROR] = 5,
    [JS_URI_ERROR] = 6,
    [JS_INTERNAL_ERROR] = ERROR_TYPE_ERROR,
    [JS_AGGREGATE_ERROR] = ERROR_TYPE_AGGREGATE,
    [JS_SUPPRESSED_ERROR] = ERROR_TYPE_SUPPRESSED,
};

static JSErrorEnum error_class_of(JSRuntime *rt, JSObject *error)
{
    struct list_head *el;
    for (JSObject *prototype = js_proto_of(error); prototype; prototype = js_proto_of(prototype)) {
        list_for_each(el, &rt->context_list) {
            JSContext *ctx = list_entry(el, JSContext, link);
            for (int i = 0; i < JS_NATIVE_ERROR_COUNT; i++)
                if (error_same_value(ctx->native_error_proto[i], JS_MKPTR(JS_TAG_OBJECT, prototype)))
                    return i;
        }
    }
    return JS_PLAIN_ERROR;
}

static bool error_message_is(JSObject *error, const char *text)
{
    JSValueConst message = error_own_data(error, JS_ATOM_message);
    if (JS_VALUE_GET_TAG(message) != JS_TAG_STRING)
        return false;
    JSString *string = JS_VALUE_GET_STRING(message);
    return !js_text_is_wide(string) && js_text_length(string) == strlen(text) && !memcmp(str8(string), text, js_text_length(string));
}

/// The type of an error that is being made. Its constructor knows it, and what the engine makes itself has a class and a fixed text.
static uint8_t error_type_when_made(JSContext *ctx, JSObject *error, bool by_constructor)
{
    if (by_constructor && js_top_frame(ctx->rt)) {
        JSObject *constructor = JS_VALUE_GET_OBJ(js_frame_function(js_top_frame(ctx->rt)));
        if (js_class_of(constructor) == JS_CLASS_C_FUNCTION && js_fields(constructor, cfunc).c_function.generic_magic == js_error_constructor)
            return js_fields(constructor, cfunc).magic < 0 ? ERROR_TYPE_ERROR : error_type_numbers[js_fields(constructor, cfunc).magic];
    }
    JSErrorEnum class = error_class_of(ctx->rt, error);
    if (class == JS_RANGE_ERROR && error_message_is(error, ERROR_STACK_OVERFLOW_TEXT))
        return ERROR_TYPE_STACK_OVERFLOW;
    if (class == JS_RANGE_ERROR && error_message_is(error, "Out of memory"))
        return ERROR_TYPE_OUT_OF_MEMORY;
    return class == JS_PLAIN_ERROR ? ERROR_TYPE_ERROR : error_type_numbers[class];
}

/// JSC::ErrorType, and what ZigException calls an error that ran out of stack or memory. It is known since the error was made: the trace
/// holds it, and when the trace is gone, its place in the error does.
static uint8_t error_type_of(JSRuntime *rt, JSObject *error)
{
    JSValueConst data = WriteBarrier_get(&js_fields(error, object_data));
    ErrorTrace *trace = error_trace_of(rt, data);
    if (trace)
        return trace->type;
    if (JS_VALUE_GET_TAG(data) == JS_TAG_INT)
        return JS_VALUE_GET_INT(data);
    JSErrorEnum class = error_class_of(rt, error);
    return class == JS_PLAIN_ERROR ? ERROR_TYPE_ERROR : error_type_numbers[class];
}

static void error_set_type(JSContext *ctx, JSValueConst v, uint8_t type)
{
    JSObject *error = error_object(v);
    if (!error)
        return;
    ErrorTrace *trace = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(error, object_data)));
    if (trace)
        trace->type = type;
    else
        WriteBarrier_setOwned(ctx->rt, &js_fields(error, object_data), error, js_int32(type));
}

/// `adds_position` is false where the stack of an error that had frames is captured again: what it has of a position stays where
/// it is, and what the program or a constructor has deleted does not come back.
static void error_set_trace(JSContext *ctx, JSValueConst error, JSValue holder, bool shows_empty_stack, bool adds_position)
{
    JSObject *object = JS_VALUE_GET_OBJ(error);
    ErrorTrace *trace = error_trace_of(ctx->rt, holder);
    trace->type = error_type_of(ctx->rt, object);
    WriteBarrier_setOwned(ctx->rt, &js_fields(object, object_data), object, holder);
    bool is_empty = !trace->count && JS_IsUndefined(WriteBarrier_get(&trace->parsed_file));
    if (!is_empty && adds_position) {
        if (error_trace_has_position(trace)) {
            error_define_lazily(ctx, error, "originalLine");
            error_define_lazily(ctx, error, "originalColumn");
            error_define_lazily(ctx, error, "line");
            error_define_lazily(ctx, error, "column");
            error_define_lazily(ctx, error, "sourceURL");
        }
    }
    if (!is_empty || shows_empty_stack)
        error_define_lazily(ctx, error, "stack");
}

static uint32_t error_unit_at(const LkStringView *view, size_t i)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
}

/// A file name without what the loader and `node:vm` put behind it, `\x01` and a number, to tell two modules of one name apart.
static JSValue error_shown_file(JSContext *ctx, JSValue text)
{
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, text, &view))
        return text;
    size_t shown = view.length;
    while (shown && error_unit_at(&view, shown - 1) >= '0' && error_unit_at(&view, shown - 1) <= '9')
        shown--;
    if (!shown || shown == view.length || error_unit_at(&view, shown - 1) != 1)
        return text;
    JSValue name = js_sub_string(ctx, JS_VALUE_GET_STRING(text), 0, shown - 1);
    JS_FreeValue(ctx, text);
    return name;
}

/// For an error of native code that shows none of the frames it was made under. The first read makes `stack`. A later capture gives it
/// no position: these are errors of a database, whose constructor deletes `line` and `column`.
void lk_error_give_empty_stack(JSContext *ctx, JSValueConst error)
{
    JSValue holder = error_trace_create(ctx, (ErrorWalk){ 0 }, 0);
    if (JS_IsException(holder)) {
        error_drop_pending(ctx);
        return;
    }
    error_trace_of(ctx->rt, holder)->stays_without_position = true;
    error_set_trace(ctx, error, holder, true, true);
}

/// Where the stack of an error begins. When `Error` makes one for a class that extends it, that is the place that has the `new`, and
/// the constructors between the two have no frame. `TypeError` and the others keep them.
static ErrorWalk error_walk_of_new(JSContext *ctx, const JSObject *error, bool skip_first)
{
    ErrorWalk start = error_walk_here(ctx, skip_first);
    const CallFrame *maker = js_top_frame(ctx->rt);
    if (!skip_first || !maker || !JS_IsObject(js_frame_function(maker)) || !js_proto_of(error))
        return start;
    const JSObject *function = JS_VALUE_GET_OBJ(js_frame_function(maker));
    if (js_class_of(function) != JS_CLASS_C_FUNCTION || js_fields(function, cfunc).c_function.constructor_magic != js_error_constructor
        || js_fields(function, cfunc).magic >= 0)
        return start;
    for (ErrorWalk walk = start; !js_walk_is_over(&walk.at) && !walk.is_async; error_walk_next(&walk)) {
        if (!js_walk_is_constructor(&walk.at) || !js_walk_code(&walk.at) || !js_code_is(js_walk_code(&walk.at), JSCodeFlag_derivedConstructor))
            continue;
        JSValueConst prototype = error_own_data(JS_VALUE_GET_OBJ(js_walk_function(&walk.at)), JS_ATOM_prototype);
        if (!JS_IsObject(prototype) || JS_VALUE_GET_OBJ(prototype) != js_proto_of(error))
            continue;
        error_walk_next(&walk);
        return walk;
    }
    return start;
}

/// Writes one line for an error to the end of the file at `path`: the process, the message, and the functions that ran, the
/// innermost first.
static void error_write_told(JSContext *ctx, const char *path, const char *message)
{
    DynBuf line;
    js_dbuf_init(ctx, &line);
    dbuf_printf(&line, "%d\t%s\t", (int)getpid(), message);
    const char *between = "";
    for (const CallFrame *frame = js_top_frame(ctx->rt); frame; frame = js_caller_frame(frame)) {
        JSCode *code = js_function_code(js_frame_function(frame));
        if (!code)
            continue;
        const char *name = JS_AtomToCString(ctx, js_code_name(code));
        const char *file = JS_AtomToCString(ctx, js_code_file(code));
        dbuf_printf(&line, "%s%s@%s:%d", between, name ? name : "", file ? file : "", js_code_line(code));
        between = " < ";
        JS_FreeCString(ctx, name);
        JS_FreeCString(ctx, file);
    }
    for (size_t i = 0; i < line.size; i++)
        if (line.buf[i] == '\n')
            line.buf[i] = ' ';
    dbuf_putc(&line, '\n');
    int file = dbuf_error(&line) ? -1 : open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (file >= 0) {
        (void)!write(file, line.buf, line.size);
        close(file);
    }
    dbuf_free(&line);
}

/// For the tests of a cut: writes each error about a missing part to the file that `LOKMA_CUT_TOLD` names, whoever makes it
/// and whether or not somebody shows it. Only an executable that was built with `LOKMA_CUT=tell` or `--keep=build:tell` has
/// this function (`src/lokma/cut/conditions.txt`), and what stands in its place in others does nothing.
__attribute__((noinline)) void lokma_tell_error(JSContext *ctx, JSValueConst error)
{
    static _Atomic(const char *) known;
    const char *path = atomic_load_explicit(&known, memory_order_relaxed);
    if (!path) {
        path = getenv("LOKMA_CUT_TOLD");
        path = path ? path : "";
        atomic_store_explicit(&known, path, memory_order_relaxed);
    }
    if (!*path)
        return;
    int before = errno;
    const char *message = lk_message_about_a_missing_part(ctx, error);
    if (message)
        error_write_told(ctx, path, message);
    JS_FreeCString(ctx, message);
    errno = before;
}

static _Atomic bool error_says_missing_parts;

void lk_error_say_missing_parts(void)
{
    atomic_store_explicit(&error_says_missing_parts, true, memory_order_relaxed);
}

/// Whether a line can be written to stderr at once. 0 if not now, because a pipe is full, and -1 if never.
static int error_can_say(void)
{
    struct pollfd stream = { STDERR_FILENO, POLLOUT, 0 };
    if (poll(&stream, 1, 0) < 1)
        return 0;
    return stream.revents & (POLLERR | POLLHUP | POLLNVAL) ? -1 : (stream.revents & POLLOUT) != 0;
}

/// Writes a line to stderr, once for each `name` in the whole process, Workers included, and no more than `most` of its kind.
/// One that finds no room is tried again with the next error about it.
static void error_say_once(const char *name, size_t name_length, const char *text, int length, int most)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t *said;
    static size_t count, size;
    static int limited;
    uint64_t hash = 14695981039346656037u;
    while (name_length--)
        hash = (hash ^ (uint8_t)*name++) * 1099511628211u;
    pthread_mutex_lock(&lock);
    bool is_new = !most || limited < most;
    for (size_t i = 0; i < count; i++)
        is_new &= said[i] != hash;
    int can_say = is_new ? error_can_say() : 0;
    if (can_say > 0) {
        char line[4096];
        int written = snprintf(line, sizeof(line), "lokma: %.*s\n", length, text);
        if (written >= (int)sizeof(line)) {
            written = sizeof(line) - 1;
            line[written - 1] = '\n';
        }
        if (write(STDERR_FILENO, line, written) < 0 && errno == EAGAIN)
            can_say = 0;
    }
    if (can_say && count == size) {
        uint64_t *more = realloc(said, (size ? size * 2 : 16) * sizeof(*said));
        if (more) {
            said = more;
            size = size ? size * 2 : 16;
        }
    }
    if (can_say && count < size)
        said[count++] = hash;
    limited += can_say && most;
    pthread_mutex_unlock(&lock);
}

void lk_error_say_refused_file(const char *message)
{
    enum { ERROR_MOST_FILES = 20 };
    int before = errno;
    error_say_once(message, strlen(message), message, strcspn(message, "\n"), ERROR_MOST_FILES);
    errno = before;
}

/// Writes the sentence about a missing part in `message` to stderr. The part is what `--keep` takes for it, or its name.
/// An error that the program has made around ours has other text in front, up to a colon, which is not written. The colon of
/// `s3: URLs` belongs to the name of a part.
static void error_say_missing_part(const char *message)
{
    const char *sentence = strstr(message, " left out of this executable");
    if (!sentence)
        return;
    const char *start = message;
    for (const char *at = message; at < sentence; at++)
        if (*at == '\n' || (at[0] == ':' && at[1] == ' ' && !(at - message > 1 && !strncmp(at - 2, "s3", 2))))
            start = at + (*at == '\n' ? 1 : 2);
    const char *keep = strstr(sentence, "--keep=");
    if (keep)
        error_say_once(keep, strcspn(keep, " \n"), start, strcspn(start, "\n"), 0);
    else
        error_say_once(start, sentence - start, start, strcspn(start, "\n"), 0);
}

/// Sees every error that is made, at the one place that all of them pass. So nobody who catches one about a missing part, in
/// the runtime or in the program, can hide it: the program may go another way then than it goes with that part.
static void error_note_missing_part(JSContext *ctx, JSValueConst error)
{
    lokma_tell_error(ctx, error);
    if (!atomic_load_explicit(&error_says_missing_parts, memory_order_relaxed))
        return;
    int before = errno;
    const char *message = lk_message_about_a_missing_part(ctx, error);
    if (message)
        error_say_missing_part(message);
    JS_FreeCString(ctx, message);
    errno = before;
}

static void error_give_stack(JSContext *ctx, JSValueConst error, const char *file, int line, int column, bool skip_first)
{
    JSObject *object = JS_VALUE_GET_OBJ(error);
    error_note_missing_part(ctx, error);
    size_t limit;
    JSValue holder = JS_NULL;
    WriteBarrier_setOwned(ctx->rt, &js_fields(object, object_data), object, js_int32(error_type_when_made(ctx, object, skip_first)));
    if (error_stack_limit(ctx, &limit) && limit) {
        holder = error_trace_create(ctx, error_walk_of_new(ctx, object, skip_first), limit);
        if (JS_IsException(holder)) {
            error_drop_pending(ctx);
            holder = JS_NULL;
        }
    }
    if (JS_IsNull(holder))
        return;
    ErrorTrace *trace = error_trace_of(ctx->rt, holder);
    if (file) {
        JSValue text = error_shown_file(ctx, JS_NewString(ctx, file));
        if (JS_IsException(text)) {
            error_drop_pending(ctx);
        } else {
            WriteBarrier_setOwned(ctx->rt, &trace->parsed_file, JS_VALUE_GET_PTR(holder), text);
            trace->parsed_line = line;
            trace->parsed_column = column;
        }
    }
    error_set_trace(ctx, error, holder, false, true);
}

static bool error_is_termination(JSRuntime *rt, JSValueConst v)
{
    ErrorRuntime *state = error_runtime(rt);
    return JS_IsObject(v) && (error_same_value(v, state->termination) || error_same_value(v, state->termination_cell));
}

static void error_record_throw(JSContext *ctx, JSValueConst thrown)
{
    if (JS_IsObject(error_trace_of_throw(ctx->rt, thrown)))
        return;
    error_forget_throw(ctx->rt);
    JSValue holder = error_trace_create(ctx, error_walk_here(ctx, false), ERROR_THROW_LIMIT);
    if (JS_IsException(holder)) {
        error_drop_pending(ctx);
        return;
    }
    WriteBarrier_set(ctx->rt, &error_trace_of(ctx->rt, holder)->thrown, JS_VALUE_GET_PTR(holder), thrown);
    ctx->error_back_trace = holder;
}

/// The engine calls it when it makes an error, and in every function that an exception leaves.
static void error_on_backtrace(JSContext *ctx, JSValueConst error, const char *file, int line, int column, bool skip_first)
{
    JSRuntime *rt = ctx->rt;
    ErrorRuntime *state = error_runtime(rt);
    if (state->is_capturing || error_is_termination(rt, error))
        return;
    state->is_capturing = true;
    JSValue pending = js_exception_take(rt);
    JSValue async_context = JS_GetExceptionAsyncContext(rt);
    JSObject *object = error_object(error);
    if (object && JS_IsUndefined(WriteBarrier_get(&js_fields(object, object_data))) && !error_has_own(object, JS_ATOM_stack))
        error_give_stack(ctx, error, file, line, column, skip_first);
    if (!JS_IsUninitialized(pending) && error_same_value(pending, error))
        error_record_throw(ctx, error);
    js_exception_set(ctx, pending);
    JS_FreeValue(ctx, rt->exception_async_context);
    rt->exception_async_context = async_context;
    state->is_capturing = false;
}

typedef struct ErrorSite {
    JSValue name;
    JSValue url;
    int line;
    int column;
    int original_line;
    int original_column;
    bool is_remapped;
} ErrorSite;

typedef struct ErrorSites {
    uint32_t count;
    ErrorSite parsed;
    ErrorSite frames[];
} ErrorSites;

static void error_drop_bun_string(BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_EMPTY };
}

static void error_replace_bun_string(BunString *slot, BunString value)
{
    error_drop_bun_string(slot);
    *slot = value;
}

/// The text of a value for Rust. If that throws, the exception is dropped and the text is empty.
static BunString error_text_for_rust(JSContext *ctx, JSValueConst v)
{
    BunString text = lk_to_bun(ctx, v);
    if (text.tag != LK_BUN_STRING_DEAD)
        return text;
    if (!error_is_termination(ctx->rt, js_exception_get(ctx->rt)))
        error_drop_pending(ctx);
    return (BunString){ .tag = LK_BUN_STRING_EMPTY };
}

/// Whether the query makes a module of another kind of the file, with code of its own: `?worker` and `?sharedworker`.
/// The stock Bun names such a module with its query.
static bool error_query_makes_a_module(const LkStringView *view, size_t query)
{
    static const char *const kinds[] = { "worker", "sharedworker" };
    for (size_t start = query + 1, end = start; end <= view->length; end++) {
        if (end < view->length && error_unit_at(view, end) != '&')
            continue;
        for (size_t i = 0; i < countof(kinds); i++) {
            size_t length = strlen(kinds[i]), at = 0;
            while (at < length && at < end - start && error_unit_at(view, start + at) == (uint8_t)kinds[i][at])
                at++;
            if (at == length && end - start == length)
                return true;
        }
        start = end + 1;
    }
    return false;
}

/// A module that was imported with a query is compiled under its key, which is the path and the query. A stack names the
/// file, and the source map is kept under it.
static JSValue error_without_query(JSContext *ctx, const JSCode *code, JSValue text)
{
    LkStringView view;
    if (!lk_view(ctx, text, &view) || !view.length || error_unit_at(&view, 0) != '/')
        return text;
    size_t query = 1;
    while (query < view.length && error_unit_at(&view, query) != '?')
        query++;
    if (query == view.length || error_query_makes_a_module(&view, query))
        return text;
    struct list_head *el;
    JSValue name = JS_AtomToString(ctx, js_code_file(code));
    LkStringView marked;
    bool is_module = !JS_IsException(name) && lk_view(ctx, name, &marked) && marked.length > view.length;
    JS_FreeValue(ctx, name);
    list_for_each(el, &js_code_realm(code)->loaded_modules)
        is_module |= list_entry(el, JSModuleDef, link)->module_name == js_code_file(code);
    if (!is_module)
        return text;
    JSValue path = js_sub_string(ctx, JS_VALUE_GET_STRING(text), 0, query);
    JS_FreeValue(ctx, text);
    return path;
}

static JSValue error_file_of(JSContext *ctx, const ErrorFrame *frame)
{
    JSCode *code = error_code_of(WriteBarrier_get(&frame->function));
    if (!code || js_code_file(code) == JS_ATOM_NULL || frame->is_implicit)
        return js_empty_string(ctx->rt);
    JSValueConst last = js_code_host_value(code);
    if (JS_VALUE_GET_TAG(last) == JS_TAG_SYMBOL) {
        JSAtom url = js_symbol_to_atom(ctx, last);
        return JS_AtomToString(ctx, url);
    }
    JSValue text = error_shown_file(ctx, JS_AtomToString(ctx, js_code_file(code)));
    if (JS_IsException(text)) {
        error_drop_pending(ctx);
        return js_empty_string(ctx->rt);
    }
    text = error_without_query(ctx, code, text);
    if (JS_IsException(text)) {
        error_drop_pending(ctx);
        return js_empty_string(ctx->rt);
    }
    return text;
}

static void error_position_of(JSContext *ctx, const ErrorFrame *frame, int *line, int *column)
{
    *line = 0;
    *column = 0;
    if (frame->is_implicit) {
        *line = 1;
        *column = frame->pc;
    } else if (frame->has_position)
        *line = js_code_position(ctx, error_code_of(WriteBarrier_get(&frame->function)), frame->pc, column);
}

/// The same for a call site and for a frame that is printed. They show the `new` of a `new X()`, the text of `stack` its `X`.
static void error_shown_position_of(JSContext *ctx, const ErrorFrame *frame, int *line, int *column)
{
    if (frame->is_implicit || !frame->has_position)
        error_position_of(ctx, frame, line, column);
    else
        *line = js_find_call_start(ctx, error_code_of(WriteBarrier_get(&frame->function)), frame->pc, column);
}

bool lk_error_throw_site(JSContext *ctx, JSValueConst error, const JSCode **code, int *line, int *column)
{
    JSObject *object = error_object(error);
    ErrorTrace *trace = error_trace_of(ctx->rt, error_trace_of_throw(ctx->rt, error));
    if (!trace && object)
        trace = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data)));
    if (!trace || !trace->count)
        return false;
    *code = error_code_of(WriteBarrier_get(&trace->frames[0].function));
    error_position_of(ctx, &trace->frames[0], line, column);
    return true;
}

LkHostFunction jsFunctionMakeErrorWithCode;

static JSValue error_name_of(JSContext *ctx, const ErrorFrame *frame)
{
    if (frame->code_type == ERROR_CODE_EVAL || frame->code_type == ERROR_CODE_MODULE || frame->code_type == ERROR_CODE_GLOBAL)
        return JS_UNDEFINED;
    const LkHostFunctionData *host = JS_GetOpaque(WriteBarrier_get(&frame->function), lk_runtime(ctx)->host_function_class);
    if (host && host->is_anonymous_in_stacks)
        return JS_NewString(ctx, "anonymous");
    if (host && host->function == jsFunctionMakeErrorWithCode)
        return JS_AtomToString(ctx, JS_ATOM_empty_string);
    return frame->is_async ? error_waiting_name(ctx, WriteBarrier_get(&frame->function)) : error_function_name(ctx, WriteBarrier_get(&frame->function));
}

static void error_sites_free(JSContext *ctx, ErrorSites *sites)
{
    JS_FreeValue(ctx, sites->parsed.url);
    for (uint32_t i = 0; i < sites->count; i++) {
        JS_FreeValue(ctx, sites->frames[i].name);
        JS_FreeValue(ctx, sites->frames[i].url);
    }
    js_free(ctx, sites);
}

static void error_site_remap(JSContext *ctx, ErrorSite *site, ErrorZigFrame *frame)
{
    if (frame->remapped) {
        JSValue url = lk_from_bun(ctx, &frame->source_url);
        if (JS_IsException(url)) {
            error_drop_pending(ctx);
        } else {
            JS_FreeValue(ctx, site->url);
            site->url = url;
            site->line = frame->position.line + 1;
            site->column = frame->position.column + 1;
            site->is_remapped = true;
        }
    }
    error_drop_bun_string(&frame->source_url);
    error_drop_bun_string(&frame->function_name);
}

static ErrorZigFrame error_zig_frame_empty(void)
{
    return (ErrorZigFrame){
        .function_name.tag = LK_BUN_STRING_EMPTY,
        .source_url.tag = LK_BUN_STRING_EMPTY,
        .position = { -1, -1, -1 },
        .index = -1,
    };
}

/// Changes a place in the code that runs to the one in the program's own files, for other units. Line and column count
/// from 1. The caller owns `source_url` before and after: it is replaced when the source map names another file.
void lk_error_remap_position(JSContext *ctx, BunString *source_url, int32_t *line, int32_t *column)
{
    ErrorZigFrame frame = error_zig_frame_empty();
    frame.source_url = *source_url;
    frame.position.line = *line - 1;
    frame.position.column = *column - 1;
    Bun__remapStackFramePositions(lk_context(ctx)->bun_vm, &frame, 1);
    *source_url = frame.source_url;
    *line = frame.position.line + 1;
    *column = frame.position.column + 1;
}

typedef void ErrorPosition(JSContext *ctx, const ErrorFrame *frame, int *line, int *column);

/// Where the frames are in the program's own files. Null with an exception pending if there is no memory for it.
static ErrorSites *error_sites_create(JSContext *ctx, const ErrorTrace *trace, ErrorPosition *position_of)
{
    ErrorSites *sites = js_mallocz(ctx, sizeof(*sites) + sizeof(ErrorSite) * trace->count);
    ErrorZigFrame *remapped = js_malloc(ctx, sizeof(*remapped) * (trace->count + 1));
    if (!sites || !remapped) {
        js_free(ctx, sites);
        js_free(ctx, remapped);
        return NULL;
    }
    sites->count = trace->count;
    sites->parsed = (ErrorSite){ .name = JS_UNDEFINED, .url = js_dup(WriteBarrier_get(&trace->parsed_file)), .line = trace->parsed_line, .column = trace->parsed_column };
    for (uint32_t i = 0; i < trace->count; i++) {
        ErrorSite *site = &sites->frames[i];
        site->name = error_name_of(ctx, &trace->frames[i]);
        site->url = error_file_of(ctx, &trace->frames[i]);
        position_of(ctx, &trace->frames[i], &site->line, &site->column);
        site->original_line = site->line;
        site->original_column = site->column;
        remapped[i] = error_zig_frame_empty();
        if (!trace->frames[i].has_position || JS_IsEmptyString(site->url))
            continue;
        remapped[i].source_url = error_text_for_rust(ctx, site->url);
        remapped[i].position.line = site->line - 1;
        remapped[i].position.column = site->column - 1;
    }
    ErrorZigFrame *parsed = &remapped[trace->count];
    *parsed = error_zig_frame_empty();
    if (error_has_text(WriteBarrier_get(&trace->parsed_file))) {
        parsed->source_url = error_text_for_rust(ctx, WriteBarrier_get(&trace->parsed_file));
        parsed->position.line = trace->parsed_line - 1;
        parsed->position.column = 0;
    }
    Bun__remapStackFramePositions(lk_context(ctx)->bun_vm, remapped, trace->count + 1);
    for (uint32_t i = 0; i < trace->count; i++)
        error_site_remap(ctx, &sites->frames[i], &remapped[i]);
    error_site_remap(ctx, &sites->parsed, parsed);
    js_free(ctx, remapped);
    return sites;
}

static void error_append_number(StringBuffer *text, int number)
{
    char digits[16];
    snprintf(digits, sizeof(digits), "%d", number);
    string_buffer_puts8(text, digits);
}

static void error_append_position(StringBuffer *text, const ErrorSite *site)
{
    string_buffer_putc8(text, ':');
    error_append_number(text, site->line);
    string_buffer_putc8(text, ':');
    error_append_number(text, site->column);
}

static bool error_is_function_or_eval(const ErrorFrame *frame)
{
    return frame->code_type == ERROR_CODE_FUNCTION || frame->code_type == ERROR_CODE_CONSTRUCTOR || frame->code_type == ERROR_CODE_EVAL;
}

static void error_append_frame(StringBuffer *text, const ErrorFrame *frame, const ErrorSite *site, bool as_call_site)
{
    bool has_name = error_has_text(site->name) || error_is_function_or_eval(frame);
    if (has_name) {
        if (frame->is_async && !as_call_site)
            string_buffer_puts8(text, "async ");
        if (frame->is_constructor && (as_call_site || error_has_text(site->name)))
            string_buffer_puts8(text, "new ");
        if (error_has_text(site->name))
            string_buffer_concat_value(text, site->name);
        else
            string_buffer_puts8(text, "<anonymous>");
        string_buffer_puts8(text, " (");
    }
    if (frame->code_type == ERROR_CODE_NONE && (as_call_site || !frame->is_host))
        string_buffer_puts8(text, "native");
    else if (frame->is_host || JS_IsEmptyString(site->url))
        string_buffer_puts8(text, "unknown");
    else
        string_buffer_concat_value(text, site->url);
    if (frame->has_position)
        error_append_position(text, site);
    if (has_name)
        string_buffer_putc8(text, ')');
}

static JSValue error_header(JSContext *ctx, JSValueConst name, JSValueConst message)
{
    if (JS_IsEmptyString(name))
        return js_dup(message);
    if (JS_IsEmptyString(message))
        return js_dup(name);
    JSValue start = JS_ConcatString3(ctx, "", js_dup(name), ": ");
    return JS_IsException(start) ? start : JS_ConcatString(ctx, start, js_dup(message));
}

/// The text of `stack`: the header alone if the whole does not fit into a string.
static JSValue error_format(JSContext *ctx, JSValueConst header, const ErrorTrace *trace, const ErrorSites *sites, bool as_call_sites)
{
    StringBuffer text;
    string_buffer_init(ctx, &text, 256);
    string_buffer_concat_value(&text, header);
    if (!JS_IsUndefined(WriteBarrier_get(&trace->parsed_file)) && !as_call_sites
        && !(trace->count && js_same_value(ctx, sites->frames[0].url, sites->parsed.url))) {
        string_buffer_puts8(&text, "\n    at <parse> (");
        string_buffer_concat_value(&text, sites->parsed.url);
        string_buffer_putc8(&text, ':');
        error_append_number(&text, sites->parsed.line);
        string_buffer_putc8(&text, ')');
    }
    for (uint32_t i = 0; i < trace->count; i++) {
        string_buffer_puts8(&text, "\n    at ");
        error_append_frame(&text, &trace->frames[i], &sites->frames[i], as_call_sites);
    }
    JSValue result = string_buffer_end(&text);
    if (!JS_IsException(result))
        return result;
    error_drop_pending(ctx);
    return js_dup(header);
}

/// The name that `object`, an error, is shown with in its `stack` and when it is printed. It is read from the data
/// property `name` of the error itself or of its prototype and no further, so that nothing of the program runs: an
/// accessor is passed over, a proxy has no properties of its own. `undefined`, an object and no property at all are
/// "Error". A symbol throws, as it does where any other text is made of it. A property that the engine creates at
/// the first read, as `Error.prototype.name` is one, is created here.
static JSValue error_plain_name(JSContext *ctx, JSObject *object)
{
    JSObject *owners[] = { object, js_proto_of(object) };
    for (int i = 0; i < 2 && owners[i]; i++) {
        JSPlace place;
        bool is_there = js_find_own(ctx, owners[i], JS_ATOM_name, &place);
        if (is_there && (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
            if (js_place_fill_in(ctx, owners[i], JS_ATOM_name, place))
                return JS_EXCEPTION;
            is_there = js_find_own(ctx, owners[i], JS_ATOM_name, &place);
        }
        if (!is_there || (place.attributes & JS_PROP_TMASK) != JS_PROP_NORMAL)
            continue;
        JSValueConst name = js_place_get(owners[i], place);
        if (JS_IsUndefined(name) || JS_IsObject(name))
            break;
        return JS_ToString(ctx, name);
    }
    return JS_AtomToString(ctx, JS_ATOM_Error);
}

/// `message` as ErrorInstance::sanitizedMessageString has it: the error's own, without a getter.
static JSValue error_plain_message(JSContext *ctx, JSObject *object)
{
    JSPlace place;
    if (!js_find_own(ctx, object, JS_ATOM_message, &place) || (place.attributes & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_IsObject(js_place_get(object, place)))
        return js_empty_string(ctx->rt);
    return JS_ToString(ctx, js_place_get(object, place));
}

static JSValue error_plain_header(JSContext *ctx, JSValueConst error)
{
    JSObject *object = error_object(error);
    if (!object)
        return JS_AtomToString(ctx, JS_ATOM_Error);
    JSValue name = error_plain_name(ctx, object);
    if (JS_IsException(name))
        return name;
    JSValue message = error_plain_message(ctx, object);
    JSValue header = JS_IsException(message) ? JS_EXCEPTION : error_header(ctx, name, message);
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, message);
    return header;
}

/// V8 gives an error without frames its header as `stack`, `error_give_stack` gives it none. For an error that native code just
/// made. Runs no JavaScript.
void lk_error_ensure_stack(JSContext *ctx, JSValueConst error)
{
    JSObject *object = error_object(error);
    size_t limit;
    if (!object || error_has_own(object, JS_ATOM_stack) || !error_stack_limit(ctx, &limit))
        return;
    JSValue header = error_plain_header(ctx, error);
    if (JS_IsException(header) || JS_DefinePropertyValue(ctx, error, JS_ATOM_stack, header, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        error_drop_pending(ctx);
}

static JSValue error_read_text(JSContext *ctx, JSValueConst object, JSAtom atom, const char *otherwise)
{
    JSValue value = JS_GetProperty(ctx, object, atom);
    if (JS_IsUndefined(value))
        return JS_NewString(ctx, otherwise);
    return JS_ToStringFree(ctx, value);
}

/// Error.prototype.toString(), with its getters.
static JSValue error_read_header(JSContext *ctx, JSValueConst error)
{
    JSValue name = error_read_text(ctx, error, JS_ATOM_name, "Error");
    if (JS_IsException(name))
        return name;
    JSValue message = error_read_text(ctx, error, JS_ATOM_message, "");
    JSValue header = JS_IsException(message) ? JS_EXCEPTION : error_header(ctx, name, message);
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, message);
    return header;
}

/// As `error_read_header`, but a throw of the error's `name` is described, as V8 does for a prepareStackTrace callback.
static JSValue error_describe_header(JSContext *ctx, JSValueConst error)
{
    JSValue name = error_read_text(ctx, error, JS_ATOM_name, "Error");
    if (!JS_IsException(name)) {
        JSValue message = error_read_text(ctx, error, JS_ATOM_message, "");
        JSValue header = JS_IsException(message) ? JS_EXCEPTION : error_header(ctx, name, message);
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, message);
        return header;
    }
    if (error_is_termination(ctx->rt, js_exception_get(ctx->rt)))
        return name;
    JSValue thrown = error_take_pending(ctx);
    JSValue description = JS_IsObject(thrown) ? error_read_header(ctx, thrown) : JS_UNDEFINED;
    JS_FreeValue(ctx, thrown);
    if (JS_IsException(description)) {
        if (error_is_termination(ctx->rt, js_exception_get(ctx->rt)))
            return description;
        error_drop_pending(ctx);
        description = JS_UNDEFINED;
    }
    if (JS_IsUndefined(description))
        return JS_NewString(ctx, "<error>");
    return JS_ConcatString3(ctx, "<error: ", description, ">");
}

/// What a call site keeps beside the engine's `JSCallSiteData`, under a private symbol: the `ErrorFrame` code type and
/// its flags, and above them a number for the file.
enum {
    ERROR_SITE_CODE_TYPE = 15,
    ERROR_SITE_ASYNC = 1 << 4,
    ERROR_SITE_POSITION = 1 << 5,
    ERROR_SITE_HOST = 1 << 6,
    ERROR_SITE_SLOPPY_CALL = 1 << 7,
    ERROR_SITE_SCRIPT_SHIFT = 8,
};

/// The methods of a call site, in the order in which its prototype has them.
#define ERROR_SITE_METHODS(M) \
    M(getThis) M(getTypeName) M(getFunction) M(getFunctionName) M(getMethodName) M(getFileName) M(getLineNumber) \
    M(getColumnNumber) M(getScriptId) M(getEvalOrigin) M(getScriptNameOrSourceURL) M(isToplevel) M(isEval) M(isNative) \
    M(isConstructor) M(isAsync) M(isPromiseAll) M(getPromiseIndex) M(toString) M(toJSON)

#define ERROR_SITE_ID(name) ERROR_SITE_##name,
#define ERROR_SITE_NAME(name) #name,

enum { ERROR_SITE_METHODS(ERROR_SITE_ID) ERROR_SITE_METHOD_COUNT };

static const char *const error_site_method_names[] = { ERROR_SITE_METHODS(ERROR_SITE_NAME) };

static const JSCallSite *error_call_site_read(JSContext *ctx, JSValueConst value, int64_t *extra)
{
    const JSCallSite *data = JS_GetOpaque(value, JS_CLASS_CALL_SITE);
    *extra = 0;
    if (!data)
        return NULL;
    JSValue kept = JS_GetProperty(ctx, value, error_runtime(ctx->rt)->call_site_data);
    if (JS_IsException(kept) || JS_ToInt64(ctx, extra, kept))
        error_drop_pending(ctx);
    JS_FreeValue(ctx, kept);
    return data;
}

static void error_append_call_site(StringBuffer *text, const JSCallSite *data, int64_t extra)
{
    ErrorFrame frame = {
        .code_type = extra & ERROR_SITE_CODE_TYPE,
        .has_position = extra & ERROR_SITE_POSITION,
        .is_constructor = data->constructor,
        .is_host = extra & ERROR_SITE_HOST,
    };
    ErrorSite site = { .name = WriteBarrier_get(&data->func_name), .url = WriteBarrier_get(&data->filename), .line = data->line_num, .column = data->col_num };
    error_append_frame(text, &frame, &site, true);
}

static JSValue error_call_site_json(JSContext *ctx, const JSCallSite *data, int64_t extra)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return object;
    bool has_position = extra & ERROR_SITE_POSITION;
    if (JS_DefinePropertyValueStr(ctx, object, "sourceURL", js_dup(WriteBarrier_get(&data->filename)), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, object, "lineNumber", js_int32(has_position ? data->line_num : 0), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, object, "columnNumber", js_int32(has_position ? data->col_num : 0), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, object, "functionName", js_dup(WriteBarrier_get(&data->func_name)), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

/// Whether the frame runs the body of a generator or of an async function. A call of its function would start another one,
/// and the stock `bun` gives none.
static bool error_runs_a_body(JSValueConst function)
{
    if (!JS_IsObject(function))
        return false;
    JSClassID id = js_class_of(JS_VALUE_GET_OBJ(function));
    return id == JS_CLASS_ASYNC_FUNCTION || id == JS_CLASS_GENERATOR_FUNCTION || id == JS_CLASS_ASYNC_GENERATOR_FUNCTION;
}

static JSValue error_call_site_method(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int method)
{
    if (method == ERROR_SITE_getEvalOrigin)
        return JS_UNDEFINED;
    int64_t extra;
    const JSCallSite *data = error_call_site_read(ctx, this_value, &extra);
    if (!data)
        return JS_ThrowTypeError(ctx, "CallSite operation called on non-CallSite object");
    switch (method) {
    case ERROR_SITE_getTypeName:
        return JS_NewString(ctx, "undefined");
    case ERROR_SITE_getFunction:
        return error_runs_a_body(WriteBarrier_get(&data->func)) ? JS_UNDEFINED : js_dup(WriteBarrier_get(&data->func));
    case ERROR_SITE_getFunctionName:
    case ERROR_SITE_getMethodName:
        return js_dup(WriteBarrier_get(&data->func_name));
    case ERROR_SITE_getFileName:
    case ERROR_SITE_getScriptNameOrSourceURL:
        return js_dup(WriteBarrier_get(&data->filename));
    case ERROR_SITE_getLineNumber:
        return js_int32(data->line_num);
    case ERROR_SITE_getColumnNumber:
        return js_int32(data->col_num);
    case ERROR_SITE_getScriptId:
        return js_int64(extra >> ERROR_SITE_SCRIPT_SHIFT);
    case ERROR_SITE_isToplevel:
        return js_bool(!(extra & ERROR_SITE_SLOPPY_CALL));
    case ERROR_SITE_isEval:
        return js_bool((extra & ERROR_SITE_CODE_TYPE) == ERROR_CODE_EVAL);
    case ERROR_SITE_isNative:
        return js_bool(data->native);
    case ERROR_SITE_isConstructor:
        return js_bool(data->constructor);
    case ERROR_SITE_isAsync:
        return js_bool(extra & ERROR_SITE_ASYNC);
    case ERROR_SITE_isPromiseAll:
        return JS_FALSE;
    case ERROR_SITE_getPromiseIndex:
        return JS_NULL;
    case ERROR_SITE_toString: {
        StringBuffer text;
        string_buffer_init(ctx, &text, 128);
        error_append_call_site(&text, data, extra);
        return string_buffer_end(&text);
    }
    case ERROR_SITE_toJSON:
        return error_call_site_json(ctx, data, extra);
    default:
        return JS_UNDEFINED;
    }
}

static JSValue error_call_site_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return JS_ThrowPlainError(ctx, "Not supported");
}

/// The engine's prototype has a part of the methods. It gets all of them in place of those.
static int error_install_call_site_methods(JSContext *ctx)
{
    ErrorRuntime *state = error_runtime(ctx->rt);
    if (state->call_site_data == JS_ATOM_NULL) {
        JSValue symbol = JS_NewPrivateSymbol(ctx, "call site data");
        if (JS_IsException(symbol))
            return -1;
        state->call_site_data = JS_ValueToAtom(ctx, symbol);
        JS_FreeValue(ctx, symbol);
        if (state->call_site_data == JS_ATOM_NULL)
            return -1;
    }
    JSValueConst prototype = ctx->class_proto[JS_CLASS_CALL_SITE];
    for (int i = 0; i < ERROR_SITE_METHOD_COUNT; i++) {
        JSAtom atom = JS_NewAtom(ctx, error_site_method_names[i]);
        int deleted = atom == JS_ATOM_NULL ? -1 : JS_DeleteProperty(ctx, prototype, atom, 0);
        JS_FreeAtom(ctx, atom);
        if (deleted < 0)
            return -1;
    }
    for (int i = 0; i < ERROR_SITE_METHOD_COUNT; i++) {
        const char *name = error_site_method_names[i];
        JSValue method = JS_NewCFunctionMagic(ctx, error_call_site_method, name, 0, JS_CFUNC_generic_magic, i);
        int flags = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | (i == ERROR_SITE_toJSON ? JS_PROP_ENUMERABLE : 0);
        if (JS_IsException(method) || JS_DefinePropertyValueStr(ctx, prototype, name, method, flags) < 0)
            return -1;
    }
    JSValue constructor = JS_NewCFunction2(ctx, error_call_site_constructor, "CallSite", 0, JS_CFUNC_constructor_or_func, 0);
    if (JS_IsException(constructor))
        return -1;
    int defined = JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, js_dup(prototype), 0);
    if (defined >= 0)
        defined = JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, js_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_FreeValue(ctx, constructor);
    return defined < 0 ? -1 : 0;
}

static bool error_starts_with(const LkStringView *view, size_t from, size_t to, const char *text);

/// The functions of strict code, and those that called it, are not handed out.
static JSValue error_call_sites(JSContext *ctx, const ErrorTrace *trace, const ErrorSites *sites)
{
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array))
        return array;
    bool is_strict = false;
    for (uint32_t i = 0; i < trace->count; i++) {
        const ErrorFrame *frame = &trace->frames[i];
        const ErrorSite *site = &sites->frames[i];
        JSCode *code = error_code_of(WriteBarrier_get(&frame->function));
        is_strict = is_strict || (code && js_code_is(code, JSCodeFlag_strict));
        LkStringView url;
        bool is_native = !code
            || (js_code_is(code, JSCodeFlag_builtin) && lk_view(ctx, site->url, &url) && url.length == 6 && error_starts_with(&url, 0, 6, "native"));
        bool is_users = code && error_is_function_or_eval(frame) && frame->code_type != ERROR_CODE_EVAL;
        JSCallSiteData data = {
            .filename = is_native || JS_IsEmptyString(site->url) ? JS_NewString(ctx, "[unknown]") : js_dup(site->url),
            .func = is_users && !is_strict ? js_dup(WriteBarrier_get(&frame->function)) : JS_UNDEFINED,
            .func_name = error_has_text(site->name) ? js_dup(site->name) : js_empty_string(ctx->rt),
            .native = is_native,
            .constructor = frame->is_constructor,
            .line_num = max_int(site->line, 1),
            .col_num = max_int(site->column, 1),
        };
        bool is_function = frame->code_type == ERROR_CODE_FUNCTION || frame->code_type == ERROR_CODE_CONSTRUCTOR;
        int64_t extra = (int64_t)(code ? js_code_file(code) : JS_ATOM_NULL) << ERROR_SITE_SCRIPT_SHIFT
            | (is_native ? ERROR_CODE_NONE : frame->code_type)
            | (frame->is_async ? ERROR_SITE_ASYNC : 0)
            | (frame->has_position && !is_native ? ERROR_SITE_POSITION : 0)
            | (frame->is_host ? ERROR_SITE_HOST : 0)
            | (is_function && !is_strict ? ERROR_SITE_SLOPPY_CALL : 0);
        JSValue call_site = JS_IsException(data.filename) ? JS_EXCEPTION : js_new_callsite(ctx, &data);
        if (!JS_IsException(call_site)
            && JS_DefinePropertyValue(ctx, call_site, error_runtime(ctx->rt)->call_site_data, js_int64(extra), 0) < 0) {
            JS_FreeValue(ctx, call_site);
            call_site = JS_EXCEPTION;
        }
        if (JS_IsException(call_site)) {
            JS_FreeValue(ctx, data.filename);
            JS_FreeValue(ctx, data.func);
            JS_FreeValue(ctx, data.func_name);
            JS_FreeValue(ctx, array);
            return call_site;
        }
        if (JS_DefinePropertyValueUint32(ctx, array, i, call_site, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            return JS_EXCEPTION;
        }
    }
    return array;
}

static JSValue error_prepare_function(JSContext *ctx)
{
    if (error_runtime(ctx->rt)->is_preparing || !JS_IsObject(ctx->error_ctor))
        return JS_UNDEFINED;
    JSValue prepare = JS_GetProperty(ctx, ctx->error_ctor, JS_ATOM_prepareStackTrace);
    if (JS_IsException(prepare) || (JS_IsFunction(ctx, prepare) && !error_same_value(prepare, WriteBarrier_get(&error_realm(ctx)->default_prepare))))
        return prepare;
    JS_FreeValue(ctx, prepare);
    return JS_UNDEFINED;
}

#define ERROR_HIDDEN (JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)

/// As in the stock Bun, a captured stack is put on an object also if that is frozen, sealed or takes no new properties. Where the
/// object refuses the property nevertheless, it stays as it was. Takes `stack`. -1 with an exception.
static int error_put_captured_stack(JSContext *ctx, JSValueConst target, JSValue stack)
{
    JSObject *object = JS_VALUE_GET_OBJ(target);
    JSPlace place;
    bool was_fixed = js_find_own(ctx, object, JS_ATOM_stack, &place) && !(place.attributes & JS_PROP_CONFIGURABLE);
    if (was_fixed && js_change_attributes(ctx, object, place, place.attributes | JS_PROP_CONFIGURABLE)) {
        JS_FreeValue(ctx, stack);
        return -1;
    }
    bool is_extensible = js_is_extensible(object);
    js_set_flag(object, JSObjectFlag_extensible, true);
    int result = JS_DefinePropertyValue(ctx, target, JS_ATOM_stack, stack, ERROR_HIDDEN);
    js_set_flag(object, JSObjectFlag_extensible, is_extensible);
    if (was_fixed && result <= 0 && js_find_own(ctx, object, JS_ATOM_stack, &place)
        && js_change_attributes(ctx, object, place, place.attributes & ~JS_PROP_CONFIGURABLE))
        return -1;
    return result;
}

/// `is_captured`: for `Error.captureStackTrace`, whose target may refuse new properties.
static JSValue error_prepare(JSContext *ctx, JSValueConst target, JSValueConst prepare, const ErrorTrace *trace, bool is_captured)
{
    ErrorSites *sites = error_sites_create(ctx, trace, error_shown_position_of);
    if (!sites)
        return JS_EXCEPTION;
    JSValue call_sites = error_call_sites(ctx, trace, sites);
    JSValue header = JS_IsException(call_sites) ? JS_EXCEPTION : error_describe_header(ctx, target);
    JSValue text = JS_IsException(header) ? JS_EXCEPTION : error_format(ctx, header, trace, sites, true);
    error_sites_free(ctx, sites);
    JS_FreeValue(ctx, header);
    JSValue result = JS_EXCEPTION;
    int put = JS_IsException(text) ? -1
        : is_captured ? error_put_captured_stack(ctx, target, text)
                      : JS_DefinePropertyValue(ctx, target, JS_ATOM_stack, text, ERROR_HIDDEN | JS_PROP_THROW);
    if (put >= 0) {
        JSValueConst arguments[] = { target, call_sites };
        result = JS_Call(ctx, prepare, ctx->error_ctor, 2, arguments);
    }
    JS_FreeValue(ctx, call_sites);
    return JS_IsNull(result) ? JS_UNDEFINED : result;
}

/// The value of `stack`. If the frames are the error's own, the properties with its position are set first.
/// `made` are the properties that are still the lazy ones of the error: only they get the position. One that a program or a
/// server has put there keeps its value.
static JSValue error_compute_stack(JSContext *ctx, JSValueConst target, const ErrorTrace *trace, const JSAtom *made, size_t made_count)
{
    ErrorSites *sites = error_sites_create(ctx, trace, error_position_of);
    if (!sites)
        return JS_EXCEPTION;
    if (made_count) {
        const ErrorSite *top = JS_IsUndefined(sites->parsed.url) ? NULL : &sites->parsed;
        for (uint32_t i = 0; i < trace->count && !(top && top->is_remapped); i++) {
            if (!trace->frames[i].has_position)
                continue;
            top = &sites->frames[i];
            break;
        }
        bool is_parsed = top == &sites->parsed;
        struct { const char *name; JSValue value; } properties[] = {
            { "originalLine", js_int32(top ? is_parsed ? top->line : top->original_line : 0) },
            { "originalColumn", js_int32(top ? is_parsed ? top->column : top->original_column : 0) },
            { "line", js_int32(top ? top->line : 0) },
            { "column", js_int32(top ? top->column : 0) },
            { "sourceURL", top ? js_dup(top->url) : JS_UNDEFINED },
        };
        for (size_t i = 0; i < countof(properties); i++) {
            JSAtom atom = JS_NewAtom(ctx, properties[i].name);
            bool is_lazy = false;
            for (size_t j = 0; j < made_count; j++)
                is_lazy |= made[j] == atom;
            if (atom != JS_ATOM_NULL && is_lazy && error_has_own(JS_VALUE_GET_OBJ(target), atom)) {
                if (JS_DefinePropertyValue(ctx, target, atom, properties[i].value, ERROR_HIDDEN) < 0)
                    error_drop_pending(ctx);
            } else {
                JS_FreeValue(ctx, properties[i].value);
            }
            JS_FreeAtom(ctx, atom);
        }
    }
    JSValue result;
    JSValue prepare = error_prepare_function(ctx);
    if (JS_IsException(prepare)) {
        result = prepare;
    } else if (JS_IsUndefined(prepare)) {
        JSValue header = error_plain_header(ctx, target);
        result = JS_IsException(header) ? header : error_format(ctx, header, trace, sites, false);
        JS_FreeValue(ctx, header);
    } else {
        ErrorRuntime *state = error_runtime(ctx->rt);
        state->is_preparing = true;
        result = error_prepare(ctx, target, prepare, trace, !made_count);
        state->is_preparing = false;
        JS_FreeValue(ctx, prepare);
    }
    error_sites_free(ctx, sites);
    return result;
}

/// The frames of the functions that called the native function which is running, without that function, as the text of
/// `stack` has them below its header. Neither `Error.stackTraceLimit` nor `Error.prepareStackTrace` counts.
JSValue lk_error_call_stack(JSContext *ctx)
{
    JSValue holder = error_trace_create(ctx, error_walk_here(ctx, true), INT32_MAX);
    if (JS_IsException(holder))
        return holder;
    const ErrorTrace *trace = error_trace_of(ctx->rt, holder);
    ErrorSites *sites = error_sites_create(ctx, trace, error_position_of);
    JSValue text = JS_EXCEPTION;
    if (sites) {
        JSValue header = js_empty_string(ctx->rt);
        text = error_format(ctx, header, trace, sites, false);
        JS_FreeValue(ctx, header);
        error_sites_free(ctx, sites);
    }
    JS_FreeValue(ctx, holder);
    return text;
}

static const char *const error_lazy_names[] = { "originalLine", "originalColumn", "line", "column", "sourceURL", "stack" };

/// Whether the properties named in `atoms` are the last ones of the object and stand in that order.
static bool error_names_are_last(JSObject *object, const JSAtom *atoms, size_t count)
{
    const JSOwnWalk walk = js_own_walk(object);
    for (int i = js_own_walk_end(&walk) - 1; i >= 0 && count; i--) {
        if (js_own_walk_name(&walk, i) == JS_ATOM_NULL)
            continue;
        if (js_own_walk_name(&walk, i) != atoms[--count])
            return false;
    }
    return !count;
}

/// Puts the properties that have just been made behind all others, in their order: JavaScriptCore adds them when they are first
/// looked at, after what a constructor or a script has added before.
static int error_move_to_end(JSContext *ctx, JSValueConst error, const JSAtom *atoms, size_t count)
{
    JSObject *object = JS_VALUE_GET_OBJ(error);
    if (!js_is_extensible(object) || error_names_are_last(object, atoms, count))
        return 0;
    for (size_t i = 0; i < count; i++) {
        JSPlace place;
        if (!js_find_own(ctx, object, atoms[i], &place) || (place.attributes & JS_PROP_TMASK) != JS_PROP_NORMAL || !(place.attributes & JS_PROP_CONFIGURABLE))
            continue;
        int flags = place.attributes & JS_PROP_C_W_E;
        JSValue value = js_dup(js_place_get(object, place));
        if (JS_DeleteProperty(ctx, error, atoms[i], 0) < 0) {
            JS_FreeValue(ctx, value);
            return -1;
        }
        if (JS_DefinePropertyValue(ctx, error, atoms[i], value, flags) < 0)
            return -1;
    }
    return 0;
}

/// Runs when one of `error_lazy_names` is needed for the first time.
static int error_materialize(JSContext *ctx, JSValueConst error, JSAtom atom)
{
    JSObject *object = error_object(error);
    ErrorTrace *trace = object ? error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data))) : NULL;
    if (!trace)
        return 0;
    JSValue holder = WriteBarrier_take(ctx->rt, &js_fields(object, object_data));
    WriteBarrier_initialize(&js_fields(object, object_data), js_int32(trace->type));
    bool has_stack = error_has_own(object, JS_ATOM_stack);
    JSAtom made[countof(error_lazy_names)];
    size_t count = 0;
    for (size_t i = 0; i < countof(error_lazy_names); i++) {
        JSAtom name = JS_NewAtom(ctx, error_lazy_names[i]);
        JSPlace place;
        if (js_find_own(ctx, object, name, &place) && (name == atom || js_place_is_unmade(place)))
            made[count++] = name;
        else
            JS_FreeAtom(ctx, name);
    }
    JSValue stack = error_compute_stack(ctx, error, trace, made, count);
    JS_FreeValue(ctx, holder);
    int result = 0;
    if (JS_IsException(stack))
        result = -1;
    else if (!has_stack)
        JS_FreeValue(ctx, stack);
    else if (JS_DefinePropertyValue(ctx, error, JS_ATOM_stack, stack, ERROR_HIDDEN) < 0)
        result = -1;
    if (!result)
        result = error_move_to_end(ctx, error, made, count);
    for (size_t i = 0; i < count; i++)
        JS_FreeAtom(ctx, made[i]);
    return result;
}

/// The realm whose `Object.prototype` is on the prototype chain of `object`, `ctx` when there is none. A proxy ends the chain.
static JSContext *error_realm_of_object(JSContext *ctx, const JSObject *object)
{
    for (const JSObject *at = js_proto_of(object); at; at = js_proto_of(at)) {
        struct list_head *el;
        list_for_each(el, &ctx->rt->context_list) {
            JSContext *realm = list_entry(el, JSContext, link);
            if (JS_IsObject(realm->class_proto[JS_CLASS_OBJECT]) && JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_OBJECT]) == at)
                return realm;
        }
    }
    return ctx;
}

/// For an error born without frames the position of a capture takes the place of what the program has put there, as in the stock Bun.
static void error_forget_position(JSContext *ctx, JSValueConst error)
{
    if (!js_is_extensible(JS_VALUE_GET_OBJ(error)))
        return;
    for (size_t i = 0; i < countof(error_lazy_names) - 1; i++) {
        JSAtom name = JS_NewAtom(ctx, error_lazy_names[i]);
        if (name == JS_ATOM_NULL || JS_DeleteProperty(ctx, error, name, 0) < 0)
            error_drop_pending(ctx);
        JS_FreeAtom(ctx, name);
    }
}

/// Whoever asks to cut at `call` or `apply` gets no frames, whether machine code has left them out or not: they are on no stack (error_only_forwards). The stock Bun compares
/// names, so there a function of the program that is called `call` as well is cut at.
static JSValue error_capture_stack_trace(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValueConst target = argv[0];
    if (!JS_IsObject(target) || js_class_of(JS_VALUE_GET_OBJ(target)) == JS_CLASS_PROXY || lk_module_env_is(target))
        return JS_ThrowTypeError(ctx, "invalid_argument");
    size_t limit;
    if (!error_stack_limit(ctx, &limit) || !limit)
        limit = ERROR_DEFAULT_LIMIT;
    if (error_is_global_object(ctx->rt, target) || js_class_of(JS_VALUE_GET_OBJ(target)) == JS_CLASS_MODULE_NS)
        return JS_UNDEFINED;
    ErrorWalk walk = error_walk_here(ctx, true);
    if (JS_IsObject(argv[1])) {
        const bool is_never_there = error_only_forwards(argv[1]);
        while (!js_walk_is_over(&walk.at) && !walk.is_async && (is_never_there || !error_same_value(js_walk_function(&walk.at), argv[1])))
            error_walk_next(&walk);
        if (walk.is_async)
            js_walk_stop(&walk.at);
        if (!js_walk_is_over(&walk.at))
            error_walk_next(&walk);
    }
    JSValue holder = error_trace_create(ctx, walk, limit);
    if (JS_IsException(holder))
        return holder;
    JSObject *object = error_object(target);
    const ErrorTrace *old = object ? error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data))) : NULL;
    if (old) {
        bool was_born_without_frames = !old->count && JS_IsUndefined(WriteBarrier_get(&old->parsed_file)) && !old->stays_without_position;
        if (was_born_without_frames && error_trace_has_position(error_trace_of(ctx->rt, holder)))
            error_forget_position(ctx, target);
        error_set_trace(ctx, target, holder, true, was_born_without_frames);
        return JS_UNDEFINED;
    }
    JSValue stack = error_compute_stack(error_realm_of_object(ctx, JS_VALUE_GET_OBJ(target)), target, error_trace_of(ctx->rt, holder), NULL, 0);
    JS_FreeValue(ctx, holder);
    if (JS_IsException(stack) || error_put_captured_stack(ctx, target, stack) < 0)
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

/// The first `kept_count` frames of `kept` and then those of `appended`, together at most `limit`. What it knows of a syntax error
/// comes from `kept`.
static JSValue error_trace_join(JSContext *ctx, const ErrorTrace *kept, size_t kept_count, const ErrorTrace *appended, size_t limit)
{
    size_t count = kept_count + appended->count;
    if (count > limit)
        count = limit;
    ErrorTrace *joined = js_mallocz(ctx, sizeof(*joined) + sizeof(ErrorFrame) * count);
    if (!joined)
        return JS_EXCEPTION;
    WriteBarrier_initialize(&joined->thrown, JS_UNDEFINED);
    WriteBarrier_initialize(&joined->parsed_file, WriteBarrier_get(&kept->parsed_file));
    JSValue holder = JS_NewObjectProtoClass(ctx, JS_NULL, error_runtime(ctx->rt)->trace_class);
    if (JS_IsException(holder)) {
        error_trace_free(ctx->rt, joined);
        return holder;
    }
    joined->parsed_line = kept->parsed_line;
    joined->parsed_column = kept->parsed_column;
    while (joined->count < count) {
        const ErrorFrame *from = joined->count < kept_count ? &kept->frames[joined->count] : &appended->frames[joined->count - kept_count];
        ErrorFrame frame = *from;
        WriteBarrier_initialize(&frame.function, WriteBarrier_get(&from->function));
        error_trace_add(joined, frame);
    }
    error_trace_hold(ctx, holder, joined);
    return holder;
}

static JSValue error_append_stack_trace(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSObject *source = error_object(argv[0]);
    JSObject *destination = error_object(argv[1]);
    if (!source || !destination)
        return JS_ThrowTypeError(ctx, "First & second argument must be an Error object");
    ErrorTrace *appended = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(source, object_data)));
    const ErrorTrace *kept = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(destination, object_data)));
    if (source == destination || !kept || !appended)
        return JS_UNDEFINED;
    JSValue holder = error_trace_join(ctx, kept, kept->count, appended, SIZE_MAX);
    if (JS_IsException(holder))
        return holder;
    while (appended->count)
        error_frame_drop(ctx, &appended->frames[--appended->count]);
    error_set_trace(ctx, argv[1], holder, true, true);
    return JS_UNDEFINED;
}

static JSValue error_default_prepare(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "Error.prepareStackTrace requires the first argument be an object");
    JSValue header = error_read_header(ctx, argv[0]);
    if (JS_IsException(header))
        return header;
    StringBuffer text;
    string_buffer_init(ctx, &text, 256);
    string_buffer_concat_value(&text, header);
    int64_t length = 0;
    if (JS_IsArray(argv[1]) && js_get_length64(ctx, &length, argv[1]) < 0)
        string_buffer_set_error(&text);
    for (int64_t i = 0; i < length && !text.error_status; i++) {
        string_buffer_puts8(&text, "\n    at ");
        JSValue item = JS_GetPropertyInt64(ctx, argv[1], i);
        int64_t extra;
        const JSCallSite *data = error_call_site_read(ctx, item, &extra);
        if (data) {
            error_append_call_site(&text, data, extra);
        } else if (JS_IsException(item)) {
            string_buffer_set_error(&text);
        } else {
            string_buffer_concat_value(&text, item);
        }
        JS_FreeValue(ctx, item);
    }
    JS_FreeValue(ctx, header);
    return string_buffer_end(&text);
}

static int error_define_function(JSContext *ctx, JSValueConst object, const char *property, JSCFunction *function, const char *name, int length)
{
    JSValue value = JS_NewCFunction(ctx, function, name, length);
    if (JS_IsException(value))
        return -1;
    return JS_DefinePropertyValueStr(ctx, object, property, value, ERROR_HIDDEN);
}

static bool error_reads_trap(ErrorRuntime *state)
{
    if (!atomic_exchange_explicit(&state->trap, false, memory_order_acq_rel))
        return false;
    state->must_end = true;
    return true;
}

/// The answer stays the same until the host has taken the termination: a script that gets hold of it somewhere is stopped again at its next step.
static int error_on_interrupt(JSContext *ctx, void *opaque)
{
    ErrorRuntime *state = opaque;
    if (unlikely(lk_sampler))
        lk_sampler(ctx, false);
    if (likely(!atomic_load_explicit(&state->trap, memory_order_acquire) && !state->has_termination_request))
        return 0;
    if (!error_reads_trap(state) && !state->has_termination_request)
        return 0;
    JSC__JSGlobalObject__throwTerminationException(ctx);
    return 1;
}

void lk_error_install(JSContext *ctx)
{
    ErrorRuntime *state = error_runtime(ctx->rt);
    JSValueConst constructor = ctx->error_ctor;
    JS_SetHostBacktrace(ctx->rt, error_on_backtrace);
    ctx->rt->role_of_frame = error_role_of_frame;
    JS_SetInterruptHandler(ctx->rt, error_on_interrupt, state);
    JSValue prepare = JS_NewCFunction(ctx, error_default_prepare, "ErrorPrepareStackTrace", 2);
    if (JS_IsException(prepare))
        abort();
    WriteBarrier_set(ctx->rt, &error_realm(ctx)->default_prepare, lk_context_host(ctx), prepare);
    if (JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prepareStackTrace, prepare, ERROR_HIDDEN) < 0
        || JS_DefinePropertyValue(ctx, constructor, JS_ATOM_stackTraceLimit, js_int32(ERROR_DEFAULT_LIMIT), JS_PROP_C_W_E) < 0
        || error_define_function(ctx, constructor, "captureStackTrace", error_capture_stack_trace, "captureStackTrace", 2) < 0
        || error_define_function(ctx, constructor, "appendStackTrace", error_append_stack_trace, "appendStackTrace", 2) < 0
        || error_install_call_site_methods(ctx) < 0
        || JS_DeleteProperty(ctx, ctx->class_proto[JS_CLASS_ERROR], JS_ATOM_stack, 0) < 0)
        abort();
}

static JSContext *error_any_context(JSRuntime *rt)
{
    return list_entry(rt->context_list.next, JSContext, link);
}

static JSValue error_exception_create(JSContext *ctx, JSValueConst value, JSValueConst trace)
{
    JSValue cell = lk_instance_create(ctx, error_runtime(ctx->rt)->exception_class, JS_NULL, NULL);
    if (JS_IsException(cell))
        return cell;
    LkInstance *instance = lk_instance_of(cell, error_runtime(ctx->rt)->exception_class);
    lk_instance_set_slot(lk_runtime(ctx), instance, ERROR_EXCEPTION_VALUE, js_dup(value));
    lk_instance_set_slot(lk_runtime(ctx), instance, ERROR_EXCEPTION_TRACE, js_dup(trace));
    lk_instance_set_slot(lk_runtime(ctx), instance, ERROR_EXCEPTION_ASYNC_CONTEXT, JS_UNINITIALIZED);
    return cell;
}

static LkInstance *error_exception_of(LkValue v)
{
    if (!lk_is_heap(v) || !JS_IsObject(lk_decode(v)))
        return NULL;
    return lk_instance_of(lk_decode(v), error_runtime(lk_thread_runtime->rt)->exception_class);
}

static JSValueConst error_unwrap(LkValue v)
{
    LkInstance *cell = error_exception_of(v);
    return cell ? WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_VALUE)) : lk_decode(v);
}

LkValue lk_exception_value(LkValue v)
{
    return error_exception_of(v) ? lk_own_runtime(lk_thread_runtime, js_dup(error_unwrap(v))) : v;
}

LkValue lk_exception_async_context(LkValue v)
{
    LkInstance *cell = error_exception_of(v);
    if (!cell || JS_IsUninitialized(WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_ASYNC_CONTEXT))))
        return LK_EMPTY;
    return lk_own_runtime(lk_thread_runtime, js_dup(WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_ASYNC_CONTEXT))));
}

static JSValueConst error_termination(JSRuntime *rt)
{
    ErrorRuntime *state = error_runtime(rt);
    if (!JS_IsUndefined(state->termination))
        return state->termination;
    JSContext *ctx = error_any_context(rt);
    JSValue error = JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_ERROR);
    if (JS_IsException(error))
        abort();
    error_set_type(ctx, error, ERROR_TYPE_ERROR);
    JS_SetUncatchableError(ctx, error);
    state->termination = error;
    state->termination_cell = error_exception_create(ctx, error, JS_UNDEFINED);
    if (JS_IsException(state->termination_cell))
        abort();
    return state->termination;
}

static bool error_termination_is_pending(JSRuntime *rt)
{
    return error_is_termination(rt, js_exception_get(rt));
}

/// False if what is pending is the termination, which stays.
static bool error_clear_unless_termination(JSContext *ctx)
{
    if (error_termination_is_pending(ctx->rt))
        return false;
    if (JS_HasException(ctx)) {
        error_drop_pending(ctx);
        error_forget_throw(ctx->rt);
    }
    return true;
}

/// What is pending, as the cell that Rust knows as JSC::Exception. If there is no memory for the cell, the value itself.
static LkValue error_pending_cell(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    if (!JS_HasException(ctx))
        return LK_EMPTY;
    if (error_termination_is_pending(rt))
        return lk_own(ctx, js_dup(error_runtime(rt)->termination_cell));
    JSValue pending = js_exception_take(rt);
    JSValue async_context = JS_GetExceptionAsyncContext(rt);
    JSValue cell = error_exception_create(ctx, pending, error_trace_of_throw(rt, pending));
    if (JS_IsException(cell)) {
        error_drop_pending(ctx);
        cell = js_dup(pending);
    } else {
        lk_instance_set_slot(lk_runtime(ctx), lk_instance_of(cell, error_runtime(rt)->exception_class), ERROR_EXCEPTION_ASYNC_CONTEXT, js_dup(async_context));
    }
    js_exception_set(ctx, pending);
    JS_FreeValue(ctx, rt->exception_async_context);
    rt->exception_async_context = async_context;
    return lk_own(ctx, cell);
}

static bool error_take_termination_outside_script(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    ErrorRuntime *state = error_runtime(rt);
    if (js_top_frame(rt) || !error_termination_is_pending(rt))
        return false;
    error_drop_pending(ctx);
    if (!atomic_load_explicit(&state->trap, memory_order_acquire))
        state->has_termination_request = state->must_end = false;
    lk_forbid_execution(rt);
    return true;
}

void TopExceptionScope__construct(JSContext **scope, JSContext *ctx, const char *function, const char *file, unsigned line, size_t size, size_t alignment)
{
    assert(size >= sizeof(*scope) && alignment >= _Alignof(JSContext *));
    *scope = ctx;
}

void TopExceptionScope__destruct(JSContext **scope)
{
    *scope = NULL;
}

LkValue TopExceptionScope__pureException(JSContext **scope)
{
    return error_pending_cell(*scope);
}

static no_inline void error_take_trap_slow(JSContext *ctx)
{
    if (!JS_HasException(ctx) && error_reads_trap(error_runtime(ctx->rt)))
        JSC__JSGlobalObject__throwTerminationException(ctx);
}

/// A request to stop that has come from another thread becomes the pending exception here.
static inline bool error_has_trap(JSRuntime *rt)
{
    ErrorRuntime *state = lk_runtime_of(rt)->states[LK_UNIT_ERROR].state;
    return unlikely(state && atomic_load_explicit(&state->trap, memory_order_acquire));
}

LkValue TopExceptionScope__exceptionIncludingTraps(JSContext **scope)
{
    JSContext *ctx = *scope;
    if (likely(!JS_HasException(ctx))) {
        if (likely(!error_has_trap(ctx->rt)))
            return LK_EMPTY;
        error_take_trap_slow(ctx);
    }
    return error_pending_cell(ctx);
}

/// What a release build asks after a call into the engine, in place of a `TopExceptionScope`.
bool Bun__RETURN_IF_EXCEPTION(JSContext *ctx)
{
    if (likely(!JS_HasException(ctx))) {
        if (likely(!error_has_trap(ctx->rt)))
            return false;
        error_take_trap_slow(ctx);
    }
    return JS_HasException(ctx);
}

bool TopExceptionScope__takeTerminationOutsideScript(JSContext **scope)
{
    return error_take_termination_outside_script(*scope);
}

void TopExceptionScope__clearExceptionExceptTermination(JSContext **scope)
{
    error_clear_unless_termination(*scope);
}

void TopExceptionScope__assertNoException(JSContext **scope)
{
    JSContext *ctx = *scope;
    if (!JS_HasException(ctx))
        return;
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    fprintf(stderr, "ASSERTION FAILED: an exception is pending: %s\n", text ? text : "unknown");
    abort();
}

bool Bun__VM__takeTerminationOutsideScript(JSContext *ctx)
{
    return error_take_termination_outside_script(ctx);
}

bool JSGlobalObject__hasException(JSContext *ctx)
{
    return JS_HasException(ctx);
}

void JSGlobalObject__clearException(JSContext *ctx)
{
    error_clear_unless_termination(ctx);
}

bool JSGlobalObject__clearExceptionExceptTermination(JSContext *ctx)
{
    return error_clear_unless_termination(ctx);
}

void JSGlobalObject__clearTerminationException(JSContext *ctx)
{
    error_runtime(ctx->rt)->has_termination_request = error_runtime(ctx->rt)->must_end = false;
    if (error_termination_is_pending(ctx->rt))
        error_drop_pending(ctx);
}

/// Whether the whole script has to end, and not only a run of `node:vm` in it.
bool lk_must_end(JSRuntime *rt)
{
    return error_runtime(rt)->must_end;
}

void Bun__GlobalObject__clearExceptionsForExit(JSContext *ctx)
{
    error_runtime(ctx->rt)->has_termination_request = error_runtime(ctx->rt)->must_end = false;
    if (JS_HasException(ctx))
        error_drop_pending(ctx);
    error_forget_throw(ctx->rt);
}

LkValue JSGlobalObject__tryTakeException(JSContext *ctx)
{
    LkValue cell = error_pending_cell(ctx);
    error_clear_unless_termination(ctx);
    return cell;
}

LkValue JSC__VM__terminationException(JSRuntime *rt)
{
    error_termination(rt);
    return lk_own_runtime(lk_runtime_of(rt), js_dup(error_runtime(rt)->termination_cell));
}

/// Other threads call this one. A script that asks for its own end does not get to its next statement: with the counters
/// far below zero, `lk_call_native` looks for an interrupt when the function that asked returns. A thread that is blocked in
/// `Atomics.wait` reaches no counter, so the engine is told to wake it.
void JSC__VM__notifyNeedTermination(JSRuntime *rt)
{
    atomic_store_explicit(&error_runtime(rt)->trap, true, memory_order_release);
    JS_InterruptAtomicsWait(rt);
    if (!lk_thread_runtime || lk_thread_runtime->rt != rt)
        return;
    struct list_head *element;
    list_for_each(element, &rt->context_list)
        js_count_runs_out(list_entry(element, JSContext, link));
}

void JSC__JSGlobalObject__throwTerminationException(JSContext *ctx)
{
    ctx->rt->stopped_host = NULL;
    if (error_termination_is_pending(ctx->rt))
        return;
    error_runtime(ctx->rt)->has_termination_request = true;
    JS_Throw(ctx, js_dup(error_termination(ctx->rt)));
}

bool JSC__JSGlobalObject__hasPendingTerminationException(JSContext *ctx)
{
    return error_termination_is_pending(ctx->rt);
}

static void error_throw(JSContext *ctx, LkValue value)
{
    LkInstance *cell = error_exception_of(value);
    JS_Throw(ctx, js_dup(error_unwrap(value)));
    if (!cell || !error_trace_of(ctx->rt, WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE))))
        return;
    error_forget_throw(ctx->rt);
    ctx->error_back_trace = js_dup(WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE)));
}

void JSC__VM__throwError(JSRuntime *rt, JSContext *ctx, LkValue value)
{
    assert(!JS_HasException(ctx) && value != LK_EMPTY);
    error_throw(ctx, value);
}

void Bun__Bindgen__throwToCaller(JSContext *ctx, LkValue value)
{
    error_throw(ctx, value);
}

bool Bun__Bindgen__exceptionPresenceMatches(JSContext *ctx, bool should_have_exception)
{
    if (should_have_exception)
        return JS_HasException(ctx);
    return !JS_HasException(ctx) || error_termination_is_pending(ctx->rt);
}

/// False if it took a termination: `cell`, or one that ended a handler.
static bool error_report(JSContext *ctx, LkValue cell)
{
    ErrorRuntime *state = error_runtime(ctx->rt);
    bool is_termination = error_is_termination(ctx->rt, lk_decode(cell));
    if (!is_termination) {
        error_clear_unless_termination(ctx);
        Bun__reportUnhandledError(ctx, cell);
    }
    if (JS_HasException(ctx)) {
        is_termination = is_termination || error_termination_is_pending(ctx->rt);
        error_drop_pending(ctx);
    }
    if (is_termination && !state->must_end)
        js_host_takes_stop(ctx->rt);
    return !is_termination && !state->has_termination_request;
}

bool WebCore__reportException(JSContext *ctx, LkValue unthrown)
{
    if (unthrown == LK_EMPTY) {
        LkValue cell = error_pending_cell(ctx);
        return cell == LK_EMPTY || error_report(ctx, cell);
    }
    JSValue cell = error_exception_create(ctx, error_unwrap(unthrown), JS_UNDEFINED);
    if (JS_IsException(cell)) {
        error_drop_pending(ctx);
        return error_report(ctx, unthrown);
    }
    return error_report(ctx, lk_own(ctx, cell));
}

/// A stop that a script has left behind belongs to it, and not to the one that the host calls next.
static no_inline __attribute__((cold)) bool error_asks_behind_a_call(JSContext *ctx)
{
    return ctx->rt->asks_again && __js_poll_interrupts(ctx);
}

LkValue JSC__JSObject__callOrReport(LkValue function, JSContext *ctx, LkValue this_value, const ErrorArguments *arguments, bool *is_stopped)
{
    LkValue result = lk_call(ctx, function, this_value, arguments->length, arguments->values);
    if (result != LK_EMPTY && (likely(!js_count_has_run_out(ctx)) || !error_asks_behind_a_call(ctx)))
        return result;
    LkValue cell = error_pending_cell(ctx);
    *is_stopped = !error_report(ctx, cell);
    return LK_EMPTY;
}

LkValue JSC__Exception__asJSValue(LkValue exception)
{
    return lk_own_runtime(lk_thread_runtime, lk_dup(exception));
}

bool JSC__JSValue__isException(LkValue value, JSRuntime *rt)
{
    return error_exception_of(value) != NULL;
}

bool JSC__JSValue__isTerminationException(LkValue value)
{
    return error_is_termination(lk_thread_runtime->rt, lk_decode(value));
}

bool JSC__JSValue__isAnyError(LkValue value)
{
    return error_exception_of(value) || JS_IsError(lk_decode(value));
}

/// Mostly asked of what a handler gave back. The class alone says that it is no error: the mark of a stop is an error too, and its cell is
/// an exception.
LkValue JSC__JSValue__toError_(LkValue value)
{
    const ErrorRuntime *state = lk_thread_runtime->states[LK_UNIT_ERROR].state;
    if (likely(state && state->exception_class && lk_is_heap(value) && JS_IsObject(lk_decode(value)))) {
        JSClassID kind = js_class_of(JS_VALUE_GET_OBJ(lk_decode(value)));
        if (likely(kind != JS_CLASS_ERROR && kind != state->exception_class->id))
            return LK_EMPTY;
    }
    if (error_is_termination(lk_thread_runtime->rt, lk_decode(value)))
        return LK_EMPTY;
    if (error_exception_of(value))
        return lk_exception_value(value);
    return JS_IsError(lk_decode(value)) ? lk_own_runtime(lk_thread_runtime, lk_dup(value)) : LK_EMPTY;
}

bool JSC__JSValue__isAggregateError(LkValue value, JSContext *ctx)
{
    JSObject *error = error_object(lk_decode(value));
    return error && error_type_of(ctx->rt, error) == ERROR_TYPE_AGGREGATE;
}

static JSValueConst error_native_prototype(JSContext *ctx, JSErrorEnum type)
{
    return type == JS_PLAIN_ERROR ? ctx->class_proto[JS_CLASS_ERROR] : ctx->native_error_proto[type];
}

static bool error_put(JSContext *ctx, JSValueConst object, const char *name, JSValue value, int flags)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, flags) >= 0;
}

/// An error without a stack. Takes `message`: undefined for none.
static JSValue error_create(JSContext *ctx, JSValueConst prototype, JSValue message)
{
    if (JS_IsException(message))
        return message;
    JSValue error = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_ERROR);
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, message);
        return error;
    }
    if (!JS_IsUndefined(message) && JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, ERROR_HIDDEN) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return error;
}

static JSValue error_with_stack(JSContext *ctx, JSValue error)
{
    if (!JS_IsException(error) && build_backtrace(ctx, error, JS_UNDEFINED, NULL, 0, 0, 0)) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return error;
}

static JSValue error_native(JSContext *ctx, JSErrorEnum type, const char *message)
{
    return error_with_stack(ctx, error_create(ctx, error_native_prototype(ctx, type), JS_NewString(ctx, message)));
}

static JSValue error_of_resource(JSContext *ctx, const char *message, uint8_t type)
{
    JSValue error = error_native(ctx, JS_RANGE_ERROR, message);
    error_set_type(ctx, error, type);
    return error;
}

static JSValue error_out_of_memory(JSContext *ctx)
{
    return error_of_resource(ctx, "Out of memory", ERROR_TYPE_OUT_OF_MEMORY);
}

static JSValue error_stack_overflow(JSContext *ctx)
{
    return error_of_resource(ctx, ERROR_STACK_OVERFLOW_TEXT, ERROR_TYPE_STACK_OVERFLOW);
}

/// The caller throws or rejects with the result, so a text that is too long is replaced. Tests lower what is too long.
static JSValue error_message_of(JSContext *ctx, const BunString *message)
{
    JSValue text = message->tag == LK_BUN_STRING_DEAD || message->tag == LK_BUN_STRING_OUT_OF_MEMORY ? JS_EXCEPTION : lk_from_bun(ctx, message);
    if (!JS_IsException(text) && (!JS_IsString(text) || js_text_length(JS_VALUE_GET_STRING(text)) <= __atomic_load_n(&Bun__stringSyntheticAllocationLimit, __ATOMIC_RELAXED)))
        return text;
    JS_FreeValue(ctx, text);
    if (JS_HasException(ctx))
        error_drop_pending(ctx);
    return JS_NewString(ctx, ERROR_TOO_LONG_TEXT);
}

LkValue BunString__toErrorInstance(const BunString *message, JSContext *ctx, uint8_t kind)
{
    static const JSErrorEnum error_types[] = { JS_PLAIN_ERROR, JS_TYPE_ERROR, JS_SYNTAX_ERROR, JS_RANGE_ERROR };
    JSValueConst prototype = error_native_prototype(ctx, error_types[kind]);
    return lk_own(ctx, error_with_stack(ctx, error_create(ctx, prototype, error_message_of(ctx, message))));
}

void JSGlobalObject__throwOutOfMemoryError(JSContext *ctx)
{
    JSValue error = error_out_of_memory(ctx);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
}

LkValue JSGlobalObject__createOutOfMemoryError(JSContext *ctx)
{
    return lk_own(ctx, error_out_of_memory(ctx));
}

void JSGlobalObject__throwStackOverflow(JSContext *ctx)
{
    JSValue error = error_stack_overflow(ctx);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
}

LkValue JSC__createStackOverflowError(JSContext *ctx)
{
    return lk_own(ctx, error_stack_overflow(ctx));
}

static bool error_describe_heap_limit(char *text, size_t size)
{
    size_t limit = js_memory_limit(lk_thread_runtime->rt);
    if (!limit || limit == SIZE_MAX)
        return false;
    snprintf(text, size, "the heap of this thread is limited to %zu MB", limit >> 20);
    return true;
}

BunString JSC__describeLimitOfHeap(void)
{
    char text[96];
    if (!error_describe_heap_limit(text, sizeof(text)))
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    LkStringImpl *impl = lk_impl_create(text, strlen(text), false);
    if (!impl)
        return (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

LkValue JSC__createErrorForLimitOfHeap(JSContext *ctx)
{
    char description[96];
    if (!error_describe_heap_limit(description, sizeof(description)))
        return JSGlobalObject__createOutOfMemoryError(ctx);
    char message[128];
    snprintf(message, sizeof(message), "Out of memory: %s", description);
    return lk_own(ctx, error_of_resource(ctx, message, ERROR_TYPE_OUT_OF_MEMORY));
}

LkValue Bun__createCodeGenerationFromStringsError(JSContext *ctx)
{
    const char *message = "Code generation from strings disallowed for this context";
    if (Bun__isCodeGenerationDisallowedByTrimming())
        message = "Code generation from strings disallowed for this context: eval() and new Function() were removed by --trim because your code never uses them. To keep them, add \"interpreter\" to compile.trim.allow in Bun.build().";
    return lk_own(ctx, error_native(ctx, JS_EVAL_ERROR, message));
}

LkValue WebCore__createNotEnoughArgumentsError(JSContext *ctx)
{
    JSValue error = error_create(ctx, error_native_prototype(ctx, JS_TYPE_ERROR), JS_NewString(ctx, "Not enough arguments"));
    if (!JS_IsException(error) && !error_put(ctx, error, "code", JS_NewString(ctx, "ERR_MISSING_ARGS"), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, error_with_stack(ctx, error));
}

#define ERROR_KEPT (JS_PROP_WRITABLE | JS_PROP_ENUMERABLE)

static void error_put_text(JSContext *ctx, JSValueConst error, const char *name, const BunString *text)
{
    if (text->tag != LK_BUN_STRING_EMPTY && !error_put(ctx, error, name, lk_from_bun(ctx, text), ERROR_KEPT))
        error_drop_pending(ctx);
}

static LkValue error_from_system(const ErrorSystemError *from, JSContext *ctx, JSErrorEnum type)
{
    JSValue error = error_create(ctx, error_native_prototype(ctx, type), error_message_of(ctx, &from->message));
    if (JS_IsException(error))
        return LK_EMPTY;
    error_put_text(ctx, error, "code", &from->code);
    error_put_text(ctx, error, "path", &from->path);
    error_put_text(ctx, error, "dest", &from->dest);
    if (from->fd >= 0 && !error_put(ctx, error, "fd", js_int32(from->fd), ERROR_KEPT))
        error_drop_pending(ctx);
    error_put_text(ctx, error, "syscall", &from->syscall);
    error_put_text(ctx, error, "hostname", &from->hostname);
    if (!error_put(ctx, error, "errno", js_int32(from->errno_), ERROR_KEPT))
        error_drop_pending(ctx);
    return lk_own(ctx, error_with_stack(ctx, error));
}

LkValue SystemError__toErrorInstance(const ErrorSystemError *from, JSContext *ctx)
{
    return error_from_system(from, ctx, JS_PLAIN_ERROR);
}

LkValue SystemError__toTypeErrorInstance(const ErrorSystemError *from, JSContext *ctx)
{
    return error_from_system(from, ctx, JS_TYPE_ERROR);
}

LkValue SystemError__toErrorInstanceWithInfoObject(const ErrorSystemError *from, JSContext *ctx)
{
    JSValue code = lk_from_bun(ctx, &from->code);
    JSValue syscall = lk_from_bun(ctx, &from->syscall);
    JSValue message = lk_from_bun(ctx, &from->message);
    JSValue info = JS_NewObject(ctx);
    JSValue error = JS_EXCEPTION;
    if (JS_IsException(code) || JS_IsException(syscall) || JS_IsException(message) || JS_IsException(info))
        goto done;
    StringBuffer text;
    string_buffer_init(ctx, &text, 64);
    string_buffer_puts8(&text, "A system error occurred: ");
    string_buffer_concat_value(&text, syscall);
    string_buffer_puts8(&text, " returned ");
    string_buffer_concat_value(&text, code);
    string_buffer_puts8(&text, " (");
    string_buffer_concat_value(&text, message);
    string_buffer_putc8(&text, ')');
    error = error_create(ctx, error_native_prototype(ctx, JS_PLAIN_ERROR), string_buffer_end(&text));
    if (JS_IsException(error))
        goto done;
    if (!error_put(ctx, error, "name", JS_NewString(ctx, "SystemError"), ERROR_HIDDEN)
        || !error_put(ctx, error, "code", JS_NewString(ctx, "ERR_SYSTEM_ERROR"), ERROR_HIDDEN)
        || !error_put(ctx, info, "code", js_dup(code), ERROR_KEPT)
        || !error_put(ctx, error, "info", js_dup(info), ERROR_KEPT)
        || !error_put(ctx, error, "syscall", js_dup(syscall), ERROR_KEPT)
        || !error_put(ctx, info, "syscall", js_dup(syscall), ERROR_KEPT)
        || !error_put(ctx, info, "message", js_dup(message), ERROR_KEPT)
        || !error_put(ctx, info, "errno", js_int32(from->errno_), ERROR_KEPT)
        || !error_put(ctx, error, "errno", js_int32(from->errno_), ERROR_KEPT)) {
        JS_FreeValue(ctx, error);
        error = JS_EXCEPTION;
    }
done:
    JS_FreeValue(ctx, code);
    JS_FreeValue(ctx, syscall);
    JS_FreeValue(ctx, message);
    JS_FreeValue(ctx, info);
    return lk_own(ctx, error_with_stack(ctx, error));
}

/// Takes `errors`.
static LkValue error_aggregate(JSContext *ctx, JSValue errors, const BunString *message, JSValueConst cause)
{
    if (JS_IsException(errors))
        return LK_EMPTY;
    JSValue text = message->tag == LK_BUN_STRING_DEAD ? JS_UNDEFINED : lk_from_bun(ctx, message);
    JSValue error = error_create(ctx, error_native_prototype(ctx, JS_AGGREGATE_ERROR), text);
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, errors);
        return LK_EMPTY;
    }
    if (!error_put(ctx, error, "cause", js_dup(cause), ERROR_HIDDEN)) {
        JS_FreeValue(ctx, errors);
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    if (!error_put(ctx, error, "errors", errors, ERROR_HIDDEN)) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, error_with_stack(ctx, error));
}

LkValue JSC__JSGlobalObject__createAggregateError(JSContext *ctx, const LkValue *errors, size_t count, const BunString *message)
{
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < count && !JS_IsException(array); i++) {
        if (JS_DefinePropertyValueInt64(ctx, array, i, lk_dup(errors[i]), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            array = JS_EXCEPTION;
        }
    }
    return error_aggregate(ctx, array, message, JS_UNDEFINED);
}

LkValue JSC__JSGlobalObject__createAggregateErrorWithArray(JSContext *ctx, LkValue errors, const BunString *message, LkValue cause)
{
    return error_aggregate(ctx, lk_dup(errors), message, lk_decode(cause));
}

LkValue JSC__ErrorInstance__createFromParts(JSContext *ctx, uint8_t type, LkValue message, uint32_t line, uint32_t column, LkValue source_url, LkValue stack)
{
    static const JSErrorEnum error_types[] = { JS_PLAIN_ERROR, JS_EVAL_ERROR, JS_RANGE_ERROR, JS_REFERENCE_ERROR, JS_SYNTAX_ERROR, JS_TYPE_ERROR, JS_URI_ERROR };
    JSValue error = error_create(ctx, error_native_prototype(ctx, error_types[type]), message == LK_EMPTY ? JS_UNDEFINED : lk_dup(message));
    if (JS_IsException(error))
        return LK_EMPTY;
    error_set_type(ctx, error, type);
    if (stack == LK_EMPTY)
        return lk_own(ctx, error);
    if (!error_put(ctx, error, "line", JS_NewUint32(ctx, line), ERROR_HIDDEN)
        || !error_put(ctx, error, "column", JS_NewUint32(ctx, column), ERROR_HIDDEN)
        || (source_url != LK_EMPTY && !JS_IsEmptyString(lk_decode(source_url)) && !error_put(ctx, error, "sourceURL", lk_dup(source_url), ERROR_HIDDEN))
        || !error_put(ctx, error, "stack", lk_dup(stack), ERROR_HIDDEN)) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, error);
}

void JSC__ErrorInstance__materialize(LkValue error, JSContext *ctx)
{
    error_materialize(ctx, lk_decode(error), JS_ATOM_stack);
}

void JSC__ErrorInstance__putUnderAtom(LkValue error, JSContext *ctx, LkValue name, LkValue value)
{
    if (!JS_IsError(lk_decode(error)))
        abort();
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(name));
    if (atom == JS_ATOM_NULL || JS_DefinePropertyValue(ctx, lk_decode(error), atom, lk_dup(value), JS_PROP_C_W_E) < 0)
        abort();
    JS_FreeAtom(ctx, atom);
}

/// `line`, `column`, `sourceURL` and `stack` of an object that is no Error. The text is JavaScriptCore's own: name@file:line:column.
void JSC__JSObject__addErrorInfo(LkValue object, JSContext *ctx)
{
    JSValueConst target = lk_decode(object);
    size_t limit;
    if (!error_stack_limit(ctx, &limit) || !limit)
        return;
    JSValue holder = error_trace_create(ctx, error_walk_here(ctx, false), limit);
    if (JS_IsException(holder))
        abort();
    ErrorTrace *trace = error_trace_of(ctx->rt, holder);
    StringBuffer text;
    string_buffer_init(ctx, &text, 64);
    const ErrorFrame *top = NULL;
    for (uint32_t i = 0; i < trace->count; i++) {
        const ErrorFrame *frame = &trace->frames[i];
        JSValue name = error_name_of(ctx, frame);
        JSValue file = error_file_of(ctx, frame);
        int line, column;
        error_position_of(ctx, frame, &line, &column);
        if (i)
            string_buffer_putc8(&text, '\n');
        if (frame->is_async && error_has_text(name))
            string_buffer_puts8(&text, "async ");
        if (!JS_IsUndefined(name))
            string_buffer_concat_value(&text, name);
        string_buffer_putc8(&text, '@');
        if (frame->has_position) {
            string_buffer_concat_value(&text, file);
            error_append_position(&text, &(ErrorSite){ .line = line, .column = column });
        } else {
            string_buffer_puts8(&text, "[native code]");
        }
        if (frame->has_position && !top) {
            top = frame;
            if (!error_put(ctx, target, "line", js_int32(line), ERROR_HIDDEN)
                || !error_put(ctx, target, "column", js_int32(column), ERROR_HIDDEN)
                || (!JS_IsEmptyString(file) && !error_put(ctx, target, "sourceURL", js_dup(file), ERROR_HIDDEN)))
                abort();
        }
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, file);
    }
    if (!error_put(ctx, target, "stack", string_buffer_end(&text), ERROR_HIDDEN))
        abort();
    JS_FreeValue(ctx, holder);
}

static JSValue error_code_to_string(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    static const char *const error_separators[] = { " [", "]: " };
    JSAtom atoms[] = { JS_ATOM_name, JS_ATOM_code, JS_ATOM_message };
    JSValue parts[3] = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    JSValue result = JS_EXCEPTION;
    for (int i = 0; i < 3; i++) {
        parts[i] = JS_GetProperty(ctx, this_value, atoms[i]);
        if (JS_IsException(parts[i]))
            goto done;
    }
    for (int i = 0; i < 3; i++) {
        parts[i] = JS_ToStringFree(ctx, parts[i]);
        if (JS_IsException(parts[i]))
            goto done;
    }
    StringBuffer text;
    string_buffer_init(ctx, &text, 64);
    for (int i = 0; i < 3; i++) {
        if (i)
            string_buffer_puts8(&text, error_separators[i - 1]);
        string_buffer_concat_value(&text, parts[i]);
    }
    result = string_buffer_end(&text);
done:
    for (int i = 0; i < 3; i++)
        JS_FreeValue(ctx, parts[i]);
    return result;
}

/// Made in the context of the realm: a function made in that of a `Bun.ModuleGraph` would keep the graph for good.
static JSValueConst error_code_prototype(JSContext *ctx, LkErrorCode code)
{
    ErrorRealm *realm = error_realm(ctx);
    if (!JS_IsUndefined(WriteBarrier_get(&realm->prototypes[code])))
        return WriteBarrier_get(&realm->prototypes[code]);
    ctx = lk_context_host(ctx);
    const LkErrorCodeData *data = &lk_error_codes[code];
    JSValue prototype = JS_NewObjectProto(ctx, error_native_prototype(ctx, data->type));
    if (JS_IsException(prototype))
        return prototype;
    if (!error_put(ctx, prototype, "name", JS_NewString(ctx, data->name), JS_PROP_C_W_E)
        || !error_put(ctx, prototype, "code", JS_NewString(ctx, data->code), JS_PROP_C_W_E)
        || !error_put(ctx, prototype, "toString", JS_NewCFunction(ctx, error_code_to_string, "toString", 0), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    WriteBarrier_setOwned(ctx->rt, &realm->prototypes[code], ctx, prototype);
    return prototype;
}

static JSValue error_of_code(JSContext *ctx, LkErrorCode code, JSValue error)
{
    JSErrorEnum class = lk_error_codes[code].type;
    error = error_with_stack(ctx, error);
    error_set_type(ctx, error, class == JS_PLAIN_ERROR ? ERROR_TYPE_ERROR : error_type_numbers[class]);
    return error;
}

/// An error with a code. Takes `message`: undefined for none, and if it could not be made, the reason for that is the error.
static JSValue error_coded(JSContext *ctx, LkErrorCode code, JSValue message)
{
    if (JS_IsException(message)) {
        if (error_termination_is_pending(ctx->rt)) {
            message = JS_UNDEFINED;
        } else {
            error_drop_pending(ctx);
            return error_out_of_memory(ctx);
        }
    }
    JSValueConst prototype = error_code_prototype(ctx, code);
    if (JS_IsException(prototype)) {
        JS_FreeValue(ctx, message);
        return JS_EXCEPTION;
    }
    return error_of_code(ctx, code, error_create(ctx, prototype, message));
}

LkValue Bun__createErrorWithCode(JSContext *ctx, uint16_t code, const BunString *message)
{
    return lk_own(ctx, error_coded(ctx, code, message->tag == LK_BUN_STRING_DEAD ? JS_UNDEFINED : lk_from_bun(ctx, message)));
}

JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message)
{
    for (int i = 0; i < LK_ERROR_CODE_COUNT; i++)
        if (!strcmp(lk_error_codes[i].code, code))
            return error_coded(ctx, i, JS_NewString(ctx, message));
    JSValue error = error_create(ctx, error_native_prototype(ctx, JS_PLAIN_ERROR), JS_NewString(ctx, message));
    if (!JS_IsException(error) && !error_put(ctx, error, "code", JS_NewString(ctx, code), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return error_with_stack(ctx, error);
}

/// An AbortError. A `cause` that is an own or inherited property of `options` is read, and what that throws is the result.
static JSValue error_abort(JSContext *ctx, JSValueConst message, JSValueConst options)
{
    JSValue text = JS_IsUndefined(message) ? JS_NewString(ctx, ERROR_ABORT_TEXT) : JS_ToString(ctx, message);
    JSValue cause = JS_UNDEFINED;
    int has_cause = 0;
    if (!JS_IsException(text) && JS_IsObject(options)) {
        has_cause = JS_HasProperty(ctx, options, JS_ATOM_cause);
        if (has_cause > 0)
            cause = JS_GetProperty(ctx, options, JS_ATOM_cause);
    }
    if ((JS_IsException(text) || has_cause < 0 || JS_IsException(cause)) && !error_termination_is_pending(ctx->rt)) {
        JSValue thrown = error_take_pending(ctx);
        if (JS_IsObject(thrown)) {
            JS_FreeValue(ctx, text);
            return thrown;
        }
        JS_FreeValue(ctx, thrown);
    }
    JSValueConst prototype = error_code_prototype(ctx, LK_ABORT_ERR);
    JSValue error = JS_IsException(prototype) ? JS_EXCEPTION : error_create(ctx, prototype, JS_IsException(text) ? JS_UNDEFINED : js_dup(text));
    if (!JS_IsException(error) && has_cause > 0 && !JS_IsException(cause) && !error_put(ctx, error, "cause", js_dup(cause), ERROR_HIDDEN)) {
        JS_FreeValue(ctx, error);
        error = JS_EXCEPTION;
    }
    JS_FreeValue(ctx, cause);
    JS_FreeValue(ctx, text);
    return error_of_code(ctx, LK_ABORT_ERR, error);
}

LkValue Bun__wrapAbortError(JSContext *ctx, LkValue cause)
{
    if (cause == LK_UNDEFINED)
        return lk_own(ctx, error_abort(ctx, JS_UNDEFINED, JS_UNDEFINED));
    JSValue options = JS_NewObject(ctx);
    if (JS_IsException(options))
        return LK_EMPTY;
    JSValue error = error_put(ctx, options, "cause", lk_dup(cause), JS_PROP_C_W_E) ? error_abort(ctx, JS_UNDEFINED, options) : JS_EXCEPTION;
    JS_FreeValue(ctx, options);
    return lk_own(ctx, error);
}

static size_t error_find(const LkStringView *view, const char *text, size_t from, size_t to)
{
    size_t length = strlen(text);
    for (size_t i = from; i + length <= to; i++) {
        size_t j = 0;
        while (j < length && error_unit_at(view, i + j) == (uint8_t)text[j])
            j++;
        if (j == length)
            return i;
    }
    return SIZE_MAX;
}

static bool error_contains(const LkStringView *view, const char *text)
{
    return error_find(view, text, 0, view->length) != SIZE_MAX;
}

static bool error_is_text(const LkStringView *view, size_t from, size_t to, const char *text)
{
    size_t length = strlen(text);
    return from <= to && to - from == length && error_find(view, text, from, to) == from;
}

static bool error_starts_with(const LkStringView *view, size_t from, size_t to, const char *text)
{
    size_t length = strlen(text);
    return from <= to && to - from >= length && error_find(view, text, from, from + length) == from;
}

static void error_append_view(StringBuffer *text, const LkStringView *view, size_t from, size_t to)
{
    if (from == to)
        return;
    if (view->is_16_bit)
        string_buffer_write16(text, (const uint16_t *)view->characters + from, to - from);
    else
        string_buffer_write8(text, (const uint8_t *)view->characters + from, to - from);
}

/// Appends `String(value)`. False if that throws.
static bool error_append_value(StringBuffer *text, LkValue value)
{
    JSValue string = JS_ToString(text->ctx, lk_decode(value));
    if (JS_IsException(string))
        return false;
    string_buffer_concat_value_free(text, string);
    return true;
}

static bool error_append_quoted(StringBuffer *text, LkValue value)
{
    LkStringView view;
    if (!lk_view(text->ctx, lk_decode(value), &view))
        return false;
    char quote = error_contains(&view, "'") ? '"' : '\'';
    string_buffer_putc8(text, quote);
    for (size_t i = 0; i < view.length; i++) {
        uint32_t unit = error_unit_at(&view, i);
        const char *escape = unit == '\b' ? "\\b" : unit == '\t' ? "\\t" : unit == '\n' ? "\\n" : unit == '\f' ? "\\f" : unit == '\r' ? "\\r" : unit == '\\' ? "\\\\" : NULL;
        if (escape) {
            string_buffer_puts8(text, escape);
        } else if (unit == (uint8_t)quote) {
            string_buffer_putc8(text, '\\');
            string_buffer_putc8(text, unit);
        } else if (unit < 0x20 || (unit >= 0x7f && unit <= 0x9f)) {
            char code[8];
            snprintf(code, sizeof(code), "\\x%02x", unit);
            string_buffer_puts8(text, code);
        } else {
            string_buffer_putc16(text, unit);
        }
    }
    string_buffer_putc8(text, quote);
    return true;
}

static bool error_append_symbol(StringBuffer *text, LkValue value)
{
    JSValue description = js_symbol_toString(text->ctx, lk_decode(value), 0, NULL);
    if (JS_IsException(description))
        return false;
    string_buffer_concat_value_free(text, description);
    return true;
}

static bool error_symbol_has_description(JSContext *ctx, LkValue value)
{
    JSValue description = js_symbol_get_description(ctx, lk_decode(value));
    bool result = error_has_text(description);
    JS_FreeValue(ctx, description);
    return result;
}

/// Appends `value` as util.inspect prints it inside a message.
static bool error_append_inspected(StringBuffer *text, LkValue value, bool quotes)
{
    JSContext *ctx = text->ctx;
    JSValueConst v = lk_decode(value);
    if (JS_IsString(v))
        return quotes ? error_append_quoted(text, value) : error_append_value(text, value);
    if (JS_IsNumber(v)) {
        if (JS_VALUE_GET_TAG(v) == JS_TAG_FLOAT64 && JS_VALUE_GET_FLOAT64(v) == 0 && signbit(JS_VALUE_GET_FLOAT64(v))) {
            string_buffer_puts8(text, "-0");
            return true;
        }
        return error_append_value(text, value);
    }
    if (JS_IsNull(v) || JS_IsUndefined(v) || JS_IsBool(v))
        return error_append_value(text, value);
    if (JS_IsSymbol(v)) {
        if (error_symbol_has_description(ctx, value))
            return error_append_symbol(text, value);
        string_buffer_puts8(text, "symbol");
        return true;
    }
    if (JS_IsFunction(ctx, v) && js_class_of(JS_VALUE_GET_OBJ(v)) != JS_CLASS_PROXY) {
        JSValue name = error_function_name(ctx, v);
        if (JS_IsUndefined(name)) {
            string_buffer_puts8(text, "[Function (anonymous)]");
            return true;
        }
        string_buffer_puts8(text, "[Function: ");
        string_buffer_concat_value_free(text, name);
        string_buffer_putc8(text, ']');
        return true;
    }
    BunString inspected = Bun__inspect_singleline(ctx, value);
    JSValue string = JS_HasException(ctx) ? JS_EXCEPTION : lk_from_bun(ctx, &inspected);
    error_drop_bun_string(&inspected);
    if (JS_IsException(string))
        return false;
    string_buffer_concat_value_free(text, string);
    return true;
}

/// `value` as `Bun::JSValueToStringSafe` writes it into a message, a string without quotes: a function by its name,
/// an object by what util.inspect gives in one line. JS_EXCEPTION: an exception is pending.
JSValue lk_error_inspected(JSContext *ctx, LkValue value)
{
    if (JS_IsNumber(lk_decode(value)))
        return JS_ToString(ctx, lk_decode(value));
    StringBuffer text;
    string_buffer_init(ctx, &text, 32);
    if (!error_append_inspected(&text, value, false)) {
        string_buffer_free(&text);
        return JS_EXCEPTION;
    }
    return string_buffer_end(&text);
}

static bool error_append_string_type(StringBuffer *text, LkValue value)
{
    LkStringView view;
    if (!lk_view(text->ctx, lk_decode(value), &view))
        return false;
    bool is_cut = view.length > 28;
    size_t length = is_cut ? 25 : view.length;
    bool is_escaped = error_contains(&view, "'");
    string_buffer_puts8(text, "type string (");
    string_buffer_putc8(text, is_escaped ? '"' : '\'');
    for (size_t i = 0; is_escaped && i < length; i++) {
        if (error_unit_at(&view, i) == '"')
            string_buffer_putc8(text, '\\');
        string_buffer_putc16(text, error_unit_at(&view, i));
    }
    if (!is_escaped)
        error_append_view(text, &view, 0, length);
    if (is_cut)
        string_buffer_puts8(text, "...");
    string_buffer_putc8(text, is_escaped ? '"' : '\'');
    string_buffer_putc8(text, ')');
    return true;
}

static bool error_append_between(StringBuffer *text, const char *before, LkValue value, const char *after)
{
    if (*before)
        string_buffer_puts8(text, before);
    if (!error_append_value(text, value))
        return false;
    if (*after)
        string_buffer_puts8(text, after);
    return true;
}

/// Appends what Node says about a value of the wrong type: determineSpecificType() of lib/internal/errors.js.
static bool error_append_type(StringBuffer *text, LkValue value)
{
    JSContext *ctx = text->ctx;
    JSValueConst v = lk_decode(value);
    if (JS_IsNull(v) || JS_IsUndefined(v))
        return error_append_value(text, value);
    if (JS_IsNumber(v))
        return error_append_between(text, "type number (", value, ")");
    if (JS_IsBool(v))
        return error_append_between(text, "type boolean (", value, ")");
    if (JS_IsBigInt(v))
        return error_append_between(text, "type bigint (", value, "n)");
    if (JS_IsSymbol(v)) {
        string_buffer_puts8(text, "type symbol (");
        if (!error_append_symbol(text, value))
            return false;
        string_buffer_putc8(text, ')');
        return true;
    }
    if (JS_IsString(v))
        return error_append_string_type(text, value);
    if (JS_IsFunction(ctx, v)) {
        JSValue name = error_function_name(ctx, v);
        string_buffer_puts8(text, "function ");
        if (!JS_IsUndefined(name))
            string_buffer_concat_value_free(text, name);
        return true;
    }
    JSValue constructor = JS_GetProperty(ctx, v, JS_ATOM_constructor);
    if (JS_IsException(constructor))
        return false;
    if (!JS_ToBool(ctx, constructor)) {
        JS_FreeValue(ctx, constructor);
        return error_append_inspected(text, value, false);
    }
    JSValue name = JS_ToStringFree(ctx, JS_GetProperty(ctx, constructor, JS_ATOM_name));
    JS_FreeValue(ctx, constructor);
    if (JS_IsException(name))
        return false;
    string_buffer_puts8(text, "an instance of ");
    string_buffer_concat_value_free(text, name);
    return true;
}

/// The finished text for Rust. An exception stays pending, and the text is empty then.
static BunString error_text_end(StringBuffer *text, bool is_whole)
{
    JSContext *ctx = text->ctx;
    if (!is_whole) {
        string_buffer_free(text);
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    }
    JSValue string = string_buffer_end(text);
    if (JS_IsException(string)) {
        error_drop_pending(ctx);
        JSGlobalObject__throwOutOfMemoryError(ctx);
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    }
    BunString result = lk_to_bun(ctx, string);
    JS_FreeValue(ctx, string);
    return result;
}

BunString Bun__ErrorCode__determineSpecificType(JSContext *ctx, LkValue value)
{
    StringBuffer text;
    string_buffer_init(ctx, &text, 32);
    bool is_whole = error_append_type(&text, value);
    return error_text_end(&text, is_whole);
}

BunString Bun__ErrorCode__inspectForErrorMessage(JSContext *ctx, LkValue value)
{
    StringBuffer text;
    string_buffer_init(ctx, &text, 32);
    bool is_whole = error_append_inspected(&text, value, true);
    return error_text_end(&text, is_whole);
}

static void error_append_separated(StringBuffer *text, const LkStringView *digits)
{
    size_t start = digits->length && error_unit_at(digits, 0) == '-';
    size_t first = digits->length;
    while (first >= start + 4)
        first -= 3;
    error_append_view(text, digits, 0, first);
    for (; first < digits->length; first += 3) {
        string_buffer_putc8(text, '_');
        error_append_view(text, digits, first, first + 3);
    }
}

static bool error_is_beyond_32_bits(const LkStringView *digits)
{
    static const char error_limit[] = "4294967296";
    size_t start = digits->length && error_unit_at(digits, 0) == '-';
    size_t length = digits->length - start;
    if (length != 10)
        return length > 10;
    for (size_t i = 0; i < 10; i++)
        if (error_unit_at(digits, start + i) != (uint8_t)error_limit[i])
            return error_unit_at(digits, start + i) > (uint8_t)error_limit[i];
    return false;
}

static bool error_append_out_of_range(StringBuffer *text, LkValue value)
{
    JSContext *ctx = text->ctx;
    JSValueConst v = lk_decode(value);
    double number = JS_VALUE_GET_TAG(v) == JS_TAG_FLOAT64 ? JS_VALUE_GET_FLOAT64(v) : 0;
    bool is_big = JS_IsBigInt(v);
    if (!is_big && !(isfinite(number) && trunc(number) == number && fabs(number) > 4294967296.0))
        return error_append_inspected(text, value, false);
    JSValue string = JS_ToString(ctx, v);
    LkStringView digits;
    if (JS_IsException(string) || !lk_view(ctx, string, &digits))
        return false;
    if (!is_big || error_is_beyond_32_bits(&digits))
        error_append_separated(text, &digits);
    else
        error_append_view(text, &digits, 0, digits.length);
    if (is_big)
        string_buffer_putc8(text, 'n');
    JS_FreeValue(ctx, string);
    return true;
}

BunString Bun__ErrorCode__inspectForOutOfRangeMessage(JSContext *ctx, LkValue value)
{
    StringBuffer text;
    string_buffer_init(ctx, &text, 32);
    bool is_whole = error_append_out_of_range(&text, value);
    return error_text_end(&text, is_whole);
}

static LkValue error_argument(const LkCallFrame *frame, uint32_t i)
{
    return i < frame->argc ? frame->argv[i] : LK_UNDEFINED;
}

/// The text of an argument, owned by the pool. Empty if it throws.
static LkValue error_argument_text(JSContext *ctx, const LkCallFrame *frame, uint32_t i, LkStringView *view)
{
    LkValue text = lk_own(ctx, JS_ToString(ctx, lk_decode(error_argument(frame, i))));
    if (text != LK_EMPTY && !lk_view(ctx, lk_decode(text), view))
        return LK_EMPTY;
    return text;
}

static void error_append_parameter(StringBuffer *text, const LkStringView *name)
{
    static const char error_suffix[] = " argument";
    size_t length = sizeof(error_suffix) - 1;
    if (name->length >= length && error_is_text(name, name->length - length, name->length, error_suffix)) {
        error_append_view(text, name, 0, name->length);
        return;
    }
    string_buffer_putc8(text, '"');
    error_append_view(text, name, 0, name->length);
    string_buffer_puts8(text, "\" ");
    string_buffer_puts8(text, error_contains(name, ".") ? "property" : "argument");
}

static bool error_has_uppercase(const LkStringView *view)
{
    for (size_t i = 0; i < view->length; i++)
        if (error_unit_at(view, i) >= 'A' && error_unit_at(view, i) <= 'Z')
            return true;
    return false;
}

enum {
    ERROR_EXPECTED_TYPE,
    ERROR_EXPECTED_INSTANCE,
    ERROR_EXPECTED_OTHER,
    ERROR_EXPECTED_KINDS,
};

typedef struct ErrorExpected {
    LkStringView *entries;
    size_t length;
} ErrorExpected;

static LkStringView error_literal(const char *text)
{
    return (LkStringView){ .characters = text, .length = strlen(text) };
}

/// Sorts one entry of a list of expected types as Node's ERR_INVALID_ARG_TYPE does.
static int error_expected_kind(LkStringView *entry)
{
    static const char *const error_primitives[] = { "string", "function", "number", "object", "boolean", "bigint", "symbol" };
    for (size_t i = 0; i < countof(error_primitives); i++) {
        if (error_is_text(entry, 0, entry->length, error_primitives[i]))
            return ERROR_EXPECTED_TYPE;
    }
    if (error_is_text(entry, 0, entry->length, "Function") || error_is_text(entry, 0, entry->length, "Object")) {
        *entry = error_literal(entry->length == 8 ? "function" : "object");
        return ERROR_EXPECTED_TYPE;
    }
    for (size_t i = 0; i < entry->length; i++) {
        uint32_t unit = error_unit_at(entry, i);
        bool is_upper = unit >= 'A' && unit <= 'Z';
        bool is_other = (unit >= 'a' && unit <= 'z') || (unit >= '0' && unit <= '9');
        if (!is_upper && (i == 0 || !is_other))
            return ERROR_EXPECTED_OTHER;
    }
    return entry->length ? ERROR_EXPECTED_INSTANCE : ERROR_EXPECTED_OTHER;
}

static void error_append_list(StringBuffer *text, const ErrorExpected *list)
{
    for (size_t i = 0; i < list->length; i++) {
        if (i)
            string_buffer_puts8(text, list->length == 2 ? " or " : i + 1 == list->length ? ", or " : ", ");
        error_append_view(text, &list->entries[i], 0, list->entries[i].length);
    }
}

static void error_append_expected(StringBuffer *text, ErrorExpected *lists)
{
    ErrorExpected *types = &lists[ERROR_EXPECTED_TYPE];
    ErrorExpected *instances = &lists[ERROR_EXPECTED_INSTANCE];
    ErrorExpected *others = &lists[ERROR_EXPECTED_OTHER];
    for (size_t i = 0; instances->length && i < types->length; i++) {
        if (!error_is_text(&types->entries[i], 0, types->entries[i].length, "object"))
            continue;
        memmove(&types->entries[i], &types->entries[i + 1], sizeof(LkStringView) * (types->length - i - 1));
        types->length--;
        instances->entries[instances->length++] = error_literal("Object");
        break;
    }
    if (types->length) {
        string_buffer_puts8(text, types->length > 1 ? "one of type " : "of type ");
        error_append_list(text, types);
        if (instances->length || others->length)
            string_buffer_puts8(text, " or ");
    }
    if (instances->length) {
        string_buffer_puts8(text, "an instance of ");
        error_append_list(text, instances);
        if (others->length)
            string_buffer_puts8(text, " or ");
    }
    if (others->length > 1)
        string_buffer_puts8(text, "one of ");
    else if (others->length && error_has_uppercase(&others->entries[0]))
        string_buffer_puts8(text, "an ");
    error_append_list(text, others);
}

static bool error_append_expected_array(StringBuffer *text, JSContext *ctx, JSValueConst array)
{
    int64_t length;
    if (js_get_length64(ctx, &length, array) < 0)
        return false;
    LkStringView *entries = js_malloc(ctx, sizeof(LkStringView) * (length + 1) * ERROR_EXPECTED_KINDS);
    if (!entries)
        return false;
    ErrorExpected lists[ERROR_EXPECTED_KINDS];
    for (int i = 0; i < ERROR_EXPECTED_KINDS; i++)
        lists[i] = (ErrorExpected){ .entries = entries + (length + 1) * i };
    for (int64_t i = 0; i < length; i++) {
        LkStringView view;
        LkValue entry = lk_own(ctx, JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, array, i)));
        if (entry == LK_EMPTY || !lk_view(ctx, lk_decode(entry), &view)) {
            js_free(ctx, entries);
            return false;
        }
        ErrorExpected *list = &lists[error_expected_kind(&view)];
        list->entries[list->length++] = view;
    }
    error_append_expected(text, lists);
    js_free(ctx, entries);
    return true;
}

static bool error_write_invalid_type(StringBuffer *text, JSContext *ctx, const LkCallFrame *frame)
{
    LkStringView name, expected;
    if (error_argument_text(ctx, frame, 1, &name) == LK_EMPTY)
        return false;
    JSValueConst types = lk_decode(error_argument(frame, 2));
    bool is_list = JS_IsArray(types);
    if (!is_list && error_argument_text(ctx, frame, 2, &expected) == LK_EMPTY)
        return false;
    string_buffer_puts8(text, "The ");
    error_append_parameter(text, &name);
    string_buffer_puts8(text, " must be ");
    if (is_list) {
        if (!error_append_expected_array(text, ctx, types))
            return false;
    } else {
        bool is_phrase = error_contains(&expected, " ") && !error_contains(&expected, ", ") && !error_contains(&expected, " or ");
        if (!is_phrase)
            string_buffer_puts8(text, "of type ");
        else if (error_has_uppercase(&expected))
            string_buffer_puts8(text, "an ");
        error_append_view(text, &expected, 0, expected.length);
    }
    string_buffer_puts8(text, ". Received ");
    return error_append_type(text, error_argument(frame, 3));
}

static bool error_write_invalid_value(StringBuffer *text, JSContext *ctx, const LkCallFrame *frame)
{
    LkStringView name, reason;
    if (error_argument_text(ctx, frame, 1, &name) == LK_EMPTY)
        return false;
    bool has_reason = error_argument(frame, 3) != LK_UNDEFINED;
    if (has_reason && error_argument_text(ctx, frame, 3, &reason) == LK_EMPTY)
        return false;
    string_buffer_puts8(text, error_contains(&name, ".") ? "The property '" : "The argument '");
    error_append_view(text, &name, 0, name.length);
    string_buffer_puts8(text, has_reason ? "' " : "' is invalid");
    if (has_reason)
        error_append_view(text, &reason, 0, reason.length);
    string_buffer_puts8(text, ". Received ");
    return error_append_inspected(text, error_argument(frame, 2), true);
}

static bool error_write_missing_arguments(StringBuffer *text, JSContext *ctx, const LkCallFrame *frame)
{
    LkValue first = error_argument(frame, 1);
    string_buffer_puts8(text, "The ");
    if (frame->argc <= 2 && JS_IsArray(lk_decode(first))) {
        int64_t length;
        if (js_get_length64(ctx, &length, lk_decode(first)) < 0)
            return false;
        for (int64_t i = 0; i < length; i++) {
            JSValue name = JS_GetPropertyInt64(ctx, lk_decode(first), i);
            bool is_appended = !JS_IsException(name) && error_append_between(text, i ? "or \"" : "\"", lk_peek(name), "\" ");
            JS_FreeValue(ctx, name);
            if (!is_appended)
                return false;
        }
        string_buffer_puts8(text, "argument must be specified");
        return true;
    }
    if (frame->argc <= 2)
        return error_append_between(text, "\"", first, "\" argument must be specified");
    if (frame->argc == 3)
        return error_append_between(text, "\"", first, "\" and ") && error_append_between(text, "\"", frame->argv[2], "\" arguments must be specified");
    for (uint32_t i = 1; i < frame->argc; i++) {
        bool is_last = i + 1 == frame->argc;
        if (!error_append_between(text, is_last ? "and \"" : "\"", frame->argv[i], is_last ? "\" " : "\", "))
            return false;
    }
    string_buffer_puts8(text, "arguments must be specified");
    return true;
}

typedef struct ErrorMessageForm {
    const char *pieces[3];
    uint8_t arguments;
} ErrorMessageForm;

static const ErrorMessageForm error_message_forms[LK_ERROR_CODE_COUNT] = {
    [LK_ERR_INVALID_IP_ADDRESS] = { { "Invalid IP address: ", "" }, 1 },
    [LK_ERR_IPC_DISCONNECTED] = { { "IPC channel is already disconnected" }, 0 },
    [LK_ERR_SERVER_NOT_RUNNING] = { { "Server is not running." }, 0 },
    [LK_ERR_IPC_CHANNEL_CLOSED] = { { "Channel closed" }, 0 },
    [LK_ERR_SOCKET_BAD_TYPE] = { { "Bad socket type specified. Valid types are: udp4, udp6" }, 0 },
    [LK_ERR_ZLIB_INITIALIZATION_FAILED] = { { "Initialization failed" }, 0 },
    [LK_ERR_IPC_ONE_PIPE] = { { "Child process can have only one IPC pipe" }, 0 },
    [LK_ERR_SOCKET_ALREADY_BOUND] = { { "Socket is already bound" }, 0 },
    [LK_ERR_SOCKET_BAD_BUFFER_SIZE] = { { "Buffer size must be a positive integer" }, 0 },
    [LK_ERR_SOCKET_DGRAM_IS_CONNECTED] = { { "Already connected" }, 0 },
    [LK_ERR_SOCKET_DGRAM_NOT_CONNECTED] = { { "Not connected" }, 0 },
    [LK_ERR_SOCKET_DGRAM_NOT_RUNNING] = { { "Not running" }, 0 },
    [LK_ERR_INVALID_CURSOR_POS] = { { "Cannot set cursor row without setting its column" }, 0 },
    [LK_ERR_SCRIPT_EXECUTION_INTERRUPTED] = { { "Script execution was interrupted by `SIGINT`" }, 0 },
    [LK_ERR_INVALID_HANDLE_TYPE] = { { "This handle type cannot be sent" }, 0 },
    [LK_ERR_MULTIPLE_CALLBACK] = { { "Callback called multiple times" }, 0 },
    [LK_ERR_STREAM_PREMATURE_CLOSE] = { { "Premature close" }, 0 },
    [LK_ERR_STREAM_NULL_VALUES] = { { "May not write null values to stream" }, 0 },
    [LK_ERR_STREAM_CANNOT_PIPE] = { { "Cannot pipe, not readable" }, 0 },
    [LK_ERR_STREAM_WRITE_AFTER_END] = { { "write after end" }, 0 },
    [LK_ERR_STREAM_UNSHIFT_AFTER_END_EVENT] = { { "stream.unshift() after end event" }, 0 },
    [LK_ERR_STREAM_PUSH_AFTER_EOF] = { { "stream.push() after EOF" }, 0 },
    [LK_ERR_TRAILING_JUNK_AFTER_STREAM_END] = { { "Trailing junk found after the end of the compressed stream" }, 0 },
    [LK_ERR_STREAM_UNABLE_TO_PIPE] = { { "Cannot pipe to a closed or destroyed stream" }, 0 },
    [LK_ERR_ILLEGAL_CONSTRUCTOR] = { { "Illegal constructor" }, 0 },
    [LK_ERR_DIR_CLOSED] = { { "Directory handle was closed" }, 0 },
    [LK_ERR_INSPECTOR_NOT_ACTIVE] = { { "Inspector is not active" }, 0 },
    [LK_ERR_INSPECTOR_ALREADY_CONNECTED] = { { "The inspector session is already connected" }, 0 },
    [LK_ERR_INSPECTOR_NOT_CONNECTED] = { { "Session is not connected" }, 0 },
    [LK_ERR_INSPECTOR_NOT_WORKER] = { { "Current thread is not a worker" }, 0 },
    [LK_ERR_SERVER_ALREADY_LISTEN] = { { "Listen method has been called more than once without closing." }, 0 },
    [LK_ERR_SOCKET_CLOSED] = { { "Socket is closed" }, 0 },
    [LK_ERR_SOCKET_CLOSED_BEFORE_CONNECTION] = { { "Socket closed before the connection was established" }, 0 },
    [LK_ERR_TLS_RENEGOTIATION_DISABLED] = { { "TLS session renegotiation disabled for this socket" }, 0 },
    [LK_ERR_TLS_PSK_SET_IDENTITY_HINT_FAILED] = { { "Failed to set PSK identity hint" }, 0 },
    [LK_ERR_TLS_RENEGOTIATION_UNSUPPORTED] = { { "TLS session renegotiation is unsupported by this TLS implementation" }, 0 },
    [LK_ERR_UNAVAILABLE_DURING_EXIT] = { { "Cannot call function in process exit handler" }, 0 },
    [LK_ERR_TLS_CERT_ALTNAME_FORMAT] = { { "Invalid subject alternative name string" }, 0 },
    [LK_ERR_TLS_REQUIRED_SERVER_NAME] = { { "\"servername\" is required parameter for Server.addContext" }, 0 },
    [LK_ERR_TLS_SNI_FROM_SERVER] = { { "Cannot issue SNI from a TLS server-side socket" }, 0 },
    [LK_ERR_TLS_INVALID_STATE] = { { "TLS socket connection must be securely established" }, 0 },
    [LK_ERR_INVALID_URI] = { { "URI malformed" }, 0 },
    [LK_ERR_HTTP2_PSEUDOHEADER_NOT_ALLOWED] = { { "Cannot set HTTP/2 pseudo-headers" }, 0 },
    [LK_ERR_HTTP2_INFO_STATUS_NOT_ALLOWED] = { { "Informational status codes cannot be used" }, 0 },
    [LK_ERR_HTTP2_HEADERS_SENT] = { { "Response has already been initiated." }, 0 },
    [LK_ERR_HTTP2_INVALID_STREAM] = { { "The stream has been destroyed" }, 0 },
    [LK_ERR_HTTP2_NO_SOCKET_MANIPULATION] = { { "HTTP/2 sockets should not be directly manipulated (e.g. read and written)" }, 0 },
    [LK_ERR_HTTP2_SOCKET_UNBOUND] = { { "The socket has been disconnected from the Http2Session" }, 0 },
    [LK_ERR_HTTP2_MAX_PENDING_SETTINGS_ACK] = { { "Maximum number of pending settings acknowledgements" }, 0 },
    [LK_ERR_HTTP2_INVALID_SESSION] = { { "The session has been destroyed" }, 0 },
    [LK_ERR_HTTP2_TRAILERS_ALREADY_SENT] = { { "Trailing headers have already been sent" }, 0 },
    [LK_ERR_HTTP2_TRAILERS_NOT_READY] = { { "Trailing headers cannot be sent until after the wantTrailers event is emitted" }, 0 },
    [LK_ERR_HTTP2_SEND_FILE] = { { "Directories cannot be sent" }, 0 },
    [LK_ERR_HTTP2_SEND_FILE_NOSEEK] = { { "Offset or length can only be specified for regular files" }, 0 },
    [LK_ERR_HTTP2_PUSH_DISABLED] = { { "HTTP/2 client has disabled push streams" }, 0 },
    [LK_ERR_HTTP2_HEADERS_AFTER_RESPOND] = { { "Cannot specify additional headers after response initiated" }, 0 },
    [LK_ERR_HTTP2_STATUS_101] = { { "HTTP status code 101 (Switching Protocols) is forbidden in HTTP/2" }, 0 },
    [LK_ERR_HTTP2_ALTSVC_INVALID_ORIGIN] = { { "HTTP/2 ALTSVC frames require a valid origin" }, 0 },
    [LK_ERR_HTTP2_INVALID_ORIGIN] = { { "HTTP/2 ORIGIN frames require a valid origin" }, 0 },
    [LK_ERR_HTTP2_ALTSVC_LENGTH] = { { "HTTP/2 ALTSVC frames are limited to 16382 bytes" }, 0 },
    [LK_ERR_HTTP2_PING_LENGTH] = { { "HTTP2 ping payload must be 8 bytes" }, 0 },
    [LK_ERR_HTTP2_OUT_OF_STREAMS] = { { "No stream ID is available because maximum stream ID has been reached" }, 0 },
    [LK_ERR_HTTP2_GOAWAY_SESSION] = { { "New streams cannot be created after receiving a GOAWAY" }, 0 },
    [LK_ERR_HTTP_BODY_NOT_ALLOWED] = { { "Adding content for this request method or response status is not allowed." }, 0 },
    [LK_ERR_HTTP_TRAILER_INVALID] = { { "Trailers are invalid with this transfer encoding" }, 0 },
    [LK_ERR_HTTP_SOCKET_ASSIGNED] = { { "ServerResponse has an already assigned socket" }, 0 },
    [LK_ERR_HTTP_SOCKET_ENCODING] = { { "Changing the socket encoding is not allowed per RFC7230 Section 3." }, 0 },
    [LK_ERR_STREAM_RELEASE_LOCK] = { { "Stream reader cancelled via releaseLock()" }, 0 },
    [LK_ERR_SOCKET_CONNECTION_TIMEOUT] = { { "Socket connection timeout" }, 0 },
    [LK_ERR_TLS_HANDSHAKE_TIMEOUT] = { { "TLS handshake timeout" }, 0 },
    [LK_ERR_VM_MODULE_ALREADY_LINKED] = { { "Module has already been linked" }, 0 },
    [LK_ERR_VM_MODULE_CANNOT_CREATE_CACHED_DATA] = { { "Cached data cannot be created for a module which has been evaluated" }, 0 },
    [LK_ERR_VM_MODULE_NOT_MODULE] = { { "Provided module is not an instance of Module" }, 0 },
    [LK_ERR_VM_MODULE_DIFFERENT_CONTEXT] = { { "Linked modules must use the same context" }, 0 },
    [LK_ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING] = { { "A dynamic import callback was not specified." }, 0 },
    [LK_ERR_TLS_ALPN_CALLBACK_WITH_PROTOCOLS] = { { "The ALPNCallback and ALPNProtocols TLS options are mutually exclusive" }, 0 },
    [LK_ERR_HTTP2_TOO_MANY_CUSTOM_SETTINGS] = { { "Number of custom settings exceeds MAX_ADDITIONAL_SETTINGS" }, 0 },
    [LK_ERR_HTTP2_CONNECT_AUTHORITY] = { { ":authority header is required for CONNECT requests" }, 0 },
    [LK_ERR_HTTP2_CONNECT_SCHEME] = { { "The :scheme header is forbidden for CONNECT requests" }, 0 },
    [LK_ERR_HTTP2_CONNECT_PATH] = { { "The :path header is forbidden for CONNECT requests" }, 0 },
    [LK_ERR_HTTP2_TOO_MANY_INVALID_FRAMES] = { { "Too many invalid HTTP/2 frames" }, 0 },
    [LK_ERR_HTTP2_PING_CANCEL] = { { "HTTP2 ping cancelled" }, 0 },
    [LK_ERR_STREAM_DESTROYED] = { { "Cannot call ", " after a stream was destroyed" }, 1 },
    [LK_ERR_METHOD_NOT_IMPLEMENTED] = { { "The ", " method is not implemented" }, 1 },
    [LK_ERR_STREAM_ALREADY_FINISHED] = { { "Cannot call ", " after a stream was finished" }, 1 },
    [LK_ERR_INVALID_STATE] = { { "Invalid state: ", "" }, 1 },
    [LK_ERR_INVALID_STATE_TypeError] = { { "Invalid state: ", "" }, 1 },
    [LK_ERR_INVALID_STATE_RangeError] = { { "Invalid state: ", "" }, 1 },
    [LK_ERR_INVALID_PROTOCOL] = { { "Protocol \"", "\" not supported. Expected \"", "\"" }, 2 },
    [LK_ERR_INVALID_URL_SCHEME] = { { "The URL must be of scheme ", "" }, 1 },
    [LK_ERR_BROTLI_INVALID_PARAM] = { { "", " is not a valid Brotli parameter" }, 1 },
    [LK_ERR_BUFFER_TOO_LARGE] = { { "Cannot create a Buffer larger than ", " bytes" }, 1 },
    [LK_ERR_INVALID_THIS] = { { "Value of \"this\" must be of type ", "" }, 1 },
    [LK_ERR_TLS_INVALID_PROTOCOL_VERSION] = { { "", " is not a valid ", " TLS protocol version" }, 2 },
    [LK_ERR_TLS_PROTOCOL_VERSION_CONFLICT] = { { "TLS protocol version ", " conflicts with secureProtocol ", "" }, 2 },
    [LK_ERR_USE_AFTER_CLOSE] = { { "", " was closed" }, 1 },
    [LK_ERR_INVALID_HTTP_TOKEN] = { { "", " must be a valid HTTP token [\"", "\"]" }, 2 },
    [LK_ERR_HTTP2_INVALID_HEADER_VALUE] = { { "Invalid value \"", "\" for header \"", "\"" }, 2 },
    [LK_ERR_HTTP2_STATUS_INVALID] = { { "Invalid status code: ", "" }, 1 },
    [LK_ERR_HTTP2_INVALID_PSEUDOHEADER] = { { "\"", "\" is an invalid pseudoheader or is used incorrectly" }, 1 },
    [LK_ERR_HTTP2_STREAM_ERROR] = { { "Stream closed with error code ", "" }, 1 },
    [LK_ERR_HTTP2_SESSION_ERROR] = { { "Session closed with error code ", "" }, 1 },
    [LK_ERR_HTTP2_TOO_MANY_ORIGINS] = { { "The server sent more ORIGIN frames than the allowed number of ", "" }, 1 },
    [LK_ERR_HTTP2_PAYLOAD_FORBIDDEN] = { { "Responses with ", " status must not have a payload" }, 1 },
    [LK_ERR_HTTP2_INVALID_INFO_STATUS] = { { "Invalid informational status code: ", "" }, 1 },
    [LK_ERR_HTTP2_UNSUPPORTED_PROTOCOL] = { { "protocol \"", "\" is unsupported." }, 1 },
    [LK_ERR_HTTP_INVALID_HEADER_VALUE] = { { "Invalid value \"", "\" for header \"", "\"" }, 2 },
    [LK_ERR_HTTP_HEADERS_SENT] = { { "Cannot ", " headers after they are sent to the client" }, 1 },
    [LK_ERR_UNESCAPED_CHARACTERS] = { { "", " contains unescaped characters" }, 1 },
    [LK_ERR_HTTP_INVALID_STATUS_CODE] = { { "Invalid status code: ", "" }, 1 },
    [LK_ERR_HTTP_CONTENT_LENGTH_MISMATCH] = { { "Response body's content-length of ", " byte(s) does not match the content-length of ", " byte(s) set in header" }, 2 },
    [LK_ERR_CRYPTO_INVALID_KEY_OBJECT_TYPE] = { { "Invalid key object type ", ", expected ", "." }, 2 },
    [LK_ERR_CRYPTO_INCOMPATIBLE_KEY] = { { "Incompatible ", ": ", "" }, 2 },
    [LK_ERR_CHILD_PROCESS_IPC_REQUIRED] = { { "Forked processes must have an IPC channel, missing value 'ipc' in ", "" }, 1 },
    [LK_ERR_INVALID_ASYNC_ID] = { { "Invalid ", " value: ", "" }, 2 },
    [LK_ERR_ASYNC_TYPE] = { { "Invalid name for async \"type\": ", "" }, 1 },
    [LK_ERR_ASYNC_CALLBACK] = { { "", " must be a function" }, 1 },
    [LK_ERR_AMBIGUOUS_ARGUMENT] = { { "The \"", "\" argument is ambiguous. ", "" }, 2 },
    [LK_ERR_INVALID_FD_TYPE] = { { "Unsupported fd type: ", "" }, 1 },
    [LK_ERR_CHILD_PROCESS_STDIO_MAXBUFFER] = { { "", " maxBuffer length exceeded" }, 1 },
    [LK_ERR_IP_BLOCKED] = { { "IP(", ") is blocked by net.BlockList" }, 1 },
    [LK_ERR_VM_MODULE_STATUS] = { { "Module status ", "" }, 1 },
    [LK_ERR_ZSTD_INVALID_PARAM] = { { "", " is not a valid zstd parameter" }, 1 },
    [LK_ERR_INSPECTOR_COMMAND] = { { "Inspector error ", "" }, 1 },
    [LK_ERR_ZIP_ARCHIVE_TOO_LARGE] = { { "ZIP archive structure exceeds the allowed size: ", "" }, 1 },
    [LK_ERR_ZIP_ENTRY_NOT_FOUND] = { { "no such entry ", " in the archive" }, 1 },
    [LK_ERR_ZIP_ENTRY_TOO_LARGE] = { { "ZIP entry exceeds the allowed size: ", "" }, 1 },
    [LK_ERR_ZIP_INVALID_ARCHIVE] = { { "invalid ZIP archive: ", "" }, 1 },
    [LK_ERR_ZIP_NOT_WRITABLE] = { { "this archive was not opened for writing" }, 0 },
    [LK_ERR_ZIP_UNSUPPORTED_FEATURE] = { { "unsupported ZIP feature: ", "" }, 1 },
    [LK_ERR_STREAM_ITER_MISSING_FLAG] = { { "The stream/iter API requires the --experimental-stream-iter flag" }, 0 },
};

/// Writes the message of `code` from the arguments of `$makeErrorWithCode`. False if an argument throws.
static bool error_write_message(StringBuffer *text, JSContext *ctx, LkErrorCode code, const LkCallFrame *frame)
{
    LkValue first = error_argument(frame, 1);
    LkValue second = error_argument(frame, 2);
    LkValue third = error_argument(frame, 3);
    const ErrorMessageForm *form = &error_message_forms[code];
    if (form->pieces[0]) {
        if (*form->pieces[0])
            string_buffer_puts8(text, form->pieces[0]);
        for (uint32_t i = 0; i < form->arguments; i++)
            if (!error_append_between(text, "", error_argument(frame, i + 1), form->pieces[i + 1]))
                return false;
        return true;
    }
    switch (code) {
    case LK_ERR_INVALID_ARG_TYPE:
        return error_write_invalid_type(text, ctx, frame);
    case LK_ERR_INVALID_ARG_VALUE:
    case LK_ERR_INVALID_ARG_VALUE_RangeError:
        return error_write_invalid_value(text, ctx, frame);
    case LK_ERR_MISSING_ARGS:
        return error_write_missing_arguments(text, ctx, frame);
    case LK_ERR_INVALID_MIME_SYNTAX: {
        int32_t position;
        if (!error_append_between(text, "The MIME syntax for a ", first, " in \"") || !error_append_between(text, "", second, "\" is invalid")
            || JS_ToInt32(ctx, &position, lk_decode(third)) < 0)
            return false;
        if (position != -1) {
            string_buffer_puts8(text, " at ");
            error_append_number(text, position);
        }
        return true;
    }
    case LK_ERR_INVALID_ADDRESS_FAMILY:
        return error_append_between(text, "Invalid address family: ", first, " ") && error_append_between(text, "", second, ":") && error_append_value(text, third);
    case LK_ERR_OPERATION_FAILED:
        string_buffer_puts8(text, "Operation failed: ");
        return error_append_inspected(text, first, false);
    case LK_ERR_UNKNOWN_ENCODING:
        string_buffer_puts8(text, "Unknown encoding: ");
        return error_append_inspected(text, first, false);
    case LK_ERR_INVALID_RETURN_VALUE:
        if (!error_append_between(text, "Expected ", first, " to be returned from the \"") || !error_append_between(text, "", second, "\" function but got ")
            || !error_append_type(text, third))
            return false;
        string_buffer_putc8(text, '.');
        return true;
    case LK_ERR_OUT_OF_RANGE:
        return error_append_between(text, "The value of \"", first, "\" is out of range. It must be ") && error_append_between(text, "", second, ". Received ")
            && error_append_out_of_range(text, third);
    case LK_ERR_UNHANDLED_ERROR:
        if (first == LK_UNDEFINED) {
            string_buffer_puts8(text, "Unhandled error.");
            return true;
        }
        return error_append_between(text, "Unhandled error. (", first, ")");
    case LK_ERR_BUFFER_OUT_OF_BOUNDS:
        if (first == LK_UNDEFINED) {
            string_buffer_puts8(text, "Attempt to access memory outside buffer bounds");
            return true;
        }
        return error_append_between(text, "\"", first, "\" is outside of buffer bounds");
    case LK_ERR_TLS_CERT_ALTNAME_INVALID:
        return error_append_between(text, "Hostname/IP does not match certificate's altnames: ", first, "");
    case LK_ERR_INVALID_URL:
        string_buffer_puts8(text, "Invalid URL");
        return true;
    case LK_ERR_INVALID_CHAR:
        return error_append_between(text, "Invalid character in ", first, "") && (second == LK_UNDEFINED || error_append_between(text, " [\"", second, "\"]"));
    case LK_ERR_SSL_NO_CIPHER_MATCH:
        string_buffer_puts8(text, "No cipher match");
        return true;
    case LK_ERR_INSPECTOR_ALREADY_ACTIVATED:
        if (JS_IsString(lk_decode(first)))
            return error_append_value(text, first);
        string_buffer_puts8(text, "Inspector is already activated. Close it with inspector.close() before activating it again.");
        return true;
    default:
        return error_append_value(text, first);
    }
}

typedef struct ErrorDetail {
    const char *name;
    LkValue value;
} ErrorDetail;

static bool error_put_details(JSContext *ctx, JSValueConst error, const ErrorDetail *details, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (details[i].value != LK_EMPTY && !error_put(ctx, error, details[i].name, lk_dup(details[i].value), JS_PROP_C_W_E))
            return false;
    return true;
}

static bool error_add_details(JSContext *ctx, JSValueConst error, LkErrorCode code, const LkCallFrame *frame)
{
    LkValue first = error_argument(frame, 1);
    LkValue second = error_argument(frame, 2);
    LkValue third = error_argument(frame, 3);
    switch (code) {
    case LK_ERR_INVALID_ADDRESS_FAMILY:
        return error_put_details(ctx, error, (ErrorDetail[]){ { "host", second }, { "port", third } }, 2);
    case LK_ERR_TLS_CERT_ALTNAME_INVALID:
        return error_put_details(ctx, error, (ErrorDetail[]){ { "reason", first }, { "host", second }, { "cert", third } }, 3);
    case LK_ERR_INVALID_URL: {
        bool has_base = second != LK_UNDEFINED && second != LK_NULL;
        return error_put_details(ctx, error, (ErrorDetail[]){ { "input", first }, { "base", has_base ? second : LK_EMPTY } }, 2);
    }
    case LK_ERR_VM_MODULE_LINK_FAILURE:
        return error_put_details(ctx, error, (ErrorDetail[]){ { "cause", second } }, 1);
    case LK_ERR_SSL_NO_CIPHER_MATCH:
        return error_put(ctx, error, "reason", JS_NewString(ctx, "no cipher match"), JS_PROP_C_W_E)
            && error_put(ctx, error, "library", JS_NewString(ctx, "SSL routines"), JS_PROP_C_W_E);
    default:
        return true;
    }
}

LkValue jsFunctionMakeErrorWithCode(JSContext *ctx, LkCallFrame *frame)
{
    if (!frame->argc) {
        JS_ThrowTypeError(ctx, "requires 1 arguments");
        return LK_EMPTY;
    }
    int32_t code;
    if (JS_ToInt32(ctx, &code, lk_decode(frame->argv[0])) < 0)
        return LK_EMPTY;
    if (code < 0 || code >= LK_ERROR_CODE_COUNT) {
        JS_ThrowTypeError(ctx, "Invalid error code. Use $ERR_* constants");
        return LK_EMPTY;
    }
    if (code == LK_ERR_UNHANDLED_ERROR && error_exception_of(error_argument(frame, 1)))
        return lk_exception_value(frame->argv[1]);
    StringBuffer text;
    string_buffer_init(ctx, &text, 64);
    if (!error_write_message(&text, ctx, code, frame)) {
        string_buffer_free(&text);
        return LK_EMPTY;
    }
    JSValue error = error_coded(ctx, code, string_buffer_end(&text));
    if (JS_IsException(error))
        return LK_EMPTY;
    if (!error_add_details(ctx, error, code, frame)) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    if (code == LK_ERR_INVALID_MIME_SYNTAX) {
        JS_Throw(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, error);
}

/// Node's ERR_INVALID_ARG_TYPE: `expected` is a type as Node names it.
void Bun__throwInvalidArgType(JSContext *ctx, LkValue value, const char *name, const char *expected)
{
    LkValue arguments[] = { LK_UNDEFINED, lk_own(ctx, JS_NewString(ctx, name)), lk_own(ctx, JS_NewString(ctx, expected)), value };
    LkCallFrame call = { .ctx = ctx, .argc = 4, .argv = arguments };
    StringBuffer text;
    string_buffer_init(ctx, &text, 64);
    if (!error_write_invalid_type(&text, ctx, &call)) {
        string_buffer_free(&text);
        return;
    }
    JSValue error = error_coded(ctx, LK_ERR_INVALID_ARG_TYPE, string_buffer_end(&text));
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
}

LkValue jsFunctionMakeAbortError(JSContext *ctx, LkCallFrame *frame)
{
    LkValue options = error_argument(frame, 1);
    if (lk_is_heap(options) && !JS_IsObject(lk_decode(options))) {
        Bun__throwInvalidArgType(ctx, options, "options", "object");
        return LK_EMPTY;
    }
    return lk_own(ctx, error_abort(ctx, lk_decode(error_argument(frame, 0)), lk_decode(options)));
}

/// The value of a property without running a getter or a trap, owned. Undefined for null too, as nothing in an error needs the difference.
static JSValue error_peek_property(JSContext *ctx, JSValueConst object, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    JSValue value = JS_UNDEFINED;
    if (atom == JS_ATOM_NULL) {
        error_drop_pending(ctx);
        return value;
    }
    for (JSObject *owner = JS_VALUE_GET_OBJ(object); owner && js_class_of(owner) != JS_CLASS_PROXY; owner = js_proto_of(owner)) {
        JSPlace place;
        if (!js_find_own(ctx, owner, atom, &place))
            continue;
        int kind = place.attributes & JS_PROP_TMASK;
        if (kind == JS_PROP_NORMAL)
            value = js_dup(js_place_get(owner, place));
        else if (kind == JS_PROP_AUTOINIT)
            value = JS_GetProperty(ctx, object, atom);
        break;
    }
    JS_FreeAtom(ctx, atom);
    if (JS_IsException(value))
        error_clear_unless_termination(ctx);
    return JS_IsException(value) || JS_IsNull(value) ? JS_UNDEFINED : value;
}

/// The value of a property as a program reads it. Uninitialized if there is none, or if reading it throws.
static JSValue error_read_property(JSContext *ctx, JSValueConst object, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    int has = atom == JS_ATOM_NULL ? -1 : JS_HasProperty(ctx, object, atom);
    JSValue value = has > 0 ? JS_GetProperty(ctx, object, atom) : JS_UNINITIALIZED;
    JS_FreeAtom(ctx, atom);
    if (has >= 0 && !JS_IsException(value))
        return value;
    error_clear_unless_termination(ctx);
    return JS_UNINITIALIZED;
}

static void error_zig_frame_fill(JSContext *ctx, const ErrorTrace *trace, uint32_t index, ErrorZigFrame *to)
{
    const ErrorFrame *frame = &trace->frames[index];
    int line, column;
    error_shown_position_of(ctx, frame, &line, &column);
    JSValue file = error_file_of(ctx, frame);
    JSValue name = error_name_of(ctx, frame);
    error_replace_bun_string(&to->source_url, error_text_for_rust(ctx, file));
    if (!JS_IsUndefined(name))
        error_replace_bun_string(&to->function_name, error_text_for_rust(ctx, name));
    JS_FreeValue(ctx, file);
    JS_FreeValue(ctx, name);
    to->position = (ErrorZigPosition){ line - 1, column - 1, -1 };
    to->code_type = frame->code_type;
    to->is_async = frame->is_async;
    to->index = index;
}

static void error_zig_trace_fill(JSContext *ctx, const ErrorTrace *trace, ErrorZigTrace *to)
{
    uint8_t length = 0;
    for (uint32_t i = 0; i < trace->count && length < to->frames_capacity; i++)
        if (trace->frames[i].has_position)
            error_zig_frame_fill(ctx, trace, i, &to->frames[length++]);
    to->frames_length = length;
}

void JSC__Exception__getStackTrace(LkValue exception, JSContext *ctx, ErrorZigTrace *to)
{
    LkInstance *cell = error_exception_of(exception);
    if (!cell)
        return;
    ErrorTrace *trace = error_trace_of(ctx->rt, WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE)));
    JSObject *error = error_object(WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_VALUE)));
    if (!trace && error)
        trace = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(error, object_data)));
    if (trace)
        error_zig_trace_fill(ctx, trace, to);
}

typedef struct ErrorTextFrame {
    size_t name_start, name_end;
    size_t file_start, file_end;
    int line;
    int column;
    uint8_t code_type;
    bool is_async;
} ErrorTextFrame;

static bool error_is_digit(uint32_t unit)
{
    return unit >= '0' && unit <= '9';
}

static bool error_ends_with_position(const LkStringView *text, size_t from, size_t to)
{
    size_t end = to;
    for (int i = 0; i < 2; i++) {
        size_t start = end;
        while (start > from && error_is_digit(error_unit_at(text, start - 1)))
            start--;
        if (start == end || start < from + 2 || error_unit_at(text, start - 1) != ':')
            return false;
        end = start - 1;
    }
    return true;
}

static bool error_parse_number(const LkStringView *text, size_t from, size_t to, int *number)
{
    uint64_t value = 0;
    size_t i = from;
    for (; i < to && error_is_digit(error_unit_at(text, i)); i++) {
        value = value * 10 + error_unit_at(text, i) - '0';
        if (value > INT32_MAX)
            return false;
    }
    if (i == from)
        return false;
    *number = value;
    return true;
}

static void error_parse_location(const LkStringView *text, size_t from, size_t to, ErrorTextFrame *frame)
{
    size_t last = SIZE_MAX, before_last = SIZE_MAX;
    for (size_t i = from; i < to; i++) {
        if (error_unit_at(text, i) != ':')
            continue;
        before_last = last;
        last = i;
    }
    int number;
    frame->file_start = from;
    frame->file_end = to;
    if (last == SIZE_MAX || !error_parse_number(text, last + 1, to, &number)) {
        if (before_last != SIZE_MAX && error_parse_number(text, before_last + 1, last, &frame->line))
            frame->file_end = before_last;
        return;
    }
    frame->file_end = last;
    frame->line = number;
    if (before_last == SIZE_MAX || !error_parse_number(text, before_last + 1, last, &frame->line))
        return;
    frame->file_end = before_last;
    frame->column = number;
}

/// Reads the next "    at name (file:line:column)" of a stack's text.
static bool error_parse_frame(const LkStringView *text, size_t *offset, ErrorTextFrame *frame)
{
    size_t start = error_find(text, "\n    at ", *offset, text->length);
    if (start == SIZE_MAX)
        return false;
    start += 8;
    size_t end = error_find(text, "\n", start, text->length);
    if (end == SIZE_MAX)
        end = text->length;
    *offset = end;
    if (start >= end)
        return false;
    *frame = (ErrorTextFrame){ .line = 1, .column = 1 };
    size_t opening = error_unit_at(text, end - 1) == ')' ? error_find(text, " (", start, end) : SIZE_MAX;
    if (opening == SIZE_MAX) {
        frame->code_type = ERROR_CODE_GLOBAL;
        if (error_is_text(text, start, end, "unknown")) {
            frame->code_type = ERROR_CODE_NONE;
            frame->file_start = start;
            frame->file_end = end;
            return true;
        }
        if (!error_ends_with_position(text, start, end)) {
            *offset = text->length;
            return false;
        }
        if (error_starts_with(text, start, end, "async ")) {
            frame->is_async = true;
            start += 6;
        }
        error_parse_location(text, start, end, frame);
        return true;
    }
    error_parse_location(text, opening + 2, end - 1, frame);
    frame->code_type = error_is_text(text, start, opening, "global code") ? ERROR_CODE_GLOBAL : ERROR_CODE_FUNCTION;
    if (error_starts_with(text, start, opening, "async ")) {
        frame->is_async = true;
        start += 6;
    }
    if (error_starts_with(text, start, opening, "new ")) {
        frame->code_type = ERROR_CODE_CONSTRUCTOR;
        start += 4;
    }
    if (frame->code_type == ERROR_CODE_GLOBAL || error_is_text(text, start, opening, "<anonymous>"))
        start = opening;
    frame->name_start = start;
    frame->name_end = opening;
    return true;
}

static BunString error_cut(const LkStringView *text, size_t from, size_t to)
{
    if (from >= to)
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    const char *characters = text->characters;
    LkStringImpl *impl = lk_impl_create(characters + (text->is_16_bit ? from * 2 : from), to - from, text->is_16_bit);
    if (!impl)
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

static void error_zig_trace_parse(const LkStringView *text, ErrorZigTrace *to)
{
    ErrorTextFrame frame;
    size_t offset = 0;
    to->frames_length = 0;
    while (to->frames_length < to->frames_capacity && error_parse_frame(text, &offset, &frame)) {
        ErrorZigFrame *current = &to->frames[to->frames_length++];
        error_drop_bun_string(&current->function_name);
        error_drop_bun_string(&current->source_url);
        *current = (ErrorZigFrame){
            .function_name = error_cut(text, frame.name_start, frame.name_end),
            .source_url = error_cut(text, frame.file_start, frame.file_end),
            .position = { frame.line - 1, frame.column - 1, 0 },
            .code_type = frame.code_type,
            .is_async = frame.is_async,
            .remapped = true,
            .index = -1,
        };
    }
}

static uint32_t error_next_position(const ErrorTrace *trace, uint32_t i)
{
    while (i < trace->count && !trace->frames[i].has_position)
        i++;
    return i;
}

static bool error_is_same_position(const ErrorFrame *a, const ErrorFrame *b)
{
    return a->pc == b->pc;
}

static bool error_is_same_code(const ErrorFrame *a, const ErrorFrame *b)
{
    return error_code_of(WriteBarrier_get(&a->function)) == error_code_of(WriteBarrier_get(&b->function));
}

/// Whether the frames of a throw go on as those of the error do. The one on top may be somewhere else in its function.
static bool error_is_thrown_where_made(const ErrorTrace *thrown, uint32_t from, const ErrorTrace *made, uint32_t made_from, bool compares_top)
{
    uint32_t i = error_next_position(thrown, from);
    uint32_t j = error_next_position(made, made_from);
    for (bool is_top = true; j < made->count; is_top = false) {
        if (i >= thrown->count || !error_is_same_code(&thrown->frames[i], &made->frames[j]))
            return false;
        if ((!is_top || compares_top) && !error_is_same_position(&thrown->frames[i], &made->frames[j]))
            return false;
        i = error_next_position(thrown, i + 1);
        j = error_next_position(made, j + 1);
    }
    return true;
}

/// Whether one stack is what is left of the other where the functions on top are taken away.
static bool error_is_same_further_up(const ErrorTrace *thrown, const ErrorTrace *made)
{
    uint32_t top = error_next_position(made, 0);
    for (uint32_t i = error_next_position(made, top + 1); i < made->count; i = error_next_position(made, i + 1))
        if (error_is_thrown_where_made(thrown, 0, made, i, false))
            return true;
    if (top >= made->count)
        return false;
    for (uint32_t i = error_next_position(thrown, 0); i < thrown->count; i = error_next_position(thrown, i + 1))
        if (error_is_thrown_where_made(thrown, i, made, 0, true))
            return true;
    return false;
}

static bool error_is_top_in_text(JSContext *ctx, const ErrorTrace *thrown, uint32_t top, const LkStringView *text)
{
    ErrorTextFrame first;
    size_t offset = 0;
    if (!error_parse_frame(text, &offset, &first))
        return false;
    ErrorSites *sites = error_sites_create(ctx, thrown, error_position_of);
    if (!sites) {
        error_drop_pending(ctx);
        return false;
    }
    const ErrorSite *site = &sites->frames[top];
    LkStringView name = error_literal("");
    LkStringView file = error_literal("");
    if (error_has_text(site->name))
        lk_view(ctx, site->name, &name);
    lk_view(ctx, site->url, &file);
    bool is_same = name.length == first.name_end - first.name_start && file.length == first.file_end - first.file_start;
    for (size_t i = 0; is_same && i < name.length; i++)
        is_same = error_unit_at(&name, i) == error_unit_at(text, first.name_start + i);
    for (size_t i = 0; is_same && i < file.length; i++)
        is_same = error_unit_at(&file, i) == error_unit_at(text, first.file_start + i);
    error_sites_free(ctx, sites);
    return is_same;
}

/// The frames to print for an exception that nothing caught. An error that is thrown again where it was not made keeps its own:
/// null then stands for the text of its `stack`.
static const ErrorTrace *error_frames_to_print(JSContext *ctx, JSValueConst error, const ErrorTrace *thrown)
{
    const ErrorTrace *made = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(error), object_data)));
    if (made && made->count)
        return error_is_thrown_where_made(thrown, 0, made, 0, false) ? thrown : made;
    uint32_t top = error_next_position(thrown, 0);
    if (top >= thrown->count)
        return thrown;
    JSValue stack = error_peek_property(ctx, error, "stack");
    LkStringView text;
    const ErrorTrace *frames = thrown;
    if (JS_IsString(stack) && lk_view(ctx, stack, &text) && !error_is_top_in_text(ctx, thrown, top, &text))
        frames = NULL;
    JS_FreeValue(ctx, stack);
    return frames;
}

static bool error_is_builtin_file(const BunString *file)
{
    if (file->tag == LK_BUN_STRING_EMPTY)
        return true;
    LkStringView view = { file->impl.wtf->characters, file->impl.wtf->length, !(atomic_load(&file->impl.wtf->hash_and_flags) & LK_IMPL_8_BIT) };
    return error_starts_with(&view, 0, view.length, "node:") || error_starts_with(&view, 0, view.length, "internal:") || error_starts_with(&view, 0, view.length, "bun:")
        || (view.length == 6 && error_starts_with(&view, 0, view.length, "native"));
}

/// An error that a program keeps, and throws somewhere else, is printed with the frames of that throw as well.
static void error_append_throw(JSContext *ctx, const ErrorTrace *thrown, ErrorZigTrace *to)
{
    for (uint32_t i = 0; i < thrown->count && to->frames_length < to->frames_capacity; i++) {
        if (!thrown->frames[i].has_position)
            continue;
        ErrorZigFrame *frame = &to->frames[to->frames_length];
        error_zig_frame_fill(ctx, thrown, i, frame);
        if (error_is_builtin_file(&frame->source_url)) {
            error_drop_bun_string(&frame->source_url);
            error_drop_bun_string(&frame->function_name);
            *frame = error_zig_frame_empty();
            continue;
        }
        frame->is_of_throw = true;
        frame->index = -1;
        to->frames_length++;
    }
}

static void error_fill_text(JSContext *ctx, BunString *to, JSValue value)
{
    if (JS_IsException(value)) {
        error_clear_unless_termination(ctx);
        return;
    }
    error_replace_bun_string(to, error_text_for_rust(ctx, value));
    JS_FreeValue(ctx, value);
}

/// A position that a program wrote counts from 1. -1 stands for none.
static int32_t error_zero_based(int32_t number)
{
    return number > 0 ? number - 1 : -1;
}

static bool error_fill_number(JSContext *ctx, JSValueConst value, int32_t *to)
{
    return JS_IsNumber(value) && JS_ToInt32(ctx, to, value) == 0;
}

static void error_fill_system_parts(JSContext *ctx, JSValueConst error, ErrorZigException *to)
{
    JSValue syscall = error_peek_property(ctx, error, "syscall");
    if (JS_IsString(syscall))
        error_replace_bun_string(&to->syscall, error_text_for_rust(ctx, syscall));
    JS_FreeValue(ctx, syscall);
    JSValue code = error_peek_property(ctx, error, "code");
    if (JS_IsString(code) || JS_IsNumber(code))
        error_replace_bun_string(&to->system_code, error_text_for_rust(ctx, code));
    JS_FreeValue(ctx, code);
    JSValue path = error_peek_property(ctx, error, "path");
    if (JS_IsString(path))
        error_replace_bun_string(&to->path, error_text_for_rust(ctx, path));
    JS_FreeValue(ctx, path);
    JSValue fd = error_peek_property(ctx, error, "fd");
    error_fill_number(ctx, fd, &to->fd);
    JS_FreeValue(ctx, fd);
    JSValue number = error_peek_property(ctx, error, "errno");
    error_fill_number(ctx, number, &to->errno_);
    JS_FreeValue(ctx, number);
}

/// The position that a build error or a parse error carries in its own properties.
static void error_fill_own_position(JSContext *ctx, JSValueConst error, ErrorZigException *to)
{
    ErrorZigFrame *frame = &to->stack.frames[0];
    int32_t number;
    JSValue file = error_peek_property(ctx, error, "sourceURL");
    if (JS_IsUndefined(file) || !to->stack.frames_capacity) {
        JS_FreeValue(ctx, file);
        return;
    }
    if (JS_IsString(file)) {
        error_replace_bun_string(&frame->source_url, error_text_for_rust(ctx, file));
        JSValue column = error_peek_property(ctx, error, "column");
        if (error_fill_number(ctx, column, &number))
            frame->position.column = error_zero_based(number);
        JS_FreeValue(ctx, column);
        JSValue line = error_peek_property(ctx, error, "line");
        if (error_fill_number(ctx, line, &number)) {
            frame->position.line = error_zero_based(number);
            JSValue text = error_peek_property(ctx, error, "lineText");
            if (JS_IsString(text)) {
                error_replace_bun_string(&to->stack.source_lines[0], error_text_for_rust(ctx, text));
                to->stack.source_line_numbers[0] = error_zero_based(number);
                to->stack.source_lines_length = 1;
                to->remapped = true;
            }
            JS_FreeValue(ctx, text);
        }
        JS_FreeValue(ctx, line);
    }
    JS_FreeValue(ctx, file);
    to->stack.frames_length = 1;
    JSAtom original = JS_NewAtom(ctx, "originalLine");
    for (JSObject *owner = JS_VALUE_GET_OBJ(error); owner && !frame->remapped; owner = js_proto_of(owner))
        frame->remapped = error_has_own(owner, original);
    JS_FreeAtom(ctx, original);
}

static void error_fill_from_error(JSContext *ctx, JSValueConst error, ErrorZigException *to, const ErrorTrace *without_text, bool has_frames)
{
    JSObject *object = JS_VALUE_GET_OBJ(error);
    const ErrorTrace *made = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data)));
    bool needs_text = !has_frames;
    if (needs_text && made && made->count) {
        to->stack.frames_source = ERROR_FRAMES_OF_ERROR;
        error_zig_trace_fill(ctx, made, &to->stack);
        needs_text = false;
    }
    to->type = error_type_of(ctx->rt, object);
    bool is_syntax_error = to->type == ERROR_TYPE_SYNTAX;
    JSValue message = is_syntax_error ? JS_UNINITIALIZED : error_read_property(ctx, error, "message");
    error_fill_text(ctx, &to->message, JS_IsUninitialized(message) ? error_plain_message(ctx, object) : message);
    error_fill_text(ctx, &to->name, error_plain_name(ctx, object));
    if (!is_syntax_error)
        error_fill_system_parts(ctx, error, to);
    if (needs_text) {
        JSValue stack = error_read_property(ctx, error, "stack");
        LkStringView text;
        if (error_same_value(stack, error)) {
            JS_FreeValue(ctx, stack);
            return;
        }
        if (JS_IsString(stack) && lk_view(ctx, stack, &text) && text.length) {
            error_zig_trace_parse(&text, &to->stack);
            if (to->stack.frames_length) {
                needs_text = false;
                to->remapped = true;
            }
        }
        JS_FreeValue(ctx, stack);
    }
    if (!to->stack.frames_length && without_text) {
        to->stack.frames_source = ERROR_FRAMES_OF_THROW;
        error_zig_trace_fill(ctx, without_text, &to->stack);
    }
    if (!to->stack.frames_length && needs_text)
        error_fill_own_position(ctx, error, to);
}

static void error_fill_from_object(JSContext *ctx, JSValueConst object, ErrorZigException *to)
{
    static const struct { const char *name; uint8_t type; } error_types[] = {
        { "Error", 0 }, { "EvalError", 1 }, { "RangeError", 2 }, { "ReferenceError", 3 },
        { "SyntaxError", 4 }, { "TypeError", 5 }, { "URIError", 6 }, { "AggregateError", 7 },
    };
    LkStringView view;
    JSValue name = error_read_property(ctx, object, "name");
    if (JS_IsString(name) && lk_view(ctx, name, &view)) {
        error_replace_bun_string(&to->name, error_text_for_rust(ctx, name));
        for (size_t i = 0; i < countof(error_types); i++)
            if (error_is_text(&view, 0, view.length, error_types[i].name))
                to->type = error_types[i].type;
    }
    JS_FreeValue(ctx, name);
    JSValue message = error_read_property(ctx, object, "message");
    if (JS_IsString(message))
        error_replace_bun_string(&to->message, error_text_for_rust(ctx, message));
    JS_FreeValue(ctx, message);
    if (to->stack.frames_length || !to->stack.frames_capacity)
        return;
    ErrorZigFrame *frame = &to->stack.frames[0];
    JSValue file = error_read_property(ctx, object, "sourceURL");
    if (JS_IsString(file)) {
        error_replace_bun_string(&frame->source_url, error_text_for_rust(ctx, file));
        to->stack.frames_length = 1;
    }
    JS_FreeValue(ctx, file);
    JSValue line = error_read_property(ctx, object, "line");
    int32_t number;
    if (error_fill_number(ctx, line, &number)) {
        JSValue original = error_read_property(ctx, object, "originalLine");
        error_fill_number(ctx, original, &number);
        JS_FreeValue(ctx, original);
        frame->position.line = error_zero_based(number);
        to->stack.frames_length = 1;
    }
    JS_FreeValue(ctx, line);
}

static void error_fill_description(JSContext *ctx, JSValueConst symbol, ErrorZigException *to)
{
    JSValue description = js_symbol_get_description(ctx, symbol);
    if (!JS_IsUndefined(description))
        error_fill_text(ctx, &to->message, description);
}

/// For what is thrown and is no Error.
static void error_fill_from_value(JSContext *ctx, JSValueConst value, ErrorZigException *to)
{
    if (error_termination_is_pending(ctx->rt))
        return;
    if (JS_IsObject(value))
        error_fill_from_object(ctx, value, to);
    else if (JS_IsSymbol(value))
        error_fill_description(ctx, value, to);
    else
        error_fill_text(ctx, &to->message, JS_ToString(ctx, value));
}

static void error_fill_from_exception(JSContext *ctx, LkInstance *cell, ErrorZigException *to)
{
    JSValueConst value = WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_VALUE));
    const ErrorTrace *thrown = error_trace_of(ctx->rt, WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE)));
    if (!JS_IsError(value)) {
        if (thrown && thrown->count) {
            to->stack.frames_source = ERROR_FRAMES_OF_THROW;
            error_zig_trace_fill(ctx, thrown, &to->stack);
        }
        error_fill_from_value(ctx, value, to);
        return;
    }
    if (!thrown) {
        error_fill_from_error(ctx, value, to, NULL, false);
        return;
    }
    const ErrorTrace *frames = error_frames_to_print(ctx, value, thrown);
    bool is_thrown_elsewhere = frames != thrown && !(frames && error_is_same_further_up(thrown, frames));
    bool has_frames = frames && frames->count;
    if (has_frames) {
        to->stack.frames_source = frames == thrown ? ERROR_FRAMES_OF_THROW : ERROR_FRAMES_OF_ERROR;
        error_zig_trace_fill(ctx, frames, &to->stack);
    }
    error_fill_from_error(ctx, value, to, has_frames ? NULL : thrown, has_frames);
    bool has_frames_of_throw = !to->stack.frames_length || (!has_frames && to->stack.frames[0].index >= 0);
    if (is_thrown_elsewhere && !has_frames_of_throw)
        error_append_throw(ctx, thrown, &to->stack);
}

static void error_fill(JSContext *ctx, LkValue value, ErrorZigException *to)
{
    if (value == LK_EMPTY) {
        to->type = ERROR_TYPE_ERROR;
        error_fill_text(ctx, &to->name, JS_NewString(ctx, "Error"));
        error_fill_text(ctx, &to->message, JS_NewString(ctx, "Unknown error"));
        return;
    }
    LkInstance *cell = error_exception_of(value);
    if (cell)
        error_fill_from_exception(ctx, cell, to);
    else if (JS_IsError(lk_decode(value)))
        error_fill_from_error(ctx, lk_decode(value), to, NULL, false);
    else
        error_fill_from_value(ctx, lk_decode(value), to);
}

void JSC__JSValue__toZigException(LkValue value, JSContext *ctx, ErrorZigException *to)
{
    error_fill(ctx, value, to);
    error_clear_unless_termination(ctx);
}

static bool error_is_class(JSValueConst function)
{
    JSCode *code = js_function_code(function);
    return code && js_code_is(code, JSCodeFlag_mayUseSuperProperty) && js_has_flag(JS_VALUE_GET_OBJ(function), JSObjectFlag_constructor);
}

__attribute__((weak)) bool lk_is_compiled_text(JSContext *ctx, const JSCode *function);

/// Lines of the function that `frame` is in, from the text that the engine keeps of it. Code outside of a function has no such text,
/// except that of an `eval`, whose whole text the engine keeps. That of a class starts before the constructor. Of a text that was compiled at run time the stock Bun leaves out the line
/// directly above, and so does this.
static void error_collect_lines(JSContext *ctx, const ErrorFrame *frame, int line, ErrorZigTrace *to)
{
    JSCode *code = error_code_of(WriteBarrier_get(&frame->function));
    if (!code || line < js_code_line(code) || !to->source_lines_to_collect)
        return;
    LkStringView source = { .characters = js_code_text(code), .length = js_code_text_length(code) };
    if (!js_code_text(code) && js_code_name(code) == JS_ATOM__eval_ && error_atom_is(ctx, js_code_file(code), "<input>"))
        source.characters = js_code_whole_text(code, &source.length);
    if (!source.characters)
        return;
    if (error_is_class(WriteBarrier_get(&frame->function)))
        return;
    const char *text = source.characters;
    size_t start = 0;
    for (int i = js_code_line(code); i < line; i++) {
        size_t end = error_find(&source, "\n", start, source.length);
        if (end == SIZE_MAX)
            return;
        start = end + 1;
    }
    size_t end = error_find(&source, "\n", start, source.length);
    if (end == SIZE_MAX)
        end = source.length;
    bool skips_one = lk_is_compiled_text && lk_is_compiled_text(ctx, code);
    for (uint8_t i = 0; i < to->source_lines_to_collect; i++) {
        if (!start && js_code_column(code) > 1)
            return;
        error_fill_text(ctx, &to->source_lines[i], lk_new_utf8(ctx, text + start, end - start));
        to->source_line_numbers[i] = line - 1 - i;
        if (!start)
            return;
        end = start - 1;
        start = end;
        while (start && text[start - 1] != '\n')
            start--;
        if (skips_one && !i) {
            if (!start)
                return;
            end = start - 1;
            start = end;
            while (start && text[start - 1] != '\n')
                start--;
        }
    }
}

void ZigException__collectSourceLines(LkValue value, JSContext *ctx, ErrorZigException *to)
{
    if (value == LK_EMPTY)
        return;
    LkInstance *cell = error_exception_of(value);
    JSObject *error = error_object(error_unwrap(value));
    const ErrorTrace *trace = NULL;
    if (to->stack.frames_source == ERROR_FRAMES_OF_ERROR && error)
        trace = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(error, object_data)));
    else if (to->stack.frames_source == ERROR_FRAMES_OF_THROW && cell)
        trace = error_trace_of(ctx->rt, WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE)));
    for (uint8_t i = 0; trace && i < to->stack.frames_length; i++) {
        ErrorZigFrame *frame = &to->stack.frames[i];
        if (frame->index < 0 || (uint32_t)frame->index >= trace->count)
            continue;
        int line, column;
        error_shown_position_of(ctx, &trace->frames[frame->index], &line, &column);
        frame->position = (ErrorZigPosition){ line - 1, column - 1, -1 };
        if (!i)
            error_collect_lines(ctx, &trace->frames[frame->index], line, &to->stack);
    }
    if (cell)
        error_fill_from_value(ctx, error_unwrap(value), to);
}

/// Where a frame is in the program's own file. `to` holds nothing yet.
static void error_locate(JSContext *ctx, const ErrorFrame *frame, ErrorZigFrame *to)
{
    int line, column;
    error_position_of(ctx, frame, &line, &column);
    JSValue file = error_file_of(ctx, frame);
    to->source_url = error_text_for_rust(ctx, file);
    to->position = (ErrorZigPosition){ line - 1, column - 1, 0 };
    JS_FreeValue(ctx, file);
    if (to->source_url.tag != LK_BUN_STRING_EMPTY)
        Bun__remapStackFramePositions(lk_context(ctx)->bun_vm, to, 1);
}

typedef bool ErrorSkipFile(JSContext *ctx, JSAtom file);

/// The innermost frame of JavaScript, in the program's own file. False if none is running.
static bool error_caller(JSContext *ctx, ErrorSkipFile *skips, ErrorZigFrame *to)
{
    *to = error_zig_frame_empty();
    for (JSWalk walk = js_walk_begin(ctx->rt); !js_walk_is_over(&walk); js_walk_next(&walk)) {
        const JSCode *code = js_walk_code(&walk);
        if (!code || !js_walk_is_placed(&walk) || js_code_line(code) <= 0 || (skips && skips(ctx, js_code_file(code))))
            continue;
        ErrorFrame found = { .pc = js_walk_position(&walk), .has_position = true };
        WriteBarrier_initialize(&found.function, error_function_of(&walk));
        error_locate(ctx, &found, to);
        error_frame_drop(ctx, &found);
        return true;
    }
    return false;
}

void JSC__JSGlobalObject__getCallerSrcLoc(JSContext *ctx, BunString *file, unsigned *line, unsigned *column)
{
    ErrorZigFrame frame;
    bool is_found = error_caller(ctx, NULL, &frame);
    error_replace_bun_string(file, frame.source_url);
    *line = is_found ? frame.position.line + 1 : 0;
    *column = is_found ? frame.position.column + 1 : 0;
}

void Bun__CallFrame__getCallerSrcLoc(LkCallFrame *call, JSContext *ctx, BunString *file, unsigned *line, unsigned *column)
{
    JSC__JSGlobalObject__getCallerSrcLoc(ctx, file, line, column);
}

static bool error_is_bun_file(JSContext *ctx, JSAtom file)
{
    char name[ATOM_GET_STR_BUF_SIZE];
    JS_AtomGetStr(ctx, name, sizeof(name), file);
    return !strncmp(name, "builtin://", 10) || !strncmp(name, "node:", 5);
}

unsigned JSC__JSGlobalObject__getCallerLineNumber(JSContext *ctx)
{
    ErrorZigFrame frame;
    bool is_found = error_caller(ctx, error_is_bun_file, &frame);
    error_drop_bun_string(&frame.source_url);
    return is_found ? frame.position.line + 1 : 0;
}

/// The stack at this point, in the cell of an exception: its frames stay when the text of an error's stack is made. Undefined if
/// there is no memory for it.
LkValue ExpectDeferred__captureCallSite(JSContext *ctx)
{
    JSValue holder = error_trace_create(ctx, error_walk_here(ctx, false), ERROR_THROW_LIMIT);
    JSValue cell = JS_IsException(holder) ? JS_EXCEPTION : error_exception_create(ctx, JS_UNDEFINED, holder);
    JS_FreeValue(ctx, holder);
    if (!JS_IsException(cell))
        return lk_own(ctx, cell);
    error_drop_pending(ctx);
    return LK_UNDEFINED;
}

static const ErrorTrace *error_trace_of_call_site(JSContext *ctx, LkValue call_site)
{
    LkInstance *cell = error_exception_of(call_site);
    return cell ? error_trace_of(ctx->rt, WriteBarrier_get(lk_slot(cell, ERROR_EXCEPTION_TRACE))) : NULL;
}

/// Gives `error` the stack it would have if the matcher had thrown at `call_site`: its own frames up to the outermost one of the
/// matcher, then those of the call. An error whose stack was read already keeps it.
void ExpectDeferred__continueStackAt(JSContext *ctx, LkValue error, LkValue call_site)
{
    JSObject *object = error_object(lk_decode(error));
    const ErrorTrace *thrown = object ? error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data))) : NULL;
    const ErrorTrace *called = error_trace_of_call_site(ctx, call_site);
    if (!thrown || !called)
        return;
    size_t inside_matcher = 0;
    for (uint32_t i = 0; i < thrown->count; i++)
        if (thrown->frames[i].has_position && !thrown->frames[i].is_async)
            inside_matcher = i + 1;
    size_t limit;
    if (!error_stack_limit(ctx, &limit))
        limit = 0;
    JSValue holder = error_trace_join(ctx, thrown, inside_matcher, called, limit);
    if (JS_IsException(holder))
        error_drop_pending(ctx);
    else
        error_set_trace(ctx, lk_decode(error), holder, false, true);
}

/// The innermost place in the program's own files. Nothing is written if there is none.
void ExpectDeferred__location(JSContext *ctx, LkValue call_site, BunString *source_url, unsigned *line, unsigned *column)
{
    const ErrorTrace *called = error_trace_of_call_site(ctx, call_site);
    for (uint32_t i = 0; called && i < called->count; i++) {
        const ErrorFrame *frame = &called->frames[i];
        if (!frame->has_position || error_is_bun_file(ctx, js_code_file(error_code_of(WriteBarrier_get(&frame->function)))))
            continue;
        ErrorZigFrame found = error_zig_frame_empty();
        error_locate(ctx, frame, &found);
        error_replace_bun_string(source_url, found.source_url);
        *line = found.position.line + 1;
        *column = found.position.column + 1;
        return;
    }
}

/// The text lives until the next call on this thread.
const char *Bun__CallFrame__describeFrame(LkCallFrame *call)
{
    JSContext *ctx = call->ctx;
    ErrorRuntime *state = error_runtime(ctx->rt);
    JSValue name = error_function_name(ctx, lk_decode(call->callee));
    const char *text = JS_IsUndefined(name) ? NULL : JS_ToCString(ctx, name);
    snprintf(state->description, sizeof(state->description), "%s with %u arguments", text ? text : "<anonymous>", call->argc);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, name);
    return state->description;
}

static BunString error_source_text(const JSCode *code)
{
    JSContext *ctx = js_code_realm(code);
    JSValue text = lk_new_utf8(ctx, js_code_text(code), js_code_text_length(code));
    if (JS_IsException(text)) {
        error_drop_pending(ctx);
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    }
    BunString result = lk_to_bun(ctx, text);
    JS_FreeValue(ctx, text);
    return result;
}

bool JSC__JSFunction__getSourceCode(LkValue function, BunString *source)
{
    JSCode *code = js_function_code(lk_decode(function));
    if (!code || !js_code_text(code))
        return false;
    *source = error_source_text(code);
    return source->tag != LK_BUN_STRING_DEAD;
}

/// The engine keeps the text of a function from its first word on, and never from its parameters on. The caller then asks for the
/// whole with `Bun__JSFunction__compiledSource`.
BunString Bun__JSFunction__sourceFromParameters(LkValue function, bool *is_arrow_function)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

BunString Bun__JSFunction__compiledSource(LkValue function, bool *is_text_left_out)
{
    JSCode *code = js_function_code(lk_decode(function));
    if (!code || error_is_class(lk_decode(function)))
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    if (js_code_text(code))
        return error_source_text(code);
    *is_text_left_out = true;
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

static bool error_set_async_stack(JSContext *ctx, LkValue error, LkValue promise)
{
    size_t limit;
    JSObject *object = error_object(lk_decode(error));
    if (JS_VALUE_GET_TAG(WriteBarrier_get(&js_fields(object, object_data))) == JS_TAG_INT || !error_stack_limit(ctx, &limit) || !limit)
        return false;
    ErrorWalk walk = { 0 };
    error_walk_to_awaiting(&walk, lk_decode(promise));
    if (js_walk_is_over(&walk.at))
        return false;
    JSValue holder = error_trace_create(ctx, walk, limit);
    if (JS_IsException(holder)) {
        error_drop_pending(ctx);
        return false;
    }
    error_set_trace(ctx, lk_decode(error), holder, false, true);
    return true;
}

void Bun__attachAsyncStackFromPromise(JSContext *ctx, LkValue error, LkValue promise)
{
    JSObject *object = error_object(lk_decode(error));
    if (!object || promise == LK_EMPTY)
        return;
    const ErrorTrace *made = error_trace_of(ctx->rt, WriteBarrier_get(&js_fields(object, object_data)));
    if (made && error_trace_has_position(made))
        return;
    error_set_async_stack(ctx, error, promise);
}

bool Bun__preferAsyncStackFromPromise(JSContext *ctx, LkValue error, LkValue promise)
{
    return JS_IsError(lk_decode(error)) && error_set_async_stack(ctx, error, promise);
}

static JSValue error_word_at(JSContext *ctx, JSValueConst words, int64_t i)
{
    return JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, words, i));
}

/// The last `--stack-trace-limit` of the command line. Undefined if there is none.
static JSValue error_limit_option(JSContext *ctx, JSValueConst words)
{
    static const char error_option[] = "--stack-trace-limit=";
    JSValue limit = JS_UNDEFINED;
    int64_t length;
    if (js_get_length64(ctx, &length, words) < 0)
        return JS_EXCEPTION;
    for (int64_t i = 0; i < length && !JS_IsException(limit); i++) {
        LkStringView view;
        JSValue word = error_word_at(ctx, words, i);
        JSValue found = JS_UNDEFINED;
        if (JS_IsException(word) || !lk_view(ctx, word, &view)) {
            found = JS_EXCEPTION;
        } else if (error_is_text(&view, 0, view.length, "--trace-event-categories") || error_is_text(&view, 0, view.length, "--trace-event-file-pattern")) {
            i++;
        } else if (error_is_text(&view, 0, view.length, "--stack-trace-limit")) {
            if (++i < length)
                found = error_word_at(ctx, words, i);
        } else if (error_starts_with(&view, 0, view.length, error_option)) {
            StringBuffer rest;
            string_buffer_init(ctx, &rest, 8);
            error_append_view(&rest, &view, sizeof(error_option) - 1, view.length);
            found = string_buffer_end(&rest);
        }
        JS_FreeValue(ctx, word);
        if (JS_IsUndefined(found))
            continue;
        JS_FreeValue(ctx, limit);
        limit = found;
    }
    return limit;
}

void Bun__applyStackTraceLimitOption(JSContext *ctx)
{
    LkValue words = Bun__Process__getExecArgv(ctx);
    JSValue text = words != LK_EMPTY && JS_IsArray(lk_decode(words)) ? error_limit_option(ctx, lk_decode(words)) : JS_UNDEFINED;
    double limit;
    if (JS_IsString(text) && JS_ToFloat64(ctx, &limit, text) == 0 && isfinite(limit)) {
        JSValue constructor = JS_GetPropertyStr(ctx, ctx->global_obj, "Error");
        if (JS_IsObject(constructor))
            JS_SetPropertyStr(ctx, constructor, "stackTraceLimit", js_number(limit));
        JS_FreeValue(ctx, constructor);
    }
    JS_FreeValue(ctx, text);
    LkValue cell = error_pending_cell(ctx);
    if (cell != LK_EMPTY && error_clear_unless_termination(ctx))
        Bun__reportError(ctx, cell);
}

LkValue Bun__createStandInForRemovedInstance(JSContext *ctx, LkValue constructor)
{
    JSValue prototype = JS_GetProperty(ctx, lk_decode(constructor), JS_ATOM_prototype);
    if (JS_IsException(prototype))
        return LK_EMPTY;
    JSValue object = JS_NewObjectProto(ctx, prototype);
    JS_FreeValue(ctx, prototype);
    return lk_own(ctx, object);
}
