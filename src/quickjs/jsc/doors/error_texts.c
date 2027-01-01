/// The sentences of the TypeErrors that the library throws, which name the expression of the calling script: ExpressionInfo has its place, the text of the script its letters. These take the place
/// of the functions of parser/parser.c that read quickjs-ng's own instructions. In the unit of the engine.
#include "ExceptionHelpers.h"
#include "OperatorsForCode.h"

static int js_op_for_text(const JSWalk *walk)
{
    const CodeBlock *code = walk->visitor.codeBlock;
    switch (JSInstructionStream_at(code->instructionsRawPointer, walk->visitor.bytecodeIndex).opcodeID) {
    case op_call: case op_call_ignore_result: case op_tail_call: case op_call_varargs: case op_tail_call_varargs: return OP_call;
    case op_construct: case op_construct_varargs: case op_super_construct: case op_super_construct_varargs: return OP_call_constructor;
    case op_iterator_open: return OP_for_of_start;
    case op_spread: return OP_append;
    default: return OP_invalid;
    }
}
/// The script that runs, or the one that called the functions in C on top of it.
static bool js_find_throw_site(JSContext *ctx, JSThrowSite *site)
{
    memset(site, 0, sizeof *site);
    JSWalk walk = js_walk_begin(ctx->rt);
    for (; walk.frame && !walk.code; js_walk_next(&walk))
        site->in_function = true;
    if (!walk.code)
        return false;
    site->b = walk.code;
    site->pc = (uint32_t)js_walk_position(&walk);
    site->op = js_op_for_text(&walk);
    TextView text;
    if (CodeBlock_expressionText(walk.visitor.codeBlock, walk.visitor.bytecodeIndex, &text)) {
        site->text = text.data;
        site->text_len = (int)text.length;
    }
    return true;
}
static bool js_put_site_text(JSContext *ctx, const JSThrowSite *site, DynBuf *out)
{
    (void)ctx;
    if (!site->text)
        return false;
    dbuf_put(out, site->text, site->text_len);
    return true;
}
static void js_put_class_name(JSContext *ctx, DynBuf *out, JSObject *p)
{
    (void)ctx;
    dbuf_putstr(out, JSObject_calculatedClassName(p));
}
static JSValue js_throw_type_error_text(JSContext *ctx, DynBuf *message)
{
    if (dbuf_error(message) || js_is_stopped(ctx)) {
        dbuf_free(message);
        return js_is_stopped(ctx) ? JS_EXCEPTION : JS_ThrowOutOfMemory(ctx);
    }
    JSValue error = js_make_error_len(ctx, JS_TYPE_ERROR, true, (const char *)message->buf, message->size);
    dbuf_free(message);
    if (JS_IsException(error))
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_Throw(ctx, JS_NULL);
    return JS_Throw(ctx, error);
}
/// The error of a value without a method `Symbol.iterator`.
static JSValue js_throw_not_iterable(JSContext *ctx, JSValueConst val)
{
    JSThrowSite site;
    js_find_throw_site(ctx, &site);
    if (site.b && !site.in_function && site.op == OP_append)
        return JS_ThrowTypeError(ctx, "Spread syntax requires ...iterable[Symbol.iterator] to be a function");
    if (site.b && site.in_function && site.op == OP_call_constructor)
        return JS_ThrowTypeError(ctx, "Type error");
    if (JS_IsObject(val))
        return JS_ThrowTypeError(ctx, "{} is not iterable");
    if (JS_IsBool(val))
        return JS_ThrowTypeError(ctx, "%s is not iterable", JS_VALUE_GET_BOOL(val) ? "true" : "false");
    if (JS_IsSymbol(val) || JS_IsBigInt(val))
        return JS_ThrowTypeError(ctx, "value is not iterable");
    return JS_ThrowTypeError(ctx, "number is not iterable");
}

/// Destructuring checks for null and undefined in bytecode (BytecodeGeneratorForms.c), so JS_ToObject() only throws the non-object error.
static JSValue js_throw_to_object(JSContext *ctx, JSValueConst val)
{
    return js_throw_not_an_object(ctx, val, JS_ATOM_NULL);
}

/// "Symbol(description)", protected.
JSValue js_symbol_descriptive_string(JSGlobalObject *ctx, JSValue symbol)
{
    JSAtom atom = js_symbol_to_atom(ctx, symbol);
    JSValue description = JS_AtomToString(ctx, atom);
    return JS_IsException(description) ? description : JS_ConcatString3(ctx, "Symbol(", description, ")");
}
void throwTDZErrorForName(JSGlobalObject *ctx, JSValue name)
{
    if (name == ValueEmpty) {
        JS_ThrowReferenceError(ctx, "'super()' must be called in derived constructor before accessing |this| or returning non-object.");
        return;
    }
    const char *letters = js_is_string(name) ? JS_ToCString(ctx, name) : NULL;
    if (js_is_string(name) && !letters)
        return;
    throwTDZError(ctx, letters);
    JS_FreeCString(ctx, letters);
}
bool JSAtom_isEmptyText(JSAtom name) { return name == JS_ATOM_empty_string; }
void throwTypeErrorWithAtom(JSGlobalObject *ctx, JSAtom message)
{
    JSValue text = JS_AtomToString(ctx, message);
    if (JS_IsException(text))
        return;
    throwErrorWithText(ctx, ErrorType_TypeError, text);
    JS_FreeValue(ctx, text);
}
/// The function in C that runs, by its own `name`; a getter without the word in front.
static void js_get_builtin_name(JSContext *ctx, char *buf, size_t size)
{
    JSWalk walk = js_walk_begin(ctx->rt);
    buf[0] = 0;
    JSValue name = walk.frame && JS_IsObject(walk.function) ? js_function_name_text(ctx, JSValue_asCell(walk.function)) : JS_UNDEFINED;
    const char *letters = JS_IsUndefined(name) ? NULL : JS_ToCString(ctx, name);
    if (letters)
        js__pstrcpy(buf, size, strncmp(letters, "get ", 4) ? letters : letters + 4);
    JS_FreeCString(ctx, letters);
    JS_FreeValue(ctx, name);
}
