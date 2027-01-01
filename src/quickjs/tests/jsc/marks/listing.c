/// Compiles every file that is named on its input and writes a line for each: how it was read, the bytes of its compiled form and
/// their hash, or the error. Two engines that compile alike write the same lines. `listing count` compiles and writes nothing,
/// `listing dump` lists all instructions if it was built with ENABLE_DUMPS.
#include LISTING_ENGINE

static uint64_t hash_bytes(const uint8_t *bytes, size_t size)
{
    uint64_t hash = 0xcbf29ce484222325;
    for (size_t at = 0; at < size; at++)
        hash = (hash ^ bytes[at]) * 0x100000001b3;
    return hash;
}

static int no_exports(JSContext *ctx, JSModuleDef *module)
{
    return 0;
}

static JSModuleDef *empty_module(JSContext *ctx, const char *name, void *opaque)
{
    return JS_NewCModule(ctx, name, no_exports);
}

int main(int argc, char **argv)
{
    bool quiet = argc > 1 && !strcmp(argv[1], "count");
    char *path = NULL;
    size_t capacity = 0;
#ifdef ENABLE_DUMPS
    bool dumps = argc > 1 && !strcmp(argv[1], "dump");
#endif
    size_t files = 0, refused = 0, unreadable = 0, write_errors = 0;
    ssize_t read_len;

    while ((read_len = getline(&path, &capacity, stdin)) >= 0) {
        while (read_len > 0 && (path[read_len - 1] == '\n' || path[read_len - 1] == '\r'))
            path[--read_len] = 0;
        if (!*path)
            continue;
        FILE *file = fopen(path, "rb");
        long length = -1;
        if (!file || fseek(file, 0, SEEK_END) || (length = ftell(file)) < 0) {
            if (file)
                fclose(file);
            unreadable++;
            continue;
        }
        rewind(file);
        size_t size = (size_t)length;
        char *text = malloc(size + 1);
        if (!text || fread(text, 1, size, file) != size) {
            free(text);
            fclose(file);
            unreadable++;
            continue;
        }
        text[size] = 0;
        fclose(file);
        files++;
        JSRuntime *rt = JS_NewRuntime();
        JS_SetMaxStackSize(rt, 6 << 20);
#ifdef ENABLE_DUMPS
        if (dumps)
            JS_SetDumpFlags(rt, JS_DUMP_BYTECODE_FINAL | JS_DUMP_BYTECODE_PC2LINE);
#endif
        JS_SetModuleLoaderFunc(rt, NULL, empty_module, NULL);
        for (int module = 0; module < 2; module++) {
            JSContext *ctx = JS_NewContext(rt);
            JSValue code = JS_Eval(ctx, text, size, "file.js", (module ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL) | JS_EVAL_FLAG_COMPILE_ONLY);
            if (JS_IsException(code)) {
                JSValue error = JS_GetException(ctx);
                const char *said = JS_ToCString(ctx, error);
                refused++;
                if (!quiet)
                    printf("%s %d refused %s\n", path, module, said ? said : "(exception)");
                JS_FreeCString(ctx, said);
                JS_FreeValue(ctx, error);
            } else if (!quiet) {
                size_t bytes = 0;
                uint8_t *image = JS_WriteObject(ctx, &bytes, code, JS_WRITE_OBJ_BYTECODE);
                if (!image) {
                    JSValue error = JS_GetException(ctx);
                    const char *said = JS_ToCString(ctx, error);
                    fprintf(stderr, "write failed for %s %d: %s\n", path, module, said ? said : "(exception)");
                    JS_FreeCString(ctx, said);
                    JS_FreeValue(ctx, error);
                    write_errors++;
                } else {
                    size_t code_bytes = bytes;
                    uint64_t code_hash = hash_bytes(image, bytes);
                    js_free(ctx, image);
                    bytes = 0;
                    image = JS_WriteObject(ctx, &bytes, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES | JS_WRITE_OBJ_IMAGE);
                    if (!image) {
                        JSValue error = JS_GetException(ctx);
                        const char *said = JS_ToCString(ctx, error);
                        fprintf(stderr, "image write failed for %s %d: %s\n", path, module, said ? said : "(exception)");
                        JS_FreeCString(ctx, said);
                        JS_FreeValue(ctx, error);
                        write_errors++;
                    } else {
                        printf("%s %d %zu %016llx image %zu %016llx\n", path, module, code_bytes, (unsigned long long)code_hash, bytes, (unsigned long long)hash_bytes(image, bytes));
                        js_free(ctx, image);
                    }
                }
            }
            JS_FreeValue(ctx, code);
            JS_FreeContext(ctx);
        }
        JS_FreeRuntime(rt);
        free(text);
    }
    int io_error = ferror(stdin);
    free(path);
    fprintf(stderr, "files %zu, refused %zu of %zu\n", files, refused, files * 2);
    return io_error || unreadable != 0 || write_errors != 0;
}
