/// test262 on the new core, a part of main.c. A row of test262.py: how it runs (letters), the error that it has to throw or `-`, the files of the harness that it wants, its path. The realm that all
/// processes begin with has print, $262, assert.js and sta.js already; SUITE is the folder of test262. The answer is `ok`, or what was wrong.
static char Test262_said[256];
static const char *Test262_suite;
static bool Test262_loadingDependency;

#include "test262_host.c"

static JSValue Test262_print(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    const char *text = argc ? JS_ToCString(ctx, argv[0]) : NULL;
    if (text && !Host_self)
        snprintf(Test262_said, sizeof Test262_said, "%s", text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}
static JSValue Test262_gc(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    Heap_collectNow(JS_GetRuntime(ctx), CollectionScope_Full);
    return JS_UNDEFINED;
}
static JSValue Test262_detach(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_DetachArrayBuffer(ctx, argv[0]);
    return JS_NULL;
}
static JSValue Test262_evalScript(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    JSValue v = JS_Eval(ctx, text, length, "<evalScript>", JS_EVAL_TYPE_GLOBAL);
    JS_FreeCString(ctx, text);
    return v;
}
static JSValue Test262_createRealm(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    JSContext *other = JS_NewContext(JS_GetRuntime(ctx));
    JSValue made = Test262_make(other);
    JS_FreeContext(other);
    return made;
}
/// $262 of a realm, which also has `print` then.
static JSValue Test262_make(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx), it = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, Test262_print, "print", 1));
    JS_SetPropertyStr(ctx, it, "gc", JS_NewCFunction(ctx, Test262_gc, "gc", 0));
    JS_SetPropertyStr(ctx, it, "detachArrayBuffer", JS_NewCFunction(ctx, Test262_detach, "detachArrayBuffer", 1));
    JS_SetPropertyStr(ctx, it, "evalScript", JS_NewCFunction(ctx, Test262_evalScript, "evalScript", 1));
    JS_SetPropertyStr(ctx, it, "createRealm", JS_NewCFunction(ctx, Test262_createRealm, "createRealm", 0));
    JS_SetPropertyStr(ctx, it, "agent", Host_makeAgent(ctx));
    JS_SetPropertyStr(ctx, global, "$262", JS_DupValue(ctx, it));
    JS_SetPropertyStr(ctx, it, "global", global);
    return it;
}
/// False after an exception.
static bool Test262_include(JSContext *ctx, const char *name)
{
    char path[4096];
    size_t length;
    snprintf(path, sizeof path, "%s/harness/%s", Test262_suite, name);
    char *source = readFile(path, &length);
    JSValue v = JS_Eval(ctx, source, length, name, JS_EVAL_TYPE_GLOBAL);
    free(source);
    JS_FreeValue(ctx, v);
    return v != JS_EXCEPTION;
}
static void Test262_begin(JSContext *ctx, bool raw)
{
    JS_FreeValue(ctx, Test262_make(ctx));
    if (!raw)
        CHECK(Test262_include(ctx, "assert.js") && Test262_include(ctx, "sta.js"));
}
/// The name of what was thrown, and in `whole` the sentence.
static void Test262_thrown(JSContext *ctx, char *name, size_t size, char *whole, size_t wholeSize)
{
    JSValue error = JS_GetException(ctx);
    snprintf(name, size, "?");
    if (JS_IsObject(error)) {
        JSValue constructor = JS_GetPropertyStr(ctx, error, "constructor"), v = JS_IsObject(constructor) ? JS_GetPropertyStr(ctx, constructor, "name") : JS_UNDEFINED;
        const char *text = JS_ToCString(ctx, v);
        snprintf(name, size, "%s", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, v);
        JS_FreeValue(ctx, constructor);
    }
    const char *text = JS_ToCString(ctx, error);
    snprintf(whole, wholeSize, "%s", text ? text : "an error without a text");
    whole[strcspn(whole, "\n\t")] = 0;
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
}
/// Letters: s a strict program, m a module, a it ends with $DONE, r nothing but the file itself, n the thread may not block.
static void Test262_run(JSContext *ctx, const char *file, char *line, FILE *to)
{
    char *letters = strsep(&line, "\t"), *wanted = strsep(&line, "\t"), *includes = strsep(&line, "\t"), *path = line, name[200], whole[300];
    CHECK(path);
    if (strpbrk(letters, "lu")) {
        fputc(2, to);
        fputs("negative phase deferred", to);
        return;
    }
    fputc(0, to);
    JS_SetModuleLoaderFunc2(JS_GetRuntime(ctx), NULL, Test262_load, NULL, &Test262_loadingDependency);
    Test262_suite = getenv("SUITE");
    CHECK(Test262_suite);
    Test262_begin(ctx, strchr(letters, 'r') != NULL);
    for (char *each; (each = strsep(&includes, ","));)
        if (*each && !Test262_include(ctx, each)) {
            Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
            fprintf(to, "harness %s: %s", each, whole);
            return;
        }
    JS_SetCanBlock(JS_GetRuntime(ctx), !strchr(letters, 'n'));
    static const char strict[] = "\"use strict\";\n";
    size_t length, before = strchr(letters, 's') ? sizeof strict - 1 : 0;
    char *text = readFile(path, &length), *source = malloc(before + length + 1);
    CHECK(source);
    memcpy(source, strict, before);
    memcpy(source + before, text, length);
    source[before + length] = 0;
    free(text);
    int type = strchr(letters, 'm') ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL;
    bool checkPhase = strpbrk(letters, "pt") != NULL;
    Test262_loadingDependency = false;
    JSValue v = JS_Eval(ctx, source, before + length, path, type | (checkPhase ? JS_EVAL_FLAG_COMPILE_ONLY : 0));
    free(source);
    if (strchr(letters, 'p') && Test262_loadingDependency && JS_IsException(v)) {
        Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
        fprintf(to, "dependency failed after parsing: %s", whole);
        return;
    }
    if (checkPhase && strchr(letters, 't')) {
        if (JS_IsException(v)) {
            Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
            fprintf(to, "compile failed before runtime: %s", whole);
            return;
        }
        v = JS_EvalFunction(ctx, v);
        if (type == JS_EVAL_TYPE_MODULE && JS_IsException(v)) {
            Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
            fprintf(to, "module failed before evaluation: %s", whole);
            return;
        }
    }
    bool isThrown = v == JS_EXCEPTION;
    if (isThrown)
        Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
    JSContext *whose;
    int pending;
    while ((pending = JS_ExecutePendingJob(JS_GetRuntime(ctx), &whose)) > 0)
        ;
    if (!Host_end()) {
        JS_FreeValue(ctx, v);
        fputs("agent failed", to);
        return;
    }
    if (pending < 0) {
        Test262_thrown(whose ? whose : ctx, name, sizeof name, whole, sizeof whole);
        JS_FreeValue(ctx, v);
        fprintf(to, "job threw %s", whole);
        return;
    }
    if (!isThrown && !strchr(letters, 'p') && strchr(letters, 'm') && JS_PromiseState(ctx, v) == JS_PROMISE_REJECTED) {
        JS_Throw(ctx, JS_PromiseResult(ctx, v));
        Test262_thrown(ctx, name, sizeof name, whole, sizeof whole);
        isThrown = true;
    }
    JS_FreeValue(ctx, v);
    if (*wanted != '-')
        !isThrown ? fprintf(to, "no %s", wanted) : strcmp(name, wanted) ? fprintf(to, "%s instead of %s: %s", name, wanted, whole) : fputs("ok", to);
    else if (isThrown)
        fprintf(to, "throws %s", whole);
    else if (strchr(letters, 'a') && strcmp(Test262_said, "Test262:AsyncTestComplete"))
        fprintf(to, "async failure: %s", *Test262_said ? Test262_said : "$DONE was not called");
    else
        fputs("ok", to);
}
