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
/// The global object of a whole Lokma answers for some names itself, and so does this one: `hostWord` is another number each time that somebody asks.
static int host_words;
static int host_name(JSContext *ctx, JSPropertyDescriptor *found, JSValueConst object, JSAtom name)
{
    const char *text = JS_AtomToCString(ctx, name);
    const bool is_it = text && !strcmp(text, "hostWord");

    JS_FreeCString(ctx, text);
    if (is_it && found)
        *found = (JSPropertyDescriptor){ JS_PROP_C_W_E, JS_NewInt32(ctx, ++host_words), JS_UNDEFINED, JS_UNDEFINED };
    return is_it;
}
static void answer_for_names(JSContext *ctx, JSValueConst global)
{
    static const JSClassExoticMethods methods = { .get_own_property = host_name };
    static const JSClassDef class = { "Global", .exotic = (JSClassExoticMethods *)&methods };
    static JSClassID id;
    JSObject *p = JS_VALUE_GET_OBJ(global);

    JS_NewClassID(rt, &id);
    if (!JS_IsRegisteredClass(rt, id))
        JS_NewClass(rt, id, &class);
    if (js_shape_prepare_update(ctx, p, NULL))
        abort();
    p->shape->answers_names = 1;
    p->class_id = id;
    p->is_exotic = true;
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
    answer_for_names(of, global);
    JS_FreeValue(of, global);
    return of;
}
