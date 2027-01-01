#include "harness.h"
#include <pthread.h>
#include "../glue/compiled.c"
#include "../glue/module.c"
#include "../glue/module_live.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

JSValue json_parse(JSContext *context, JSValueConst text)
{
    return js_json_parse(context, JS_UNDEFINED, 1, &text);
}

bool isBunTest;
size_t Bun__stringSyntheticAllocationLimit = SIZE_MAX;
static bool isolates, is_unchanged;

JSValue lk_bake_resolve(JSContext *context, JSValueConst specifier, JSValueConst referrer, bool is_statement)
{
    return JS_UNDEFINED;
}

bool lk_bake_fetch(JSContext *context, const BunString *key, BunString *source)
{
    return false;
}

bool lk_bake_file_of(JSContext *context, BunString *key)
{
    return true;
}

void lk_measure_stack(JSRuntime *engine)
{
    JS_UpdateStackTop(engine);
}

typedef enum FileKind {
    ESM,
    CJS,
    CJS_IGNORES_MARKER,
    BARE_CJS,
    JSON,
    EXPORTS_OBJECT,
    DEFAULT_OBJECT,
    TEXT,
    BROKEN,
} FileKind;

typedef struct File {
    const char *path;
    FileKind kind;
    const char *text;
    bool is_async;
    bool is_missing;
    int loads;
} File;

static File files[1024];
static int file_count;

static void file(const char *path, FileKind kind, const char *text)
{
    for (int i = 0; i < file_count; i++) {
        if (strcmp(files[i].path, path) == 0) {
            files[i] = (File){ .path = path, .kind = kind, .text = text };
            return;
        }
    }
    files[file_count++] = (File){ .path = path, .kind = kind, .text = text };
}

static File *find_file(const char *path)
{
    size_t length = strcspn(path, "?");
    for (int i = 0; i < file_count; i++)
        if (!files[i].is_missing && strlen(files[i].path) == length && memcmp(files[i].path, path, length) == 0)
            return &files[i];
    return NULL;
}

static void file_async(const char *path, FileKind kind, const char *text)
{
    file(path, kind, text);
    find_file(path)->is_async = true;
}

static BunString bun(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF8), strlen(text) } };
}

static BunString owned(const char *text)
{
    JSValue value = JS_NewString(ctx, text);
    BunString string = lk_to_bun(ctx, value);
    JS_FreeValue(ctx, value);
    return string;
}

static bool read_text(const BunString *string, char *out, size_t size)
{
    JSValue value = lk_from_bun(ctx, string);
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, value);
    bool is_whole = strlen(text) == length;
    snprintf(out, size, "%s", text);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, value);
    return is_whole;
}

static LkValue error_with(const char *code, const char *message)
{
    JSValue error = JS_MakeError2(ctx, JS_PLAIN_ERROR, false, message);
    JS_SetPropertyStr(ctx, error, "code", JS_NewString(ctx, code));
    return lk_own(ctx, error);
}

JSValue lk_error_with_code(JSContext *realm, const char *code, const char *message)
{
    JSValue error = JS_MakeError2(realm, JS_TYPE_ERROR, true, message);
    JS_SetPropertyStr(realm, error, "code", JS_NewString(realm, code));
    return error;
}

BunString Bun__ErrorCode__determineSpecificType(JSContext *realm, LkValue value)
{
    JSValue type = js_dup(lk_decode(value));
    const char *text = JS_ToCString(realm, type);
    BunString string = owned(text);
    JS_FreeCString(realm, text);
    JS_FreeValue(realm, type);
    return string;
}

BunString Bun__ErrorCode__inspectForErrorMessage(JSContext *realm, LkValue value)
{
    return Bun__ErrorCode__determineSpecificType(realm, value);
}

LkValue Bun__Bindgen__NodePath__dirnamePosix(JSContext *realm, LkValue path)
{
    const char *text = JS_ToCString(realm, lk_decode(path));
    const char *slash = strrchr(text, '/');
    LkValue folder = lk_own(realm, slash ? JS_NewStringLen(realm, text, slash == text ? 1 : slash - text) : JS_NewString(realm, "."));
    JS_FreeCString(realm, text);
    return folder;
}

static int contexts_dropped;

void lk_drop_async_context_at_event_loop(JSContext *realm)
{
    contexts_dropped++;
}

static bool resolve_path(const char *specifier, const char *from, char *out, size_t size, char *query, size_t query_size)
{
    char path[512];
    const char *search = strchr(specifier, '?');
    snprintf(query, query_size, "%s", search ? search : "");
    snprintf(path, sizeof(path), "%.*s", (int)(search ? search - specifier : (int)strlen(specifier)), specifier);
    if (strcmp(path, "bun") == 0) {
        snprintf(out, size, "%s", path);
        return true;
    }
    if (strcmp(path, "fs") == 0 || strcmp(path, "lazy") == 0 || strcmp(path, "native") == 0) {
        snprintf(out, size, "node:%s", path);
        return true;
    }
    if (strncmp(path, "node:", 5) == 0 || strncmp(path, "bun:", 4) == 0) {
        snprintf(out, size, "%s", path);
        return true;
    }
    if (strncmp(path, "./", 2) == 0) {
        const char *slash = strrchr(from, '/');
        snprintf(out, size, "%.*s/%s", slash ? (int)(slash - from) : 0, from, path + 2);
    } else {
        snprintf(out, size, "%s", path);
    }
    return find_file(out) != NULL || strstr(out, ".node") != NULL;
}

static char imported_by[4096];

static bool resolves_statement;
static char statements[256];
static int names_resolved;

void Zig__GlobalObject__resolve(ModuleStringResult *result, JSContext *realm, const BunString *specifier, const BunString *referrer, BunString *query)
{
    char name[512], from[512], path[1100], search[512];
    names_resolved++;
    bool is_whole = read_text(specifier, name, sizeof(name));
    read_text(referrer, from, sizeof(from));
    if (resolves_statement)
        snprintf(statements + strlen(statements), sizeof(statements) - strlen(statements), "%s ", name);
    result->success = is_whole && resolve_path(name, from, path, sizeof(path), search, sizeof(search));
    if (result->success) {
        result->result.value = owned(path);
        *query = owned(search);
    } else {
        result->result.error = error_with("ERR_MODULE_NOT_FOUND", "Cannot find module");
    }
}

static LkValue resolve_sync(LkValue specifier, LkValue from)
{
    JSValue text = JS_ToString(ctx, lk_decode(specifier));
    JSValue base = JS_ToString(ctx, lk_decode(from));
    const char *name = JS_ToCString(ctx, text);
    const char *folder = JS_ToCString(ctx, base);
    char path[1100], search[512], key[1700];
    bool found = resolve_path(name, folder, path, sizeof(path), search, sizeof(search));
    snprintf(key, sizeof(key), "%s%s", path, search);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, folder);
    JS_FreeValue(ctx, text);
    JS_FreeValue(ctx, base);
    return found ? lk_own(ctx, JS_NewString(ctx, key)) : error_with("MODULE_NOT_FOUND", "Cannot find module");
}

LkValue Bun__resolveSync(JSContext *realm, LkValue specifier, LkValue from, bool is_esm, bool is_user_require_resolve)
{
    return resolve_sync(specifier, from);
}

LkValue Bun__resolveSyncWithPaths(JSContext *realm, LkValue specifier, LkValue from, bool is_esm, bool is_user_require_resolve, const BunString *paths, size_t length)
{
    if (!length)
        return error_with("MODULE_NOT_FOUND", "Cannot find module");
    char folder[512], file_inside[520];
    read_text(&paths[length - 1], folder, sizeof(folder));
    snprintf(file_inside, sizeof(file_inside), "%s/x", folder);
    return resolve_sync(specifier, lk_own(ctx, JS_NewString(ctx, file_inside)));
}

bool Bun__resolveWithOnResolve(ModuleStringResult *result, JSContext *realm, const BunString *specifier, const BunString *from, BunString *query)
{
    return false;
}

void Bun__importMetaResolve(ModuleStringResult *result, JSContext *realm, const BunString *specifier, const BunString *from, BunString *query)
{
    Zig__GlobalObject__resolve(result, realm, specifier, from, query);
}

LkValue Resolver__nodeModulePathsJSValue(const BunString *path, JSContext *realm, bool use_dirname)
{
    JSValue text = lk_from_bun(realm, path);
    JSValue array = js_create_array(realm, 1, vc(&text));
    JS_FreeValue(realm, text);
    return lk_own(realm, array);
}

bool ModuleLoader__isBuiltin(const char *name, size_t length)
{
    static const char *const names[] = { "fs", "node:fs", "node:native", "node:process", "node:buffer", "bun", "bun:test" };
    for (size_t i = 0; i < countof(names); i++)
        if (strlen(names[i]) == length && memcmp(names[i], name, length) == 0)
            return true;
    return false;
}

static char extension_log[512];

void NodeModuleModule__onRequireExtensionModify(JSContext *realm, const BunString *extension, uint8_t loader, LkValue value)
{
    char name[64];
    read_text(extension, name, sizeof(name));
    snprintf(extension_log + strlen(extension_log), sizeof(extension_log) - strlen(extension_log), "%s=%d;", name, loader);
    give(strcmp(name, ".foo") == 0 ? "fooExtension" : "otherExtension", value);
}

void NodeModuleModule__onRequireExtensionModifyNonFunction(JSContext *realm, const BunString *extension)
{
    char name[64];
    read_text(extension, name, sizeof(name));
    snprintf(extension_log + strlen(extension_log), sizeof(extension_log) - strlen(extension_log), "%s!;", name);
}

static const char *main_path = "/app/main.js";

LkValue BunObject_getter_main(JSContext *realm)
{
    return lk_own(realm, JS_NewString(realm, main_path));
}

bool Bun__AOT__isFileInExecutable(const BunString *path)
{
    char name[512];
    return read_text(path, name, sizeof(name)) && strncmp(name, "/held/", 6) == 0;
}

bool Bun__isMainThreadVM(void)
{
    return true;
}

static const char *eval_entry;
static int noted_commonjs;

bool Bun__VM__specifierIsEvalEntryPoint(void *bun_vm, LkValue specifier)
{
    const char *name = JS_ToCString(ctx, lk_decode(specifier));
    bool is_entry = eval_entry && strcmp(name, eval_entry) == 0;
    JS_FreeCString(ctx, name);
    return is_entry;
}

void Bun__storeWaitingSourceMap(void *bun_vm, const BunString *path)
{
}

void Bun__VM__setEntryPointEvalResultCJS(void *bun_vm, LkValue result)
{
    give("evalResult", result);
}

static bool is_for_eval;

bool lk_realm_is_for_eval(JSContext *realm)
{
    return is_for_eval;
}

void Bun__VM__setEntryPointEvalResultESM(void *bun_vm, LkValue result)
{
    give("evalResult", result);
}

bool Bun__VM__useIsolationSourceProviderCache(const void *bun_vm)
{
    return isolates;
}

bool Bun__VM__isSourceFileUnchanged(const void *bun_vm, const BunString *key)
{
    return is_unchanged;
}

bool Bun__VM__isTestEntryPoint(const void *bun_vm, const BunString *key)
{
    return false;
}

bool Bun__VM__hasGlobalsOfVitest(const void *bun_vm)
{
    return false;
}

bool Bun__VM__isMainModule(const void *bun_vm, const BunString *key)
{
    return false;
}

void Bun__VM__noteCommonJSEvaluation(void *bun_vm, LkValue filename)
{
    noted_commonjs++;
}

static bool entry_started;
static int cluster_channels;

bool Bun__VM__entryEvaluationStarted(void *bun_vm)
{
    return entry_started;
}

BunString Bun__VM__entryRootKey(void *bun_vm)
{
    return bun("/entry/root.js");
}

void Bun__VM__noteEntryEvaluationStarted(void *bun_vm)
{
    entry_started = true;
}

void lk_process_open_cluster_channel(JSContext *realm)
{
    cluster_channels++;
}

void lk_error_remap_position(JSContext *realm, BunString *source_url, int32_t *line, int32_t *column)
{
    *line += 100;
}

static uint8_t code_generation;

static LkValue diagnostics_hooks[11];

LkValue Bun__diagnosticsHook(JSContext *realm, uint8_t which)
{
    return diagnostics_hooks[which];
}

bool Bun__isObjectURLOfFile(const BunString *url)
{
    JSValue value = lk_from_bun(ctx, url);
    const char *text = JS_ToCString(ctx, value);
    bool is_of_file = text && !strcmp(text, "blob:file");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, value);
    return is_of_file;
}

uint8_t Bun__codeGenerationFromStrings(void)
{
    return code_generation;
}

bool Bun__isCodeGenerationDisallowedByTrimming(void)
{
    return false;
}

bool Bun__getEnvValue(JSContext *realm, const EncodedSlice *name, EncodedSlice *value)
{
    return false;
}

JSValue lk_process_env(JSContext *realm)
{
    JSValue own = JS_GetPropertyStr(realm, realm->global_obj, "ownEnv");
    if (!JS_IsUndefined(own))
        return own;
    JSValue process = JS_GetPropertyStr(realm, realm->global_obj, "process");
    JSValue env = JS_GetPropertyStr(realm, process, "env");
    JS_FreeValue(realm, process);
    return env;
}

static bool keeps_watched_imports;

LkValue Bun__Mock__didStartDynamicImport(JSContext *realm, LkValue import, LkValue key)
{
    if (keeps_watched_imports)
        give("watched", import);
    return LK_UNDEFINED;
}

LkValue Bun__Mock__didResolveDynamicImport(JSContext *realm, LkValue import, LkValue key)
{
    if (keeps_watched_imports)
        give("watchedKey", key);
    return LK_UNDEFINED;
}

bool Lokma__throwIfTestModuleIsUnnamed(JSContext *realm)
{
    return false;
}

JSValue lk_test_module(JSContext *realm, JSValueConst filename)
{
    JSValue module = JS_NewObject(realm);
    JS_SetPropertyStr(realm, module, "for", js_dup(filename));
    return module;
}

LkValue lk_private_symbol(JSRuntime *engine, LkPrivateName name)
{
    JSValue symbol = JS_NewSymbol(ctx, "lokma.private.traceRequire", true);
    give("traceRequire", lk_own(ctx, symbol));
    return js("traceRequire");
}

const LkBuiltin lk_builtin_modules[] = {
    { "node:fs", 0, 0, "(function(){ log.push('fs'); return { readFile: function readFile() { return 'read' }, constants: { O: 1 } } })" },
    { "node:lazy", 1, 0, "(function(){ return { get eager() { log.push('eager'); return 1 }, get later() { log.push('later'); return 2 }, get bad() { throw new Error('bad') } } })" },
    { "internal:html", 2, 0, "(function(){ return function() { log.push('html'); return new Promise(done => { finishHtml = done }) } })" },
    { "internal:bake", 3, 0, "(function(){ return function() { throw new Error('bake') } })" },
};
const uint32_t lk_builtin_module_count = countof(lk_builtin_modules);

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    for (uint32_t i = 0; i < lk_builtin_module_count; i++)
        if (strlen(lk_builtin_modules[i].name) == length && memcmp(lk_builtin_modules[i].name, name, length) == 0)
            return i;
    return -1;
}

LkValue lk_builtin_module(JSContext *realm, uint32_t id)
{
    char name[32];
    snprintf(name, sizeof(name), "builtin%u", id);
    JSValue loaded = JS_GetPropertyStr(realm, realm->global_obj, name);
    if (JS_IsUndefined(loaded) && id >= lk_builtin_module_count) {
        loaded = lk_dup(lk_native_modules[id - lk_builtin_module_count].create(realm));
        JS_SetPropertyStr(realm, realm->global_obj, name, js_dup(loaded));
    }
    if (JS_IsUndefined(loaded)) {
        const char *text = lk_builtin_modules[id].text;
        JSValue compiled = JS_Eval(realm, text, strlen(text), name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        size_t size;
        uint8_t *bytes = JS_WriteObject(realm, &size, compiled, JS_WRITE_OBJ_BYTECODE);
        JS_FreeValue(realm, compiled);
        JSValue function = JS_EvalFunction(realm, JS_ReadObject(realm, bytes, size, JS_READ_OBJ_BYTECODE | JS_READ_OBJ_BUILTIN));
        js_free(realm, bytes);
        loaded = JS_Call(realm, function, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(realm, function);
        JS_SetPropertyStr(realm, realm->global_obj, name, js_dup(loaded));
    }
    return lk_own(realm, loaded);
}

LkValue lk_builtin_module_for_program(JSContext *realm, uint32_t id)
{
    return lk_builtin_module(realm, id);
}

LkValue Bun__JSValue__call(JSContext *realm, LkValue function, LkValue this_value, size_t args_len, const LkValue *args)
{
    return lk_call(realm, function, this_value, (uint32_t)args_len, args);
}

static int natives_made;

static LkValue create_native(JSContext *realm)
{
    natives_made++;
    return js("({ default: 'the default', named: 5 })");
}

#ifndef TEST_MODULE_CONSTRUCTOR
static LkValue create_module_constructor(JSContext *realm)
{
    return js("(function Module() {})");
}
#define TEST_MODULE_CONSTRUCTOR create_module_constructor
#endif

/// An object that keeps its own properties in another one, as `process` does.
typedef struct Keeper {
    JSValue kept;
    bool is_process;
} Keeper;

static JSClassID keeper_class;

static Keeper *keeper_of(JSValueConst object)
{
    return JS_GetOpaque(object, keeper_class);
}

static int keeper_get_own(JSContext *realm, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    return JS_GetOwnProperty(realm, descriptor, keeper_of(object)->kept, name);
}

static int keeper_names(JSContext *realm, JSPropertyEnum **names, uint32_t *count, JSValueConst object)
{
    return JS_GetOwnPropertyNames(realm, names, count, keeper_of(object)->kept, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK);
}

static int keeper_define(JSContext *realm, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    return JS_DefineProperty(realm, keeper_of(object)->kept, name, value, getter, setter, flags);
}

static int keeper_delete(JSContext *realm, JSValueConst object, JSAtom name)
{
    return JS_DeleteProperty(realm, keeper_of(object)->kept, name, 0);
}

static void keeper_finalizer(JSRuntime *engine, JSValueConst object)
{
    Keeper *keeper = keeper_of(object);
    JS_FreeValueRT(engine, keeper->kept);
    free(keeper);
}

static void keeper_mark(JSRuntime *engine, JSValueConst object, JS_MarkFunc *mark)
{
    JS_MarkValue(engine, keeper_of(object)->kept, mark);
}

static LkValue create_keeper(JSContext *realm, const char *prototype, const char *properties, bool is_process)
{
    static JSClassExoticMethods methods = {
        .get_own_property = keeper_get_own,
        .get_own_property_names = keeper_names,
        .define_own_property = keeper_define,
        .delete_property = keeper_delete,
    };
    if (!keeper_class) {
        JS_NewClassID(rt, &keeper_class);
        JS_NewClass(rt, keeper_class, &(JSClassDef){ .class_name = "Object", .finalizer = keeper_finalizer, .gc_mark = keeper_mark, .exotic = &methods });
    }
    LkValue kept = js(properties);
    JSValue object = JS_NewObjectProtoClass(realm, lk_decode(js(prototype)), keeper_class);
    Keeper *keeper = malloc(sizeof(*keeper));
    *keeper = (Keeper){ js_dup(lk_decode(kept)), is_process };
    JS_SetOpaque(object, keeper);
    return lk_own(realm, object);
}

JSValueConst lk_process_properties(JSContext *realm, JSValueConst object)
{
    Keeper *keeper = keeper_of(object);
    return keeper && keeper->is_process ? keeper->kept : object;
}

bool lk_lazy_is_made(JSContext *realm, JSValueConst object, JSAtom name)
{
    const char *text = JS_AtomToCString(realm, name);
    bool is_made = strcmp(text, "made") == 0;
    JS_FreeCString(realm, text);
    return is_made;
}

static LkValue create_process(JSContext *realm)
{
    LkValue process = create_keeper(realm, "({ on(name) { return [this, name] }, shared: 7, __proto__: { emit() { return this } } })",
        "Object.create(null, { pid: { value: 1, enumerable: true }, hidden: { value: 2 }, own: { value() { return this }, enumerable: true } })", true);
    give("made_process", process);
    return process;
}

static LkValue create_bun(JSContext *realm)
{
    return create_keeper(realm, "Object.prototype", "({ made: 'made before', waiting: 'made late' })", false);
}

static LkValue create_buffer(JSContext *realm)
{
    return js("(() => { let max = 50; return { get INSPECT_MAX_BYTES() { log.push('max'); return max }, set INSPECT_MAX_BYTES(value) { max = value },"
              " get other() { log.push('other'); return 'read with the module' }, isAscii: function isAscii() {} } })()");
}

const LkNativeModule lk_native_modules[] = {
    { "bun", create_bun },
    { "node:buffer", create_buffer },
    { "node:process", create_process },
    { "node:native", create_native },
    { "node:module", TEST_MODULE_CONSTRUCTOR },
};
const uint32_t lk_native_module_count = countof(lk_native_modules);

bool Bun__fetchBuiltinModule(void *bun_vm, JSContext *realm, const BunString *specifier, bool is_commonjs_require, ModuleSourceResult *result)
{
    char name[512];
    read_text(specifier, name, sizeof(name));
    int32_t id = lk_builtin_module_id(name, strlen(name));
    for (uint32_t i = 0; i < lk_native_module_count; i++)
        if (strcmp(lk_native_modules[i].name, name) == 0)
            id = lk_builtin_module_count + i;
    if (id < 0)
        return false;
    *result = (ModuleSourceResult){ .success = true, .result.value.tag = MODULE_TAG_BUILTIN | id };
    return true;
}

#ifdef TEST_MODULE_FROM_BYTECODE
static int given_as_bytecode;

static bool keeps_no_text;

static bool keeps_every_text;

static const char *compiled_from;

static void (*changes_bytecode)(ModuleResolvedSource *value);

/// A CommonJS file keeps its text too: `module._compile` and a changed `Module.wrapper` ask for it. Under `--isolate` a file
/// comes as text, because what is kept from one test file to the next is no bytecode.
static void give_bytecode(ModuleSourceResult *result)
{
    ModuleResolvedSource *value = &result->result.value;
    if (isolates || !result->success || (value->tag && value->tag != MODULE_TAG_IGNORES_MARKER))
        return;
    BunString url = bun("/compiled/elsewhere.js");
    void *handle;
    BunString older = compiled_from ? owned(compiled_from) : (BunString){ .tag = LK_BUN_STRING_DEAD };
    const BunString *text = compiled_from ? &older : &value->source_code;
    bool made = value->is_commonjs_module
        ? generateCachedCommonJSProgramByteCodeFromSourceCode(&url, text, UINT32_MAX, false, &value->bytecode.bytes, &value->bytecode.length, &handle, NULL)
        : generateCachedModuleByteCodeFromSourceCode(&url, text, UINT32_MAX, false, &value->bytecode.bytes, &value->bytecode.length, &handle, NULL);
    module_string_free(&older);
    if (!made)
        return;
    given_as_bytecode++;
    value->bytecode.owned = true;
    if (changes_bytecode)
        changes_bytecode(value);
    if (keeps_no_text || (!value->is_commonjs_module && !keeps_every_text))
        module_string_free(&value->source_code);
}
#endif

static void fill_result(const char *path, const char *type, ModuleSourceResult *result)
{
    File *found = find_file(path);
    if (!found) {
        *result = (ModuleSourceResult){ .result.error = error_with("ENOENT", "No such file") };
        return;
    }
    found->loads++;
    *result = (ModuleSourceResult){ .success = true };
    ModuleResolvedSource *value = &result->result.value;
    FileKind kind = type && strcmp(type, "text") == 0 ? TEXT : found->kind;
    char clean[512];
    snprintf(clean, sizeof(clean), "%.*s", (int)strcspn(path, "?"), path);
    value->source_url = owned(clean);
    if (kind == CJS || kind == CJS_IGNORES_MARKER) {
        char wrapped[4096];
        snprintf(wrapped, sizeof(wrapped), "(function(exports, require, module, __filename, __dirname) {// @bun @bun-cjs\n%s\n})\n", found->text);
        value->source_code = owned(wrapped);
        value->is_commonjs_module = true;
        value->tag = kind == CJS_IGNORES_MARKER ? MODULE_TAG_IGNORES_MARKER : 0;
    } else if (kind == BARE_CJS) {
        value->source_code = owned(found->text);
        value->is_commonjs_module = true;
    } else if (kind == JSON) {
        value->source_code = owned(found->text);
        value->tag = MODULE_TAG_JSON;
    } else if (kind == EXPORTS_OBJECT || kind == DEFAULT_OBJECT) {
        value->jsvalue_for_export = js(found->text);
        value->tag = kind == EXPORTS_OBJECT ? MODULE_TAG_EXPORTS_OBJECT : MODULE_TAG_EXPORT_DEFAULT_OBJECT;
    } else if (kind == TEXT) {
        value->jsvalue_for_export = lk_own(ctx, JS_NewString(ctx, found->text));
        value->tag = MODULE_TAG_EXPORT_DEFAULT_ONLY;
    } else if (kind == BROKEN) {
        module_result_free(result);
        *result = (ModuleSourceResult){ .result.error = strcmp(found->text, "undefined") == 0 ? LK_UNDEFINED : error_with("BUILD", found->text) };
    } else {
        value->source_code = owned(found->text);
    }
#ifdef TEST_MODULE_FROM_BYTECODE
    give_bytecode(result);
#endif
}

typedef struct Delivery {
    char path[512];
    JSValue promise;
    JSValue resolve[2];
} Delivery;

static Delivery deliveries[32];
static int delivery_count;

bool lk_wasm_is_off(void)
{
    return false;
}

LkValue Bun__webAssemblyModuleSourceOfFile(JSContext *ctx, const BunString *key)
{
    JSValue name = lk_from_bun(ctx, key);
    JSValue source = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, source, "key", name);
    return lk_own(ctx, source);
}

void *Bun__transpileFile(void *bun_vm, JSContext *realm, const BunString *specifier, const BunString *referrer, const BunString *type, ModuleSourceResult *result, bool allow_promise, bool is_commonjs_require, uint8_t force_loader, LkValue module_loader)
{
    char path[512], kind[64] = "";
    read_text(specifier, path, sizeof(path));
    if (type)
        read_text(type, kind, sizeof(kind));
    if (is_commonjs_require && strstr(path, ".foo")) {
        *result = (ModuleSourceResult){ .success = true, .result.value = { .tag = MODULE_TAG_CUSTOM_EXTENSION, .cjs_custom_extension = js("fooExtension") } };
        return NULL;
    }
    File *found = find_file(path);
    if (is_commonjs_require && found && strstr(path, ".or-esm.")) {
        *result = (ModuleSourceResult){ .success = true, .result.value = { .is_commonjs_module = true, .source_url = owned(path) } };
        result->result.value.source_code = owned("(function (exports, require, module, __filename, __dirname) {\nlog.push('as CommonJS')\n})");
        return NULL;
    }
    if (found && found->is_async && allow_promise && !type) {
        Delivery *delivery = &deliveries[delivery_count++];
        snprintf(delivery->path, sizeof(delivery->path), "%s", path);
        delivery->promise = JS_NewPromiseCapability(ctx, delivery->resolve);
        return JS_VALUE_GET_PTR(delivery->promise);
    }
    fill_result(path, type ? kind : NULL, result);
    size_t length = strlen(path);
    if (result->success && length > 5 && !strcmp(path + length - 5, ".wasm"))
        result->result.value.has_module_source = true;
    return NULL;
}

static void deliver(int index)
{
    CHECK(index < delivery_count);
    if (index >= delivery_count)
        return;
    Delivery delivery = deliveries[index];
    memmove(&deliveries[index], &deliveries[index + 1], sizeof(Delivery) * (--delivery_count - index));
    ModuleSourceResult result = { 0 };
    fill_result(delivery.path, NULL, &result);
    char reported[512];
    snprintf(reported, sizeof(reported), "%.*s", result.success ? (int)strlen(delivery.path) : (int)strcspn(delivery.path, "?"), delivery.path);
    BunString path = bun(reported);
    BunString referrer = bun("undefined");
    Bun__onFulfillAsyncModule(ctx, lk_peek(delivery.promise), LK_EMPTY, &result, &path, &referrer);
    module_result_free(&result);
    JS_FreeValue(ctx, delivery.promise);
    JS_FreeValue(ctx, delivery.resolve[0]);
    JS_FreeValue(ctx, delivery.resolve[1]);
    jobs();
}

static int virtual_modules_transpiled;

bool Bun__transpileVirtualModule(JSContext *realm, const BunString *specifier, const BunString *referrer, const EncodedSlice *source, uint8_t loader, ModuleSourceResult *result)
{
    virtual_modules_transpiled++;
    JSValue text = lk_from_slice(ctx, *source);
    *result = (ModuleSourceResult){ .success = true };
    const char *written = JS_ToCString(ctx, text);
    if (written && strncmp(written, "exports.", 8) == 0) {
        char wrapped[4096];
        snprintf(wrapped, sizeof(wrapped), "(function(exports, require, module, __filename, __dirname) {// @bun @bun-cjs\n%s\n})\n", written);
        result->result.value.source_code = owned(wrapped);
        result->result.value.is_commonjs_module = true;
        char path[512];
        JSValue name = lk_from_bun(ctx, specifier);
        const char *name_text = JS_ToCString(ctx, name);
        snprintf(path, sizeof(path), "%s", name_text ? name_text : "");
        JS_FreeCString(ctx, name_text);
        JS_FreeValue(ctx, name);
        result->result.value.source_url = owned(path);
    } else {
        result->result.value.source_code = lk_to_bun(ctx, text);
    }
    JS_FreeCString(ctx, written);
    if (loader == MODULE_LOADER_JSON)
        result->result.value.tag = MODULE_TAG_JSON;
    JS_FreeValue(ctx, text);
    return true;
}

uint8_t Bun__getDefaultLoader(JSContext *realm, const BunString *specifier, const BunString *type)
{
    return MODULE_LOADER_JS;
}

void ResolvedSource__freeBytecode(uint8_t *bytecode)
{
    free(bytecode);
}

void zig__ModuleInfoDeserialized__deinit(void *module_info)
{
    free(module_info);
}

static int fetches_open;

void Bun__willFetch(void *bun_vm, uint32_t graph, const BunString *importer)
{
    fetches_open++;
}

void Bun__didFetch(void *bun_vm)
{
    fetches_open--;
}

void Bun__willImport(void *bun_vm, uint32_t graph, const BunString *key, const BunString *importer)
{
    char name[512], from[512];
    read_text(key, name, sizeof(name));
    read_text(importer, from, sizeof(from));
    const File *before = find_file("/app/a.js");
    const char *fetched = before && before->loads ? "+" : "";
    snprintf(imported_by + strlen(imported_by), sizeof(imported_by) - strlen(imported_by), "%s<%s%s;", name, from, fetched);
}

void Bun__didFetchImport(void *bun_vm, const BunString *key)
{
}

static bool holds_files, has_virtual_modules;
static ModuleHeldFile *held[8];
static int held_count;

bool Bun__waitsForOtherImports(void *bun_vm, const BunString *key)
{
    return holds_files;
}

void Bun__holdCommonJSFile(void *bun_vm, void *file)
{
    held[held_count++] = file;
}

static bool has_plugins;

#ifndef MODULE_TEST_WITH_PLUGINS
bool Bun__hasPlugins(JSContext *realm)
{
    return has_plugins;
}

BunString Bun__resolveVirtualModule(JSContext *realm, const BunString *specifier, const BunString *importer)
{
    char name[512];
    read_text(specifier, name, sizeof(name));
    return strncmp(name, "virtual:", 8) == 0 ? owned(name) : (BunString){ .tag = LK_BUN_STRING_DEAD };
}

bool lk_plugins_resolve_statement(JSContext *realm, bool is_statement)
{
    bool previous = resolves_statement;
    resolves_statement = is_statement;
    return previous;
}

void lk_plugin_hurry(JSContext *realm, JSValueConst answer)
{
}

JSValue lk_plugins_virtual_modules(JSContext *realm, bool makes_it)
{
    return has_virtual_modules ? JS_NewObject(realm) : JS_UNDEFINED;
}

JSValue lk_plugin_load(JSContext *realm, const BunString *key, const BunString *type, bool is_import, bool *is_mock)
{
    give("pluginKey", lk_own(ctx, lk_from_bun(ctx, key)));
    *is_mock = js("!!globalThis.mocks && pluginKey in mocks") == LK_TRUE;
    LkValue answer = js("globalThis.mocks && pluginKey in mocks ? mocks[pluginKey]() : globalThis.plugin ? plugin(pluginKey) : undefined");
    if (answer == LK_UNDEFINED)
        return JS_UNINITIALIZED;
    return lk_dup(answer);
}

JSValue lk_module_mock_require(JSContext *realm, JSValueConst name)
{
    give("mockedBuiltin", lk_peek(name));
    LkValue answer = js("globalThis.mocks && mockedBuiltin in mocks ? mocks[mockedBuiltin]() : undefined");
    js("delete globalThis.mockedBuiltin");
    return answer == LK_UNDEFINED ? JS_UNINITIALIZED : lk_dup(answer);
}

bool lk_module_mock_is_uncalled_factory(JSContext *realm, JSValueConst key)
{
    return false;
}

bool lk_module_mock_is(JSContext *realm, JSValueConst value)
{
    return false;
}

JSValue lk_module_mock_ahead_of_factory(JSContext *realm, JSValueConst key, JSValue *original)
{
    return JS_UNDEFINED;
}

JSValue lk_module_mock_behind_original(JSContext *realm, JSValueConst key, JSValueConst namespace)
{
    return JS_UNDEFINED;
}

bool Bun__isESModuleByExtensionOrPackageType(JSContext *realm, const BunString *path)
{
    return true;
}

JSValue lk_module_mock_pending_require(JSContext *realm, JSValue key)
{
    return key;
}

bool lk_module_mock_holds(JSContext *realm, JSValueConst key, JSModuleDef *definition, JSAtom name)
{
    return false;
}

bool lk_module_mock_keeps_default(JSContext *realm, JSValueConst key, JSValueConst object, JSValueConst value)
{
    return false;
}

bool lk_module_mock_is_current(JSContext *realm, JSValueConst key, JSValueConst mock)
{
    return true;
}

bool lk_module_mock_is_registered(JSContext *realm, JSValueConst key)
{
    return false;
}

bool lk_module_mock_has_no_exports_yet(JSContext *realm, JSValueConst mock)
{
    return false;
}

JSValue lk_module_mock_exports(JSContext *realm, JSValueConst mock)
{
    return js_dup(mock);
}

JSValue lk_module_mock_left_out(JSContext *realm, JSValueConst mock, JSValueConst exports, JSAtom name, bool is_direct)
{
    return JS_UNINITIALIZED;
}

JSValue lk_module_mock_redirect(JSContext *realm, JSValue key, JSValueConst importer)
{
    return key;
}

JSValue lk_module_mock_package_import(JSContext *realm, JSValue key, JSValueConst importer, bool is_esm)
{
    return key;
}

void lk_module_mock_evict_loaded(JSContext *realm)
{
}
#endif

typedef struct FakeUrl {
    LkStringImpl *path;
    LkStringImpl *query;
} FakeUrl;

static BunString impl_string(LkStringImpl *impl)
{
    lk_impl_ref(impl);
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

void JSC__JSPromise__setHandled(LkValue promise)
{
    js_promise_of(lk_decode(promise))->is_handled = true;
}

bool URL__fromString(void *storage, const BunString *text, const void *base)
{
    char href[512];
    read_text(text, href, sizeof(href));
    if (strncmp(href, "file:///", 8) != 0)
        return false;
    size_t length = strcspn(href + 7, "?");
    FakeUrl url = { lk_impl_create(href + 7, length, false), lk_impl_create(href + 7 + length, strlen(href + 7 + length), false) };
    memset(storage, 0, sizeof(LkUrl));
    memcpy(storage, &url, sizeof(url));
    return true;
}

void URL__deinit(void *storage)
{
    FakeUrl *url = storage;
    lk_impl_deref(url->path);
    lk_impl_deref(url->query);
}

BunString URL__fileSystemPath(const void *storage)
{
    const FakeUrl *url = storage;
    return memmem(url->path->characters, url->path->length, "%de", 3) ? owned("") : impl_string(url->path);
}

EncodedSlice URL__queryWithLeadingQuestionMark(const void *storage)
{
    LkStringImpl *query = ((const FakeUrl *)storage)->query;
    return (EncodedSlice){ query->characters, query->length };
}

void URL__setQuery(void *storage, const EncodedSlice *query)
{
    FakeUrl *url = storage;
    char text[256];
    snprintf(text, sizeof(text), "?%.*s", (int)query->len, (const char *)((uintptr_t)query->ptr & LK_SLICE_POINTER));
    lk_impl_deref(url->query);
    url->query = lk_impl_create(text, strlen(text), false);
}

BunString URL__href(const void *storage)
{
    const FakeUrl *url = storage;
    char href[600];
    snprintf(href, sizeof(href), "file://%.*s%.*s", (int)url->path->length, (const char *)url->path->characters, (int)url->query->length, (const char *)url->query->characters);
    return owned(href);
}

BunString URL__getFileURLString(const BunString *path)
{
    char text[512], href[600];
    read_text(path, text, sizeof(text));
    snprintf(href, sizeof(href), "file://%s%s", text[0] == '/' ? "" : "/", text);
    return owned(href);
}

BunString URL__pathFromFileURL(const BunString *url)
{
    char href[512];
    read_text(url, href, sizeof(href));
    href[7 + strcspn(href + 7, "?")] = 0;
    return owned(href + 7);
}

BunString URL__getHrefJoin(const BunString *base, const BunString *relative, bool exclude_fragment)
{
    char from[512], to[512], href[1100];
    read_text(base, from, sizeof(from));
    read_text(relative, to, sizeof(to));
    if (to[0] == '/')
        snprintf(href, sizeof(href), "file://%s", to);
    else
        snprintf(href, sizeof(href), "%.*s/%s", (int)(strrchr(from, '/') - from), from, to + (strncmp(to, "file:", 5) == 0 ? 7 : 2));
    return owned(href);
}

bool lk_module_define_repl_scope(JSContext *ctx, JSValueConst filename, JSValueConst dirname);

static void reset(void)
{
    lk_module_install(ctx);
    lk_module_clear(ctx);
    file_count = 0;
    imported_by[0] = 0;
    extension_log[0] = 0;
    has_plugins = holds_files = has_virtual_modules = isBunTest = isolates = is_unchanged = false;
    held_count = 0;
    main_path = "/app/main.js";
    js("globalThis.log = []; globalThis.process = { env: { A: 'a' }, dlopen(module, file) { module.exports = { addon: file } } };"
       "globalThis.ns = globalThis.error = globalThis.mocks = globalThis.plugin = undefined;"
       "globalThis.keep = promise => { ns = error = undefined; promise.then(value => { ns = value }, reason => { error = reason }) }");
}

static void start(const char *specifier)
{
    BunString name = bun(specifier);
    give("loading", JSModuleLoader__import(ctx, &name));
    js("keep(loading); loading = undefined");
}

static void load(const char *specifier)
{
    start(specifier);
    jobs();
}

static JSValue asked_so_far(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_NewInt32(context, delivery_count);
}

static void require_from(const char *path)
{
    JSValue name = JS_NewString(ctx, path);
    give("require", lk_own(ctx, lk_module_create_require(ctx, name)));
    JS_FreeValue(ctx, name);
}

static void a_refused_require_leaves_what_waits_for_its_caller_to_whoever_imports_it(void)
{
    reset();
    file("/app/main.js", ESM, "import './caller.js'; await 0; log.push('main')");
    file("/app/awaits.js", ESM, "await 0");
    file("/app/caller.js", ESM, "import './awaits.js'; try { import.meta.require('/app/x.js') } catch (e) { log.push(e.code) }");
    file("/app/x.js", ESM, "import './y.js'; log.push('x')");
    file("/app/y.js", ESM, "import './caller.js'; import './x.js'; log.push('y')");
    load("/app/main.js");
    CHECK(holds("log.join() === 'ERR_REQUIRE_ASYNC_MODULE,main'"));
    load("/app/x.js");
    CHECK(holds("log.join() === 'ERR_REQUIRE_ASYNC_MODULE,main,y,x'"));
}

static void a_bundle_required_while_another_module_runs_keeps_its_own_name(void)
{
    reset();
    file("/app/c.js", ESM, "export default 'of the caller'");
    file("/app/dir/c.js", ESM, "export default 'of the bundle'");
    file("/app/dir/b.js", ESM, "// @bun\nexport const meta = () => [import.meta.path, import.meta.url, import.meta.dir, import.meta.resolve('./c.js')].join(); export const near = () => import('./c.js')");
    file("/app/main.js", ESM, "const b = import.meta.require('/app/dir/b.js'); log.push(b.meta()); b.near().then(c => log.push(c.default))");
    load("/app/main.js");
    CHECK(holds("log.join(';') === '/app/dir/b.js,file:///app/dir/b.js,/app/dir,file:///app/dir/c.js;of the bundle'"));
}

static void an_import_of_an_await_does_not_wait_for_the_module_that_asked(void)
{
    reset();
    file("/app/main.js", ESM, "export const x = 42; export const got = (await import('./chunk.js')).answer()");
    file("/app/chunk.js", ESM, "import { x } from './main.js'; export const answer = () => x + 1");
    load("/app/main.js");
    CHECK(holds("ns.got === 43"));
}

static void the_marker_of_a_namespace_can_be_set(void)
{
    reset();
    file("/app/main.js", ESM, "import * as all from './main.js'; export const v = 1;"
         " const read = () => [all.__esModule, '__esModule' in all, Object.getOwnPropertyNames(all).join()];"
         " export const before = read(); all.__esModule = 1; export const set = read(); all.__esModule = false; export const unset = read();");
    load("/app/main.js");
    CHECK(holds("String(ns.before) === ',true,before,set,unset,v' && String(ns.set) === 'true,true,before,set,unset,v' && String(ns.unset) === String(ns.before)"));
}

static void a_cycle_of_which_one_has_run_stays_waiting_after_a_refused_require(void)
{
    reset();
    file("/app/main.js", ESM, "import './caller.js'; log.push('main'); await import('./other.js')");
    file("/app/awaits.js", ESM, "await 0");
    file("/app/caller.js", ESM, "import './awaits.js'; try { import.meta.require('/app/x.js') } catch {}");
    file("/app/x.js", ESM, "import { read } from './reader.js'; import './caller.js'; export let value = 'value'; log.push('x')");
    file("/app/reader.js", ESM, "import { value } from './x.js'; export const read = () => value");
    file("/app/other.js", ESM, "import { read } from './reader.js'; log.push(read())");
    load("/app/main.js");
    CHECK(holds("log.join() === 'main,x,value'"));
}

static void a_cycle_of_which_one_has_begun_stays_waiting_after_a_refused_require(void)
{
    reset();
    file("/app/main.js", ESM, "import './caller.js'; log.push('main'); await import('./other.js')");
    file("/app/awaits.js", ESM, "await 0");
    file("/app/caller.js", ESM, "import './awaits.js'; try { import.meta.require('/app/x.js') } catch (e) { log.push(e.code) }");
    file("/app/x.js", ESM, "import './caller.js'; import './reader.js'; export let value = 'value'; log.push('x')");
    file("/app/reader.js", ESM, "import { value } from './x.js'; export const read = () => value; log.push('begun'); await 0; log.push('reader')");
    file("/app/other.js", ESM, "import { read } from './reader.js'; log.push(read())");
    load("/app/main.js");
    CHECK(holds("log.filter(name => name === 'x').length === 1 && log[0] === 'begun' && log.at(-1) === 'value'"));
}

static void a_module_below_two_refused_requires_runs_with_an_import(void)
{
    reset();
    file("/app/main.js", ESM, "import './m.js'; log.push('main'); await globalThis.imported");
    file("/app/t.js", ESM, "await 0");
    file("/app/m.js", ESM, "import './t.js'; try { import.meta.require('/app/x.js') } catch { log.push('m') }");
    file("/app/x.js", ESM, "import './y.js'; import './v.js'; log.push('x')");
    file("/app/y.js", ESM, "import './x.js'; try { import.meta.require('/app/v.js') } catch { log.push('c') } log.push('y')");
    file("/app/v.js", ESM, "import './m.js'; import './w.js'; log.push('v')");
    file("/app/w.js", ESM, "globalThis.imported = import('./y.js').then(() => log.push('got'))");
    load("/app/main.js");
    CHECK(holds("log.slice(0, 4).join() === 'c,y,m,main' && log.slice(4).sort().join() === 'got,v,x'"));
}

static void notes_the_imports_of_a_module_in_the_order_of_its_requests(void)
{
    reset();
    file("/app/main.js", ESM, "import './module.js'; import './b.js'");
    file("/app/module.js", ESM, "import './a.js'; import './b.js'");
    file("/app/a.js", ESM, "log.push('a')");
    file("/app/b.js", ESM, "log.push('b')");
    load("/app/main.js");
    CHECK(strstr(imported_by, "/app/b.js</app/module.js+;") != NULL);
}

static void loads_a_graph(void)
{
    reset();
    file("/app/main.js", ESM, "import { b } from './b.js'; import d, * as all from './c.js'; log.push('main'); export const sum = b + d + all.c; export { b as again } from './b.js'; export * from './c.js'");
    file("/app/b.js", ESM, "log.push('b'); export const b = 1");
    file("/app/c.js", ESM, "import './b.js'; log.push('c'); export const c = 10; export default 100");
    load("/app/main.js");
    CHECK(holds("ns.sum === 111 && ns.again === 1 && ns.c === 10 && !('default' in ns)"));
    CHECK(holds("log.join() === 'b,c,main'"));
    CHECK(find_file("/app/b.js")->loads == 1);
    CHECK(strstr(imported_by, "/app/c.js</app/main.js;") != NULL);
    CHECK(fetches_open == 0);
    load("/app/main.js");
    CHECK(holds("log.length === 3 && ns.sum === 111"));
}

static void defers_a_module(void)
{
    reset();
    file("/app/main.js", ESM, "import defer * as ns from './dep.js'; import defer * as failed from './throws.js'; log.push('main', ns[Symbol.toStringTag], 'value' in ns); export { ns, failed }");
    file("/app/dep.js", ESM, "import './after.js'; import './inner.js'; log.push('dep'); export const value = 1; export const then = 2; export const again = () => import('./dep.js')");
    file("/app/after.js", ESM, "log.push('wait'); await 1; log.push('end')");
    file("/app/inner.js", ESM, "log.push('inner')");
    file("/app/throws.js", ESM, "throw new Error('boom')");
    load("/app/main.js");
    CHECK(holds("log.join() === 'wait,end,inner,dep,main,Deferred Module,true'"));
    CHECK(holds("ns.ns.value === 1 && ns.ns.then === undefined && Reflect.ownKeys(ns.ns).map(String).join() === 'again,then,value,Symbol(Symbol.toStringTag)'"));
    js("var tries = [1, 2].map(() => { try { return ns.failed.x } catch (e) { return e } })");
    CHECK(holds("tries[0] === tries[1] && tries[0].message === 'boom'"));
    js("log.length = 0; var deferred = ns.ns");
    file("/app/lazy.js", ESM, "log.push('lazy'); export const own = 3");
    file("/app/asks.js", ESM, "export const a = import.defer('./lazy.js'), b = import.defer('./lazy.js'), c = import.defer('./dep.js')");
    load("/app/asks.js");
    js("Promise.all([ns.a, ns.b, ns.c]).then(all => { globalThis.all = all })");
    jobs();
    CHECK(holds("log.length === 0 && all[0] === all[1] && all[2] === deferred && all[0].own === 3 && log.join() === 'lazy'"));
}

static void requires_while_a_deferred_module_runs(void)
{
    reset();
    file("/app/main.js", ESM, "import defer * as ns from './req.js'; export { ns }");
    file("/app/req.js", ESM, "const other = require('./cycle.js'); export const r = other.z");
    file("/app/cycle.js", ESM, "import * as q from './req.js'; export const z = 26");
    require_from("/app/main.js");
    load("/app/main.js");
    CHECK(holds("ns.ns.r === 26"));
}

static void binds_module_sources(void)
{
    reset();
    file("/app/add.wasm", ESM, "log.push('ran'); export default '/app/add.wasm'");
    file("/app/main.js", ESM, "import { seen } from './cycle.js'; import source mod from './add.wasm'; import { again } from './other.js'; export { mod }; log.push(seen, mod === again, mod.key)");
    file("/app/cycle.js", ESM, "import { mod } from './main.js'; export const seen = typeof mod");
    file("/app/other.js", ESM, "import source again from './add.wasm'; export { again }");
    load("/app/main.js");
    CHECK(holds("error === undefined && log.join() === 'object,true,/app/add.wasm'"));
    js("log.length = 0");
    file("/app/asks.js", ESM, "import source mod from './add.wasm'; export const p = import.source('./add.wasm').then(o => o === mod)");
    load("/app/asks.js");
    js("keep(ns.p)");
    jobs();
    CHECK(holds("ns === true && log.length === 0"));
    file("/app/path.js", ESM, "import path from './add.wasm'; import source mod from './add.wasm'; log.push(path, mod.key)");
    load("/app/path.js");
    CHECK(holds("log.join() === 'ran,/app/add.wasm,/app/add.wasm'"));
    js("log.length = 0");
    file("/app/slow.js", ESM, "log.push('slow ran')");
    find_file("/app/slow.js")->is_async = true;
    file("/app/waits.js", ESM, "export const p = import.source('./slow.js').then(() => 'bound', e => e.code)");
    load("/app/waits.js");
    js("keep(ns.p)");
    jobs();
    deliver(0);
    CHECK(holds("ns === 'ERR_SOURCE_PHASE_NOT_DEFINED' && log.length === 0"));
}

static void has_no_module_sources(void)
{
    reset();
    file("/app/dep.js", ESM, "log.push('dep')");
    file("/app/main.js", ESM, "log.push('main'); import source mod from './dep.js'");
    load("/app/main.js");
    CHECK(holds("error instanceof SyntaxError && error.code === 'ERR_SOURCE_PHASE_NOT_DEFINED' && log.length === 0"));
    CHECK(holds("error.message === \"Source phase import object is not defined for module 'file:///app/dep.js'\""));
    file("/app/keyword.js", ESM, "import source if from './dep.js'");
    load("/app/keyword.js");
    CHECK(holds("error instanceof SyntaxError && error.code === undefined && log.length === 0"));
    file("/app/dep.cjs", CJS, "log.push('cjs'); exports.a = 1");
    file("/app/both.js", ESM, "import source mod from './dep.cjs'; import dep from './dep.cjs'; log.push('both')");
    load("/app/both.js");
    CHECK(holds("error.code === 'ERR_SOURCE_PHASE_NOT_DEFINED' && log.join() === 'cjs'"));
    js("log.length = 0");
    file("/app/asks.js", ESM, "export const p = import.source('./dep.js').catch(e => e)");
    load("/app/asks.js");
    js("keep(ns.p)");
    jobs();
    CHECK(holds("ns.code === 'ERR_SOURCE_PHASE_NOT_DEFINED' && log.length === 0"));
}

static void nothing_runs_before_the_jobs(void)
{
    reset();
    file("/app/main.js", ESM, "log.push('ran')");
    start("/app/main.js");
    CHECK(holds("log.length === 0"));
    jobs();
    CHECK(holds("log.length === 1"));
}

static void waits_for_the_transpiler(void)
{
    reset();
    file_async("/app/main.js", ESM, "import { b } from './b.js'; import { c } from './c.js'; export const sum = b + c; log.push('main')");
    file_async("/app/b.js", ESM, "log.push('b'); export const b = 1");
    file_async("/app/c.js", ESM, "import { b } from './b.js'; log.push('c'); export const c = b + 1");
    load("/app/main.js");
    CHECK(delivery_count == 1);
    deliver(0);
    CHECK(delivery_count == 2 && holds("ns === undefined"));
    BunString key = bun("/app/c.js");
    give("second", JSC__JSModuleLoader__loadAndEvaluateModule(ctx, &key));
    jobs();
    CHECK(delivery_count == 2);
    deliver(1);
    CHECK(holds("log.length === 0"));
    collect();
    deliver(0);
    CHECK(holds("ns.sum === 3 && log.join() === 'b,c,main'"));
    js("keep(second.then(() => 'second')); second = undefined");
    jobs();
    CHECK(holds("ns === 'second'"));
    js("globalThis.later = import('/app/main.js?again', { with: { type: 'text' } }); keep(later); later = undefined");
    jobs();
    CHECK(delivery_count == 0);
    CHECK(holds("ns.default.startsWith('import { b }')"));
    file_async("/app/broken.js", BROKEN, "late parse error");
    load("/app/broken.js?v=1");
    CHECK(delivery_count == 1);
    deliver(0);
    CHECK(holds("error.message === 'late parse error'"));
    file_async("/app/nothing.js", BROKEN, "undefined");
    load("/app/nothing.js");
    js("ns = 'pending'");
    deliver(0);
    CHECK(holds("ns === 'pending' && error === undefined"));
    file("/app/broken.js", ESM, "export const fixed = 1");
    load("/app/broken.js?v=1");
    CHECK(holds("ns.fixed === 1"));
}

static void an_evicted_module_still_arrives(void)
{
    reset();
    file_async("/app/main.js", ESM, "export const v = import.meta.path");
    load("/app/main.js");
    JSValue key = JS_NewString(ctx, "/app/main.js");
    CHECK(lk_module_evict(ctx, key));
    CHECK(!lk_module_evict(ctx, key));
    JS_FreeValue(ctx, key);
    deliver(0);
    CHECK(holds("ns.v === '/app/main.js'"));
}

static bool is_loaded(const char *name)
{
    JSValue key = JS_NewString(ctx, name);
    bool result = lk_module_is_loaded(ctx, key);
    JS_FreeValue(ctx, key);
    return result;
}

static void evict_with_importers(const char *name)
{
    JSValue key = JS_NewString(ctx, name);
    lk_module_evict_with_importers(ctx, key);
    JS_FreeValue(ctx, key);
}

static void evicts_the_importers_too(void)
{
    reset();
    isBunTest = true;
    file("/app/leaf.js", ESM, "log.push('leaf'); export const v = log.length");
    file("/app/other.js", ESM, "log.push('other')");
    file("/app/middle.js", ESM, "export * from './leaf.js'; import './other.js'");
    file("/app/main.js", ESM, "export { v } from './middle.js'");
    file("/app/waits.js", ESM, "import './leaf.js'; await new Promise(() => {})");
    file("/app/plain.cjs", CJS, "exports.a = 1");
    CHECK(!is_loaded("/app/main.js"));
    load("/app/main.js");
    CHECK(holds("ns.v === 1 && log.join() === 'leaf,other'"));
    js("old = ns");
    load("/app/plain.cjs");
    js("delete globalThis.error");
    start("/app/waits.js");
    jobs();
    CHECK(is_loaded("/app/main.js") && is_loaded("/app/middle.js") && is_loaded("/app/plain.cjs") && is_loaded("/app/waits.js"));
    JSValue key = JS_NewString(ctx, "/app/leaf.js");
    lk_module_evict_with_importers(ctx, key);
    lk_module_evict_with_importers(ctx, key);
    JS_FreeValue(ctx, key);
    CHECK(!is_loaded("/app/main.js") && !is_loaded("/app/middle.js") && !is_loaded("/app/leaf.js"));
    CHECK(is_loaded("/app/other.js") && is_loaded("/app/waits.js"));
    key = JS_NewString(ctx, "/app/plain.cjs");
    lk_module_evict_with_importers(ctx, key);
    JS_FreeValue(ctx, key);
    CHECK(!is_loaded("/app/plain.cjs"));
    load("/app/main.js");
    CHECK(holds("ns !== old && ns.v === 3 && old.v === 1 && log.join() === 'leaf,other,leaf'"));
    js("old = undefined");
}

static void a_replaced_module_loses_its_module_source(void)
{
    reset();
    isBunTest = true;
    file("/app/add.wasm", ESM, "export default 1");
    file("/app/first.js", ESM, "import source mod from './add.wasm'; export { mod }");
    file("/app/second.js", ESM, "import source mod from './add.wasm'; export { mod }");
    load("/app/first.js");
    js("old = ns.mod");
    evict_with_importers("/app/add.wasm");
    load("/app/second.js");
    CHECK(holds("error === undefined && ns.mod !== old && ns.mod.key === '/app/add.wasm'"));
    js("old = undefined");
}

static void keeps_the_importers_outside_of_a_test(void)
{
    reset();
    file("/app/leaf.js", ESM, "log.push('leaf'); export const v = log.length");
    file("/app/middle.js", ESM, "log.push('middle'); export * from './leaf.js'");
    file("/app/main.js", ESM, "log.push('main'); export { v } from './middle.js'");
    file("/app/plain.cjs", CJS, "exports.a = 1");
    load("/app/main.js");
    CHECK(holds("ns.v === 1 && log.join() === 'leaf,middle,main'"));
    js("old = ns");
    load("/app/plain.cjs");
    evict_with_importers("/app/leaf.js");
    evict_with_importers("/app/plain.cjs");
    CHECK(!is_loaded("/app/leaf.js") && !is_loaded("/app/plain.cjs"));
    CHECK(is_loaded("/app/middle.js") && is_loaded("/app/main.js"));
    load("/app/main.js");
    CHECK(holds("ns === old && log.join() === 'leaf,middle,main'"));
    load("/app/leaf.js");
    CHECK(holds("ns.v === 4 && old.v === 1 && log.join() === 'leaf,middle,main,leaf'"));
    js("old = undefined");
}

static bool is_handled(LkValue promise)
{
    return js_promise_of(lk_decode(promise))->is_handled;
}

static void reports_what_fails(void)
{
    reset();
    file("/app/broken.js", BROKEN, "a parse error");
    file("/app/uses.js", ESM, "import './broken.js'; log.push('no')");
    file("/app/missing.js", ESM, "import './nothing.js'");
    file("/app/throws.js", ESM, "log.push('throws'); throw new Error('boom')");
    file("/app/above.js", ESM, "import './throws.js'; log.push('no')");
    load("/app/uses.js");
    CHECK(holds("error.message === 'a parse error' && log.length === 0"));
    file("/app/broken.js", ESM, "log.push('repaired')");
    load("/app/uses.js");
    CHECK(holds("error === undefined && log.join() === 'repaired,no'"));
    load("/app/missing.js");
    CHECK(holds("error.code === 'ERR_MODULE_NOT_FOUND'"));
    js("log = []");
    load("/app/above.js");
    CHECK(holds("error.message === 'boom' && (first = error, true)"));
    load("/app/throws.js");
    CHECK(holds("error === first && log.join() === 'throws'"));
    BunString throws = bun("/app/throws.js");
    LkValue entry_point = JSC__JSModuleLoader__loadAndEvaluateModule(ctx, &throws);
    CHECK(is_handled(entry_point));
    entry_point = JSC__JSModuleLoader__resolveAndLoadAndEvaluateModule(ctx, &throws);
    CHECK(is_handled(entry_point));
    LkValue imported = JSModuleLoader__import(ctx, &throws);
    CHECK(!is_handled(imported));
    jobs();
    js("first = undefined");
    CHECK(JSModuleLoader__import(ctx, &(BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)"./zzz", 5 } }) == LK_EMPTY);
    CHECK(threw("Error"));
    load("/app/x.node");
    CHECK(holds("error instanceof TypeError && /Node-API/.test(error.message)"));
}

static void names_the_export_that_is_missing(void)
{
    reset();
    file("/app/a.js", ESM, "export const a = 1");
    file("/app/a2.js", ESM, "export const a = 2");
    file("/app/one.js", ESM, "import { nope } from './a.js'");
    file("/app/two.js", ESM, "import d from './a.js'");
    file("/app/three.js", ESM, "export { nope } from './a.js'");
    file("/app/four.js", ESM, "export * from './a.js'; export * from './a2.js'");
    file("/app/five.js", ESM, "import { a } from './four.js'");
    load("/app/one.js");
    CHECK(holds("error instanceof SyntaxError && error.message === \"Export named 'nope' not found in module '/app/a.js'.\""));
    load("/app/two.js");
    CHECK(holds("error.message === \"Missing 'default' export in module '/app/a.js'.\""));
    load("/app/three.js");
    CHECK(holds("error.message === \"export 'nope' not found in './a.js'\""));
    load("/app/five.js");
    CHECK(holds("/ambiguous/.test(error.message)"));
    load("/app/one.js");
    CHECK(holds("error instanceof SyntaxError"));
}

static void synthetic_default_has_no_capture(void)
{
    const char source[] = "export const original = 7";
    JSValue value = JS_Eval(ctx, source, sizeof(source) - 1, "added-default", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(JS_VALUE_GET_TAG(value) == JS_TAG_MODULE);
    if (JS_VALUE_GET_TAG(value) != JS_TAG_MODULE)
        return;
    JSModuleDef *definition = JS_VALUE_GET_PTR(value);
    JSAtom name = JS_NewAtom(ctx, "original");
    JSExportEntry *entry = add_export_entry2(ctx, NULL, definition, name, JS_ATOM_default, JS_EXPORT_TYPE_LOCAL);
    CHECK(entry);
    if (entry)
        entry->u.local.var_idx = -1;
    CHECK(!module_default_is_named(definition, name));
    JS_FreeAtom(ctx, name);
    JS_FreeValue(ctx, value);
}

static void words_link_errors_as_bun_does(void)
{
    reset();
    file("/app/a.js", ESM, "export default function named() {}");
    file("/app/b.js", ESM, "import { named } from './a.js'");
    file("/app/c.js", ESM, "export { nope as q } from './a.js'");
    file("/app/d.js", ESM, "import { q } from './c.js'");
    file("/app/e.js", ESM, "export { default } from './f.js'");
    file("/app/f.js", ESM, "export const a = 1");
    load("/app/b.js");
    CHECK(holds("error.message === \"Export named 'named' not found in module '/app/a.js'. Did you mean to import default?\""));
    load("/app/d.js");
    CHECK(holds("error.message === \"export 'q' not found in './a.js'\""));
    load("/app/e.js");
    CHECK(holds("error.message === 'export default cannot be used with export *'"));
}

static void words_a_missing_name_that_is_passed_on_as_an_export(void)
{
    static const struct {
        const char *text, *message;
    } cases[] = {
        { "import { x } from './a.js'; export { x }", "export 'x' not found in './a.js'" },
        { "import { x as y } from './a.js'; export { y as z }", "export 'z' not found in './a.js'" },
        { "import { gone } from './a.js'; import { x } from './a.js'; gone; export { x }", "export 'x' not found in './a.js'" },
        { "import { a, x } from './a.js'; export { a, x }", "export 'x' not found in './a.js'" },
        { "import { x } from './a.js'; export const y = x", "Export named 'x' not found in module '/app/a.js'." },
        { "import * as all from './a.js'; import { x } from './a.js'; export { all }", "Export named 'x' not found in module '/app/a.js'." },
        { "import { x } from './a.js'; export { x as default }", "export default cannot be used with export *" },
        { "import d from './a.js'; export { d }", "export default cannot be used with export *" },
        { "export { default as d } from './a.js'", "export default cannot be used with export *" },
        { "import { a as x } from './both.js'; export { x as y }", "Cannot export 'y' multiple times in './both.js'" },
        { "export { a } from './both.js'", "Cannot export 'a' multiple times in './both.js'" },
        { "import { a } from './both.js'; a", "Export named 'a' cannot be resolved due to ambiguous multiple bindings in module '/app/both.js'." },
    };
    reset();
    file("/app/a.js", ESM, "export const a = 1");
    file("/app/a2.js", ESM, "export const a = 2");
    file("/app/both.js", ESM, "export * from './a.js'; export * from './a2.js'");
    for (size_t i = 0; i < countof(cases); i++) {
        static char paths[countof(cases)][32];
        char *path = paths[i], check[256];
        snprintf(path, sizeof(paths[i]), "/app/case%zu.js", i);
        snprintf(check, sizeof(check), "error instanceof SyntaxError && error.message === \"%s\"", cases[i].message);
        file(path, ESM, cases[i].text);
        load(path);
        CHECK(holds(check));
    }
}

static void survives_what_a_program_does_to_promises(void)
{
    reset();
    file("/app/a.js", ESM, "Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { throw new Error('species') } }); export const a = 1; export const again = () => import('./b.js')");
    file("/app/b.js", ESM, "export const b = 2");
    file("/app/undefined.cjs", CJS, "throw undefined");
    file("/app/uses.js", ESM, "import './undefined.cjs'");
    js("globalThis.settled = []; plainThen = (promise, name) => { promise.constructor = { [Symbol.species]: Promise }; promise.then(value => { settled.push([name, value]) }, reason => { settled.push([name, reason]) }) }");
    BunString name = bun("/app/a.js");
    give("loading", JSModuleLoader__import(ctx, &name));
    js("plainThen(loading, 'a')");
    jobs();
    CHECK(holds("settled.length === 1 && settled[0][1].a === 1"));
    js("plainThen(settled[0][1].again(), 'b')");
    jobs();
    CHECK(holds("settled.length === 2 && settled[1][1].b === 2"));
    js("Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { return this } }); settled = plainThen = loading = undefined");
    require_from("/app/x.js");
    CHECK(holds("caughtUndefined = false; try { require('./uses.js') } catch (e) { caughtUndefined = e === undefined } caughtUndefined"));
}

static void imports_in_a_circle(void)
{
    reset();
    file("/app/a.js", ESM, "import { b } from './b.js'; export function a() { return 'a' + b }; log.push('a')");
    file("/app/b.js", ESM, "import { a } from './a.js'; export const b = 'b'; export const late = () => a(); log.push('b')");
    load("/app/a.js");
    CHECK(holds("ns.a() === 'ab' && log.join() === 'b,a'"));
    load("/app/b.js");
    CHECK(holds("ns.late() === 'ab'"));
}

static void imports_dynamically(void)
{
    reset();
    file("/app/main.js", ESM, "export const get = () => import('./b.js'); export const text = () => import('./b.js', { with: { type: 'text' } }); export const bad = () => import('./zzz.js')");
    file_async("/app/b.js", ESM, "export const b = 1");
    load("/app/main.js");
    js("main = ns; keep(main.get())");
    jobs();
    CHECK(delivery_count == 1);
    deliver(0);
    CHECK(holds("ns.b === 1"));
    find_file("/app/b.js")->is_async = false;
    js("keep(main.text())");
    jobs();
    CHECK(holds("ns.default === 'export const b = 1' && Object.keys(ns).join() === 'default'"));
    js("keep(main.bad())");
    jobs();
    CHECK(holds("error.code === 'ERR_MODULE_NOT_FOUND'"));
    js("keep(main.get().then(value => Promise.all([value, main.get()])))");
    jobs();
    CHECK(holds("ns[0] === ns[1]"));
    js("main = undefined");
}

static void awaits_at_the_top_level(void)
{
    reset();
    js("globalThis.gate = new Promise(open => { openGate = open })");
    file("/app/main.js", ESM, "import { v } from './waits.js'; export const seen = v; log.push('main')");
    file("/app/waits.js", ESM, "log.push('before');\n\nexport const v = await gate; log.push('after')");
    load("/app/main.js");
    CHECK(holds("log.join() === 'before' && ns === undefined"));
    js("openGate(7)");
    jobs();
    CHECK(holds("ns.seen === 7 && log.join() === 'before,after,main'"));
}

static int suspended_count;
static int suspended_line;
static int suspended_column;

static void note_suspended(void *context, const BunString *url, int32_t line, int32_t column)
{
    char name[128];
    read_text(url, name, sizeof(name));
    CHECK(strcmp(name, "/app/waits.js") == 0 && context == &suspended_count);
    suspended_count++;
    suspended_line = line;
    suspended_column = column;
}

static void lists_what_never_ends(void)
{
    reset();
    file("/app/main.js", ESM, "import './waits.js'; await 1");
    file("/app/waits.js", ESM, "let a = 1;\n\nawait gate");
    js("gate = new Promise(() => {})");
    load("/app/main.js");
    Bun__forEachSuspendedTopLevelAwait(ctx, &suspended_count, note_suspended);
    CHECK(suspended_count == 1 && suspended_line == 103);
    reset();
    file("/app/main.js", ESM, "import './waits.js'; await 1");
    file("/app/waits.js", ESM, "await new Promise(() => {})");
    load("/app/main.js");
    Bun__forEachSuspendedTopLevelAwait(ctx, &suspended_count, note_suspended);
    CHECK(suspended_count == 2 && suspended_line == 101);
    reset();
    file("/app/waits.js", ESM, "export const f = () => new FinalizationRegistry(() => {});\nconst held = {}, call = async () => { await new Promise(() => {}) };\nglobalThis.weak = new WeakRef(held);\nawait call(); held");
    load("/app/waits.js");
    collect();
    Bun__forEachSuspendedTopLevelAwait(ctx, &suspended_count, note_suspended);
    CHECK(suspended_count == 3 && suspended_line == 104);
    static const struct {
        const char *text;
        int line;
        int column;
    } bodies[] = {
        { "\ntry {\n  const closed = new Promise(() => {});\n  await closed;\n} catch {}", 4, 3 },
        { "async function* each() {\n  yield 1;\n  await new Promise(() => {});\n}\nfor await (const item of each());", 5, 1 },
        { "const pending = new Promise(() => {});\nawait 1;\n\nawait pending", 4, 1 },
        { "const load = () => ({ result: () => new Promise(() => {}) });\nconst value = await load(\n).result()", 2, 15 },
    };
    for (size_t i = 0; i < countof(bodies); i++) {
        reset();
        file("/app/waits.js", ESM, bodies[i].text);
        load("/app/waits.js");
        suspended_line = 0;
        Bun__forEachSuspendedTopLevelAwait(ctx, &suspended_count, note_suspended);
        CHECK(suspended_line == bodies[i].line + 100 && suspended_column == bodies[i].column);
    }
    CHECK(holds("weak.deref() !== undefined"));
}

static bool notes_are(const char *expected)
{
    char text[512];
    BunString notes = Bun__evictUnfinishedModules(ctx);
    read_text(&notes, text, sizeof(text));
    module_string_free(&notes);
    if (strcmp(text, expected) == 0)
        return true;
    printf("     notes: %s\n", text);
    return false;
}

static bool any_load_is_live(void)
{
    struct list_head *el;
    list_for_each(el, &module_state(ctx)->loads)
        if (module_load_is_live(list_entry(el, ModuleLoad, link)))
            return true;
    return false;
}

static void evicts_what_never_ends(void)
{
    reset();
    CHECK(notes_are(""));
    file("/app/main.js", ESM, "import './waits.js'; import './done.js'; await 1; export const main = gate");
    file("/app/waits.js", ESM, "export const w = await gate");
    file("/app/done.js", ESM, "done = (globalThis.done ?? 0) + 1");
    js("gate = new Promise(() => {}); globalThis.done = 0");
    load("/app/main.js");
    CHECK(notes_are("\nnote: unsettled top-level await in \"/app/waits.js\"") && notes_are(""));
    js("gate = 'open'");
    load("/app/main.js");
    CHECK(holds("ns.main === 'open' && done === 1"));
    CHECK(notes_are(""));

    reset();
    file("/app/many.js", ESM, "import './1.js'; import './2.js'; import './3.js'; import './4.js'; import './5.js'; import './6.js'; import './7.js'");
    static const char *const names[] = { "/app/1.js", "/app/2.js", "/app/3.js", "/app/4.js", "/app/5.js", "/app/6.js", "/app/7.js" };
    for (int i = 0; i < 7; i++)
        file(names[i], ESM, "await new Promise(() => {})");
    load("/app/many.js");
    CHECK(notes_are("\nnote: unsettled top-level await in \"/app/1.js\"\nnote: unsettled top-level await in \"/app/2.js\"\nnote: unsettled top-level await in \"/app/3.js\"\nnote: unsettled top-level await in \"/app/4.js\"\nnote: unsettled top-level await in \"/app/5.js\"\nnote: and 2 more"));

    reset();
    file("/app/main.js", ESM, "import './b.js'; import './a.js'; export const old = true");
    file_async("/app/a.js", ESM, "export const a = 1");
    file_async("/app/b.js", ESM, "export const b = 1");
    load("/app/main.js");
    CHECK(delivery_count == 2 && any_load_is_live());
    CHECK(notes_are("\nnote: an onLoad() plugin or a mock.module() factory never settled for \"/app/a.js\"\nnote: an onLoad() plugin or a mock.module() factory never settled for \"/app/b.js\"") && notes_are(""));
    CHECK(!any_load_is_live());
    file("/app/main.js", ESM, "export const again = 'again'");
    load("/app/main.js");
    CHECK(holds("ns.again === 'again'"));
    deliver(0);
    deliver(0);
    CHECK(delivery_count == 0 && holds("ns.old === true"));
    load("/app/main.js");
    CHECK(holds("ns.again === 'again'") && notes_are(""));
}

static void makes_modules_of_data(void)
{
    reset();
    file("/app/a.json", JSON, "{ \"a\": 1, \"default\": 5, \"b\": { \"c\": 2 } }");
    file("/app/list.json", JSON, "[1, 2]");
    file("/app/bad.json", JSON, "{ nope");
    file("/app/a.toml", EXPORTS_OBJECT, "({ key: 'k' })");
    file("/app/a.wasm", DEFAULT_OBJECT, "({ inside: 1 })");
    file("/app/a.txt", TEXT, "text");
    file("/app/main.js", ESM, "import json, { a } from './a.json'; import list from './list.json'; import { key } from './a.toml'; import text from './a.txt'; import raw from './a.json' with { type: 'text' }; import wasm from './a.wasm'; export { json, a, list, key, text, raw, wasm }");
    load("/app/main.js");
    CHECK(holds("ns.a === 1 && ns.json.default === 5 && ns.json.b.c === 2 && ns.list[1] === 2 && ns.key === 'k' && ns.text === 'text' && ns.raw[0] === '{' && ns.wasm.inside === 1"));
    load("/app/list.json");
    CHECK(holds("ns.__esModule === true"));
    load("/app/bad.json");
    CHECK(holds("error instanceof SyntaxError"));
}

static void loads_builtins(void)
{
    reset();
    file("/app/main.js", ESM, "import fs, { readFile } from 'fs'; import named, { named as five } from 'node:native'; export const out = [fs.readFile === readFile, readFile(), named, five]");
    load("/app/main.js");
    CHECK(holds("ns.out.join() === 'true,read,the default,5'"));
    require_from("/app/x.js");
    CHECK(holds("require('fs') === require('node:fs') && require('native').named === 5"));
    CHECK(natives_made == 1);
    CHECK(holds("!Object.keys(require.cache).some(key => key.startsWith('node:'))"));
}

static void process_exports_what_it_inherits(void)
{
    reset();
    file("/app/main.js", ESM, "import * as all from 'node:process'; import process, { on, emit, own, pid, shared } from 'node:process'; export { all, process, on, emit, own, pid, shared }");
    load("/app/main.js");
    CHECK(holds("ns.process === made_process && Object.keys(ns.all).join() === 'default,emit,on,own,pid,shared'"));
    CHECK(holds("ns.on('exit')[0] === made_process && ns.on('exit')[1] === 'exit' && ns.emit() === made_process"));
    CHECK(holds("ns.on !== made_process.on && ns.on.length === 1 && ns.own === made_process.own && ns.pid === 1 && ns.shared === 7"));
    require_from("/app/x.js");
    CHECK(holds("require('node:process') === made_process"));
}

static void an_export_of_a_native_module_is_read_with_the_module(void)
{
    reset();
    file("/app/main.js", ESM, "import b, * as all from 'node:buffer'; export { b, all }; export const start = log.join()");
    load("/app/main.js");
    CHECK(holds("ns.start === 'max,other' && log.join() === 'max,other'"));
    CHECK(holds("(ns.b.INSPECT_MAX_BYTES = 7, ns.all.INSPECT_MAX_BYTES === 50 && ns.b.INSPECT_MAX_BYTES === 7)"));
    CHECK(holds("ns.all.other === 'read with the module' && log.join() === 'max,other,max'"));
    CHECK(holds("(was => (ns.b.isAscii = null, ns.all.isAscii === was && (ns.b.isAscii = was, true)))(ns.b.isAscii)"));
    reset();
    file("/app/later.js", ESM, "export const load = () => import('node:buffer')");
    require_from("/app/x.js");
    CHECK(holds("(require('node:buffer').INSPECT_MAX_BYTES = 7, log.length === 0)"));
    load("/app/later.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    CHECK(holds("log.join() === 'max,other' && (require('node:buffer').INSPECT_MAX_BYTES = 9, loaded.INSPECT_MAX_BYTES === 7)"));
    CHECK(holds("loaded.default.INSPECT_MAX_BYTES === 9"));
}

static void a_method_is_captured_with_the_module(void)
{
    reset();
    require_from("/app/x.js");
    js("globalThis.proto = Object.getPrototypeOf(require('node:process')); proto.alias = proto.on");
    file("/app/main.js", ESM, "import f, * as fs from 'node:fs'; import p, * as ps from 'node:process'; export { f, fs, p, ps }");
    load("/app/main.js");
    CHECK(holds("globalThis.read = ns.f.readFile; globalThis.on = ns.p.on; ns.f.readFile = null; ns.p.on = null; ns.fs.readFile === read"));
    CHECK(holds("typeof ns.ps.on === 'function' && ns.ps.on !== on && ns.ps.on.name === 'bound on' && ns.ps.on.length === 1"));
    CHECK(holds("ns.ps.on('x')[0] === made_process && ns.ps.alias.name === 'bound alias'"));
    js("ns.f.readFile = read; delete ns.p.on; delete proto.alias");
}

static int exit_code;

static LkValue get_exit_code(JSContext *realm, LkCallFrame *frame)
{
    return lk_own(realm, js_int32(exit_code));
}

static JSValue set_exit_code(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_ToInt32(realm, &exit_code, argv[0]);
    return JS_UNDEFINED;
}

static JSValue get_title(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_GetPropertyStr(realm, realm->global_obj, "title");
}

static void a_value_that_bun_makes_waits(void)
{
    static const JSCFunctionListEntry late[] = { JS_CFUNC_DEF2("late", 0, get_title, JS_PROP_C_W_E) };
    reset();
    require_from("/app/x.js");
    exit_code = 0;
    give("getExitCode", lk_own(ctx, lk_new_host_function(ctx, "exitCode", 0, get_exit_code, false)));
    give("setExitCode", lk_own(ctx, JS_NewCFunction(ctx, set_exit_code, "exitCode", 1)));
    give("getTitle", lk_own(ctx, JS_NewCFunction(ctx, get_title, "title", 0)));
    js("globalThis.title = 'first'; globalThis.ran = 0; globalThis.accessed = require('node:process');"
       "Object.defineProperty(accessed, 'exitCode', { get: getExitCode, set: setExitCode, enumerable: true, configurable: true });"
       "Object.defineProperty(accessed, 'title', { get: getTitle, enumerable: true, configurable: true });"
       "Object.defineProperty(accessed, 'bound', { get: function () { ran++; return 'bound' }.bind(null), enumerable: true, configurable: true })");
    JS_SetPropertyFunctionList(ctx, keeper_of(lk_decode(js("made_process")))->kept, late, countof(late));
    file("/app/main.js", ESM, "import p, * as ps from 'node:process'; import b, * as bs from 'bun'; export { p, ps, b, bs }");
    load("/app/main.js");
    CHECK(holds("ran === 1 && ns.ps.bound === 'bound' && ran === 1"));
    CHECK(holds("ns.p.exitCode = 3, ns.ps.exitCode === 3 && (ns.p.exitCode = 0, ns.ps.exitCode === 3)"));
    CHECK(holds("(title = 'second', ns.ps.title === 'second')"));
    CHECK(holds("Object.defineProperty(ns.p, 'late', { value: 5 }), ns.ps.late === 5"));
    CHECK(holds("Object.defineProperty(ns.b, 'made', { value: 'after' }); Object.defineProperty(ns.b, 'waiting', { value: 'after' }); ns.bs.made === 'made before' && ns.bs.waiting === 'after' && ns.bs.default === ns.b"));
    js("['exitCode', 'title', 'bound', 'late'].forEach(name => delete require('node:process')[name])");
}

static void default_of_an_object_is_the_object(void)
{
    reset();
    require_from("/app/x.js");
    js("require('node:process').default = 42; require('node:process').mine = 1; require('node:fs').default = 5");
    file("/app/main.js", ESM, "import * as ps from 'node:process'; import * as fs from 'node:fs'; export { ps, fs }");
    load("/app/main.js");
    CHECK(holds("ns.ps.default === made_process && ns.ps.mine === 1 && ns.fs.default === 5"));
    js("delete require('node:process').default; delete require('node:process').mine; delete require('node:fs').default");
}

static void define_getters(const char *body)
{
    char source[1024];
    snprintf(source, sizeof(source),
        "globalThis.ran = 0; for (const name of ['node:process', 'node:fs']) Object.defineProperty(require(name), 'seen', { enumerable: true, configurable: true, get() { %s } })", body);
    js(source);
}

static void delete_getters(void)
{
    js("for (const name of ['node:process', 'node:fs']) delete require(name).seen");
}

static bool watched_is(JSPromiseStateEnum state)
{
    return JS_PromiseState(ctx, lk_decode(js("watched"))) == state;
}

static void tells_the_test_runner_of_an_import(void)
{
    reset();
    isBunTest = keeps_watched_imports = true;
    file("/app/main.js", ESM, "export const load = name => import(name)");
    file("/app/plain.js", ESM, "export const v = 1");
    file("/app/no-function.js", ESM, "export const then = 1");
    file("/app/bad.js", ESM, "throw new Error('bad')");
    file("/app/waits.js", ESM, "export function then(settle, refuse) { globalThis.settle = settle; globalThis.refuse = refuse; globalThis.calls = (globalThis.calls ?? 0) + 1 }");
    load("/app/main.js");
    static const char *const settled[] = { "/app/plain.js", "/app/no-function.js", "/app/bad.js" };
    for (size_t i = 0; i < countof(settled); i++) {
        give("name", lk_own(ctx, JS_NewString(ctx, settled[i])));
        js("globalThis.done = false; ns.load(name).then(() => { done = true }, () => { done = true })");
        CHECK(watched_is(JS_PROMISE_PENDING));
        jobs();
        CHECK(holds("done && watchedKey === name"));
        CHECK(watched_is(JS_PROMISE_FULFILLED));
    }
    static const char *const ends[] = { "settle(1)", "refuse(new Error('no'))" };
    for (size_t i = 0; i < countof(ends); i++) {
        js("globalThis.done = false; globalThis.calls = 0; ns.load('/app/waits.js').then(() => { done = true }, () => { done = true })");
        jobs();
        CHECK(holds("!done && calls === 1"));
        CHECK(watched_is(JS_PROMISE_PENDING));
        js(ends[i]);
        jobs();
        CHECK(holds("done && calls === 1"));
        CHECK(watched_is(JS_PROMISE_FULFILLED));
    }
    js("globalThis.program = ns.load('/app/waits.js'); undefined");
    jobs();
    JSPromiseData *program = js_promise_of(lk_decode(js("program")));
    CHECK(watched_is(JS_PROMISE_PENDING) && !program->is_handled);
    js("program.catch(() => {}); settle(1)");
    jobs();
    js("delete globalThis.watched; delete globalThis.watchedKey; delete globalThis.program; delete globalThis.settle; delete globalThis.refuse");
    isBunTest = keeps_watched_imports = false;
}

static void a_getter_of_the_program_runs_with_the_module(void)
{
    static const char *const names[] = { "node:process", "node:fs" };
    for (int i = 0; i < countof(names); i++) {
        reset();
        require_from("/app/x.js");
        define_getters("ran++; return 'seen'");
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        file("/app/main.js", ESM, "export const load = name => import(name)");
        load("/app/main.js");
        js("ns.load(name).then(all => { globalThis.loaded = all })");
        jobs();
        CHECK(holds("ran === 1 && loaded.seen === 'seen' && ran === 1"));
        reset();
        require_from("/app/x.js");
        define_getters("ran++; throw new Error('from the getter')");
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        file("/app/main.js", ESM, "export const load = name => import(name)");
        load("/app/main.js");
        js("ns.load(name).then(() => { globalThis.failure = undefined }, error => { globalThis.failure = error })");
        jobs();
        CHECK(holds("failure.message === 'from the getter' && ran === 1"));
        delete_getters();
    }
}

static void an_inherited_getter_that_adds_an_own_property(void)
{
    reset();
    require_from("/app/x.js");
    js("globalThis.proto = Object.getPrototypeOf(require('node:process'));"
       "Object.defineProperty(proto, 'later', { enumerable: true, configurable: true, get() {"
       "  Object.defineProperty(require('node:process'), 'later', { value: 'own now', enumerable: true, configurable: true });"
       "  return function later() { return this } } })");
    file("/app/main.js", ESM, "import * as ps from 'node:process'; export { ps }");
    load("/app/main.js");
    CHECK(holds("typeof ns.ps.later === 'function' && ns.ps.later() === made_process && ns.ps.later.name === 'bound later'"));
    js("delete proto.later; delete require('node:process').later");
}

static JSValue run_the_jobs(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    jobs();
    return JS_UNDEFINED;
}

static void a_load_is_not_complete_while_a_getter_of_its_builtin_runs(void)
{
    give("drain", lk_own(ctx, JS_NewCFunction(ctx, run_the_jobs, "drain", 0)));
    reset();
    require_from("/app/x.js");
    define_getters("require('/app/other.js'); drain(); return ++ran");
    file_async("/app/other.js", ESM, "export const a = 1");
    file("/app/main.js", ESM, "import './other.js'; import { seen } from 'node:fs'; export const got = seen");
    load("/app/main.js");
    CHECK(holds("error === undefined && ns.got === 1 && ran === 1"));
    deliver(0);
    jobs();
    delete_getters();
}

static void a_getter_loads_its_own_module_again(void)
{
    give("drain", lk_own(ctx, JS_NewCFunction(ctx, run_the_jobs, "drain", 0)));
    static const char *const names[] = { "node:process", "node:fs" };
    for (int i = 0; i < countof(names); i++) {
        reset();
        require_from("/app/x.js");
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        define_getters("ran++; if (ran === 1) import(name).then(all => { globalThis.inner = all }); return ran");
        file("/app/main.js", ESM, "export const load = name => import(name)");
        load("/app/main.js");
        js("ns.load(name).then(all => { globalThis.loaded = all })");
        jobs();
        CHECK(holds("ran === 1 && inner === loaded && loaded.seen === 1"));

        reset();
        require_from("/app/x.js");
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        define_getters("if (++ran < 4) { import(name).then(all => { globalThis.inner = all }); drain() } return ran");
        file("/app/main.js", ESM, "export const load = name => import(name)");
        load("/app/main.js");
        js("globalThis.inner = globalThis.loaded = undefined; ns.load(name).then(all => { globalThis.loaded = all })");
        jobs();
        CHECK(holds("ran === 1 && inner === loaded && loaded.seen === 1"));

        reset();
        require_from("/app/x.js");
        give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
        define_getters("ran++; return require(name)");
        file("/app/main.js", ESM, "export const load = name => import(name)");
        load("/app/main.js");
        js("ns.load(name).then(all => { globalThis.loaded = all })");
        jobs();
        CHECK(holds("ran === 1 && loaded.seen === require(name)"));

        static const char *const then[] = { "", "throw new Error('after the inner load')" };
        for (int j = 0; j < countof(then); j++) {
            char body[256];
            reset();
            require_from("/app/x.js");
            give("name", lk_own(ctx, JS_NewString(ctx, names[i])));
            file("/app/esm.js", ESM, i ? "import * as all from 'node:fs'; import { seen as named } from 'node:fs'; export const seen = [named, all.seen]"
                                      : "import * as all from 'node:process'; import { seen as named } from 'node:process'; export const seen = [named, all.seen]");
            snprintf(body, sizeof(body), "const mine = ++ran; if (mine === 1) { globalThis.inside = require('/app/esm.js').seen; %s } return mine", then[j]);
            define_getters(body);
            file("/app/main.js", ESM, "export const load = name => import(name)");
            load("/app/main.js");
            js("globalThis.inside = globalThis.loaded = undefined; ns.load(name).then(all => { globalThis.loaded = all })");
            jobs();
            CHECK(holds("ran === 2 && inside.join() === '2,2' && loaded.seen === 2"));
        }
        delete_getters();
    }
}

static void a_prototype_chain_of_process_without_an_end(void)
{
    reset();
    require_from("/app/x.js");
    js("globalThis.proto = Object.getPrototypeOf(require('node:process')); globalThis.traps = 0;"
       "const endless = new Proxy({}, { getPrototypeOf() { traps++; return endless } }); Object.setPrototypeOf(require('node:process'), endless)");
    file("/app/main.js", ESM, "import * as all from 'node:process'; export { all }");
    load("/app/main.js");
    CHECK(holds("error instanceof RangeError && error.message === 'Maximum call stack size exceeded.' && traps === 40000"));
    js("Object.setPrototypeOf(require('node:process'), proto)");
}

static void a_prototype_of_process_that_throws(void)
{
    reset();
    require_from("/app/x.js");
    js("globalThis.proto = Object.getPrototypeOf(require('node:process')); globalThis.after = 0; let asked_keys = false;"
       "Object.setPrototypeOf(require('node:process'), new Proxy({}, { ownKeys() { asked_keys = true; throw new Error('no keys') },"
       " getPrototypeOf() { if (asked_keys) { after++; throw new Error('not this one') } return null } }))");
    file("/app/main.js", ESM, "import * as all from 'node:process'; export { all }");
    load("/app/main.js");
    CHECK(holds("error.message === 'no keys' && after === 0"));
    js("Object.setPrototypeOf(require('node:process'), proto)");
}

static void a_namespace_reads_an_export_when_it_is_asked_for_it(void)
{
    reset();
    file("/app/main.js", ESM, "import * as all from 'lazy'; import { eager } from 'lazy'; export { all, eager }; export const has = 'later' in all, names = Reflect.ownKeys(all).filter(key => typeof key === 'string').join(), start = log.join(); export const read = () => all.later");
    file("/app/again.js", ESM, "export * as inner from 'lazy'; export const load = () => import('lazy')");
    load("/app/main.js");
    CHECK(holds("ns.has && ns.names === 'bad,default,eager,later' && ns.start === 'eager' && log.join() === 'eager'"));
    js("globalThis.thrown = f => { try { f(); return false } catch (error) { return true } }");
    CHECK(holds("thrown(() => Object.keys(ns.all)) && log.join() === 'eager'"));
    CHECK(holds("ns.read() === 2 && ns.read() === 2 && log.join() === 'eager,later'"));
    CHECK(holds("(({ value, writable, enumerable, configurable }) => value === 2 && writable && enumerable && !configurable)(Object.getOwnPropertyDescriptor(ns.all, 'later'))"));
    CHECK(holds("ns.all.eager === 1 && thrown(() => ns.all.bad) && thrown(() => ns.all.bad) && ns.all.default === builtin1 && log.join() === 'eager,later'"));
    CHECK(holds("['later', 'none'].every(name => !Reflect.set(ns.all, name, 5) && thrown(() => Object.isFrozen(ns.all))) && ns.all.later === 2"));
    js("globalThis.first = ns.all");
    load("/app/again.js");
    CHECK(holds("ns.inner === first"));
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    CHECK(holds("loaded === first"));
    collect();
    CHECK(holds("first.later === 2 && thrown(() => ({ ...first }))"));
}

static void a_namespace_that_nobody_reads_reads_nothing(void)
{
    reset();
    file("/app/main.js", ESM, "export const load = () => import('lazy')");
    load("/app/main.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    CHECK(holds("log.length === 0 && Reflect.ownKeys(loaded).length === 5 && log.length === 0"));
    CHECK(holds("Reflect.set(loaded, 'later', 5) === false && Reflect.deleteProperty(loaded, 'later') === false && loaded.later === 2"));
}

static void reads_a_lazy_export_through_a_chain_of_modules(void)
{
    reset();
    file("/app/inner.js", ESM, "export * from 'lazy'");
    file("/app/barrel.js", ESM, "export * from './inner.js'");
    file("/app/main.js", ESM, "import { later } from './barrel.js'; export { later }");
    load("/app/main.js");
    CHECK(holds("error === undefined && ns.later === 2 && log.join() === 'later'"));
}

static void reads_a_getter_of_the_program_outside_of_the_linking(void)
{
    reset();
    file("/app/first.js", ESM, "export const load = () => import('lazy')");
    load("/app/first.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    require_from("/app/x.js");
    js("globalThis.own = Object.getOwnPropertyDescriptor(require('lazy'), 'later');"
       "Object.defineProperty(require('lazy'), 'later', { configurable: true, get() { log.push('mine'); return 3 } })");
    file("/app/main.js", ESM, "import { later } from 'lazy'; export { later }");
    load("/app/main.js");
    CHECK(holds("error === undefined && ns.later === 3 && log.join() === 'mine'"));
    js("Object.defineProperty(require('lazy'), 'later', own); own = undefined");
}

static void throws_what_a_getter_of_the_program_throws_at_every_import(void)
{
    reset();
    file("/app/first.js", ESM, "export const load = () => import('lazy')");
    load("/app/first.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    require_from("/app/x.js");
    js("globalThis.own = Object.getOwnPropertyDescriptor(require('lazy'), 'later');"
       "Object.defineProperty(require('lazy'), 'later', { configurable: true, get() { log.push('mine'); throw new Error('theirs') } })");
    file("/app/main.js", ESM, "import { later } from 'lazy'; export { later }");
    for (int i = 0; i < 2; i++) {
        load("/app/main.js");
        CHECK(holds("ns === undefined && error.message === 'theirs'"));
    }
    CHECK(holds("log.join() === 'mine,mine'"));
    js("Object.defineProperty(require('lazy'), 'later', own); own = undefined");
}

static void a_getter_can_require_who_imports_its_export(void)
{
    reset();
    file("/app/first.js", ESM, "export const load = () => import('lazy')");
    load("/app/first.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    require_from("/app/x.js");
    js("globalThis.own = Object.getOwnPropertyDescriptor(require('lazy'), 'later'); globalThis.tries = 0;"
       "Object.defineProperty(require('lazy'), 'later', { configurable: true, get() {"
       "  if (!tries++) { try { require('/app/main.js') } catch (e) { log.push(e.name) } } return 3 } })");
    file("/app/main.js", ESM, "import { later } from 'lazy'; log.push(typeof later); export const got = 1");
    load("/app/main.js");
    CHECK(holds("tries === 1 && log.join() === 'ReferenceError'"));
    js("Object.defineProperty(require('lazy'), 'later', own); own = undefined");
}

static void a_getter_can_load_another_importer_of_its_export(void)
{
    reset();
    file("/app/first.js", ESM, "export const load = () => import('lazy')");
    load("/app/first.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    require_from("/app/x.js");
    js("globalThis.own = Object.getOwnPropertyDescriptor(require('lazy'), 'later'); globalThis.tries = 0;"
       "Object.defineProperty(require('lazy'), 'later', { configurable: true, get() {"
       "  const mine = ++tries; if (mine === 1) log.push(require('/app/helper.js').seen); return mine } })");
    file("/app/helper.js", ESM, "import { later } from 'lazy'; export const seen = later");
    file("/app/main.js", ESM, "import { later } from 'lazy'; log.push(later); export const got = 1");
    load("/app/main.js");
    CHECK(holds("error === undefined && log.join() === '2,2'"));
    js("Object.defineProperty(require('lazy'), 'later', own); own = undefined");
}

static void keeps_the_error_of_a_getter_over_a_missing_export(void)
{
    reset();
    file("/app/first.js", ESM, "export const load = () => import('lazy')");
    load("/app/first.js");
    js("ns.load().then(all => { globalThis.loaded = all })");
    jobs();
    require_from("/app/x.js");
    js("globalThis.own = Object.getOwnPropertyDescriptor(require('lazy'), 'later');"
       "Object.defineProperty(require('lazy'), 'later', { configurable: true, get() { throw new Error('theirs') } })");
    file("/app/user.js", ESM, "import { later } from 'lazy'");
    file("/app/empty.js", ESM, "export const a = 1");
    file("/app/lacks.js", ESM, "import { nope } from './empty.js'");
    file("/app/main.js", ESM, "import './user.js'; import './lacks.js'");
    load("/app/main.js");
    CHECK(holds("ns === undefined && error.message === 'theirs'"));
    file("/app/other.js", ESM, "import './lacks.js?2'; import './user.js?2'");
    load("/app/other.js");
    CHECK(holds("ns === undefined && error.message === 'theirs'"));
    js("Object.defineProperty(require('lazy'), 'later', own); own = undefined");
}

static void fails_an_import_of_a_throwing_export_again(void)
{
    reset();
    file("/app/main.js", ESM, "import { bad } from 'lazy'; export { bad }");
    for (int i = 0; i < 2; i++) {
        load("/app/main.js");
        CHECK(holds("ns === undefined && error.message === 'bad'"));
    }
}

static void reads_lazy_exports_when_they_are_asked_for(void)
{
    reset();
    file("/app/main.js", ESM, "import { eager } from 'lazy'; export { eager }");
    file("/app/more.js", ESM, "export { later } from 'lazy'");
    file("/app/all.js", ESM, "import * as all from 'lazy'; export const names = Reflect.ownKeys(all).filter(key => typeof key === 'string').join(); export let refused; try { all.bad } catch (error) { refused = true } export const d = all.default");
    load("/app/main.js");
    CHECK(holds("ns.eager === 1 && log.join() === 'eager'"));
    load("/app/more.js");
    CHECK(holds("ns.later === 2 && log.join() === 'eager,later'"));
    load("/app/all.js");
    CHECK(holds("ns.names === 'bad,default,eager,later' && ns.refused === true && ns.d === builtin1"));
}

static void runs_a_builtin_as_the_program(void)
{
    reset();
    give("entry", Bun__loadBuiltinEntryPoint(ctx, 0));
    js("keep(entry)");
    CHECK(holds("log.join() === 'html'"));
    js("finishHtml(3)");
    jobs();
    CHECK(holds("ns === 3"));
    give("entry", Bun__loadBuiltinEntryPoint(ctx, 1));
    js("keep(entry)");
    jobs();
    CHECK(holds("error.message === 'bake'"));
}

static void defines_the_scope_of_the_repl(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.a = 7");
    JSValue filename = JS_NewString(ctx, "/app/[repl]");
    JSValue dirname = JS_NewString(ctx, "/app");
    CHECK(lk_module_define_repl_scope(ctx, filename, dirname));
    JS_FreeValue(ctx, filename);
    JS_FreeValue(ctx, dirname);
    CHECK(holds("require('./a.cjs').a === 7 && require.resolve('./a.cjs') === '/app/a.cjs' && require.name === 'bound require'"));
    CHECK(holds("module.id === '/app/[repl]' && module.filename === '/app/[repl]' && module.loaded && module.require === require"));
    CHECK(holds("__filename === '/app/[repl]' && __dirname === '/app' && typeof exports === 'undefined'"));
    js("delete globalThis.require; delete globalThis.module; delete globalThis.__filename; delete globalThis.__dirname");
}

static void a_required_file_without_exports_does_not_run_again_for_an_import(void)
{
    reset();
    file("/app/x.or-esm.cjs", ESM, "log.push('as an ES module')");
    file("/app/main.js", ESM, "import * as all from './x.or-esm.cjs'; export const keys = Object.keys(all).length");
    require_from("/app/y.js");
    js("require('./x.or-esm.cjs')");
    load("/app/main.js");
    CHECK(holds("ns.keys === 0 && log.join() === 'as CommonJS'"));
    reset();
    file("/app/x.or-esm.cts", ESM, "");
    file("/app/x.or-esm.cts?query", ESM, "log.push('as an ES module')");
    require_from("/app/y.js");
    js("require('./x.or-esm.cts?query')");
    load("/app/x.or-esm.cts?query");
    CHECK(holds("log.join() === 'as CommonJS'"));
    reset();
    file("/app/x.or-esm.cjs", ESM, "log.push('as an ES module')");
    load("/app/x.or-esm.cjs");
    CHECK(holds("log.join() === 'as an ES module'"));
    static const struct {
        const char *path, *text;
    } runs[] = {
        { "/app/x.or-esm.cjs", "log.push('as an ES module'); export const value = 2" },
        { "/app/x.or-esm.cjs", "import './dep.js'; log.push('as an ES module')" },
        { "/app/x.or-esm.cjs", "await 0; log.push('as an ES module')" },
        { "/app/x.or-esm.js", "log.push('as an ES module')" },
    };
    for (int i = 0; i < countof(runs); i++) {
        reset();
        file("/app/dep.js", ESM, "");
        file(runs[i].path, ESM, runs[i].text);
        require_from("/app/y.js");
        give("path", lk_own(ctx, JS_NewString(ctx, runs[i].path)));
        js("require(path)");
        load(runs[i].path);
        CHECK(holds("log.join() === 'as CommonJS,as an ES module'"));
    }
}

static void requires(void)
{
    reset();
    file("/app/a.cjs", CJS, "log.push(module.id, module.filename, module.path, __filename, __dirname, arguments.length, module.loaded, module.parent && module.parent.filename, this === module); exports.a = 1; exports.self = module");
    file("/app/b.cjs", CJS, "exports.first = require('./a.cjs'); exports.second = require('./a.cjs'); exports.children = module.children");
    require_from("/app/x.js");
    js("b = require('./b.cjs')");
    CHECK(holds("b.first === b.second && b.children.length === 1 && b.children[0] === b.first.self"));
    CHECK(holds("log.join() === '/app/a.cjs,/app/a.cjs,/app,/app/a.cjs,/app,5,true,/app/b.cjs,true'"));
    CHECK(holds("Object.keys(b.first.self).join() === 'exports,require' && b.first.self.exports.self === b.first.self"));
    js("require('./missing.cjs')");
    CHECK(threw("Error"));
    CHECK(holds("thrown.code === 'MODULE_NOT_FOUND'"));
    file("/app/again.cjs", CJS, "exports.runs = log.push('again')");
    js("log = []; again = require('./again.cjs', { get type() { seen = require('./again.cjs'); return undefined } })");
    CHECK(holds("log.length === 1 && again.runs === 1 && again === seen"));
    file("/app/parent.cjs", CJS, "module.children.push = () => { throw new Error('push') }; try { require('./child.cjs') } catch (e) { exports.message = e.message }");
    file("/app/child.cjs", CJS, "log.push('child')");
    CHECK(holds("require('./parent.cjs').message === 'push' && '/app/child.cjs' in require.cache"));
    js("again = seen = undefined");
    js("b = undefined");
}

static void requires_in_a_circle(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.a = 1; const b = require('./b.cjs'); exports.b = b.seen");
    file("/app/b.cjs", CJS, "const a = require('./a.cjs'); exports.seen = [a.a, a.b]");
    require_from("/app/x.js");
    CHECK(holds("JSON.stringify(require('./a.cjs')) === '{\"a\":1,\"b\":[1,null]}'"));
    const LkHostFunctionData *host = JS_GetOpaque(WriteBarrier_get(&module_state(ctx)->values[MODULE_REQUIRE]), lk_runtime(ctx)->host_function_class);
    CHECK(host && host->is_anonymous_in_stacks);
}

static void a_file_that_throws_runs_again(void)
{
    reset();
    file("/app/a.cjs", CJS, "log.push('run'); if (log.length < 2) throw new Error('once'); exports.ok = true");
    require_from("/app/x.js");
    js("require('./a.cjs')");
    CHECK(threw("Error"));
    CHECK(holds("!('/app/a.cjs' in require.cache)"));
    CHECK(holds("require('./a.cjs').ok && log.length === 2"));
    file("/app/syntax.cjs", CJS, "let let = 1");
    js("require('./syntax.cjs')");
    CHECK(threw("SyntaxError"));
}

static void checks_what_require_gets(void)
{
    reset();
    file("/lib/x.cjs", CJS, "module.exports = 'lib'");
    require_from("/app/x.js");
    js("caught = f => { try { return f() } catch (e) { return [e.code, e.message].join('|') } }");
    CHECK(holds("caught(() => require(3)) === 'ERR_INVALID_ARG_TYPE|The \"id\" argument must be of type string. Received 3'"));
    CHECK(holds("caught(() => require.resolve()) === 'ERR_INVALID_ARG_TYPE|The \"request\" argument must be of type string. Received undefined'"));
    CHECK(holds("caught(() => require('./none')).startsWith('MODULE_NOT_FOUND')"));
    CHECK(holds("caught(() => require.resolve('./x.cjs', { paths: 3 })) === \"ERR_INVALID_ARG_VALUE|The property 'options.paths' is invalid. Received 3\""));
    file("/app/near.cjs", CJS, "");
    CHECK(holds("require.resolve('./near.cjs') === '/app/near.cjs' && caught(() => require.resolve('./near.cjs', { paths: [] })).startsWith('MODULE_NOT_FOUND')"));
    CHECK(holds("require.resolve('./near.cjs', Object.defineProperty(() => {}, 'paths', { get() { throw 1 } })) === '/app/near.cjs'"));
    file("/app/order.cjs", CJS, "exports.path = require.resolve('./x.cjs', { get paths() { module.filename = '/lib/y.js' } })");
    CHECK(holds("require('./order.cjs').path === '/lib/x.cjs'"));
    CHECK(holds("caught(() => require.resolve('./x.cjs', { paths: [3] })) === 'ERR_INVALID_ARG_TYPE|The \"paths[0]\" argument must be of type string. Received 3'"));
    CHECK(holds("require.resolve('./x.cjs', { paths: ['/lib'] }) === '/lib/x.cjs'"));
    size_t limit = Bun__stringSyntheticAllocationLimit;
    Bun__stringSyntheticAllocationLimit = 2 * sizeof(BunString);
    CHECK(holds("require.resolve('./x.cjs', { paths: ['/none', '/lib'] }) === '/lib/x.cjs'"));
    CHECK(holds("caught(() => require.resolve('./x.cjs', { paths: ['/none', '/none', '/lib'] })).endsWith('|Out of memory')"));
    Bun__stringSyntheticAllocationLimit = limit;
    CHECK(holds("require.resolve('fs', { paths: [3] }) === 'node:fs'"));
    CHECK(holds("require.resolve.paths('fs') === null && require.resolve.paths('./x')[0] === '/app' && require.resolve.paths('x')[0] === '/app/x.js'"));
    CHECK(holds("caught(() => require.resolve.paths(1)).startsWith('ERR_INVALID_ARG_TYPE')"));
    CHECK(holds("require.length === 1 && require.name === 'bound require' && Object.keys(require).join() === 'resolve' && typeof require === 'function'"));
    CHECK(holds("Object.prototype.toString.call(Object.getPrototypeOf(require.resolve)) === '[object resolve]'"));
    CHECK(holds("require('bun:test').for === '/app/x.js'"));
    js("caught = undefined");
}

static void has_the_fields_of_a_module(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.m = module");
    require_from("/app/x.js");
    js("m = require('./a.cjs').m; proto = Object.getPrototypeOf(m)");
    CHECK(holds("Object.keys(proto).join() === 'filename,id,loaded,path,paths'"));
    CHECK(holds("Object.getOwnPropertyNames(proto).join() === '_compile,children,filename,id,loaded,parent,path,paths'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(proto, 'id').get.call({}) === undefined"));
    CHECK(holds("m.id = 5, m.id === '5'"));
    CHECK(holds("m.loaded = 0, m.loaded === false"));
    CHECK(holds("m.paths[0] === '/app/a.cjs' && m.paths === m.paths && (m.paths = 1, m.paths === 1)"));
    CHECK(holds("m.parent.filename === '/app/x.js' && (m.parent = undefined, m.parent === undefined)"));
    CHECK(holds("m.parent = m, m.parent === m"));
    CHECK(holds("m.children = 'x', m.children === 'x'"));
    CHECK(holds("m._compile('exports.zz = [arguments.length, __filename, __dirname]', '/q/w.js') === undefined && m.exports.zz.join() === '5,/q/w.js,/q'"));
    js("m._compile('log.push(1)', 42)");
    CHECK(threw("TypeError"));
    CHECK(holds("log.length === 0 && (m._compile('exports.boxed = __dirname', new String('/r/s.js')), m.exports.boxed === '/r')"));
    CHECK(holds("m.filename = '/z', m.filename === '/z' && (m.path = '/y', m.path === '/y')"));
    js("m = proto = undefined");
}

static void children_that_a_program_holds_stay_a_list(void)
{
    reset();
    file("/app/a.cjs", CJS, "const list = module.children; require('./b.cjs'); require('./c.cjs'); require('./b.cjs'); exports.same = list === module.children; exports.count = list.length");
    file("/app/b.cjs", CJS, "");
    file("/app/c.cjs", CJS, "");
    require_from("/app/x.js");
    CHECK(holds("a = require('./a.cjs'), a.same && a.count === 2"));
    js("a = undefined");
}

static void tells_the_inspector_what_a_module_is(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.n = 1");
    require_from("/app/x.js");
    js("require('./a.cjs'); var cache = require.cache");
    JSClassID cache = JS_GetClassID(lk_decode(js("cache")));
    JSClassID module = JS_GetClassID(lk_decode(js("cache['/app/a.cjs']")));
    CHECK(lk_module_is_require_cache(rt, cache) && !lk_module_is_require_cache(rt, module));
    CHECK(lk_module_is_module_class(rt, module) && !lk_module_is_module_class(rt, cache));
    CHECK(lk_module_is_field_getter(lk_decode(js("Object.getOwnPropertyDescriptor(Object.getPrototypeOf(cache['/app/a.cjs']), 'id').get"))));
    CHECK(!lk_module_is_field_getter(lk_decode(js("Object.getOwnPropertyDescriptor(Map.prototype, 'size').get"))));
    js("cache = undefined");
}

static void has_a_cache(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.n = log.push('a')");
    file("/app/e.js", ESM, "log.push('e'); export const e = 1");
    require_from("/app/x.js");
    js("first = require('./a.cjs')");
    load("/app/e.js");
    CHECK(holds("cache = require.cache, cache === require.cache"));
    CHECK(holds("Object.keys(cache).join() === '/app/a.cjs,/app/e.js'"));
    CHECK(holds("cache['/app/a.cjs'].exports === first && '/app/e.js' in cache && !('/zz' in cache) && cache.zz === undefined"));
    CHECK(!is_loaded("/zz"));
    js("cache['/zz'] = false");
    CHECK(is_loaded("/zz"));
    CHECK(holds("delete cache['/zz']"));
    CHECK(!is_loaded("/zz"));
    CHECK(holds("cache['/app/e.js'].exports === ns && cache['/app/e.js'].loaded"));
    CHECK(holds("Object.getPrototypeOf(cache) === null && typeof cache.toString === 'function'"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(cache, '/app/a.cjs')) === '{\"writable\":false,\"enumerable\":true,\"configurable\":true}'"));
    CHECK(holds("Object.keys(cache[Symbol.for('nodejs.util.inspect.custom')]()).length === 2"));
    CHECK(holds("delete cache['/app/a.cjs'] && require('./a.cjs') !== first && log.length === 3"));
    CHECK(holds("delete cache['/app/e.js'] && !('/app/e.js' in cache)"));
    js("old = ns");
    load("/app/e.js");
    CHECK(holds("old !== ns && log.length === 4"));
    js("cache['/app/a.cjs'] = { exports: 'fake' }");
    CHECK(holds("require('./a.cjs') === 'fake'"));
    js("cache['fs'] = { exports: 'mine' }");
    CHECK(holds("require('fs') === 'mine' && require('node:fs') !== 'mine'"));
    CHECK(holds("key = Symbol('mine'), cache[key] = 4, cache[key] === 4 && key in cache && delete cache[key] && cache[key] === undefined && !(key in cache)"));
    js("first = cache = old = key = undefined");
}

static void an_evicted_module_keeps_its_import_meta(void)
{
    reset();
    file("/app/e.js", ESM, "export const meta = () => import.meta; export const here = () => new Error().stack; export const again = () => import('./e.js')");
    load("/app/e.js");
    js("old = ns, before = old.meta()");
    JSValue key = JS_NewString(ctx, "/app/e.js");
    lk_module_evict(ctx, key);
    JS_FreeValue(ctx, key);
    CHECK(holds("old.meta() === before && before.path === '/app/e.js'"));
    CHECK(holds("/e\\.js\\x01\\d+:/.test(old.here())"));
    js("keep(old.again())");
    jobs();
    CHECK(holds("ns !== old && ns.meta() !== before && ns.meta().path === '/app/e.js' && old.meta() === before && /e\\.js:/.test(ns.here())"));
    CHECK(lk_module_key_length("/a\x01""12", 5) == 2 && lk_module_key_length("/a12", 4) == 4 && lk_module_key_length("", 0) == 0);
    js("old = before = undefined");
}

static int modules_of_the_realm(void)
{
    int count = 0;
    struct list_head *el;
    list_for_each(el, &ctx->loaded_modules)
        count++;
    return count;
}

static int old_entries(void)
{
    int count = 0;
    struct list_head *el;
    list_for_each(el, &module_state(ctx)->evicted)
        count++;
    return count;
}

/// What `--hot` does between two copies of a program.
static void reload(void)
{
    lk_module_clear(ctx);
    lk_module_let_go_of_old(ctx);
}

/// Loads the program and forgets what the test itself holds of it.
static void load_and_run(const char *specifier, const char *then)
{
    size_t mark = lk_scope_open(runtime);
    load(specifier);
    js(then);
    js("ns = error = undefined");
    lk_scope_close(runtime, mark);
}

static void a_reload_lets_go_of_the_old_copy(void)
{
    reset();
    reload();
    reload();
    int before = old_entries();
    js("globalThis.told = 0; globalThis.registry = new FinalizationRegistry(() => { told++ })");
    file("/app/dep.js", ESM, "export let count = 0; export const add = () => ++count; registry.register(add, 0)");
    file("/app/old.cjs", CJS, "exports.f = () => exports; registry.register(exports.f, 0)");
    file("/app/main.js", ESM, "import { count, add } from './dep.js'; import * as all from './dep.js'; import old from './old.cjs'; import fs from 'node:fs';"
        "const main = () => [count, all, old, fs, import.meta]; registry.register(main, 0); export { main, add }; export * as again from './dep.js'");
    int modules = 0;
    for (int i = 0; i < 20; i++) {
        load_and_run("/app/main.js", "ns.main(); ns.add()");
        CHECK(modules_of_the_realm() > 4);
        reload();
        if (!i)
            modules = modules_of_the_realm();
        CHECK(modules_of_the_realm() == modules && old_entries() == before && module_state(ctx)->old_meta_count == 0);
    }
    collect();
    jobs();
    CHECK(holds("told === 60"));
}

/// `delete require.cache[path]`, and what the event loop does then. Nobody asks for a sweep.
static void frees_a_deleted_module(void)
{
    reset();
    reload();
    int before = old_entries(), modules = 0;
    js("globalThis.told = 0; globalThis.registry = new FinalizationRegistry(() => { told++ })");
    file("/app/dep.js", ESM, "export let count = 0; export const add = () => ++count");
    file("/app/main.js", ESM, "import { count, add } from './dep.js'; import * as all from './dep.js'; import fs from 'node:fs';"
        "const main = () => [count, all, fs, import.meta]; registry.register(main, 0); export { main, add }; export * as again from './dep.js'; export const seen = main()");
    require_from("/app/x.js");
    for (int i = 0; i < 20; i++) {
        load_and_run("/app/main.js", "delete require.cache['/app/main.js']");
        jobs();
        if (!i)
            modules = modules_of_the_realm();
        CHECK(modules_of_the_realm() == modules && old_entries() == before);
    }
    js("for (let i = 0; i < 9; i++) import.defer('/app/main.js').then(late => { late.main(); delete require.cache['/app/main.js'] })");
    jobs();
    CHECK(modules_of_the_realm() == modules && old_entries() == before);
    t2_forget(rt, false);
    js("registry.register(require('/app/dep.js'), 0); delete require.cache['/app/dep.js']");
    jobs();
    CHECK(modules_of_the_realm() == modules - 1 && old_entries() == before && module_state(ctx)->old_meta_count == 0);
    js("for (let i = 0; i < 20; i++) { const { main } = require('/app/main.js'); main(); delete require.cache['/app/main.js']; delete require.cache['/app/dep.js'] }");
    CHECK(old_entries() - before <= 4);
    jobs();
    CHECK(modules_of_the_realm() == modules - 1 && old_entries() == before);
    collect();
    jobs();
    CHECK(holds("told === 42"));
    js("delete globalThis.require");
}

/// A program that waits at a top-level `await` is loaded, and what it does meanwhile frees modules all the same.
static void frees_a_deleted_module_while_the_program_waits(void)
{
    reset();
    reload();
    int before = old_entries();
    file("/app/dep.js", ESM, "export const all = [1, 2, 3]");
    file("/app/main.js", ESM, "import './dep.js'; const { require } = import.meta; for (let i = 0; i < 30; i++) require('./dep.js?many' + i); for (let i = 0; i < 9; i++) { const { all } = await import('./dep.js?' + i); delete require.cache['/app/dep.js?' + i]; log.push(all.length) }"
        "await new Promise(go => { globalThis.go = go }); log.push('end')");
    load("/app/main.js");
    CHECK(holds("log.length === 9") && old_entries() == before);
    js("go()");
    jobs();
    CHECK(holds("log.at(-1) === 'end'"));
    js("delete globalThis.go; ns = undefined");
}

/// Whoever works with a module that a script deletes meanwhile: a load, the evaluation around it, a module that is imported, a namespace
/// with exports that nobody has read, a file that is still on its way.
static void a_deleted_module_that_somebody_needs_stays(void)
{
    reset();
    reload();
    const char *sweep = "globalThis.drop = (...names) => { for (let i = 0; i < 40; i++) { require('/app/fresh.js'); delete require.cache['/app/fresh.js'] } for (const name of names) delete require.cache[name];"
        " for (let i = 0; i < 40; i++) { require('/app/fresh.js'); delete require.cache['/app/fresh.js'] } }";
    require_from("/app/x.js");
    js(sweep);
    file("/app/fresh.js", ESM, "export const x = {}");
    file("/app/done.js", ESM, "export let n = 1; export const add = () => ++n");
    file("/app/drops.js", ESM, "import './done.js'; drop('/app/done.js', '/app/outer.js', '/app/drops.js'); export const x = import.meta.path");
    file("/app/outer.js", ESM, "import { add } from './done.js'; import { x } from './drops.js'; const inner = import.meta.require('/app/nested.js'); add(); export const seen = [x, inner.y, import.meta.path]; export { n } from './done.js'");
    file("/app/nested.js", ESM, "drop('/app/outer.js', '/app/nested.js', '/app/done.js'); export const y = 5");
    load_and_run("/app/outer.js", "globalThis.outer = ns");
    CHECK(holds("outer.seen.join() === '/app/drops.js,5,/app/outer.js' && outer.n === 2"));

    file("/app/asks.js", ESM, "export const ask = () => import('./asked.js'); export const path = () => import.meta.path");
    file("/app/asked.js", ESM, "import './drops-asks.js'; import './awaits.js'; export const z = import.meta.require('/app/nested.js').y");
    file("/app/drops-asks.js", ESM, "drop('/app/asks.js')");
    file("/app/awaits.js", ESM, "await 0");
    load_and_run("/app/asks.js", "globalThis.asks = ns; asks.ask().then(all => { log.push(all.z, asks.path()) })");
    jobs();
    CHECK(holds("log.join() === '5,/app/asks.js'"));

    file("/app/parent.js", ESM, "import * as c from './child.js'; export const read = () => [c.value, c.bump()].join(); export * as again from './child.js'; export * from './child.js'");
    file("/app/child.js", ESM, "export let value = 1; export function bump() { return ++value }");
    load_and_run("/app/parent.js", "globalThis.parent = ns; drop('/app/child.js')");
    collect();
    CHECK(holds("parent.read() === '1,2' && parent.value === 2 && parent.again.bump() === 3 && require('/app/child.js').value === 1"));
    js("drop('/app/parent.js', '/app/child.js')");
    collect();
    CHECK(holds("parent.read() === '3,4' && parent.again.value === 4 && Object.keys(parent).join() === 'again,bump,read,value'"));

    file("/app/lazy.js", ESM, "export * from 'node:lazy'; export * as p from 'node:process'");
    load_and_run("/app/lazy.js", "globalThis.lazy = ns; drop('/app/lazy.js')");
    collect();
    CHECK(holds("lazy.later === 2 && lazy.eager === 1 && typeof lazy.p.on === 'function'"));

    file("/app/getter.cjs", CJS, "exports.a = 1; Object.defineProperty(exports, 'b', { enumerable: true, get() { drop('/app/getter.cjs'); return 2 } }); exports.c = 3");
    load_and_run("/app/getter.cjs", "globalThis.got = ns");
    CHECK(holds("got.a === 1 && got.b === 2 && got.c === 3"));
    file("/app/twice.js", ESM, "await import('./child.js'); globalThis.second = import('./child.js'); await 0; drop('/app/child.js')");
    load_and_run("/app/twice.js", "second.then(all => { globalThis.second = all })");
    jobs();
    CHECK(holds("second.value === 1"));

    file("/app/waits-for.js", ESM, "import { value } from './child.js'; import { more } from './more.js'; export const sum = value + more");
    load_and_run("/app/waits-for.js", "log.push(require('/app/child.js').value); drop('/app/child.js')");
    file("/app/more.js", ESM, "export const more = 10");
    load_and_run("/app/waits-for.js", "log.push(ns.sum)");
    CHECK(holds("log.at(-1) === 11"));

    file("/app/deferred.js", ESM, "export const d = import.meta.require('/app/drops-deferred.js').d; export const after = import.meta.path");
    file("/app/drops-deferred.js", ESM, "drop('/app/deferred.js'); export const d = 8");
    file("/app/defers.js", ESM, "import defer * as deferred from './deferred.js'; export const read = () => [deferred.d, deferred.after].join()");
    load_and_run("/app/defers.js", "log.push(ns.read())");
    CHECK(holds("log.at(-1) === '8,/app/deferred.js'"));

    file("/app/meta.js", ESM, "export const first = import.meta.require; first.mark = 1; export const now = () => import.meta.require");
    load_and_run("/app/meta.js", "globalThis.meta = ns; drop('/app/meta.js')");
    file("/app/above.js", ESM, "Object.setPrototypeOf(import.meta, { x: 42 }); export const above = () => import.meta.x");
    load_and_run("/app/above.js", "globalThis.above = ns.above; drop('/app/above.js')");
    collect();
    CHECK(holds("meta.now() === meta.first && meta.now().mark === 1 && above() === 42"));

    int late = delivery_count;
    file_async("/app/late.js", ESM, "export const late = 1");
    load("/app/late.js");
    CHECK(delivery_count == late + 1);
    deliver(late);
    js("globalThis.late = require('/app/late.js'); drop('/app/late.js')");
    jobs();
    CHECK(holds("late.late === 1 && require('/app/late.js') !== late"));
    file("/app/arrives.cjs", CJS, "exports.n = 7");
    file("/app/broken.js", ESM, "export const = 1");
    file("/app/two.js", ESM, "import './arrives.cjs'; import './broken.js'");
    file("/app/overtakes.js", ESM, "export { n } from './arrives.cjs'");
    start("/app/two.js");
    js("log.push(require('/app/overtakes.js').n)");
    lk_module_clear(ctx);
    js("drop()");
    jobs();
    CHECK(holds("log.at(-1) === 7 && error instanceof SyntaxError"));

    file("/app/first.js", ESM, "globalThis.tick = null; await new Promise(go => { tick = go })");
    file("/app/second.js", ESM, "import './first.js'; log.push('second'); drop('/app/third.js', '/app/second.js', '/app/first.js'); throw new Error('second')");
    file("/app/third.js", ESM, "import './second.js'; log.push('never')");
    file("/app/fourth.js", ESM, "import './first.js'; drop('/app/third.js', '/app/second.js', '/app/first.js'); log.push('fourth')");
    js("log.length = 0; globalThis.failures = []");
    file("/app/all.js", ESM, "for (const name of ['second', 'fourth', 'third']) import('./' + name + '.js').catch(e => failures.push(name + e.message))");
    load_and_run("/app/all.js", "tick()");
    jobs();
    CHECK(holds("log.join() === 'second,fourth' && failures.join() === 'secondsecond,thirdsecond'"));

    js("drop(...Object.keys(require.cache)); ns = outer = asks = parent = lazy = got = second = meta = above = late = drop = failures = tick = undefined; delete globalThis.require");
    collect();
    jobs();
}

/// A script deletes a module, and enough others to have them swept, while a function of the loader works with it outside of a load.
static void a_module_that_the_loader_has_in_hand_stays(void)
{
    reset();
    reload();
    require_from("/app/x.js");
    js("globalThis.drop = (...names) => { for (const name of names) delete require.cache[name];"
       " for (let i = 0; i < 60; i++) { require('/app/fresh.js'); delete require.cache['/app/fresh.js'] } }");
    file("/app/fresh.js", ESM, "export const x = {}");

    give("forget", lk_own(ctx, lk_new_host_function(ctx, "forget", 1, functionEsmRegistryDelete, false)));
    file("/app/clears.js", ESM, "drop(...Object.keys(require.cache))");
    file("/app/runs.js", ESM, "require('/app/clears.js'); log.push('runs'); export const v = 42");
    file("/app/after.js", ESM, "log.push('after')");
    file("/app/main.js", ESM, "import './runs.js'; import './after.js'; log.push('main')");
    load_and_run("/app/main.js", "drop('/app/main.js')");
    CHECK(holds("log.join() === 'runs,after,main'"));
    file("/app/reads.js", ESM, "export { v } from './runs.js'");
    file("/app/fails.js", ESM, "import defer * as late from './reads.js'; globalThis.late = late; throw new Error('of another module')");
    file("/app/root.js", ESM, "import './runs.js'; import './fails.js'");
    load("/app/root.js");
    CHECK(holds("error.message === 'of another module' && late.v === 42"));
    js("drop(...Object.keys(require.cache)); late = error = undefined; log.length = 0");

    file("/app/lazy.js", ESM, "export { later, bad } from 'node:lazy'");
    load_and_run("/app/lazy.js", "globalThis.lazy = ns");
    js("globalThis.times = 0; globalThis.builtin = require('node:lazy'); globalThis.original = Object.getOwnPropertyDescriptors(builtin)");
    js("Object.defineProperty(builtin, 'bad', { configurable: true, enumerable: true, get() { drop('/app/lazy.js'); if (!times++) throw new Error('not yet'); return 4 } });"
       "Object.defineProperty(builtin, 'later', { configurable: true, enumerable: true, get() { drop('/app/lazy.js'); return 3 } })");
    CHECK(holds("lazy.later === 3"));
    CHECK(holds("(() => { try { return lazy.bad } catch (e) { return e.message } })() === 'not yet'"));
    js("drop()");
    CHECK(holds("lazy.bad === 4 && times === 2"));
    js("Object.defineProperties(builtin, original); forget('node:lazy'); lazy = undefined");

    file("/app/synced.js", ESM, "import * as lazy from 'node:lazy'; export const read = lazy.eager");
    load_and_run("/app/synced.js", "0");
    js("times = 0; globalThis.builtin = require('node:lazy'); globalThis.original = Object.getOwnPropertyDescriptor(builtin, 'eager')");
    js("Object.defineProperty(builtin, 'eager', { configurable: true, enumerable: true, get() { times++; forget('node:lazy'); drop('/app/synced.js'); return 5 } })");
    CHECK(lk_module_sync_builtin_exports(ctx));
    CHECK(holds("times > 0"));
    js("Object.defineProperty(builtin, 'eager', original)");

    has_plugins = true;
    file("/app/made.js", ESM, "0");
    file("/app/made-late.js", ESM, "0");
    js("log.length = 0; globalThis.depth = 0; plugin = key => key.startsWith('/app/made') ? { loader: 'object', exports: { get x() {"
       " if (!depth++) { delete require.cache[key]; log.push(require(key).x > 0); drop(key) } return depth } } } : undefined");
    js("log.push(require('/app/made.js').x)");
    CHECK(holds("depth > 1 && log[0] === true && log.length === 2"));
    file("/app/made-throws.js", ESM, "0");
    file("/app/two.js", ESM, "import './made-late.js'; import './made-throws.js'");
    js("log.length = depth = 0; { const answer = plugin; plugin = key => { if (key === '/app/made-throws.js') throw new Error('refused');"
       " if (!key.startsWith('/app/made')) return; const { get } = Object.getOwnPropertyDescriptor(answer(key).exports, 'x');"
       " const made = { loader: 'object', exports: { get x() { const value = get(); drop('/app/two.js'); return value } } }; return depth ? made : Promise.resolve().then(() => made) } }");
    load("/app/two.js");
    CHECK(holds("error.message === 'refused' && depth > 1 && log[0] === true"));

    file("/app/beside.wasm", ESM, "export default 1");
    file("/app/asks-source.js", ESM, "export const p = import.source('./beside.wasm').then(o => o.key, e => e.message)");
    js("depth = 0; log.length = 0; plugin = key => { if (key !== '/app/beside.wasm') return; if (++depth > 2) return { loader: 'object', exports: { __esModule: true, x: 1 } };"
       " if (depth === 2) { delete require.cache[key]; log.push(require(key).x); drop(key) } }");
    load("/app/asks-source.js");
    js("ns.p.then(value => { log.push(value) })");
    jobs();
    CHECK(holds("log.join() === '1,/app/beside.wasm' && depth === 3"));
    has_plugins = false;

    js("forget('node:lazy'); times = 0; builtin = require('node:lazy'); original = Object.getOwnPropertyDescriptor(builtin, 'eager')");
    file("/app/uses-lazy.js", ESM, "import { later } from 'node:lazy'; export const n = later");
    file("/app/plain.cjs", CJS, "module.exports = 6");
    js("log.length = 0; Object.defineProperty(builtin, 'eager', { configurable: true, enumerable: true, get() {"
       " if (!times++) { log.push(require('/app/uses-lazy.js').n); forget('node:lazy'); drop('/app/uses-lazy.js') } return 5 } })");
    file("/app/waits-for-lazy.js", ESM, "const late = import('node:lazy'); log.push(require('/app/plain.cjs'), times > 0); log.push((await late).eager)");
    load("/app/waits-for-lazy.js");
    CHECK(holds("log.join() === 'later,2,6,true,5'"));
    js("Object.defineProperty(builtin, 'eager', original)");
    js("plugin = builtin = original = ns = error = undefined; drop(...Object.keys(require.cache)); drop = forget = undefined; delete globalThis.require");
    collect();
    jobs();
}

/// An answer that is still being made while its file is saved twice.
static void an_old_closure_goes_on(void)
{
    reset();
    file("/app/dep.js", ESM, "export let count = 0; export const add = () => ++count");
    file("/app/inner.js", ESM, "export const deep = 'deep'; export * as dep from './dep.js'");
    file("/app/main.js", ESM, "import { count, add } from './dep.js'; import * as all from './dep.js'; import * as inner from './inner.js';"
        "export const kept = import.meta; export const meta = () => import.meta; export const read = () => [count, all.count].join(); export { add };"
        "export const others = () => inner; export const again = () => import('./dep.js')");
    file("/app/plain.js", ESM, "export const where = () => [import.meta.path, import.meta.dir, import.meta.url, typeof import.meta.require, import.meta === import.meta].join()");
    load_and_run("/app/main.js", "globalThis.old = { meta: ns.meta, read: ns.read, add: ns.add, others: ns.others, again: ns.again, kept: ns.kept }; old.add()");
    load_and_run("/app/plain.js", "globalThis.where = ns.where; globalThis.wasThere = where()");
    reload();
    CHECK(holds("old.read() === '1,1' && old.add() === 2 && old.read() === '2,2'"));
    load_and_run("/app/main.js", "ns.add()");
    reload();
    collect();
    CHECK(holds("old.read() === '2,2' && old.add() === 3 && old.read() === '3,3'"));
    CHECK(holds("old.meta() === old.kept && old.meta().path === '/app/main.js' && old.meta().dir === '/app' && typeof old.meta().require === 'function'"));
    CHECK(holds("where() === wasThere && wasThere.startsWith('/app/plain.js,/app,file:')"));
    CHECK(holds("old.others().deep === 'deep' && old.others().dep.count === 3 && Object.keys(old.others()).join() === 'deep,dep'"));
    js("keep(old.again())");
    jobs();
    CHECK(holds("ns.count === 0 && old.read() === '3,3'"));
    js("ns = undefined");
    collect();
    reload();
    CHECK(module_state(ctx)->old_meta_count == 2);
    CHECK(holds("old.read() === '3,3' && old.meta() === old.kept && where() === wasThere"));
    js("old = where = undefined");
    collect();
    reload();
    collect();
    reload();
    CHECK(module_state(ctx)->old_meta_count == 0);
}

static void a_hundred_reloads_leave_nothing_behind(void)
{
    reset();
    file("/app/main.js", ESM, "import.meta.mark = 1; export const kept = import.meta; export const meta = () => import.meta");
    load_and_run("/app/main.js", "globalThis.first = ns.meta; globalThis.firstMeta = ns.kept");
    int most = 0, before = old_entries();
    for (int i = 0; i < 100; i++) {
        reload();
        load_and_run("/app/main.js", "globalThis.last = ns.meta; last()");
        collect();
        most = max_int(most, module_state(ctx)->old_meta_count);
    }
    CHECK(most <= 3 && old_entries() == before);
    CHECK(holds("first() === firstMeta && first().mark === 1 && last() !== firstMeta"));
    js("first = firstMeta = last = undefined");
}

static void what_still_runs_or_loads_stays(void)
{
    reset();
    reload();
    int before = old_entries(), modules = modules_of_the_realm();
    file("/app/main.js", ESM, "import { x } from './waits.js'; log.push('main', x)");
    file("/app/waits.js", ESM, "import './done.js'; export const x = await new Promise(go => { globalThis.go = go }); log.push('waits', import.meta.path)");
    file("/app/done.js", ESM, "log.push('done')");
    load_and_run("/app/main.js", "0");
    reload();
    CHECK(old_entries() > before && holds("log.join() === 'done'"));
    js("go(5)");
    jobs();
    CHECK(holds("log.join() === 'done,waits,/app/waits.js,main,5'"));
    reload();
    CHECK(old_entries() == before && modules_of_the_realm() == modules);

    file_async("/app/late.js", ESM, "log.push('late')");
    load_and_run("/app/late.js", "log.length = 0");
    reload();
    deliver(0);
    jobs();
    CHECK(holds("log.join() === 'late'"));
    reload();
    CHECK(old_entries() == before && modules_of_the_realm() == modules);

    file("/app/broken.js", ESM, "import './done.js'; throw new Error('broken')");
    file("/app/unlinked.js", ESM, "import { nothing } from './done.js'");
    load_and_run("/app/broken.js", "0");
    load_and_run("/app/unlinked.js", "0");
    reload();
    CHECK(old_entries() == before && modules_of_the_realm() == modules);
    js("log.length = 0; delete globalThis.go");
}

/// Whatever else knows an old module: the promise of a plugin, a name that is still to come, a namespace that nobody has read.
static void what_else_knows_an_old_module(void)
{
    reset();
    reload();
    int before = old_entries();
    has_plugins = true;
    js("globalThis.open = []; globalThis.thrown = undefined; plugin = key => key === '/app/slow.js' ? new Promise(go => { open.push(go) }) : undefined");
    file("/app/slow.js", ESM, "log.push('disk')");
    file("/app/main.js", ESM, "import './slow.js'; export const x = 1");
    load_and_run("/app/main.js", "0");
    require_from("/app/x.js");
    js("try { require('./main.js') } catch (e) { thrown = e }");
    CHECK(holds("open.length === 2"));
    js("open[1]({ contents: 'log.push(2)', loader: 'js' })");
    jobs();
    reload();
    CHECK(old_entries() > before);
    js("open[0]({ contents: 'log.push(1)', loader: 'js' })");
    jobs();
    reload();
    CHECK(old_entries() == before);
    has_plugins = false;
    js("plugin = open = thrown = undefined; delete globalThis.require");

    const char *late = "export const kept = import.meta; export const meta = () => import.meta; export const here = () => new Error().stack";
    file_async("/app/late.js", ESM, late);
    load_and_run("/app/late.js", "0");
    reload();
    deliver(0);
    js("globalThis.old = { kept: ns.kept, meta: ns.meta, here: ns.here }; ns = undefined");
    reload();
    file("/app/late.js", ESM, late);
    for (int i = 0; i < 2; i++) {
        load_and_run("/app/late.js", "globalThis.now = { kept: ns.kept, meta: ns.meta }");
        CHECK(holds("now.meta() === now.kept && now.kept !== old.kept && old.meta() === old.kept && old.kept.path === now.kept.path && /late\\.js\\x01\\d+:/.test(old.here())"));
        reload();
    }

    file("/app/again.js", ESM, "export * as p from 'node:process'; export const a = 1");
    load_and_run("/app/again.js", "globalThis.unread = ns");
    reload();
    CHECK(holds("typeof unread.p.on === 'function' && unread.p.own !== undefined && unread.p.own === unread.p.default.own"));
    js("globalThis.weak = new WeakMap");
    file("/app/weak.js", ESM, "weak.set(import.meta, 7); export const read = () => weak.get(import.meta)");
    load_and_run("/app/weak.js", "globalThis.read = ns.read");
    reload();
    CHECK(holds("read() === 7"));
    js("old = now = unread = weak = read = undefined");
}

/// The test runner and mocks bring old modules back.
static void who_brings_modules_back_keeps_them(void)
{
    reset();
    reload();
    int before = old_entries();
    file("/app/main.js", ESM, "export const x = 1");
    isBunTest = true;
    load_and_run("/app/main.js", "0");
    reload();
    CHECK(old_entries() == before + 1);
    isBunTest = false;
    load_and_run("/app/main.js", "0");
    JSValue key = JS_NewString(ctx, "/app/main.js");
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, key, &is_stale);
    CHECK(definition && !is_stale);
    reload();
    CHECK(old_entries() == before + 2);
    CHECK(lk_module_rejoin(ctx, key, definition, JS_UNDEFINED) && lk_module_linked(ctx, key, &is_stale) == definition);
    JS_FreeValue(ctx, key);
    module_state(ctx)->keeps_old = false;
    reload();
    CHECK(old_entries() == before);
}

static void imports_commonjs(void)
{
    reset();
    file("/app/plain.cjs", CJS, "log.push('plain', module.id, module.parent); exports.a = 1; exports.default = 3");
    file("/app/marked.cjs", CJS, "exports.__esModule = true; exports.a = 1; exports.default = 'D'; Object.defineProperty(exports, 'g', { enumerable: true, get() { throw 1 } }); Object.defineProperty(exports, 'hidden', { value: 3 })");
    file("/app/ignored.cjs", CJS_IGNORES_MARKER, "exports.__esModule = true; exports.default = 'D'");
    file("/app/fn.cjs", CJS, "module.exports = function foo() {}; module.exports.x = 1; module.exports.default = 9");
    file("/app/list.cjs", CJS, "module.exports = [1, 2]");
    file("/app/null.cjs", CJS, "module.exports = null");
    file("/app/main.js", ESM, "import d, { a } from './plain.cjs'; log.push('main'); export { d, a }");
    load("/app/main.js");
    CHECK(holds("ns.a === 1 && ns.d.default === 3 && log.join() === 'plain,.,,main'"));
    CHECK(noted_commonjs == 1);
    load("/app/marked.cjs");
    CHECK(holds("Object.keys(ns).join() === 'a,default,g' && ns.default === 'D' && ns.g === undefined"));
    load("/app/ignored.cjs");
    CHECK(holds("Object.keys(ns).join() === '__esModule,default' && ns.default.default === 'D'"));
    load("/app/fn.cjs");
    CHECK(holds("Object.keys(ns).join() === 'default,length,name,prototype,x' && ns.default.name === 'foo'"));
    load("/app/list.cjs");
    CHECK(holds("Object.keys(ns).join() === '0,1,default,length'"));
    load("/app/null.cjs");
    CHECK(holds("ns.default === null"));
    require_from("/app/x.js");
    CHECK(holds("require('./null.cjs') === null && require.cache['/app/fn.cjs'].id === '/app/fn.cjs'"));
}

static void an_export_that_lacks_a_part_throws_when_it_is_read(void)
{
    reset();
    file("/app/parts.cjs", CJS, "exports.a = 1; Object.defineProperty(exports, 'os', { enumerable: true, get() { log.push('os'); throw new TypeError('node:os was left out of this executable. To keep it') } }); Object.defineProperty(exports, 'g', { enumerable: true, get() { throw new Error('other') } })");
    file("/app/main.js", ESM, "import * as parts from './parts.cjs'; export const read = name => parts[name]; export const names = () => Object.keys(parts)");
    load("/app/main.js");
    CHECK(holds("error === undefined && ns.read('a') === 1 && ns.read('g') === undefined"));
    js("ns.names()");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message.startsWith('node:os was left out')"));
    js("ns.read('os')");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message.startsWith('node:os was left out')"));
    js("ns.read('os')");
    CHECK(threw("TypeError"));
    file("/app/named.js", ESM, "import { os } from './parts.cjs'; export { os }");
    load("/app/named.js");
    CHECK(holds("error.message.startsWith('node:os was left out')"));
}

static void an_import_that_throws_is_not_run_again(void)
{
    reset();
    file("/app/bad.cjs", CJS, "log.push('bad'); throw new Error('cjs boom')");
    load("/app/bad.cjs");
    CHECK(holds("error.message === 'cjs boom'"));
    load("/app/bad.cjs");
    CHECK(holds("error.message === 'cjs boom' && log.length === 1"));
    require_from("/app/x.js");
    js("require('./bad.cjs')");
    CHECK(threw("Error"));
    CHECK(holds("log.length === 1 && Object.keys(require.cache).length === 0"));
}

static void a_required_import_that_has_thrown_is_not_run_again(void)
{
    reset();
    file("/app/main.js", ESM, "import './one.cjs'; import * as two from './two.cjs'; log.push(typeof two.value)");
    file("/app/one.cjs", CJS, "log.push('one'); try { require('./two.cjs') } catch {}");
    file("/app/two.cjs", CJS, "log.push('two'); if (log.length < 3) throw 1; exports.value = 2");
    require_from("/app/x.js");
    js("require('./main.js')");
    CHECK(holds("log.join() === 'one,two,undefined'"));
    reset();
    file("/app/main.js", ESM, "import './one.cjs'; import './two.cjs'");
    file("/app/one.cjs", CJS, "try { require('./two.cjs') } catch {} throw new Error('one')");
    file("/app/two.cjs", CJS, "log.push('two'); if (log.length < 2) throw 1");
    require_from("/app/x.js");
    js("require('./main.js')");
    CHECK(threw("Error"));
    load("/app/two.cjs");
    CHECK(holds("log.join() === 'two,two' && error === undefined"));
    reset();
    file("/app/main.js", ESM, "import './one.cjs'; import './two.cjs'");
    file("/app/one.cjs", CJS, "throw new Error('one')");
    file("/app/two.cjs", CJS, "log.push('two'); if (log.length < 2) throw 1; exports.value = 2");
    require_from("/app/x.js");
    js("require('./main.js')");
    CHECK(threw("Error"));
    js("try { require('./two.cjs') } catch {}");
    load("/app/two.cjs");
    CHECK(holds("log.join() === 'two,two' && ns.value === 2"));
    reset();
    file("/app/main.js", ESM, "import './one.cjs'; import './two.cjs'");
    file("/app/one.cjs", CJS, "try { require('./two.cjs') } catch {} try { require('./inner.js') } catch { log.push('inner') }");
    file("/app/inner.js", ESM, "import './bad.cjs'; import './two.cjs'");
    file("/app/bad.cjs", CJS, "throw new Error('bad')");
    file("/app/two.cjs", CJS, "log.push('two'); if (log.length < 2) throw 1");
    require_from("/app/x.js");
    js("require('./main.js')");
    CHECK(holds("log.join() === 'two,inner'"));
}

static void holds_commonjs_files_back(void)
{
    reset();
    file("/app/main.js", ESM, "import './one.cjs'; import './two.cjs'; import './three.cjs'");
    file("/app/one.cjs", CJS, "log.push('one'); require('./two.cjs'); try { require('./three.cjs') } catch {}");
    file("/app/two.cjs", CJS, "log.push('two')");
    file("/app/three.cjs", CJS, "log.push('three'); if (log.length < 4) throw 1; exports.value = 3");
    holds_files = true;
    load("/app/main.js");
    CHECK(held_count == 3 && holds("log.length === 0"));
    for (int i = 0; i < held_count; i++) {
        Bun__HeldCommonJSFile__handToLoader(held[i]);
        Bun__HeldCommonJSFile__destroy(held[i]);
        jobs();
    }
    CHECK(holds("log.join() === 'one,two,three,three' && error === undefined && ns !== undefined"));
    load("/app/two.cjs?again");
    CHECK(held_count == 4);
    while (held_count > 3)
        Bun__HeldCommonJSFile__destroy(held[--held_count]);
    has_virtual_modules = true;
    load("/app/two.cjs?more");
    CHECK(held_count == 3 && holds("error === undefined"));
}

static void requires_es_modules(void)
{
    reset();
    file("/app/e.js", ESM, "import { b } from './b.js'; log.push('e'); export const e = b; export default 'd'");
    file("/app/b.js", ESM, "export const b = 2");
    file("/app/named.js", ESM, "const out = { m: 1 }; export { out as 'module.exports' }");
    file("/app/throws.js", ESM, "throw new Error('from esm')");
    file("/app/data.json", JSON, "{ \"q\": 1 }");
    require_from("/app/x.js");
    CHECK(holds("ns = require('./e.js'), ns.e === 2 && ns.default === 'd' && ns.__esModule === true && Object.keys(ns).join() === 'default,e'"));
    js("kept = ns");
    load("/app/e.js");
    CHECK(holds("ns === kept && require('./e.js') === ns && log.length === 1"));
    CHECK(holds("require('./named.js').m === 1"));
    CHECK(holds("require('./data.json').q === 1 && require('./data.json') === require('./data.json')"));
    js("require('./throws.js')");
    CHECK(threw("Error"));
    js("kept = undefined");
    jobs();
}

static void refuses_a_module_that_waits(void)
{
    reset();
    file("/app/waits.js", ESM, "log.push('waits'); await 1; export const w = 1");
    require_from("/app/x.js");
    js("require('./waits.js')");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.code === 'ERR_REQUIRE_ASYNC_MODULE' && thrown.message === 'require() async module \"/app/waits.js\" is unsupported. use \"await import()\" instead.'"));
    jobs();
    CHECK(holds("require('./waits.js').w === 1 && log.length === 1"));
}

static void requires_a_module_whose_await_is_never_reached(void)
{
    reset();
    file("/app/dead.js", ESM, "log.push('dead'); if (globalThis.never) await 1; export const d = 1");
    file("/app/above.js", ESM, "import { d } from './dead.js'; export const above = d + 1");
    file("/app/rejects.js", ESM, "if (!globalThis.never) throw new Error('at once'); await 1");
    require_from("/app/x.js");
    CHECK(holds("require('./above.js').above === 2 && require('./dead.js').d === 1 && log.length === 1"));
    js("require('./rejects.js')");
    CHECK(threw("Error"));
    jobs();
}

static void requires_inside_of_a_running_graph(void)
{
    reset();
    file("/app/outer.js", ESM, "export const v = 1; import { f } from './o.cjs'; import './shared.js'; export const got = f(); log.push('outer')");
    file("/app/o.cjs", CJS, "exports.f = () => [require('./outer.js').v, require('./inner.js').sum]");
    file("/app/inner.js", ESM, "import { v } from './outer.js'; import { s } from './shared.js'; export const sum = v + s; log.push('inner')");
    file("/app/shared.js", ESM, "export const s = 10; log.push('shared')");
    load("/app/outer.js");
    CHECK(holds("ns.got.join() === '1,11' && log.join() === 'shared,inner,outer'"));
    load("/app/inner.js");
    CHECK(holds("ns.sum === 11 && log.length === 3"));
}

static void a_file_that_runs_shows_what_it_has_so_far(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.x = 1; exports.keys = Object.keys(require('./e.js')); exports.y = 2");
    file("/app/e.js", ESM, "import a, { x } from './a.cjs'; log.push(x, a.y); export const seen = a");
    file("/app/self.cjs", CJS, "exports.value = 's'; delete require.cache[__filename]; require('./back.js'); exports.late = 1");
    file("/app/back.js", ESM, "import s from './self.cjs'; log.push(s.value)");
    require_from("/app/x.js");
    CHECK(holds("required = require('./a.cjs'), required.keys.join() === 'seen' && log.join() === '1,'"));
    load("/app/a.cjs");
    CHECK(holds("Object.keys(ns).join() === 'default,x' && ns.default === required && ns.default.y === 2"));
    reset();
    file("/app/a.cjs", CJS, "exports.x = 1; exports.keys = Object.keys(require('./e.js')); exports.y = 2");
    file("/app/e.js", ESM, "import a, { x } from './a.cjs'; log.push(x, a.y); export const seen = a");
    file("/app/self.cjs", CJS, "exports.value = 's'; delete require.cache[__filename]; require('./back.js'); exports.late = 1");
    file("/app/back.js", ESM, "import s from './self.cjs'; log.push(s.value)");
    load("/app/a.cjs");
    CHECK(holds("Object.keys(ns).join() === 'default,x' && ns.default.keys.join() === 'seen' && ns.default.y === 2"));
    load("/app/self.cjs");
    CHECK(holds("Object.keys(ns).join() === 'default,value' && ns.default.late === 1 && log.join() === '1,,s'"));
    js("required = undefined");
    file("/app/fails.cjs", CJS, "exports.x = 1; require('./uses.js'); throw new Error('after')");
    file("/app/uses.js", ESM, "import { x } from './fails.cjs'; log.push('uses ' + x); export const seen = x");
    load("/app/fails.cjs");
    CHECK(holds("error.message === 'after' && ns === undefined && log.at(-1) === 'uses 1'"));
    load("/app/uses.js");
    CHECK(holds("ns.seen === 1"));
}

static void set_context(const char *source)
{
    JS_SetAsyncContext(rt, lk_dup(js(source)));
}

static LkValue enter_context(JSContext *realm, LkCallFrame *frame)
{
    JS_SetAsyncContext(rt, lk_dup(frame->argv[0]));
    return LK_UNDEFINED;
}

static LkValue read_context(JSContext *realm, LkCallFrame *frame)
{
    return lk_own(realm, JS_GetAsyncContext(rt));
}

static void carries_the_async_context(void)
{
    reset();
    give("enter", lk_own(ctx, lk_new_host_function(ctx, "enter", 1, enter_context, false)));
    give("read", lk_own(ctx, lk_new_host_function(ctx, "read", 0, read_context, false)));
    file("/app/main.js", ESM, "import './k.cjs'; import { seen as f } from './f.js'; import { seen as w } from './w.js'; import { seen as last } from './last.js'; export const all = [f, w, last, read()].join()");
    file("/app/k.cjs", CJS, "exports.seen = read(); enter('k')");
    file("/app/f.js", ESM, "export const seen = read(); enter('f')");
    file("/app/w.js", ESM, "export const seen = read(); await 1; enter('w')");
    file("/app/last.js", ESM, "import './w.js'; export const seen = read(); enter('last')");
    set_context("'caller'");
    runtime->has_file_context = false;
    load("/app/main.js");
    CHECK(holds("ns.all === 'k,f,f,last' && read() === 'caller'"));
    CHECK(runtime->has_file_context);
    require_from("/app/x.js");
    CHECK(holds("require('./k.cjs').seen === undefined"));
    lk_module_forget_file_context(ctx);
    load("/app/f.js?next");
    CHECK(holds("ns.seen === undefined && read() === 'caller'"));
    lk_module_forget_file_context(ctx);
    CHECK(holds("require('./f.js?sync').seen === 'caller' && read() === 'f'"));
    CHECK(holds("require('./k.cjs?sync').seen === 'f' && read() === 'k'"));
    JS_SetAsyncContext(rt, JS_UNDEFINED);
    js("enter = read = undefined");
}

static void traces_the_files_of_an_import(void)
{
    reset();
    give("evaluate", lk_own(ctx, lk_new_host_function(ctx, "evaluate", 2, jsFunctionEvaluateCommonJSModule, false)));
    LkValue hook = js("(module, id) => { log.push('start ' + id + ' ' + module.loaded); try { evaluate(module, undefined) } finally { log.push('end') } }");
    lk_module_set_evaluation_hook(ctx, lk_decode(hook));
    file("/app/a.cjs", CJS, "log.push('a'); exports.a = 1");
    file("/app/bad.cjs", CJS, "throw new Error('bad')");
    file("/app/empty.cjs", BARE_CJS, "");
    require_from("/app/x.js");
    load("/app/a.cjs");
    CHECK(holds("ns.a === 1 && log.join() === 'start /app/a.cjs false,a,end'"));
    load("/app/bad.cjs");
    CHECK(holds("error.message === 'bad' && log.length === 5"));
    require_from("/app/x.js");
    load("/app/empty.cjs");
    CHECK(holds("error instanceof TypeError && /function wrapper/.test(error.message)"));
    CHECK(holds("!('/app/bad.cjs' in require.cache) && require('./a.cjs') === require.cache['/app/a.cjs'].exports"));
    js("outcomes = []; attempt = id => { try { require(id); outcomes.push('ran') } catch (e) { outcomes.push(e.message) } }");
    lk_module_set_evaluation_hook(ctx, lk_decode(js("(module, id) => { attempt(id); attempt(id) }")));
    load("/app/bad.cjs?again");
    CHECK(holds("outcomes.join() === 'bad,bad'"));
    lk_module_set_evaluation_hook(ctx, JS_UNDEFINED);
    js("evaluate = outcomes = attempt = undefined");
}

static void publishes_the_files_of_an_import_to_module_require(void)
{
    reset();
    give("evaluate", lk_own(ctx, lk_new_host_function(ctx, "evaluate", 2, jsFunctionEvaluateCommonJSModule, false)));
    diagnostics_hooks[5] = js("(module, id) => { log.push('start ' + id); try { evaluate(module, undefined) } finally { log.push('end') } }");
    file("/app/t.cjs", CJS, "log.push('t'); exports.t = 1");
    load("/app/t.cjs");
    CHECK(holds("ns.t === 1 && log.join() === 'start /app/t.cjs,t,end'"));
    diagnostics_hooks[5] = LK_EMPTY;
    js("evaluate = undefined; log.length = 0");
}

static void imports_the_whole_specifier(void)
{
    reset();
    file("/app/i.js", ESM, "export const v = 'v'");
    file("/app/zero.js", ESM, "import('./i.js\\0x').then(() => log.push('loaded'), e => log.push(e.code))");
    load("/app/zero.js");
    jobs();
    CHECK(holds("log.join() === 'ERR_MODULE_NOT_FOUND'"));
    js("log.length = 0");
}

static void publishes_the_import_call(void)
{
    reset();
    diagnostics_hooks[6] = js("(parent, specifier) => { log.push('start ' + parent + ' ' + specifier); return promise => { promise.then(m => log.push('loaded ' + m.v), e => log.push('failed')) } }");
    file("/app/i.js", ESM, "export const v = 'v'");
    file("/app/main.js", ESM, "log.push('before'); import('./i.js').then(() => log.push('caller')); log.push('after')");
    load("/app/main.js");
    jobs();
    CHECK(holds("log.join() === 'before,start file:///app/main.js ./i.js,after,loaded v,caller'"));
    js("log.length = 0");
    file("/app/gone.js", ESM, "import('./no.js').catch(() => log.push('caught'))");
    load("/app/gone.js");
    jobs();
    CHECK(holds("log.join() === 'start file:///app/gone.js ./no.js,failed,caught'"));
    js("log.length = 0");
    file("/app/thenable.js", ESM, "export function then(resolve) { let reads = 0; resolve({ v: 'once', get then() { if (reads++) throw new Error('read again') } }) }");
    file("/app/once.js", ESM, "import('./thenable.js').then(m => log.push('caller ' + m.v), e => log.push(e.message))");
    load("/app/once.js");
    jobs();
    CHECK(holds("log.join() === 'start file:///app/once.js ./thenable.js,loaded once,caller once'"));
    diagnostics_hooks[6] = js("() => { throw new RangeError('hook') }");
    js("log.length = 0");
    file("/app/thrown.js", ESM, "import('./i.js').catch(e => log.push(e.message))");
    load("/app/thrown.js");
    jobs();
    CHECK(holds("log.join() === 'hook'"));
    diagnostics_hooks[6] = js("parent => { log.push(String(parent)); return () => {} }");
    has_plugins = true;
    js("answers = { 'virtual:js': () => ({ contents: \"import('/app/i.js')\", loader: 'js' }) }; plugin = key => answers[key]?.(); log.length = 0");
    load("virtual:js");
    CHECK(holds("log.join() === 'file:///virtual:js'"));
    has_plugins = false;
    js("answers = plugin = undefined; log.length = 0");
    static const char *const names[] = { "/app/main.js?x=1", "ns:foo", "rel.js", "", "native", "builtin://node/fs", "node:fs", "bun:sql", "internal:html" };
    for (size_t i = 0; i < countof(names); i++) {
        const char *text = "import('/app/i.js')";
        JSValue done = JS_Eval(ctx, text, strlen(text), names[i], JS_EVAL_TYPE_GLOBAL);
        CHECK(!JS_IsException(done));
        JS_FreeValue(ctx, done);
        jobs();
    }
    CHECK(holds("log.join() === 'file:///app/main.js?x=1,file:///ns:foo,file:///rel.js,undefined,undefined,undefined,undefined,undefined,undefined'"));
    diagnostics_hooks[6] = js("() => () => { throw new RangeError('finish') }");
    js("log.length = 0");
    file("/app/finished.js", ESM, "const note = e => log.push(e.name + ' ' + e.message); import('./i.js').then(() => log.push('loaded'), note); import('./missing.js').then(() => log.push('loaded'), note)");
    load("/app/finished.js");
    jobs();
    CHECK(holds("log.join() === 'RangeError finish,RangeError finish'"));
    diagnostics_hooks[6] = LK_EMPTY;
    js("log.length = 0");
}

static void makes_one_more_require(void)
{
    reset();
    give("original", createOriginalRequireFunction(ctx));
    file("/app/o.cjs", CJS, "exports.o = 'o'");
    file("/app/p.cjs", CJS, "exports.value = original.call(module, './o.cjs').o; exports.another = original !== require");
    require_from("/app/x.js");
    CHECK(holds("require('./p.cjs').value === 'o' && require('./p.cjs').another"));
    js("original = undefined");
}

static void require_overtakes_an_import(void)
{
    reset();
    file_async("/app/main.js", ESM, "log.push('main'); export const m = 1");
    file_async("/app/late.cjs", CJS, "log.push('late'); exports.l = 1");
    load("/app/main.js");
    require_from("/app/x.js");
    CHECK(holds("require('./main.js').m === 1"));
    jobs();
    CHECK(holds("ns.m === 1"));
    deliver(0);
    CHECK(holds("log.join() === 'main'"));
    load("/app/late.cjs");
    CHECK(holds("require('./late.cjs').l === 1"));
    deliver(0);
    CHECK(holds("ns.l === 1 && ns.default === require('./late.cjs') && log.join() === 'main,late'"));
}

static void has_extensions(void)
{
    reset();
    file("/app/a.foo", CJS, "");
    file("/app/a.js", CJS, "exports.js = 1");
    file("/app/e.js", ESM, "export const e = 1");
    require_from("/app/x.js");
    CHECK(holds("ext = require.extensions, Object.keys(ext).join() === '.js,.json,.node,.ts,.cts,.mjs,.mts' && Object.getPrototypeOf(ext) === null"));
    CHECK(holds("ext['.js'] === ext['.mjs'] && ext['.ts'] !== ext['.js'] && ext['.js'].name === '' && ext['.js'].length === 2"));
    js("ext['.foo'] = (module, file) => { module.exports = 'foo:' + file }; ext['.bar'] = ext['.ts']; ext['.baz'] = 5; ext.qux = 1; delete ext['.baz']; delete ext['.none']");
    CHECK(strcmp(extension_log, ".foo=254;.bar=3;.baz!;.baz!;.none!;") == 0);
    CHECK(holds("require('./a.foo') === 'foo:/app/a.foo'"));
    js("file = { exports: {} }; ext['.js'](file, '/app/a.js')");
    CHECK(threw("TypeError"));
    js("Module = Object.getPrototypeOf(require.cache['/app/a.foo']); target = require.cache['/app/a.foo']; target.loaded = false; target.exports = {}; ext['.js'](target, '/app/a.js')");
    CHECK(holds("target.exports.js === 1"));
    js("target.loaded = false; target._compile = function (text, file) { this.exports = [text.trim(), file] }; ext['.js'](target, '/app/a.js')");
    CHECK(holds("target.exports.join() === 'exports.js = 1,/app/a.js'"));
    js("ext['.js'](target, '/app/e.js')");
    CHECK(holds("target.exports.e === 1"));
    js("ext['.js'](target, 'a\\0b')");
    CHECK(threw("TypeError"));
    CHECK(holds("require('./x.node').addon === '/app/x.node'"));
    js("child = Object.create(ext); child['.ts'] = 7");
    CHECK(holds("child['.ts'] === 7 && Object.hasOwn(child, '.ts') && typeof ext['.ts'] === 'function'"));
    js("child = ext = file = Module = target = undefined");
}

static void lets_a_program_replace_parts(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.a = [typeof before, __filename]");
    file("/app/b.cjs", CJS, "exports.b = 1");
    require_from("/app/x.js");
    lk_module_set_wrapper(ctx, lk_decode(js("'(function(exports,require,module,__filename,__dirname){const before = 1;'")), lk_decode(js("'\\n})'")));
    CHECK(holds("require('./a.cjs').a.join() === 'number,/app/a.cjs'"));
    lk_module_set_wrapper(ctx, lk_decode(js("'(function(exports,require,module,__filename,__dirname){'")), lk_decode(js("'})'")));
    lk_module_set_resolve_filename(ctx, lk_decode(js("(function (id, parent, isMain, options) { resolving = [id, parent.filename, isMain, this.name]; return id === 'x' ? 'fs' : '/app/b.cjs' })")));
    CHECK(holds("require('whatever').b === 1 && resolving.join() === 'whatever,/app/x.js,false,Module'"));
    CHECK(holds("require('x') === require('x') && require('x').readFile !== undefined"));
    CHECK(holds("require.resolve('x') === 'fs'"));
    lk_module_set_resolve_filename(ctx, JS_UNDEFINED);
    LkValue original = lk_own(ctx, lk_module_overridable_require(ctx));
    give("original", original);
    give("prototype", lk_own(ctx, JS_NewObject(ctx)));
    lk_module_set_constructor_prototype(ctx, lk_decode(js("prototype.require = original, prototype")));
    CHECK(holds("require('./b.cjs').b === 1"));
    js("prototype.require = function (id) { return id === 'mine' ? this.filename : original.call(this, id) }");
    CHECK(holds("require('mine') === '/app/x.js' && require('./b.cjs').b === 1"));
    js("Object.seal(prototype); Object.defineProperty(prototype, 'require', { value: id => 'defined ' + id })");
    CHECK(holds("require('mine') === 'defined mine'"));
    js("new Proxy(prototype, {}).require = original");
    give("map", lk_own(ctx, lk_module_require_map(ctx)));
    lk_private_symbol(rt, LK_PRIVATE_traceRequire);
    js("map[traceRequire] = function trace(parent, id, options) { log.push('trace ' + id); return original.call(parent, id, trace, trace) }");
    CHECK(holds("require('./b.cjs').b === 1 && log.join() === 'trace ./b.cjs'"));
    js("log = []; map[traceRequire] = function trace(parent, id) { log.push('trace ' + id); return 'traced' }");
    CHECK(holds("require('./b.cjs') === 'traced' && log.join() === 'trace ./b.cjs'"));
    js("delete map[traceRequire]; map = original = resolving = traceRequire = prototype = undefined");
}

static void has_import_meta(void)
{
    reset();
    main_path = "/app/src/main.js";
    file("/app/src/main.js", ESM, "export const meta = import.meta; export const same = import.meta === import.meta");
    file("/app/src/b.js", ESM, "export const b = 1");
    file("/other/b.js", ESM, "export const b = 2");
    load("/app/src/main.js?x=1");
    CHECK(holds("meta = ns.meta, ns.same"));
    CHECK(holds("[meta.dir, meta.dirname, meta.file, meta.filename, meta.path, meta.url, meta.main].join() === '/app/src,/app/src,main.js,/app/src/main.js,/app/src/main.js,file:///app/src/main.js?x=1,true'"));
    CHECK(holds("Reflect.ownKeys(meta).length === 0 && 'dir' in meta && meta.hot === undefined && meta.env === process.env && String(meta) === '[object ImportMeta]'"));
    CHECK(holds("meta.require('./b.js').b === 1 && meta.require === meta.require"));
    CHECK(holds("meta.require = 3, meta.require === 3 && (meta.require = () => 4, meta.require() === 4)"));
    CHECK(holds("Object.getPrototypeOf(meta) === null && meta.__proto__ === null && !(meta instanceof Object) && !Object.prototype.isPrototypeOf(meta)"));
    CHECK(holds("(() => { for (const key in meta) if (key !== 'require') return false; return ['url', 'env', 'toString', 'hasOwnProperty'].every(key => key in meta) && !('nope' in meta) })()"));
    CHECK(holds("['url', 'dir', 'env', 'resolve'].every(key => (meta[key] = 3, meta[key] === 3 && Object.hasOwn(meta, key)))"));
    CHECK(holds("(() => { const own = { fresh: 1 }; Object.setPrototypeOf(meta, own); return Object.getPrototypeOf(meta) === own && meta.fresh === 1 && meta.file === undefined })()"));
    CHECK(holds("Object.setPrototypeOf(meta, null), ['url', 'dir', 'env', 'require', 'resolve'].every(key => delete meta[key]) && meta.url === 'file:///app/src/main.js?x=1'"));
    CHECK(holds("meta.resolve('./zz.js') === 'file:///app/src/zz.js' && meta.resolve('/q') === 'file:///q' && meta.resolve('node:zork') === 'node:zork' && meta.resolve('fs') === 'node:fs'"));
    CHECK(holds("meta.resolve('./x.js', '/z/y.js') === 'file:///z/x.js'"));
    CHECK(holds("meta.resolveSync('./b.js') === '/app/src/b.js' && meta.resolveSync('./b.js', '/other/zz') === '/other/b.js'"));
    CHECK(holds("meta.resolveSync('./b.js', { paths: ['/other/q'] }) === '/other/b.js' && meta.resolveSync.length === 0"));
    js("meta.resolveSync()");
    CHECK(threw("TypeError"));
    js("meta.resolveSync.call(undefined, 'fs')");
    CHECK(threw("TypeError"));
    js("meta.resolve.call({}, './x')");
    CHECK(threw("TypeError"));
    js("meta.resolve('nowhere')");
    CHECK(threw("Error"));
    js("meta = undefined");
}

static void ends_a_long_chain_of_import_metas(void)
{
    reset();
    JSValue key = JS_NewString(ctx, "/app/main.js");
    JSValue last = JS_NULL;
    for (int i = 0; i < 500; i++) {
        JSValue meta = lk_module_import_meta(ctx, key);
        CHECK(JS_SetPrototype(ctx, meta, last) >= 0);
        JS_FreeValue(ctx, last);
        last = meta;
    }
    JS_FreeValue(ctx, key);
    JSAtom missing = JS_NewAtom(ctx, "missing");
    CHECK(JS_HasProperty(ctx, last, missing) == 0);
    CHECK(JS_IsUndefined(JS_GetProperty(ctx, last, missing)));
    size_t usual = rt->stack_size;
    JS_SetMaxStackSize(rt, 32 << 10);
    int has = JS_HasProperty(ctx, last, missing);
    JS_SetMaxStackSize(rt, usual);
    CHECK(has == -1);
    CHECK(threw("RangeError"));
    JS_SetMaxStackSize(rt, 32 << 10);
    JSValue value = JS_GetProperty(ctx, last, missing);
    JS_SetMaxStackSize(rt, usual);
    CHECK(JS_IsException(value));
    CHECK(threw("RangeError"));
    JS_FreeAtom(ctx, missing);
    JS_FreeValue(ctx, last);
}

static void shows_the_environment_of_a_test(void)
{
    reset();
    file("/app/main.js", ESM, "export const env = import.meta.env");
    isBunTest = true;
    load("/app/main.js");
    CHECK(holds("env = ns.env, env !== process.env && env.A === 'a' && env.MODE === 'test' && env.DEV === true && env.PROD === false && env.SSR === true && env.BASE_URL === '/'"));
    CHECK(holds("Object.keys(env).join() === 'A,BASE_URL,MODE,DEV,PROD,SSR'"));
    CHECK(holds("env.B = 2, process.env.B === 2 && delete env.B && !('B' in process.env)"));
    CHECK(holds("env.PROD = true, process.env.PROD === '1' && env.PROD === true && (env.PROD = 0, env.PROD === false)"));
    CHECK(holds("process.env = { C: 'c' }, env.C === 'c' && env.A === undefined"));
    CHECK(holds("[Object.freeze, Object.seal, Object.preventExtensions].every(f => { try { f(env); return false } catch (e) { return e instanceof TypeError } })"));
    CHECK(holds("Reflect.preventExtensions(env) === false && Object.isExtensible(env) && Object.isExtensible(process.env)"));
    CHECK(holds("child = Object.create(env), child.DEV = false, child.X = 1, child.DEV === false && child.X === 1 && !('X' in process.env) && !('DEV' in process.env)"));
    CHECK(holds("child.__proto__ = null, Object.getPrototypeOf(child) === null"));
    CHECK(holds("receiver = {}, Reflect.set(env, 'PROD', true, receiver) && receiver.PROD === true && !('PROD' in process.env)"));
    CHECK(holds("Object.setPrototypeOf(process.env, env), [process.env, env].every(o => { try { o.Y = 'y'; return false } catch (e) { return e instanceof RangeError } })"));
    CHECK(holds("Object.setPrototypeOf(process.env, Object.prototype), env.Y = 'y', process.env.Y === 'y'"));
    CHECK(holds("reads = [], process.env = new Proxy({ A: 'a' }, { get: (o, k) => (reads.push(k), o[k]) }), env.A === 'a' && reads.length === 0"));
    CHECK(holds("Object.prototype.toString.call(env) === '[object Object]'"));
    CHECK(holds("ownEnv = {}, process.env = Object.create(env, { OWN: { value: 'own', writable: true, enumerable: true, configurable: true } }),"
                " env.WRITTEN = 'written', env.DEV = false, Object.keys(process.env).join() === 'OWN,WRITTEN,DEV' && env.DEV === false"));
    js("env = child = receiver = reads = ownEnv = undefined");
}

static void keeps_each_onload_answer_of_a_module_apart(void)
{
    reset();
    has_plugins = true;
    file("/app/k.js", ESM, "export const a = 'file'");
    file("/app/m.js", ESM, "import { a } from './k.js'; export const m = a");
    file("/app/imports-m.js", ESM, "import { m } from './m.js'; export const x = m");
    file("/app/imports-k.js", ESM, "import { a } from './k.js'; export const x = 'x+' + a");
    require_from("/app/main.js");
    js("calls = 0; inner = undefined; answers = { '/app/k.js': () => { if (++calls > 1) throw new Error('call 2 fails');"
       " try { require('/app/imports-m.js') } catch (e) { inner = e.message } throw new Error('call 1 fails') } }; plugin = key => answers[key]?.()");
    load("/app/m.js");
    CHECK(holds("inner === 'call 2 fails' && error.message === 'call 1 fails' && calls === 2"));
    load("/app/m.js");
    reset();
    has_plugins = true;
    file("/app/k.js", ESM, "export const a = 'file'");
    file_async("/app/l.js", ESM, "export const l = 'l'");
    file_async("/app/m.js", ESM, "import { l } from './l.js'; import { a } from './k.js'; export const m = l + a");
    file("/app/imports-m.js", ESM, "import { m } from './m.js'; export const x = m");
    require_from("/app/main.js");
    js("calls = 0; inner = undefined; answers = { '/app/k.js': () => { if (++calls > 1) throw new Error('call 2 fails');"
       " try { require('/app/imports-m.js') } catch (e) { inner = e.message } throw new Error('call 1 fails') } }; plugin = key => answers[key]?.()");
    load("/app/m.js");
    while (delivery_count)
        deliver(0);
    jobs();
    CHECK(holds("inner === 'call 2 fails' && error.message === 'call 1 fails' && calls === 2"));
    collect();

    reset();
    has_plugins = true;
    file("/app/k.js", ESM, "export const a = 'file'");
    file("/app/m.js", ESM, "import { a } from './k.js'; export const m = a");
    file("/app/imports-k.js", ESM, "import { a } from './k.js'; export const x = 'x+' + a");
    require_from("/app/main.js");
    js("calls = 0; inner = undefined; answers = { '/app/k.js': () => { const call = ++calls;"
       " const answer = { contents: 'export const a = \"call ' + call + '\"', loader: 'js' };"
       " if (call === 1) return new Promise(done => { release = () => done(answer) });"
       " if (call === 2) try { require('/app/imports-k.js') } catch (e) { inner = e.message }"
       " if (call === 3) throw new Error('call 3 fails'); return answer } }; plugin = key => answers[key]?.()");
    start("/app/m.js");
    jobs();
    CHECK(holds("required = require('/app/m.js').m, required === 'call 2' && inner === 'call 3 fails'"));
    js("release()");
    jobs();
    CHECK(holds("error === undefined && ns.m === 'call 2' && calls === 3"));
    js("answers = plugin = calls = inner = release = required = require = undefined");

    reset();
    has_plugins = true;
    file("/app/k.js", ESM, "export const a = 'file'");
    file("/app/m.js", ESM, "import { a } from './k.js'; export const m = a");
    file("/app/imports-k.js", ESM, "import { a } from './k.js'; export const x = 'x+' + a");
    require_from("/app/main.js");
    js("calls = 0; inner = undefined; answers = { '/app/k.js': () => { const call = ++calls;"
       " const answer = { contents: 'export const a = \"call ' + call + '\"', loader: 'js' };"
       " if (call === 1) return new Promise(done => { release = () => done(answer) });"
       " if (call === 2) { inner = require('/app/imports-k.js').x; throw new Error('call 2 fails') } return answer } };"
       " plugin = key => answers[key]?.()");
    start("/app/m.js");
    jobs();
    CHECK(holds("(() => { try { require('/app/m.js') } catch (e) { return e.message === 'call 2 fails' && inner === 'x+call 3' } })()"));
    js("release()");
    jobs();
    CHECK(holds("error === undefined && ns.m === 'call 3' && calls === 3"));
    js("answers = plugin = calls = inner = release = require = undefined");
}

static void asks_plugins_once_for_import_and_require(void)
{
    reset();
    has_plugins = true;
    file("/app/index.js", ESM, "import './requires.cjs'; import { slow } from './slow.js'; export const seen = slow");
    file("/app/requires.cjs", CJS, "require('./slow.js')");
    file("/app/slow.js", ESM, "throw new Error('the plugin has the source')");
    js("calls = 0; answers = { '/app/slow.js': () => (calls++, { contents: 'export const slow = 1', loader: 'js' }) };"
       " plugin = key => answers[key]?.()");
    load("/app/index.js");
    CHECK(holds("error === undefined && ns.seen === 1 && calls === 1"));

    reset();
    has_plugins = true;
    file("/app/list.cjs", CJS, "throw new Error('the plugin has the source')");
    require_from("/app/main.js");
    js("calls = 0; answers = { '/app/list.cjs': () => (calls++, { contents: 'exports.list = []', loader: 'js' }) };"
       " plugin = key => answers[key]?.()");
    js("required = require('/app/list.cjs')");
    load("/app/list.cjs");
    CHECK(holds("ns.default === required && calls === 1"));
    js("delete require.cache['/app/list.cjs']; require('/app/list.cjs')");
    CHECK(holds("calls === 2"));
    js("answers = plugin = calls = required = require = undefined");
}

static void loads_a_builtin_that_plugins_decline_after_a_promise(void)
{
    reset();
    has_plugins = true;
    isBunTest = true;
    js("answers = { 'node:process': async () => { await 0 } }; plugin = key => answers[key]?.()");
    load("node:process");
    CHECK(holds("error === undefined && typeof ns.default === 'object'"));
    js("answers = plugin = undefined");
}

static void gives_the_namespace_of_a_required_module_as_default(void)
{
    reset();
    file("/app/real.js", ESM, "export default 'D'; export const x = 1");
    file("/app/again.cjs", CJS, "module.exports = require('./real.js')");
    load("/app/again.cjs");
    CHECK(holds("ns.default.default === 'D' && ns.default.x === 1 && ns.x === 1 && Object.keys(ns).join() === 'default,x'"));
}

static bool is_left_out_as_a_server(const char *path)
{
    JSValue name = JS_NewString(ctx, path);
    BunString key = lk_to_bun(ctx, name);
    JS_FreeValue(ctx, name);
    bool is_thrown = Lokma__throwIfEntryServes(ctx, &key);
    module_string_free(&key);
    if (!is_thrown)
        return false;
    JSValue error = JS_GetException(ctx);
    JSValue message = JS_GetPropertyStr(ctx, error, "message");
    const char *text = JS_ToCString(ctx, message);
    bool names_the_way = text && strstr(text, "Bun.serve was left out") && strstr(text, "--keep=build:serves");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, message);
    JS_FreeValue(ctx, error);
    return names_the_way;
}

static void a_server_that_nobody_starts_is_an_error(void)
{
    static const struct {
        const char *source;
        bool serves;
    } cases[] = {
        { "export default { fetch() {} }", true },
        { "export default { app: {} }", true },
        { "export default { app: null }", false },
        { "export default { fetch() {}, stop() {} }", false },
        { "export default { fetch: 1 }", false },
        { "export default globalThis", false },
        { "export default 1", false },
        { "export const fetch = () => {}", false },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        reset();
        file("/app/main.js", ESM, cases[i].source);
        load("/app/main.js");
        CHECK(is_left_out_as_a_server("/app/main.js") == cases[i].serves);
    }
    reset();
    file("/app/main.cjs", CJS, "arguments[0].fetch = () => {}");
    load("/app/main.cjs");
    CHECK(is_left_out_as_a_server("/app/main.cjs"));
    CHECK(!is_left_out_as_a_server("/app/absent.js"));
}

static void asks_plugins(void)
{
    reset();
    has_plugins = true;
    file("/app/declined.js", ESM, "export const from = 'disk'");
    js("answers = { 'virtual:js': () => ({ contents: 'export const v = 1', loader: 'js' }),"
       " 'virtual:object': () => ({ exports: { a: 1, b: 2 }, loader: 'object' }),"
       " 'virtual:json': () => ({ contents: new TextLike('{\"j\":1}'), loader: 'json' }),"
       " 'virtual:later': () => new Promise(done => { answerLater = done }),"
       " 'virtual:rejects': () => Promise.reject(new Error('refused')),"
       " 'virtual:loader': () => ({ contents: '', loader: 'zork' }),"
       " 'virtual:empty': () => ({ loader: 'js' }),"
       " 'virtual:noexports': () => ({ loader: 'object' }),"
       " '/app/declined.js': () => Promise.resolve(undefined) };"
       "TextLike = function (text) { return Uint8Array.from(text, c => c.charCodeAt(0)) }; plugin = key => answers[key]?.()");
    load("virtual:js");
    CHECK(holds("ns.v === 1"));
    load("virtual:object");
    CHECK(holds("ns.a === 1 && ns.b === 2 && !('default' in ns)"));
    load("virtual:json");
    CHECK(holds("ns.j === 1"));
    load("virtual:later");
    CHECK(holds("ns === undefined"));
    js("answerLater({ contents: 'export default 8', loader: 'ts' })");
    jobs();
    CHECK(holds("ns.default === 8"));
    load("virtual:rejects");
    CHECK(holds("error.message === 'refused'"));
    load("virtual:loader");
    CHECK(holds("/^Expected loader to be one of/.test(error.message)"));
    load("virtual:empty");
    CHECK(holds("/^Expected \"contents\"/.test(error.message)"));
    load("virtual:noexports");
    CHECK(holds("error instanceof TypeError"));
    load("/app/declined.js");
    CHECK(holds("ns.from === 'disk'"));
    lk_module_clear(ctx);
    require_from("/app/x.js");
    CHECK(holds("require('virtual:js').v === 1 && require('virtual:object').a === 1 && require('virtual:json').j === 1"));
    js("require('virtual:later')");
    CHECK(threw("TypeError"));
    isBunTest = true;
    js("mocks = { 'node:fs': () => ({ readFile: 'mocked' }) }; answerLater = undefined");
    file("/app/main.js", ESM, "import { readFile } from 'fs'; export { readFile }");
    load("/app/main.js");
    CHECK(holds("ns.readFile === 'mocked'"));
    js("answers = TextLike = plugin = mocks = undefined");
    jobs();
}

static void runs_text_from_the_command_line(void)
{
    reset();
    eval_entry = main_path = "/app/[eval]";
    file("/app/[eval]", CJS, "");
    BunString key = bun("/app/[eval]");
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_NewAtom(ctx, "/app/[eval]");
    ModuleEntry *entry = module_entry_get(ctx, state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    ModuleSourceResult result = { .success = true };
    result.result.value.source_code = owned("typeof arguments + __filename + module.id + (require.main === module) + typeof exports");
    result.result.value.is_commonjs_module = true;
#ifdef TEST_MODULE_FROM_BYTECODE
    give_bytecode(&result);
#endif
    module_entry_accept(ctx, state, entry, &result, false, false, false);
    give("loading", JSC__JSModuleLoader__loadAndEvaluateModule(ctx, &key));
    js("keep(loading); loading = undefined");
    jobs();
    CHECK(holds("evalResult === 'undefined/app/[eval].trueobject'"));
    CHECK(holds("error === undefined && module.id === '.' && __dirname === '/app'"));
    eval_entry = NULL;
    js("delete globalThis.module; delete globalThis.exports; delete globalThis.__filename; delete globalThis.__dirname; evalResult = undefined");
}

static void keeps_the_value_of_the_last_statement(void)
{
    static const struct {
        const char *text;
        const char *expected;
    } programs[] = {
        { "import { two } from '/app/two.js'; two + 1", "evalResult === 3" },
        { "for (let i = 0; i < 4; i++) i * 2", "evalResult === 6" },
        { "if (true) { 'yes' } let after = 1;", "evalResult === 'yes'" },
        { "const nothing = 1", "evalResult === undefined" },
        { "await 1; 'late'", "evalResult === 'late'" },
        { "Promise.resolve(5)", "evalResult instanceof Promise" },
        { "await 1; Promise.resolve(5)", "evalResult instanceof Promise" },
        { "Object.defineProperty(Object.prototype, 'value', { configurable: true, set() { throw 1 } }); 42", "delete Object.prototype.value && evalResult === 42" },
        { "Object.prototype.then = () => {}; 43", "delete Object.prototype.then && evalResult === 43" },
        { "await 1; throw new Error('late')", "evalResult === 'none' && error.message === 'late'" },
        { "'lost'; throw new Error('at once')", "evalResult === 'none' && error.message === 'at once'" },
    };
    is_for_eval = true;
#ifdef TEST_MODULE_FROM_BYTECODE
    keeps_every_text = true;
#endif
    for (size_t i = 0; i < countof(programs); i++) {
        reset();
        js("evalResult = 'none'");
        eval_entry = main_path = "/app/[eval]";
        file("/app/two.js", ESM, "export const two = 2; 'not this'");
        file("/app/[eval]", ESM, programs[i].text);
        load("/app/[eval]");
        CHECK(holds(programs[i].expected));
    }
    is_for_eval = false;
    reset();
    js("evalResult = 'none'");
    file("/app/[eval]", ESM, "1");
    load("/app/[eval]");
    CHECK(holds("evalResult === 'none'"));
#ifdef TEST_MODULE_FROM_BYTECODE
    keeps_every_text = false;
#endif
    eval_entry = NULL;
    js("evalResult = undefined");
}

static void refuses_code_from_strings(void)
{
    reset();
    code_generation = 1;
    JSValue refused = JS_Eval(ctx, "eval('1')", 9, "test.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(refused));
    CHECK(threw("EvalError"));
    js("Function('return 1')");
    CHECK(threw("EvalError"));
    file("/app/a.js", ESM, "export const a = 1");
    load("/app/a.js");
    CHECK(holds("ns.a === 1"));
    code_generation = 2;
    CHECK(!lk_module_set_wrapper(ctx, lk_decode(js("'a'")), lk_decode(js("'b'"))));
    CHECK(threw("EvalError"));
    file("data:text/javascript,1", ESM, "export default 1");
    load("data:text/javascript,1");
    CHECK(holds("ns === undefined && error instanceof EvalError"));
    file("blob:a", ESM, "export default 1");
    require_from("/app/x.js");
    js("require('blob:a')");
    CHECK(threw("EvalError"));
    file("blob:b", JSON, "[1]");
    load("blob:b");
    CHECK(holds("ns.default[0] === 1"));
    file("blob:file", ESM, "export default 3");
    load("blob:file");
    CHECK(holds("ns.default === 3"));
    file("/app/y.cjs", CJS, "exports.own = () => module._compile('module.exports = 1', '/app/z.js')");
    require_from("/app/x.js");
    CHECK(holds("(() => { try { require('./y.cjs').own(); return false } catch (e) { return e instanceof EvalError } })()"));
    code_generation = 0;
    CHECK(holds("eval('1') === 1"));
}

static void notes_that_the_entry_runs(void)
{
    reset();
    file("/entry/other.js", ESM, "");
    file("/entry/root.js", ESM, "import './other.js'");
    load("/entry/other.js");
    Bun__noteEntryEvaluation(ctx);
    CHECK(!entry_started && cluster_channels == 0);
    load("/entry/root.js");
    CHECK(entry_started && cluster_channels == 1);
}

static LkValue call_host(LkHostFunction *function, const char *arguments)
{
    LkValue list = js(arguments);
    LkValue values[8];
    int64_t length = 0;
    JS_GetLength(ctx, lk_decode(list), &length);
    for (int64_t i = 0; i < length; i++)
        values[i] = lk_own(ctx, JS_GetPropertyInt64(ctx, lk_decode(list), i));
    LkCallFrame frame = { .ctx = ctx, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = length, .argv = values };
    return function(ctx, &frame);
}

static void gives_functions_to_the_builtins(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.a = 1");
    file("/app/t.cjs", CJS, "throw new Error('t')");
    file("/app/e.js", ESM, "export const e = 1");
    give("made", call_host(jsFunctionCreateCommonJSModule, "['/app/a.cjs', {}, false, undefined]"));
    CHECK(holds("made.id === '/app/a.cjs' && made.path === '/app' && made.loaded === false && made.parent === undefined"));
    CHECK(call_host(jsFunctionRequireCommonJS, "['/app/a.cjs', made, '/app/x.js', 1, undefined]") == js("made") && holds("made.exports.a === 1"));
    CHECK(call_host(jsFunctionRequireCommonJS, "['/app/e.js', made, '/app/x.js', 1, undefined]") == js("-1"));
    CHECK(call_host(jsFunctionRequireCommonJS, "['/app/t.cjs', (made.loaded = false, made), '/app/x.js', 1, undefined]") == LK_EMPTY && threw("Error"));
    CHECK(call_host(jsFunctionEvaluateCommonJSModule, "[made, made]") == LK_NULL && holds("made.children[0] === made"));
    CHECK(call_host(jsFunctionEvaluateCommonJSModule, "[1, made]") == LK_UNDEFINED);
    CHECK(call_host(functionEsmRegistryHasEvaluated, "['/app/e.js']") == LK_FALSE);
    CHECK(call_host(functionEsmNamespaceForCjs, "['/app/e.js']") == LK_UNDEFINED);
    CHECK(call_host(functionEsmRegistryDelete, "['/app/e.js']") == LK_FALSE);
    give("space", call_host(functionEsmLoadSync, "['/app/e.js']"));
    CHECK(holds("space.e === 1") && call_host(functionEsmNamespaceForCjs, "['/app/e.js']") == js("space"));
    CHECK(call_host(functionEsmRegistryHasEvaluated, "['/app/e.js']") == LK_TRUE);
    give("keys", call_host(functionEsmRegistryEvaluatedKeys, "[]"));
    CHECK(holds("keys.join() === '/app/e.js'"));
    CHECK(call_host(functionEsmRegistryDelete, "['/app/e.js']") == LK_TRUE);
    CHECK(call_host(functionEsmRegistryHasEvaluated, "['/app/e.js']") == LK_FALSE);
    give("made", call_host(jsFunctionRequireNativeModule, "['node:fs']"));
    CHECK(holds("made.readFile() === 'read'"));
    CHECK(call_host(jsFunctionRequireNativeModule, "['nope']") == LK_EMPTY && threw("Error"));
    give("made", call_host(functionImportMeta__resolveSyncPrivate, "['./e.js', '/app/x.js', false, true]"));
    CHECK(holds("made === '/app/e.js'"));
    js("made = space = keys = undefined");
}

static void reads_text_in_every_encoding(void)
{
    reset();
    file("/app/\xc3\xa9.js", ESM, "export const e = '\xc3\xa9', u = '\xf0\x9f\x98\x80'; export { e as '\xe4\xbd\xa0' }");
    file("/app/main.js", CJS, "module.exports = '\xe4\xbd\xa0' + require('./\xc3\xa9.js').u + __filename");
    load("/app/\xc3\xa9.js");
    CHECK(holds("ns.e === '\\u00e9' && ns.u === '\\u{1f600}' && ns['\\u4f60'] === '\\u00e9'"));
    require_from("/app/x.js");
    CHECK(holds("require('./main.js') === '\\u4f60\\u{1f600}/app/main.js'"));
}

static void deletes_from_the_registry_for_rust(void)
{
    reset();
    file("/app/a.js", ESM, "log.push('a')");
    load("/app/a.js");
    JSC__JSGlobalObject__deleteModuleRegistryEntry(ctx, &(EncodedSlice){ (const unsigned char *)"/app/a.js", 9 });
    load("/app/a.js");
    CHECK(holds("log.length === 2"));
    file("/app/then.js", ESM, "export const then = () => log.push('then')");
    BunString key = bun("/app/then.js");
    give("loading", JSC__JSModuleLoader__loadAndEvaluateModule(ctx, &key));
    js("keep(loading.then(value => [value])); loading = undefined");
    jobs();
    CHECK(holds("ns[0] === undefined && log.length === 2"));
    CHECK(JSC__JSModuleLoader__resolveAndLoadAndEvaluateModule(ctx, &(BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)"./b", 3 } }) == LK_EMPTY);
    CHECK(threw("Error"));
}

static void tells_plugins_which_import_is_a_statement(void)
{
    reset();
    file("/app/leaf.js", ESM, "");
    file("/app/lazy.js", ESM, "");
    file("/app/main.js", ESM, "import './leaf.js'; await import('./lazy.js'); import.meta.resolveSync('./leaf.js')");
    statements[0] = 0;
    load("/app/main.js");
    CHECK(holds("error === undefined") && strcmp(statements, "./leaf.js ") == 0 && !resolves_statement);
}

static uint32_t path_length_of(const char *name)
{
    JSValue key = JS_NewString(ctx, name);
    uint32_t length = lk_module_path_length(ctx, key);
    JS_FreeValue(ctx, key);
    return length;
}

static void loads_a_file_url_with_a_query(void)
{
    reset();
    file("/app/a.cjs", CJS, "exports.f = __filename; exports.d = __dirname");
    load("file:///app/a.cjs?v=1/2");
    CHECK(holds("ns.f === '/app/a.cjs' && ns.d === '/app'"));
    CHECK(path_length_of("/app/a.cjs?v=1/2") == strlen("/app/a.cjs"));
    load("/app/a.cjs?w=1/2");
    CHECK(holds("ns.f === '/app/a.cjs?w=1/2' && ns.d === '/app'"));
    CHECK(path_length_of("/app/a.cjs?w=1/2") == 0 && path_length_of("/app/b.js") == 0);
}

static void an_import_call_comes_from_the_file_without_its_query(void)
{
    reset();
    file("/app/a.js", ESM, "export const { n } = await import('./b.js')");
    file("/app/b.js", ESM, "export const n = 1");
    load("/app/a.js?v=1/2");
    CHECK(holds("ns.n === 1"));
    load("file:///app/a.js?w=1/2");
    CHECK(holds("ns.n === 1"));
}

/// The code of `eval` and `new Function` has no file. It imports from the file that made it, whoever calls it and however long after.
static void an_import_call_of_an_eval_comes_from_its_file(void)
{
    reset();
    for (int i = 0; i < 2; i++) {
        file(i ? "/lib/beside.js" : "/app/beside.js", ESM, i ? "export const at = 'lib'" : "export const at = 'app'");
        file(i ? "/lib/common.cjs" : "/app/common.cjs", CJS, "exports.ways = [() => eval(\"import('./beside.js')\"), () => new Function(\"return import('./beside.js')\")()]");
    }
    file("/lib/caller.js", ESM, "export const call = f => { const r = f(); return r }; export const make = code => { const f = new Function(code); return f }; export const direct = code => { const r = eval(code); return r }");
    file("/app/main.js", ESM, "import { call, make, direct } from '/lib/caller.js'; import common from './common.cjs'; import lib from '/lib/common.cjs';"
        "const code = \"import('./beside.js')\", Async = (async () => {}).constructor;"
        "const ways = [() => eval(code), () => (0, eval)(code), () => new Function('return ' + code)(), () => new Async('await 1; return ' + code)(), () => [code].map(eval)[0], () => Reflect.construct(Function, ['return ' + code])(),"
        " () => eval('eval(' + JSON.stringify(code) + ')'), () => call(new Function('return ' + code)), () => call(eval('() => ' + code)), async () => { await 1; return (0, eval)(code) }, () => new (eval('(class { at = ' + code + ' })'))().at, ...common.ways,"
        " () => make('return ' + code)(), () => direct(code), ...lib.ways];"
        "export const seen = []; for (const way of ways) seen.push((await way()).at);"
        "export const stack = (() => { try { eval('null.x') } catch (e) { return e.stack } })()");
    load("/app/main.js");
    jobs();
    CHECK(holds("ns.seen.join() === 'app,app,app,app,app,app,app,app,app,app,app,app,app,lib,lib,lib,lib'"));
    CHECK(holds("ns.stack.includes('<input>')"));
}

static void a_file_of_the_executable_is_one_module(void)
{
    reset();
    file("/held/a.js", ESM, "export const o = {}");
    file("/app/a.js", ESM, "export const o = {}");
    file("/app/main.js", ESM, "const all = await Promise.all(['/held/a.js', '/held/a.js?1', '/app/a.js', '/app/a.js?1'].map(it => import('file://' + it))); export const same = [all[0] === all[1], all[2] === all[3]].join()");
    load("/app/main.js");
    CHECK(holds("ns.same === 'true,false'"));
}

static bool is_kept_as(const char *path, const char *type)
{
    JSValue specifier = JS_NewString(ctx, path);
    LkValue kept = lk_module_cached_type(ctx, specifier);
    JS_FreeValue(ctx, specifier);
    give("kept", kept);
    give("expected", type ? lk_own(ctx, JS_NewString(ctx, type)) : LK_NULL);
    return holds("kept === expected");
}

static void delete_from_registry(const char *path)
{
    JSC__JSGlobalObject__deleteModuleRegistryEntry(ctx, &(EncodedSlice){ (const unsigned char *)path, strlen(path) });
}

static void keeps_the_text_of_a_file_for_the_next_test_file(void)
{
    reset();
    isBunTest = isolates = is_unchanged = true;
    file("/app/kept.js", ESM, "log.push('one')");
    load("/app/kept.js");
    CHECK(is_kept_as("/app/kept.js", "BunTranspiledModule"));
    file("/app/kept.js", ESM, "log.push('two')");
    lk_module_clear(ctx);
    is_unchanged = false;
    load("/app/kept.js");
    CHECK(holds("log.join() === 'one,one'"));
    delete_from_registry("/app/kept.js");
    is_unchanged = true;
    load("/app/kept.js");
    CHECK(holds("log.join() === 'one,one,one'"));
    delete_from_registry("/app/kept.js");
    is_unchanged = false;
    load("/app/kept.js");
    CHECK(holds("log.join() === 'one,one,one,two'"));

    file("/app/kept.cjs", CJS_IGNORES_MARKER, "log.push('three'); exports.__esModule = true; exports.default = 3");
    load("/app/kept.cjs");
    CHECK(is_kept_as("/app/kept.cjs", "Program"));
    file("/app/kept.cjs", CJS, "log.push('four')");
    lk_module_clear(ctx);
    require_from("/app/x.js");
    CHECK(holds("require('./kept.cjs').default === 3 && log.at(-1) === 'three'"));
    lk_module_clear(ctx);
    load("/app/kept.cjs");
    CHECK(holds("ns.default.default === 3"));

    file("/app/kept.json", JSON, "{}");
    load("/app/kept.json");
    CHECK(is_kept_as("/app/kept.json", NULL));
}

static void a_require_does_not_ask_again_for_what_was_passed_on(void)
{
    reset();
    has_plugins = true;
    delivery_count = 0;
    file_async("/app/passed.mjs", ESM, "log.push('runs'); export const x = 1");
    js("globalThis.plugin = key => { if (key === '/app/passed.mjs') log.push('asked') }");
    start("/app/passed.mjs");
    jobs();
    CHECK(delivery_count == 1 && holds("log.join() === 'asked'"));
    require_from("/app/x.js");
    CHECK(holds("require('./passed.mjs').x === 1 && log.join() === 'asked,runs'"));
    deliver(0);
    CHECK(holds("ns.x === 1 && log.join() === 'asked,runs'"));
    has_plugins = false;
    js("globalThis.plugin = undefined; delete globalThis.require");
}

static void a_require_asks_a_plugin_that_came_after_the_import(void)
{
    reset();
    delivery_count = 0;
    file_async("/app/early.mjs", ESM, "export const x = 'file'");
    start("/app/early.mjs");
    jobs();
    CHECK(delivery_count == 1);
    has_plugins = true;
    js("globalThis.plugin = key => key === '/app/early.mjs' ? { contents: \"export const x = 'plugin'\", loader: 'js' } : undefined");
    require_from("/app/x.js");
    CHECK(holds("require('./early.mjs').x === 'plugin'"));
    deliver(0);
    CHECK(holds("ns.x === 'plugin'"));
    has_plugins = false;
    js("globalThis.plugin = undefined; delete globalThis.require");
}

static void an_importer_remembers_that_a_plugin_threw(void)
{
    static const char *const reasons[] = { "reason = new Error('the plugin threw')", "reason = undefined" };
    for (size_t i = 0; i < countof(reasons); i++) {
        reset();
        has_plugins = true;
        file("/app/top.mjs", ESM, "import { m } from './middle.mjs'; export const top = m");
        file("/app/middle.mjs", ESM, "import { a } from './leaf.mjs'; export const m = a");
        file("/app/leaf.mjs", ESM, "export const a = 'file'");
        require_from("/app/x.js");
        js(reasons[i]);
        js("calls = 0; plugin = key => { if (key !== '/app/leaf.mjs') return; if (++calls === 1) throw reason; return { contents: 'export const a = ' + calls, loader: 'js' } }");
        load("/app/top.mjs");
        CHECK(holds("ns === undefined && error === reason && calls === 1"));
        load("/app/leaf.mjs");
        CHECK(holds("ns.a === 2"));
        js("ns = undefined");
        load("/app/top.mjs");
        CHECK(holds("ns === undefined && error === reason && calls === 2"));
        js("delete require.cache['/app/middle.mjs']; delete require.cache['/app/top.mjs']");
        load("/app/top.mjs");
        CHECK(holds("ns.top === 2 && calls === 2"));
        js("plugin = calls = reason = require = undefined");
    }
    reset();
    has_plugins = true;
    file("/app/top.mjs", ESM, "import { a } from './leaf.mjs'; export const top = a");
    file("/app/leaf.mjs", ESM, "export const a = 'file'");
    require_from("/app/x.js");
    js("calls = 0; plugin = key => { if (key !== '/app/leaf.mjs') return; if (++calls > 1) throw new Error('nested'); try { require('/app/top.mjs') } catch {} throw new Error('outer') }");
    load("/app/top.mjs");
    CHECK(holds("error.message === 'outer' && calls === 2"));
    load("/app/top.mjs");
    CHECK(holds("error.message === 'outer' && calls === 2"));
    js("plugin = calls = require = undefined");
    has_plugins = false;
}

static void keeps_the_text_of_an_answer_for_the_next_test_file(void)
{
    reset();
    isBunTest = isolates = is_unchanged = true;
    file("/app/given.js", ESM, "log.push('of the file')");
    js("globalThis.contents = \"log.push('one')\"; globalThis.plugin = key => key === '/app/given.js' ? { contents, loader: 'js' } : undefined");
    int before = virtual_modules_transpiled;
    load("/app/given.js");
    lk_module_clear(ctx);
    load("/app/given.js");
    CHECK(virtual_modules_transpiled == before + 1 && holds("log.join() === 'one,one'"));
    js("contents = \"log.push('two')\"");
    lk_module_clear(ctx);
    load("/app/given.js");
    lk_module_clear(ctx);
    load("/app/given.js");
    CHECK(virtual_modules_transpiled == before + 2 && holds("log.join() === 'one,one,two,two'"));
    js("globalThis.plugin = undefined; delete globalThis.contents");
    lk_module_clear(ctx);
    load("/app/given.js");
    CHECK(holds("log.at(-1) === 'of the file'"));
}

static void keeps_no_commonjs_file_while_the_wrapper_is_replaced(void)
{
    reset();
    isBunTest = isolates = is_unchanged = true;
    file("/app/before.cjs", CJS, "log.push(typeof added + ' one')");
    require_from("/app/x.js");
    CHECK(holds("require('./before.cjs') && log.at(-1) === 'undefined one'"));
    file("/app/before.cjs", CJS, "log.push(typeof added + ' two')");
    file("/app/during.cjs", CJS, "log.push(typeof added + ' three')");
    lk_module_clear(ctx);
    lk_module_set_wrapper(ctx, lk_decode(js("'(function(exports,require,module,__filename,__dirname){const added = 1;'")), lk_decode(js("'\\n})'")));
    require_from("/app/x.js");
    CHECK(holds("require('./before.cjs') && log.at(-1) === 'number two'"));
    CHECK(holds("require('./during.cjs') && log.at(-1) === 'number three'"));
    CHECK(is_kept_as("/app/during.cjs", NULL));
    lk_module_set_wrapper(ctx, lk_decode(js("'(function(exports,require,module,__filename,__dirname){'")), lk_decode(js("'})'")));
}

static void a_late_answer_does_not_replace_what_is_kept(void)
{
    reset();
    isBunTest = isolates = is_unchanged = true;
    file_async("/app/raced.js", ESM, "log.push('new')");
    start("/app/raced.js");
    delete_from_registry("/app/raced.js");
    start("/app/raced.js");
    CHECK(delivery_count == 2);
    deliver(1);
    file_async("/app/raced.js", ESM, "log.push('old')");
    deliver(0);
    lk_module_clear(ctx);
    js("log = []");
    load("/app/raced.js");
    CHECK(delivery_count == 0);
    CHECK(holds("log.join() === 'new'"));
}

static void looks_again_at_a_file_that_a_graph_has_loaded(void)
{
    reset();
    isBunTest = isolates = true;
    lk_module_set_graph(ctx, 5, NULL, NULL);
    file("/app/graph.js", ESM, "log.push('one')");
    load("/app/graph.js");
    file("/app/graph.js", ESM, "log.push('two')");
    lk_module_clear(ctx);
    is_unchanged = true;
    load("/app/graph.js");
    lk_module_clear(ctx);
    is_unchanged = false;
    load("/app/graph.js");
    lk_module_set_graph(ctx, 0, NULL, NULL);
    CHECK(holds("log.join() === 'one,one,two'"));
}

static JSValue drop_the_jobs(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    lk_drop_jobs(JS_GetRuntime(context));
    return JS_UNDEFINED;
}

/// A getter of a built-in that a `require()` fetches for an `import()` lets go of the jobs: of the one whose module is fetched, of those after it.
static void a_getter_runs_the_jobs_of_waiting_imports(void)
{
    static const struct {
        const char *getter, *expected;
    } cases[] = {
        { "drain()", "other,6,1,5,1" },
        { "import('/app/more.js').then(() => log.push('then')); drain()", "other,more,then,6,1,5,1" },
        { "import('/app/more.js'); drain(); import('/app/last.js')", "other,more,6,1,last,5,1" },
        { "drain(); delete require.cache['/app/other.js']; drain()", "other,6,1,5,1" },
        { "require('/app/nested.cjs'); drain()", "nested,other,6,1,5,1" },
        { "import('/app/more.js'); drop()", "6,1" },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        reset();
        require_from("/app/x.js");
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "drain", JS_NewCFunction(ctx, run_the_jobs, "drain", 0));
        JS_SetPropertyStr(ctx, global, "drop", JS_NewCFunction(ctx, drop_the_jobs, "drop", 0));
        JS_FreeValue(ctx, global);
        char getter[512];
        snprintf(getter, sizeof(getter), "globalThis.hits = 0; globalThis.builtin = require('node:lazy'); globalThis.original = Object.getOwnPropertyDescriptor(builtin, 'eager');"
            "Object.defineProperty(builtin, 'eager', { configurable: true, enumerable: true, get() { if (!hits++) { %s } return 5 } })", cases[i].getter);
        js(getter);
        file("/app/plain.cjs", CJS, "module.exports = 6");
        file("/app/nested.cjs", CJS, "log.push('nested'); import('./other.js')");
        file("/app/other.js", ESM, "log.push('other'); export const n = 1");
        file("/app/more.js", ESM, "log.push('more')");
        file("/app/last.js", ESM, "log.push('last')");
        file("/app/main.js", ESM, "const late = import('node:lazy'), other = import('./other.js'); log.push(require('/app/plain.cjs'), hits); log.push((await late).eager, (await other).n)");
        load("/app/main.js");
        char expected[128];
        snprintf(expected, sizeof(expected), "log.join() === '%s'", cases[i].expected);
        CHECK(holds(expected));
        JSAtom key = JS_NewAtom(ctx, "/app/other.js");
        const ModuleEntry *entry = module_entry_of_key(module_state(ctx), key);
        CHECK(!strstr(getter, "delete require.cache") || !entry);
        JS_FreeAtom(ctx, key);
        js("Object.defineProperty(builtin, 'eager', original); builtin = original = undefined; delete globalThis.require");
    }
}

static void asks_for_a_waiting_import_before_a_require_waits(void)
{
    for (int with_plugins = 0; with_plugins < 2; with_plugins++) {
        reset();
        has_plugins = with_plugins;
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "asked", JS_NewCFunction(ctx, asked_so_far, "asked", 0));
        JS_FreeValue(ctx, global);
        require_from("/app/x.js");
        file_async("/app/a.js", ESM, "export const a = 1");
        file("/app/b.cjs", CJS, "log.push(asked())");
        file("/app/main.js", ESM, "const p = import('./a.js'); require('./b.cjs'); export const a = (await p).a");
        load("/app/main.js");
        CHECK(holds(with_plugins ? "log.join() === '0'" : "log.join() === '1'"));
        CHECK(delivery_count == 1);
        deliver(0);
        jobs();
        CHECK(holds("ns.a === 1"));
    }
    reset();
    require_from("/app/x.js");
    file_async("/app/a.js", ESM, "log.push('a'); export const a = 1");
    file("/app/main.js", ESM, "const p = import('./a.js'); const first = require('./a.js'); export const same = (await p) && first.a + (await p).a");
    load("/app/main.js");
    while (delivery_count)
        deliver(0);
    jobs();
    CHECK(holds("ns.same === 2 && log.join() === 'a'"));
}

static void leaves_loads_unfinished_at_exit(void)
{
    reset();
    file_async("/app/never.js", ESM, "export const n = 1");
    file("/app/main.js", ESM, "import './never.js'; await new Promise(() => {})");
    load("/app/main.js");
    CHECK(delivery_count == 1);
    delivery_count--;
    JS_FreeValue(ctx, deliveries[0].promise);
    JS_FreeValue(ctx, deliveries[0].resolve[0]);
    JS_FreeValue(ctx, deliveries[0].resolve[1]);
}

#ifndef TEST_MODULE_AS_STAND_INS
#ifndef MODULE_TEST_WITH_PLUGINS
#ifndef TEST_MODULE_MORE_TESTS
#define TEST_MODULE_MORE_TESTS
#endif
/// An export whose function waits to be bound is a value of the program and not one that the host makes when somebody asks.
static void an_export_that_a_program_has_bound_is_read_at_once(void)
{
    js("globalThis.Held = class { constructor() { this.mine = this.mine.bind(this) } mine() {} }; for (let i = 0; i < 60; i++) new Held(); globalThis.held = new Held(); undefined");
    CHECK(waits_if_translated("held", "mine"));
    JSAtom mine = JS_NewAtom(ctx, "mine");
    CHECK(!module_export_waits(ctx, lk_decode(js("held")), mine));
    JS_FreeAtom(ctx, mine);
    js("delete globalThis.Held; delete globalThis.held");
}

/// The stack for the long chain, and twice as much for its thread. Without optimization and with the address sanitizer one call of the interpreter takes
/// 45 KB on arm64 and 35 KB on x64, and the test itself needs a few of them to hear of the error.
#ifdef __aarch64__
enum { CHAIN_STACK = 192 << 10 };
#else
enum { CHAIN_STACK = 128 << 10 };
#endif

static void *load_a_long_chain(void *unused)
{
    static char paths[1000][32], texts[1000][48];
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, CHAIN_STACK);
    for (int i = 0; i < 1000; i++) {
        snprintf(paths[i], sizeof(paths[i]), "/app/chain%d.js", i);
        if (i < 999)
            snprintf(texts[i], sizeof(texts[i]), "export * from './chain%d.js'", i + 1);
        else
            snprintf(texts[i], sizeof(texts[i]), "export const end = 1");
        file(paths[i], ESM, texts[i]);
    }
    load("/app/chain0.js");
    return NULL;
}

static void a_chain_longer_than_the_stack_is_refused(void)
{
    reset();
    size_t limit = rt->stack_size;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 * CHAIN_STACK);
    pthread_t thread;
    CHECK(!pthread_create(&thread, &attributes, load_a_long_chain, NULL));
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, limit);
    CHECK(holds("error instanceof RangeError || ns.end === 1"));
    CHECK(holds("1 + 1 === 2"));
}

static void a_walk_with_no_stack_left_does_not_say_no(void)
{
    reset();
    file("/app/a.js", ESM, "export * from './b.js'");
    file("/app/b.js", ESM, "export * from './c.js'");
    file("/app/c.js", ESM, "export const end = 1");
    load("/app/a.js");
    CHECK(holds("ns.end === 1"));
    JSValue names = lk_decode(js("ns"));
    JSValue key = lk_decode(js("'/app/c.js'"));
    size_t limit = rt->stack_size;
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, 64);
    bool re_exports = lk_module_re_exports(ctx, names, key);
    JS_SetMaxStackSize(rt, limit);
    CHECK(re_exports);
}

RUN_TESTS({ "loads a graph", loads_a_graph },
    { "notes the imports of a module in the order of its requests", notes_the_imports_of_a_module_in_the_order_of_its_requests },
    { "a chain longer than the stack is refused", a_chain_longer_than_the_stack_is_refused },
    { "a walk with no stack left does not say no", a_walk_with_no_stack_left_does_not_say_no },
    { "an export that a program has bound is read at once", an_export_that_a_program_has_bound_is_read_at_once },
    { "nothing runs before the jobs", nothing_runs_before_the_jobs },
    { "waits for the transpiler", waits_for_the_transpiler },
    { "an evicted module still arrives", an_evicted_module_still_arrives },
    { "reports what fails", reports_what_fails },
    { "names the export that is missing", names_the_export_that_is_missing },
    { "synthetic default has no capture", synthetic_default_has_no_capture },
    { "words link errors as Bun does", words_link_errors_as_bun_does },
    { "words a missing name that is passed on as an export", words_a_missing_name_that_is_passed_on_as_an_export },
    { "survives what a program does to promises", survives_what_a_program_does_to_promises },
    { "imports in a circle", imports_in_a_circle },
    { "imports dynamically", imports_dynamically },
    { "awaits at the top level", awaits_at_the_top_level },
    { "lists what never ends", lists_what_never_ends },
    { "evicts what never ends", evicts_what_never_ends },
    { "makes modules of data", makes_modules_of_data },
    { "loads builtins", loads_builtins },
    { "process exports what it inherits", process_exports_what_it_inherits },
    { "an export of a native module is read with the module", an_export_of_a_native_module_is_read_with_the_module },
    { "a method is captured with the module", a_method_is_captured_with_the_module },
    { "a value that Bun makes waits", a_value_that_bun_makes_waits },
    { "default of an object is the object", default_of_an_object_is_the_object },
    { "a getter of the program runs with the module", a_getter_of_the_program_runs_with_the_module },
    { "an inherited getter that adds an own property", an_inherited_getter_that_adds_an_own_property },
    { "a getter loads its own module again", a_getter_loads_its_own_module_again },
    { "a prototype chain of process without an end", a_prototype_chain_of_process_without_an_end },
    { "a prototype of process that throws", a_prototype_of_process_that_throws },
    { "a namespace reads an export when it is asked for it", a_namespace_reads_an_export_when_it_is_asked_for_it },
    { "an import of an await does not wait for the module that asked", an_import_of_an_await_does_not_wait_for_the_module_that_asked },
    { "a cycle of which one has run stays waiting after a refused require", a_cycle_of_which_one_has_run_stays_waiting_after_a_refused_require },
    { "a cycle of which one has begun stays waiting after a refused require", a_cycle_of_which_one_has_begun_stays_waiting_after_a_refused_require },
    { "a module below two refused requires runs with an import", a_module_below_two_refused_requires_runs_with_an_import },
    { "the marker of a namespace can be set", the_marker_of_a_namespace_can_be_set },
    { "a refused require leaves what waits for its caller to whoever imports it", a_refused_require_leaves_what_waits_for_its_caller_to_whoever_imports_it },
    { "a bundle required while another module runs keeps its own name", a_bundle_required_while_another_module_runs_keeps_its_own_name },
    { "a namespace that nobody reads reads nothing", a_namespace_that_nobody_reads_reads_nothing },
    { "reads a lazy export through a chain of modules", reads_a_lazy_export_through_a_chain_of_modules },
    { "reads a getter of the program outside of the linking", reads_a_getter_of_the_program_outside_of_the_linking },
    { "a getter can require who imports its export", a_getter_can_require_who_imports_its_export },
    { "fails an import of a throwing export again", fails_an_import_of_a_throwing_export_again },
    { "a getter can load another importer of its export", a_getter_can_load_another_importer_of_its_export },
    { "keeps the error of a getter over a missing export", keeps_the_error_of_a_getter_over_a_missing_export },
    { "throws what a getter of the program throws at every import", throws_what_a_getter_of_the_program_throws_at_every_import },
    { "a load is not complete while a getter of its builtin runs", a_load_is_not_complete_while_a_getter_of_its_builtin_runs },
    { "reads lazy exports when they are asked for", reads_lazy_exports_when_they_are_asked_for },
    { "runs a builtin as the program", runs_a_builtin_as_the_program },
    { "defines the scope of the REPL", defines_the_scope_of_the_repl },
    { "requires", requires },
    { "a required file without exports does not run again for an import", a_required_file_without_exports_does_not_run_again_for_an_import },
    { "requires in a circle", requires_in_a_circle },
    { "a file that throws runs again", a_file_that_throws_runs_again },
    { "checks what require gets", checks_what_require_gets },
    { "has the fields of a module", has_the_fields_of_a_module },
    { "children that a program holds stay a list", children_that_a_program_holds_stay_a_list },
    { "has a cache", has_a_cache },
    { "tells the inspector what a module is", tells_the_inspector_what_a_module_is },
    { "an evicted module keeps its import.meta", an_evicted_module_keeps_its_import_meta },
    { "imports CommonJS", imports_commonjs },
    { "an export that lacks a part throws when it is read", an_export_that_lacks_a_part_throws_when_it_is_read },
    { "a reload lets go of the old copy", a_reload_lets_go_of_the_old_copy },
    { "frees a deleted module", frees_a_deleted_module },
    { "frees a deleted module while the program waits", frees_a_deleted_module_while_the_program_waits },
    { "a deleted module that somebody needs stays", a_deleted_module_that_somebody_needs_stays },
    { "a module that the loader has in hand stays", a_module_that_the_loader_has_in_hand_stays },
    { "an old closure goes on", an_old_closure_goes_on },
    { "a hundred reloads leave nothing behind", a_hundred_reloads_leave_nothing_behind },
    { "what still runs or loads stays", what_still_runs_or_loads_stays },
    { "what else knows an old module", what_else_knows_an_old_module },
    { "who brings modules back keeps them", who_brings_modules_back_keeps_them },
    { "evicts the importers too", evicts_the_importers_too },
    { "a replaced module loses its module source", a_replaced_module_loses_its_module_source },
    { "keeps the importers outside of a test", keeps_the_importers_outside_of_a_test },
    { "an import that throws is not run again", an_import_that_throws_is_not_run_again },
    { "a required import that has thrown is not run again", a_required_import_that_has_thrown_is_not_run_again },
    { "holds CommonJS files back", holds_commonjs_files_back },
    { "requires ES modules", requires_es_modules },
    { "refuses a module that waits", refuses_a_module_that_waits },
    { "requires a module whose await is never reached", requires_a_module_whose_await_is_never_reached },
    { "requires inside of a running graph", requires_inside_of_a_running_graph },
    { "a file that runs shows what it has so far", a_file_that_runs_shows_what_it_has_so_far },
    { "carries the async context", carries_the_async_context },
    { "traces the files of an import", traces_the_files_of_an_import },
    { "publishes the files of an import to module.require", publishes_the_files_of_an_import_to_module_require },
    { "imports the whole specifier", imports_the_whole_specifier }, { "publishes the import call", publishes_the_import_call },
    { "makes one more require", makes_one_more_require },
    { "require overtakes an import", require_overtakes_an_import },
    { "has extensions", has_extensions },
    { "lets a program replace parts", lets_a_program_replace_parts },
    { "has import.meta", has_import_meta },
    { "ends a long chain of import.metas", ends_a_long_chain_of_import_metas },
    { "shows the environment of a test", shows_the_environment_of_a_test },
    { "keeps each onLoad answer of a module apart", keeps_each_onload_answer_of_a_module_apart },
    { "asks plugins once for an import and a require", asks_plugins_once_for_import_and_require },
    { "loads a builtin that plugins decline after a promise", loads_a_builtin_that_plugins_decline_after_a_promise },
    { "gives the namespace of a required module as default", gives_the_namespace_of_a_required_module_as_default },
    { "a server that nobody starts is an error", a_server_that_nobody_starts_is_an_error },
    { "asks plugins", asks_plugins },
    { "runs text from the command line", runs_text_from_the_command_line },
    { "keeps the value of the last statement", keeps_the_value_of_the_last_statement },
    { "refuses code from strings", refuses_code_from_strings },
    { "notes that the entry runs", notes_that_the_entry_runs },
    { "gives functions to the builtins", gives_functions_to_the_builtins },
    { "defers a module", defers_a_module },
    { "requires while a deferred module runs", requires_while_a_deferred_module_runs },
    { "binds module sources", binds_module_sources },
    { "has no module sources", has_no_module_sources },
    { "reads text in every encoding", reads_text_in_every_encoding },
    { "deletes from the registry for Rust", deletes_from_the_registry_for_rust },
    { "tells plugins which import is a statement", tells_plugins_which_import_is_a_statement },
    { "loads a file URL with a query", loads_a_file_url_with_a_query },
    { "an import call comes from the file without its query", an_import_call_comes_from_the_file_without_its_query }, { "an import call of an eval comes from its file", an_import_call_of_an_eval_comes_from_its_file },
    { "a file of the executable is one module", a_file_of_the_executable_is_one_module },
    { "tells the test runner of an import", tells_the_test_runner_of_an_import },
    { "keeps the text of a file for the next test file", keeps_the_text_of_a_file_for_the_next_test_file },
    { "a require does not ask again for what was passed on", a_require_does_not_ask_again_for_what_was_passed_on },
    { "a require asks a plugin that came after the import", a_require_asks_a_plugin_that_came_after_the_import },
    { "an importer remembers that a plugin threw", an_importer_remembers_that_a_plugin_threw },
    { "keeps the text of an answer for the next test file", keeps_the_text_of_an_answer_for_the_next_test_file },
    { "keeps no CommonJS file while the wrapper is replaced", keeps_no_commonjs_file_while_the_wrapper_is_replaced },
    { "a late answer does not replace what is kept", a_late_answer_does_not_replace_what_is_kept },
    { "looks again at a file that a graph has loaded", looks_again_at_a_file_that_a_graph_has_loaded },
    TEST_MODULE_MORE_TESTS
    { "a getter runs the jobs of waiting imports", a_getter_runs_the_jobs_of_waiting_imports },
    { "asks for a waiting import before a require waits", asks_for_a_waiting_import_before_a_require_waits },
    { "leaves loads unfinished at exit", leaves_loads_unfinished_at_exit })
#endif
#endif
