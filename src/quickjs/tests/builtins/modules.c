#include "../harness.h"
#include "../../glue/builtins.c"
#include "promise.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSValue standins;

/// What tests/builtins/standins.js defines under `name`, or a function that says that nobody does.
static JSValue standin(JSContext *ctx, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, standins, name);
    if (!JS_IsUndefined(value))
        return value;
    JSValue missing = JS_GetPropertyStr(ctx, standins, "missing");
    JSValue text = JS_NewString(ctx, name);
    value = JS_Call(ctx, missing, JS_UNDEFINED, 1, vc(&text));
    JS_FreeValue(ctx, text);
    JS_FreeValue(ctx, missing);
    return value;
}

static LkValue standin_value(JSContext *ctx, const char *name)
{
    return lk_own(ctx, standin(ctx, name));
}

static LkValue standin_call(JSContext *ctx, LkCallFrame *frame, const char *name)
{
    return lk_call(ctx, lk_own(ctx, standin(ctx, name)), frame->this_value, frame->argc, frame->argv);
}

#define VALUE(symbol) \
    LkValue symbol(JSContext *ctx) { return standin_value(ctx, #symbol); }
#define FUNCTION(symbol) \
    LkValue symbol(JSContext *ctx, LkCallFrame *frame) { return standin_call(ctx, frame, #symbol); }

#include "standins.inc"

static void print_error(const char *what)
{
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    JSValue stack = JS_GetPropertyStr(ctx, error, "stack");
    const char *trace = JS_ToCString(ctx, stack);
    fprintf(stderr, "%s: %s\n%s\n", what, text ? text : "?", trace ? trace : "");
    JS_FreeCString(ctx, trace);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, error);
    failures++;
}

static void compile(const LkBuiltin *builtin)
{
    JSValue code = JS_Eval(ctx, builtin->text, builtin->length, builtin->name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    checks++;
    if (JS_IsException(code)) {
        print_error(builtin->name);
        return;
    }
    JSValue wrapper = JS_EvalFunction(ctx, code);
    if (!JS_IsFunction(ctx, wrapper)) {
        fprintf(stderr, "%s is no function\n", builtin->name);
        failures++;
    }
    JS_FreeValue(ctx, wrapper);
}

static JSValue load(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!name)
        return JS_EXCEPTION;
    int32_t id = lk_builtin_module_id(name, length);
    JSValue module = id < 0 ? JS_ThrowReferenceError(ctx, "there is no module %s", name) : builtins_module(ctx, id);
    JS_FreeCString(ctx, name);
    return module;
}

static JSValue print(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    fwrite(text, 1, length, stdout);
    putchar('\n');
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static char *read_file(const char *path, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        perror(path);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    *length = ftell(file);
    rewind(file);
    char *text = malloc(*length + 1);
    if (fread(text, 1, *length, file) != *length)
        exit(2);
    text[*length] = 0;
    fclose(file);
    return text;
}

static JSValue run_file(const char *path)
{
    size_t length;
    char *text = read_file(path, &length);
    JSValue result = JS_Eval(ctx, text, length, path, JS_EVAL_TYPE_GLOBAL);
    free(text);
    if (JS_IsException(result))
        print_error(path);
    return result;
}

/// Runs what waits in the queue of promises and in the one that standins.js has for `process.nextTick`.
static void run_waiting(void)
{
    bool more = true;
    while (more) {
        jobs();
        JSValue run = JS_GetPropertyStr(ctx, ctx->global_obj, "runTicks");
        JSValue result = JS_Call(ctx, run, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(ctx, run);
        if (JS_IsException(result))
            print_error("runTicks");
        more = JS_IsBool(result) && JS_VALUE_GET_BOOL(result);
        JS_FreeValue(ctx, result);
    }
}

/// `modules`: compiles every text. `modules <standins.js> <case.js>…`: runs the files in one context.
int main(int argc, char **argv)
{
    rt = lk_runtime_create(NULL);
    runtime = lk_runtime_of(rt);
    JS_SetMaxStackSize(rt, 4 << 20);
    ctx = lk_context_create(rt, NULL);
    size_t mark = lk_scope_open(runtime);
    if (!lk_builtins_init(ctx))
        print_error("lk_builtins_init");
    if (argc == 1) {
        for (uint32_t i = 0; i < lk_builtin_module_count; i++)
            compile(&lk_builtin_modules[i]);
        standins = JS_NewObject(ctx);
        for (uint32_t i = 0; i < lk_builtin_function_count; i++) {
            compile(&lk_builtin_functions[i]);
            LkValue made = lk_builtin_function(ctx, lk_builtin_functions[i].name);
            if (made == LK_EMPTY) {
                print_error(lk_builtin_functions[i].name);
            } else if (!JS_IsFunction(ctx, lk_decode(made))) {
                fprintf(stderr, "%s makes no function\n", lk_builtin_functions[i].name);
                failures++;
            }
        }
        JS_FreeValue(ctx, standins);
    } else {
        JS_SetPropertyStr(ctx, ctx->global_obj, "load", JS_NewCFunction(ctx, load, "load", 1));
        JS_SetPropertyStr(ctx, ctx->global_obj, "print", JS_NewCFunction(ctx, print, "print", 1));
        JS_SetPropertyStr(ctx, ctx->global_obj, "natives", lk_dup(lk_builtins_natives(ctx)));
        standins = run_file(argv[1]);
        for (int i = 2; i < argc; i++) {
            JS_FreeValue(ctx, run_file(argv[i]));
            run_waiting();
        }
        JS_FreeValue(ctx, standins);
    }
    lk_scope_close(runtime, mark);
    lk_context_destroy(ctx);
    int64_t left = lk_runtime_destroy(rt);
    if (left) {
        fprintf(stderr, "%lld objects are left at exit\n", (long long)left);
        failures++;
    }
    if (argc == 1)
        printf("%d texts compile\n", checks - failures);
    return failures ? 1 : 0;
}
