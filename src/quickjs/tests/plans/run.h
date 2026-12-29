/// What the programs in this folder find in their realm.
enum { MOST_REALMS = 200 };
/// What the scripts of a run have printed, line by line, and which of them say that no plan has answered where one should have.
typedef struct Printed {
    char *text;
    size_t length, room;
} Printed;
static Printed printed[2], silent;
static int run_index;
static JSContext *realms[MOST_REALMS];
static int realm_count;

static void print_to(Printed *to, const char *text)
{
    size_t length = strlen(text);
    if (to->length + length + 2 > to->room) {
        to->room = (to->length + length + 2) * 2;
        to->text = realloc(to->text, to->room);
    }
    memcpy(to->text + to->length, text, length);
    to->length += length;
    to->text[to->length++] = '\n';
    to->text[to->length] = 0;
}
static JSValue js_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int is_silent)
{
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);
        if (!text)
            return JS_EXCEPTION;
        print_to(is_silent ? &silent : &printed[run_index], text);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}
static JSValue js_script(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    JSValue v = JS_Eval(ctx, text, strlen(text), "script.js", JS_EVAL_TYPE_GLOBAL);
    JS_FreeCString(ctx, text);
    return v;
}
static JSValue js_answers(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) { return JS_NewInt64(ctx, answers_so_far()); }
static JSContext *new_realm(void);
static JSValue js_realm(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (realm_count == MOST_REALMS)
        return JS_ThrowRangeError(ctx, "too many realms");
    return JS_GetGlobalObject(realms[realm_count++] = new_realm());
}
static JSContext *new_realm(void)
{
    JSContext *of = lk_context_create(rt, (void *)0x1234567890ull);
    JSValue global = JS_GetGlobalObject(of);
    JS_SetPropertyStr(of, global, "print", JS_NewCFunctionMagic(of, js_print, "print", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(of, global, "silent", JS_NewCFunctionMagic(of, js_print, "silent", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(of, global, "script", JS_NewCFunction(of, js_script, "script", 1));
    JS_SetPropertyStr(of, global, "realm", JS_NewCFunction(of, js_realm, "realm", 0));
    JS_SetPropertyStr(of, global, "answers", JS_NewCFunction(of, js_answers, "answers", 0));
    JS_FreeValue(of, global);
    return of;
}
