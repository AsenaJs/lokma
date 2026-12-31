/// What only the tests of modules call: a module leaves the list of its realm, and the doors that `mock.module` uses, asked from C. In the unit of the engine.
#include "JSModuleNamespaceObject.h"

void JS_ForgetModule(JSContext *ctx, JSModuleDef *m) { js_free_module_def(ctx, m); }

#define EXPECT(x) do { if (!(x)) { printf("modules_testing.c:%d: %s\n", __LINE__, #x); return 1; } } while (0)
static JSValue answer(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) { (void)self, (void)argc, (void)argv; static int asked; return JS_NewInt32(ctx, 100 + asked++); }
static int initHost(JSContext *ctx, JSModuleDef *m) { return JS_SetModuleExport(ctx, m, "first", JS_NewInt32(ctx, 1)); }
static JSModuleDef *runText(JSContext *ctx, const char *name, const char *text)
{
    JSValue m = JS_Eval(ctx, text, strlen(text), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(m))
        return NULL;
    JS_FreeValue(ctx, JS_EvalFunction(ctx, m));
    JSContext *whose;
    while (JS_ExecutePendingJob(ctx->rt, &whose) > 0)
        ;
    return JS_VALUE_GET_PTR(m);
}
static bool says(JSContext *ctx, const char *script, const char *expected)
{
    JSValue v = JS_Eval(ctx, script, strlen(script), "ask.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(v))
        v = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, v);
    bool isRight = text && !strcmp(text, expected);
    if (!isRight)
        printf("%s: %s, not %s\n", script, text ? text : "?", expected);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, v);
    return isRight;
}
/// An export that comes late and one of another module that is let go: nothing but the module and the namespace object holds their variables.
static __attribute__((noinline)) bool makeHidden(JSContext *ctx, JSModuleDef *host, JSObject *namespace_, JSAtom name, JSAtom replaced)
{
    JSBinding late, foreign;
    JSModuleDef *other = JS_NewCModule(ctx, "/other", initHost);
    if (!other || !js_binding_make_export(ctx, host, name, name, JS_UNDEFINED, &late) || !js_binding_make_export(ctx, other, name, name, JS_UNDEFINED, &foreign))
        return false;
    js_binding_set(ctx, late, JS_NewString(ctx, "hidden one"));
    js_binding_set(ctx, foreign, JS_NewString(ctx, "of another module"));
    js_free_module_def(ctx, other);
    return !js_property_bind(ctx, namespace_, replaced, foreign);
}
static __attribute__((noinline, no_sanitize("address"))) void wipeStack(void)
{
    volatile char rubbish[65536];
    for (size_t i = 0; i < sizeof rubbish; i++)
        rubbish[i] = 0;
}
int testHostModules(JSRuntime *rt, JSContext *ctx)
{
    JSBinding binding, late, live;
    JSModuleDef *holder, *host = JS_NewCModule(ctx, "/host", initHost);
    int index;
    EXPECT(host && !JS_AddModuleExport(ctx, host, "first") && !JS_AddModuleExport(ctx, host, "second"));
    JSAtom first = JS_NewAtom(ctx, "first"), third = JS_NewAtom(ctx, "third"), alive = JS_NewAtom(ctx, "alive");
    EXPECT(!js_export_binding(ctx, host, first, &binding));
    EXPECT(runText(ctx, "/user", "import { first, second } from '/host'; import * as ns from '/host'; globalThis.read = () => first + ':' + second + ':' + ns.first; read(); read();"));
    EXPECT(says(ctx, "read()", "1:undefined:1"));
    EXPECT(js_export_binding(ctx, host, first, &binding) && !js_binding_is_live(binding) && js_binding_get(binding) == JSValue_fromInt32(1));
    js_binding_set(ctx, binding, JS_NewString(ctx, "mocked"));
    Heap_collectNow(rt, CollectionScope_Full);
    EXPECT(says(ctx, "read()", "mocked:undefined:mocked"));
    js_binding_set(ctx, binding, ValueEmpty);
    EXPECT(says(ctx, "read()", "ReferenceError: Cannot access 'first' before initialization."));
    js_binding_set(ctx, binding, JS_NewInt32(ctx, 5));
    EXPECT(!js_export_binding(ctx, host, third, &late));
    EXPECT(js_binding_make_export(ctx, host, third, third, JS_UNDEFINED, &late));
    js_binding_set(ctx, late, JS_NewString(ctx, "third"));
    EXPECT(js_binding_make_export(ctx, host, alive, alive, JS_NewCFunction(ctx, answer, "answer", 0), &live) && js_binding_is_live(live) && js_binding_get(live) == ValueEmpty);
    Heap_collectNow(rt, CollectionScope_Full);
    EXPECT(js_resolve_binding(ctx, host, third, &late, &holder, &index) && holder == host && index == 2);
    EXPECT(runText(ctx, "/later", "import { third, alive } from '/host'; globalThis.later = () => third + ':' + alive; later(); eval('alive');"));
    EXPECT(says(ctx, "later()", "third:102") && says(ctx, "later()", "third:103"));
    js_binding_set(ctx, late, JS_NewString(ctx, "3"));
    EXPECT(says(ctx, "later() + read()", "3:1045:undefined:5"));
    JSValue ns = JS_GetModuleNamespace(ctx, host);
    EXPECT(js_property_binding(JS_VALUE_GET_OBJ(ns), first, &binding) && binding.environment != late.environment);
    js_property_bind(ctx, JS_VALUE_GET_OBJ(ns), first, late);
    EXPECT(says(ctx, "read()", "5:undefined:3"));
    JSAtom hidden = JS_NewAtom(ctx, "hidden");
    EXPECT(makeHidden(ctx, host, JS_VALUE_GET_OBJ(ns), hidden, first));
    for (int i = 0; i < 3; i++) {
        wipeStack();
        Heap_collectNow(rt, CollectionScope_Full);
        JS_FreeValue(ctx, JS_NewArray(ctx));
    }
    EXPECT(js_export_binding(ctx, host, hidden, &binding));
    JSValue value = js_dup(js_binding_get(binding));
    const char *text = JS_ToCString(ctx, value);
    EXPECT(text && !strcmp(text, "hidden one"));
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, value);
    EXPECT(says(ctx, "read()", "5:undefined:of another module"));
    JS_FreeAtom(ctx, hidden);
    JS_FreeValue(ctx, ns);
    JS_FreeAtom(ctx, first);
    JS_FreeAtom(ctx, third);
    JS_FreeAtom(ctx, alive);
    puts("the doors of modules: right");
    return 0;
}
