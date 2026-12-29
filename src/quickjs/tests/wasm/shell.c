/// Runs scripts with the plain engine, to compare it with the stock `bun`: `print`, `read`, `now` and `memory` are all that they have. LIMIT_BYTES is the limit of
/// memory, STACK_BYTES that of the stack.
#include "../../engine/quickjs.c"

static JSValue shell_print(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);
        if (!text)
            return JS_EXCEPTION;
        printf("%s%s", i ? " " : "", text);
        JS_FreeCString(ctx, text);
    }
    printf("\n");
    fflush(stdout);
    return JS_UNDEFINED;
}

static JSValue shell_now(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return js_float64(time.tv_sec * 1e3 + time.tv_nsec / 1e6);
}

static JSValue shell_memory(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_RunGC(ctx->rt);
    return js_float64(ctx->rt->malloc_state.malloc_size);
}

/// The content of a file, or NULL if there is anything wrong with it.
static char *shell_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    size_t room = 1 << 16, got;
    char *text = file ? (malloc)(room + 1) : NULL;

    *size = 0;
    while (text && (got = fread(text + *size, 1, room - *size, file)) > 0) {
        if ((*size += got) == room) {
            char *larger = room > SIZE_MAX / 4 ? NULL : (realloc)(text, (room *= 2) + 1);
            if (!larger)
                (free)(text);
            text = larger;
        }
    }
    if (text && ferror(file)) {
        (free)(text);
        text = NULL;
    }
    if (text)
        text[*size] = 0;
    if (file)
        fclose(file);
    return text;
}

/// The bytes of a file as an ArrayBuffer.
static JSValue shell_read(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    const char *path = JS_ToCString(ctx, argv[0]);
    size_t size;
    char *text;
    JSValue bytes;

    if (!path)
        return JS_EXCEPTION;
    text = shell_file(path, &size);
    bytes = text ? JS_NewArrayBufferCopy(ctx, (const uint8_t *)text, size) : JS_ThrowTypeError(ctx, "cannot read %s", path);
    (free)(text);
    JS_FreeCString(ctx, path);
    return bytes;
}

static bool shell_failed(JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    printf("uncaught %s\n", text ? text : "?");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
    return true;
}

int main(int argc, char **argv)
{
    JSRuntime *rt = JS_NewRuntime();
    const char *limit = getenv("LIMIT_BYTES"), *stack = getenv("STACK_BYTES");
    bool failed = false;
    JSContext *ctx, *other;
    JSValue global;

    if (!rt)
        return 1;
    if (limit)
        JS_SetMemoryLimit(rt, strtoull(limit, NULL, 10));
    if (stack)
        JS_SetMaxStackSize(rt, strtoull(stack, NULL, 10));
    ctx = JS_NewContext(rt);
    if (!ctx) {
        printf("no memory for a realm\n");
        JS_FreeRuntime(rt);
        return 1;
    }
    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, shell_print, "print", 1));
    JS_SetPropertyStr(ctx, global, "now", JS_NewCFunction(ctx, shell_now, "now", 0));
    JS_SetPropertyStr(ctx, global, "read", JS_NewCFunction(ctx, shell_read, "read", 1));
    JS_SetPropertyStr(ctx, global, "memory", JS_NewCFunction(ctx, shell_memory, "memory", 0));
    JS_FreeValue(ctx, global);
    for (int i = 1; i < argc && !failed; i++) {
        size_t size;
        char *text = shell_file(argv[i], &size);
        if (!text) {
            printf("cannot read %s\n", argv[i]);
            failed = true;
            break;
        }
        JSValue result = JS_Eval(ctx, text, size, argv[i], JS_EVAL_TYPE_GLOBAL);
        (free)(text);
        failed = JS_IsException(result) && shell_failed(ctx);
        JS_FreeValue(ctx, result);
        for (int status; !failed && (status = JS_ExecutePendingJob(rt, &other)) != 0;)
            failed = status < 0 && shell_failed(other);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return failed;
}
