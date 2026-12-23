#ifndef LOKMA_BUILTIN_BYTECODE_H
#define LOKMA_BUILTIN_BYTECODE_H

/// Makes bytecode of the text of a built-in module. `compile.c` includes it for the build of the runtime, `glue/cut.c` for
/// the build of a program that needs only a part of the text. Both have included the engine before.

/// What `String()` shows of a class, an async function or a generator: its head. `util.inspect` tells them from other
/// functions by it. NULL with an exception.
static JSSourceText *builtin_head_of_source(JSContext *ctx, const JSFunctionBytecode *code, bool is_class)
{
    size_t length = strcspn(code->source, is_class ? "{" : "(");
    if (length > (size_t)code->source_len)
        length = code->source_len;
    const char *arrow = is_class ? NULL : memmem(code->source, length, "=>", 2);
    if (arrow)
        length = arrow - code->source;
    while (length && lre_is_space((uint8_t)code->source[length - 1]))
        length--;
    DynBuf head;
    js_dbuf_init(ctx, &head);
    dbuf_put(&head, (const uint8_t *)code->source, length);
    dbuf_putstr(&head, is_class ? " { [native code] }" : "() { [native code] }");
    JSSourceText *text = dbuf_error(&head) ? NULL : js_new_source_text(ctx, (const char *)head.buf, head.size);
    dbuf_free(&head);
    return text;
}

/// Bun's own code does not show its text. False with an exception.
static bool builtin_shorten_sources(JSContext *ctx, JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) != JS_TAG_FUNCTION_BYTECODE)
        return true;
    JSFunctionBytecode *code = JS_VALUE_GET_PTR(function);
    JSSourceText *head = NULL;
    if (code->source) {
        bool is_class = !strncmp(code->source, "class", 5);
        if (is_class || code->func_kind != JS_FUNC_NORMAL)
            head = builtin_head_of_source(ctx, code, is_class);
        if (!head && (is_class || code->func_kind != JS_FUNC_NORMAL))
            return false;
    }
    js_free_source_text(ctx->rt, code->text);
    code->text = head;
    code->source = head ? head->buf : NULL;
    code->source_len = head ? head->len : 0;
    code->ranges_len = 0;
    for (int i = 0; i < code->cpool_count; i++)
        if (!builtin_shorten_sources(ctx, code->cpool[i]))
            return false;
    return true;
}

/// The bytecode of a text, for `js_free`. NULL with an exception. `text[length]` has to be zero, as `JS_Eval` requires.
static uint8_t *builtin_bytecode(JSContext *ctx, const char *text, size_t length, const char *file, size_t *size)
{
    JSValue code = JS_Eval(ctx, text, length, file, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(code))
        return NULL;
    uint8_t *bytes = builtin_shorten_sources(ctx, code) ? JS_WriteObject(ctx, size, code, JS_WRITE_OBJ_BYTECODE) : NULL;
    JS_FreeValue(ctx, code);
    return bytes;
}

#endif
