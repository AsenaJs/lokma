/// The operators with borrowed values, called by themselves and compared with the instructions of the interpreter on every pair of `operator_values.js`; and that they give back what they borrowed.
/// Usage: operator_values <operator_values.js> <operator_values.sums> <slice> <of how many>
#include "../../engine/quickjs.c"

static JSValue held(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return js_int32(JS_VALUE_HAS_REF_COUNT(argv[0]) ? JS_REF_COUNT(JS_VALUE_GET_PTR(argv[0])) : -1);
}

static JSValue collected(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JS_RunGC(JS_GetRuntime(ctx));
    return JS_UNDEFINED;
}

static JSValue printed(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    if (!strncmp(text, "WRONG", 5) || strstr(text, " cases, "))
        puts(text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue asked(int answer, int turned) { return answer < 0 ? JS_EXCEPTION : js_bool(answer ^ turned); }

static JSValue borrowed(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    static const struct { const char *text; int op; } arithmetic[] = { { "-", OP_sub }, { "*", OP_mul }, { "/", OP_div }, { "%", OP_mod }, { "**", OP_pow } },
        logic[] = { { "&", OP_and }, { "|", OP_or }, { "^", OP_xor }, { "<<", OP_shl }, { ">>", OP_sar } },
        order[] = { { "<", OP_lt }, { "<=", OP_lte }, { ">", OP_gt }, { ">=", OP_gte } },
        single[] = { { "u-", OP_neg }, { "u+", OP_plus }, { "++", OP_inc }, { "--", OP_dec } };
    JSValueConst left = argv[1], right = argv[2];
    char op[16];
    const char *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    snprintf(op, sizeof(op), "%s", text);
    JS_FreeCString(ctx, text);
    for (size_t i = 0; i < countof(arithmetic); i++)
        if (!strcmp(op, arithmetic[i].text))
            return js_binary_arith_values(ctx, left, right, arithmetic[i].op);
    for (size_t i = 0; i < countof(logic); i++)
        if (!strcmp(op, logic[i].text))
            return js_binary_logic_values(ctx, left, right, logic[i].op);
    for (size_t i = 0; i < countof(order); i++)
        if (!strcmp(op, order[i].text))
            return asked(js_compare_values(ctx, left, right, order[i].op), 0);
    for (size_t i = 0; i < countof(single); i++)
        if (!strcmp(op, single[i].text))
            return js_unary_arith_value(ctx, left, single[i].op);
    if (!strcmp(op, "+"))
        return js_add_values(ctx, left, right);
    if (!strcmp(op, ">>>"))
        return js_shr_values(ctx, left, right);
    if (!strcmp(op, "~"))
        return js_not_value(ctx, left);
    if (!strcmp(op, "p++") || !strcmp(op, "p--")) {
        JSValue pair[2];
        pair[0] = JS_ToNumeric(ctx, left);
        if (JS_IsException(pair[0]))
            return JS_EXCEPTION;
        pair[1] = js_unary_arith_value(ctx, pair[0], op[1] == '+' ? OP_inc : OP_dec);
        if (JS_IsException(pair[1])) {
            JS_FreeValue(ctx, pair[0]);
            return JS_EXCEPTION;
        }
        return JS_NewArrayFrom(ctx, 2, pair);
    }
    if (!strcmp(op, "typeof"))
        return JS_AtomToString(ctx, js_operator_typeof(ctx, left));
    if (!strcmp(op, "==") || !strcmp(op, "!="))
        return asked(js_equal_values(ctx, left, right), op[0] == '!');
    if (!strcmp(op, "===") || !strcmp(op, "!=="))
        return js_bool(js_strict_eq(ctx, left, right) ^ (op[0] == '!'));
    if (!strcmp(op, "in"))
        return asked(js_in_values(ctx, left, right), 0);
    if (!strcmp(op, "instanceof"))
        return asked(JS_IsInstanceOf(ctx, left, right), 0);
    if (!strcmp(op, "delete") || !strcmp(op, "strict delete"))
        return asked(js_delete_value(ctx, left, right, op[0] == 's' ? JS_PROP_THROW : 0), 0);
    return JS_ThrowInternalError(ctx, "the test does not know %s", op);
}

static size_t read_whole(const char *path, char *text, size_t room)
{
    FILE *file = fopen(path, "rb");
    size_t length = file ? fread(text, 1, room - 1, file) : 0;
    if (file)
        fclose(file);
    return length < room - 1 ? length : 0;
}

int main(int argc, char **argv)
{
    static char text[1 << 16], known[1 << 14];
    size_t length, known_length;
    if (argc != 5 || !(length = read_whole(argv[1], text, sizeof(text))) || !(known_length = read_whole(argv[2], known, sizeof(known))))
        return 2;
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(ctx), slice = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, slice, 0, js_int32(atoi(argv[3])));
    JS_SetPropertyUint32(ctx, slice, 1, js_int32(atoi(argv[4])));
    JS_SetPropertyStr(ctx, global, "slice", slice);
    JS_SetPropertyStr(ctx, global, "known", JS_NewStringLen(ctx, known, known_length));
    JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, printed, "print", 1));
    JS_SetPropertyStr(ctx, global, "count", JS_NewCFunction(ctx, held, "count", 1));
    JS_SetPropertyStr(ctx, global, "collect", JS_NewCFunction(ctx, collected, "collect", 0));
    JS_SetPropertyStr(ctx, global, "borrowed", JS_NewCFunction(ctx, borrowed, "borrowed", 3));
    JS_FreeValue(ctx, global);
    JSValue result = JS_Eval(ctx, text, length, "operator_values.js", JS_EVAL_TYPE_GLOBAL);
    int failed = JS_IsException(result);
    if (failed) {
        JSValue error = JS_GetException(ctx);
        const char *said = JS_ToCString(ctx, error);
        printf("%s\n", said ? said : "an exception without a text");
        JS_FreeCString(ctx, said);
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, result);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return failed;
}
