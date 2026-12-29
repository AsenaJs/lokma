/// The C++ interface of V8 for addons, beyond what Bun has: `TryCatch`, `Message`, `Script`, functions without a template,
/// entered contexts, the rest of `Isolate`.

#include "v8.h"

uint8_t Bun__codeGenerationFromStrings(void);
size_t JSC__VM__heapSize(JSRuntime *rt);
size_t JSC__VM__heapCapacity(JSRuntime *rt);

/// `CodeGenerationFromStrings::Strict` of `bun_core`.
#define V8_STRINGS_NEVER_RUN 2

/// The fields of the object that stands for a `v8::Message`.
enum {
    V8_MESSAGE_EXCEPTION,
    V8_MESSAGE_LINE,
    V8_MESSAGE_COLUMN,
    V8_MESSAGE_FILE,
    V8_MESSAGE_FIELDS,
};

static void v8_try_forget(V8TryCatch *this)
{
    V8Cell *cell = this->has_caught ? v8_cell_of(this->exception) : NULL;
    this->has_caught = false;
    JS_FreeAtomRT(this->isolate->runtime->rt, this->file);
    this->file = JS_ATOM_NULL;
    if (cell)
        v8_drop(this->isolate, cell);
}

/// `v8::TryCatch::TryCatch(v8::Isolate*)`. An exception that is pending already is not one that it catches: it is set
/// aside, and thrown again at the end unless another one was caught.
V8_EXPORT V8TryCatch *_ZN2v88TryCatchC1EPNS_7IsolateE(V8TryCatch *this, V8Isolate *isolate)
{
    *this = (V8TryCatch){ .isolate = isolate, .next = isolate->try_catch, .frame = isolate->frame };
    isolate->try_catch = this;
    JSRuntime *rt = isolate->runtime->rt;
    if (JS_HasException(isolate->env->ctx) && !JS_IsUncatchableError(rt->current_exception)) {
        v8_cell_of_value(isolate, JS_GetException(isolate->env->ctx), &this->exception);
        this->holds_earlier = true;
    }
    return this;
}

/// `v8::TryCatch::~TryCatch()`: drops what it caught, or throws it on.
V8_EXPORT V8TryCatch *_ZN2v88TryCatchD1Ev(V8TryCatch *this)
{
    V8Isolate *isolate = this->isolate;
    if (!this->is_rethrown)
        v8_failed(isolate);
    isolate->try_catch = this->next;
    if (this->is_rethrown && this->has_caught)
        JS_Throw(v8_realm(isolate), lk_dup(v8_value(this->exception)));
    if (this->holds_earlier) {
        if (!JS_HasException(isolate->env->ctx))
            JS_Throw(v8_realm(isolate), lk_dup(v8_value(this->exception)));
        V8Cell *earlier = v8_cell_of(this->exception);
        if (earlier)
            v8_cell_release(isolate, earlier);
    }
    v8_try_forget(this);
    return this;
}

/// `v8::TryCatch::HasCaught() const`.
V8_EXPORT bool _ZNK2v88TryCatch9HasCaughtEv(const V8TryCatch *this)
{
    v8_failed(this->isolate);
    return this->has_caught || JS_IsUncatchableError(this->isolate->runtime->rt->current_exception);
}

/// `v8::TryCatch::HasTerminated() const`: the program is being stopped, which nothing catches.
V8_EXPORT bool _ZNK2v88TryCatch13HasTerminatedEv(const V8TryCatch *this)
{
    return JS_IsUncatchableError(this->isolate->runtime->rt->current_exception);
}

/// `v8::TryCatch::CanContinue() const`.
V8_EXPORT bool _ZNK2v88TryCatch11CanContinueEv(const V8TryCatch *this)
{
    return !_ZNK2v88TryCatch13HasTerminatedEv(this);
}

/// `v8::TryCatch::Exception() const`.
V8_EXPORT V8Local _ZNK2v88TryCatch9ExceptionEv(const V8TryCatch *this)
{
    v8_failed(this->isolate);
    return this->has_caught ? v8_local(this->isolate, lk_dup(v8_value(this->exception))) : NULL;
}

/// `v8::TryCatch::StackTrace(v8::Local<v8::Context>) const`: the property `stack`, if the exception has one.
V8_EXPORT V8Local _ZNK2v88TryCatch10StackTraceENS_5LocalINS_7ContextEEE(const V8TryCatch *this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    v8_failed(this->isolate);
    JSValue error = this->has_caught ? lk_decode(v8_value(this->exception)) : JS_UNDEFINED;
    if (!JS_IsObject(error))
        return NULL;
    JSValue stack = JS_GetPropertyStr(ctx, error, "stack");
    return JS_IsUndefined(stack) ? NULL : v8_local(this->isolate, stack);
}

/// `v8::TryCatch::Message() const`.
V8_EXPORT V8Local _ZNK2v88TryCatch7MessageEv(const V8TryCatch *this)
{
    V8Isolate *isolate = this->isolate;
    JSContext *ctx = v8_realm(isolate);
    v8_failed(isolate);
    if (!this->has_caught)
        return NULL;
    JSValue message = v8_object_new(isolate, ctx, JS_NULL, JS_UNDEFINED, V8_MESSAGE_FIELDS);
    if (JS_IsException(message))
        return v8_local(isolate, message);
    V8Fields *fields = v8_fields_of(isolate, message);
    fields->fields[V8_MESSAGE_EXCEPTION].value = lk_dup(v8_value(this->exception));
    int32_t line = this->line, column = this->column;
    if (this->file != JS_ATOM_NULL && line) {
        JSValue name = JS_AtomToString(ctx, this->file);
        BunString file = lk_to_bun(ctx, name);
        JS_FreeValue(ctx, name);
        lk_error_remap_position(ctx, &file, &line, &column);
        fields->fields[V8_MESSAGE_FILE].value = lk_from_bun(ctx, &file);
        if (file.tag == LK_BUN_STRING_IMPL)
            lk_impl_deref(file.impl.wtf);
    }
    fields->fields[V8_MESSAGE_LINE].value = js_int32(line);
    fields->fields[V8_MESSAGE_COLUMN].value = js_int32(column);
    return v8_local(isolate, message);
}

/// `v8::TryCatch::ReThrow()`: undefined, or an empty handle if nothing was caught.
V8_EXPORT V8Local _ZN2v88TryCatch7ReThrowEv(V8TryCatch *this)
{
    v8_failed(this->isolate);
    if (!this->has_caught)
        return NULL;
    this->is_rethrown = true;
    return v8_local(this->isolate, JS_UNDEFINED);
}

/// `v8::TryCatch::Reset()`.
V8_EXPORT void _ZN2v88TryCatch5ResetEv(V8TryCatch *this)
{
    v8_failed(this->isolate);
    v8_try_forget(this);
    this->is_rethrown = false;
}

/// `v8::TryCatch::SetVerbose(bool)`: kept for `IsVerbose`. Nobody listens to messages here.
V8_EXPORT void _ZN2v88TryCatch10SetVerboseEb(V8TryCatch *this, bool value)
{
    this->is_verbose = value;
}

/// `v8::TryCatch::IsVerbose() const`.
V8_EXPORT bool _ZNK2v88TryCatch9IsVerboseEv(const V8TryCatch *this)
{
    return this->is_verbose;
}

/// The property `name` of an error or of what it inherits from if that is a string of its own, not of a getter or a
/// proxy, else the empty string.
static JSValue v8_data_string(JSContext *ctx, JSValueConst error, JSAtom name)
{
    JSValue text = js_empty_string(ctx->rt);
    JSValue object = JS_DupValue(ctx, error);
    int found = 0;
    while (!found && JS_IsObject(object) && !JS_IsProxy(object)) {
        JSPropertyDescriptor descriptor;
        found = JS_GetOwnProperty(ctx, &descriptor, object, name);
        if (found > 0) {
            if (JS_IsString(descriptor.value)) {
                JS_FreeValue(ctx, text);
                text = JS_DupValue(ctx, descriptor.value);
            }
            js_free_desc(ctx, &descriptor);
        }
        JSValue above = found ? JS_NULL : JS_GetPrototype(ctx, object);
        JS_FreeValue(ctx, object);
        object = above;
    }
    if (found < 0 || JS_IsException(object))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, object);
    return text;
}

/// "Uncaught", the name and the message of an error. No code of the program runs.
static JSValue v8_error_text(JSContext *ctx, JSValueConst error)
{
    JSValue name = v8_data_string(ctx, error, JS_ATOM_name);
    JSValue message = v8_data_string(ctx, error, JS_ATOM_message);
    bool has_both = string_rope_get_len(name) && string_rope_get_len(message);
    JSValue head = JS_ConcatString3(ctx, "Uncaught ", name, has_both ? ": " : "");
    if (JS_IsException(head)) {
        JS_FreeValue(ctx, message);
        return head;
    }
    return JS_ConcatString(ctx, head, message);
}

/// `v8::Message::Get() const`: "Uncaught" and the exception as a text.
V8_EXPORT V8Local _ZNK2v87Message3GetEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValueConst error = v8_fields_of(isolate, v8_get(this))->fields[V8_MESSAGE_EXCEPTION].value;
    JSValue text;
    if (JS_IsError(error)) {
        text = v8_error_text(ctx, error);
    } else if (JS_IsSymbol(error)) {
        text = JS_ConcatString3(ctx, "Uncaught ", js_symbol_toString(ctx, error, 0, NULL), "");
    } else if (JS_IsObject(error)) {
        V8Address word = 0;
        V8Cell *cell = v8_cell_of_value(isolate, JS_DupValue(ctx, error), &word);
        text = JS_ConcatString3(ctx, "Uncaught #<", lk_dup(v8_value(*_ZN2v86Object18GetConstructorNameEv(&word))), ">");
        v8_cell_release(isolate, cell);
    } else {
        text = JS_ConcatString3(ctx, "Uncaught ", JS_ToString(ctx, error), "");
    }
    if (JS_IsException(text)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        text = JS_NewString(ctx, "Uncaught exception");
    }
    return v8_local(isolate, text);
}

static int v8_message_number(V8Local this, int field)
{
    return JS_VALUE_GET_INT(v8_fields_of(v8_current(), v8_get(this))->fields[field].value);
}

/// `v8::Message::GetLineNumber(v8::Local<v8::Context>) const`: counted from 1.
V8_EXPORT V8MaybeInt32 _ZNK2v87Message13GetLineNumberENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    return (V8MaybeInt32){ true, v8_message_number(this, V8_MESSAGE_LINE) };
}

/// `v8::Message::GetScriptResourceName() const`: undefined when it was thrown in native code.
V8_EXPORT V8Local _ZNK2v87Message21GetScriptResourceNameEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    return v8_local(isolate, js_dup(v8_fields_of(isolate, v8_get(this))->fields[V8_MESSAGE_FILE].value));
}

/// `v8::Message::GetStartColumn() const`: counted from 0.
V8_EXPORT int _ZNK2v87Message14GetStartColumnEv(V8Local this)
{
    int column = v8_message_number(this, V8_MESSAGE_COLUMN);
    return column ? column - 1 : 0;
}

/// `v8::Script::Compile(v8::Local<v8::Context>, v8::Local<v8::String>, v8::ScriptOrigin*)`. A script is an object whose
/// first field is the bytecode.
V8_EXPORT V8Local _ZN2v86Script7CompileENS_5LocalINS_7ContextEEENS1_INS_6StringEEEPNS_12ScriptOriginE(V8Local context, V8Local source,
    const V8Origin *origin)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    if (Bun__codeGenerationFromStrings() == V8_STRINGS_NEVER_RUN) {
        JSValue error = napi_new_error(ctx, JS_EVAL_ERROR, JS_NewString(ctx, "Code generation from strings disallowed for this context"));
        return v8_local(isolate, JS_IsException(error) ? error : JS_Throw(ctx, error));
    }
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, v8_get(source));
    const char *name = origin && origin->resource_name ? JS_ToCString(ctx, v8_get(origin->resource_name)) : NULL;
    JSValue script = JS_EXCEPTION;
    if (text && !JS_HasException(ctx)) {
        JSEvalOptions options = {
            .version = JS_EVAL_OPTIONS_VERSION,
            .eval_flags = JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY,
            .filename = name ? name : "",
            .line_num = origin ? origin->line_offset + 1 : 1,
        };
        JSValue code = JS_Eval2(ctx, text, length, &options);
        script = JS_IsException(code) ? code : v8_object_new(isolate, ctx, JS_NULL, JS_UNDEFINED, 1);
        if (JS_IsException(script))
            JS_FreeValue(ctx, code);
        else
            v8_fields_of(isolate, script)->fields[0].value = code;
    }
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, text);
    return v8_local(isolate, script);
}

/// `v8::Script::Run(v8::Local<v8::Context>)`.
V8_EXPORT V8Local _ZN2v86Script3RunENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    return v8_local(isolate, JS_EvalFunction(ctx, js_dup(v8_fields_of(isolate, v8_get(this))->fields[0].value)));
}

/// `v8::Function::New(v8::Local<v8::Context>, void (*)(v8::FunctionCallbackInfo<v8::Value> const&), v8::Local<v8::Data>,
/// int, v8::ConstructorBehavior, v8::SideEffectType)`: a function of a template of its own.
V8_EXPORT V8Local
_ZN2v88Function3NewENS_5LocalINS_7ContextEEEPFvRKNS_20FunctionCallbackInfoINS_5ValueEEEENS1_INS_4DataEEEiNS_19ConstructorBehaviorENS_14SideEffectTypeE(
    V8Local context, V8Callback *callback, V8Local data, int length, int behavior, int side_effect)
{
    V8Isolate *isolate = v8_isolate_of(v8_context_of(context));
    V8Local template
        = _ZN2v816FunctionTemplate3NewEPNS_7IsolateEPFvRKNS_20FunctionCallbackInfoINS_5ValueEEEENS_5LocalIS4_EENSA_INS_9SignatureEEEiNS_19ConstructorBehaviorENS_14SideEffectTypeEPKNS_9CFunctionEttt(
            isolate, callback, data, NULL, length, behavior, side_effect, NULL, 0, 0, 0);
    return _ZN2v816FunctionTemplate11GetFunctionENS_5LocalINS_7ContextEEE(template, context);
}

static V8Local v8_call_method(V8Isolate *isolate, V8Local receiver, JSAtom name, int argc, const V8Local *argv)
{
    JSContext *ctx = v8_realm(isolate);
    V8Local method = v8_local(isolate, name == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, v8_get(receiver), name));
    JS_FreeAtom(ctx, name);
    if (!method)
        return NULL;
    return JS_IsFunction(ctx, v8_get(method)) ? v8_invoke(ctx, method, receiver, argc, argv, false) : v8_local(isolate, JS_UNDEFINED);
}

/// `node::MakeCallback(v8::Isolate*, v8::Local<v8::Object>, char const*, int, v8::Local<v8::Value>*, node::async_context)`.
V8_EXPORT V8Local _ZN4node12MakeCallbackEPN2v87IsolateENS0_5LocalINS0_6ObjectEEEPKciPNS3_INS0_5ValueEEENS_13async_contextE(
    V8Isolate *isolate, V8Local receiver, const char *method, int argc, const V8Local *argv)
{
    return v8_call_method(isolate, receiver, JS_NewAtom(v8_realm(isolate), method), argc, argv);
}

/// `node::MakeCallback(v8::Isolate*, v8::Local<v8::Object>, v8::Local<v8::String>, int, v8::Local<v8::Value>*,
/// node::async_context)`.
V8_EXPORT V8Local _ZN4node12MakeCallbackEPN2v87IsolateENS0_5LocalINS0_6ObjectEEENS3_INS0_6StringEEEiPNS3_INS0_5ValueEEENS_13async_contextE(
    V8Isolate *isolate, V8Local receiver, V8Local method, int argc, const V8Local *argv)
{
    return v8_call_method(isolate, receiver, JS_ValueToAtom(v8_realm(isolate), v8_get(method)), argc, argv);
}

/// `v8::Context::Enter()`.
V8_EXPORT void _ZN2v87Context5EnterEv(V8Local this)
{
    JSContext *ctx = v8_context_of(this);
    V8Isolate *isolate = v8_isolate_of(ctx);
    V8Entered *entered = malloc(sizeof(*entered));
    if (!entered)
        abort();
    *entered = (V8Entered){ .previous = isolate->entered, .frame = isolate->frame, .ctx = ctx };
    isolate->entered = entered;
}

/// `v8::Context::Exit()`.
V8_EXPORT void _ZN2v87Context4ExitEv(V8Local this)
{
    V8Isolate *isolate = v8_isolate_of(v8_context_of(this));
    V8Entered *entered = isolate->entered;
    if (!entered || entered->ctx != v8_context_of(this))
        v8_fatal("v8::Context::Exit() Cannot exit non-entered context");
    isolate->entered = entered->previous;
    free(entered);
}

/// `v8::Isolate::InContext()`.
V8_EXPORT bool _ZN2v87Isolate9InContextEv(V8Isolate *isolate)
{
    return isolate->frame || isolate->entered;
}

/// `v8::Isolate::AdjustAmountOfExternalAllocatedMemory(long)`.
V8_EXPORT int64_t _ZN2v87Isolate37AdjustAmountOfExternalAllocatedMemoryEl(V8Isolate *isolate, int64_t change)
{
    int64_t adjusted = 0;
    napi_adjust_external_memory(isolate->env, change, &adjusted);
    return adjusted;
}

/// `v8::HeapStatistics`.
typedef struct V8HeapStatistics {
    size_t total;
    size_t total_executable;
    size_t total_physical;
    size_t total_available;
    size_t used;
    size_t limit;
    size_t malloced;
    size_t external;
    size_t peak_malloced;
    bool zaps_garbage;
    size_t native_contexts;
    size_t detached_contexts;
    size_t total_global_handles;
    size_t used_global_handles;
    uint64_t total_allocated;
} V8HeapStatistics;

/// `v8::HeapStatistics::HeapStatistics()`.
V8_EXPORT V8HeapStatistics *_ZN2v814HeapStatisticsC1Ev(V8HeapStatistics *this)
{
    *this = (V8HeapStatistics){ 0 };
    return this;
}

/// `v8::Isolate::GetHeapStatistics(v8::HeapStatistics*)`. What the engine does not know stays 0.
V8_EXPORT void _ZN2v87Isolate17GetHeapStatisticsEPNS_14HeapStatisticsE(V8Isolate *isolate, V8HeapStatistics *statistics)
{
    JSRuntime *rt = isolate->runtime->rt;
    size_t handles = 0, contexts = 0;
    struct list_head *el;
    list_for_each(el, &isolate->globals)
        handles += sizeof(V8Global);
    list_for_each(el, &rt->context_list)
        contexts++;
    *statistics = (V8HeapStatistics){
        .total = JSC__VM__heapCapacity(rt),
        .total_physical = JSC__VM__heapCapacity(rt),
        .used = JSC__VM__heapSize(rt),
        .malloced = JSC__VM__heapSize(rt),
        .external = isolate->env->external_memory,
        .native_contexts = contexts,
        .total_global_handles = handles,
        .used_global_handles = handles,
    };
}
