typedef struct MemoryRow { const char *name; size_t count, bytes; } MemoryRow;
static int Memory_larger(const void *a, const void *b)
{
    size_t left = ((const MemoryRow *)a)->bytes, right = ((const MemoryRow *)b)->bytes;
    return (left < right) - (left > right);
}

static char *Memory_read(const char *path, size_t *length)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    char *text = NULL;
    size_t size = 0;
    FILE *sink = open_memstream(&text, &size);
    if (!sink) {
        fclose(f);
        return NULL;
    }
    char block[8192];
    bool failed = false;
    for (size_t n; (n = fread(block, 1, sizeof block, f));)
        if (fwrite(block, 1, n, sink) != n) {
            failed = true;
            break;
        }
    failed |= ferror(f) != 0;
    failed |= fclose(f) != 0;
    failed |= fclose(sink) != 0;
    if (failed) {
        free(text);
        return NULL;
    }
    *length = size;
    return text;
}

static JSModuleDef *Memory_load(JSContext *ctx, const char *path, void *opaque, JSValueConst attributes)
{
    size_t length;
    char *text = Memory_read(path, &length);
    if (!text) {
        JS_ThrowReferenceError(ctx, "no module %s", path);
        return NULL;
    }
    JSValue made = JS_Eval(ctx, text, length, path, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(text);
    if (JS_IsException(made))
        return NULL;
    JSModuleDef *module = JS_VALUE_GET_PTR(made);
    JS_FreeValue(ctx, made);
    return module;
}
