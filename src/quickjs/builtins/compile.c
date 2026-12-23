/// `compile <table.c>` is linked with the tables of texts that src/codegen/bundle-modules.ts writes, compiles every text of them with the
/// engine of the runtime, and writes the same tables with bytecode in place of the texts. The build runs it on the machine that builds.
#include "../engine/quickjs.c"
#undef malloc
#undef free
#undef realloc

#include "../builtins.h"

static void fail_out_of_memory(void)
{
    fputs("out of memory\n", stderr);
    exit(1);
}

/// What `String()` shows of a class, an async function or a generator: its head. `util.inspect` tells them from other functions by it.
static JSSourceText *head_of_source(JSContext *ctx, const JSFunctionBytecode *code, bool is_class)
{
    size_t length = strcspn(code->source, is_class ? "{" : "(");
    if (length > (size_t)code->source_len)
        length = code->source_len;
    const char *arrow = is_class ? NULL : memmem(code->source, length, "=>", 2);
    if (arrow)
        length = arrow - code->source;
    while (length && lre_is_space((uint8_t)code->source[length - 1]))
        length--;
    DynBuf head;
    js_dbuf_init(ctx, &head);
    dbuf_put(&head, (const uint8_t *)code->source, length);
    dbuf_putstr(&head, is_class ? " { [native code] }" : "() { [native code] }");
    JSSourceText *text = dbuf_error(&head) ? NULL : js_new_source_text(ctx, (const char *)head.buf, head.size);
    dbuf_free(&head);
    if (!text)
        fail_out_of_memory();
    return text;
}

/// Bun's own code does not show its text.
static void shorten_sources(JSContext *ctx, JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) != JS_TAG_FUNCTION_BYTECODE)
        return;
    JSFunctionBytecode *code = JS_VALUE_GET_PTR(function);
    JSSourceText *head = NULL;
    if (code->source) {
        bool is_class = !strncmp(code->source, "class", 5);
        if (is_class || code->func_kind != JS_FUNC_NORMAL)
            head = head_of_source(ctx, code, is_class);
    }
    js_free_source_text(ctx->rt, code->text);
    code->text = head;
    code->source = head ? head->buf : NULL;
    code->source_len = head ? head->len : 0;
    code->ranges_len = 0;
    for (int i = 0; i < code->cpool_count; i++)
        shorten_sources(ctx, code->cpool[i]);
}

static void write_literal(FILE *out, const uint8_t *bytes, size_t length)
{
    fputc('"', out);
    for (size_t i = 0; i < length; i++) {
        if (i && !(i % 32))
            fputs("\"\n\"", out);
        if (bytes[i] >= ' ' && bytes[i] <= '~' && !strchr("\"\\?", bytes[i]))
            fputc(bytes[i], out);
        else
            fprintf(out, "\\%03o", bytes[i]);
    }
    fputc('"', out);
}

/// The bytecode and the `uses` of one row, and returns how many bytes the bytecode has.
static size_t write_definitions(JSContext *ctx, FILE *out, const char *kind, const LkBuiltin *builtin, const char *file)
{
    size_t size;
    JSValue code = JS_Eval(ctx, builtin->text, builtin->length, file, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    uint8_t *bytes = NULL;
    if (!JS_IsException(code)) {
        shorten_sources(ctx, code);
        bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE);
    }
    if (!bytes) {
        fprintf(stderr, "%s: %s\n", builtin->name, JS_ToCString(ctx, JS_GetException(ctx)));
        exit(1);
    }
    fprintf(out, "static const char %s_%u[] =\n", kind, builtin->id);
    write_literal(out, bytes, size);
    fputs(";\n", out);
    if (builtin->use_count) {
        fprintf(out, "static const uint16_t %s_%u_uses[] = {", kind, builtin->id);
        for (uint32_t i = 0; i < builtin->use_count; i++)
            fprintf(out, " %u,", builtin->uses[i]);
        fputs(" };\n", out);
    }
    js_free(ctx, bytes);
    JS_FreeValue(ctx, code);
    return size;
}

static void write_table(JSContext *ctx, FILE *out, const char *kind, const LkBuiltin *builtins, uint32_t count, bool is_module)
{
    size_t *sizes = calloc(count, sizeof(*sizes));
    if (count && !sizes)
        fail_out_of_memory();
    for (uint32_t i = 0; i < count; i++)
        sizes[i] = write_definitions(ctx, out, kind, &builtins[i], is_module ? builtins[i].name : "native");
    fprintf(out, "const LkBuiltin lk_builtin_%ss[] = {\n", kind);
    for (uint32_t i = 0; i < count; i++) {
        const LkBuiltin *builtin = &builtins[i];
        fputs("    { ", out);
        write_literal(out, (const uint8_t *)builtin->name, strlen(builtin->name));
        fprintf(out, ", %u, %zu, %s_%u, ", builtin->id, sizes[i], kind, builtin->id);
        if (builtin->use_count)
            fprintf(out, "%s_%u_uses", kind, builtin->id);
        else
            fputc('0', out);
        fprintf(out, ", %u, true },\n", builtin->use_count);
    }
    fprintf(out, "};\nconst uint32_t lk_builtin_%s_count = %u;\n", kind, count);
    free(sizes);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fputs("usage: compile <table.c>\n", stderr);
        return 2;
    }
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = rt ? JS_NewContext(rt) : NULL;
    if (!ctx)
        fail_out_of_memory();
    FILE *out = fopen(argv[1], "wb");
    if (!out) {
        perror(argv[1]);
        return 1;
    }
    JS_SetMaxStackSize(rt, 0);
    fputs("/// Generated by src/quickjs/builtins/compile.c\n#include \"builtins.h\"\n", out);
    write_table(ctx, out, "module", lk_builtin_modules, lk_builtin_module_count, true);
    write_table(ctx, out, "function", lk_builtin_functions, lk_builtin_function_count, false);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    bool has_failed = ferror(out);
    if (fclose(out) || has_failed) {
        perror(argv[1]);
        return 1;
    }
    return 0;
}
