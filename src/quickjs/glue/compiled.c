#include "../compiled.h"

#define COMPILED_MAGIC 0x43424b4cu
#define COMPILED_REQUEST "\x01"

enum {
    COMPILED_MODULE = 1,
    COMPILED_SCRIPT = 2,
};

typedef struct CompiledText {
    uint32_t length;
    uint32_t hash;
} CompiledText;

typedef struct CompiledHeader {
    uint32_t magic;
    uint32_t engine;
    uint32_t kind;
    uint32_t attributes_length;
    CompiledText source;
} CompiledHeader;

static uint32_t compiled_hash(uint32_t hash, const void *bytes, size_t length)
{
    const uint8_t *at = bytes;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ at[i]) * 16777619u;
    return hash;
}

#define DEF(id, size) #id " " #size "\n"
static const char compiled_pattern_instructions[] =
#include "../engine/libregexp-opcode.h"
    ;
#undef DEF

/// What bytecode depends on: its version, the instructions, the layout of the compiled patterns inside it and the numbers of the names that every
/// runtime starts with.
static uint32_t compiled_engine(void)
{
    uint32_t hash = 2166136261u ^ BC_VERSION;
    for (size_t i = 0; i < countof(opcode_info); i++) {
        const uint8_t shape[] = { opcode_info[i].size, opcode_info[i].n_pop, opcode_info[i].n_push, opcode_info[i].fmt };
        hash = compiled_hash(hash, shape, sizeof(shape));
    }
    hash = (hash ^ LRE_GROUP_NAME_TRAILER_LEN) * 16777619u;
    hash = compiled_hash(hash, compiled_pattern_instructions, sizeof(compiled_pattern_instructions));
    return compiled_hash(hash, js_atom_init, sizeof(js_atom_init));
}

/// Of the code units, so that 8-bit and 16-bit storage of one text give the same.
static bool compiled_measure(JSContext *ctx, JSValueConst text, CompiledText *measured)
{
    LkStringView view;
    if (!lk_view(ctx, text, &view))
        return false;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < view.length; i++) {
        uint32_t unit = view.is_16_bit ? ((const uint16_t *)view.characters)[i] : ((const uint8_t *)view.characters)[i];
        hash = (hash ^ unit) * 16777619u;
    }
    *measured = (CompiledText){ view.length, hash };
    return true;
}

static bool compiled_is_text(JSContext *ctx, JSValueConst text, CompiledText expected)
{
    CompiledText measured;
    return compiled_measure(ctx, text, &measured) && measured.length == expected.length && measured.hash == expected.hash;
}

static bool compiled_made_from(JSContext *ctx, CompiledText source, const BunString *text)
{
    JSValue value = lk_from_bun(ctx, text);
    bool matches = compiled_is_text(ctx, value, source);
    LkStringView view;
    if (!matches && lk_view(ctx, value, &view) && !view.is_16_bit) {
        JSValue decoded = JS_NewStringLen(ctx, view.characters, view.length);
        matches = compiled_is_text(ctx, decoded, source);
        JS_FreeValue(ctx, decoded);
    }
    JS_FreeValue(ctx, value);
    if (!matches && JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return matches;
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

/// The attributes of all imports as an array, by the position of the request, `undefined` for one without. It has no
/// holes, so nothing is read from `Array.prototype` later. `undefined` if no import has attributes.
static JSValue compiled_attributes(JSContext *ctx, const JSModuleDef *definition)
{
    int count = definition->req_module_entries_count;
    int first = 0;
    while (first < count && !JS_IsObject(WriteBarrier_get(&definition->req_module_entries[first].attributes)))
        first++;
    if (first == count)
        return JS_UNDEFINED;
    JSValue list = JS_NewArray(ctx);
    for (int i = 0; !JS_IsException(list) && i < count; i++) {
        if (JS_DefinePropertyValueUint32(ctx, list, i, js_dup(WriteBarrier_get(&definition->req_module_entries[i].attributes)), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, list);
            return JS_EXCEPTION;
        }
    }
    return list;
}

static uint8_t *compiled_join(uint32_t kind, CompiledText source, const uint8_t *attributes, size_t attributes_length, const uint8_t *code, size_t length, size_t *size)
{
    *size = sizeof(CompiledHeader) + attributes_length + length;
    uint8_t *bytes = malloc(*size);
    if (!bytes)
        abort();
    CompiledHeader header = { COMPILED_MAGIC, compiled_engine(), kind, attributes_length, source };
    memcpy(bytes, &header, sizeof(header));
    if (attributes_length)
        memcpy(bytes + sizeof(header), attributes, attributes_length);
    memcpy(bytes + sizeof(header) + attributes_length, code, length);
    return bytes;
}

static uint8_t *compiled_write(JSContext *ctx, JSValueConst code, uint32_t kind, CompiledText source, bool keeps_source, size_t *size)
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
    uint8_t *written = JS_WriteObject(ctx, &length, code, JS_WRITE_OBJ_BYTECODE | (keeps_source ? 0 : JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES));
    uint8_t *bytes = written ? compiled_join(kind, source, attributes, attributes_length, written, length, size) : NULL;
    js_free(ctx, written);
    js_free(ctx, attributes);
    return bytes;
}

/// Compiles in an engine instance of its own, on any thread, whether that thread runs JavaScript or not.
static uint8_t *compiled_make(const BunString *url, const BunString *source, uint32_t kind, bool keeps_source, size_t *size)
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
    JSValue file = JS_IsException(text) ? JS_EXCEPTION : lk_from_bun(ctx, url);
    size_t length;
    const char *code = JS_IsException(file) ? NULL : JS_ToCStringLen(ctx, &length, text);
    const char *name = code ? JS_ToCString(ctx, file) : NULL;
    CompiledText measured;
    uint8_t *bytes = NULL;
    if (name && compiled_measure(ctx, text, &measured)) {
        int type = kind == COMPILED_MODULE ? JS_EVAL_TYPE_MODULE : JS_EVAL_TYPE_GLOBAL;
        JSValue compiled = JS_Eval(ctx, code, length, name, type | JS_EVAL_FLAG_COMPILE_ONLY | lk_eval_flags_of_file(name, code, length));
        if (!JS_IsException(compiled))
            bytes = compiled_write(ctx, compiled, kind, measured, keeps_source, size);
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
    uint8_t *made = compiled_make(url, source, COMPILED_MODULE, false, &size);
    return compiled_give(made, size, bytes, length, handle);
}

bool generateCachedCommonJSProgramByteCodeFromSourceCode(const BunString *url, const BunString *source, uint32_t depth, bool optimize, uint8_t **bytes, size_t *length, void **handle, void *external_strings)
{
    size_t size = 0;
    uint8_t *made = compiled_make(url, source, COMPILED_SCRIPT, false, &size);
    return compiled_give(made, size, bytes, length, handle);
}

bool lk_compiled_with_source(const BunString *url, const BunString *source, bool is_module, uint8_t **bytes, size_t *length, void **handle)
{
    size_t size = 0;
    uint8_t *made = compiled_make(url, source, is_module ? COMPILED_MODULE : COMPILED_SCRIPT, true, &size);
    return compiled_give(made, size, bytes, length, handle);
}

void CachedBytecode__deref(void *handle)
{
    free(handle);
}

/// Rust calls it when a thread that has made bytecode is done. `compiled_make` frees its engine instance before it
/// returns, so a thread keeps none that could be freed here.
void Bun__destroyBytecodeCacheVM(void)
{
}

static void compiled_throw_damaged(JSContext *ctx)
{
    JS_ThrowSyntaxError(ctx, "The bytecode of this program is damaged");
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
    compiled_throw_damaged(ctx);
    return false;
}

bool lk_compiled_fits(JSContext *ctx, const uint8_t *bytes, size_t length, const BunString *text, bool compares_text)
{
    CompiledHeader header;
    if (!text)
        return true;
    if (length < sizeof(header))
        return false;
    memcpy(&header, bytes, sizeof(header));
    return header.magic == COMPILED_MAGIC && header.engine == compiled_engine() && (!compares_text || compiled_made_from(ctx, header.source, text));
}

void lk_compiled_rename(JSContext *ctx, JSFunctionBytecode *bytecode, JSAtom from, JSAtom to)
{
    if (bytecode->filename != from)
        return;
    JS_FreeAtom(ctx, bytecode->filename);
    bytecode->filename = JS_DupAtom(ctx, to);
    for (int i = 0; i < bytecode->cpool_count; i++)
        if (JS_VALUE_GET_TAG(bytecode->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
            lk_compiled_rename(ctx, JS_VALUE_GET_PTR(bytecode->cpool[i]), from, to);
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
        succeeded = !JS_IsException(attributes) && (!JS_IsObject(attributes) || JS_SetPrototype(ctx, attributes, JS_NULL) >= 0);
        if (succeeded && JS_IsObject(attributes))
            WriteBarrier_setOwned(ctx->rt, &definition->req_module_entries[i].attributes, definition, attributes);
        else
            JS_FreeValue(ctx, attributes);
    }
    JS_FreeValue(ctx, list);
    return succeeded;
}

static void compiled_release_text(JSRuntime *rt, void *characters, void *impl)
{
    lk_impl_deref(impl);
}

/// The text of the file as a string over the same characters, which are not read. There is none if it has another length
/// than what was compiled: a `.js` file next to its bytecode has more characters than its text if some are not ASCII.
static JSValue compiled_text(JSContext *ctx, const CompiledHeader *header, const BunString *text)
{
    if (!text || text->tag != LK_BUN_STRING_IMPL || text->impl.wtf->length != header->source.length)
        return JS_UNDEFINED;
    LkStringImpl *impl = text->impl.wtf;
    bool is_16_bit = !(atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT);
    lk_impl_ref(impl);
    JSValue string = lk_new_external_string(ctx, (void *)impl->characters, impl->length, is_16_bit, compiled_release_text, impl);
    if (JS_IsException(string))
        lk_impl_deref(impl);
    return string;
}

static JSValue compiled_read(JSContext *ctx, const CompiledHeader *header, const uint8_t *code, size_t length, const BunString *text)
{
    JSValue string = compiled_text(ctx, header, text);
    if (JS_IsException(string))
        return string;
    JSValue read = JS_ReadProgram(ctx, code, length, JS_READ_OBJ_BYTECODE, string);
    JS_FreeValue(ctx, string);
    return read;
}

JSModuleDef *lk_compiled_module(JSContext *ctx, const uint8_t *bytes, size_t length, const BunString *text)
{
    CompiledHeader header;
    if (!compiled_open(ctx, bytes, length, COMPILED_MODULE, &header))
        return NULL;
    const uint8_t *attributes = bytes + sizeof(header);
    const uint8_t *code = attributes + header.attributes_length;
    JSValue read = compiled_read(ctx, &header, code, bytes + length - code, text);
    if (JS_IsException(read))
        return NULL;
    if (JS_VALUE_GET_TAG(read) != JS_TAG_MODULE) {
        JS_FreeValue(ctx, read);
        compiled_throw_damaged(ctx);
        return NULL;
    }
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

JSValue lk_compiled_script(JSContext *ctx, const uint8_t *bytes, size_t length, JSValueConst name, const BunString *text)
{
    CompiledHeader header;
    if (!compiled_open(ctx, bytes, length, COMPILED_SCRIPT, &header))
        return JS_EXCEPTION;
    JSValue read = compiled_read(ctx, &header, bytes + sizeof(header), length - sizeof(header), text);
    if (JS_IsException(read))
        return read;
    if (JS_VALUE_GET_TAG(read) != JS_TAG_FUNCTION_BYTECODE) {
        if (JS_VALUE_GET_TAG(read) == JS_TAG_MODULE)
            js_free_module_def(ctx, JS_VALUE_GET_PTR(read));
        JS_FreeValue(ctx, read);
        compiled_throw_damaged(ctx);
        return JS_EXCEPTION;
    }
    JSAtom renamed = JS_ValueToAtom(ctx, name);
    if (renamed == JS_ATOM_NULL) {
        JS_FreeValue(ctx, read);
        return JS_EXCEPTION;
    }
    JSFunctionBytecode *script = JS_VALUE_GET_PTR(read);
    JSAtom compiled_as = JS_DupAtom(ctx, script->filename);
    lk_compiled_rename(ctx, script, compiled_as, renamed);
    JS_FreeAtom(ctx, compiled_as);
    JS_FreeAtom(ctx, renamed);
    return JS_EvalFunction(ctx, read);
}
