#include "../compiled.h"

#define COMPILED_MAGIC 0x43424b4cu
#define COMPILED_REQUEST "\x01"

enum {
    COMPILED_MODULE = 1,
    COMPILED_SCRIPT = 2,
};

typedef struct CompiledHeader {
    uint32_t magic;
    uint32_t engine;
    uint32_t kind;
    uint32_t attributes_length;
} CompiledHeader;

static uint32_t compiled_hash(uint32_t hash, const void *bytes, size_t length)
{
    const uint8_t *at = bytes;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ at[i]) * 16777619u;
    return hash;
}

/// What bytecode depends on: its version, the instructions and the numbers of the names that every runtime starts with.
static uint32_t compiled_engine(void)
{
    uint32_t hash = 2166136261u ^ BC_VERSION;
    for (size_t i = 0; i < countof(opcode_info); i++) {
        const uint8_t shape[] = { opcode_info[i].size, opcode_info[i].n_pop, opcode_info[i].n_push, opcode_info[i].fmt };
        hash = compiled_hash(hash, shape, sizeof(shape));
    }
    return compiled_hash(hash, js_atom_init, sizeof(js_atom_init));
}

static char *compiled_normalize(JSContext *ctx, const char *base, const char *name, void *opaque)
{
    return js_strdup(ctx, COMPILED_REQUEST);
}

static int compiled_initialize_request(JSContext *ctx, JSModuleDef *definition)
{
    return 0;
}

static JSModuleDef *compiled_load(JSContext *ctx, const char *name, void *opaque)
{
    return JS_NewCModule(ctx, name, compiled_initialize_request);
}

/// The attributes of all imports as an array, by the position of the request. `undefined` if there are none.
static JSValue compiled_attributes(JSContext *ctx, const JSModuleDef *definition)
{
    JSValue list = JS_UNDEFINED;
    for (int i = 0; i < definition->req_module_entries_count; i++) {
        JSValueConst attributes = definition->req_module_entries[i].attributes;
        if (!JS_IsObject(attributes))
            continue;
        if (JS_IsUndefined(list))
            list = JS_NewArray(ctx);
        if (JS_IsException(list) || JS_SetPropertyUint32(ctx, list, i, js_dup(attributes)) < 0) {
            JS_FreeValue(ctx, list);
            return JS_EXCEPTION;
        }
    }
    return list;
}

static uint8_t *compiled_join(uint32_t kind, const uint8_t *attributes, size_t attributes_length, const uint8_t *code, size_t length, size_t *size)
{
    *size = sizeof(CompiledHeader) + attributes_length + length;
    uint8_t *bytes = malloc(*size);
    if (!bytes)
        abort();
    CompiledHeader header = { COMPILED_MAGIC, compiled_engine(), kind, attributes_length };
    memcpy(bytes, &header, sizeof(header));
    if (attributes_length)
        memcpy(bytes + sizeof(header), attributes, attributes_length);
    memcpy(bytes + sizeof(header) + attributes_length, code, length);
    return bytes;
}

static uint8_t *compiled_write(JSContext *ctx, JSValueConst code, uint32_t kind, size_t *size)
{
    size_t attributes_length = 0;
    uint8_t *attributes = NULL;
    if (kind == COMPILED_MODULE) {
        JSValue list = compiled_attributes(ctx, JS_VALUE_GET_PTR(code));
        if (JS_IsException(list))
            return NULL;
        if (!JS_IsUndefined(list)) {
            attributes = JS_WriteObject(ctx, &attributes_length, list, 0);
            JS_FreeValue(ctx, list);
            if (!attributes)
                return NULL;
        }
    }
    size_t length;
    uint8_t *written = JS_WriteObject(ctx, &length, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
    uint8_t *bytes = written ? compiled_join(kind, attributes, attributes_length, written, length, size) : NULL;
    js_free(ctx, written);
    js_free(ctx, attributes);
    return bytes;
}

/// Compiles in an engine instance of its own, on any thread, whether that thread runs JavaScript or not.
static uint8_t *compiled_make(const BunString *url, const BunString *source, uint32_t kind, size_t *size)
{
    JSRuntime *rt = JS_NewRuntime();
    if (!rt)
        abort();
    lk_measure_stack(rt);
    JS_SetModuleLoaderFunc(rt, compiled_normalize, compiled_load, NULL);
    JSContext *ctx = JS_NewContext(rt);
    if (!ctx)
        abort();
    JSValue text = lk_from_bun(ctx, source);
    JSValue file = lk_from_bun(ctx, url);
    size_t length;
    const char *code = JS_ToCStringLen(ctx, &length, text);
    const char *name = JS_ToCString(ctx, file);
    uint8_t *bytes = NULL;
    if (code && name) {
        int type = kind == COMPILED_MODULE ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL;
        JSValue compiled = JS_Eval(ctx, code, length, name, type | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(compiled))
            bytes = compiled_write(ctx, compiled, kind, size);
        JS_FreeValue(ctx, compiled);
    }
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, code);
    JS_FreeValue(ctx, file);
    JS_FreeValue(ctx, text);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return bytes;
}

static bool compiled_give(uint8_t *made, size_t size, uint8_t **bytes, size_t *length, void **handle)
{
    if (!made)
        return false;
    *bytes = made;
    *length = size;
    *handle = made;
    return true;
}

bool generateCachedModuleByteCodeFromSourceCode(const BunString *url, const BunString *source, uint32_t depth, bool optimize, uint8_t **bytes, size_t *length, void **handle, void *external_strings)
{
    size_t size = 0;
    return compiled_give(compiled_make(url, source, COMPILED_MODULE, &size), size, bytes, length, handle);
}

bool generateCachedCommonJSProgramByteCodeFromSourceCode(const BunString *url, const BunString *source, uint32_t depth, bool optimize, uint8_t **bytes, size_t *length, void **handle, void *external_strings)
{
    size_t size = 0;
    return compiled_give(compiled_make(url, source, COMPILED_SCRIPT, &size), size, bytes, length, handle);
}

void CachedBytecode__deref(void *handle)
{
    free(handle);
}

static bool compiled_open(JSContext *ctx, const uint8_t *bytes, size_t length, uint32_t kind, CompiledHeader *header)
{
    if (length >= sizeof(*header)) {
        memcpy(header, bytes, sizeof(*header));
        if (header->magic == COMPILED_MAGIC && header->engine != compiled_engine()) {
            JS_ThrowSyntaxError(ctx, "This program was compiled for another version of the JavaScript engine");
            return false;
        }
        if (header->magic == COMPILED_MAGIC && header->kind == kind && header->attributes_length <= length - sizeof(*header))
            return true;
    }
    JS_ThrowSyntaxError(ctx, "The bytecode of this program is damaged");
    return false;
}

static bool compiled_restore_attributes(JSContext *ctx, JSModuleDef *definition, const uint8_t *bytes, size_t length)
{
    if (!length)
        return true;
    JSValue list = JS_ReadObject(ctx, bytes, length, 0);
    if (JS_IsException(list))
        return false;
    bool succeeded = true;
    for (int i = 0; succeeded && i < definition->req_module_entries_count; i++) {
        JSValue attributes = JS_GetPropertyUint32(ctx, list, i);
        succeeded = !JS_IsException(attributes);
        if (JS_IsObject(attributes))
            set_value(ctx, &definition->req_module_entries[i].attributes, attributes);
        else
            JS_FreeValue(ctx, attributes);
    }
    JS_FreeValue(ctx, list);
    return succeeded;
}

JSModuleDef *lk_compiled_module(JSContext *ctx, const uint8_t *bytes, size_t length)
{
    CompiledHeader header;
    if (!compiled_open(ctx, bytes, length, COMPILED_MODULE, &header))
        return NULL;
    const uint8_t *attributes = bytes + sizeof(header);
    const uint8_t *code = attributes + header.attributes_length;
    JSValue read = JS_ReadObject(ctx, code, bytes + length - code, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(read))
        return NULL;
    JSModuleDef *definition = JS_VALUE_GET_PTR(read);
    if (compiled_restore_attributes(ctx, definition, attributes, header.attributes_length)) {
        definition->resolved = true;
        JS_FreeValue(ctx, read);
        return definition;
    }
    js_free_module_def(ctx, definition);
    JS_FreeValue(ctx, read);
    return NULL;
}

JSValue lk_compiled_script(JSContext *ctx, const uint8_t *bytes, size_t length)
{
    CompiledHeader header;
    if (!compiled_open(ctx, bytes, length, COMPILED_SCRIPT, &header))
        return JS_EXCEPTION;
    JSValue read = JS_ReadObject(ctx, bytes + sizeof(header), length - sizeof(header), JS_READ_OBJ_BYTECODE);
    return JS_IsException(read) ? read : JS_EvalFunction(ctx, read);
}
