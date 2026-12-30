/// The tests of the specification of WebAssembly, `wasm_spec/`. Four threads with a runtime each take the files in turn.
#include "../engine/quickjs.c"
#include "spec.h"
#include <pthread.h>

/// With a collection at every allocation only the small files end in time.
#ifdef FORCE_GC_AT_MALLOC
#define LARGEST 2500
#define FILES 15
#define CLAIMS 108
#define ABOUT_TEXT 20
#else
#define LARGEST INT_MAX
#define FILES 148
#define CLAIMS 52887
#define ABOUT_TEXT 1091
#endif

/// Claims that do not hold, and have to go on not to, because the module is accepted and not for another reason: WebAssembly 3.0 lets a constant expression read a constant global of its own module, and the
/// stock `bun` and node.js do too.
static const struct { const char *name; int count; const char *reason; } exceptions[] = {
    { "data.wast", 2, "\"unknown global\"" },
    { "elem.wast", 2, "\"unknown global\"" },
    { "global.wast", 2, "\"unknown global\"" },
};

static int next_file, files_run, claims_held, about_text, mistakes;
static pthread_mutex_t said = PTHREAD_MUTEX_INITIALIZER;

static JSValue spec_read(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int i = JS_VALUE_GET_INT(argv[0]);
    FILE *file = fopen(files[i].path, "rb");
    char *text = (malloc)(files[i].size + 1);
    JSValue bytes = JS_ThrowTypeError(ctx, "cannot read %s", files[i].path);

    if (file && text && fread(text, 1, files[i].size + 1, file) == files[i].size) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        bytes = JS_NewArrayBufferCopy(ctx, (const uint8_t *)text, files[i].size);
    }
    if (file)
        fclose(file);
    (free)(text);
    return bytes;
}

static int spec_number(JSContext *ctx, JSValueConst object, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, object, name);
    int number = JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : -1;
    JS_FreeValue(ctx, value);
    return number;
}

/// Compares what a file gave with what is known about it.
static void judge(JSContext *ctx, const char *name, JSValueConst result)
{
    JSValue failed = JS_GetPropertyStr(ctx, result, "failed");
    int held = spec_number(ctx, result, "passed"), count = spec_number(ctx, failed, "length"), known = 0;
    const char *reason = NULL;

    for (size_t i = 0; i < countof(exceptions); i++)
        if (!strcmp(exceptions[i].name, name))
            known = exceptions[i].count, reason = exceptions[i].reason;
    pthread_mutex_lock(&said);
    files_run++;
    claims_held += held;
    about_text += spec_number(ctx, result, "skipped");
    if (count != known) {
        printf("FAIL %s: %d claims do not hold, %d are known\n", name, count, known);
        mistakes++;
    }
    for (int i = 0; i < count; i++) {
        JSValue line = JS_GetPropertyUint32(ctx, failed, i);
        const char *text = JS_ToCString(ctx, line);
        if (!reason || !text || strncmp(text, "threw nothing |", 15) || !strstr(text, reason)) {
            printf("FAIL %s: %s\n", name, text ? text : "?");
            mistakes++;
        }
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, line);
    }
    pthread_mutex_unlock(&said);
    JS_FreeValue(ctx, failed);
}

static void *run_files(void *opaque)
{
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(ctx), result;
    int i;

    JS_SetMaxStackSize(rt, 12 << 20);
    JS_SetPropertyStr(ctx, global, "read", JS_NewCFunction(ctx, spec_read, "read", 1));
    JS_FreeValue(ctx, global);
    result = JS_Eval(ctx, (const char *)wast_js, sizeof(wast_js) - 1, "wast.js", JS_EVAL_TYPE_GLOBAL);
    while (!JS_IsException(result) && (i = __atomic_fetch_add(&next_file, 1, __ATOMIC_RELAXED)) < countof(files)) {
        char source[300];
        if (files[i].size > LARGEST)
            continue;
        snprintf(source, sizeof(source), "{ const bytes = new Uint8Array(read(%d)); let text = '';"
                 " for (let i = 0; i < bytes.length; i += 8192) text += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192)); runWast(text) }", i);
        JS_FreeValue(ctx, result);
        result = JS_Eval(ctx, source, strlen(source), "file.js", JS_EVAL_TYPE_GLOBAL);
        if (!JS_IsException(result))
            judge(ctx, strrchr(files[i].path, '/') + 1, result);
    }
    if (JS_IsException(result)) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        pthread_mutex_lock(&said);
        printf("FAIL threw %s\n", text ? text : "?");
        mistakes++;
        pthread_mutex_unlock(&said);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, result);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return NULL;
}

int main(void)
{
    pthread_t threads[4];
    pthread_attr_t attributes;

    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 16 << 20);
    for (int i = 0; i < countof(threads); i++)
        if (pthread_create(&threads[i], &attributes, run_files, NULL))
            return 1;
    for (int i = 0; i < countof(threads); i++)
        pthread_join(threads[i], NULL);
    if (files_run != FILES || claims_held != CLAIMS || about_text != ABOUT_TEXT) {
        printf("FAIL not everything was run: %d files of %d, %d claims of %d, %d about the text format of %d\n", files_run, FILES, claims_held, CLAIMS, about_text, ABOUT_TEXT);
        mistakes++;
    }
    printf("%d files, %d claims hold, %d failures\n", files_run, claims_held, mistakes);
    return mistakes != 0;
}
