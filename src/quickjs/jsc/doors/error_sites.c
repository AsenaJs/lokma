/// CallSite objects and Error.prepareStackTrace, DOMException, Function.prototype.bind and the global `this` on the new core. In the unit of the engine, behind error_objects.c in what it needs.
#include "JSBoundFunction.h"
#include "ErrorInstance.h"

JSValue JSGlobalObject_globalThis(JSGlobalObject *ctx) { return ctx->global_obj; }

static JSValue js_function_bind(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (!JS_IsFunction(ctx, this_val))
        return JS_ThrowTypeError(ctx, "|this| is not a function inside Function.prototype.bind");
    JSBoundFunction *made = JSBoundFunction_bind(ctx, (JSObject *)JSValue_asCell(this_val), argv[0], argv + 1, argc > 1 ? (uint32_t)argc - 1 : 0);
    return made ? js_dup(JSValue_fromCell(made)) : JS_EXCEPTION;
}

/// Takes the values of `data` when it succeeds. The object is reached through the frame alone until it is given back, so its fields are written before anything else is born.
static JSValue js_new_callsite(JSContext *ctx, JSCallSiteData *data)
{
    JSValue made = js_create_from_ctor(ctx, JS_UNDEFINED, JS_CLASS_CALL_SITE);
    JSCallSite *site = JS_IsException(made) ? NULL : js_malloc(ctx, sizeof *site);
    if (!site) {
        JS_FreeValue(ctx, made);
        return JS_EXCEPTION;
    }
    *site = (JSCallSite){ .native = data->native, .constructor = data->constructor, .line_num = data->line_num, .col_num = data->col_num };
    WriteBarrier_initialize(&site->filename, JS_UNDEFINED);
    WriteBarrier_initialize(&site->func, JS_UNDEFINED);
    WriteBarrier_initialize(&site->func_name, JS_UNDEFINED);
    JS_SetOpaqueInternal(made, site);
    WriteBarrier_setOwned(ctx->rt, &site->filename, JSValue_asCell(made), data->filename);
    WriteBarrier_setOwned(ctx->rt, &site->func, JSValue_asCell(made), data->func);
    WriteBarrier_setOwned(ctx->rt, &site->func_name, JSValue_asCell(made), data->func_name);
    data->filename = data->func = data->func_name = JS_UNDEFINED;
    return made;
}
/// A function that no script can get otherwise is not handed out: the engine's own closures, the text of a module and everything that waits.
static bool js_may_be_shown(const JSCell *callee)
{
    if (!callee || callee->type != JSFunctionType || JSCell_classID(callee) == JS_CLASS_C_FUNCTION_DATA)
        return false;
    const JSCode *code = js_object_code((const JSObject *)(const void *)callee);
    return !code || js_code_kind(code) == JS_FUNC_NORMAL;
}
static JSValue js_text_or_null(JSContext *ctx, JSValue text)
{
    if (!JS_IsException(text))
        return text;
    if (!js_is_stopped(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_NULL;
}
/// The name that a stack shows, protected; undefined without one.
static JSValue js_function_name_text_of(JSContext *ctx, const JSCell *callee, const CodeBlock *codeBlock)
{
    StringImpl *name = ErrorStackFrame_name(ctx->rt, callee, codeBlock);
    JSString *text = name ? jsStringFromImpl(ctx->rt, name) : NULL;
    return text ? js_dup(JSValue_fromCell(&text->cell)) : name ? JS_ThrowOutOfMemory(ctx) : JS_UNDEFINED;
}
static JSValue js_function_name_text(JSContext *ctx, const JSCell *callee) { return js_function_name_text_of(ctx, callee, NULL); }
static bool js_is_of_library(const ErrorStackFrame *frame)
{
    const UnlinkedFunctionExecutable *u = frame->frame.codeBlock ? frame->frame.codeBlock->ownerExecutable->unlinkedExecutable : NULL;
    return u && u->isBuiltinFunction;
}
static JSCallSiteData js_callsite_data_of(JSContext *ctx, const ErrorStackFrame *frame)
{
    JSCallSiteData data = { .filename = JS_NULL, .func = JS_UNDEFINED, .func_name = JS_NULL, .native = !frame->frame.codeBlock || js_is_of_library(frame), .constructor = frame->type == ErrorCode_Constructor, .line_num = -1, .col_num = -1 };
    if (js_may_be_shown(frame->frame.callee))
        data.func = js_dup(JSValue_fromCell(frame->frame.callee));
    JSValue name = js_function_name_text_of(ctx, frame->frame.callee, frame->frame.codeBlock);
    if (!JS_IsUndefined(name))
        data.func_name = js_text_or_null(ctx, name);
    uint32_t line, column;
    if (ErrorStackFrame_position(frame, &line, &column))
        data.line_num = (int)line, data.col_num = (int)column;
    if (js_is_of_library(frame)) {
        data.filename = JS_NewString(ctx, "[unknown]");
        return data;
    }
    JSAtom file = frame->frame.codeBlock ? ScriptExecutable_sourceURL(frame->frame.codeBlock->ownerExecutable) : JS_ATOM_NULL;
    if (file != JS_ATOM_NULL)
        data.filename = js_text_or_null(ctx, JS_AtomToString(ctx, file));
    return data;
}
static void js_new_callsite_data(JSContext *ctx, JSCallSiteData *data, const JSWalk *walk)
{
    const StackVisitor *v = &walk->visitor;
    *data = js_callsite_data_of(ctx, &(ErrorStackFrame){ { v->codeBlock, JSValue_isCell(v->callee) ? JSValue_asCell(v->callee) : NULL, v->bytecodeIndex }, js_error_code_type(walk) });
}

static bool js_append_callsite(JSContext *ctx, JSValue list, uint32_t at, JSCallSiteData *data)
{
    JSValue site = js_new_callsite(ctx, data);
    if (!JS_IsException(site))
        return JS_DefinePropertyValueUint32(ctx, list, at, site, JS_PROP_C_W_E) >= 0;
    JS_FreeValue(ctx, data->filename);
    JS_FreeValue(ctx, data->func);
    JS_FreeValue(ctx, data->func_name);
    return false;
}
/// The cells of the frames are held while the list is made: nobody marks them, and each birth may collect.
static JSValue js_callsites_of(JSContext *ctx, const ErrorStackFrame *frames, uint32_t count, const StringImpl *file, uint32_t line, uint32_t column)
{
    VM *vm = ctx->rt;
    uint32_t at = 0;
    ErrorStackFrame *held = count ? ErrorStackFrames_reallocate(NULL, count) : NULL;
    if (count && !held)
        return JS_ThrowOutOfMemory(ctx);
    for (uint32_t i = 0; i < count; i++) {
        held[i] = frames[i];
        if (held[i].frame.callee)
            Heap_protectCell(vm, (JSCell *)(uintptr_t)held[i].frame.callee);
        if (held[i].frame.codeBlock)
            Heap_protectCell(vm, (JSCell *)(uintptr_t)&held[i].frame.codeBlock->cell);
    }
    JSValue list = JS_NewArray(ctx);
    bool isGood = !JS_IsException(list);
    if (isGood && file) {
        JSString *text = jsStringFromImpl(vm, StringImpl_ref((StringImpl *)(uintptr_t)file));
        JSCallSiteData data = { .filename = text ? js_dup(JSValue_fromCell(&text->cell)) : JS_NULL, .func = JS_NULL, .func_name = JS_NULL, .line_num = (int)line, .col_num = (int)column };
        isGood = js_append_callsite(ctx, list, at++, &data);
    }
    for (uint32_t i = 0; i < count && isGood; i++) {
        JSCallSiteData data = js_callsite_data_of(ctx, &held[i]);
        isGood = js_append_callsite(ctx, list, at++, &data);
    }
    for (uint32_t i = 0; i < count; i++) {
        if (held[i].frame.callee)
            Heap_unprotectCell(vm, (JSCell *)(uintptr_t)held[i].frame.callee);
        if (held[i].frame.codeBlock)
            Heap_unprotectCell(vm, (JSCell *)(uintptr_t)&held[i].frame.codeBlock->cell);
    }
    ErrorStackFrames_reallocate(held, 0);
    if (isGood)
        return list;
    JS_FreeValue(ctx, list);
    return JS_EXCEPTION;
}

JSValue ErrorInstance_callSites(JSGlobalObject *ctx, const ErrorStackFrame *frames, uint32_t count, const StringImpl *file, uint32_t line, uint32_t column)
{
    if (ctx->rt->errorInstances.isPreparing || JS_IsNull(ctx->error_ctor) || !JS_IsFunction(ctx, ctx->error_prepare_stack))
        return ValueUndefined;
    return js_callsites_of(ctx, frames, count, file, line, column);
}
JSValue ErrorInstance_prepareStackTrace(JSGlobalObject *ctx, JSObject *error, JSValue callSites)
{
    ErrorInstances *of = &ctx->rt->errorInstances;
    JSValueConst arguments[2] = { JSValue_fromCell(&error->cell), callSites };
    JSValue prepare = js_dup(ctx->error_prepare_stack);
    of->isPreparing = true;
    JSValue result = JS_Call(ctx, prepare, ctx->error_ctor, 2, arguments);
    of->isPreparing = false;
    JS_FreeValue(ctx, prepare);
    JS_FreeValue(ctx, callSites);
    return result;
}

static JSValue js_domexception_constructor0(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv, int backtrace_flags)
{
    JSValue made = js_create_from_ctor(ctx, new_target, JS_CLASS_DOM_EXCEPTION), message = JS_EXCEPTION, name = JS_EXCEPTION;
    if (JS_IsException(made))
        return made;
    message = argc > 0 && !JS_IsUndefined(argv[0]) ? JS_ToString(ctx, argv[0]) : js_empty_string(ctx->rt);
    if (!JS_IsException(message))
        name = argc > 1 && !JS_IsUndefined(argv[1]) ? JS_ToString(ctx, argv[1]) : JS_AtomToString(ctx, JS_ATOM_Error);
    JSDOMExceptionData *data = JS_IsException(name) ? NULL : js_malloc(ctx, sizeof *data);
    if (!data) {
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, made);
        return JS_EXCEPTION;
    }
    data->code = -1;
    WriteBarrier_initialize(&data->name, JS_UNDEFINED);
    WriteBarrier_initialize(&data->message, JS_UNDEFINED);
    JS_SetOpaqueInternal(made, data);
    WriteBarrier_setOwned(ctx->rt, &data->name, JSValue_asCell(made), name);
    WriteBarrier_setOwned(ctx->rt, &data->message, JSValue_asCell(made), message);
    if (!build_backtrace(ctx, made, JS_UNDEFINED, NULL, 0, 0, backtrace_flags))
        return made;
    JS_FreeValue(ctx, made);
    return JS_EXCEPTION;
}

/// `instanceof` asks nobody else when the right side has the function that every function has.
bool js_is_function_has_instance(JSContext *ctx, JSValue function) { return JS_IsCFunction(ctx, function, js_function_hasInstance, 0); }
