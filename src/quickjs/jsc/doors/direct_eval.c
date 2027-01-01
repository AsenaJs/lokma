/// eval() of interpreter/Interpreter.cpp (two-clause BSD): what `eval(...)` in a text does. In the unit of the engine, with the questions of the host that today's JS_EvalObject() asks.
/// The short way for a text that is JSON (LiteralParser) is left out: no program sees it.
#include "Interpreter.h"
#include "EvalExecutable.h"
#include "JSString.h"

/// ValueEmpty without an exception: the callee is not the eval of the realm. The result is not protected.
JSValue Interpreter_directEval(CallFrame *calleeFrame, JSValue thisValue, JSScope *callerScopeChain, CodeBlock *callerBaselineCodeBlock, BytecodeIndex bytecodeIndex, uint32_t lexicallyScopedFeatures)
{
    JSContext *ctx = callerBaselineCodeBlock->globalObject;
    (void)lexicallyScopedFeatures;
    if (calleeFrame->callee != ctx->eval_obj)
        return ValueEmpty;
    if (calleeFrame->argumentCountIncludingThis < 2)
        return ValueUndefined;
    JSValue program = calleeFrame->arguments[0], code = JS_UNDEFINED;
    if (!JS_IsString(program)) {
        code = js_get_code_for_eval(ctx, program);
        if (JS_IsException(code))
            return ValueEmpty;
        if (JS_IsUndefined(code))
            return program;
        program = code;
    }
    JSValue result = ValueEmpty;
    JSCompileInfo info = { .type = JS_COMPILE_DIRECT_EVAL, .code_string = program, .body_string = program, .body_arg = calleeFrame->arguments[0] };
    StringImpl *source = js_ensure_can_compile(ctx, &info) ? NULL : JSString_value(ctx, (JSString *)(void *)JSValue_asCell(program));
    if (!source)
        goto done;
    StringImpl_ref(source);
    FunctionExecutable *eval = DirectEvalCodeCache_get(callerBaselineCodeBlock, source, bytecodeIndex);
    if (!eval) {
        size_t length;
        const char *text = JS_ToCStringLen(ctx, &length, program);
        const bool mayHaveTemplate = text && memchr(text, '`', length);
        UnlinkedCodeBlock *unlinked = text ? UnlinkedCode_generateForDirectEval(ctx, text, length, callerBaselineCodeBlock->unlinkedCode, callerScopeChain) : NULL;
        JS_FreeCString(ctx, text);
        if (unlinked) {
            eval = ScriptExecutable_create(ctx, EvalCode, unlinked);
            Heap_unprotectCell(ctx->rt, &unlinked->cell);
            if (!mayHaveTemplate)
                DirectEvalCodeCache_set(ctx->rt, callerBaselineCodeBlock, source, bytecodeIndex, eval);
        }
    }
    StringImpl_deref(ctx->rt, source);
    if (eval) {
        result = Interpreter_executeEval(ctx, eval, thisValue, callerScopeChain);
        if (result == ValueException)
            result = ValueEmpty;
        else
            Heap_unprotect(ctx->rt, result);
    }
done:
    if (code != JS_UNDEFINED)
        JS_FreeValue(ctx, code);
    return result;
}
