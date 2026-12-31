/// Births of errors and their stacks for the library, in the unit of the engine: takes the place of build_backtrace() and what it stands on. The text is the one that glue/error.c of today's Lokma gives.
#include "ErrorInstance.h"

/// UnlinkedCode.c writes the name of a program into its code block.
JSAtom ScriptExecutable_sourceURL(const FunctionExecutable *executable)
{
    return executable->unlinkedExecutable ? executable->unlinkedExecutable->source.fileName : executable->unlinkedCodeBlock->sourceURL;
}

/// `call`, `apply`, Reflect.apply and Reflect.construct only hand on to the function that is meant.
static bool js_only_hands_on(JSValueConst function)
{
    JSContext *ctx = NULL;
    return JS_IsCFunction(ctx, function, js_function_call, 0) || JS_IsCFunction(ctx, function, (JSCFunction *)(void *)js_function_apply, 0) || JS_IsCFunction(ctx, function, (JSCFunction *)(void *)js_function_apply, 1)
        || JS_IsCFunction(ctx, function, js_reflect_apply, 0) || JS_IsCFunction(ctx, function, js_reflect_construct, 0);
}
static ErrorCodeType js_error_code_type(const JSWalk *walk)
{
    if (!walk->code)
        return ErrorCode_Native;
    switch ((CodeType)walk->visitor.codeBlock->unlinkedCode->codeType) {
    case GlobalCode: return ErrorCode_Global;
    case EvalCode: return ErrorCode_Eval;
    case ModuleCode: return ErrorCode_Module;
    case FunctionCode: return walk->is_constructor ? ErrorCode_Constructor : ErrorCode_Function;
    }
    abort();
}
static bool js_error_shows(JSContext *ctx, const JSWalk *walk)
{
    if (walk->code)
        return !walk->code->unlinkedExecutable || (!walk->code->unlinkedExecutable->isPrivate && walk->code->unlinkedExecutable->parseMode != SourceParseMode_ClassFieldInitializerMode);
    return JS_IsObject(walk->function) && !js_only_hands_on(walk->function) && ErrorStackFrame_hasName(ctx->rt, JSValue_asCell(walk->function), NULL);
}
/// Without memory there are no frames.
static ErrorStackFrame *js_error_frames(JSContext *ctx, JSWalk walk, uint32_t limit, uint32_t *count)
{
    ErrorStackFrame *frames = NULL;
    uint32_t capacity = 0;
    *count = 0;
    for (; walk.frame && *count < limit; js_walk_next(&walk)) {
        if (!js_error_shows(ctx, &walk))
            continue;
        if (*count == capacity) {
            capacity = capacity ? 2 * capacity : 8;
            ErrorStackFrame *more = ErrorStackFrames_reallocate(frames, capacity);
            if (!more)
                break;
            frames = more;
        }
        const StackVisitor *v = &walk.visitor;
        frames[(*count)++] = (ErrorStackFrame){ { v->codeBlock, JSValue_isCell(v->callee) ? JSValue_asCell(v->callee) : NULL, v->bytecodeIndex }, js_error_code_type(&walk) };
    }
    return frames;
}
/// Error.stackTraceLimit; without a number there, an error gets no stack.
static uint32_t js_stack_limit(JSContext *ctx)
{
    JSValueConst value = ctx->error_stack_trace_limit;
    if (!JS_IsNumber(value))
        return 0;
    double number = JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value);
    return !(number >= 1) ? 0 : number > INT32_MAX ? INT32_MAX : (uint32_t)number;
}
/// The constructors of classes that end in Error itself are not in the stack of what they make, as in the stock bun.
static JSWalk js_walk_of_new(JSContext *ctx, JSValueConst error, JSWalk start)
{
    for (JSWalk walk = start; walk.frame; js_walk_next(&walk)) {
        if (!walk.is_constructor || !walk.code || !walk.code->unlinkedExecutable || walk.code->unlinkedExecutable->constructorKind != ConstructorKind_Extends || !JS_IsObject(walk.function))
            continue;
        JSObject *function = (JSObject *)JSValue_asCell(walk.function);
        uint32_t attributes;
        PropertyOffset at = Structure_getConcurrently(JSCell_structure(&function->cell), JS_ATOM_prototype, &attributes);
        if (at == invalidOffset || *JSObject_locationForOffset(function, at) != JSObject_getPrototype(ctx, (JSObject *)JSValue_asCell(error)))
            continue;
        js_walk_next(&walk);
        return walk;
    }
    return start;
}

static JSValue js_header_part(JSContext *ctx, JSObject *o, JSAtom name, bool *found)
{
    uint32_t attributes = 0;
    JSValue value = JSObject_getDirect(ctx->rt, o, name, &attributes);
    *found = value != ValueEmpty && !(attributes & (Accessor | CustomAccessor | CustomValue));
    return *found ? value : ValueUndefined;
}
/// The name is that of the error itself or of its prototype and no further, the message the error's own: nothing of a program runs. A symbol throws.
JSValue ErrorInstance_stackText(JSGlobalObject *ctx, JSObject *error, StringImpl *frames)
{
    bool found;
    JSValue name = js_header_part(ctx, error, JS_ATOM_name, &found);
    JSValue prototype = Structure_storedPrototype(JSCell_structure(&error->cell), error);
    if (!found && JS_IsObject(prototype) && JSValue_asCell(prototype)->type != ProxyObjectType)
        name = js_header_part(ctx, (JSObject *)JSValue_asCell(prototype), JS_ATOM_name, &found);
    name = !found || JS_IsUndefined(name) || JS_IsObject(name) ? JS_AtomToString(ctx, JS_ATOM_Error) : JS_ToString(ctx, name);
    if (JS_IsException(name))
        return name;
    JSValue message = js_header_part(ctx, error, JS_ATOM_message, &found);
    message = !found || JS_IsObject(message) ? js_empty_string(ctx->rt) : JS_ToString(ctx, message);
    if (JS_IsException(message)) {
        JS_FreeValue(ctx, name);
        return message;
    }
    if (!JS_IsEmptyString(name) && !JS_IsEmptyString(message))
        name = JS_ConcatString3(ctx, "", name, ": ");
    JSValue text = JS_ConcatString(ctx, name, message);
    if (JS_IsException(text) || !frames)
        return text;
    JSString *below = jsStringFromImpl(ctx->rt, StringImpl_ref(frames));
    Heap_protectCell(ctx->rt, &below->cell);
    return JS_ConcatString(ctx, text, JSValue_fromCell(&below->cell));
}

static StringImpl *js_text_of_file(JSContext *ctx, const char *file)
{
    JSAtom name = JS_NewAtom(ctx, file);
    StringImpl *text = name ? StringImpl_ref(JSAtom_impl(ctx->rt, name)) : NULL;
    JS_FreeAtom(ctx, name);
    return text;
}
static void js_ready_error_names(JSContext *ctx)
{
    static const char *const texts[numberOfErrorNames] = { "originalLine", "originalColumn", "line", "column", "sourceURL" };
    JSAtom *names = VM_errorInstances(ctx->rt)->names;
    for (int i = 0; i < numberOfErrorNames && !names[numberOfErrorNames - 1]; i++)
        names[i] = JS_NewAtom(ctx, texts[i]);
}

/// What is thrown at this moment stays.
static int build_backtrace(JSContext *ctx, JSValueConst error, JSValueConst filter, const char *filename, int line, int column, int flags)
{
    VM *vm = ctx->rt;
    if (!JS_IsObject(error))
        return 0;
    JSObject *o = (JSObject *)JSValue_asCell(error);
    bool isError = o->cell.type == ErrorInstanceType, isFiltered = flags & JS_BACKTRACE_FLAG_FILTER_FUNC;
    uint32_t attributes, count, limit = js_stack_limit(ctx);
    if (!isFiltered && (!(isError || JSCell_classID(&o->cell) == JS_CLASS_DOM_EXCEPTION) || (isError && ((ErrorInstance *)(void *)o)->hasStack)
        || JSObject_getDirect(vm, o, JS_ATOM_stack, &attributes) != ValueEmpty))
        return 0;
    js_ready_error_names(ctx);
    JSWalk walk = js_walk_begin(vm);
    JSValue maker = walk.frame ? walk.function : JS_UNDEFINED;
    if (flags & JS_BACKTRACE_FLAG_SKIP_FIRST_LEVEL && walk.frame)
        js_walk_next(&walk);
    if (isFiltered) {
        for (JSWalk at = walk; at.frame; js_walk_next(&at)) {
            if (JS_IsObject(filter) && at.function == filter) {
                walk = at;
                js_walk_next(&walk);
                break;
            }
        }
    } else if (JS_IsCFunction(ctx, maker, (JSCFunction *)(void *)js_error_constructor, -1)) {
        walk = js_walk_of_new(ctx, error, walk);
    }
    ErrorStackFrame *frames = js_error_frames(ctx, walk, filename && flags & JS_BACKTRACE_FLAG_SINGLE_LEVEL ? 0 : limit, &count);
    StringImpl *file = filename && limit ? js_text_of_file(ctx, filename) : NULL;
    if (isError && !isFiltered) {
        if (JS_IsFunction(ctx, ctx->error_prepare_stack))
            ErrorInstance_holdFrames((ErrorInstance *)(void *)o);
        ErrorInstance_setStackTrace(vm, (ErrorInstance *)(void *)o, frames, count, file, (uint32_t)line, (uint32_t)column);
        return 0;
    }
    ErrorInfo info = ErrorInfo_compute(vm, frames, count, file, (uint32_t)line, (uint32_t)column);
    JSValue callSites = limit ? ErrorInstance_callSites(ctx, frames, count, file, (uint32_t)line, (uint32_t)column) : JS_UNDEFINED;
    ErrorStackFrames_reallocate(frames, 0);
    if (file)
        StringImpl_deref(vm, file);
    JSValue text = JS_EXCEPTION;
    if (!JS_IsException(callSites) && (!isError || ErrorInstance_materializeErrorInfoIfNeeded(ctx, (ErrorInstance *)(void *)o)))
        text = JS_IsUndefined(callSites) ? ErrorInstance_stackText(ctx, o, info.frames) : ErrorInstance_prepareStackTrace(ctx, o, callSites);
    else
        JS_FreeValue(ctx, callSites);
    ErrorInfo_destroy(vm, &info);
    return JS_IsException(text) || JS_DefinePropertyValue(ctx, error, JS_ATOM_stack, text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}

static JSErrorEnum js_kind_of_error(ErrorType type)
{
    switch (type) {
    case ErrorType_Error: return JS_PLAIN_ERROR;
    case ErrorType_EvalError: return JS_EVAL_ERROR;
    case ErrorType_RangeError: return JS_RANGE_ERROR;
    case ErrorType_ReferenceError: return JS_REFERENCE_ERROR;
    case ErrorType_SyntaxError: return JS_SYNTAX_ERROR;
    case ErrorType_TypeError: return JS_TYPE_ERROR;
    case ErrorType_URIError: return JS_URI_ERROR;
    case ErrorType_AggregateError: return JS_AGGREGATE_ERROR;
    case ErrorType_SuppressedError: return JS_SUPPRESSED_ERROR;
    }
    abort();
}
JSValue ErrorInstance_createProtected(JSGlobalObject *ctx, ErrorType type, const char *message, size_t length)
{
    return js_make_error_len(ctx, js_kind_of_error(type), true, message, length);
}
/// throw_static_error. `errorType` is an ErrorType or ErrorType_OutOfMemoryError, `message` a text.
void throwErrorWithText(JSGlobalObject *ctx, uint32_t errorType, JSValue message)
{
    if (errorType == ErrorType_OutOfMemoryError) {
        JS_ThrowOutOfMemory(ctx);
        return;
    }
    JSErrorEnum kind = js_kind_of_error((ErrorType)errorType);
    JSValue error = JS_NewObjectProtoClass(ctx, kind == JS_PLAIN_ERROR ? ctx->class_proto[JS_CLASS_ERROR] : ctx->native_error_proto[kind], JS_CLASS_ERROR);
    if (JS_DefinePropertyValue(ctx, error, JS_ATOM_message, js_dup(message), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 || build_backtrace(ctx, error, JS_UNDEFINED, NULL, 0, 0, 0))
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
}
