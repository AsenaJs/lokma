#include "../url.h"
#include "../bake.h"
#include "../builtins.h"
#include "../compiled.h"
#include "../left_out.h"
#include "missing_part.h"
#include "../module.h"
#include "../module_live.h"
#include "../module_mock.h"
#include "../plugins.h"
#include "../realm.h"
#include "../webassembly.h"

#ifdef _WIN32
#define MODULE_SEPARATOR '\\'
#define MODULE_PACKAGES "\\node_modules\\"
#else
#define MODULE_SEPARATOR '/'
#define MODULE_PACKAGES "/node_modules/"
#endif

JSValue json_parse(JSContext *ctx, JSValueConst text);
LkValue Bun__Mock__didStartDynamicImport(JSContext *ctx, LkValue import, LkValue key);
LkValue Bun__Mock__didResolveDynamicImport(JSContext *ctx, LkValue import, LkValue key);

#define MODULE_PLACEHOLDER "\x01"
/// `DiagnosticsHook::ModuleRequire` and `ModuleImport` of src/jsc/diagnostics_channel.rs.
#define MODULE_HOOK_REQUIRE 5
#define MODULE_HOOK_IMPORT 6
#define MODULE_WRAPPER_START "(function(exports,require,module,__filename,__dirname){"
#define MODULE_WRAPPER_END "})"
#define MODULE_PROTOTYPE_LIMIT 40000

enum {
    MODULE_TAG_IGNORES_MARKER = 1,
    MODULE_TAG_COMMONJS_PACKAGE = 2,
    MODULE_TAG_ESM = 6,
    MODULE_TAG_JSON = 7,
    MODULE_TAG_EXPORTS_OBJECT = 8,
    MODULE_TAG_EXPORT_DEFAULT_OBJECT = 9,
    MODULE_TAG_CUSTOM_EXTENSION = 10,
    MODULE_TAG_EXPORT_DEFAULT_ONLY = 11,
    MODULE_TAG_BUILTIN = 1 << 9,
};

enum {
    MODULE_LOADER_JSX = 1,
    MODULE_LOADER_JS = 2,
    MODULE_LOADER_TS = 3,
    MODULE_LOADER_TSX = 4,
    MODULE_LOADER_CSS = 5,
    MODULE_LOADER_JSON = 7,
    MODULE_LOADER_JSONC = 8,
    MODULE_LOADER_TOML = 9,
    MODULE_LOADER_NAPI = 11,
    MODULE_LOADER_TEXT = 14,
    MODULE_LOADER_YAML = 19,
    MODULE_LOADER_JSON5 = 20,
    MODULE_LOADER_MD = 21,
    MODULE_LOADER_XML = 22,
    MODULE_LOADER_NONE = 254,
};

enum { MODULE_STACK_TO_FAIL_A_LOAD = 32 * 1024 };

typedef struct ModuleResolvedSource {
    BunString source_code;
    BunString source_url;
    bool is_commonjs_module;
    bool has_module_source;
    uint32_t source_code_hash;
    LkValue cjs_custom_extension;
    LkValue jsvalue_for_export;
    uint32_t tag;
    bool already_bundled;
    bool is_prelinked_module;
    bool depends_on_more_than_source;
    bool is_static;
    struct {
        uint8_t *bytes;
        size_t length;
        bool owned;
        bool persistent;
        uint32_t entry_offset;
    } bytecode;
    void *module_info;
    BunString origin_path;
} ModuleResolvedSource;

typedef struct ModuleSourceResult {
    union {
        ModuleResolvedSource value;
        LkValue error;
    } result;
    bool success;
} ModuleSourceResult;

typedef struct ModuleStringResult {
    union {
        BunString value;
        LkValue error;
    } result;
    bool success;
} ModuleStringResult;

_Static_assert(sizeof(ModuleResolvedSource) == 136 && offsetof(ModuleResolvedSource, has_module_source) == 49 && offsetof(ModuleResolvedSource, is_static) == 79 && offsetof(ModuleResolvedSource, bytecode) == 80 && offsetof(ModuleResolvedSource, module_info) == 104, "the layout of ResolvedSource in src/jsc/ResolvedSource.rs");
_Static_assert(sizeof(ModuleSourceResult) == 144, "the layout of ErrorableResolvedSource in src/jsc/Errorable.rs");
_Static_assert(sizeof(ModuleStringResult) == 32, "the layout of ErrorableString in src/jsc/Errorable.rs");

extern bool isBunTest;

void Zig__GlobalObject__resolve(ModuleStringResult *result, JSContext *ctx, const BunString *specifier, const BunString *referrer, BunString *query);
bool Bun__isESModuleByExtensionOrPackageType(JSContext *ctx, const BunString *path);
void *Bun__transpileFile(void *bun_vm, JSContext *ctx, const BunString *specifier, const BunString *referrer, const BunString *type, ModuleSourceResult *result, bool allow_promise, bool is_commonjs_require, uint8_t force_loader, LkValue module_loader);
bool Bun__transpileVirtualModule(JSContext *ctx, const BunString *specifier, const BunString *referrer, const EncodedSlice *source, uint8_t loader, ModuleSourceResult *result);
bool Lokma__throwIfTestModuleIsUnnamed(JSContext *ctx);
bool Bun__fetchBuiltinModule(void *bun_vm, JSContext *ctx, const BunString *specifier, bool is_commonjs_require, ModuleSourceResult *result);
uint8_t Bun__getDefaultLoader(JSContext *ctx, const BunString *specifier, const BunString *type);
void ResolvedSource__freeBytecode(uint8_t *bytecode);
void zig__ModuleInfoDeserialized__deinit(void *module_info);
void Bun__willFetch(void *bun_vm, uint32_t graph, const BunString *importer);
void Bun__didFetch(void *bun_vm);
void Bun__willImport(void *bun_vm, uint32_t graph, const BunString *key, const BunString *importer);
void Bun__didFetchImport(void *bun_vm, const BunString *key);
bool Bun__waitsForOtherImports(void *bun_vm, const BunString *key);
void Bun__holdCommonJSFile(void *bun_vm, void *file);
bool Bun__hasPlugins(JSContext *ctx);
LkValue Bun__webAssemblyModuleSourceOfFile(JSContext *ctx, const BunString *key);
LkValue Bun__JSValue__call(JSContext *ctx, LkValue function, LkValue this_value, size_t args_len, const LkValue *args);
void JSC__JSPromise__setHandled(LkValue promise);
BunString Bun__resolveVirtualModule(JSContext *ctx, const BunString *specifier, const BunString *importer);
LkValue Bun__resolveSync(JSContext *ctx, LkValue specifier, LkValue from, bool is_esm, bool is_user_require_resolve);
extern size_t Bun__stringSyntheticAllocationLimit;
LkValue Bun__resolveSyncWithPaths(JSContext *ctx, LkValue specifier, LkValue from, bool is_esm, bool is_user_require_resolve, const BunString *paths, size_t length);
bool Bun__resolveWithOnResolve(ModuleStringResult *result, JSContext *ctx, const BunString *specifier, const BunString *from, BunString *query);
bool Bun__AOT__isFileInExecutable(const BunString *path);
void Bun__importMetaResolve(ModuleStringResult *result, JSContext *ctx, const BunString *specifier, const BunString *from, BunString *query);
LkValue Resolver__nodeModulePathsJSValue(const BunString *path, JSContext *ctx, bool use_dirname);
bool ModuleLoader__isBuiltin(const char *name, size_t length);
void NodeModuleModule__onRequireExtensionModify(JSContext *ctx, const BunString *extension, uint8_t loader, LkValue value);
void NodeModuleModule__onRequireExtensionModifyNonFunction(JSContext *ctx, const BunString *extension);
BunString Bun__ErrorCode__inspectForErrorMessage(JSContext *ctx, LkValue value);
BunString Bun__ErrorCode__determineSpecificType(JSContext *ctx, LkValue value);
LkValue BunObject_getter_main(JSContext *ctx);
LkValue Bun__Bindgen__NodePath__dirnamePosix(JSContext *ctx, LkValue path);
LkValue Bun__Bindgen__NodePath__dirnameWin32(JSContext *ctx, LkValue path);
void lk_drop_async_context_at_event_loop(JSContext *ctx);
bool Bun__isMainThreadVM(void);
bool Bun__VM__specifierIsEvalEntryPoint(void *bun_vm, LkValue specifier);
void Bun__VM__setEntryPointEvalResultCJS(void *bun_vm, LkValue result);
void Bun__storeWaitingSourceMap(void *bun_vm, const BunString *path);
void Bun__VM__setEntryPointEvalResultESM(void *bun_vm, LkValue result);
void Bun__VM__noteCommonJSEvaluation(void *bun_vm, LkValue filename);
bool Bun__VM__entryEvaluationStarted(void *bun_vm);
BunString Bun__VM__entryRootKey(void *bun_vm);
void Bun__VM__noteEntryEvaluationStarted(void *bun_vm);
void lk_error_remap_position(JSContext *ctx, BunString *source_url, int32_t *line, int32_t *column);
bool Bun__getEnvValue(JSContext *ctx, const EncodedSlice *name, EncodedSlice *value);
uint8_t Bun__codeGenerationFromStrings(void);
bool Bun__isCodeGenerationDisallowedByTrimming(void);
bool URL__fromString(void *storage, const BunString *text, const void *base);
void URL__deinit(void *url);
BunString URL__fileSystemPath(const void *url);
EncodedSlice URL__queryWithLeadingQuestionMark(const void *url);
void URL__setQuery(void *url, const EncodedSlice *query);
BunString URL__href(const void *url);
JSValueConst lk_process_properties(JSContext *ctx, JSValueConst object);
bool lk_lazy_is_made(JSContext *ctx, JSValueConst object, JSAtom name);
LkValue Bun__diagnosticsHook(JSContext *ctx, uint8_t which);
BunString URL__getFileURLString(const BunString *path);
BunString URL__pathFromFileURL(const BunString *url);
BunString URL__getHrefJoin(const BunString *base, const BunString *relative, bool exclude_fragment);

typedef enum ModuleStatus {
    MODULE_NEW,
    MODULE_FETCHING,
    MODULE_RUNNING,
    MODULE_READY,
    MODULE_FAILED,
} ModuleStatus;

typedef struct ModuleBytecode {
    uint8_t *bytes;
    size_t length;
    bool owned;
} ModuleBytecode;

typedef struct ModuleSource {
    BunString code;
    BunString url;
    ModuleBytecode bytecode;
    bool is_commonjs;
    bool ignores_marker;
    bool has_module_source;
} ModuleSource;

typedef struct ModuleEntry ModuleEntry;
typedef struct ModuleLoad ModuleLoad;

enum { MODULE_CACHE_SILENT, MODULE_CACHE_MISS, MODULE_CACHE_HIT };

enum { MODULE_LOAD_REJECTED = JS_IMPORT_PHASE_SOURCE + 1 };

enum { MODULE_IMPORT_ARGUMENTS = 7 };

struct ModuleEntry {
    /// Whose state has it: the owner of its values.
    JSContext *realm;
    struct list_head link;
    struct list_head arrival;
    ModuleEntry *hash_next;
    JSAtom key;
    JSAtom type;
    uint32_t path_length;
    uint32_t walk;
    uint32_t test_file;
    ModuleStatus status;
    bool has_arrived;
    bool is_evicted;
    /// For module_sweep().
    bool goes;
    bool is_lazy;
    bool is_prepared;
    bool threw_in_require;
    bool can_retry;
    bool has_failed;
    /// A plugin has thrown for it. Who imports it has failed for good, although a later load may ask the plugin again.
    bool plugin_threw;
    /// What it imports has failed so: `import_error` is its own error too, which may be `undefined`.
    bool has_import_error;
    /// The plugins have passed the file on, and it is on its way from the disk.
    bool is_passed_on;
    /// A mock has set it aside and brings it back: what imports it is not built on something that is gone.
    bool is_aside;
    bool is_mock;
    /// What `import source` of its key asks for: the file is fetched and never run, and the only export is its module
    /// source object. No other look-up finds it.
    bool is_source;
    /// Of such an entry: the file has a module source object, and the export is it.
    bool has_source;
    /// Its mock was gone when the factory returned, or a mock came while it was loading: it goes once those who wait for
    /// it have run.
    bool is_left;
    /// The load waits for what the factory of a mock returns, and whether that mock is no longer registered.
    bool awaits_factory;
    bool mock_is_gone;
    bool is_of_preload;
    /// What it imports was resolved for a factory of a mock.
    bool is_of_factory;
    /// `bun -p` prints the value of its last statement.
    bool keeps_completion;
    /// What `BUN_JSC_verboseDiskCache` has still to say of this module: a `MODULE_CACHE_*`.
    uint8_t cache_line;
    /// How often a load that waited for a factory was asked again: an answer to an earlier question is too late.
    uint32_t question;
    JSModuleDef *definition;
    /// What a mock has left out, for those who export it again, and the exports of a mock for those who import it itself.
    JSModuleDef *left_out;
    JSModuleDef *direct;
    ModuleEntry *twin;
    ModuleEntry **dependencies;
    ModuleSource source;
    WriteBarrier promise;
    WriteBarrier error;
    WriteBarrier import_error;
    WriteBarrier module;
    /// Answers of plugins that have not come yet and files that are held back: both know the address of the entry.
    uint32_t addresses_out;
    ModuleLoad **waiting;
    int waiting_count;
    int waiting_size;
    /// How many `onLoad()` calls for this module are on the stack. A call may load the module again.
    int asking;
    /// How many functions have it in hand, see module_hold().
    int holders;
};

typedef struct ModuleStep {
    ModuleEntry *entry;
    ModuleEntry *importer;
    bool is_wakeup;
    bool is_turn;
} ModuleStep;

/// `context` is the async context that the load was asked in, while a factory of a mock runs. What is imported is resolved
/// in it, also when a file arrives later: it says which factory gets the original.
struct ModuleLoad {
    /// Whose state has it: the owner of its values.
    JSContext *realm;
    struct list_head link;
    struct list_head ready;
    uint32_t references;
    bool is_synchronous;
    bool is_done;
    bool is_ready;
    bool is_abandoned;
    bool wants_namespace;
    bool holds_mocks;
    JSImportPhase phase;
    JSAtom importer;
    uint32_t pending;
    /// The calls of `module_load_take_steps` that are running for it: the step that one of them takes is in neither `stack`
    /// nor `pending`, so the load is not complete before the outermost returns.
    uint32_t taking;
    ModuleEntry *root;
    ModuleStep *stack;
    int stack_count;
    int stack_size;
    ModuleEntry **visited;
    int visited_count;
    int visited_size;
    ModuleEntry **set;
    uint32_t set_size;
    WriteBarrier resolve[2];
    WriteBarrier error;
    WriteBarrier context;
};

typedef enum ModuleValue {
    MODULE_REQUIRE_MAP,
    MODULE_REQUIRE_CACHE,
    MODULE_REQUIRE_CACHE_INNER,
    MODULE_EXTENSIONS,
    MODULE_EXTENSION_TABLE,
    MODULE_OBJECT_PROTOTYPE,
    MODULE_REQUIRE,
    MODULE_RESOLVE,
    MODULE_OVERRIDABLE_REQUIRE,
    MODULE_CONSTRUCTOR_PROTOTYPE,
    MODULE_RESOLVE_FILENAME,
    MODULE_COMPILE,
    MODULE_WRAPPER_BEFORE,
    MODULE_WRAPPER_AFTER,
    MODULE_META_PROTOTYPE,
    MODULE_META_ENV,
    MODULE_FILE_CONTEXT,
    MODULE_EVALUATION_HOOK,
    MODULE_GRAPH_MAIN,
    MODULE_REALM,
    MODULE_REQUIRED_BY_PRELOADS,
    MODULE_VALUE_COUNT,
} ModuleValue;

/// The `import.meta` of a module that is gone, for the code of it that is left. `name` is the name of that code.
typedef struct ModuleOldMeta {
    JSAtom name;
    WriteBarrier meta;
} ModuleOldMeta;

/// An export of a lazy module that is to be read for an import of `importer`, or is being read for it.
typedef struct ModuleUnread {
    ModuleEntry *entry;
    int index;
    const JSModuleDef *importer;
} ModuleUnread;

typedef struct ModuleState {
    /// The realm that has this state: the owner of its values.
    JSContext *realm;
    bool is_ready;
    /// Set for good by lk_module_linked(): a mock has asked for a module and may bring it back.
    bool keeps_old;
    /// Set for good when an evicted module has been freed.
    bool has_let_go;
    /// A job that sweeps what the program has deleted is in the queue.
    bool will_sweep;
    /// How many modules the program has deleted since the last sweep.
    uint32_t deleted;
    bool has_mock_modules;
    /// What has stopped a linking: the exports that its imports are bound to and nobody has read.
    ModuleUnread *unread;
    int unread_count, unread_size;
    /// The exports that are being read for a linking, the innermost last.
    ModuleUnread *reading;
    int reading_count, reading_size;
    bool has_left_mocks;
    bool must_restore_loaded;
    uint32_t factories;
    /// A factory has failed: what it has asked for may be resolved only now, and is still its own.
    bool has_failed_factory;
    uint32_t walks;
    /// The number of the test file that runs, 0 while none has begun.
    uint32_t test_file;
    struct list_head entries;
    struct list_head evicted;
    struct list_head arrivals;
    struct list_head loads;
    struct list_head ready_loads;
    ModuleEntry **table;
    uint32_t table_size;
    uint32_t entry_count;
    uint32_t evictions;
    uint32_t running;
    uint32_t graph;
    bool is_disposed;
    JSValue (*enter_graph)(JSContext *ctx);
    LkModuleTurn *take_turn;
    const LkModuleObserver *observer;
    JSModuleDef *placeholder;
    ModuleOldMeta *old_metas;
    int old_meta_count;
    int old_meta_size;
    WriteBarrier values[MODULE_VALUE_COUNT];
    int advances;
} ModuleState;

/// The text of a file as `bun test --isolate` has transpiled it, for the realms after the one that loaded it first.
typedef struct ModuleCached ModuleCached;

struct ModuleCached {
    ModuleCached *next;
    JSAtom key;
    BunString code;
    BunString url;
    /// Whether it was transpiled as a test file, and with the globals of which test library.
    uint8_t made_for;
    bool is_commonjs;
    bool ignores_marker;
    /// No registry holds the module any more: the next one to ask looks whether the file has changed.
    bool is_unloaded;
    /// Of what a plugin has answered: its `contents` and the loader. The same answer has the same text.
    uint8_t loader;
    /// The flags of the pointer to the `contents`: `LK_SLICE_UTF16`, `LK_SLICE_UTF8` or none for Latin-1.
    uintptr_t encoding;
    size_t contents_size;
    uint8_t *contents;
};

enum { MODULE_CACHE_BUCKETS = 256 };

typedef struct ModuleClasses {
    const LkClass *object;
    const LkClass *meta;
    JSClassID require_cache;
    JSClassID realm;
    JSClassID extensions;
    JSClassID env;
    JSContext *file_realm;
    JSContext *(*current_realm)(JSContext *ctx);
    ModuleCached *cached[MODULE_CACHE_BUCKETS];
    ModuleCached *answered[MODULE_CACHE_BUCKETS];
} ModuleClasses;

static void module_string_free(BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
}

static JSValue module_string_take(JSContext *ctx, BunString *string)
{
    JSValue value = lk_from_bun(ctx, string);
    module_string_free(string);
    return value;
}

static bool module_string_is_empty(const BunString *string)
{
    return string->tag == LK_BUN_STRING_DEAD || string->tag == LK_BUN_STRING_EMPTY
        || (string->tag == LK_BUN_STRING_IMPL && string->impl.wtf->length == 0)
        || ((string->tag == LK_BUN_STRING_SLICE || string->tag == LK_BUN_STRING_STATIC) && string->impl.encoded.len == 0);
}

static BunString module_string_move(BunString *string)
{
    BunString moved = *string;
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
    return moved;
}

static BunString module_string_static(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)text, strlen(text) } };
}

static BunString module_string_of_atom(JSContext *ctx, JSAtom atom)
{
    JSValue text = JS_AtomToString(ctx, atom);
    BunString string = lk_to_bun(ctx, text);
    JS_FreeValue(ctx, text);
    return string;
}

static bool module_is_symbol(JSContext *ctx, JSAtom atom)
{
    return JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_STRING;
}

static uint32_t module_unit(const LkStringView *view, size_t index)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[index] : ((const uint8_t *)view->characters)[index];
}

static bool module_has_prefix(const LkStringView *view, const char *prefix)
{
    size_t length = strlen(prefix);
    if (view->length < length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (module_unit(view, i) != (uint8_t)prefix[i])
            return false;
    return true;
}

static bool module_has_suffix(const LkStringView *view, size_t end, const char *suffix)
{
    size_t length = strlen(suffix);
    if (end < length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (module_unit(view, end - length + i) != (uint8_t)suffix[i])
            return false;
    return true;
}

static bool module_is_text(const LkStringView *view, const char *text)
{
    return view->length == strlen(text) && module_has_prefix(view, text);
}

static int64_t module_index_of(const LkStringView *view, uint32_t unit)
{
    for (size_t i = 0; i < view->length; i++)
        if (module_unit(view, i) == unit)
            return i;
    return -1;
}

static int64_t module_last_index_of(const LkStringView *view, uint32_t unit, size_t end)
{
    for (size_t i = end; i-- > 0;)
        if (module_unit(view, i) == unit)
            return i;
    return -1;
}

static bool module_contains(const LkStringView *view, const char *text)
{
    size_t length = strlen(text);
    for (size_t i = 0; i + length <= view->length; i++) {
        LkStringView rest = { (const uint8_t *)view->characters + (view->is_16_bit ? i * 2 : i), view->length - i, view->is_16_bit };
        if (module_has_prefix(&rest, text))
            return true;
    }
    return false;
}

static bool module_starts_with_view(const LkStringView *view, const LkStringView *prefix)
{
    if (view->length < prefix->length)
        return false;
    for (size_t i = 0; i < prefix->length; i++)
        if (module_unit(view, i) != module_unit(prefix, i))
            return false;
    return true;
}

static bool module_is_absolute(const LkStringView *view)
{
    if (view->length && module_unit(view, 0) == '/')
        return true;
#ifdef _WIN32
    if (view->length && module_unit(view, 0) == '\\')
        return true;
    if (view->length > 2 && module_unit(view, 1) == ':' && (module_unit(view, 2) == '\\' || module_unit(view, 2) == '/'))
        return true;
#endif
    return false;
}

static JSValue module_substring(JSContext *ctx, JSValueConst text, size_t start, size_t end)
{
    LkStringView view;
    if (!lk_view(ctx, text, &view))
        return JS_EXCEPTION;
    return view.is_16_bit ? lk_new_utf16(ctx, (const uint16_t *)view.characters + start, end - start)
                          : lk_new_latin1(ctx, (const uint8_t *)view.characters + start, end - start);
}

static bool module_same_text(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    return JS_IsString(a) && JS_IsString(b) && JS_IsStrictEqual(ctx, a, b);
}

static bool module_swallow(JSContext *ctx)
{
    if (!JS_HasException(ctx) || JS_IsUncatchableError(js_exception_get(ctx->rt)))
        return false;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return true;
}

static JSValue module_throw(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = lk_error_with_code(ctx, code, message);
    return JS_IsException(error) ? error : JS_Throw(ctx, error);
}

static JSValue module_new_error(JSContext *ctx, JSErrorEnum class_number, const char *before, const char *name, const char *between, const char *file, const char *after)
{
    DynBuf message;
    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, before);
    dbuf_putstr(&message, name);
    dbuf_putstr(&message, between);
    dbuf_putstr(&message, file);
    dbuf_putstr(&message, after);
    dbuf_putc(&message, '\0');
    JSValue error = dbuf_error(&message) ? JS_ThrowOutOfMemory(ctx) : JS_MakeError2(ctx, class_number, true, (const char *)message.buf);
    dbuf_free(&message);
    return error;
}

static JSValue module_throw_async_required(JSContext *ctx, JSAtom key)
{
    const char *name = JS_AtomToCString(ctx, key);
    if (!name)
        return JS_EXCEPTION;
    DynBuf message;
    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, "require() async module \"");
    dbuf_putstr(&message, name);
    dbuf_putstr(&message, "\" is unsupported. use \"await import()\" instead.");
    dbuf_putc(&message, '\0');
    JS_FreeCString(ctx, name);
    JSValue result = dbuf_error(&message) ? JS_ThrowOutOfMemory(ctx) : module_throw(ctx, "ERR_REQUIRE_ASYNC_MODULE", (const char *)message.buf);
    dbuf_free(&message);
    return result;
}

static JSValue module_throw_invalid_value(JSContext *ctx, const char *reason, JSValueConst value)
{
    BunString shown = Bun__ErrorCode__inspectForErrorMessage(ctx, lk_peek(value));
    if (JS_HasException(ctx)) {
        module_string_free(&shown);
        return JS_EXCEPTION;
    }
    JSValue text = module_string_take(ctx, &shown);
    const char *received = JS_ToCString(ctx, text);
    JS_FreeValue(ctx, text);
    if (!received)
        return JS_EXCEPTION;
    DynBuf message;
    js_dbuf_init(ctx, &message);
    dbuf_putstr(&message, reason);
    dbuf_putstr(&message, " Received ");
    dbuf_putstr(&message, received);
    dbuf_putc(&message, '\0');
    JS_FreeCString(ctx, received);
    JSValue result = dbuf_error(&message) ? JS_ThrowOutOfMemory(ctx) : module_throw(ctx, "ERR_INVALID_ARG_VALUE", (const char *)message.buf);
    dbuf_free(&message);
    return result;
}

static JSValue module_throw_invalid_type(JSContext *ctx, const char *name, JSValueConst value)
{
    BunString received = Bun__ErrorCode__determineSpecificType(ctx, lk_peek(value));
    if (JS_HasException(ctx)) {
        module_string_free(&received);
        return JS_EXCEPTION;
    }
    JSValue text = module_string_take(ctx, &received);
    const char *described = JS_ToCString(ctx, text);
    JS_FreeValue(ctx, text);
    if (!described)
        return JS_EXCEPTION;
    DynBuf message;
    js_dbuf_init(ctx, &message);
    dbuf_printf(&message, "The \"%s\" argument must be of type string. Received ", name);
    dbuf_putstr(&message, described);
    dbuf_putc(&message, '\0');
    JS_FreeCString(ctx, described);
    JSValue result = dbuf_error(&message) ? JS_ThrowOutOfMemory(ctx) : module_throw(ctx, "ERR_INVALID_ARG_TYPE", (const char *)message.buf);
    dbuf_free(&message);
    return result;
}

static void module_bytecode_free(ModuleBytecode *bytecode)
{
    if (bytecode->owned && bytecode->bytes)
        ResolvedSource__freeBytecode(bytecode->bytes);
    *bytecode = (ModuleBytecode){ 0 };
}

static void module_source_free(ModuleSource *source)
{
    module_bytecode_free(&source->bytecode);
    module_string_free(&source->code);
    module_string_free(&source->url);
}

static void module_result_free(ModuleSourceResult *result)
{
    if (!result->success)
        return;
    ModuleResolvedSource *value = &result->result.value;
    module_string_free(&value->source_code);
    module_string_free(&value->source_url);
    module_string_free(&value->origin_path);
    if (value->bytecode.owned && value->bytecode.bytes)
        ResolvedSource__freeBytecode(value->bytecode.bytes);
    if (value->module_info)
        zig__ModuleInfoDeserialized__deinit(value->module_info);
    result->success = false;
}

/// Bytecode that does not fit its text is dropped here, and the text runs. Only bytecode that is `owned`, a `.jsc` file
/// next to its `.js`, is compared with the text: the text of an executable is not read at start.
static ModuleSource module_source_take(JSContext *ctx, ModuleResolvedSource *value)
{
    ModuleBytecode bytecode = { value->bytecode.bytes, value->bytecode.length, value->bytecode.owned };
    value->bytecode.bytes = NULL;
    const BunString *text = module_string_is_empty(&value->source_code) ? NULL : &value->source_code;
    if (bytecode.bytes && !lk_compiled_fits(ctx, bytecode.bytes, bytecode.length, text, bytecode.owned))
        module_bytecode_free(&bytecode);
    return (ModuleSource){
        .code = module_string_move(&value->source_code),
        .url = module_string_move(&value->source_url),
        .bytecode = bytecode,
        .is_commonjs = value->is_commonjs_module,
        .ignores_marker = value->tag == MODULE_TAG_IGNORES_MARKER,
        .has_module_source = value->has_module_source,
    };
}

static void module_entry_free(JSRuntime *rt, ModuleEntry *entry)
{
    module_source_free(&entry->source);
    JS_FreeAtomRT(rt, entry->key);
    JS_FreeAtomRT(rt, entry->type);
    js_free_rt(rt, entry->dependencies);
    js_free_rt(rt, entry->waiting);
#ifndef NDEBUG
    memset(entry, 0x5a, sizeof(*entry));
#endif
    js_free_rt(rt, entry);
}

/// Into a field of the load. `value` goes over.
static void module_load_put(ModuleLoad *load, WriteBarrier *field, JSValue value)
{
    WriteBarrier_setOwned(load->realm->rt, field, load->realm, value);
}

static void module_load_release(JSRuntime *rt, ModuleLoad *load)
{
    if (--load->references)
        return;
    list_del(&load->link);
    if (load->is_ready)
        list_del(&load->ready);
    WriteBarrier_destroy(rt, &load->resolve[0]);
    WriteBarrier_destroy(rt, &load->resolve[1]);
    WriteBarrier_destroy(rt, &load->error);
    WriteBarrier_destroy(rt, &load->context);
    JS_FreeAtomRT(rt, load->importer);
    js_free_rt(rt, load->stack);
    js_free_rt(rt, load->visited);
    js_free_rt(rt, load->set);
    js_free_rt(rt, load);
}

static void module_state_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ModuleState *state = opaque;
    if (!state->is_ready)
        return;
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    for (int i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            WriteBarrier_mark(rt, &entry->promise, mark);
            WriteBarrier_mark(rt, &entry->error, mark);
            WriteBarrier_mark(rt, &entry->import_error, mark);
            WriteBarrier_mark(rt, &entry->module, mark);
        }
    }
    list_for_each(el, &state->loads) {
        ModuleLoad *load = list_entry(el, ModuleLoad, link);
        WriteBarrier_mark(rt, &load->resolve[0], mark);
        WriteBarrier_mark(rt, &load->resolve[1], mark);
        WriteBarrier_mark(rt, &load->error, mark);
        WriteBarrier_mark(rt, &load->context, mark);
    }
    for (int i = 0; i < state->old_meta_count; i++)
        WriteBarrier_mark(rt, &state->old_metas[i].meta, mark);
    for (int i = 0; i < MODULE_VALUE_COUNT; i++)
        WriteBarrier_mark(rt, &state->values[i], mark);
}

static void module_state_release(JSRuntime *rt, void *opaque)
{
    ModuleState *state = opaque;
    if (!state->is_ready)
        return;
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    for (int i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            lk_field_clear(rt, &entry->promise);
            lk_field_clear(rt, &entry->error);
            lk_field_clear(rt, &entry->import_error);
            lk_field_clear(rt, &entry->module);
        }
    }
    list_for_each(el, &state->loads) {
        ModuleLoad *load = list_entry(el, ModuleLoad, link);
        lk_field_clear(rt, &load->resolve[0]);
        lk_field_clear(rt, &load->resolve[1]);
        lk_field_clear(rt, &load->error);
        lk_field_clear(rt, &load->context);
    }
    for (int i = 0; i < state->old_meta_count; i++)
        lk_field_clear(rt, &state->old_metas[i].meta);
    for (int i = 0; i < MODULE_VALUE_COUNT; i++)
        lk_field_clear(rt, &state->values[i]);
}

static void module_state_destroy(JSRuntime *rt, void *opaque)
{
    ModuleState *state = opaque;
    if (!state->is_ready)
        return;
    while (!list_empty(&state->loads)) {
        ModuleLoad *load = list_entry(state->loads.next, ModuleLoad, link);
        load->references = 1;
        module_load_release(rt, load);
    }
    struct list_head *lists[] = { &state->entries, &state->evicted };
    for (int i = 0; i < 2; i++) {
        while (!list_empty(lists[i])) {
            ModuleEntry *entry = list_entry(lists[i]->next, ModuleEntry, link);
            list_del(&entry->link);
            module_entry_free(rt, entry);
        }
    }
    for (int i = 0; i < state->old_meta_count; i++)
        JS_FreeAtomRT(rt, state->old_metas[i].name);
    js_free_rt(rt, state->old_metas);
    js_free_rt(rt, state->unread);
    js_free_rt(rt, state->reading);
    free(state->table);
}

static const LkStateOps module_state_ops = {
    .size = sizeof(ModuleState),
    .mark = module_state_mark,
    .release = module_state_release,
    .destroy = module_state_destroy,
};

static void module_classes_release(JSRuntime *rt, void *opaque);

static const LkStateOps module_classes_ops = {
    .size = sizeof(ModuleClasses),
    .release = module_classes_release,
};

static ModuleState *module_state(JSContext *ctx)
{
    ModuleState *state = lk_state(ctx, LK_UNIT_MODULE, &module_state_ops);
    if (state->is_ready)
        return state;
    init_list_head(&state->entries);
    init_list_head(&state->evicted);
    init_list_head(&state->arrivals);
    init_list_head(&state->loads);
    init_list_head(&state->ready_loads);
    state->table_size = 64;
    state->table = calloc(state->table_size, sizeof(*state->table));
    if (!state->table)
        abort();
    for (int i = 0; i < MODULE_VALUE_COUNT; i++)
        WriteBarrier_initialize(&state->values[i], i == MODULE_OVERRIDABLE_REQUIRE ? JS_UNINITIALIZED : JS_UNDEFINED);
    state->realm = ctx;
    state->is_ready = true;
    return state;
}

static void module_value_set(JSContext *ctx, ModuleState *state, ModuleValue index, JSValue value)
{
    WriteBarrier_setOwned(ctx->rt, &state->values[index], state->realm, value);
}

/// Whoever has an entry in hand outside of a load while a script can run holds it, or the script may delete it and module_sweep() free it. What
/// it is linked to stays with it. The same for a definition without its entry is a reference, `JS_NewModuleValue()`.
static void module_hold(ModuleEntry *entry)
{
    if (entry)
        entry->holders++;
}

static void module_unhold(ModuleEntry *entry)
{
    if (entry)
        entry->holders--;
}

static ModuleEntry *module_entry_find(ModuleState *state, JSAtom key, JSAtom type)
{
    ModuleEntry *entry = state->table[key & (state->table_size - 1)];
    while (entry && (entry->key != key || entry->type != type || entry->is_source))
        entry = entry->hash_next;
    return entry;
}

static ModuleEntry *module_entry_find_source(ModuleState *state, JSAtom key, JSAtom type)
{
    ModuleEntry *entry = state->table[key & (state->table_size - 1)];
    while (entry && (entry->key != key || (type != JS_ATOM_NULL && entry->type != type) || !entry->is_source))
        entry = entry->hash_next;
    return entry;
}

static ModuleEntry *module_entry_of_key(ModuleState *state, JSAtom key)
{
    ModuleEntry *plain = module_entry_find(state, key, JS_ATOM_empty_string);
    if (plain)
        return plain;
    ModuleEntry *entry = state->table[key & (state->table_size - 1)];
    while (entry && (entry->key != key || entry->is_source))
        entry = entry->hash_next;
    return entry;
}

static void module_table_grow(ModuleState *state)
{
    uint32_t size = state->table_size * 2;
    ModuleEntry **table = calloc(size, sizeof(*table));
    if (!table)
        abort();
    for (uint32_t i = 0; i < state->table_size; i++) {
        ModuleEntry *entry = state->table[i];
        while (entry) {
            ModuleEntry *next = entry->hash_next;
            entry->hash_next = table[entry->key & (size - 1)];
            table[entry->key & (size - 1)] = entry;
            entry = next;
        }
    }
    free(state->table);
    state->table = table;
    state->table_size = size;
}

static ModuleEntry *module_entry_new(JSContext *ctx, ModuleState *state, JSAtom key, JSAtom type)
{
    ModuleEntry *entry = js_mallocz(ctx, sizeof(*entry));
    if (!entry)
        return NULL;
    entry->key = JS_DupAtom(ctx, key);
    entry->type = JS_DupAtom(ctx, type);
    entry->realm = state->realm;
    WriteBarrier_initialize(&entry->promise, JS_UNDEFINED);
    WriteBarrier_initialize(&entry->error, JS_UNDEFINED);
    WriteBarrier_initialize(&entry->import_error, JS_UNDEFINED);
    WriteBarrier_initialize(&entry->module, JS_UNDEFINED);
    return entry;
}

/// Makes an entry the one that its key and type lead to.
static void module_entry_index(ModuleState *state, ModuleEntry *entry)
{
    if (state->entry_count >= state->table_size)
        module_table_grow(state);
    entry->hash_next = state->table[entry->key & (state->table_size - 1)];
    state->table[entry->key & (state->table_size - 1)] = entry;
    state->entry_count++;
    list_add_tail(&entry->link, &state->entries);
}

static ModuleEntry *module_entry_get(JSContext *ctx, ModuleState *state, JSAtom key, JSAtom type)
{
    ModuleEntry *entry = module_entry_find(state, key, type);
    if (entry)
        return entry;
    entry = module_entry_new(ctx, state, key, type);
    if (entry) {
        entry->test_file = state->test_file;
        module_entry_index(state, entry);
    }
    return entry;
}

static ModuleEntry *module_entry_get_source(JSContext *ctx, ModuleState *state, JSAtom key, JSAtom type)
{
    ModuleEntry *entry = module_entry_find_source(state, key, type);
    if (entry)
        return entry;
    entry = module_entry_new(ctx, state, key, type);
    if (entry) {
        entry->is_source = true;
        entry->test_file = state->test_file;
        module_entry_index(state, entry);
    }
    return entry;
}

static JSCode *module_bytecode(const JSModuleDef *definition)
{
    JSValueConst function = WriteBarrier_get(&definition->func_obj);
    JSCode *code = js_value_code(function);
    return code ? code : js_function_code(function);
}

static void module_rename_to(JSContext *ctx, JSModuleDef *definition, JSAtom renamed)
{
    JSCode *bytecode = module_bytecode(definition);
    if (bytecode)
        lk_compiled_rename(ctx, bytecode, definition->module_name, renamed);
    JS_FreeAtom(ctx, definition->module_name);
    definition->module_name = renamed;
}

static void module_rename(JSContext *ctx, ModuleState *state, JSModuleDef *definition)
{
    JSValue name = JS_AtomToString(ctx, definition->module_name);
    char mark[16];
    snprintf(mark, sizeof(mark), "\x01%u", ++state->evictions);
    name = JS_ConcatString(ctx, name, JS_NewString(ctx, mark));
    JSAtom renamed = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    if (renamed == JS_ATOM_NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    module_rename_to(ctx, definition, renamed);
}

static void module_entry_evict(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    if (entry->is_evicted)
        return;
    ModuleEntry **slot = &state->table[entry->key & (state->table_size - 1)];
    while (*slot != entry)
        slot = &(*slot)->hash_next;
    *slot = entry->hash_next;
    entry->hash_next = NULL;
    entry->is_evicted = true;
    state->entry_count--;
    list_del(&entry->link);
    list_add_tail(&entry->link, &state->evicted);
    if (entry->definition)
        module_rename(ctx, state, entry->definition);
}

size_t lk_module_key_length(const char *name, size_t length)
{
    size_t digits = length;
    while (digits > 0 && name[digits - 1] >= '0' && name[digits - 1] <= '9')
        digits--;
    return digits > 1 && digits < length && name[digits - 1] == '\x01' ? digits - 1 : length;
}

/// The values of the realm's own loader, for what `node:module` lets a program replace: that holds for every graph too.
static const WriteBarrier *module_settings(JSContext *ctx)
{
    return module_state(lk_context_host(ctx))->values;
}

static const LkModuleObserver *module_observer(JSContext *ctx)
{
    return module_state(lk_context_host(ctx))->observer;
}

void lk_module_set_observer(JSContext *ctx, const LkModuleObserver *observer)
{
    module_state(lk_context_host(ctx))->observer = observer;
}

bool lk_module_is_wrapped(JSContext *ctx)
{
    return !JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE]));
}

static char *module_normalize_to_placeholder(JSContext *ctx, const char *base, const char *name, void *opaque)
{
    return js_strdup(ctx, MODULE_PLACEHOLDER);
}

static int module_initialize_synthetic(JSContext *ctx, JSModuleDef *definition)
{
    return 0;
}

/// Whether a module has nothing that is left to run once it is linked. The module of a mock that calls its factory behind
/// the original is one of C too, and has: the engine runs it like a module with a top-level `await`.
static bool module_is_synthetic(const JSModuleDef *definition)
{
    return definition->init_func && !definition->has_tla;
}

static bool module_is_ahead_of_factory(const JSModuleDef *definition)
{
    return definition->init_func && definition->has_tla && definition->status < JS_MODULE_STATUS_EVALUATED;
}

static JSModuleDef *module_placeholder(JSContext *ctx, ModuleState *state)
{
    if (state->placeholder)
        return state->placeholder;
    JSModuleDef *placeholder = JS_NewCModule(ctx, MODULE_PLACEHOLDER, module_initialize_synthetic);
    if (!placeholder)
        return NULL;
    placeholder->resolved = true;
    WriteBarrier_setOwned(ctx->rt, &placeholder->attributes, placeholder, JS_NULL);
    list_del(&placeholder->link);
    list_add(&placeholder->link, &ctx->loaded_modules);
    state->placeholder = placeholder;
    return placeholder;
}

static JSModuleDef *module_load_placeholder(JSContext *ctx, const char *name, void *opaque)
{
    return module_placeholder(ctx, module_state(ctx));
}

static JSModuleDef *module_compile(JSContext *ctx, const char *text, size_t length, const char *name, int flags)
{
    JSModuleDef *placeholder = module_placeholder(ctx, module_state(ctx));
    if (!placeholder)
        return NULL;
    JSValue compiled = JS_Eval(ctx, text, length, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY | flags | lk_eval_flags_of_file(name, text, length));
    if (JS_IsException(compiled))
        return NULL;
    JSModuleDef *definition = JS_VALUE_GET_PTR(compiled);
    JS_FreeValue(ctx, compiled);
    list_del(&definition->link);
    list_add(&definition->link, &placeholder->link);
    return definition;
}

JSModuleDef *lk_module_compile(JSContext *ctx, const char *text, size_t length, const char *name)
{
    return module_compile(ctx, text, length, name, 0);
}

/// The same for the bytecode of a module. It takes the name `key`, whatever it was compiled as.
static JSModuleDef *module_read_bytecode(JSContext *ctx, const ModuleSource *source, JSAtom key)
{
    JSModuleDef *placeholder = module_placeholder(ctx, module_state(ctx));
    JSModuleDef *definition = placeholder ? lk_compiled_module(ctx, source->bytecode.bytes, source->bytecode.length, &source->code) : NULL;
    if (!definition)
        return NULL;
    list_del(&definition->link);
    list_add(&definition->link, &placeholder->link);
    if (definition->module_name != key)
        module_rename_to(ctx, definition, JS_DupAtom(ctx, key));
    return definition;
}

typedef struct ModuleExports {
    JSAtom *names;
    JSValue *values;
    int count;
    int names_size;
    int values_size;
} ModuleExports;

static bool module_exports_add(JSContext *ctx, ModuleExports *exports, JSAtom name, JSValue value)
{
    if (js_resize_array(ctx, (void **)&exports->names, sizeof(JSAtom), &exports->names_size, exports->count + 1)
        || js_resize_array(ctx, (void **)&exports->values, sizeof(JSValue), &exports->values_size, exports->count + 1)) {
        JS_FreeValue(ctx, value);
        return false;
    }
    exports->names[exports->count] = JS_DupAtom(ctx, name);
    exports->values[exports->count++] = value;
    return true;
}

static void module_exports_free(JSContext *ctx, ModuleExports *exports)
{
    for (int i = 0; i < exports->count; i++) {
        JS_FreeAtom(ctx, exports->names[i]);
        JS_FreeValue(ctx, exports->values[i]);
    }
    js_free(ctx, exports->names);
    js_free(ctx, exports->values);
    *exports = (ModuleExports){ 0 };
}

static bool module_exports_has(const ModuleExports *exports, JSAtom name)
{
    for (int i = 0; i < exports->count; i++)
        if (exports->names[i] == name)
            return true;
    return false;
}

static int module_namespace_read(JSContext *ctx, JSValueConst namespace, JSAtom name);
static int module_import_read(JSContext *ctx, JSModuleDef *definition, int index, JSModuleDef *importer);

static bool module_entry_synthesize(JSContext *ctx, ModuleEntry *entry, const ModuleExports *exports, JSValueConst lazy_object)
{
    JSModuleDef *definition = js_new_module_def(ctx, JS_DupAtom(ctx, entry->key));
    if (!definition)
        return false;
    definition->init_func = module_initialize_synthetic;
    definition->resolved = true;
    for (int i = 0; i < exports->count; i++) {
        if (!add_export_entry2(ctx, NULL, definition, JS_ATOM_NULL, exports->names[i], JS_EXPORT_TYPE_LOCAL)) {
            js_free_module_def(ctx, definition);
            return false;
        }
    }
    entry->is_lazy = JS_IsObject(lazy_object);
    definition->read_export = entry->is_lazy ? module_namespace_read : NULL;
    definition->read_import = entry->is_lazy ? module_import_read : NULL;
    JSValue kept = js_create_array(ctx, exports->count, vc(exports->values));
    if (entry->is_lazy && !JS_IsException(kept) && JS_DefinePropertyValueUint32(ctx, kept, exports->count, js_dup(lazy_object), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, kept);
        kept = JS_EXCEPTION;
    }
    if (JS_IsException(kept)) {
        js_free_module_def(ctx, definition);
        return false;
    }
    WriteBarrier_setOwned(ctx->rt, &definition->private_value, definition, kept);
    entry->definition = definition;
    return true;
}

static bool module_exports_of_object(JSContext *ctx, ModuleExports *exports, JSValueConst object, bool with_default)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (with_default && !module_exports_add(ctx, exports, JS_ATOM_default, js_dup(object)))
        return false;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return false;
    bool succeeded = true;
    for (uint32_t i = 0; i < count && succeeded; i++) {
        if (with_default && names[i].atom == JS_ATOM_default)
            continue;
        JSValue value = JS_GetProperty(ctx, object, names[i].atom);
        succeeded = !JS_IsException(value) && module_exports_add(ctx, exports, names[i].atom, value);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return succeeded;
}

static bool module_exports_of_value(JSContext *ctx, ModuleExports *exports, JSValueConst value, bool with_marker)
{
    if (!module_exports_add(ctx, exports, JS_ATOM_default, js_dup(value)))
        return false;
    if (!with_marker)
        return true;
    JSAtom marker = JS_NewAtom(ctx, "__esModule");
    bool added = marker != JS_ATOM_NULL && module_exports_add(ctx, exports, marker, JS_TRUE);
    JS_FreeAtom(ctx, marker);
    return added;
}

static bool module_has_marker(JSContext *ctx, JSValueConst value, JSAtom marker)
{
    JSValue object = js_dup(value);
    bool found = false;
    while (JS_IsObject(object) && !JS_IsProxy(object)) {
        JSPropertyDescriptor property;
        int exists = JS_GetOwnProperty(ctx, &property, object, marker);
        if (exists < 0)
            JS_FreeValue(ctx, JS_GetException(ctx));
        if (exists > 0) {
            found = !(property.flags & JS_PROP_GETSET) && JS_ToBool(ctx, property.value) > 0;
            js_free_desc(ctx, &property);
        }
        if (exists)
            break;
        object = JS_GetPrototypeFree(ctx, object);
    }
    if (JS_IsException(object))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, object);
    return found;
}

static bool module_is_plain_object(JSContext *ctx, JSValueConst object, const JSPropertyEnum *names, uint32_t count)
{
    if (js_is_exotic(JS_VALUE_GET_OBJ(object)) || JS_IsFunction(ctx, object) || JS_IsArray(object))
        return false;
    const LkModuleObserver *observer = module_observer(ctx);
    for (uint32_t i = 0; i < count; i++) {
        if (__JS_AtomIsTaggedInt(names[i].atom))
            return false;
        if (observer && observer->is_deferred(ctx, object, names[i].atom))
            continue;
        JSPropertyDescriptor property;
        if (JS_GetOwnProperty(ctx, &property, object, names[i].atom) <= 0)
            return false;
        bool is_accessor = property.flags & JS_PROP_GETSET;
        js_free_desc(ctx, &property);
        if (is_accessor)
            return false;
    }
    return true;
}

static bool module_exports_of_commonjs(JSContext *ctx, ModuleExports *exports, JSValueConst value, bool ignores_marker)
{
    if (!JS_IsObject(value))
        return module_exports_add(ctx, exports, JS_ATOM_default, js_dup(value));
    JSAtom marker = JS_NewAtom(ctx, "__esModule");
    if (marker == JS_ATOM_NULL)
        return false;
    bool is_namespace = js_class_of(JS_VALUE_GET_OBJ(value)) == JS_CLASS_MODULE_NS;
    bool has_marker = !ignores_marker && !is_namespace && module_has_marker(ctx, value, marker);
    JSAtom skipped = has_marker ? marker : JS_ATOM_default;
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    bool succeeded = JS_GetOwnPropertyNames(ctx, &names, &count, value, JS_GPN_STRING_MASK) >= 0;
    bool is_plain = succeeded && module_is_plain_object(ctx, value, names, count);
    const LkModuleObserver *observer = module_observer(ctx);
    for (uint32_t i = 0; i < count && succeeded; i++) {
        JSAtom name = names[i].atom;
        if (name == skipped || (!is_plain && name == JS_ATOM_constructor))
            continue;
        if (!is_plain && !(observer && observer->is_deferred(ctx, value, name))) {
            JSPropertyDescriptor property;
            int exists = JS_GetOwnProperty(ctx, &property, value, name);
            if (exists < 0)
                succeeded = false;
            if (exists <= 0)
                continue;
            bool is_hidden = !(property.flags & JS_PROP_ENUMERABLE) && (has_marker || (is_namespace && name == marker) || (property.flags & JS_PROP_GETSET));
            js_free_desc(ctx, &property);
            if (is_hidden)
                continue;
        }
        JSValue exported = observer ? observer->exported(ctx, value, name) : JS_GetProperty(ctx, value, name);
        if (JS_IsException(exported)) {
            bool waits = JS_HasException(ctx) && lk_is_about_a_missing_part(ctx, js_exception_get(ctx->rt));
            if (!module_swallow(ctx)) {
                succeeded = false;
                continue;
            }
            exported = waits ? JS_UNINITIALIZED : JS_UNDEFINED;
        }
        succeeded = module_exports_add(ctx, exports, name, exported);
    }
    JS_FreePropertyEnum(ctx, names, count);
    JS_FreeAtom(ctx, marker);
    if (succeeded && !module_exports_has(exports, JS_ATOM_default))
        succeeded = module_exports_add(ctx, exports, JS_ATOM_default, js_dup(value));
    return succeeded;
}

/// Reads an export that nobody has read into its variable. -1 with what the read threw, and the variable is left as it was.
/// A read that the getter has led to may have filled the variable meanwhile: that value stays, unless it is `undefined`,
/// which is what a lazy property gives while it is being made.
static int module_read_export(JSContext *ctx, ModuleEntry *entry, int index)
{
    JSExportEntry *exported = &entry->definition->export_entries[index];
    JSBinding variable = js_export_binding_at(entry->definition, index);
    if (!JS_IsUninitialized(js_binding_get(variable)))
        return 0;
    JSValueConst source = WriteBarrier_get(&entry->definition->private_value);
    JSValue value = entry->is_lazy ? JS_GetProperty(ctx, source, exported->export_name) : JS_GetPropertyUint32(ctx, source, index);
    if (JS_IsException(value))
        return -1;
    if (JS_IsUninitialized(js_binding_get(variable)) || JS_IsUndefined(js_binding_get(variable)))
        js_binding_set(ctx, variable, value);
    else
        JS_FreeValue(ctx, value);
    return 0;
}

/// As `module_read_export`, but an export that cannot be read is `undefined`.
static int module_fill_export(JSContext *ctx, ModuleEntry *entry, int index)
{
    if (module_read_export(ctx, entry, index) >= 0)
        return 0;
    if (!module_swallow(ctx))
        return -1;
    js_binding_set(ctx, js_export_binding_at(entry->definition, index), JS_UNDEFINED);
    return 0;
}

static int module_fill_all(JSContext *ctx, ModuleEntry *entry)
{
    for (int i = 0; i < entry->definition->export_entries_count; i++)
        if (module_fill_export(ctx, entry, i) < 0)
            return -1;
    return 0;
}

static ModuleEntry *module_entry_of_namespace(ModuleState *state, JSValueConst namespace)
{
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    for (int i = 0; i < countof(lists); i++) {
        list_for_each(el, lists[i]) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->definition && JS_IsObject(WriteBarrier_get(&entry->definition->module_ns)) && JS_VALUE_GET_PTR(WriteBarrier_get(&entry->definition->module_ns)) == JS_VALUE_GET_PTR(namespace))
                return entry;
        }
    }
    return NULL;
}

static ModuleEntry *module_entry_of_definition(ModuleState *state, const JSModuleDef *definition);

static int module_namespace_read(JSContext *ctx, JSValueConst namespace, JSAtom name);

/// Makes the property of a namespace one that reads the export again, because this read of it failed. Returns -1.
static int module_leave_unread(JSContext *ctx, JSValueConst namespace, JSAtom name)
{
    js_property_ask(ctx, JS_VALUE_GET_OBJ(namespace), name, module_namespace_read);
    return -1;
}

/// Runs when a script first asks a namespace for an export of a lazy module, the namespace of that module or of one that
/// exports it again: ties the property to the variable of the export, and reads the export.
static int module_namespace_read(JSContext *ctx, JSValueConst namespace, JSAtom name)
{
    ModuleState *state = module_state(ctx);
    ModuleEntry *entry = module_entry_of_namespace(state, namespace);
    JSModuleDef *holder;
    JSExportEntry *exported;
    if (!entry)
        return 0;
    JSResolveResultEnum resolved = js_resolve_export(ctx, &holder, &exported, entry->definition, name);
    if (resolved == JS_RESOLVE_RES_EXCEPTION)
        return module_leave_unread(ctx, namespace, name);
    if (resolved != JS_RESOLVE_RES_FOUND || exported->export_type != JS_EXPORT_TYPE_LOCAL)
        return 0;
    ModuleEntry *source = module_entry_of_definition(state, holder);
    int index = exported - holder->export_entries;
    module_hold(entry);
    bool is_read = !source || module_read_export(ctx, source, index) >= 0;
    if (!is_read)
        module_leave_unread(ctx, namespace, name);
    module_unhold(entry);
    if (!is_read)
        return -1;
    return js_property_bind(ctx, JS_VALUE_GET_OBJ(namespace), name, js_export_binding_at(holder, index));
}

/// The linker has bound an import to an export of a lazy module that nobody has read. No getter and no lazy value runs in
/// the middle of a linking: it stops the linking. If the reading of this export for `importer` has led back to a linking of
/// `importer`, its import stays unread, as a binding that is not initialized yet. Any other importer reads again.
static int module_import_read(JSContext *ctx, JSModuleDef *definition, int index, JSModuleDef *importer)
{
    ModuleState *state = module_state(ctx);
    ModuleEntry *entry = module_entry_of_definition(state, definition);
    if (!entry || !entry->is_lazy)
        return 0;
    for (int i = 0; i < state->reading_count; i++)
        if (state->reading[i].entry == entry && state->reading[i].index == index && state->reading[i].importer == importer)
            return 0;
    if (js_resize_array(ctx, (void **)&state->unread, sizeof(*state->unread), &state->unread_size, state->unread_count + 1))
        return -1;
    state->unread[state->unread_count++] = (ModuleUnread){ entry, index, importer };
    return 1;
}

static int module_read_for_linking(JSContext *ctx, ModuleState *state, ModuleUnread unread)
{
    if (js_resize_array(ctx, (void **)&state->reading, sizeof(*state->reading), &state->reading_size, state->reading_count + 1))
        return -1;
    state->reading[state->reading_count++] = unread;
    int result = module_read_export(ctx, unread.entry, unread.index);
    state->reading_count--;
    return result;
}

/// Reads what has stopped a linking. -1 with what a read threw.
static int module_read_all_unread(JSContext *ctx, ModuleState *state)
{
    ModuleUnread *unread = state->unread;
    int count = state->unread_count, result = 0;
    state->unread = NULL;
    state->unread_count = state->unread_size = 0;
    for (int i = 0; i < count && result >= 0; i++)
        result = module_read_for_linking(ctx, state, unread[i]);
    js_free(ctx, unread);
    return result;
}

/// A linking that fails for a missing export stops before the linker has come to all imports, and a getter that throws has
/// to be what the program hears of. So the imports that the linker has not told of are looked for here.
static int module_collect_unread(JSContext *ctx, const ModuleLoad *load)
{
    for (int i = 0; load && i < load->visited_count; i++) {
        JSModuleDef *definition = load->visited[i]->definition;
        for (int j = 0; j < definition->import_entries_count; j++) {
            const JSImportEntry *imported = &definition->import_entries[j];
            JSModuleDef *holder;
            JSExportEntry *exported;
            if (imported->import_name == JS_ATOM__star_)
                continue;
            JSResolveResultEnum resolved = js_resolve_export(ctx, &holder, &exported,
                definition->req_module_entries[imported->req_module_idx].module, imported->import_name);
            if (resolved == JS_RESOLVE_RES_EXCEPTION)
                return -1;
            if (resolved != JS_RESOLVE_RES_FOUND || !holder->read_import || exported->export_type != JS_EXPORT_TYPE_LOCAL
                || !JS_IsUninitialized(js_binding_get(js_export_binding_at(holder, exported - holder->export_entries))))
                continue;
            if (module_import_read(ctx, holder, (int)(exported - holder->export_entries), definition) < 0)
                return -1;
        }
    }
    return 0;
}

/// `js_link_module`, again for every time that it stops for exports to be read. -1 if the linking fails, -2 if a read does.
static int module_link(JSContext *ctx, ModuleState *state, const ModuleLoad *load, JSModuleDef *definition)
{
    while (js_link_module(ctx, definition) < 0) {
        if (!state->unread_count) {
            JSValue error = JS_GetException(ctx);
            int result = module_collect_unread(ctx, load);
            if (result >= 0)
                result = module_read_all_unread(ctx, state);
            if (result < 0) {
                JS_FreeValue(ctx, error);
                return -2;
            }
            JS_Throw(ctx, error);
            return -1;
        }
        JS_FreeValue(ctx, JS_GetException(ctx));
        if (module_read_all_unread(ctx, state) < 0)
            return -2;
    }
    return 0;
}

/// Puts the captured exports of a lazy module into their variables. Its array has them, `JS_UNINITIALIZED` for one that
/// waits, and behind them the object that those are read from, which takes the place of the array.
static void module_fill_captured(JSContext *ctx, ModuleEntry *entry)
{
    JSModuleDef *definition = entry->definition;
    int count = definition->export_entries_count;
    for (int i = 0; i < count; i++)
        js_binding_set(ctx, js_export_binding_at(definition, i), JS_GetPropertyUint32(ctx, WriteBarrier_get(&definition->private_value), i));
    WriteBarrier_setOwned(ctx->rt, &definition->private_value, definition, JS_GetPropertyUint32(ctx, WriteBarrier_get(&definition->private_value), count));
}

static int module_prepare_synthetic(JSContext *ctx, ModuleEntry *entry)
{
    if (entry->is_prepared || !entry->definition->init_func)
        return 0;
    entry->is_prepared = true;
    for (int i = 0; i < entry->definition->export_entries_count; i++)
        js_binding_set(ctx, js_export_binding_at(entry->definition, i), JS_UNINITIALIZED);
    if (!entry->is_lazy)
        return module_fill_all(ctx, entry);
    module_fill_captured(ctx, entry);
    return 0;
}

static JSValue module_bind_inherited(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst method);

/// An export whose name is no own property of the module object. If the export is an inherited method that was bound to
/// the object, it follows what the object inherits now. Any other export was an own property, which is gone.
static bool module_sync_inherited(JSContext *ctx, JSValueConst object, JSAtom name, JSValue *current)
{
    JSValue inherited = JS_GetProperty(ctx, object, name);
    if (JS_IsException(inherited))
        return false;
    bool is_same = js_same_value(ctx, inherited, *current);
    const JSBoundFunction *bound = JS_GetClassID(*current) == JS_CLASS_BOUND_FUNCTION ? js_fields(JS_VALUE_GET_OBJ(*current), bound_function) : NULL;
    bool follows = bound && js_same_value(ctx, WriteBarrier_get(&bound->this_val), object);
    if (follows)
        is_same = is_same || js_same_value(ctx, inherited, WriteBarrier_get(&bound->func_obj));
    JSValue value = JS_UNDEFINED;
    if (!is_same && follows)
        value = JS_IsFunction(ctx, inherited) ? module_bind_inherited(ctx, object, name, inherited) : js_dup(inherited);
    JS_FreeValue(ctx, inherited);
    if (JS_IsException(value))
        return false;
    if (!is_same)
        set_value(ctx, current, value);
    return true;
}

static bool module_sync_export(JSContext *ctx, JSValueConst object, JSAtom name, JSValue *current)
{
    JSPropertyDescriptor property;
    int exists = JS_GetOwnProperty(ctx, &property, object, name);
    if (exists < 0)
        return false;
    if (!exists)
        return module_sync_inherited(ctx, object, name, current);
    bool is_native_accessor = property.flags & JS_PROP_GETSET && JS_GetClassID(property.getter) == lk_runtime(ctx)->host_function_class;
    js_free_desc(ctx, &property);
    JSValue value = JS_GetProperty(ctx, object, name);
    if (JS_IsException(value))
        return false;
    if (js_same_value(ctx, value, *current)) {
        JS_FreeValue(ctx, value);
        return true;
    }
    if (is_native_accessor && JS_IsObject(value)) {
        JSValue again = JS_GetProperty(ctx, object, name);
        bool is_new_each_time = !JS_IsException(again) && !JS_IsStrictEqual(ctx, value, again);
        JS_FreeValue(ctx, again);
        if (JS_IsException(again) || is_new_each_time) {
            JS_FreeValue(ctx, value);
            return !JS_IsException(again);
        }
    }
    set_value(ctx, current, value);
    return true;
}

/// The current value of an export: in its variable, or in the array of a module that no importer has initialized yet.
/// Code that ran since the last call can have initialized it.
static JSValue module_sync_read(JSContext *ctx, ModuleEntry *entry, int index)
{
    if (!entry->is_prepared)
        return JS_GetPropertyUint32(ctx, WriteBarrier_get(&entry->definition->private_value), index);
    JSBinding variable = js_export_binding_at(entry->definition, index);
    return js_binding_is_none(variable) ? JS_UNINITIALIZED : js_dup(js_binding_get(variable));
}

/// Takes over `value`.
static bool module_sync_write(JSContext *ctx, ModuleEntry *entry, int index, JSValue value)
{
    if (!entry->is_prepared)
        return JS_SetPropertyUint32(ctx, WriteBarrier_get(&entry->definition->private_value), index, value) >= 0;
    js_binding_set(ctx, js_export_binding_at(entry->definition, index), value);
    return true;
}

/// The value of the default export, which is read now if it waits.
static JSValue module_sync_default(JSContext *ctx, ModuleEntry *entry, int index)
{
    JSValue value = module_sync_read(ctx, entry, index);
    if (!JS_IsUninitialized(value))
        return value;
    JSModuleDef *definition = entry->definition;
    JSValue source = entry->is_prepared ? js_dup(WriteBarrier_get(&definition->private_value)) : JS_GetPropertyUint32(ctx, WriteBarrier_get(&definition->private_value), definition->export_entries_count);
    value = JS_IsException(source) ? JS_EXCEPTION : JS_GetProperty(ctx, source, JS_ATOM_default);
    JS_FreeValue(ctx, source);
    if (JS_IsException(value)) {
        if (!module_swallow(ctx))
            return JS_EXCEPTION;
        value = JS_UNDEFINED;
    }
    if (!module_sync_write(ctx, entry, index, js_dup(value))) {
        JS_FreeValue(ctx, value);
        return JS_EXCEPTION;
    }
    return value;
}

/// An export that waits to be read is left to wait.
static bool module_sync_entry(JSContext *ctx, ModuleEntry *entry)
{
    JSModuleDef *definition = entry->definition;
    JSValue object = JS_UNDEFINED;
    for (int i = 0; i < definition->export_entries_count; i++) {
        if (definition->export_entries[i].export_name != JS_ATOM_default)
            continue;
        object = module_sync_default(ctx, entry, i);
        break;
    }
    bool succeeded = !JS_IsException(object);
    JSValue key = succeeded ? JS_AtomToString(ctx, entry->key) : JS_UNDEFINED;
    for (int i = 0; succeeded && JS_IsObject(object) && i < definition->export_entries_count; i++) {
        JSAtom name = definition->export_entries[i].export_name;
        if (name == JS_ATOM_default || (JS_IsString(key) && lk_module_mock_holds(ctx, key, definition, name)))
            continue;
        JSValue current = module_sync_read(ctx, entry, i);
        if (JS_IsUninitialized(current))
            continue;
        JSValue next = js_dup(current);
        succeeded = !JS_IsException(current) && module_sync_export(ctx, object, name, &next);
        if (succeeded && !js_same_value(ctx, current, next))
            succeeded = module_sync_write(ctx, entry, i, js_dup(next));
        JS_FreeValue(ctx, current);
        JS_FreeValue(ctx, next);
    }
    JS_FreeValue(ctx, key);
    JS_FreeValue(ctx, object);
    return succeeded;
}

bool lk_module_sync_builtin_exports(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    ModuleEntry **entries = NULL;
    int count = 0;
    int size = 0;
    bool succeeded = true;
    struct list_head *el;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (!entry->definition || !entry->is_lazy)
            continue;
        const char *name = JS_AtomToCString(ctx, entry->key);
        bool is_node = name && strncmp(name, "node:", 5) == 0;
        succeeded = name != NULL;
        JS_FreeCString(ctx, name);
        if (succeeded && is_node && js_resize_array(ctx, (void **)&entries, sizeof(*entries), &size, count + 1))
            succeeded = false;
        if (!succeeded)
            break;
        if (is_node) {
            module_hold(entry);
            entries[count++] = entry;
        }
    }
    for (int i = 0; i < count; i++) {
        succeeded = succeeded && module_sync_entry(ctx, entries[i]);
        module_unhold(entries[i]);
    }
    js_free(ctx, entries);
    return succeeded;
}

static JSValue module_builtin(JSContext *ctx, uint32_t id)
{
    ctx = lk_context_host(ctx);
    if (id >= lk_builtin_module_count + lk_native_module_count)
        return JS_Throw(ctx, JS_MakeError2(ctx, JS_PLAIN_ERROR, true, "Failed to fetch builtin module"));
    return lk_dup(lk_builtin_module(ctx, id));
}

/// The same for the program, which gets a module only as a whole.
static JSValue module_builtin_for_program(JSContext *ctx, uint32_t id)
{
    if (id >= lk_builtin_module_count)
        return module_builtin(ctx, id);
    return lk_dup(lk_builtin_module_for_program(lk_context_host(ctx), id));
}

static JSValue module_builtin_named(JSContext *ctx, const char *name)
{
    int32_t id = lk_builtin_module_id(name, strlen(name));
    if (id >= 0)
        return module_builtin(ctx, id);
    for (uint32_t i = 0; i < lk_native_module_count; i++)
        if (strcmp(lk_native_modules[i].name, name) == 0)
            return module_builtin(ctx, lk_builtin_module_count + i);
    return JS_Throw(ctx, module_new_error(ctx, JS_PLAIN_ERROR, "Cannot find builtin module '", name, "'", "", ""));
}

typedef enum ModuleSlot {
    MODULE_SLOT_ID,
    MODULE_SLOT_FILENAME,
    MODULE_SLOT_DIRNAME,
    MODULE_SLOT_PATHS,
    MODULE_SLOT_PARENT,
    MODULE_SLOT_OTHER_PARENT,
    MODULE_SLOT_COMPILE,
    MODULE_SLOT_CHILDREN,
    MODULE_SLOT_REALM,
    MODULE_SLOT_COUNT,
} ModuleSlot;

typedef struct ModuleObject {
    ModuleSource pending;
    bool has_pending;
    bool has_evaluated;
    bool has_run_as_commonjs;
    bool is_running;
    bool ignores_marker;
    bool holds_typed_data;
    bool was_added_as_child;
    bool are_children_exposed;
    bool has_parent;
    /// It has left `require.cache` in favour of what the preloads loaded.
    bool is_replaced;
    /// It was the first to require a module that `is_replaced` marks. `children` does not say so for an ES module.
    bool has_required_replaced;
    uint32_t test_file;
} ModuleObject;

typedef enum ModuleMetaSlot {
    MODULE_META_KEY,
    MODULE_META_URL,
    MODULE_META_PATH,
    MODULE_META_DIR,
    MODULE_META_FILE,
    MODULE_META_REQUIRE,
    MODULE_META_ABOVE,
    MODULE_META_COUNT,
} ModuleMetaSlot;

static void module_object_free(void *native)
{
    module_source_free(&((ModuleObject *)native)->pending);
    free(native);
}

static bool module_key_is_builtin(JSContext *ctx, JSAtom key);
static JSValue module_throw_disposed(JSContext *ctx);
static LkValue module_main_path(JSContext *ctx);
static const JSClassExoticMethods module_require_cache_methods;
static const JSClassExoticMethods module_extensions_methods;
static const JSClassExoticMethods module_env_methods;

static void module_realm_object_finalizer(JSRuntime *rt, JSValueConst value)
{
    JSClassID id;
    JSContext *realm = JS_GetAnyOpaque(value, &id);
    if (realm)
        js_realm_edge_drop(realm);
}

static void module_realm_object_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    JSClassID id;
    JSContext *realm = JS_GetAnyOpaque(value, &id);
    if (realm)
        js_realm_edge_mark(rt, realm, mark);
}

static JSClassID module_register_exotic(JSRuntime *rt, const char *name, const JSClassExoticMethods *methods)
{
    JSClassID id = 0;
    JS_NewClassID(rt, &id);
    JSClassDef definition = {
        .class_name = name,
        .finalizer = module_realm_object_finalizer,
        .gc_mark = module_realm_object_mark,
        .exotic = (JSClassExoticMethods *)methods,
    };
    if (JS_NewClass(rt, id, &definition) < 0)
        abort();
    return id;
}

static const JSClassExoticMethods module_meta_methods;

static ModuleClasses *module_classes(JSRuntime *rt)
{
    ModuleClasses *classes = lk_runtime_state(rt, LK_UNIT_MODULE, &module_classes_ops);
    if (classes->object)
        return classes;
    classes->object = lk_class_register(rt, "Module", MODULE_SLOT_COUNT, module_object_free);
    classes->meta = lk_class_register(rt, "ImportMeta", MODULE_META_COUNT, NULL);
    js_class_set_exotic(rt, classes->meta->id, &module_meta_methods);
    classes->require_cache = module_register_exotic(rt, "Object", &module_require_cache_methods);
    classes->extensions = module_register_exotic(rt, "Object", &module_extensions_methods);
    classes->env = module_register_exotic(rt, "ImportMetaEnv", &module_env_methods);
    classes->realm = module_register_exotic(rt, "Object", NULL);
    return classes;
}

extern bool Bun__VM__useIsolationSourceProviderCache(const void *bun_vm);
extern bool Bun__VM__isSourceFileUnchanged(const void *bun_vm, const BunString *key);
extern bool Bun__VM__isTestEntryPoint(const void *bun_vm, const BunString *key);
extern bool Bun__VM__hasGlobalsOfVitest(const void *bun_vm);
extern bool Bun__VM__isMainModule(const void *bun_vm, const BunString *key);

static void module_cached_free(JSRuntime *rt, ModuleCached **slot)
{
    ModuleCached *cached = *slot;
    *slot = cached->next;
    JS_FreeAtomRT(rt, cached->key);
    module_string_free(&cached->code);
    module_string_free(&cached->url);
    js_free_rt(rt, cached->contents);
    js_free_rt(rt, cached);
}

static void module_cache_clear(JSRuntime *rt, ModuleClasses *classes)
{
    for (int i = 0; i < MODULE_CACHE_BUCKETS; i++) {
        while (classes->cached[i])
            module_cached_free(rt, &classes->cached[i]);
        while (classes->answered[i])
            module_cached_free(rt, &classes->answered[i]);
    }
}

static void module_classes_release(JSRuntime *rt, void *opaque)
{
    module_cache_clear(rt, opaque);
}

/// The link to what is kept of `key`, or the empty link at the end of its bucket.
static ModuleCached **module_cache_slot(JSRuntime *rt, JSAtom key)
{
    ModuleCached **slot = &module_classes(rt)->cached[key % MODULE_CACHE_BUCKETS];
    while (*slot && (*slot)->key != key)
        slot = &(*slot)->next;
    return slot;
}

static void module_cache_did_unload(JSRuntime *rt, JSAtom key)
{
    ModuleCached *cached = *module_cache_slot(rt, key);
    if (cached)
        cached->is_unloaded = true;
}

static void module_cache_did_unload_all(JSRuntime *rt)
{
    ModuleClasses *classes = module_classes(rt);
    for (int i = 0; i < MODULE_CACHE_BUCKETS; i++)
        for (ModuleCached *cached = classes->cached[i]; cached; cached = cached->next)
            cached->is_unloaded = true;
}

static bool module_has_own_main(JSContext *ctx, const ModuleState *state);

/// The modules of a `new Bun.ModuleGraph()` are in no registry that stays.
static void module_cache_did_load(JSContext *ctx, JSAtom key)
{
    if (module_has_own_main(ctx, module_state(ctx)))
        module_cache_did_unload(JS_GetRuntime(ctx), key);
}

static void module_cache_evict(JSRuntime *rt, JSAtom key)
{
    ModuleCached **slot = module_cache_slot(rt, key);
    if (*slot)
        module_cached_free(rt, slot);
}

static uint8_t module_cache_made_for(const void *bun_vm, const BunString *name)
{
    return (Bun__VM__isTestEntryPoint(bun_vm, name) ? 1 : 0) | (Bun__VM__hasGlobalsOfVitest(bun_vm) ? 2 : 0);
}

/// What is kept of `key`, if a transpilation now would give the same: NULL else.
static const ModuleCached *module_cache_find(JSContext *ctx, JSAtom key, const BunString *name)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    ModuleCached **slot = module_cache_slot(rt, key);
    ModuleCached *cached = *slot;
    const void *bun_vm = lk_context(ctx)->bun_vm;
    if (!cached || cached->made_for != module_cache_made_for(bun_vm, name))
        return NULL;
    if (cached->is_unloaded) {
        if (!Bun__VM__isSourceFileUnchanged(bun_vm, name)) {
            module_cached_free(rt, slot);
            return NULL;
        }
        cached->is_unloaded = false;
    }
    return cached;
}

static BunString module_string_share(const BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_ref(string->impl.wtf);
    return *string;
}

/// A CommonJS file is neither kept nor taken from what is kept while `Module.wrapper` is replaced.
static bool module_wrapper_is_replaced(JSContext *ctx)
{
    return !JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE]));
}

static void module_cached_give(const ModuleCached *cached, ModuleSourceResult *result)
{
    *result = (ModuleSourceResult){ .success = true };
    result->result.value.source_code = module_string_share(&cached->code);
    result->result.value.source_url = module_string_share(&cached->url);
    result->result.value.is_commonjs_module = cached->is_commonjs;
    result->result.value.tag = cached->ignores_marker ? MODULE_TAG_IGNORES_MARKER : 0;
}

/// Answers for the transpiler if `bun test --isolate` has the file.
static bool module_cache_answer(JSContext *ctx, JSAtom key, const BunString *name, ModuleSourceResult *result)
{
    const void *bun_vm = lk_context(ctx)->bun_vm;
    if (!isBunTest || !Bun__VM__useIsolationSourceProviderCache(bun_vm) || Bun__VM__isMainModule(bun_vm, name))
        return false;
    const ModuleCached *cached = module_cache_find(ctx, key, name);
    if (!cached || (cached->is_commonjs && module_wrapper_is_replaced(ctx)))
        return false;
    module_cached_give(cached, result);
    module_cache_did_load(ctx, key);
    return true;
}

/// Not kept: what is no JavaScript, what comes with bytecode, and what was made from more than the file, as by a macro or
/// `import.meta.glob`.
static bool module_source_can_be_kept(JSContext *ctx, const ModuleResolvedSource *value)
{
    bool is_script = value->tag == 0 || value->tag == MODULE_TAG_IGNORES_MARKER || value->tag == MODULE_TAG_COMMONJS_PACKAGE || value->tag == MODULE_TAG_ESM;
    return is_script && !value->depends_on_more_than_source && !value->bytecode.bytes && value->source_code.tag != LK_BUN_STRING_SLICE
        && value->source_url.tag != LK_BUN_STRING_SLICE && !module_string_is_empty(&value->source_code)
        && !(value->is_commonjs_module && module_wrapper_is_replaced(ctx));
}

static ModuleCached **module_answered_slot(JSRuntime *rt, JSAtom key)
{
    ModuleCached **slot = &module_classes(rt)->answered[key % MODULE_CACHE_BUCKETS];
    while (*slot && (*slot)->key != key)
        slot = &(*slot)->next;
    return slot;
}

/// Transpiles what a plugin has answered for `key`, or takes what `bun test --isolate` has of the same answer.
static void module_transpile_answer(JSContext *ctx, const BunString *key, const EncodedSlice *contents, uint8_t loader, ModuleSourceResult *result)
{
    BunString referrer = module_string_static("undefined");
    const void *bun_vm = lk_context(ctx)->bun_vm;
    JSAtom atom = JS_ATOM_NULL;
    if (isBunTest && Bun__VM__useIsolationSourceProviderCache(bun_vm) && !Bun__VM__isMainModule(bun_vm, key)) {
        JSValue name = lk_from_bun(ctx, key);
        atom = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
        JS_FreeValue(ctx, name);
        if (atom == JS_ATOM_NULL)
            module_swallow(ctx);
    }
    if (atom == JS_ATOM_NULL) {
        Bun__transpileVirtualModule(ctx, key, &referrer, contents, loader, result);
        return;
    }
    JSRuntime *rt = JS_GetRuntime(ctx);
    const void *bytes = (const void *)((uintptr_t)contents->ptr & LK_SLICE_POINTER);
    uintptr_t encoding = (uintptr_t)contents->ptr & (LK_SLICE_UTF16 | LK_SLICE_UTF8);
    size_t size = contents->len * (encoding & LK_SLICE_UTF16 ? 2 : 1);
    uint8_t made_for = module_cache_made_for(bun_vm, key);
    ModuleCached *cached = *module_answered_slot(rt, atom);
    if (cached && cached->loader == loader && cached->made_for == made_for && cached->encoding == encoding && cached->contents_size == size
        && !(cached->is_commonjs && module_wrapper_is_replaced(ctx)) && !memcmp(cached->contents, bytes, size)) {
        module_cached_give(cached, result);
        JS_FreeAtom(ctx, atom);
        return;
    }
    Bun__transpileVirtualModule(ctx, key, &referrer, contents, loader, result);
    const ModuleResolvedSource *value = &result->result.value;
    ModuleCached **slot = module_answered_slot(rt, atom);
    if (*slot)
        module_cached_free(rt, slot);
    if (size && result->success && module_source_can_be_kept(ctx, value) && (cached = js_mallocz_rt(rt, sizeof(*cached)))) {
        *cached = (ModuleCached){
            .next = *slot,
            .key = JS_DupAtom(ctx, atom),
            .code = module_string_share(&value->source_code),
            .url = module_string_share(&value->source_url),
            .made_for = made_for,
            .is_commonjs = value->is_commonjs_module,
            .ignores_marker = value->tag == MODULE_TAG_IGNORES_MARKER,
            .loader = loader,
            .encoding = encoding,
            .contents_size = size,
            .contents = js_malloc_rt(rt, size),
        };
        *slot = cached;
        if (cached->contents)
            memcpy(cached->contents, bytes, size);
        else
            module_cached_free(rt, slot);
    }
    JS_FreeAtom(ctx, atom);
}

/// Keeps what the transpiler has answered. What another load of the file has left here in the meantime stays, unless the file
/// has changed since.
static void module_cache_keep(JSContext *ctx, JSAtom key, const BunString *name, const ModuleSourceResult *result)
{
    const void *bun_vm = lk_context(ctx)->bun_vm;
    if (!isBunTest || !result->success || !Bun__VM__useIsolationSourceProviderCache(bun_vm))
        return;
    const ModuleResolvedSource *value = &result->result.value;
    if (!module_source_can_be_kept(ctx, value))
        return;
    if (module_cache_find(ctx, key, name)) {
        module_cache_did_load(ctx, key);
        return;
    }
    JSRuntime *rt = JS_GetRuntime(ctx);
    module_cache_evict(rt, key);
    ModuleCached *cached = js_mallocz_rt(rt, sizeof(*cached));
    if (!cached)
        return;
    ModuleCached **slot = module_cache_slot(rt, key);
    *cached = (ModuleCached){
        .key = JS_DupAtom(ctx, key),
        .code = module_string_share(&value->source_code),
        .url = module_string_share(&value->source_url),
        .made_for = module_cache_made_for(bun_vm, name),
        .is_commonjs = value->is_commonjs_module,
        .ignores_marker = value->tag == MODULE_TAG_IGNORES_MARKER,
    };
    *slot = cached;
    module_cache_did_load(ctx, key);
}

static JSValue module_new_realm_object(JSContext *ctx, JSClassID id, JSValueConst prototype)
{
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, id);
    if (!JS_IsException(object))
        JS_SetOpaque(object, js_realm_edge_hold(JS_VALUE_GET_PTR(object), ctx));
    return object;
}

static JSContext *module_realm_of(JSValueConst value)
{
    JSClassID id;
    return JS_GetAnyOpaque(value, &id);
}

/// What a module object holds to say which context it belongs to.
static JSValue module_realm_marker(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_REALM]))) {
        JSValue marker = module_new_realm_object(ctx, module_classes(JS_GetRuntime(ctx))->realm, JS_NULL);
        if (JS_IsException(marker))
            return marker;
        module_value_set(ctx, state, MODULE_REALM, marker);
    }
    return js_dup(WriteBarrier_get(&state->values[MODULE_REALM]));
}

/// Calls `edge` for the values that a `Module` object keeps in native memory, under the names of its properties.
void lk_module_each_field(JSRuntime *rt, JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
    static const struct {
        ModuleSlot slot;
        const char *name;
    } fields[] = {
        { MODULE_SLOT_ID, "id" },
        { MODULE_SLOT_FILENAME, "filename" },
        { MODULE_SLOT_PATHS, "paths" },
        { MODULE_SLOT_COMPILE, "_compile" },
        { MODULE_SLOT_CHILDREN, "children" },
    };
    ModuleClasses *classes = lk_runtime_state(rt, LK_UNIT_MODULE, &module_classes_ops);
    LkInstance *instance = classes->object ? lk_instance_of(value, classes->object) : NULL;
    for (size_t i = 0; instance && i < countof(fields); i++)
        edge(opaque, fields[i].name, WriteBarrier_get(lk_slot(instance, fields[i].slot)));
}

/// The children of a `Module` object whose `children` nothing has read yet. A heap snapshot lists an edge to each of them,
/// as if the object held them itself.
void lk_module_each_child(JSRuntime *rt, JSValueConst value, void (*child)(void *opaque, JSValueConst value), void *opaque)
{
    ModuleClasses *classes = lk_runtime_state(rt, LK_UNIT_MODULE, &module_classes_ops);
    LkInstance *instance = classes->object ? lk_instance_of(value, classes->object) : NULL;
    if (!instance || ((ModuleObject *)instance->native)->are_children_exposed)
        return;
    JSValueConst children = WriteBarrier_get(lk_slot(instance, MODULE_SLOT_CHILDREN));
    if (!JS_IsObject(children) || !js_has_fast_elements(JS_VALUE_GET_OBJ(children)))
        return;
    const JSObject *array = JS_VALUE_GET_OBJ(children);
    for (uint32_t i = 0; i < js_elements_length(array); i++)
        child(opaque, js_elements_as_values(array)[i]);
}

static LkInstance *module_instance(JSContext *ctx, JSValueConst value)
{
    return lk_instance_of(value, module_classes(JS_GetRuntime(ctx))->object);
}

static ModuleObject *module_native(LkInstance *instance)
{
    return instance->native;
}

static void module_slot_set(JSContext *ctx, LkInstance *instance, ModuleSlot slot, JSValue value)
{
    lk_instance_set_slot(lk_runtime(ctx), instance, slot, value);
}

static JSValue module_weak_create(JSContext *ctx, JSValueConst target)
{
    JSValue reference = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_WEAK_REF], JS_CLASS_WEAK_REF);
    if (JS_IsException(reference))
        return reference;
    JSWeakRefData *data = js_malloc(ctx, sizeof(*data));
    if (!data) {
        JS_FreeValue(ctx, reference);
        return JS_EXCEPTION;
    }
    js_weak_ref_begin(data, target, reference);
    return reference;
}

static JSValue module_map_get(JSContext *ctx, JSValueConst map, JSValueConst key)
{
    return js_map_get(ctx, map, 1, &key, 0);
}

static bool module_map_set(JSContext *ctx, JSValueConst map, JSValueConst key, JSValueConst value)
{
    JSValueConst arguments[] = { key, value };
    JSValue result = js_map_set(ctx, map, 2, arguments, 0);
    JS_FreeValue(ctx, result);
    return !JS_IsException(result);
}

static void module_map_delete(JSContext *ctx, JSValueConst map, JSValueConst key)
{
    JS_FreeValue(ctx, js_map_delete(ctx, map, 1, &key, 0));
}

static bool module_map_has(JSContext *ctx, JSValueConst map, JSValueConst key)
{
    JSValue has = js_map_has(ctx, map, 1, &key, 0);
    return !JS_IsException(has) && JS_VALUE_GET_BOOL(has);
}

static uint32_t module_map_size(JSValueConst map)
{
    const JSMapState *state = JS_GetOpaque(map, JS_CLASS_MAP);
    return state ? state->record_count : 0;
}

/// Under `bun test --isolate=modules` the modules of the running test file are those of its graph, and whoever asks about
/// the modules of the realm means them.
static JSContext *module_file_ctx(JSContext *ctx)
{
    JSContext *file = module_classes(JS_GetRuntime(ctx))->file_realm;
    return file && lk_context_host(file) == ctx ? file : ctx;
}

/// The context whose modules what `node:module` makes belongs to: that of the graph whose script is running, if any.
static JSContext *module_caller_ctx(JSContext *ctx)
{
    JSContext *(*current)(JSContext *) = module_classes(JS_GetRuntime(ctx))->current_realm;
    JSContext *graph = current ? current(ctx) : NULL;
    return graph ? graph : module_file_ctx(ctx);
}

/// Whether the main module is that of the graph: not under `bun test --isolate=modules`, where the graph of a test file
/// runs the program's.
static bool module_has_own_main(JSContext *ctx, const ModuleState *state)
{
    return state->graph && module_classes(JS_GetRuntime(ctx))->file_realm != ctx;
}

static JSValueConst module_require_map(JSContext *ctx, ModuleState *state)
{
    if (JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_REQUIRE_MAP]))) {
        JSValue map = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, 0);
        if (JS_IsException(map))
            return map;
        module_value_set(ctx, state, MODULE_REQUIRE_MAP, map);
    }
    return WriteBarrier_get(&state->values[MODULE_REQUIRE_MAP]);
}

JSValue lk_module_require_map(JSContext *ctx)
{
    ctx = module_file_ctx(ctx);
    return js_dup(module_require_map(ctx, module_state(ctx)));
}

static JSValue module_directory(JSContext *ctx, JSValueConst filename, JSValueConst url)
{
    LkStringView path;
    if (!lk_view(ctx, filename, &path))
        return JS_EXCEPTION;
    size_t end = path.length;
    LkStringView source;
    if (JS_IsString(url) && lk_view(ctx, url, &source) && source.length && module_starts_with_view(&path, &source))
        end = source.length;
    int64_t index = module_last_index_of(&path, MODULE_SEPARATOR, end);
    return index < 0 ? JS_AtomToString(ctx, JS_ATOM_empty_string) : module_substring(ctx, filename, 0, index);
}

static JSValue module_node_dirname(JSContext *ctx, JSValueConst path)
{
    JSValueConst text = JS_GetClassID(path) == JS_CLASS_STRING ? WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(path), object_data)) : path;
    if (!JS_IsString(text))
        return module_throw_invalid_type(ctx, "path", text);
#ifdef _WIN32
    return lk_dup(Bun__Bindgen__NodePath__dirnameWin32(ctx, lk_peek(text)));
#else
    return lk_dup(Bun__Bindgen__NodePath__dirnamePosix(ctx, lk_peek(text)));
#endif
}

static JSValue module_object_create(JSContext *ctx, JSValueConst id, JSValueConst filename, JSValue dirname)
{
    if (JS_IsException(dirname))
        return dirname;
    if (JS_HasException(ctx)) {
        JS_FreeValue(ctx, dirname);
        return JS_EXCEPTION;
    }
    JSValue prototype = lk_module_prototype(ctx);
    JSValue realm = JS_IsException(prototype) ? JS_UNDEFINED : module_realm_marker(ctx);
    if (JS_IsException(realm)) {
        JS_FreeValue(ctx, prototype);
        JS_FreeValue(ctx, dirname);
        return JS_EXCEPTION;
    }
    ModuleObject *native = calloc(1, sizeof(*native));
    if (!native)
        abort();
    native->test_file = module_state(module_file_ctx(ctx))->test_file;
    JSValue object = JS_IsException(prototype) ? prototype : lk_instance_create(ctx, module_classes(JS_GetRuntime(ctx))->object, prototype, native);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) {
        free(native);
        JS_FreeValue(ctx, realm);
        JS_FreeValue(ctx, dirname);
        return object;
    }
    LkInstance *instance = module_instance(ctx, object);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_REALM, realm);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_ID, js_dup(id));
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_FILENAME, js_dup(filename));
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_DIRNAME, dirname);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_PATHS, JS_UNINITIALIZED);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_OTHER_PARENT, JS_UNINITIALIZED);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_COMPILE, JS_UNINITIALIZED);
    lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_SLOT_CHILDREN, JS_UNINITIALIZED);
    return object;
}

static bool module_set_exports(JSContext *ctx, JSValueConst module, JSValue exports)
{
    return !JS_IsException(exports) && JS_DefinePropertyValueStr(ctx, module, "exports", exports, JS_PROP_C_W_E) >= 0;
}

static bool module_set_parent(JSContext *ctx, LkInstance *instance, JSValueConst parent)
{
    JSValue reference = module_weak_create(ctx, parent);
    if (JS_IsException(reference))
        return false;
    module_slot_set(ctx, instance, MODULE_SLOT_PARENT, reference);
    return true;
}

static JSValue module_object_for_key(JSContext *ctx, JSValueConst key, JSValue exports, bool has_evaluated, JSValueConst parent)
{
    JSValue object = module_object_create(ctx, key, key, module_directory(ctx, key, JS_UNDEFINED));
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, exports);
        return object;
    }
    LkInstance *instance = module_instance(ctx, object);
    module_native(instance)->has_evaluated = has_evaluated;
    bool succeeded = module_set_exports(ctx, object, exports);
    if (module_instance(ctx, parent))
        succeeded = succeeded && module_set_parent(ctx, instance, parent);
    else
        module_slot_set(ctx, instance, MODULE_SLOT_OTHER_PARENT, js_dup(parent));
    if (succeeded)
        return object;
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

static JSValue module_bind(JSContext *ctx, JSValueConst function, JSValueConst module)
{
    return js_function_bind(ctx, function, 1, &module);
}

static JSValueConst module_requirer_of(JSContext *ctx, JSValueConst function)
{
    if (JS_GetClassID(function) != JS_CLASS_BOUND_FUNCTION)
        return JS_UNDEFINED;
    JSValueConst bound = WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(function), bound_function)->this_val);
    return module_instance(ctx, bound) ? bound : JS_UNDEFINED;
}

static bool module_make_require_functions(JSContext *ctx, ModuleState *state);

static JSValue module_new_require(JSContext *ctx, ModuleState *state, JSValueConst module)
{
    if (!module_make_require_functions(ctx, state))
        return JS_EXCEPTION;
    JSValue require = module_bind(ctx, WriteBarrier_get(&state->values[MODULE_REQUIRE]), module);
    if (JS_IsException(require))
        return require;
    JSValue resolve = module_bind(ctx, WriteBarrier_get(&state->values[MODULE_RESOLVE]), module);
    if (JS_IsException(resolve) || JS_DefinePropertyValue(ctx, require, JS_ATOM_resolve, resolve, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, require);
        return JS_EXCEPTION;
    }
    return require;
}

JSValue lk_module_create_require(JSContext *ctx, JSValueConst path)
{
    ctx = module_caller_ctx(ctx);
    JSValue module = module_object_create(ctx, path, path, module_directory(ctx, path, JS_UNDEFINED));
    if (JS_IsException(module))
        return module;
    JSValue require = module_new_require(ctx, module_state(ctx), module);
    JS_FreeValue(ctx, module);
    return require;
}

JSValue lk_module_new(JSContext *ctx, JSValueConst id, JSValueConst dirname)
{
    ctx = module_caller_ctx(ctx);
    return module_object_create(ctx, id, JS_NULL, js_dup(dirname));
}

JSValue lk_module_filename(JSContext *ctx, JSValueConst value)
{
    LkInstance *instance = module_instance(ctx, value);
    return instance ? js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME))) : JS_UNINITIALIZED;
}

static JSValue module_wrapped(JSContext *ctx, ModuleState *state, JSValue code)
{
    LkStringView text;
    if (JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])) || JS_IsException(code) || !lk_view(ctx, code, &text))
        return code;
    int64_t start = module_index_of(&text, '\n');
    if (start < 0)
        return code;
    size_t end = text.length >= (size_t)start + 4 ? text.length - 4 : (size_t)start;
    JSValue body = module_substring(ctx, code, start, end);
    JS_FreeValue(ctx, code);
    return JS_ConcatString(ctx, JS_ConcatString(ctx, js_dup(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])), body), js_dup(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_AFTER])));
}

/// The lines of JavaScriptCore under `BUN_JSC_verboseDiskCache`: by them one sees whether the bytecode of a compiled
/// program or of a `.jsc` file ran, or its text.
static uint8_t module_cache_line(bool from_bytecode)
{
    static int reports = -1;
    if (reports < 0) {
        const char *value = getenv("BUN_JSC_verboseDiskCache");
        reports = value && (!strcmp(value, "1") || !strcmp(value, "true"));
    }
    if (!reports)
        return MODULE_CACHE_SILENT;
    return from_bytecode ? MODULE_CACHE_HIT : MODULE_CACHE_MISS;
}

static void module_cache_report(uint8_t line)
{
    if (line != MODULE_CACHE_SILENT)
        fprintf(stderr, "[Disk Cache] Cache %s for sourceCode\n", line == MODULE_CACHE_HIT ? "hit" : "miss");
}

static JSValue module_evaluate_text(JSContext *ctx, JSValueConst code, JSValueConst name)
{
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, code);
    const char *file = text ? JS_ToCString(ctx, name) : NULL;
    JSValue result = file ? JS_Eval(ctx, text, length, file, JS_EVAL_TYPE_GLOBAL | lk_eval_flags_of_file(file, text, length)) : JS_EXCEPTION;
    JS_FreeCString(ctx, file);
    JS_FreeCString(ctx, text);
    return result;
}

static int module_parameter_count(JSValueConst function)
{
    if (JS_GetClassID(function) != JS_CLASS_BYTECODE_FUNCTION)
        return 0;
    return js_code_argument_count(js_object_code(JS_VALUE_GET_OBJ(function)));
}

static bool module_define_global(JSContext *ctx, const char *name, JSValue value)
{
    return JS_DefinePropertyValueStr(ctx, ctx->global_obj, name, value, JS_PROP_C_W_E) >= 0;
}

bool lk_module_define_repl_scope(JSContext *ctx, JSValueConst filename, JSValueConst dirname)
{
    JSValue module = module_object_create(ctx, filename, filename, js_dup(dirname));
    if (JS_IsException(module))
        return false;
    module_native(module_instance(ctx, module))->has_evaluated = true;
    JSValue require = module_new_require(ctx, module_state(ctx), module);
    bool succeeded = !JS_IsException(require)
        && JS_DefinePropertyValueStr(ctx, module, "require", js_dup(require), JS_PROP_C_W_E) >= 0
        && module_define_global(ctx, "require", js_dup(require)) && module_define_global(ctx, "module", js_dup(module))
        && module_define_global(ctx, "__filename", js_dup(filename)) && module_define_global(ctx, "__dirname", js_dup(dirname));
    JS_FreeValue(ctx, require);
    JS_FreeValue(ctx, module);
    return succeeded;
}

static bool module_run_as_eval_entry(JSContext *ctx, JSValueConst module, JSValueConst code, JSValueConst filename, JSValueConst dirname, JSValueConst require)
{
    JSValue exports = JS_GetPropertyStr(ctx, module, "exports");
    if (JS_IsException(exports) || !module_define_global(ctx, "exports", exports)
        || !module_define_global(ctx, "require", js_dup(require)) || !module_define_global(ctx, "module", js_dup(module))
        || !module_define_global(ctx, "__filename", js_dup(filename)) || !module_define_global(ctx, "__dirname", js_dup(dirname)))
        return false;
    JSValue result = module_evaluate_text(ctx, code, filename);
    if (JS_IsException(result))
        return false;
    Bun__VM__setEntryPointEvalResultCJS(lk_context(ctx)->bun_vm, lk_own(ctx, result));
    return true;
}

static bool module_call_wrapper(JSContext *ctx, JSValueConst module, JSValueConst function, JSValueConst filename, JSValueConst dirname, JSValueConst require)
{
    JSValue exports = JS_GetPropertyStr(ctx, module, "exports");
    if (JS_IsException(exports))
        return false;
    JSValue meta = JS_UNDEFINED;
    int count = 5;
    if (module_parameter_count(function) > 5) {
        meta = lk_module_import_meta(ctx, filename);
        if (JS_IsException(meta)) {
            JS_FreeValue(ctx, exports);
            return false;
        }
        count = 6;
    }
    JSValueConst arguments[] = { exports, require, module, filename, dirname, meta };
    JSValue result = JS_Call(ctx, function, module, count, arguments);
    JS_FreeValue(ctx, exports);
    JS_FreeValue(ctx, meta);
    JS_FreeValue(ctx, result);
    return !JS_IsException(result);
}

/// Runs the bytecode of `source` if there is any, else `code`.
static bool module_object_evaluate(JSContext *ctx, ModuleState *state, JSValueConst module, JSValueConst code, const ModuleSource *source, JSValueConst name, JSValueConst filename, JSValueConst dirname)
{
    void *bun_vm = lk_context(ctx)->bun_vm;
    ModuleObject *native = module_native(module_instance(ctx, module));
    LkStringView id;
    if (JS_IsString(WriteBarrier_get(lk_slot(module_instance(ctx, module), MODULE_SLOT_ID))) && lk_view(ctx, WriteBarrier_get(lk_slot(module_instance(ctx, module), MODULE_SLOT_ID)), &id) && module_is_text(&id, "."))
        Bun__VM__noteCommonJSEvaluation(bun_vm, lk_peek(filename));
    bool is_eval_entry = Bun__VM__specifierIsEvalEntryPoint(bun_vm, lk_peek(filename));
    JSValue function = JS_UNDEFINED;
    const ModuleBytecode *bytecode = source ? &source->bytecode : NULL;
    if (bytecode && bytecode->bytes)
        function = lk_compiled_script(ctx, bytecode->bytes, bytecode->length, name, &source->code);
    else if (!is_eval_entry)
        function = module_evaluate_text(ctx, code, name);
    if (JS_IsException(function))
        return false;
    if (!is_eval_entry)
        module_cache_report(module_cache_line(bytecode && bytecode->bytes));
    if (!is_eval_entry && !JS_IsFunction(ctx, function)) {
        JS_FreeValue(ctx, function);
        JS_ThrowTypeError(ctx, "Expected CommonJS module to have a function wrapper. If you weren't messing around with Bun's internals, this is a bug in Bun");
        return false;
    }
    JSValue require = module_new_require(ctx, state, module);
    bool succeeded = !JS_IsException(require) && JS_DefinePropertyValueStr(ctx, module, "require", js_dup(require), JS_PROP_C_W_E) >= 0;
    if (succeeded) {
        native->has_evaluated = true;
        native->has_run_as_commonjs = true;
        native->is_running = true;
        succeeded = is_eval_entry ? module_run_as_eval_entry(ctx, module, code, filename, dirname, require)
                                  : module_call_wrapper(ctx, module, function, filename, dirname, require);
        native->is_running = false;
        const LkModuleObserver *observer = module_observer(ctx);
        succeeded = succeeded && (!observer || observer->loaded(ctx, filename, module));
    }
    JS_FreeValue(ctx, require);
    JS_FreeValue(ctx, function);
    return succeeded;
}

static bool module_object_run(JSContext *ctx, ModuleState *state, JSValueConst module, ModuleSource *source)
{
    LkInstance *instance = module_instance(ctx, module);
    ModuleObject *native = module_native(instance);
    native->ignores_marker = source->ignores_marker;
    if (native->has_evaluated)
        return true;
    ModuleBytecode bytecode = source->bytecode;
    source->bytecode = (ModuleBytecode){ 0 };
    if (bytecode.bytes && (!JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])) || Bun__VM__specifierIsEvalEntryPoint(lk_context(ctx)->bun_vm, lk_peek(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME))))))
        module_bytecode_free(&bytecode);
    JSValue code = bytecode.bytes ? JS_UNDEFINED : module_wrapped(ctx, state, lk_from_bun(ctx, &source->code));
    ModuleSource compiled = { .bytecode = bytecode };
    if (bytecode.bytes)
        compiled.code = module_string_move(&source->code);
    JSValue filename = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME)));
    JSValue url = module_string_is_empty(&source->url) ? js_dup(filename) : lk_from_bun(ctx, &source->url);
    bool succeeded = !JS_IsException(code) && !JS_IsException(url);
    if (succeeded && JS_IsString(filename)) {
        LkStringView path;
        LkStringView origin;
        lk_view(ctx, filename, &path);
        lk_view(ctx, url, &origin);
        if (path.length > origin.length && module_starts_with_view(&path, &origin)) {
            JSValue dirname = module_directory(ctx, filename, url);
            succeeded = !JS_IsException(dirname);
            if (succeeded)
                module_slot_set(ctx, instance, MODULE_SLOT_DIRNAME, dirname);
        }
    }
    if (succeeded) {
        JSValue dirname = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_DIRNAME)));
        module_source_free(source);
        succeeded = module_object_evaluate(ctx, state, module, code, &compiled, url, filename, dirname);
        JS_FreeValue(ctx, dirname);
    }
    module_source_free(&compiled);
    JS_FreeValue(ctx, url);
    JS_FreeValue(ctx, filename);
    JS_FreeValue(ctx, code);
    return succeeded;
}

static bool module_object_load(JSContext *ctx, ModuleState *state, JSValueConst module)
{
    ModuleObject *native = module_native(module_instance(ctx, module));
    if (native->has_evaluated || !native->has_pending)
        return true;
    ModuleSource source = native->pending;
    native->pending = (ModuleSource){ 0 };
    native->has_pending = false;
    bool succeeded = module_object_run(ctx, state, module, &source);
    module_source_free(&source);
    if (!succeeded) {
        JSValue error = JS_GetException(ctx);
        module_map_delete(ctx, module_require_map(ctx, state), WriteBarrier_get(lk_slot(module_instance(ctx, module), MODULE_SLOT_FILENAME)));
        JS_Throw(ctx, error);
    }
    return succeeded;
}

static bool module_object_run_for_import(JSContext *ctx, ModuleState *state, JSValueConst module, ModuleSource *source)
{
    LkValue traced = Bun__diagnosticsHook(ctx, MODULE_HOOK_REQUIRE);
    JSValueConst hook = traced == LK_EMPTY ? WriteBarrier_get(&module_settings(ctx)[MODULE_EVALUATION_HOOK]) : lk_decode(traced);
    LkInstance *instance = module_instance(ctx, module);
    ModuleObject *native = module_native(instance);
    if (!JS_IsFunction(ctx, hook) || native->has_evaluated)
        return module_object_run(ctx, state, module, source);
    module_source_free(&native->pending);
    native->pending = *source;
    native->has_pending = true;
    *source = (ModuleSource){ 0 };
    JSValue filename = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME)));
    JSValueConst arguments[] = { module, filename };
    JSValue result = JS_Call(ctx, hook, JS_UNDEFINED, 2, arguments);
    JS_FreeValue(ctx, filename);
    JS_FreeValue(ctx, result);
    return !JS_IsException(result);
}

static JSValue module_enter_file(JSContext *ctx, ModuleState *state)
{
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JS_SetAsyncContext(ctx->rt, js_dup(WriteBarrier_get(&state->values[MODULE_FILE_CONTEXT])));
    lk_field_clear(ctx->rt, &state->values[MODULE_FILE_CONTEXT]);
    if (state->enter_graph) {
        JSValue outer = state->enter_graph(ctx);
        if (!JS_IsUninitialized(outer))
            JS_FreeValue(ctx, outer);
    }
    return previous;
}

static void module_leave_file(JSContext *ctx, ModuleState *state, JSValue previous)
{
    module_value_set(ctx, state, MODULE_FILE_CONTEXT, JS_GetAsyncContext(ctx->rt));
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_FILE_CONTEXT])))
        lk_runtime(ctx)->has_file_context = true;
    JS_SetAsyncContext(ctx->rt, previous);
}

void lk_module_forget_file_context(JSContext *ctx)
{
    module_value_set(ctx, module_state(ctx), MODULE_FILE_CONTEXT, JS_UNDEFINED);
}

void lk_module_set_evaluation_hook(JSContext *ctx, JSValueConst function)
{
    module_value_set(ctx, module_state(lk_context_host(ctx)), MODULE_EVALUATION_HOOK, js_dup(function));
}

static bool module_refuses_strings(JSContext *ctx)
{
    if (Bun__codeGenerationFromStrings() != 2)
        return false;
    JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, "Code generation from strings disallowed for this context"));
    return true;
}

extern bool Bun__isObjectURLOfFile(const BunString *url);

/// Code of a `data:` or `blob:` URL, except JSON, under `--disallow-code-generation-from-strings=strict`. A `blob:` URL of a file is
/// that file.
static bool module_refuses_url_source(JSContext *ctx, JSValueConst key, const ModuleSourceResult *result)
{
    if (!result->success || result->result.value.tag == MODULE_TAG_JSON || Bun__codeGenerationFromStrings() != 2)
        return false;
    LkStringView view;
    if (!lk_view(ctx, key, &view) || (!module_has_prefix(&view, "data:") && !module_has_prefix(&view, "blob:")))
        return false;
    if (module_has_prefix(&view, "blob:")) {
        BunString url = lk_to_bun(ctx, key);
        bool is_of_file = Bun__isObjectURLOfFile(&url);
        module_string_free(&url);
        if (is_of_file)
            return false;
    }
    return module_refuses_strings(ctx);
}

static int module_ensure_can_compile(JSContext *ctx, const JSCompileInfo *info, void *opaque)
{
    if (Bun__codeGenerationFromStrings() == 0)
        return 0;
    const char *message = Bun__isCodeGenerationDisallowedByTrimming()
        ? "Code generation from strings disallowed for this context: eval() and new Function() were removed by --trim because your code never uses them. To keep them, add \"interpreter\" to compile.trim.allow in Bun.build()."
        : "Code generation from strings disallowed for this context";
    JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, message));
    return -1;
}

/// Into a field of the entry. `value` goes over.
static void module_entry_put(ModuleEntry *entry, WriteBarrier *field, JSValue value)
{
    WriteBarrier_setOwned(entry->realm->rt, field, entry->realm, value);
}

static void module_entry_fail(JSContext *ctx, ModuleEntry *entry)
{
    entry->status = MODULE_FAILED;
    module_entry_put(entry, &entry->error, JS_GetException(ctx));
}

static void module_entry_forget(JSContext *ctx, ModuleEntry *entry)
{
    module_entry_fail(ctx, entry);
    entry->can_retry = true;
}

static void module_load_fail(JSContext *ctx, ModuleLoad *load);
static JSValue module_meta_url(JSContext *ctx, JSValueConst key);

static void module_load_advance(JSContext *ctx, ModuleState *state, ModuleLoad *load);

static bool module_load_push(JSContext *ctx, ModuleLoad *load, ModuleEntry *entry, ModuleEntry *importer, bool is_wakeup)
{
    if (js_resize_array(ctx, (void **)&load->stack, sizeof(*load->stack), &load->stack_size, load->stack_count + 1))
        return false;
    load->stack[load->stack_count++] = (ModuleStep){ entry, importer, is_wakeup };
    return true;
}

static void module_entry_wake(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    ModuleLoad **waiting = entry->waiting;
    int count = entry->waiting_count;
    entry->waiting = NULL;
    entry->waiting_count = entry->waiting_size = 0;
    for (int i = 0; i < count; i++) {
        ModuleLoad *load = waiting[i];
        load->pending--;
        if (!load->is_done && module_load_push(ctx, load, entry, NULL, true))
            module_load_advance(ctx, state, load);
        else if (!load->is_done)
            module_load_fail(ctx, load);
        module_load_release(JS_GetRuntime(ctx), load);
    }
    js_free(ctx, waiting);
}

static JSModuleDef *module_compile_text(JSContext *ctx, ModuleEntry *entry, ModuleSource *source)
{
    JSValue code = lk_from_bun(ctx, &source->code);
    module_source_free(source);
    size_t length;
    const char *text = JS_IsException(code) ? NULL : JS_ToCStringLen(ctx, &length, code);
    JS_FreeValue(ctx, code);
    const char *name = text ? JS_AtomToCString(ctx, entry->key) : NULL;
    JSModuleDef *definition = name ? module_compile(ctx, text, length, name, entry->keeps_completion ? JS_EVAL_FLAG_COMPLETION : 0) : NULL;
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, text);
    return definition;
}

static JSValue module_filename_of_entry(JSContext *ctx, ModuleEntry *entry)
{
    JSValue key = JS_AtomToString(ctx, entry->key);
    if (!entry->path_length || JS_IsException(key))
        return key;
    JSValue path = module_substring(ctx, key, 0, entry->path_length);
    JS_FreeValue(ctx, key);
    return path;
}

/// Whether the key is one of a `.cjs` or `.cts` file that has run as CommonJS. Below zero on an error.
static int module_entry_has_run_as_commonjs(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    JSValue key = JS_AtomToString(ctx, entry->key);
    LkStringView view;
    if (JS_IsException(key) || !lk_view(ctx, key, &view)) {
        JS_FreeValue(ctx, key);
        return -1;
    }
    int64_t query = module_index_of(&view, '?');
    size_t end = query < 0 ? view.length : (size_t)query;
    if (!module_has_suffix(&view, end, ".cjs") && !module_has_suffix(&view, end, ".cts")) {
        JS_FreeValue(ctx, key);
        return 0;
    }
    JSValueConst map = module_require_map(ctx, state);
    JSValue existing = JS_IsException(map) ? JS_EXCEPTION : module_map_get(ctx, map, key);
    JS_FreeValue(ctx, key);
    if (JS_IsException(existing))
        return -1;
    LkInstance *instance = module_instance(ctx, existing);
    bool has_run = instance && module_native(instance)->has_run_as_commonjs;
    JS_FreeValue(ctx, existing);
    return has_run;
}

/// The program of `bun -p` always runs from its text: the bytecode of a compile cache does not keep the value to print.
/// The ES module text of a `.cjs` or `.cts` file that exports and imports nothing and does not await at its top level does
/// not run if the file has run as CommonJS.
static bool module_entry_compile(JSContext *ctx, ModuleEntry *entry, ModuleSource *source)
{
    JSModuleDef *definition;
    entry->keeps_completion = lk_realm_is_for_eval(ctx) && Bun__VM__specifierIsEvalEntryPoint(lk_context(ctx)->bun_vm, lk_own(ctx, JS_AtomToString(ctx, entry->key)));
    bool from_bytecode = source->bytecode.bytes && !entry->keeps_completion;
    if (from_bytecode) {
        definition = module_read_bytecode(ctx, source, entry->key);
        module_source_free(source);
    } else {
        definition = module_compile_text(ctx, entry, source);
    }
    if (!definition)
        return false;
    entry->cache_line = module_cache_line(from_bytecode);
    if (!definition->export_entries_count && !definition->star_export_entries_count && !definition->req_module_entries_count && !definition->has_tla) {
        int has_run = module_entry_has_run_as_commonjs(ctx, module_state(ctx), entry);
        if (has_run) {
            ModuleExports none = { 0 };
            js_free_module_def(ctx, definition);
            return has_run > 0 && module_entry_synthesize(ctx, entry, &none, JS_UNDEFINED);
        }
    }
    JSValue filename = module_filename_of_entry(ctx, entry);
    if (JS_IsException(filename))
        return false;
    BunString path = lk_to_bun(ctx, filename);
    JS_FreeValue(ctx, filename);
    Bun__storeWaitingSourceMap(lk_context(ctx)->bun_vm, &path);
    module_string_free(&path);
    entry->dependencies = js_mallocz(ctx, sizeof(*entry->dependencies) * (definition->req_module_entries_count + 1));
    if (!entry->dependencies)
        return false;
    JSValue key = JS_AtomToString(ctx, entry->key);
    JSValue meta = JS_IsException(key) ? key : lk_module_import_meta(ctx, key);
    JS_FreeValue(ctx, key);
    if (JS_IsException(meta))
        return false;
    WriteBarrier_setOwned(ctx->rt, &definition->meta_obj, definition, meta);
    entry->definition = definition;
    if (entry->is_evicted && !isBunTest)
        module_rename(ctx, module_state(ctx), definition);
    return true;
}

static bool module_entry_set_commonjs(JSContext *ctx, ModuleEntry *entry, JSValueConst module)
{
    JSValue exported = JS_GetPropertyStr(ctx, module, "exports");
    if (JS_IsException(exported))
        return false;
    ModuleExports exports = { 0 };
    bool succeeded = module_exports_of_commonjs(ctx, &exports, exported, module_native(module_instance(ctx, module))->ignores_marker);
    bool has_waiting = false;
    for (int i = 0; succeeded && i < exports.count; i++)
        has_waiting = has_waiting || JS_IsUninitialized(exports.values[i]);
    succeeded = succeeded && module_entry_synthesize(ctx, entry, &exports, has_waiting ? exported : JS_UNDEFINED);
    module_exports_free(ctx, &exports);
    JS_FreeValue(ctx, exported);
    return succeeded;
}

static JSValue module_create_for_import(JSContext *ctx, ModuleState *state, JSValueConst filename, JSValueConst existing, ModuleSource *source)
{
    JSValueConst map = module_require_map(ctx, state);
    JSValue id = module_map_size(map) == 0 ? JS_NewString(ctx, ".") : js_dup(filename);
    JSValue url = module_string_is_empty(&source->url) ? JS_UNDEFINED : lk_from_bun(ctx, &source->url);
    JSValue module = JS_IsException(id) || JS_IsException(url) ? JS_EXCEPTION : module_object_create(ctx, id, filename, module_directory(ctx, filename, url));
    JS_FreeValue(ctx, id);
    JS_FreeValue(ctx, url);
    if (JS_IsException(module))
        return module;
    bool is_replaced = !module_instance(ctx, existing) && JS_ToBool(ctx, existing) > 0;
    if (module_set_exports(ctx, module, JS_NewObject(ctx)) && (is_replaced || module_map_set(ctx, map, filename, module)))
        return module;
    JS_FreeValue(ctx, module);
    return JS_EXCEPTION;
}

static bool module_entry_run_commonjs(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    JSValueConst map = module_require_map(ctx, state);
    JSValue filename = module_filename_of_entry(ctx, entry);
    if (JS_IsException(filename))
        return false;
    JSValue existing = module_map_get(ctx, map, filename);
    LkInstance *instance = module_instance(ctx, existing);
    JSValue data = JS_UNDEFINED;
    if (instance && module_native(instance)->holds_typed_data) {
        data = existing;
        existing = JS_UNDEFINED;
        instance = NULL;
    }
    ModuleSource source = entry->source;
    entry->source = (ModuleSource){ 0 };
    entry->status = MODULE_RUNNING;
    bool runs = !instance && !entry->threw_in_require;
    entry->threw_in_require = false;
    JSValue module = JS_UNDEFINED;
    if (instance)
        module = js_dup(existing);
    else if (runs)
        module = module_create_for_import(ctx, state, filename, existing, &source);
    bool succeeded = !JS_IsException(module) && (JS_IsUndefined(data) || module_map_set(ctx, map, filename, data));
    if (succeeded && JS_IsObject(module)) {
        module_entry_put(entry, &entry->module, js_dup(module));
        succeeded = module_object_run_for_import(ctx, state, module, &source);
        lk_field_clear(JS_GetRuntime(ctx), &entry->module);
    }
    if (!succeeded && runs && JS_IsObject(module)) {
        JSValue current = module_map_get(ctx, map, filename);
        if (JS_VALUE_GET_TAG(current) == JS_TAG_OBJECT && JS_VALUE_GET_PTR(current) == JS_VALUE_GET_PTR(module))
            module_map_delete(ctx, map, filename);
        JS_FreeValue(ctx, current);
    }
    if (succeeded && !entry->definition) {
        ModuleExports none = { 0 };
        succeeded = JS_IsUndefined(module) ? module_entry_synthesize(ctx, entry, &none, JS_UNDEFINED) : module_entry_set_commonjs(ctx, entry, module);
    }
    if (!succeeded)
        entry->definition = NULL;
    module_source_free(&source);
    JS_FreeValue(ctx, module);
    JS_FreeValue(ctx, data);
    JS_FreeValue(ctx, existing);
    JS_FreeValue(ctx, filename);
    return succeeded;
}

static void module_entry_finish_source(JSContext *ctx, ModuleState *state, ModuleEntry *entry, bool has_module_source);

static void module_entry_use_source(JSContext *ctx, ModuleState *state, ModuleEntry *entry, bool is_synchronous)
{
    if (entry->is_source) {
        bool has_module_source = entry->source.has_module_source;
        module_source_free(&entry->source);
        module_entry_finish_source(ctx, state, entry, has_module_source);
        return;
    }
    if (!entry->source.is_commonjs) {
        if (module_entry_compile(ctx, entry, &entry->source))
            entry->status = MODULE_READY;
        else
            module_entry_fail(ctx, entry);
        return;
    }
    JSValue previous = is_synchronous ? JS_UNDEFINED : module_enter_file(ctx, state);
    bool succeeded = module_entry_run_commonjs(ctx, state, entry);
    if (!is_synchronous)
        module_leave_file(ctx, state, previous);
    if (succeeded)
        entry->status = MODULE_READY;
    else
        module_entry_fail(ctx, entry);
}

static JSValue module_arrival_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    ModuleState *state = module_state(ctx);
    if (list_empty(&state->arrivals))
        return JS_UNDEFINED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    ModuleEntry *entry = list_entry(state->arrivals.next, ModuleEntry, arrival);
    list_del(&entry->arrival);
    entry->has_arrived = false;
    module_hold(entry);
    if (entry->status == MODULE_FETCHING) {
        if (entry->has_failed) {
            entry->has_failed = false;
            entry->status = MODULE_FAILED;
            entry->can_retry = true;
        } else if (state->is_disposed) {
            module_throw_disposed(ctx);
            module_entry_forget(ctx, entry);
            module_source_free(&entry->source);
        } else {
            module_entry_use_source(ctx, state, entry, false);
        }
        module_entry_wake(ctx, state, entry);
    } else {
        module_source_free(&entry->source);
    }
    module_unhold(entry);
    lk_scope_close(runtime, mark);
    return JS_UNDEFINED;
}

static void module_entry_arrive(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    if (entry->has_arrived)
        return;
    entry->has_arrived = true;
    list_add_tail(&entry->arrival, &state->arrivals);
    if (JS_EnqueueJob(ctx, module_arrival_job, 0, NULL) < 0)
        abort();
}

/// `data` is the address of the entry.
static JSValue module_late_arrival_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    int64_t address = 0;
    JS_ToInt64(ctx, &address, argv[0]);
    ModuleEntry *entry = (ModuleEntry *)(uintptr_t)address;
    entry->addresses_out--;
    if (entry->status == MODULE_FETCHING)
        module_entry_arrive(ctx, module_state(ctx), entry);
    return JS_UNDEFINED;
}

/// CommonJS code that a plugin has given runs one job later than a file: what the same load has asked the plugins for and what is
/// there after a single `await` can be required by it.
static void module_entry_arrive_late(JSContext *ctx, ModuleEntry *entry)
{
    JSValue address = JS_NewInt64(ctx, (uintptr_t)entry);
    entry->addresses_out++;
    if (JS_EnqueueJob(ctx, module_late_arrival_job, 1, vc(&address)) < 0)
        abort();
    JS_FreeValue(ctx, address);
}

typedef struct ModuleHeldFile {
    ModuleEntry *entry;
    JSContext *ctx;
    ModuleSource source;
} ModuleHeldFile;

void Bun__HeldCommonJSFile__destroy(ModuleHeldFile *file)
{
    module_source_free(&file->source);
    free(file);
}

void Bun__HeldCommonJSFile__handToLoader(ModuleHeldFile *file)
{
    ModuleEntry *entry = file->entry;
    entry->addresses_out--;
    if (entry->status != MODULE_FETCHING || entry->has_arrived)
        return;
    module_source_free(&entry->source);
    entry->source = file->source;
    file->source = (ModuleSource){ 0 };
    module_entry_arrive(file->ctx, module_state(file->ctx), entry);
}

static bool module_is_ascii(const void *characters, size_t length)
{
    const uint8_t *bytes = characters;
    size_t i = 0;
    while (i < length && !(bytes[i] & 0x80))
        i++;
    return i == length;
}

static JSValue module_parse_json(JSContext *ctx, const BunString *source)
{
    JSValue text = lk_from_bun(ctx, source);
    LkStringView view;
    if (!JS_IsException(text) && lk_view(ctx, text, &view) && !view.is_16_bit
        && !module_is_ascii(view.characters, view.length))
        text = lk_widen(ctx, text);
    JSValue value = JS_IsException(text) ? JS_EXCEPTION : json_parse(ctx, text);
    JS_FreeValue(ctx, text);
    return value;
}

static bool module_entry_set_value(JSContext *ctx, ModuleEntry *entry, JSValueConst value, uint32_t tag)
{
    ModuleExports exports = { 0 };
    bool succeeded;
    if (tag == MODULE_TAG_EXPORT_DEFAULT_ONLY)
        succeeded = module_exports_of_value(ctx, &exports, value, false);
    else if (tag == MODULE_TAG_EXPORT_DEFAULT_OBJECT || !JS_IsObject(value) || JS_IsArray(value))
        succeeded = module_exports_of_value(ctx, &exports, value, true);
    else
        succeeded = module_exports_of_object(ctx, &exports, value, true);
    succeeded = succeeded && module_entry_synthesize(ctx, entry, &exports, JS_UNDEFINED);
    module_exports_free(ctx, &exports);
    return succeeded;
}

static bool module_exports_enumerable(JSContext *ctx, ModuleExports *exports, JSValueConst object)
{
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    bool succeeded = JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0;
    for (uint32_t i = 0; i < count && succeeded; i++)
        if (!module_exports_has(exports, names[i].atom))
            succeeded = module_exports_add(ctx, exports, names[i].atom, JS_UNDEFINED);
    JS_FreePropertyEnum(ctx, names, count);
    return succeeded;
}

/// Which rule of the C++ a built-in module follows: `appendInternalModuleExports` for one of src/js, the generator of a
/// native one, or `exportObjectProperties` for the object that exists already, of which `process` inherits exports too.
typedef enum ModuleBuiltinKind {
    MODULE_BUILTIN_SCRIPT,
    MODULE_BUILTIN_NATIVE,
    MODULE_BUILTIN_OBJECT,
    MODULE_BUILTIN_PROCESS,
} ModuleBuiltinKind;

static ModuleBuiltinKind module_builtin_kind(uint32_t id)
{
    if (id < lk_builtin_module_count)
        return MODULE_BUILTIN_SCRIPT;
    const char *name = lk_native_modules[id - lk_builtin_module_count].name;
    if (strcmp(name, "node:process") == 0)
        return MODULE_BUILTIN_PROCESS;
    return strcmp(name, "node:module") == 0 || strcmp(name, "bun") == 0 ? MODULE_BUILTIN_OBJECT : MODULE_BUILTIN_NATIVE;
}

/// A getter that the engine or Bun made: a function in C, one of `lk_new_host_function`, or one of src/js, whose bytecode
/// says so. A bound function is none of them.
static bool module_getter_is_ours(JSContext *ctx, const JSObject *getter)
{
    if (!getter)
        return false;
    if (js_class_of(getter) == JS_CLASS_C_FUNCTION || js_class_of(getter) == JS_CLASS_C_FUNCTION_DATA || js_class_of(getter) == JS_CLASS_C_CLOSURE
        || js_class_of(getter) == lk_runtime(ctx)->host_function_class)
        return true;
    return js_class_has_bytecode(js_class_of(getter)) && js_code_is(js_object_code(getter), JSCodeFlag_builtin);
}

/// Whether `holder` has the property itself. Looking runs no code, so a proxy counts as having none.
static bool module_holds(JSContext *ctx, JSValueConst holder, JSAtom name)
{
    JSObject *object = JS_VALUE_GET_OBJ(holder);
    if (js_has_own(object, name))
        return true;
    return js_is_exotic(object) && !JS_IsProxy(holder) && JS_GetOwnProperty(ctx, NULL, holder, name) > 0;
}

/// Whether an own property is read when somebody asks for the export, not while the module is made: Bun makes its value,
/// so the read is not done before it is wanted (it could open `stdin`), and it runs no code of the program, which must not
/// happen while modules are linked.
static bool module_export_waits(JSContext *ctx, JSValueConst holder, JSAtom name)
{
    JSPlace place;
    if (!js_find_own(ctx, JS_VALUE_GET_OBJ(holder), name, &place))
        return !lk_lazy_is_made(ctx, holder, name);
    if (js_place_is_unmade(place))
        return true;
    if ((place.attributes & JS_PROP_TMASK) != JS_PROP_GETSET)
        return false;
    JSObject *getter, *setter;
    js_place_get_accessor(JS_VALUE_GET_OBJ(holder), place, &getter, &setter);
    return module_getter_is_ours(ctx, getter);
}

/// As `bindInheritedMethod` of the C++: the method finds the object through `this`, which a call of the export does not
/// pass, and the bound function is named after the export.
static JSValue module_bind_inherited(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst method)
{
    JSValue bound = js_function_bind(ctx, method, 1, &object);
    if (JS_IsException(bound))
        return bound;
    JSValue key = JS_AtomToString(ctx, name);
    JSValue text = JS_IsException(key) ? key : JS_ConcatString3(ctx, "bound ", key, "");
    if (JS_IsException(text) || JS_DefinePropertyValue(ctx, bound, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, bound);
        return JS_EXCEPTION;
    }
    return bound;
}

/// What the export `name` is from now on, `JS_UNINITIALIZED` for one that waits. `holder` has the own properties of
/// `object`. Whether the property is inherited is decided before the read, because a getter can add an own one.
static JSValue module_builtin_export(JSContext *ctx, JSValueConst object, JSValueConst holder, JSAtom name, ModuleBuiltinKind kind)
{
    bool is_own = module_holds(ctx, holder, name);
    if (name == JS_ATOM_default && (!is_own || kind == MODULE_BUILTIN_OBJECT || kind == MODULE_BUILTIN_PROCESS))
        return js_dup(object);
    if (is_own && kind != MODULE_BUILTIN_NATIVE && module_export_waits(ctx, holder, name))
        return JS_UNINITIALIZED;
    JSValue value = JS_GetProperty(ctx, object, name);
    if (is_own || kind != MODULE_BUILTIN_PROCESS || !JS_IsFunction(ctx, value))
        return value;
    JSValue bound = module_bind_inherited(ctx, object, name, value);
    JS_FreeValue(ctx, value);
    return bound;
}

/// The names of the exports, then their values. The methods of `EventEmitter`, which `process` inherits, are exports of
/// `node:process` too.
static bool module_builtin_exports(JSContext *ctx, ModuleExports *exports, JSValueConst object, ModuleBuiltinKind kind)
{
    if (!JS_IsObject(object))
        return module_exports_add(ctx, exports, JS_ATOM_default, js_dup(object));
    JSValueConst holder = kind == MODULE_BUILTIN_PROCESS ? lk_process_properties(ctx, object) : object;
    bool succeeded = module_exports_enumerable(ctx, exports, holder);
    JSValue prototype = succeeded && kind == MODULE_BUILTIN_PROCESS ? JS_GetPrototype(ctx, object) : JS_NULL;
    uint32_t depth = 1;
    while (JS_IsObject(prototype) && succeeded) {
        succeeded = module_exports_enumerable(ctx, exports, prototype);
        if (!succeeded)
            break;
        JSValue next = JS_GetPrototype(ctx, prototype);
        JS_FreeValue(ctx, prototype);
        prototype = next;
        if (JS_IsObject(prototype) && ++depth > MODULE_PROTOTYPE_LIMIT) {
            JS_ThrowStackOverflow(ctx);
            succeeded = false;
        }
    }
    succeeded = succeeded && !JS_IsException(prototype);
    JS_FreeValue(ctx, prototype);
    if (succeeded && !module_exports_has(exports, JS_ATOM_default))
        succeeded = module_exports_add(ctx, exports, JS_ATOM_default, JS_UNDEFINED);
    for (int i = 0; i < exports->count && succeeded; i++) {
        JSValue value = module_builtin_export(ctx, object, holder, exports->names[i], kind);
        succeeded = !JS_IsException(value);
        if (succeeded)
            exports->values[i] = value;
    }
    return succeeded;
}

/// The exports are captured here, before anything is linked. A getter of the program runs for that, and it can load this
/// module again. An `import()` is a job, and if the getter runs the jobs itself, it waits because the entry is being
/// fetched. A `require` of an ES module that imports this one loads it a second time, and that inner load stands, whatever
/// becomes of this one.
static bool module_entry_set_builtin(JSContext *ctx, ModuleEntry *entry, uint32_t id)
{
    JSValue object = module_builtin_for_program(ctx, id);
    if (JS_IsException(object))
        return false;
    ModuleBuiltinKind kind = module_builtin_kind(id);
    ModuleExports exports = { 0 };
    entry->status = MODULE_FETCHING;
    bool succeeded = module_builtin_exports(ctx, &exports, object, kind);
    if (entry->definition)
        succeeded = succeeded || module_swallow(ctx);
    else
        succeeded = succeeded && module_entry_synthesize(ctx, entry, &exports, kind == MODULE_BUILTIN_NATIVE ? JS_UNDEFINED : object);
    module_exports_free(ctx, &exports);
    JS_FreeValue(ctx, object);
    return succeeded;
}

static JSValue module_value_of_result(JSContext *ctx, ModuleResolvedSource *value)
{
    if (value->tag == MODULE_TAG_JSON)
        return module_parse_json(ctx, &value->source_code);
    if (value->jsvalue_for_export == LK_EMPTY)
        return JS_ThrowSyntaxError(ctx, "Failed to parse Object");
    return lk_dup(value->jsvalue_for_export);
}

static bool module_tag_is_value(uint32_t tag)
{
    return tag == MODULE_TAG_JSON || tag == MODULE_TAG_EXPORTS_OBJECT || tag == MODULE_TAG_EXPORT_DEFAULT_OBJECT || tag == MODULE_TAG_EXPORT_DEFAULT_ONLY;
}

static void module_entry_fetch(JSContext *ctx, ModuleState *state, ModuleEntry *entry, JSAtom importer, bool is_synchronous);

/// Once the module of a source import is there, the file counts as loaded: `require()` of it gives its namespace, as in the
/// stock `bun`.
static void module_entry_load_beside_source(JSContext *ctx, ModuleState *state, const ModuleEntry *entry)
{
    JSValue name = JS_AtomToString(ctx, entry->key);
    LkStringView view;
    bool is_file = !JS_IsException(name) && lk_view(ctx, name, &view) && module_has_prefix(&view, "/");
    JS_FreeValue(ctx, name);
    ModuleEntry *plain = is_file ? module_entry_get(ctx, state, entry->key, entry->type) : NULL;
    if (!plain || plain->status != MODULE_NEW)
        return;
    module_entry_fetch(ctx, state, plain, JS_ATOM_NULL, true);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
}

/// The only export of the entry of a source import is the module source object of the file, or nothing where the file has
/// none. The file itself is not run.
static void module_entry_finish_source(JSContext *ctx, ModuleState *state, ModuleEntry *entry, bool has_module_source)
{
    bool has_source = has_module_source && !lk_wasm_is_off();
    JSValue object = JS_UNDEFINED;
    if (has_source) {
        BunString key = module_string_of_atom(ctx, entry->key);
        LkValue made = Bun__webAssemblyModuleSourceOfFile(ctx, &key);
        module_string_free(&key);
        if (made == LK_EMPTY) {
            module_entry_forget(ctx, entry);
            return;
        }
        object = lk_dup(made);
    }
    entry->has_source = has_source;
    if (module_entry_set_value(ctx, entry, object, MODULE_TAG_EXPORT_DEFAULT_ONLY))
        entry->status = MODULE_READY;
    else
        module_entry_forget(ctx, entry);
    JS_FreeValue(ctx, object);
    if (has_source && entry->status == MODULE_READY)
        module_entry_load_beside_source(ctx, state, entry);
}

/// What the transpiler says of the file is all that `import source` takes from it. A file that does not parse fails all the
/// same.
static void module_entry_accept_source(JSContext *ctx, ModuleState *state, ModuleEntry *entry, ModuleSourceResult *result)
{
    ModuleResolvedSource *value = &result->result.value;
    bool has_module_source = value->has_module_source;
    bool is_broken = false;
    if (!has_module_source && !value->is_commonjs_module && module_tag_is_value(value->tag)) {
        JSValue exported = module_value_of_result(ctx, value);
        is_broken = JS_IsException(exported);
        JS_FreeValue(ctx, exported);
    }
    module_result_free(result);
    if (is_broken)
        module_entry_forget(ctx, entry);
    else
        module_entry_finish_source(ctx, state, entry, has_module_source);
}

/// While `build.module()` or a mock stands for a module, no CommonJS file waits for its turn, as in Bun.
static bool module_has_virtual_modules(JSContext *ctx)
{
    JSValue modules = lk_plugins_virtual_modules(ctx, false);
    bool has_some = JS_IsObject(modules);
    JS_FreeValue(ctx, modules);
    return has_some;
}

static void module_entry_accept(JSContext *ctx, ModuleState *state, ModuleEntry *entry, ModuleSourceResult *result, bool is_synchronous, bool can_wait, bool is_of_plugin)
{
    if (!result->success) {
        JS_Throw(ctx, lk_dup(result->result.error));
        module_entry_forget(ctx, entry);
        return;
    }
    JSValue name = JS_AtomToString(ctx, entry->key);
    bool is_refused = module_refuses_url_source(ctx, name, result);
    JS_FreeValue(ctx, name);
    if (is_refused) {
        module_result_free(result);
        module_entry_forget(ctx, entry);
        return;
    }
    ModuleResolvedSource *value = &result->result.value;
    bool succeeded = true;
    if (entry->is_source) {
        module_entry_accept_source(ctx, state, entry, result);
        return;
    }
    if (value->is_commonjs_module) {
        ModuleSource source = module_source_take(ctx, value);
        BunString key = module_string_of_atom(ctx, entry->key);
        void *bun_vm = lk_context(ctx)->bun_vm;
        module_source_free(&entry->source);
        if (is_synchronous) {
            entry->source = source;
            module_entry_use_source(ctx, state, entry, true);
            module_string_free(&key);
            module_result_free(result);
            return;
        }
        entry->status = MODULE_FETCHING;
        if (can_wait && JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])) && !module_has_virtual_modules(ctx)
            && Bun__waitsForOtherImports(bun_vm, &key)) {
            ModuleHeldFile *file = malloc(sizeof(*file));
            if (!file)
                abort();
            *file = (ModuleHeldFile){ .entry = entry, .ctx = ctx, .source = source };
            entry->addresses_out++;
            Bun__holdCommonJSFile(bun_vm, file);
        } else {
            entry->source = source;
            if (is_of_plugin)
                module_entry_arrive_late(ctx, entry);
            else
                module_entry_arrive(ctx, state, entry);
        }
        module_string_free(&key);
        module_result_free(result);
        return;
    }
    if (module_tag_is_value(value->tag)) {
        JSValue exported = module_value_of_result(ctx, value);
        succeeded = !JS_IsException(exported) && module_entry_set_value(ctx, entry, exported, value->tag);
        JS_FreeValue(ctx, exported);
    } else if (value->tag & MODULE_TAG_BUILTIN) {
        succeeded = module_entry_set_builtin(ctx, entry, value->tag & (MODULE_TAG_BUILTIN - 1));
    } else {
        ModuleSource source = module_source_take(ctx, value);
        succeeded = module_entry_compile(ctx, entry, &source);
        if (!succeeded && is_of_plugin && !is_synchronous) {
            module_result_free(result);
            module_entry_fail(ctx, entry);
            return;
        }
    }
    module_result_free(result);
    if (succeeded)
        entry->status = MODULE_READY;
    else
        module_entry_forget(ctx, entry);
}

void Bun__onFulfillAsyncModule(JSContext *ctx, LkValue promise, LkValue module_loader, ModuleSourceResult *result, const BunString *specifier, const BunString *referrer)
{
    ModuleState *state = module_state(ctx);
    JSValue name = lk_from_bun(ctx, specifier);
    JSAtom key = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    if (key == JS_ATOM_NULL)
        return;
    ModuleEntry *entry = state->table[key & (state->table_size - 1)];
    while (entry && (entry->key != key || lk_peek(WriteBarrier_get(&entry->promise)) != promise))
        entry = entry->hash_next;
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    for (int i = 0; !entry && i < 2; i++) {
        list_for_each(el, lists[i]) {
            ModuleEntry *other = list_entry(el, ModuleEntry, link);
            if (lk_peek(WriteBarrier_get(&other->promise)) == promise)
                entry = other;
        }
    }
    JS_FreeAtom(ctx, key);
    if (!entry)
        return;
    lk_field_clear(JS_GetRuntime(ctx), &entry->promise);
    if (entry->status != MODULE_FETCHING)
        return;
    if (entry->type == JS_ATOM_empty_string)
        module_cache_keep(ctx, entry->key, specifier, result);
    module_source_free(&entry->source);
    if (result->success)
        entry->source = module_source_take(ctx, &result->result.value);
    else
        module_entry_put(entry, &entry->error, lk_dup(result->result.error));
    entry->has_failed = !result->success;
    module_entry_arrive(ctx, state, entry);
}

static uint8_t module_loader_named(const LkStringView *name)
{
    static const struct {
        const char *name;
        uint8_t loader;
    } loaders[] = {
        { "js", MODULE_LOADER_JS },
        { "jsx", MODULE_LOADER_JSX },
        { "ts", MODULE_LOADER_TS },
        { "tsx", MODULE_LOADER_TSX },
        { "json", MODULE_LOADER_JSON },
        { "jsonc", MODULE_LOADER_JSONC },
        { "json5", MODULE_LOADER_JSON5 },
        { "toml", MODULE_LOADER_TOML },
        { "yaml", MODULE_LOADER_YAML },
        { "md", MODULE_LOADER_MD },
        { "xml", MODULE_LOADER_XML },
        { "text", MODULE_LOADER_TEXT },
        { "css", MODULE_LOADER_CSS },
    };
    for (size_t i = 0; i < countof(loaders); i++)
        if (module_is_text(name, loaders[i].name))
            return loaders[i].loader;
    return MODULE_LOADER_NONE;
}

typedef struct ModuleAnswer {
    bool is_object;
    JSValue object;
    ModuleSourceResult result;
} ModuleAnswer;

static bool module_transpile_contents(JSContext *ctx, const BunString *key, JSValueConst contents, uint8_t loader, ModuleSourceResult *result)
{
    static const char *const refusal = "Expected \"contents\" to be a string, an ArrayBufferView or an ArrayBuffer";
    EncodedSlice slice = { 0 };
    uint8_t *copy = NULL;
    if (JS_IsString(contents)) {
        LkStringView view;
        if (!lk_view(ctx, contents, &view))
            return false;
        slice.ptr = (const unsigned char *)((uintptr_t)view.characters | (view.is_16_bit ? LK_SLICE_UTF16 : 0));
        slice.len = view.length;
    } else {
        size_t offset = 0;
        size_t length = 0;
        JSValue buffer;
        if (JS_GetTypedArrayType(contents) >= 0) {
            buffer = JS_GetTypedArrayBuffer(ctx, contents, &offset, &length, NULL);
        } else if (JS_IsDataView(contents)) {
            JSTypedArray *data = js_fields(JS_VALUE_GET_OBJ(contents), typed_array);
            buffer = js_dup(JS_MKPTR(JS_TAG_OBJECT, data->buffer));
            offset = data->offset;
            length = data->length;
        } else {
            JSClassID id = JS_GetClassID(contents);
            if (id != JS_CLASS_ARRAY_BUFFER && id != JS_CLASS_SHARED_ARRAY_BUFFER) {
                JS_ThrowPlainError(ctx, "%s", refusal);
                return false;
            }
            buffer = js_dup(contents);
            length = SIZE_MAX;
        }
        size_t available;
        uint8_t *bytes = JS_IsException(buffer) ? NULL : JS_GetArrayBuffer(ctx, &available, buffer);
        if (bytes && length == SIZE_MAX)
            length = available;
        if (bytes && length && offset <= available && length <= available - offset) {
            copy = js_malloc(ctx, length);
            if (copy)
                memcpy(copy, bytes + offset, length);
            slice.ptr = (const unsigned char *)((uintptr_t)copy | LK_SLICE_UTF8);
            slice.len = length;
        }
        JS_FreeValue(ctx, buffer);
        if (JS_HasException(ctx)) {
            js_free(ctx, copy);
            return false;
        }
    }
    if (module_refuses_strings(ctx)) {
        js_free(ctx, copy);
        return false;
    }
    module_transpile_answer(ctx, key, &slice, loader, result);
    js_free(ctx, copy);
    return true;
}

static bool module_read_answer(JSContext *ctx, const BunString *key, const BunString *type, JSValueConst value, bool is_mock, ModuleAnswer *answer)
{
    if (!JS_IsObject(value)) {
        JS_ThrowPlainError(ctx, "Expected module mock to return an object");
        return false;
    }
    if (is_mock) {
        answer->is_object = true;
        answer->object = js_dup(value);
        return true;
    }
    uint8_t loader = Bun__getDefaultLoader(ctx, key, type);
    JSValue named = JS_GetPropertyStr(ctx, value, "loader");
    if (JS_IsException(named))
        return false;
    if (!JS_IsUndefined(named) && !JS_IsNull(named)) {
        JSValue text = JS_ToStringFree(ctx, named);
        LkStringView view;
        if (JS_IsException(text) || !lk_view(ctx, text, &view)) {
            JS_FreeValue(ctx, text);
            return false;
        }
        bool is_object = module_is_text(&view, "object");
        loader = module_loader_named(&view);
        JS_FreeValue(ctx, text);
        if (is_object) {
            answer->object = JS_GetPropertyStr(ctx, value, "exports");
            if (JS_IsException(answer->object))
                return false;
            answer->is_object = JS_IsObject(answer->object);
            if (!answer->is_object) {
                JS_FreeValue(ctx, answer->object);
                answer->object = JS_UNDEFINED;
                JS_ThrowTypeError(ctx, "\"object\" loader must return an \"exports\" object");
            }
            return answer->is_object;
        }
    }
    if (loader == MODULE_LOADER_NONE) {
        JS_ThrowPlainError(ctx, "Expected loader to be one of \"js\", \"jsx\", \"object\", \"ts\", \"tsx\", \"json\", \"jsonc\", \"json5\", \"toml\", \"yaml\", \"xml\", \"text\", \"md\", or \"css\"");
        return false;
    }
    JSValue contents = JS_GetPropertyStr(ctx, value, "contents");
    bool succeeded = !JS_IsException(contents) && module_transpile_contents(ctx, key, contents, loader, &answer->result);
    JS_FreeValue(ctx, contents);
    return succeeded;
}

static bool module_entry_set_object(JSContext *ctx, ModuleEntry *entry, JSValueConst object)
{
    ModuleExports exports = { 0 };
    bool succeeded = module_exports_of_object(ctx, &exports, object, false) && module_entry_synthesize(ctx, entry, &exports, JS_UNDEFINED);
    module_exports_free(ctx, &exports);
    return succeeded;
}

static bool module_is_live(const JSModuleDef *definition)
{
    return definition && lk_module_live_is(WriteBarrier_get(&definition->module_ns));
}

/// Gives the module of a mock the export `name`, unless it has it. False with an exception.
static bool module_add_live_export(JSContext *ctx, JSModuleDef *definition, JSAtom name)
{
    if (find_export_entry(ctx, definition, name))
        return true;
    JSBinding binding;
    JSValue reader = lk_module_live_reader(ctx, WriteBarrier_get(&definition->module_ns), name, false);
    return !JS_IsException(reader) && js_binding_make_export(ctx, definition, JS_ATOM_NULL, name, reader, &binding);
}

static bool module_add_live_exports(JSContext *ctx, JSModuleDef *definition, JSValueConst mock)
{
    JSValue exports = lk_module_mock_exports(ctx, mock);
    JSPropertyEnum *names;
    uint32_t count;
    bool succeeded = !JS_IsException(exports) && JS_GetOwnPropertyNames(ctx, &names, &count, exports, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0;
    JS_FreeValue(ctx, exports);
    if (!succeeded)
        return false;
    for (uint32_t i = 0; i < count && succeeded; i++)
        succeeded = module_add_live_export(ctx, definition, names[i].atom);
    JS_FreePropertyEnum(ctx, names, count);
    return succeeded;
}

/// Makes the module of a mock. Its variables and its namespace read what the factory has returned when they are read.
static bool module_entry_set_mock(JSContext *ctx, ModuleEntry *entry, JSValueConst mock)
{
    JSModuleDef *definition = js_new_module_def(ctx, JS_DupAtom(ctx, entry->key));
    if (!definition)
        return false;
    definition->init_func = module_initialize_synthetic;
    definition->resolved = true;
    definition->func_created = true;
    JSValue namespace = lk_module_live_namespace(ctx, mock);
    if (!JS_IsException(namespace))
        WriteBarrier_setOwned(ctx->rt, &definition->module_ns, definition, namespace);
    if (JS_IsException(namespace) || !module_add_live_exports(ctx, definition, mock)) {
        js_free_module_def(ctx, definition);
        return false;
    }
    entry->definition = definition;
    entry->is_prepared = true;
    return true;
}

/// The function that the engine runs for the module of a mock once the original has: it calls `run` and awaits it.
static JSValue module_mock_body_function(JSContext *ctx, JSValueConst run)
{
    static const char text[] = "(run => async () => { await run(); })";
    JSValue wrapper = JS_Eval(ctx, text, sizeof(text) - 1, "native", JS_EVAL_TYPE_GLOBAL);
    JSValue body = JS_IsException(wrapper) ? JS_EXCEPTION : JS_Call(ctx, wrapper, JS_UNDEFINED, 1, &run);
    JS_FreeValue(ctx, wrapper);
    return body;
}

/// The module of a mock whose factory asks for the original. As in the stock Bun it depends on the original, whose names it
/// exports too, and calls the factory once that has run.
static bool module_entry_set_mock_ahead(JSContext *ctx, ModuleState *state, ModuleEntry *entry, JSValueConst mock, JSValueConst original)
{
    JSAtom key = JS_ValueToAtom(ctx, original);
    ModuleEntry *dependency = key == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, key, entry->type);
    JSModuleDef *definition = dependency ? js_new_module_def(ctx, JS_DupAtom(ctx, entry->key)) : NULL;
    if (!definition) {
        JS_FreeAtom(ctx, key);
        return false;
    }
    definition->init_func = module_initialize_synthetic;
    definition->resolved = true;
    definition->func_created = true;
    definition->has_tla = true;
    definition->req_module_entries = js_mallocz(ctx, sizeof(*definition->req_module_entries));
    ModuleEntry **dependencies = js_mallocz(ctx, sizeof(*dependencies) * 2);
    bool succeeded = definition->req_module_entries && dependencies;
    if (succeeded) {
        definition->req_module_entries_count = definition->req_module_entries_size = 1;
        definition->req_module_entries[0] = (JSReqModuleEntry){
            .module_name = JS_DupAtom(ctx, key),
            .attributes = { JS_UNDEFINED },
            .phase = JS_IMPORT_PHASE_EVALUATION,
        };
        dependencies[0] = dependency;
        succeeded = add_star_export_entry(ctx, definition, 0) >= 0;
    }
    JS_FreeAtom(ctx, key);
    JSValue name = succeeded ? JS_AtomToString(ctx, entry->key) : JS_EXCEPTION;
    JSValue namespace = JS_IsException(name) ? JS_EXCEPTION : lk_module_live_namespace(ctx, mock);
    JSValue run = JS_IsException(namespace) ? JS_EXCEPTION : lk_module_mock_behind_original(ctx, name, namespace);
    JSValue body = JS_IsException(run) ? JS_EXCEPTION : module_mock_body_function(ctx, run);
    JS_FreeValue(ctx, run);
    JS_FreeValue(ctx, name);
    if (JS_IsException(body)) {
        JS_FreeValue(ctx, namespace);
        js_free(ctx, dependencies);
        js_free_module_def(ctx, definition);
        return false;
    }
    WriteBarrier_setOwned(ctx->rt, &definition->module_ns, definition, namespace);
    WriteBarrier_setOwned(ctx->rt, &definition->func_obj, definition, body);
    js_free(ctx, entry->dependencies);
    entry->dependencies = dependencies;
    entry->definition = definition;
    entry->is_prepared = true;
    return true;
}

/// Whether `mock` still stands for the key. The factory may have removed or replaced it while it ran: what it has returned
/// is for those who wait, and whoever asks next gets the module anew.
static bool module_is_current_mock(JSContext *ctx, JSAtom key, JSValueConst mock)
{
    JSValue name = JS_AtomToString(ctx, key);
    bool is_current = !JS_IsException(name) && lk_module_mock_is_current(ctx, name, mock);
    JS_FreeValue(ctx, name);
    return is_current;
}

static void module_entry_answered(JSContext *ctx, ModuleState *state, ModuleEntry *entry, JSValueConst value, bool is_mock, bool is_synchronous)
{
    BunString key = module_string_of_atom(ctx, entry->key);
    BunString type = module_string_of_atom(ctx, entry->type);
    ModuleAnswer answer = { .object = JS_UNDEFINED };
    bool succeeded = module_read_answer(ctx, &key, module_string_is_empty(&type) ? NULL : &type, value, is_mock, &answer);
    module_string_free(&type);
    module_string_free(&key);
    if (succeeded && !answer.is_object) {
        module_entry_accept(ctx, state, entry, &answer.result, is_synchronous, !is_synchronous && !is_mock, true);
        return;
    }
    bool is_live = succeeded && is_mock && lk_module_mock_is(ctx, answer.object);
    bool is_left = is_live && !module_is_current_mock(ctx, entry->key, answer.object);
    succeeded = succeeded && (is_live ? module_entry_set_mock(ctx, entry, answer.object) : module_entry_set_object(ctx, entry, answer.object));
    JS_FreeValue(ctx, answer.object);
    entry->is_mock = succeeded && is_mock;
    state->has_mock_modules |= entry->is_mock;
    if (succeeded)
        entry->status = MODULE_READY;
    else
        module_entry_forget(ctx, entry);
    if (succeeded && is_left)
        entry->is_left = state->has_left_mocks = true;
}

static void module_entry_transpile(JSContext *ctx, ModuleState *state, ModuleEntry *entry, bool is_synchronous)
{
    BunString key = module_string_of_atom(ctx, entry->key);
    if (!lk_bake_file_of(ctx, &key)) {
        module_string_free(&key);
        module_entry_forget(ctx, entry);
        return;
    }
    BunString type = module_string_of_atom(ctx, entry->type);
    BunString referrer = module_string_static("undefined");
    ModuleSourceResult result = { 0 };
    bool is_plain = module_string_is_empty(&type);
    void *promise = NULL;
    if (!is_plain || !module_cache_answer(ctx, entry->key, &key, &result)) {
        promise = Bun__transpileFile(lk_context(ctx)->bun_vm, ctx, &key, &referrer, is_plain ? NULL : &type, &result, !is_synchronous && !state->graph, false, MODULE_LOADER_NONE, LK_EMPTY);
        if (!promise && is_plain)
            module_cache_keep(ctx, entry->key, &key, &result);
    }
    module_string_free(&type);
    module_string_free(&key);
    if (promise) {
        module_entry_put(entry, &entry->promise, lk_dup((uintptr_t)promise));
        entry->status = MODULE_FETCHING;
    } else {
        module_entry_accept(ctx, state, entry, &result, is_synchronous, true, false);
    }
}

/// The plugins have declined after a promise. Under `bun test` they are asked before the builtins are looked up.
static void module_entry_declined(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    entry->is_passed_on = true;
    BunString key = module_string_of_atom(ctx, entry->key);
    ModuleSourceResult result = { 0 };
    if (isBunTest && Bun__fetchBuiltinModule(lk_context(ctx)->bun_vm, ctx, &key, false, &result))
        module_entry_accept(ctx, state, entry, &result, false, false, false);
    else
        module_entry_transpile(ctx, state, entry, false);
    module_string_free(&key);
}

/// `data` is the address of the entry, the question and the marker of the context whose module it is: a job runs in the context
/// of whoever settled the promise.
static JSValue module_answer_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    ctx = module_realm_of(data[2]);
    ModuleState *state = module_state(ctx);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    int64_t address = 0;
    JS_ToInt64(ctx, &address, data[0]);
    ModuleEntry *entry = (ModuleEntry *)(uintptr_t)address;
    bool is_mock = magic & 2;
    uint32_t question = 0;
    JS_ToUint32(ctx, &question, data[1]);
    entry->addresses_out--;
    module_hold(entry);
    if (question == entry->question)
        lk_field_clear(JS_GetRuntime(ctx), &entry->promise);
    if (question == entry->question && entry->status == MODULE_FETCHING && !entry->has_arrived) {
        entry->awaits_factory = entry->mock_is_gone = false;
        if (magic & 1) {
            JS_Throw(ctx, js_dup(argv[0]));
            module_entry_forget(ctx, entry);
            entry->plugin_threw = !is_mock;
        } else if (JS_IsUndefined(argv[0]) && !is_mock) {
            module_entry_declined(ctx, state, entry);
        } else {
            module_entry_answered(ctx, state, entry, argv[0], is_mock, false);
        }
        if (entry->status != MODULE_FETCHING)
            module_entry_wake(ctx, state, entry);
    }
    module_unhold(entry);
    lk_scope_close(runtime, mark);
    return JS_UNDEFINED;
}

static bool module_react(JSContext *ctx, JSValueConst promise, const JSValue handlers[2])
{
    JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
    return !JS_IsException(handlers[0]) && !JS_IsException(handlers[1]) && perform_promise_then(ctx, promise, (JSValueConst *)handlers, nobody) >= 0;
}

/// A file that a plugin answered for and that `require()` has run as CommonJS is not asked for again while `require.cache`
/// holds it. Outside of `bun test`, where a mock may have taken its place.
static bool module_entry_take_required(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    JSValue key = JS_AtomToString(ctx, entry->key);
    JSValueConst map = module_require_map(ctx, state);
    JSValue existing = JS_IsException(key) || JS_IsException(map) ? JS_EXCEPTION : module_map_get(ctx, map, key);
    JS_FreeValue(ctx, key);
    if (JS_IsException(existing)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    LkInstance *instance = module_instance(ctx, existing);
    bool is_taken = instance && module_native(instance)->has_run_as_commonjs;
    if (is_taken) {
        if (module_entry_set_commonjs(ctx, entry, existing))
            entry->status = MODULE_READY;
        else
            module_entry_forget(ctx, entry);
    }
    JS_FreeValue(ctx, existing);
    return is_taken;
}

static bool module_entry_ask_plugins(JSContext *ctx, ModuleState *state, ModuleEntry *entry, const BunString *key, bool is_synchronous)
{
    entry->is_passed_on = false;
    if (!Bun__hasPlugins(ctx) && !isBunTest)
        return false;
    if (!is_synchronous) {
        JSValue name = JS_AtomToString(ctx, entry->key);
        JSValue original = JS_UNDEFINED;
        JSValue mock = JS_IsException(name) ? JS_EXCEPTION : lk_module_mock_ahead_of_factory(ctx, name, &original);
        JS_FreeValue(ctx, name);
        if (!JS_IsUndefined(mock)) {
            bool succeeded = !JS_IsException(mock) && module_entry_set_mock_ahead(ctx, state, entry, mock, original);
            JS_FreeValue(ctx, mock);
            JS_FreeValue(ctx, original);
            entry->is_mock = succeeded;
            state->has_mock_modules |= succeeded;
            if (succeeded)
                entry->status = MODULE_READY;
            else
                module_entry_forget(ctx, entry);
            return true;
        }
    }
    if (!is_synchronous && !isBunTest && !entry->is_source && entry->type == JS_ATOM_empty_string && module_entry_take_required(ctx, state, entry))
        return true;
    BunString type = module_string_of_atom(ctx, entry->type);
    bool is_mock = false;
    entry->status = MODULE_FETCHING;
    entry->asking++;
    JSValue answer = lk_plugin_load(ctx, key, module_string_is_empty(&type) ? NULL : &type, true, &is_mock);
    entry->asking--;
    module_string_free(&type);
    if (entry->status != MODULE_FETCHING && entry->status != MODULE_FAILED) {
        if (JS_IsException(answer) && !is_synchronous)
            JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, answer);
        return true;
    }
    if (entry->status == MODULE_FAILED) {
        entry->can_retry = false;
        entry->threw_in_require = false;
        lk_field_clear(JS_GetRuntime(ctx), &entry->error);
    }
    entry->status = MODULE_NEW;
    entry->plugin_threw = false;
    if (JS_IsException(answer)) {
        module_entry_forget(ctx, entry);
        entry->plugin_threw = !is_mock;
        return true;
    }
    if (JS_IsUninitialized(answer)) {
        entry->is_passed_on = true;
        return false;
    }
    if (JS_IsPromise(answer) && JS_PromiseState(ctx, answer) != JS_PROMISE_PENDING) {
        JSValue settled = JS_PromiseResult(ctx, answer);
        bool is_rejected = JS_PromiseState(ctx, answer) == JS_PROMISE_REJECTED;
        js_promise_set_handled(ctx, answer);
        JS_FreeValue(ctx, answer);
        answer = settled;
        if (is_rejected) {
            JS_Throw(ctx, answer);
            module_entry_forget(ctx, entry);
            entry->plugin_threw = !is_mock;
            return true;
        }
        if (JS_IsUndefined(answer) && !is_mock) {
            entry->is_passed_on = true;
            return false;
        }
    }
    if (!JS_IsPromise(answer)) {
        module_entry_answered(ctx, state, entry, answer, is_mock, is_synchronous);
        JS_FreeValue(ctx, answer);
        return true;
    }
    entry->status = MODULE_FETCHING;
    entry->awaits_factory = is_mock;
    JSValue data[] = { JS_NewInt64(ctx, (uintptr_t)entry), JS_NewUint32(ctx, entry->question), module_realm_marker(ctx) };
    if (JS_IsException(data[2]))
        abort();
    JSValue handlers[] = {
        JS_NewCFunctionData(ctx, module_answer_settled, 1, is_mock ? 2 : 0, countof(data), vc(data)),
        JS_NewCFunctionData(ctx, module_answer_settled, 1, is_mock ? 3 : 1, countof(data), vc(data)),
    };
    if (module_react(ctx, answer, handlers)) {
        entry->addresses_out++;
        module_entry_put(entry, &entry->promise, is_mock ? JS_UNDEFINED : js_dup(answer));
    } else {
        module_entry_forget(ctx, entry);
    }
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    for (size_t i = 0; i < countof(data); i++)
        JS_FreeValue(ctx, data[i]);
    JS_FreeValue(ctx, answer);
    return true;
}

static void module_entry_ask_everyone(JSContext *ctx, ModuleState *state, ModuleEntry *entry, const BunString *key, bool is_synchronous)
{
    if (isBunTest && module_entry_ask_plugins(ctx, state, entry, key, is_synchronous))
        return;
    ModuleSourceResult result = { 0 };
    BunString built = { 0 };
    if (lk_bake_fetch(ctx, key, &built)) {
        result.success = true;
        result.result.value.source_code = built;
        result.result.value.source_url = module_string_of_atom(ctx, entry->key);
        module_entry_accept(ctx, state, entry, &result, is_synchronous, false, false);
        return;
    }
    if (Bun__fetchBuiltinModule(lk_context(ctx)->bun_vm, ctx, key, false, &result)) {
        module_entry_accept(ctx, state, entry, &result, is_synchronous, false, false);
        return;
    }
    if (!isBunTest && module_entry_ask_plugins(ctx, state, entry, key, is_synchronous))
        return;
    module_entry_transpile(ctx, state, entry, is_synchronous);
}

static void module_entry_fetch(JSContext *ctx, ModuleState *state, ModuleEntry *entry, JSAtom importer, bool is_synchronous)
{
    void *bun_vm = lk_context(ctx)->bun_vm;
    module_hold(entry);
    JSValue name = JS_AtomToString(ctx, entry->key);
    LkStringView view;
    bool is_addon = lk_view(ctx, name, &view) && module_has_suffix(&view, view.length, ".node");
    JS_FreeValue(ctx, name);
    if (is_addon) {
        JS_ThrowTypeError(ctx, "To load Node-API modules, use require() or process.dlopen instead of import.");
        module_entry_forget(ctx, entry);
        module_unhold(entry);
        return;
    }
    BunString key = module_string_of_atom(ctx, entry->key);
    if (is_synchronous) {
        entry->status = MODULE_NEW;
        module_entry_ask_everyone(ctx, state, entry, &key, true);
    } else {
        BunString by = importer == JS_ATOM_NULL ? (BunString){ 0 } : module_string_of_atom(ctx, importer);
        Bun__willFetch(bun_vm, 0, importer == JS_ATOM_NULL ? NULL : &by);
        module_entry_ask_everyone(ctx, state, entry, &key, false);
        if (importer != JS_ATOM_NULL && entry->status == MODULE_READY && !entry->definition->init_func)
            Bun__didFetchImport(bun_vm, &key);
        Bun__didFetch(bun_vm);
        module_string_free(&by);
    }
    module_string_free(&key);
    module_unhold(entry);
}

static JSValue module_split_file_url(JSContext *ctx, const BunString *text, JSValue *query)
{
    LkUrl url;
    if (!URL__fromString(&url, text, NULL))
        return lk_from_bun(ctx, text);
    BunString path = URL__fileSystemPath(&url);
    EncodedSlice search = URL__queryWithLeadingQuestionMark(&url);
    if (path.tag != LK_BUN_STRING_DEAD && search.len > 1)
        *query = lk_from_slice(ctx, search);
    URL__deinit(&url);
    return module_string_take(ctx, &path);
}

/// The file that an `import()` comes from: its module without the query.
static BunString module_path_of_caller(JSContext *ctx, JSAtom referrer)
{
    JSValue key = JS_AtomToString(ctx, referrer);
    LkStringView view;
    if (!JS_IsException(key) && lk_view(ctx, key, &view) && module_is_absolute(&view)) {
        int64_t query = module_index_of(&view, '?');
        if (query >= 0) {
            JSValue path = module_substring(ctx, key, 0, query);
            JS_FreeValue(ctx, key);
            key = path;
        }
    }
    BunString string = lk_to_bun(ctx, key);
    JS_FreeValue(ctx, key);
    return string;
}

/// A file that the executable holds is one module, whatever query it is asked with.
static bool module_is_held_by_executable(JSContext *ctx, JSValueConst path)
{
    BunString file = lk_to_bun(ctx, path);
    bool held = Bun__AOT__isFileInExecutable(&file);
    module_string_free(&file);
    return held;
}

/// Whether the loader has the source text of an ES module under `key`. It has none of a CommonJS module that calls
/// `import()`, or a module that was made from its exports.
static bool module_is_source_text(JSContext *ctx, JSAtom key)
{
    const ModuleEntry *entry = module_entry_of_key(module_state(ctx), key);
    return entry && entry->definition && !entry->definition->init_func;
}

static JSAtom module_resolve(JSContext *ctx, JSValueConst specifier, JSAtom referrer, bool is_statement, uint32_t *path_length)
{
    *path_length = 0;
    JSValue from_key = referrer == JS_ATOM_NULL ? JS_UNDEFINED : JS_AtomToString(ctx, referrer);
    JSValue baked = lk_bake_resolve(ctx, specifier, from_key, is_statement);
    JS_FreeValue(ctx, from_key);
    if (!JS_IsUndefined(baked)) {
        JSAtom key = JS_IsException(baked) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, baked);
        JS_FreeValue(ctx, baked);
        return key;
    }
    LkStringView view;
    JSValue text = JS_ToString(ctx, specifier);
    if (JS_IsException(text) || !lk_view(ctx, text, &view)) {
        JS_FreeValue(ctx, text);
        return JS_ATOM_NULL;
    }
    JSValue query = JS_UNDEFINED;
    if (module_has_prefix(&view, "file://")) {
        BunString url = lk_to_bun(ctx, text);
        JS_FreeValue(ctx, text);
        text = module_split_file_url(ctx, &url, &query);
        module_string_free(&url);
    }
    JSValue asked = JS_IsUndefined(query) ? js_dup(text) : JS_ConcatString(ctx, js_dup(text), js_dup(query));
    BunString request = lk_to_bun(ctx, asked);
    BunString importer = referrer == JS_ATOM_NULL ? (BunString){ .tag = LK_BUN_STRING_EMPTY }
        : is_statement                             ? module_string_of_atom(ctx, referrer)
                                                   : module_path_of_caller(ctx, referrer);
    JS_FreeValue(ctx, asked);
    JSValue resolved = JS_UNDEFINED;
    if (!JS_HasException(ctx)) {
        BunString virtual_key = Bun__resolveVirtualModule(ctx, &request, &importer);
        if (virtual_key.tag != LK_BUN_STRING_DEAD)
            resolved = module_string_take(ctx, &virtual_key);
    }
    module_string_free(&request);
    if (JS_IsUndefined(resolved) && !JS_HasException(ctx)) {
        BunString path = lk_to_bun(ctx, text);
        BunString found_query = { 0 };
        ModuleStringResult result = { 0 };
        bool resolves_statement = lk_plugins_resolve_statement(ctx, is_statement);
        Zig__GlobalObject__resolve(&result, ctx, &path, &importer, &found_query);
        lk_plugins_resolve_statement(ctx, resolves_statement);
        module_string_free(&path);
        if (JS_HasException(ctx))
            resolved = JS_EXCEPTION;
        else if (!result.success)
            resolved = JS_Throw(ctx, lk_dup(result.result.error));
        else
            resolved = lk_from_bun(ctx, &result.result.value);
        if (result.success)
            module_string_free(&result.result.value);
        if (!module_string_is_empty(&found_query)) {
            resolved = JS_ConcatString(ctx, resolved, lk_from_bun(ctx, &found_query));
        } else if (!JS_IsUndefined(query) && !JS_IsException(resolved) && lk_view(ctx, resolved, &view) && module_is_absolute(&view)
            && !module_is_held_by_executable(ctx, resolved)) {
            *path_length = view.length;
            resolved = JS_ConcatString(ctx, resolved, js_dup(query));
        }
        module_string_free(&found_query);
    }
    JS_FreeValue(ctx, query);
    JS_FreeValue(ctx, text);
    if ((module_state(ctx)->factories || module_state(ctx)->has_failed_factory) && !JS_HasException(ctx)) {
        JSValue asking = is_statement && referrer != JS_ATOM_NULL ? JS_AtomToString(ctx, referrer) : JS_UNDEFINED;
        resolved = lk_module_mock_redirect(ctx, resolved, asking);
        JS_FreeValue(ctx, asking);
    }
    if (isBunTest && referrer != JS_ATOM_NULL && !JS_HasException(ctx)) {
        JSValue from = JS_AtomToString(ctx, referrer);
        resolved = lk_module_mock_package_import(ctx, resolved, from, module_is_source_text(ctx, referrer));
        JS_FreeValue(ctx, from);
    }
    JSAtom key = JS_HasException(ctx) || JS_IsException(resolved) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, resolved);
    module_string_free(&importer);
    JS_FreeValue(ctx, resolved);
    return key;
}

static JSAtom module_type_of(JSContext *ctx, JSValueConst attributes)
{
    if (!JS_IsObject(attributes))
        return JS_DupAtom(ctx, JS_ATOM_empty_string);
    JSValue type = JS_GetPropertyStr(ctx, attributes, "type");
    if (JS_IsException(type))
        return JS_ATOM_NULL;
    JSAtom atom = JS_IsUndefined(type) ? JS_DupAtom(ctx, JS_ATOM_empty_string) : JS_ValueToAtom(ctx, type);
    JS_FreeValue(ctx, type);
    return atom;
}

typedef struct ModuleSeen {
    const JSModuleDef **definitions;
    int count;
    int size;
} ModuleSeen;

static bool module_seen_add(JSContext *ctx, ModuleSeen *seen, const JSModuleDef *definition)
{
    for (int i = 0; i < seen->count; i++)
        if (seen->definitions[i] == definition)
            return false;
    if (js_resize_array(ctx, (void **)&seen->definitions, sizeof(*seen->definitions), &seen->size, seen->count + 1))
        return false;
    seen->definitions[seen->count++] = definition;
    return true;
}

static bool module_is_asked_by_its_factory(JSContext *ctx, JSAtom key)
{
    JSValue name = JS_AtomToString(ctx, key);
    JSValue taken = lk_module_mock_redirect(ctx, js_dup(name), JS_UNDEFINED);
    bool is_redirected = !JS_IsException(name) && !JS_IsException(taken) && !JS_IsStrictEqual(ctx, name, taken);
    JS_FreeValue(ctx, taken);
    JS_FreeValue(ctx, name);
    return is_redirected;
}

static bool module_is_original_of_a_mock(JSContext *ctx, JSAtom key)
{
    const char *name = JS_AtomToCString(ctx, key);
    bool is_original = name && (strstr(name, "?actual") || strstr(name, "&actual"));
    JS_FreeCString(ctx, name);
    return is_original;
}

/// Whether the body of a module has run while the cycle that it is part of still waits: whoever evaluates the module
/// waits for the whole cycle.
static bool module_is_in_unfinished_cycle(const JSModuleDef *definition)
{
    return definition->status == JS_MODULE_STATUS_EVALUATED && !definition->eval_has_exception && definition->cycle_root
        && definition->cycle_root->status == JS_MODULE_STATUS_EVALUATING_ASYNC;
}

/// Whether a load that no factory has asked for is fetching a file of the project that is not mocked: it may import the mock,
/// which nobody can tell before it has arrived. As in the stock Bun a factory does not wait for it then.
static bool module_is_fetched_for_others(JSContext *ctx, const ModuleEntry *entry)
{
    if (entry->status != MODULE_FETCHING || entry->definition)
        return false;
    bool is_for_others = false;
    for (int i = 0; i < entry->waiting_count && !is_for_others; i++)
        is_for_others = !JS_IsObject(WriteBarrier_get(&entry->waiting[i]->context));
    if (!is_for_others)
        return false;
    JSValue name = JS_AtomToString(ctx, entry->key);
    LkStringView view;
    is_for_others = lk_view(ctx, name, &view) && !lk_module_is_in_package(&view) && !lk_module_mock_is_registered(ctx, name);
    JS_FreeValue(ctx, name);
    return is_for_others;
}

/// Whether a module cannot be linked before the factory that asks for it has ended: what it imports, directly or not,
/// is the module that the factory mocks.
static bool module_entry_waits_for_caller(JSContext *ctx, const ModuleEntry *entry, ModuleSeen *seen)
{
    const ModuleEntry **waiting = NULL;
    int count = 0, size = 0;
    bool waits = false;
    if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, 1))
        return false;
    waiting[count++] = entry;
    while (count && !waits) {
        entry = waiting[--count];
        if (!entry->definition || module_is_synthetic(entry->definition)
            || (entry->definition->status == JS_MODULE_STATUS_EVALUATED && !module_is_in_unfinished_cycle(entry->definition))
            || !module_seen_add(ctx, seen, entry->definition))
            continue;
        if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, count + entry->definition->req_module_entries_count))
            break;
        for (int i = 0; i < entry->definition->req_module_entries_count && !waits; i++) {
            const ModuleEntry *dependency = entry->dependencies[i];
            if (!dependency)
                continue;
            bool is_of_a_factory = (dependency->status == MODULE_FETCHING && !dependency->definition)
                || (dependency->definition && module_is_ahead_of_factory(dependency->definition));
            waits = is_of_a_factory && module_is_asked_by_its_factory(ctx, dependency->key);
            waiting[count++] = dependency;
        }
    }
    js_free(ctx, waiting);
    return waits;
}

/// The module that whoever runs now gets for `entry`. A factory that asks for one that waits for it gets a second one,
/// which no other finds: it is linked to the original, the first one to what the factory returns. `is_asked`: the factory
/// asks for this module itself, with `import()` or `vi.importActual()`, not one that it imports by a statement.
static ModuleEntry *module_entry_for_caller(JSContext *ctx, ModuleState *state, ModuleEntry *entry, bool is_asked)
{
    if (!state->factories)
        return entry;
    JSValue context = JS_GetAsyncContext(ctx->rt);
    bool is_outside_of_factories = !JS_IsObject(context);
    JS_FreeValue(ctx, context);
    if (is_outside_of_factories)
        return entry;
    ModuleSeen seen = { 0 };
    bool waits = (is_asked && module_is_fetched_for_others(ctx, entry) && !module_is_original_of_a_mock(ctx, entry->key))
        || module_entry_waits_for_caller(ctx, entry, &seen);
    js_free(ctx, seen.definitions);
    if (!waits)
        return entry;
    if (!entry->twin) {
        ModuleEntry *twin = module_entry_new(ctx, state, entry->key, entry->type);
        if (!twin)
            return NULL;
        twin->is_source = entry->is_source;
        twin->is_evicted = true;
        twin->path_length = entry->path_length;
        twin->test_file = entry->test_file;
        list_add_tail(&twin->link, &state->evicted);
        entry->twin = twin;
    }
    return entry->twin;
}

static ModuleEntry *module_entry_resolve(JSContext *ctx, ModuleState *state, JSValueConst specifier, JSValueConst attributes, JSAtom referrer, bool is_statement)
{
    uint32_t path_length;
    JSAtom key = module_resolve(ctx, specifier, referrer, is_statement, &path_length);
    if (key == JS_ATOM_NULL)
        return NULL;
    JSAtom type = module_type_of(ctx, attributes);
    ModuleEntry *entry = type == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, key, type);
    if (entry && entry->status == MODULE_NEW)
        entry->path_length = path_length;
    JS_FreeAtom(ctx, type);
    JS_FreeAtom(ctx, key);
    return entry ? module_entry_for_caller(ctx, state, entry, !is_statement) : NULL;
}

/// The `SyntaxError` of an `import source` of a file without a module source.
static void module_throw_no_source(JSContext *ctx, JSAtom key)
{
    JSValue name = JS_AtomToString(ctx, key);
    LkStringView view;
    if (!JS_IsException(name) && lk_view(ctx, name, &view) && module_has_prefix(&view, "/")) {
        JSValue url = module_meta_url(ctx, name);
        JS_FreeValue(ctx, name);
        name = url;
    }
    const char *text = JS_IsException(name) ? NULL : JS_ToCString(ctx, name);
    JS_FreeValue(ctx, name);
    if (!text)
        return;
    JS_ThrowSyntaxError(ctx, "Source phase import object is not defined for module '%s'", text);
    JS_FreeCString(ctx, text);
    JSValue error = JS_GetException(ctx);
    JSValue code = JS_NewString(ctx, "ERR_SOURCE_PHASE_NOT_DEFINED");
    if (JS_IsException(code) || JS_DefinePropertyValueStr(ctx, error, "code", code, JS_PROP_C_W_E) < 0)
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
}

/// The entry for `import source`. `type: "webassembly"` is what a `.wasm` file has without one.
static ModuleEntry *module_entry_resolve_source(JSContext *ctx, ModuleState *state, JSValueConst specifier, JSValueConst attributes, JSAtom referrer, bool is_statement)
{
    uint32_t path_length;
    JSAtom key = module_resolve(ctx, specifier, referrer, is_statement, &path_length);
    if (key == JS_ATOM_NULL)
        return NULL;
    JSAtom type = module_type_of(ctx, attributes);
    JSValue text = type == JS_ATOM_NULL ? JS_EXCEPTION : JS_AtomToString(ctx, type);
    LkStringView view;
    if (!JS_IsException(text) && lk_view(ctx, text, &view) && !view.is_16_bit && view.length == 11 && !memcmp(view.characters, "webassembly", 11)) {
        JS_FreeAtom(ctx, type);
        type = JS_DupAtom(ctx, JS_ATOM_empty_string);
    }
    JS_FreeValue(ctx, text);
    ModuleEntry *entry = type == JS_ATOM_NULL ? NULL : module_entry_get_source(ctx, state, key, type);
    if (entry && entry->status == MODULE_NEW)
        entry->path_length = path_length;
    JS_FreeAtom(ctx, type);
    JS_FreeAtom(ctx, key);
    return entry ? module_entry_for_caller(ctx, state, entry, !is_statement) : NULL;
}

static ModuleEntry *module_entry_dependency(JSContext *ctx, ModuleState *state, ModuleEntry *entry, int index)
{
    ModuleEntry *known = entry->dependencies[index];
    if (known)
        return known;
    JSReqModuleEntry *request = &entry->definition->req_module_entries[index];
    JSValue specifier = JS_AtomToString(ctx, request->module_name);
    ModuleEntry *dependency = JS_IsException(specifier) ? NULL
        : (request->phase == JS_IMPORT_PHASE_SOURCE ? module_entry_resolve_source : module_entry_resolve)(ctx, state, specifier, WriteBarrier_get(&request->attributes), entry->key, true);
    JS_FreeValue(ctx, specifier);
    entry->dependencies[index] = dependency;
    return dependency;
}

static bool module_load_visit(JSContext *ctx, ModuleLoad *load, ModuleEntry *entry)
{
    if ((uint32_t)load->visited_count * 2 >= load->set_size) {
        uint32_t size = load->set_size ? load->set_size * 2 : 16;
        ModuleEntry **set = js_mallocz(ctx, sizeof(*set) * size);
        if (!set)
            abort();
        for (int i = 0; i < load->visited_count; i++) {
            uint32_t slot = ((uintptr_t)load->visited[i] >> 4) & (size - 1);
            while (set[slot])
                slot = (slot + 1) & (size - 1);
            set[slot] = load->visited[i];
        }
        js_free(ctx, load->set);
        load->set = set;
        load->set_size = size;
    }
    uint32_t slot = ((uintptr_t)entry >> 4) & (load->set_size - 1);
    while (load->set[slot]) {
        if (load->set[slot] == entry)
            return false;
        slot = (slot + 1) & (load->set_size - 1);
    }
    if (js_resize_array(ctx, (void **)&load->visited, sizeof(*load->visited), &load->visited_size, load->visited_count + 1))
        abort();
    load->set[slot] = entry;
    load->visited[load->visited_count++] = entry;
    return true;
}

static bool module_entry_has_live_load(ModuleState *state, const ModuleEntry *entry);

static void module_evict_left_mocks(JSContext *ctx, ModuleState *state);

static void module_load_settle(JSContext *ctx, ModuleLoad *load, bool succeeded, JSValue value)
{
    load->is_done = true;
    if (!succeeded && module_state(ctx)->has_left_mocks)
        module_evict_left_mocks(ctx, module_state(ctx));
    if (!succeeded)
        for (int i = 0; i < load->stack_count; i++)
            if (load->stack[i].entry->threw_in_require && !module_entry_has_live_load(module_state(ctx), load->stack[i].entry))
                load->stack[i].entry->threw_in_require = false;
    if (load->is_synchronous) {
        module_load_put(load, &load->error, succeeded ? JS_UNDEFINED : value);
        return;
    }
    JS_FreeValue(ctx, JS_Call(ctx, WriteBarrier_get(&load->resolve[succeeded ? 0 : 1]), JS_UNDEFINED, 1, vc(&value)));
    JS_FreeValue(ctx, value);
}

static void module_load_fail(JSContext *ctx, ModuleLoad *load)
{
    module_load_settle(ctx, load, false, JS_GetException(ctx));
}

static bool module_entry_is_linked(const ModuleEntry *entry)
{
    return entry->definition && !module_is_synthetic(entry->definition) && entry->definition->status >= JS_MODULE_STATUS_LINKED;
}

static bool module_load_has_visited(const ModuleLoad *load, const ModuleEntry *entry)
{
    if (!load->set_size)
        return false;
    for (uint32_t slot = ((uintptr_t)entry >> 4) & (load->set_size - 1); load->set[slot]; slot = (slot + 1) & (load->set_size - 1))
        if (load->set[slot] == entry)
            return true;
    return false;
}

/// The first module, in the order of the imports, that the load has not got: it has not visited it, and it is not linked.
/// NULL if there is none. A factory of a mock is called when its module is the first, so the factories of a load run one
/// at a time in the order of the imports, as in Vitest. False with an exception.
static bool module_load_first_missing(JSContext *ctx, const ModuleLoad *load, ModuleEntry **found)
{
    typedef struct ModuleLevel {
        ModuleEntry *entry;
        int next;
    } ModuleLevel;
    uint32_t walk = ++module_state(ctx)->walks;
    ModuleLevel *levels = NULL;
    int count = 0, size = 0;
    ModuleEntry *missing = NULL;
    ModuleEntry *entry = load->root;
    bool succeeded = true;
    while (!missing) {
        if (entry && !module_entry_is_linked(entry)) {
            if (!module_load_has_visited(load, entry))
                missing = entry;
            else if (entry->walk != walk) {
                if (js_resize_array(ctx, (void **)&levels, sizeof(*levels), &size, count + 1)) {
                    succeeded = false;
                    break;
                }
                entry->walk = walk;
                levels[count++] = (ModuleLevel){ entry, 0 };
            }
        }
        if (missing || !count)
            break;
        ModuleLevel *level = &levels[count - 1];
        if (level->next == level->entry->definition->req_module_entries_count) {
            count--;
            entry = NULL;
        } else {
            entry = level->entry->dependencies[level->next++];
        }
    }
    js_free(ctx, levels);
    *found = missing;
    return succeeded;
}

static bool module_entry_is_awaited_by(const ModuleEntry *entry, const ModuleLoad *load)
{
    for (int i = 0; i < entry->waiting_count; i++)
        if (entry->waiting[i] == load)
            return true;
    return false;
}

/// Whether the load leaves a module for later, because fetching it calls a factory and others may come first.
static bool module_load_holds(JSContext *ctx, const ModuleLoad *load, const ModuleStep *step)
{
    if (!isBunTest || load->is_synchronous || step->is_turn || step->entry->status != MODULE_NEW)
        return false;
    JSValue key = JS_AtomToString(ctx, step->entry->key);
    bool is_held = !JS_IsException(key) && lk_module_mock_is_uncalled_factory(ctx, key);
    JS_FreeValue(ctx, key);
    return is_held;
}

/// Whether the load waits for a file that is not mocked. As in the stock Bun a factory is called once what is beside it
/// has arrived.
static bool module_load_awaits_file(JSContext *ctx, const ModuleLoad *load)
{
    if (!load->pending)
        return false;
    bool awaits = false;
    struct list_head *el;
    list_for_each(el, &module_state(ctx)->entries) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        for (int i = 0; entry->status == MODULE_FETCHING && i < entry->waiting_count && !awaits; i++) {
            if (entry->waiting[i] != load)
                continue;
            JSValue name = JS_AtomToString(ctx, entry->key);
            awaits = !JS_IsException(name) && !lk_module_mock_is_registered(ctx, name);
            JS_FreeValue(ctx, name);
        }
    }
    return awaits;
}

static bool module_load_take_turn(JSContext *ctx, ModuleLoad *load)
{
    ModuleEntry *entry = NULL;
    if (load->holds_mocks && module_load_awaits_file(ctx, load))
        return false;
    if (load->holds_mocks && !module_load_first_missing(ctx, load, &entry)) {
        module_load_fail(ctx, load);
        return false;
    }
    if (!entry || module_entry_is_awaited_by(entry, load))
        return false;
    if (!module_load_push(ctx, load, entry, NULL, false)) {
        module_load_fail(ctx, load);
        return false;
    }
    load->stack[load->stack_count - 1].is_turn = true;
    return true;
}

static bool module_load_expand(JSContext *ctx, ModuleState *state, ModuleLoad *load, ModuleEntry *entry)
{
    bool is_linked = module_entry_is_linked(entry);
    if (is_linked || !module_load_visit(ctx, load, entry))
        return true;
    int count = entry->definition->req_module_entries_count;
    if (count && !entry->dependencies[0] && JS_IsObject(WriteBarrier_get(&load->context)))
        entry->is_of_factory = true;
    for (int i = 0; i < count; i++)
        if (!module_entry_dependency(ctx, state, entry, i))
            return false;
    for (int i = count; i-- > 0;)
        if (!module_load_push(ctx, load, entry->dependencies[i], entry, false))
            return false;
    return true;
}

static JSValue module_finish_job(JSContext *ctx, int argc, JSValueConst *argv);

/// The module that the load of a factory goes on with when one that it has waited for is there. Only now it shows what that
/// imports: if it waits for the factory, what the factory has loaded gets a second one in its place. A module in between that
/// others have loaded keeps what it has.
static ModuleEntry *module_load_arrived(JSContext *ctx, ModuleState *state, ModuleLoad *load, ModuleEntry *entry)
{
    ModuleEntry *own = entry == load->root || !JS_IsObject(WriteBarrier_get(&load->context)) ? entry : module_entry_for_caller(ctx, state, entry, false);
    if (!own || own == entry)
        return own;
    bool is_used = false;
    for (int i = 0; i < load->visited_count; i++) {
        ModuleEntry *importer = load->visited[i];
        for (int j = 0; importer->is_of_factory && j < importer->definition->req_module_entries_count; j++) {
            if (importer->dependencies[j] == entry)
                importer->dependencies[j] = own;
            is_used |= importer->dependencies[j] == own;
        }
    }
    return is_used ? own : entry;
}

static bool module_entry_imports(const ModuleEntry *entry, const ModuleEntry *dependency);

/// A plugin has thrown for `failed`: the modules of the load that import it, directly or not, fail with that error from now on.
static void module_load_remember(JSContext *ctx, const ModuleLoad *load, const ModuleEntry *failed, JSValueConst error)
{
    const ModuleEntry **gone = js_malloc(ctx, sizeof(*gone) * (load->visited_count + 1));
    if (!gone)
        abort();
    int count = 0;
    gone[count++] = failed;
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < load->visited_count; j++) {
            ModuleEntry *importer = load->visited[j];
            bool is_known = importer == failed || (importer->has_import_error && JS_IsSameValue(ctx, WriteBarrier_get(&importer->import_error), error));
            if (is_known || !module_entry_imports(importer, gone[i]))
                continue;
            importer->has_import_error = true;
            module_entry_put(importer, &importer->import_error, js_dup(error));
            gone[count++] = importer;
        }
    }
    js_free(ctx, gone);
}

/// Says that `importer` asks for a module, which may be on its way already. In the order of the requests, not of the
/// resolving, which the engine does for all of a module at once: the order of CommonJS files is found from it.
static void module_note_import(JSContext *ctx, const ModuleState *state, const ModuleEntry *entry, const ModuleEntry *importer)
{
    BunString name = module_string_of_atom(ctx, entry->key);
    BunString by = module_string_of_atom(ctx, importer->key);
    Bun__willImport(lk_context(ctx)->bun_vm, state->graph, &name, &by);
    module_string_free(&name);
    module_string_free(&by);
}

static void module_load_take_steps(JSContext *ctx, ModuleState *state, ModuleLoad *load)
{
    load->taking++;
    while (!load->is_done && (load->stack_count || module_load_take_turn(ctx, load))) {
        ModuleStep step = load->stack[--load->stack_count];
        ModuleEntry *entry = step.is_wakeup && step.entry->status == MODULE_READY ? module_load_arrived(ctx, state, load, step.entry) : step.entry;
        if (!entry) {
            module_load_fail(ctx, load);
            continue;
        }
        if (unlikely(entry->has_import_error) && !step.is_wakeup) {
            module_load_settle(ctx, load, false, js_dup(WriteBarrier_get(&entry->import_error)));
            continue;
        }
        if (entry->status == MODULE_FAILED && entry->can_retry && !step.is_wakeup) {
            entry->can_retry = false;
            entry->status = MODULE_NEW;
            lk_field_clear(JS_GetRuntime(ctx), &entry->error);
        }
        if (module_load_holds(ctx, load, &step)) {
            load->holds_mocks = true;
            continue;
        }
        if (entry->status == MODULE_FETCHING && entry->mock_is_gone) {
            entry->awaits_factory = entry->mock_is_gone = false;
            entry->question++;
            entry->status = MODULE_NEW;
        }
        if (step.importer && !step.is_wakeup && !load->is_synchronous)
            module_note_import(ctx, state, entry, step.importer);
        if (entry->status == MODULE_NEW || (load->is_synchronous && entry->status == MODULE_FETCHING))
            module_entry_fetch(ctx, state, entry, step.importer ? step.importer->key : JS_ATOM_NULL, load->is_synchronous);
        if (load->is_synchronous && entry->status == MODULE_READY && JS_HasException(ctx)) {
            if (!entry->is_mock)
                module_load_remember(ctx, load, entry, js_exception_get(ctx->rt));
            module_load_fail(ctx, load);
            continue;
        }
        if (load->is_synchronous && entry->status == MODULE_RUNNING && JS_IsObject(WriteBarrier_get(&entry->module))) {
            if ((!entry->definition && !module_entry_set_commonjs(ctx, entry, WriteBarrier_get(&entry->module))) || !module_load_expand(ctx, state, load, entry))
                module_load_fail(ctx, load);
            continue;
        }
        if (entry->status == MODULE_READY) {
            if (entry->waiting_count)
                module_entry_wake(ctx, state, entry);
            if (!module_load_expand(ctx, state, load, entry))
                module_load_fail(ctx, load);
        } else if (entry->status == MODULE_FAILED) {
            if (entry->waiting_count && !entry->asking)
                module_entry_wake(ctx, state, entry);
            if (entry->plugin_threw)
                module_load_remember(ctx, load, entry, WriteBarrier_get(&entry->error));
            module_load_settle(ctx, load, false, js_dup(WriteBarrier_get(&entry->error)));
        } else if (load->is_synchronous) {
            module_throw_async_required(ctx, load->root->key);
            module_load_fail(ctx, load);
        } else if (js_resize_array(ctx, (void **)&entry->waiting, sizeof(*entry->waiting), &entry->waiting_size, entry->waiting_count + 1)) {
            module_load_fail(ctx, load);
        } else {
            entry->waiting[entry->waiting_count++] = load;
            load->references++;
            load->pending++;
        }
    }
    load->taking--;
    if (load->taking || load->is_done || load->pending || load->is_synchronous || load->is_ready)
        return;
    load->is_ready = true;
    load->references++;
    list_add_tail(&load->ready, &state->ready_loads);
    if (JS_EnqueueJob(ctx, module_finish_job, 0, NULL) < 0)
        abort();
}

static void module_load_advance(JSContext *ctx, ModuleState *state, ModuleLoad *load)
{
    if (state->advances && js_check_stack_overflow(ctx->rt, MODULE_STACK_TO_FAIL_A_LOAD)) {
        JS_ThrowStackOverflow(ctx);
        module_load_fail(ctx, load);
        return;
    }
    state->advances++;
    if (JS_IsUndefined(WriteBarrier_get(&load->context))) {
        module_load_take_steps(ctx, state, load);
        state->advances--;
        return;
    }
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JS_SetAsyncContext(ctx->rt, js_dup(WriteBarrier_get(&load->context)));
    load->references++;
    module_load_take_steps(ctx, state, load);
    module_load_release(ctx->rt, load);
    JS_SetAsyncContext(ctx->rt, previous);
    state->advances--;
}

/// Whether the module has a default export that its own code knows by `name`. A module read from bytecode keeps the name
/// of the variable of a local export, not the name of the export entry.
static bool module_default_is_named(const JSModuleDef *definition, JSAtom name)
{
    const JSCode *code = module_bytecode(definition);
    for (int i = 0; code && i < definition->export_entries_count; i++) {
        const JSExportEntry *exported = &definition->export_entries[i];
        if (exported->export_name == JS_ATOM_default && exported->export_type == JS_EXPORT_TYPE_LOCAL)
            return exported->u.local.var_idx >= 0 && exported->u.local.var_idx < js_code_captured_count(code) && js_code_captured_name(code, exported->u.local.var_idx) == name;
    }
    return false;
}

/// The import entry whose binding `exported` passes on: `import { x } from "y"; export { x }` is an indirect export.
static const JSImportEntry *module_import_passed_on(const JSModuleDef *definition, const JSExportEntry *exported)
{
    for (int i = 0; exported->export_type == JS_EXPORT_TYPE_LOCAL && i < definition->import_entries_count; i++) {
        const JSImportEntry *imported = &definition->import_entries[i];
        if (imported->var_idx == exported->u.local.var_idx && imported->import_name != JS_ATOM__star_)
            return imported;
    }
    return NULL;
}

static JSValue module_describe_link_error(JSContext *ctx, JSModuleDef *definition)
{
    for (int i = 0; i < definition->export_entries_count + definition->import_entries_count; i++) {
        JSAtom name, asked = JS_ATOM_NULL;
        int request;
        bool is_passed_on = i < definition->export_entries_count;
        if (is_passed_on) {
            JSExportEntry *exported = &definition->export_entries[i];
            const JSImportEntry *imported = module_import_passed_on(definition, exported);
            if (imported) {
                name = imported->import_name;
                request = imported->req_module_idx;
            } else if (exported->export_type == JS_EXPORT_TYPE_INDIRECT) {
                name = exported->local_name;
                request = exported->u.req_module_idx;
            } else {
                continue;
            }
            asked = exported->export_name;
        } else {
            name = definition->import_entries[i - definition->export_entries_count].import_name;
            request = definition->import_entries[i - definition->export_entries_count].req_module_idx;
        }
        if (name == JS_ATOM__star_)
            continue;
        JSModuleDef *from = definition->req_module_entries[request].module;
        JSModuleDef *found_in;
        JSExportEntry *found;
        JSResolveResultEnum outcome = js_resolve_export(ctx, &found_in, &found, from, name);
        if (outcome == JS_RESOLVE_RES_FOUND)
            continue;
        if (!is_passed_on)
            asked = name;
        const char *file = JS_AtomToCString(ctx, is_passed_on ? definition->req_module_entries[request].module_name : from->module_name);
        const char *missing = JS_AtomToCString(ctx, asked);
        JSValue error = JS_UNDEFINED;
        if (file && missing && is_passed_on && outcome == JS_RESOLVE_RES_AMBIGUOUS)
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "Cannot export '", missing, "' multiple times in '", file, "'");
        else if (file && missing && is_passed_on && (asked == JS_ATOM_default || name == JS_ATOM_default))
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "export default cannot be used with export *", "", "", "", "");
        else if (file && missing && is_passed_on)
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "export '", missing, "' not found in '", file, "'");
        else if (file && missing && outcome == JS_RESOLVE_RES_AMBIGUOUS)
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "Export named '", missing, "' cannot be resolved due to ambiguous multiple bindings in module '", file, "'.");
        else if (file && missing && name == JS_ATOM_default)
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "Missing 'default' export in module '", file, "'.", "", "");
        else if (file && missing)
            error = module_new_error(ctx, JS_SYNTAX_ERROR, "Export named '", missing, "' not found in module '", file,
                module_default_is_named(from, name) ? "'. Did you mean to import default?" : "'.");
        JS_FreeCString(ctx, missing);
        JS_FreeCString(ctx, file);
        return error;
    }
    return JS_UNDEFINED;
}

static ModuleEntry *module_entry_of_definition(ModuleState *state, const JSModuleDef *definition)
{
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    for (int i = 0; i < 2; i++) {
        list_for_each(el, lists[i]) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->definition == definition)
                return entry;
        }
    }
    return NULL;
}

/// The mock that has left `name` out, for one who asks `from` for it: `from` itself, or one that it reaches with
/// `export *`. NULL if there is none.
static ModuleEntry *module_left_out_by(JSContext *ctx, ModuleState *state, JSModuleDef *from, JSAtom name, ModuleSeen *seen)
{
    JSModuleDef **waiting = NULL;
    int count = 0, size = 0;
    ModuleEntry *found = NULL;
    if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, 1))
        return NULL;
    waiting[count++] = from;
    while (count && !found) {
        from = waiting[--count];
        if (!module_seen_add(ctx, seen, from))
            continue;
        ModuleEntry *entry = module_entry_of_definition(state, from);
        if (entry && entry->is_mock) {
            found = entry;
            continue;
        }
        if (name == JS_ATOM_default || find_export_entry(ctx, from, name))
            continue;
        if (js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, count + from->star_export_entries_count))
            break;
        for (int i = from->star_export_entries_count - 1; i >= 0; i--)
            waiting[count++] = from->req_module_entries[from->star_export_entries[i].req_module_idx].module;
    }
    js_free(ctx, waiting);
    return found;
}

/// The variable that stands for `name` in a module of its own, `holder`, which is made if there is none. No `export *`
/// reaches it: the module that it stands beside and its namespace do not change. With `mock`, the module of a mock, it reads
/// from that one, as `lk_module_live_reader` tells. None with an exception.
static JSBinding module_variable_of(JSContext *ctx, JSModuleDef **holder, JSAtom holder_name, JSAtom name, const JSModuleDef *mock, bool is_direct)
{
    if (!*holder) {
        JSModuleDef *definition = js_new_module_def(ctx, JS_DupAtom(ctx, holder_name));
        if (!definition)
            return (JSBinding){ 0 };
        definition->init_func = module_initialize_synthetic;
        definition->resolved = true;
        definition->func_created = true;
        *holder = definition;
    }
    JSExportEntry *exported = find_export_entry(ctx, *holder, name);
    if (exported)
        return js_export_binding_at(*holder, exported - (*holder)->export_entries);
    JSBinding variable = { 0 };
    JSValue reader = mock ? lk_module_live_reader(ctx, WriteBarrier_get(&mock->module_ns), name, is_direct) : JS_UNDEFINED;
    if (!JS_IsException(reader))
        js_binding_make_export(ctx, *holder, name, name, reader, &variable);
    return variable;
}

/// An import, or with `is_export` an export with a source, whose request is changed while its module is linked.
/// `request` is what it asked before, `requests` how many requests the module had. With `is_namespace` the export is an
/// `export * as name`, which asks for `name` meanwhile and had `local_name` before.
typedef struct ModuleDetour {
    JSModuleDef *definition;
    JSBinding variable;
    int index;
    int request;
    int requests;
    bool is_export;
    bool is_namespace;
    JSAtom local_name;
} ModuleDetour;

typedef struct ModuleDetours {
    ModuleDetour *items;
    int count;
    int size;
} ModuleDetours;

static int module_request_of(JSContext *ctx, JSModuleDef *definition, JSModuleDef *target, int first)
{
    for (int i = first; i < definition->req_module_entries_count; i++)
        if (definition->req_module_entries[i].module == target)
            return i;
    if (js_resize_array(ctx, (void **)&definition->req_module_entries, sizeof(JSReqModuleEntry), &definition->req_module_entries_size, definition->req_module_entries_count + 1))
        return -1;
    definition->req_module_entries[definition->req_module_entries_count] = (JSReqModuleEntry){
        .module_name = JS_DupAtom(ctx, target->module_name),
        .module = target,
        .attributes = { JS_UNDEFINED },
    };
    return definition->req_module_entries_count++;
}

static bool module_detour(JSContext *ctx, ModuleState *state, ModuleDetours *detours, JSModuleDef *definition, int index, bool is_export, int requests)
{
    JSAtom name = is_export ? definition->export_entries[index].local_name : definition->import_entries[index].import_name;
    int request = is_export ? definition->export_entries[index].u.req_module_idx : definition->import_entries[index].req_module_idx;
    if (name == JS_ATOM__star_)
        return true;
    JSModuleDef *from = definition->req_module_entries[request].module;
    ModuleEntry *mock = NULL;
    bool is_direct = !is_export && module_is_live(from);
    if (is_direct) {
        mock = module_entry_of_definition(state, from);
    } else {
        JSModuleDef *found_in;
        JSExportEntry *found;
        JSResolveResultEnum outcome = js_resolve_export(ctx, &found_in, &found, from, name);
        if (outcome != JS_RESOLVE_RES_NOT_FOUND)
            return outcome != JS_RESOLVE_RES_EXCEPTION;
        ModuleSeen seen = { 0 };
        mock = module_left_out_by(ctx, state, from, name, &seen);
        js_free(ctx, seen.definitions);
    }
    if (!mock)
        return !JS_HasException(ctx);
    JSModuleDef **holder = is_direct ? &mock->direct : &mock->left_out;
    JSBinding variable = module_variable_of(ctx, holder, mock->key, name, module_is_live(mock->definition) ? mock->definition : NULL, is_direct);
    if (js_binding_is_none(variable) || js_resize_array(ctx, (void **)&detours->items, sizeof(*detours->items), &detours->size, detours->count + 1))
        return false;
    int to = module_request_of(ctx, definition, *holder, requests);
    if (to < 0)
        return false;
    detours->items[detours->count++] = (ModuleDetour){ definition, variable, index, request, requests, is_export, false, JS_ATOM_NULL };
    if (is_export)
        definition->export_entries[index].u.req_module_idx = to;
    else
        definition->import_entries[index].req_module_idx = to;
    return true;
}

/// If two `export *` of a module give a name and one of them has it from a mock, the first one wins: the module exports the
/// name from there on its own. The modules behind its `export *` come first: a name that stays ambiguous in one of them is
/// ambiguous here too. False with an exception.
static bool module_settle_ambiguous(JSContext *ctx, JSModuleDef *definition, ModuleSeen *seen)
{
    if (js_check_native_recursion(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return false;
    }
    if (definition->init_func || definition->status != JS_MODULE_STATUS_UNLINKED)
        return true;
    if (!module_seen_add(ctx, seen, definition))
        return !JS_HasException(ctx);
    for (int i = 0; i < definition->star_export_entries_count; i++)
        if (!module_settle_ambiguous(ctx, definition->req_module_entries[definition->star_export_entries[i].req_module_idx].module, seen))
            return false;
    if (definition->star_export_entries_count < 2)
        return true;
    GetExportNamesState names = { 0 };
    bool succeeded = !get_exported_names(ctx, &names, definition, false);
    js_free(ctx, names.modules);
    for (int i = 0; i < names.exported_names_count && succeeded; i++) {
        JSAtom name = names.exported_names[i].export_name;
        JSModuleDef *found_in;
        JSExportEntry *found;
        JSResolveResultEnum outcome = js_resolve_export(ctx, &found_in, &found, definition, name);
        succeeded = outcome != JS_RESOLVE_RES_EXCEPTION;
        if (outcome != JS_RESOLVE_RES_AMBIGUOUS)
            continue;
        int first = -1;
        bool is_of_mock = false;
        bool is_settled = true;
        for (int k = 0; k < definition->star_export_entries_count && is_settled; k++) {
            int request = definition->star_export_entries[k].req_module_idx;
            outcome = js_resolve_export(ctx, &found_in, &found, definition->req_module_entries[request].module, name);
            if (outcome == JS_RESOLVE_RES_NOT_FOUND || outcome == JS_RESOLVE_RES_CIRCULAR)
                continue;
            is_settled = outcome == JS_RESOLVE_RES_FOUND;
            succeeded = outcome != JS_RESOLVE_RES_EXCEPTION;
            first = first < 0 ? request : first;
            is_of_mock |= is_settled && module_is_live(found_in);
        }
        if (!is_settled || !is_of_mock)
            continue;
        JSExportEntry *exported = add_export_entry2(ctx, NULL, definition, name, name, JS_EXPORT_TYPE_INDIRECT);
        if (exported)
            exported->u.req_module_idx = first;
        succeeded = exported;
    }
    js_free(ctx, names.exported_names);
    return succeeded;
}

/// The module of a mock that runs behind the original exports the names of that one, read from the mock: they are only
/// known once it is loaded. A name that is ambiguous in the original is none of its exports. False with an exception.
static bool module_add_original_names(JSContext *ctx, JSModuleDef *definition)
{
    JSModuleDef *original = definition->req_module_entries[0].module;
    ModuleSeen settled = { 0 };
    GetExportNamesState names = { 0 };
    bool succeeded = module_settle_ambiguous(ctx, original, &settled) && !get_exported_names(ctx, &names, original, false);
    js_free(ctx, settled.definitions);
    js_free(ctx, names.modules);
    for (int i = 0; i < names.exported_names_count && succeeded; i++) {
        JSAtom name = names.exported_names[i].export_name;
        if (name == JS_ATOM_default)
            continue;
        JSModuleDef *found_in;
        JSExportEntry *found;
        JSResolveResultEnum outcome = js_resolve_export(ctx, &found_in, &found, original, name);
        succeeded = outcome != JS_RESOLVE_RES_EXCEPTION;
        if (succeeded && outcome != JS_RESOLVE_RES_AMBIGUOUS)
            succeeded = module_add_live_export(ctx, definition, name);
    }
    js_free(ctx, names.exported_names);
    return succeeded;
}

/// Who imports a mock itself gets the variables that throw when the factory has left the name out. Who imports such a name
/// from a module that exports it again gets `undefined`.
static bool module_detour_left_out(JSContext *ctx, ModuleState *state, ModuleDetours *detours, JSModuleDef *definition)
{
    int requests = definition->req_module_entries_count;
    for (int i = 0; i < definition->import_entries_count; i++)
        if (!module_detour(ctx, state, detours, definition, i, false, requests))
            return false;
    for (int i = 0; i < definition->export_entries_count; i++)
        if (definition->export_entries[i].export_type == JS_EXPORT_TYPE_INDIRECT && !module_detour(ctx, state, detours, definition, i, true, requests))
            return false;
    return true;
}

/// Under `bun test` the target of an `export * as name` can be mocked. So the name gets one variable that every
/// importer shares, in place of one for each.
static bool module_detour_namespaces(JSContext *ctx, ModuleDetours *detours, JSModuleDef *definition, JSModuleDef **holder)
{
    int requests = definition->req_module_entries_count;
    for (int i = 0; i < definition->export_entries_count; i++) {
        JSExportEntry *exported = &definition->export_entries[i];
        if (exported->export_type != JS_EXPORT_TYPE_INDIRECT || exported->local_name != JS_ATOM__star_)
            continue;
        JSBinding variable = module_variable_of(ctx, holder, definition->module_name, exported->export_name, NULL, false);
        if (js_binding_is_none(variable) || js_resize_array(ctx, (void **)&detours->items, sizeof(*detours->items), &detours->size, detours->count + 1))
            return false;
        int to = module_request_of(ctx, definition, *holder, requests);
        if (to < 0)
            return false;
        detours->items[detours->count++] = (ModuleDetour){ definition, variable, i, exported->u.req_module_idx, requests, true, true, exported->local_name };
        exported->u.req_module_idx = to;
        exported->local_name = JS_DupAtom(ctx, exported->export_name);
    }
    return true;
}

/// The variable of each linked `export * as name` gets the namespace of its target, before anything is evaluated. False
/// with an exception. One that is pending stays.
static bool module_detours_fill_namespaces(JSContext *ctx, const ModuleDetours *detours)
{
    JSValue pending = JS_GetException(ctx);
    bool succeeded = true;
    for (int i = 0; i < detours->count && succeeded; i++) {
        const ModuleDetour *detour = &detours->items[i];
        if (!detour->is_namespace || detour->definition->status < JS_MODULE_STATUS_LINKED)
            continue;
        JSValue namespace = JS_GetModuleNamespace(ctx, detour->definition->req_module_entries[detour->request].module);
        succeeded = !JS_IsException(namespace);
        if (succeeded)
            js_binding_set(ctx, detour->variable, namespace);
    }
    if (!succeeded && !JS_IsUninitialized(pending))
        JS_FreeValue(ctx, JS_GetException(ctx));
    if (succeeded || !JS_IsUninitialized(pending))
        JS_Throw(ctx, pending);
    return succeeded;
}

/// Gives the requests back. An import that is linked keeps its variable, and so does a linked export with a source,
/// which becomes an export of that variable.
static void module_detours_end(JSContext *ctx, ModuleDetours *detours)
{
    for (int i = detours->count; i-- > 0;) {
        const ModuleDetour *detour = &detours->items[i];
        JSModuleDef *definition = detour->definition;
        if (!detour->is_export) {
            definition->import_entries[detour->index].req_module_idx = detour->request;
        } else {
            JSExportEntry *exported = &definition->export_entries[detour->index];
            if (definition->status >= JS_MODULE_STATUS_LINKED) {
                js_export_bind(definition, detour->index, detour->variable);
            } else {
                exported->u.req_module_idx = detour->request;
                if (detour->is_namespace) {
                    JS_FreeAtom(ctx, exported->local_name);
                    exported->local_name = detour->local_name;
                }
            }
        }
        while (definition->req_module_entries_count > detour->requests)
            JS_FreeAtom(ctx, definition->req_module_entries[--definition->req_module_entries_count].module_name);
    }
}

typedef struct ModuleSuspended {
    JSModuleDef *definition;
    JSModuleDef *cycle_root;
} ModuleSuspended;

/// The modules that run look evaluated until module_resume_running(), so a script can delete them. Each gets a reference: a sweep leaves it and its
/// `dfs_index` alone.
static ModuleSuspended *module_suspend_running(JSContext *ctx, ModuleState *state, int *count)
{
    ModuleSuspended *suspended = NULL;
    int size = 0;
    *count = 0;
    if (!state->running && !ctx->rt->deferred_evaluations)
        return NULL;
    struct list_head *el;
    list_for_each(el, &ctx->loaded_modules) {
        JSModuleDef *definition = list_entry(el, JSModuleDef, link);
        if (definition->status != JS_MODULE_STATUS_EVALUATING)
            continue;
        if (js_resize_array(ctx, (void **)&suspended, sizeof(*suspended), &size, *count + 1))
            abort();
        suspended[(*count)++] = (ModuleSuspended){ definition, definition->cycle_root };
        JS_NewModuleValue(ctx, definition);
        definition->status = JS_MODULE_STATUS_EVALUATED;
        definition->cycle_root = definition;
    }
    return suspended;
}

static void module_resume_running(JSContext *ctx, ModuleSuspended *suspended, int count)
{
    for (int i = 0; i < count; i++) {
        suspended[i].definition->status = JS_MODULE_STATUS_EVALUATING;
        suspended[i].definition->cycle_root = suspended[i].cycle_root;
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_MODULE, suspended[i].definition));
    }
    js_free(ctx, suspended);
}

static void module_note_entry_evaluation(JSContext *ctx, ModuleEntry *about_to_run)
{
    void *bun_vm = lk_context(ctx)->bun_vm;
    if (Bun__VM__entryEvaluationStarted(bun_vm))
        return;
    BunString root = Bun__VM__entryRootKey(bun_vm);
    JSValue name = lk_from_bun(ctx, &root);
    JSAtom key = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    ModuleEntry *entry = key == JS_ATOM_NULL ? NULL : module_entry_of_key(module_state(ctx), key);
    JS_FreeAtom(ctx, key);
    if (!entry || !entry->definition || entry->definition->init_func)
        return;
    if (entry != about_to_run && entry->definition->status < JS_MODULE_STATUS_EVALUATING)
        return;
    Bun__VM__noteEntryEvaluationStarted(bun_vm);
    if (Bun__isMainThreadVM())
        lk_process_open_cluster_channel(ctx);
}

void Bun__noteEntryEvaluation(JSContext *ctx)
{
    module_note_entry_evaluation(ctx, NULL);
}

static JSValue module_on_completion(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSModuleDef *definition = JS_VALUE_GET_PTR(data[0]);
    Bun__VM__setEntryPointEvalResultESM(lk_context(ctx)->bun_vm, lk_own(ctx, js_dup(WriteBarrier_get(&definition->completion))));
    return JS_UNDEFINED;
}

/// Hands on the value that `bun -p` prints, now or once the `await`s of the program are over. Whoever waits for `promise`
/// still finds out whether somebody handles it.
static bool module_report_completion(JSContext *ctx, const ModuleLoad *load, JSValueConst promise)
{
    ModuleEntry *entry = NULL;
    for (int i = 0; i < load->visited_count && !entry; i++)
        entry = load->visited[i]->keeps_completion ? load->visited[i] : NULL;
    if (!entry)
        return true;
    JSValue definition = JS_NewModuleValue(ctx, entry->definition);
    bool succeeded = true;
    if (JS_PromiseState(ctx, promise) == JS_PROMISE_PENDING) {
        JSPromiseData *data = js_promise_of(promise);
        bool is_handled = data->is_handled;
        JSValue handlers[2] = { JS_NewCFunctionData(ctx, module_on_completion, 0, 0, 1, vc(&definition)), JS_UNDEFINED };
        JSValueConst nobody[2] = { JS_UNDEFINED, JS_UNDEFINED };
        succeeded = !JS_IsException(handlers[0]) && perform_promise_then(ctx, promise, vc(handlers), nobody) >= 0;
        data->is_handled = is_handled;
        JS_FreeValue(ctx, handlers[0]);
    } else if (JS_PromiseState(ctx, promise) == JS_PROMISE_FULFILLED) {
        module_on_completion(ctx, JS_UNDEFINED, 0, NULL, 0, vc(&definition));
    }
    JS_FreeValue(ctx, definition);
    return succeeded;
}

static JSValue module_link_and_evaluate(JSContext *ctx, JSModuleDef *definition, ModuleLoad *load)
{
    ModuleState *state = module_state(ctx);
    int count;
    ModuleSuspended *suspended = module_suspend_running(ctx, state, &count);
    JSValue promise = JS_EXCEPTION;
    bool succeeded = js_create_module_function(ctx, definition) >= 0;
    for (int i = 0; load && state->has_mock_modules && succeeded && i < load->visited_count; i++)
        if (module_is_ahead_of_factory(load->visited[i]->definition))
            succeeded = js_create_module_function(ctx, load->visited[i]->definition->req_module_entries[0].module) >= 0;
    for (int i = 0; load && succeeded && i < load->visited_count; i++)
        succeeded = module_prepare_synthetic(ctx, load->visited[i]) >= 0;
    for (int i = 0; load && state->has_mock_modules && succeeded && i < load->visited_count; i++)
        if (module_is_ahead_of_factory(load->visited[i]->definition) && load->visited[i]->definition->status == JS_MODULE_STATUS_UNLINKED)
            succeeded = module_add_original_names(ctx, load->visited[i]->definition);
    ModuleDetours detours = { 0 };
    JSModuleDef **holders = load && succeeded && isBunTest ? js_mallocz(ctx, sizeof(*holders) * (load->visited_count + 1)) : NULL;
    succeeded = succeeded && (!load || !isBunTest || holders);
    for (int i = 0; holders && succeeded && i < load->visited_count; i++)
        if (!load->visited[i]->definition->init_func && load->visited[i]->definition->status == JS_MODULE_STATUS_UNLINKED)
            succeeded = module_detour_namespaces(ctx, &detours, load->visited[i]->definition, &holders[i]);
    ModuleSeen settled = { 0 };
    for (int i = 0; load && state->has_mock_modules && succeeded && i < load->visited_count; i++)
        succeeded = module_settle_ambiguous(ctx, load->visited[i]->definition, &settled);
    js_free(ctx, settled.definitions);
    for (int i = 0; load && state->has_mock_modules && succeeded && i < load->visited_count; i++)
        if (!load->visited[i]->definition->init_func && load->visited[i]->definition->status == JS_MODULE_STATUS_UNLINKED)
            succeeded = module_detour_left_out(ctx, state, &detours, load->visited[i]->definition);
    int linked = succeeded ? module_link(ctx, state, load, definition) : 0;
    if (linked < 0) {
        succeeded = false;
        for (int i = load && linked == -1 ? load->visited_count - 1 : -1; i >= 0; i--) {
            JSValue saved = JS_GetException(ctx);
            JSValue better = module_describe_link_error(ctx, load->visited[i]->definition);
            bool is_better = JS_IsObject(better);
            JS_FreeValue(ctx, is_better ? saved : better);
            JS_Throw(ctx, is_better ? better : saved);
            if (is_better)
                break;
        }
    }
    module_detours_end(ctx, &detours);
    for (int i = 0; holders && i < load->visited_count; i++)
        if (holders[i])
            js_free_module_def(ctx, holders[i]);
    js_free(ctx, holders);
    if (!module_detours_fill_namespaces(ctx, &detours))
        succeeded = false;
    js_free(ctx, detours.items);
    if (succeeded) {
        bool is_import = load && !load->is_synchronous;
        JSValue previous = is_import ? module_enter_file(ctx, state) : JS_UNDEFINED;
        if (load)
            module_note_entry_evaluation(ctx, load->root);
        state->running++;
        ModuleEntry *importer = is_import && load->importer != JS_ATOM_NULL ? module_entry_of_key(state, load->importer) : NULL;
        JSModuleDef *outer = ctx->rt->importing_module;
        ctx->rt->importing_module = importer ? importer->definition : NULL;
        JSValue held = ctx->rt->importing_module ? JS_NewModuleValue(ctx, ctx->rt->importing_module) : JS_UNDEFINED;
        promise = JS_EvaluateModuleOfPhase(ctx, definition, load ? load->phase : JS_IMPORT_PHASE_EVALUATION);
        ctx->rt->importing_module = outer;
        JS_FreeValue(ctx, held);
        if (load && JS_IsObject(promise) && !module_report_completion(ctx, load, promise)) {
            JS_FreeValue(ctx, promise);
            promise = JS_EXCEPTION;
        }
        state->running--;
        if (is_import)
            module_leave_file(ctx, state, previous);
    }
    module_resume_running(ctx, suspended, count);
    return promise;
}

JSValue lk_module_run(JSContext *ctx, JSModuleDef *definition)
{
    return module_link_and_evaluate(ctx, definition, NULL);
}

/// Refuses the first `import source` of a graph of a file without a module source. By now the rest is loaded, and its
/// CommonJS modules have run, as in Bun. The others become ordinary requests of the entry of their source, whose default
/// export is what they bind.
static bool module_load_binds_sources(JSContext *ctx, const ModuleLoad *load)
{
    for (int i = 0; i < load->visited_count; i++) {
        const ModuleEntry *entry = load->visited[i];
        for (int j = 0; j < entry->definition->req_module_entries_count; j++) {
            JSReqModuleEntry *request = &entry->definition->req_module_entries[j];
            if (request->phase != JS_IMPORT_PHASE_SOURCE)
                continue;
            if (!entry->dependencies[j]->has_source) {
                module_throw_no_source(ctx, entry->dependencies[j]->key);
                return false;
            }
        }
    }
    for (int i = 0; i < load->visited_count; i++) {
        const ModuleEntry *entry = load->visited[i];
        for (int j = 0; j < entry->definition->req_module_entries_count; j++)
            if (entry->definition->req_module_entries[j].phase == JS_IMPORT_PHASE_SOURCE)
                entry->definition->req_module_entries[j].phase = JS_IMPORT_PHASE_EVALUATION;
    }
    return true;
}

/// Whether a mock that has yet to call its factory, or to have its exports, waits for this module as its original.
static bool module_is_awaited_original(ModuleState *state, const ModuleEntry *original)
{
    struct list_head *el;
    list_for_each(el, &state->entries) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (entry->definition && module_is_ahead_of_factory(entry->definition) && entry->dependencies[0] == original)
            return true;
    }
    return false;
}

static JSValue module_load_evaluate(JSContext *ctx, ModuleLoad *load)
{
    if (!module_load_binds_sources(ctx, load))
        return JS_EXCEPTION;
    if (load->root->definition && module_is_in_unfinished_cycle(load->root->definition) && module_is_awaited_original(module_state(ctx), load->root))
        return JS_UNDEFINED;
    for (int i = 0; i < load->visited_count; i++) {
        ModuleEntry *entry = load->visited[i];
        for (int j = 0; j < entry->definition->req_module_entries_count; j++)
            entry->definition->req_module_entries[j].module = entry->dependencies[j]->definition;
    }
    for (int i = load->visited_count - 1; i >= 0; i--) {
        module_cache_report(load->visited[i]->cache_line);
        load->visited[i]->cache_line = MODULE_CACHE_SILENT;
    }
    return module_link_and_evaluate(ctx, load->root->definition, load);
}

/// `settled` is the phase of the import, or `MODULE_LOAD_REJECTED`.
static bool module_entry_is_evaluated(ModuleEntry *entry);

/// Forgets the modules that are no longer what their key stands for and have run by now, and what has got them.
static void module_evict_left_mocks(JSContext *ctx, ModuleState *state)
{
    struct list_head *el;
    for (;;) {
        ModuleEntry *left = NULL;
        list_for_each(el, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->is_left && entry->status == MODULE_READY && (!entry->definition || entry->is_mock || module_entry_is_evaluated(entry))) {
                left = entry;
                break;
            }
        }
        if (!left)
            break;
        left->is_left = false;
        JSValue name = JS_AtomToString(ctx, left->key);
        JSValue still_loading = JS_NewObjectProto(ctx, JS_NULL);
        if (!JS_IsException(name) && !JS_IsException(still_loading))
            lk_module_evict_graph(ctx, name, false, false, still_loading);
        JS_FreeValue(ctx, still_loading);
        JS_FreeValue(ctx, name);
    }
    state->has_left_mocks = false;
    list_for_each(el, &state->entries)
        state->has_left_mocks |= list_entry(el, ModuleEntry, link)->is_left;
}

static JSValue module_load_evaluated(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int settled, JSValueConst *data)
{
    bool is_rejected = settled == MODULE_LOAD_REJECTED;
    JSValue value = JS_UNDEFINED;
    if (is_rejected)
        value = js_dup(argv[0]);
    else if (JS_VALUE_GET_TAG(data[2]) == JS_TAG_MODULE)
        value = JS_GetModuleNamespaceOfPhase(ctx, JS_VALUE_GET_PTR(data[2]), settled);
    if (JS_IsException(value)) {
        value = JS_GetException(ctx);
        is_rejected = true;
    }
    if (!isBunTest && module_state(ctx)->has_mock_modules)
        lk_module_mock_evict_loaded(ctx);
    if (module_state(ctx)->has_left_mocks)
        module_evict_left_mocks(ctx, module_state(ctx));
    JS_FreeValue(ctx, JS_Call(ctx, data[is_rejected ? 1 : 0], JS_UNDEFINED, 1, vc(&value)));
    JS_FreeValue(ctx, value);
    return JS_UNDEFINED;
}

static JSValue module_finish_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    ModuleState *state = module_state(ctx);
    if (list_empty(&state->ready_loads))
        return JS_UNDEFINED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    ModuleLoad *load = list_entry(state->ready_loads.next, ModuleLoad, ready);
    list_del(&load->ready);
    load->is_ready = false;
    if (load->is_done || load->pending || load->stack_count) {
        module_load_release(JS_GetRuntime(ctx), load);
        lk_scope_close(runtime, mark);
        return JS_UNDEFINED;
    }
    JSValue promise = module_load_evaluate(ctx, load);
    if (JS_IsException(promise)) {
        module_load_fail(ctx, load);
    } else {
        JSValue module = load->wants_namespace ? JS_NewModuleValue(ctx, load->root->definition) : JS_UNDEFINED;
        JSValueConst data[] = { WriteBarrier_get(&load->resolve[0]), WriteBarrier_get(&load->resolve[1]), module };
        JSValue handlers[] = {
            JS_NewCFunctionData(ctx, module_load_evaluated, 1, load->phase, 3, data),
            JS_NewCFunctionData(ctx, module_load_evaluated, 1, MODULE_LOAD_REJECTED, 3, data),
        };
        if (JS_IsUndefined(promise)) {
            module_load_evaluated(ctx, JS_UNDEFINED, 0, NULL, load->phase, data);
            load->is_done = true;
        } else if (module_react(ctx, promise, handlers))
            load->is_done = true;
        else
            module_load_fail(ctx, load);
        JS_FreeValue(ctx, handlers[0]);
        JS_FreeValue(ctx, handlers[1]);
        JS_FreeValue(ctx, module);
        JS_FreeValue(ctx, promise);
    }
    module_load_release(JS_GetRuntime(ctx), load);
    lk_scope_close(runtime, mark);
    return JS_UNDEFINED;
}

static ModuleLoad *module_load_create(JSContext *ctx, ModuleState *state, ModuleEntry *root, bool is_synchronous)
{
    ModuleLoad *load = js_mallocz(ctx, sizeof(*load));
    if (!load)
        return NULL;
    load->references = 1;
    load->root = root;
    load->is_synchronous = is_synchronous;
    load->realm = state->realm;
    WriteBarrier_initialize(&load->resolve[0], JS_UNDEFINED);
    WriteBarrier_initialize(&load->resolve[1], JS_UNDEFINED);
    WriteBarrier_initialize(&load->error, JS_UNDEFINED);
    WriteBarrier_initialize(&load->context, JS_UNDEFINED);
    if (state->factories || state->has_failed_factory)
        module_load_put(load, &load->context, JS_GetAsyncContext(ctx->rt));
    list_add_tail(&load->link, &state->loads);
    if (module_load_push(ctx, load, root, NULL, false))
        return load;
    module_load_release(JS_GetRuntime(ctx), load);
    return NULL;
}

static bool module_load_into(JSContext *ctx, ModuleState *state, ModuleEntry *root, JSAtom importer, JSImportPhase phase, JSValue resolve, JSValue reject)
{
    ModuleLoad *load = module_load_create(ctx, state, root, false);
    if (!load) {
        JS_FreeValue(ctx, resolve);
        JS_FreeValue(ctx, reject);
        return false;
    }
    load->wants_namespace = true;
    load->phase = phase;
    load->importer = JS_DupAtom(ctx, importer);
    module_load_put(load, &load->resolve[0], resolve);
    module_load_put(load, &load->resolve[1], reject);
    module_load_advance(ctx, state, load);
    module_load_release(JS_GetRuntime(ctx), load);
    return true;
}

static JSValue module_load_start(JSContext *ctx, ModuleState *state, ModuleEntry *root, bool wants_namespace)
{
    ModuleLoad *load = module_load_create(ctx, state, root, false);
    if (!load)
        return JS_EXCEPTION;
    load->wants_namespace = wants_namespace;
    JSValue settlers[2];
    JSValue promise = JS_NewPromiseCapability(ctx, settlers);
    if (!JS_IsException(promise)) {
        module_load_put(load, &load->resolve[0], settlers[0]);
        module_load_put(load, &load->resolve[1], settlers[1]);
        module_load_advance(ctx, state, load);
    }
    module_load_release(JS_GetRuntime(ctx), load);
    return promise;
}

static JSValue module_namespace(JSContext *ctx, ModuleEntry *entry)
{
    return JS_GetModuleNamespace(ctx, entry->definition);
}

LkValue lk_module_namespace_of(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    ModuleEntry *entry = module_entry_of_key(module_state(ctx), atom);
    JS_FreeAtom(ctx, atom);
    if (entry && entry->definition)
        return lk_own(ctx, module_namespace(ctx, entry));
    const char *name = JS_ToCString(ctx, key);
    if (name)
        JS_ThrowTypeError(ctx, "Module \"%s\" is not in the module registry", name);
    JS_FreeCString(ctx, name);
    return LK_EMPTY;
}

/// Whether `value` is what `isServerConfig` in the text of `bun:main` takes (`src/bundler/entry_points.rs`).
static int module_is_server(JSContext *ctx, JSValueConst value)
{
    if (!JS_IsObject(value) || JS_VALUE_GET_OBJ(value) == JS_VALUE_GET_OBJ(ctx->global_obj))
        return false;
    JSValue fetch = JS_GetPropertyStr(ctx, value, "fetch");
    if (JS_IsException(fetch))
        return -1;
    bool serves = JS_IsFunction(ctx, fetch);
    JS_FreeValue(ctx, fetch);
    if (!serves) {
        JSValue app = JS_GetPropertyStr(ctx, value, "app");
        if (JS_IsException(app))
            return -1;
        serves = !JS_IsUndefined(app) && !JS_IsNull(app);
        JS_FreeValue(ctx, app);
    }
    if (!serves)
        return false;
    JSValue stop = JS_GetPropertyStr(ctx, value, "stop");
    if (JS_IsException(stop))
        return -1;
    serves = !JS_IsFunction(ctx, stop);
    JS_FreeValue(ctx, stop);
    return serves;
}

/// Whether an error is pending because the module `key` exports a server and the program was cut without what serves it.
bool Lokma__throwIfEntryServes(JSContext *ctx, const BunString *key)
{
    JSValue name = lk_from_bun(ctx, key);
    if (JS_IsException(name))
        return true;
    LkValue namespace = lk_module_namespace_of(ctx, name);
    JS_FreeValue(ctx, name);
    if (namespace == LK_EMPTY) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    JSValue exported = JS_GetPropertyStr(ctx, lk_decode(namespace), "default");
    if (JS_IsException(exported))
        return true;
    int serves = module_is_server(ctx, exported);
    JS_FreeValue(ctx, exported);
    if (serves > 0)
        lk_throw_left_out(ctx, "Bun.serve", 9, "build:serves");
    return serves != 0;
}

static bool module_entry_is_evaluated(ModuleEntry *entry)
{
    if (!entry || !entry->definition)
        return false;
    if (module_is_synthetic(entry->definition))
        return entry->definition->status >= JS_MODULE_STATUS_LINKED;
    return entry->definition->status == JS_MODULE_STATUS_EVALUATED && !entry->definition->eval_has_exception;
}

/// Whether `m` has begun to wait during the evaluation that began at `since`, and none of its body has run.
static bool module_waits_since(const JSModuleDef *m, int64_t since)
{
    return m->status == JS_MODULE_STATUS_EVALUATING_ASYNC && m->async_evaluation && m->async_evaluation_timestamp >= since
        && !(m->has_tla && !m->pending_async_dependencies);
}

/// In `dfs_index`, which nothing reads any more once a module waits.
enum { MODULE_STAYS_WAITING = -2 };

/// A cycle of which one module has run, or has begun to, cannot be linked again, and neither can what it waits for.
static void module_keep_waiting(JSContext *ctx, int64_t since)
{
    struct list_head *el;
    list_for_each(el, &ctx->loaded_modules) {
        const JSModuleDef *m = list_entry(el, JSModuleDef, link);
        bool has_begun = !m->async_evaluation || (m->has_tla && !m->pending_async_dependencies);
        if (m->status >= JS_MODULE_STATUS_EVALUATING_ASYNC && has_begun && m->cycle_root && m->cycle_root != m
            && module_waits_since(m->cycle_root, since))
            m->cycle_root->dfs_index = MODULE_STAYS_WAITING;
    }
    bool has_changed = true;
    while (has_changed) {
        has_changed = false;
        list_for_each(el, &ctx->loaded_modules) {
            JSModuleDef *m = list_entry(el, JSModuleDef, link);
            if (!module_waits_since(m, since))
                continue;
            if (m->dfs_index != MODULE_STAYS_WAITING) {
                if (!m->cycle_root || m->cycle_root->dfs_index != MODULE_STAYS_WAITING)
                    continue;
                m->dfs_index = MODULE_STAYS_WAITING;
                has_changed = true;
            }
            for (int i = 0; i < m->req_module_entries_count; i++) {
                JSModuleDef *dependency = m->req_module_entries[i].module;
                if (dependency && module_waits_since(dependency, since) && dependency->dfs_index != MODULE_STAYS_WAITING) {
                    dependency->dfs_index = MODULE_STAYS_WAITING;
                    has_changed = true;
                }
            }
        }
    }
}

/// What a refused `require()` has left waiting for a module that is running now is linked again, as if it had not been
/// asked: it runs when something imports it, and not by itself.
static void module_give_up_waiting(JSContext *ctx, int64_t since)
{
    struct list_head *el;
    module_keep_waiting(ctx, since);
    bool has_changed = true;
    while (has_changed) {
        has_changed = false;
        list_for_each(el, &ctx->loaded_modules) {
            JSModuleDef *m = list_entry(el, JSModuleDef, link);
            if (!module_waits_since(m, since) || m->dfs_index == MODULE_STAYS_WAITING)
                continue;
            bool is_given_up = false;
            for (int i = 0; i < m->req_module_entries_count && !is_given_up; i++) {
                const JSModuleDef *dependency = m->req_module_entries[i].module;
                is_given_up = dependency && ((dependency->status == JS_MODULE_STATUS_LINKED)
                    || (dependency->status == JS_MODULE_STATUS_EVALUATING_ASYNC && !dependency->has_tla && !dependency->pending_async_dependencies
                        && dependency->async_evaluation && dependency->async_evaluation_timestamp < since));
            }
            if (!is_given_up)
                continue;
            m->status = JS_MODULE_STATUS_LINKED;
            m->async_evaluation = false;
            m->pending_async_dependencies = 0;
            m->cycle_root = NULL;
            WriteBarrier_setOwned(ctx->rt, &m->promise, m, JS_UNDEFINED);
            WriteBarrier_setOwned(ctx->rt, &m->resolving_funcs[0], m, JS_UNDEFINED);
            WriteBarrier_setOwned(ctx->rt, &m->resolving_funcs[1], m, JS_UNDEFINED);
            has_changed = true;
        }
    }
    list_for_each(el, &ctx->loaded_modules) {
        JSModuleDef *m = list_entry(el, JSModuleDef, link);
        int count = 0;
        for (int i = 0; i < m->async_parent_modules_count; i++)
            if (m->async_parent_modules[i]->status != JS_MODULE_STATUS_LINKED)
                m->async_parent_modules[count++] = m->async_parent_modules[i];
        m->async_parent_modules_count = count;
    }
}

static JSValue module_require_esm(JSContext *ctx, ModuleState *state, JSAtom key)
{
    ModuleEntry *entry = module_entry_of_key(state, key);
    if (entry && entry->definition) {
        JSModuleStatus status = entry->definition->status;
        if (module_entry_is_evaluated(entry) || (status == JS_MODULE_STATUS_EVALUATING && !entry->definition->has_tla))
            return module_namespace(ctx, entry);
        if (status == JS_MODULE_STATUS_EVALUATING)
            return module_throw_async_required(ctx, key);
    }
    if (!entry)
        entry = module_entry_get(ctx, state, key, JS_ATOM_empty_string);
    ModuleLoad *load = entry ? module_load_create(ctx, state, entry, true) : NULL;
    if (!load)
        return JS_EXCEPTION;
    module_load_advance(ctx, state, load);
    JSValue result = JS_EXCEPTION;
    if (load->is_done) {
        JS_Throw(ctx, js_dup(WriteBarrier_get(&load->error)));
    } else {
        int64_t since = JS_GetRuntime(ctx)->module_async_evaluation_next_timestamp;
        bool was_requiring = ctx->evaluates_required;
        ctx->evaluates_required = true;
        JSValue promise = module_load_evaluate(ctx, load);
        ctx->evaluates_required = was_requiring;
        JSPromiseStateEnum outcome = JS_IsException(promise) ? JS_PROMISE_REJECTED : JS_PromiseState(ctx, promise);
        if (!JS_IsException(promise) && outcome == JS_PROMISE_PENDING)
            module_give_up_waiting(ctx, since);
        if (!JS_IsException(promise))
            js_promise_set_handled(ctx, promise);
        if (load->is_done) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            JS_Throw(ctx, js_dup(WriteBarrier_get(&load->error)));
        } else if (!JS_IsException(promise)) {
            if (outcome == JS_PROMISE_FULFILLED)
                result = module_namespace(ctx, entry);
            else if (outcome == JS_PROMISE_REJECTED)
                JS_Throw(ctx, JS_PromiseResult(ctx, promise));
            else
                module_throw_async_required(ctx, key);
        }
        JS_FreeValue(ctx, promise);
    }
    module_load_release(JS_GetRuntime(ctx), load);
    if (state->has_left_mocks) {
        JSValue error = JS_IsException(result) ? JS_GetException(ctx) : JS_UNDEFINED;
        module_evict_left_mocks(ctx, state);
        if (JS_IsException(result))
            JS_Throw(ctx, error);
    }
    return result;
}

/// What `traceImportCall` of NodeDiagnosticsChannel.cpp does before the load: tells the subscribers of
/// `module.import` and returns the function that is given the promise of the `import()`.
static JSValue module_trace_import(JSContext *ctx, LkValue hook, JSValueConst referrer, JSValueConst specifier)
{
    LkStringView view;
    if (!lk_view(ctx, referrer, &view))
        return JS_EXCEPTION;
    bool is_builtin = !view.length || module_is_text(&view, "native") || module_has_prefix(&view, "builtin://")
        || module_has_prefix(&view, "node:") || module_has_prefix(&view, "bun:") || module_has_prefix(&view, "internal:");
    JSValue parent = is_builtin ? JS_UNDEFINED : module_meta_url(ctx, referrer);
    if (JS_IsException(parent))
        return parent;
    JSValueConst arguments[] = { parent, specifier };
    JSValue finish = JS_Call(ctx, lk_decode(hook), JS_UNDEFINED, 2, arguments);
    JS_FreeValue(ctx, parent);
    return finish;
}

/// Settles the promise of an `import()` as the promise that the hook observes was settled, without a second look at `then`.
static JSValue module_import_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    fulfill_or_reject_promise(ctx, data[0], argv[0], is_rejected);
    return JS_UNDEFINED;
}

/// Fulfills the promise that the test runner watches once the one of the program settles. Whether anybody handles a
/// rejection of that one is left as it is.
static void module_watch_adopted(JSContext *ctx, JSValueConst promise, JSValueConst fulfill)
{
    JSPromiseData *program = js_promise_of(promise);
    bool was_handled = program->is_handled;
    JSValue handlers[] = { js_dup(fulfill), js_dup(fulfill) };
    bool is_waiting = program->promise_state == JS_PROMISE_PENDING && module_react(ctx, promise, handlers);
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    if (is_waiting) {
        program->is_handled = was_handled;
        return;
    }
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, JS_Call(ctx, fulfill, JS_UNDEFINED, 0, NULL));
}

/// `data`: what settles the promise of an `import()`, and what fulfills the one that the test runner watches. A module that
/// exports `then` may keep the program's promise waiting, and the test runner waits with it.
static JSValue module_import_watched(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    int may_wait = !is_rejected && JS_IsObject(argv[0]) ? JS_HasProperty(ctx, argv[0], JS_ATOM_then) : 0;
    if (may_wait < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    if (may_wait <= 0) {
        JS_FreeValue(ctx, JS_Call(ctx, data[1], JS_UNDEFINED, 0, NULL));
        return JS_Call(ctx, data[0], JS_UNDEFINED, argc, argv);
    }
    JSValue promise = js_dup(WriteBarrier_get(&js_fields(JS_VALUE_GET_OBJ(data[0]), promise_function_data)->promise));
    JSValue result = JS_Call(ctx, data[0], JS_UNDEFINED, argc, argv);
    if (!JS_IsException(result))
        module_watch_adopted(ctx, promise, data[1]);
    JS_FreeValue(ctx, promise);
    return result;
}

/// For `vi.dynamicImportSettled()`: a promise beside the one of the program, which is fulfilled just before that one settles
/// either way, so the program's promise behaves as without it. Undefined if there is none, and then `settlers` stay as they
/// are. The caller owns it.
static JSValue module_watch_import(JSContext *ctx, JSValue settlers[2])
{
    JSValue own[2];
    JSValue watched = JS_NewPromiseCapability(ctx, own);
    if (JS_IsException(watched)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_UNDEFINED;
    }
    JSValue wrappers[2];
    for (int i = 0; i < 2; i++) {
        JSValueConst data[] = { settlers[i], own[0] };
        wrappers[i] = JS_NewCFunctionData(ctx, module_import_watched, 1, i, 2, data);
    }
    JS_FreeValue(ctx, own[0]);
    JS_FreeValue(ctx, own[1]);
    if (JS_IsException(wrappers[0]) || JS_IsException(wrappers[1])) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, wrappers[0]);
        JS_FreeValue(ctx, wrappers[1]);
        JS_FreeValue(ctx, watched);
        return JS_UNDEFINED;
    }
    for (int i = 0; i < 2; i++) {
        JS_FreeValue(ctx, settlers[i]);
        settlers[i] = wrappers[i];
    }
    return watched;
}

/// Says which module a watched `import()` asked for, once that is known.
static void module_name_watched_import(JSContext *ctx, JSValueConst watched, JSAtom key)
{
    JSValue name = JS_AtomToString(ctx, key);
    if (Bun__Mock__didResolveDynamicImport(ctx, lk_peek(watched), lk_peek(name)) == LK_EMPTY)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, name);
}

/// Settles the caller's promise once `observed` is settled.
static bool module_forward_import(JSContext *ctx, JSValueConst observed, JSValueConst resolve)
{
    JSValue *promise = WriteBarrier_values(&js_fields(JS_VALUE_GET_OBJ(resolve), promise_function_data)->promise);
    JSValue handlers[] = {
        JS_NewCFunctionData(ctx, module_import_settled, 1, 0, 1, vc(promise)),
        JS_NewCFunctionData(ctx, module_import_settled, 1, 1, 1, vc(promise)),
    };
    bool is_done = module_react(ctx, observed, handlers);
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    return is_done;
}

/// Makes the async context of the graph the current one and returns the one before, uninitialized without a graph.
static JSValue module_enter_graph(JSContext *ctx, ModuleState *state)
{
    return state->enter_graph ? state->enter_graph(ctx) : JS_UNINITIALIZED;
}

static void module_leave_graph(JSContext *ctx, JSValue previous)
{
    if (!JS_IsUninitialized(previous))
        JS_SetAsyncContext(JS_GetRuntime(ctx), previous);
}

/// Whether an `import()` of a graph waits for a later turn of the event loop: a file that is not loaded is never there at once,
/// so a graph that imports one after the other does not keep the host from its events.
static bool module_import_waits(JSContext *ctx, const ModuleState *state, const ModuleEntry *entry)
{
    return state->take_turn && module_has_own_main(ctx, state) && entry->status == MODULE_NEW && !module_key_is_builtin(ctx, entry->key);
}

/// The job goes on in a later turn with what has been resolved: its fourth and fifth argument are the key and the type then.
static void module_import_take_turn(JSContext *ctx, JSJobFunc *job, const ModuleState *state, const ModuleEntry *entry, JSValueConst *argv)
{
    JSValue key = JS_AtomToString(ctx, entry->key), type = JS_AtomToString(ctx, entry->type);
    JSValueConst arguments[MODULE_IMPORT_ARGUMENTS] = { argv[0], argv[1], argv[2], key, type, argv[5], argv[6] };
    state->take_turn(ctx, job, MODULE_IMPORT_ARGUMENTS, arguments);
    JS_FreeValue(ctx, key);
    JS_FreeValue(ctx, type);
}

static ModuleEntry *module_import_resolved(JSContext *ctx, ModuleState *state, JSValueConst key, JSValueConst type, bool is_source)
{
    JSAtom key_atom = JS_ValueToAtom(ctx, key), type_atom = JS_ValueToAtom(ctx, type);
    ModuleEntry *entry = key_atom == JS_ATOM_NULL || type_atom == JS_ATOM_NULL ? NULL
        : (is_source ? module_entry_get_source : module_entry_get)(ctx, state, key_atom, type_atom);
    JS_FreeAtom(ctx, key_atom);
    JS_FreeAtom(ctx, type_atom);
    return entry ? module_entry_for_caller(ctx, state, entry, true) : NULL;
}

/// The default export of the namespace of a source entry, for `import.source()`. Its data: the two functions of the
/// promise, the key and the type.
static JSValue module_import_source_loaded(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSValue object = JS_GetPropertyStr(ctx, argv[0], "default");
    JSAtom key = JS_ValueToAtom(ctx, data[2]), type = JS_ValueToAtom(ctx, data[3]);
    const ModuleEntry *entry = key == JS_ATOM_NULL || type == JS_ATOM_NULL ? NULL : module_entry_find_source(module_state(ctx), key, type);
    bool is_refused = entry ? !entry->has_source : JS_IsUndefined(object);
    if (is_refused) {
        JS_FreeValue(ctx, object);
        if (key != JS_ATOM_NULL)
            module_throw_no_source(ctx, key);
    }
    JS_FreeAtom(ctx, key);
    JS_FreeAtom(ctx, type);
    if (is_refused || JS_IsException(object))
        object = JS_GetException(ctx);
    JSValue answer = JS_Call(ctx, data[is_refused ? 1 : 0], JS_UNDEFINED, 1, vc(&object));
    JS_FreeValue(ctx, object);
    return answer;
}

/// Loads what an `import()` asked for. The engine cannot do that while the code that asks is running.
static JSValue module_import_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    ModuleState *state = module_state(ctx);
    JSValueConst reject = argv[1];
    JSImportPhase phase = JS_VALUE_GET_INT(argv[5]);
    JSAtom referrer = JS_ValueToAtom(ctx, argv[2]);
    JSValue previous = module_enter_graph(ctx, state);
    ModuleEntry *entry = NULL;
    if (state->is_disposed)
        module_throw_disposed(ctx);
    else if (argc > MODULE_IMPORT_ARGUMENTS)
        entry = module_import_resolved(ctx, state, argv[3], argv[4], phase == JS_IMPORT_PHASE_SOURCE);
    else if (referrer != JS_ATOM_NULL)
        entry = (phase == JS_IMPORT_PHASE_SOURCE ? module_entry_resolve_source : module_entry_resolve)(ctx, state, argv[3], argv[4], referrer, false);
    if (entry && argc == MODULE_IMPORT_ARGUMENTS && module_import_waits(ctx, state, entry)) {
        module_import_take_turn(ctx, module_import_job, state, entry, argv);
        module_leave_graph(ctx, previous);
        JS_FreeAtom(ctx, referrer);
        lk_scope_close(runtime, mark);
        return JS_UNDEFINED;
    }
    if (entry && JS_IsObject(argv[6]))
        module_name_watched_import(ctx, argv[6], entry->key);
    JSValue resolve = js_dup(argv[0]);
    if (entry && phase == JS_IMPORT_PHASE_SOURCE) {
        JSValue key = JS_AtomToString(ctx, entry->key), type = JS_AtomToString(ctx, entry->type);
        JSValueConst data[] = { argv[0], reject, key, type };
        JS_FreeValue(ctx, resolve);
        resolve = JS_NewCFunctionData(ctx, module_import_source_loaded, 1, 0, countof(data), data);
        JS_FreeValue(ctx, key);
        JS_FreeValue(ctx, type);
        phase = JS_IMPORT_PHASE_EVALUATION;
        if (JS_IsException(resolve))
            entry = NULL;
    }
    if (!entry)
        JS_FreeValue(ctx, resolve);
    if (!entry || !module_load_into(ctx, state, entry, referrer, phase, resolve, js_dup(reject))) {
        JSValue error = JS_GetException(ctx);
        JS_FreeValue(ctx, JS_Call(ctx, reject, JS_UNDEFINED, 1, vc(&error)));
        JS_FreeValue(ctx, error);
    }
    module_leave_graph(ctx, previous);
    JS_FreeAtom(ctx, referrer);
    lk_scope_close(runtime, mark);
    return JS_UNDEFINED;
}

/// The subscribers of `module.import` hear of an `import()` during the call, the load follows in a job.
static int module_import_call_in_context(JSContext *ctx, JSValueConst basename, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions)
{
    if (!JS_IsString(basename)) {
        JS_ThrowTypeError(ctx, "no function filename for import()");
        return -1;
    }
    const char *key = JS_ToCString(ctx, basename);
    const LkModuleObserver *observer = module_observer(ctx);
    if (key && observer)
        observer->imports(ctx, key);
    JSValue referrer = key ? JS_NewStringLen(ctx, key, lk_module_key_length(key, strlen(key))) : JS_EXCEPTION;
    JS_FreeCString(ctx, key);
    if (JS_IsException(referrer))
        return -1;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue traced = Bun__diagnosticsHook(ctx, MODULE_HOOK_IMPORT);
    JSValue finish = JS_UNDEFINED;
    JSValue observed = JS_UNDEFINED;
    JSValue settlers[2] = { js_dup(resolving_functions[0]), js_dup(resolving_functions[1]) };
    if (traced != LK_EMPTY) {
        finish = module_trace_import(ctx, traced, referrer, specifier);
        if (!JS_IsException(finish)) {
            JS_FreeValue(ctx, settlers[0]);
            JS_FreeValue(ctx, settlers[1]);
            observed = JS_NewPromiseCapability(ctx, settlers);
            if (JS_IsException(observed))
                settlers[0] = settlers[1] = JS_UNDEFINED;
        }
    }
    bool is_started = !JS_IsException(finish) && !JS_IsException(observed);
    JSValue watched = is_started && isBunTest ? module_watch_import(ctx, settlers) : JS_UNDEFINED;
    if (is_started) {
        JSValueConst arguments[MODULE_IMPORT_ARGUMENTS] = { settlers[0], settlers[1], referrer, specifier, attributes, js_int32(phase), watched };
        is_started = JS_EnqueueJob(ctx, module_import_job, MODULE_IMPORT_ARGUMENTS, arguments) >= 0;
    }
    if (is_started && JS_IsObject(watched) && Bun__Mock__didStartDynamicImport(ctx, lk_peek(watched), LK_UNDEFINED) == LK_EMPTY)
        JS_FreeValue(ctx, JS_GetException(ctx));
    if (is_started && JS_IsFunction(ctx, finish)) {
        JSValue done = JS_Call(ctx, finish, JS_UNDEFINED, 1, vc(&observed));
        is_started = !JS_IsException(done);
        JS_FreeValue(ctx, done);
    }
    if (is_started && JS_IsObject(observed))
        is_started = module_forward_import(ctx, observed, resolving_functions[0]);
    JS_FreeValue(ctx, settlers[0]);
    JS_FreeValue(ctx, settlers[1]);
    JS_FreeValue(ctx, watched);
    JS_FreeValue(ctx, observed);
    JS_FreeValue(ctx, finish);
    JS_FreeValue(ctx, referrer);
    lk_scope_close(runtime, mark);
    return is_started ? 0 : -1;
}

/// The host's part of `import()`. A module of a disposed graph imports nothing any more: the host that calls one of its functions
/// is told so, and what the graph itself still runs waits for good, or a loop that tries again would never end.
static int module_import_call(JSContext *ctx, JSValueConst function, JSValueConst basename, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions, void *opaque)
{
    ModuleState *state = module_state(ctx);
    if (state->is_disposed) {
        JSContext *(*current)(JSContext *) = module_classes(JS_GetRuntime(ctx))->current_realm;
        if (current && current(ctx) == ctx)
            return 0;
        module_throw_disposed(ctx);
        return -1;
    }
    JSValue previous = module_enter_graph(ctx, state);
    int result = module_import_call_in_context(ctx, basename, specifier, attributes, phase, resolving_functions);
    module_leave_graph(ctx, previous);
    return result;
}

void lk_module_set_graph(JSContext *ctx, uint32_t identifier, JSValue (*enter)(JSContext *ctx), LkModuleTurn *take_turn)
{
    ModuleState *state = module_state(ctx);
    state->graph = identifier;
    state->enter_graph = enter;
    state->take_turn = take_turn;
}

/// Whether the module that was asked for has begun to run: its CommonJS code, or the body of the ES module. What its
/// dependencies have run does not count.
static bool module_load_has_begun(JSContext *ctx, const ModuleLoad *load)
{
    if (load->root->status == MODULE_RUNNING)
        return true;
    const JSModuleDef *definition = load->root->definition;
    if (!definition || definition->init_func || JS_VALUE_GET_TAG(WriteBarrier_get(&definition->func_obj)) != JS_TAG_OBJECT)
        return false;
    for (const CallFrame *frame = js_top_frame(ctx->rt); frame; frame = js_caller_frame(frame))
        if (JS_VALUE_GET_TAG(js_frame_function(frame)) == JS_TAG_OBJECT && JS_VALUE_GET_PTR(js_frame_function(frame)) == JS_VALUE_GET_PTR(WriteBarrier_get(&definition->func_obj)))
            return true;
    return false;
}

/// The loads whose modules have not begun to be evaluated end here. One that waits at a top-level `await` stays pending.
static void module_fail_loads_of_disposed(JSContext *ctx, ModuleState *state)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    struct list_head *el, *next;
    list_for_each_safe(el, next, &state->loads) {
        ModuleLoad *load = list_entry(el, ModuleLoad, link);
        if (load->is_done || module_load_has_begun(ctx, load))
            continue;
        bool was_ready = load->is_ready;
        load->references++;
        if (was_ready) {
            list_del(&load->ready);
            load->is_ready = false;
        }
        module_throw_disposed(ctx);
        module_load_fail(ctx, load);
        if (was_ready)
            module_load_release(rt, load);
        module_load_release(rt, load);
    }
}

/// What is linked but has not run never does: a deferred namespace says so whoever reads it.
static void module_forbid_evaluation(JSContext *ctx, ModuleState *state)
{
    struct list_head *el;
    list_for_each(el, &state->entries) {
        JSModuleDef *definition = list_entry(el, ModuleEntry, link)->definition;
        if (!definition || definition->status != JS_MODULE_STATUS_LINKED || module_is_synthetic(definition))
            continue;
        module_throw_disposed(ctx);
        WriteBarrier_setOwned(ctx->rt, &definition->eval_exception, definition, JS_GetException(ctx));
        definition->eval_has_exception = true;
        definition->status = JS_MODULE_STATUS_EVALUATED;
        definition->cycle_root = definition;
    }
}

void lk_module_dispose_graph(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    if (!state->is_disposed) {
        state->is_disposed = true;
        LkRuntime *runtime = lk_runtime(ctx);
        size_t mark = lk_scope_open(runtime);
        module_fail_loads_of_disposed(ctx, state);
        module_forbid_evaluation(ctx, state);
        lk_scope_close(runtime, mark);
    }
    lk_module_clear(ctx);
}

JSValue lk_module_follow(JSContext *ctx, JSValue promise)
{
    if (JS_IsException(promise))
        return promise;
    JSValue settlers[2];
    JSValue followed = JS_NewPromiseCapability(ctx, settlers);
    if (!JS_IsException(followed)) {
        JS_FreeValue(ctx, settlers[0]);
        JS_FreeValue(ctx, settlers[1]);
        JSValue handlers[] = {
            JS_NewCFunctionData(ctx, module_import_settled, 1, 0, 1, vc(&followed)),
            JS_NewCFunctionData(ctx, module_import_settled, 1, 1, 1, vc(&followed)),
        };
        if (!module_react(ctx, promise, handlers)) {
            JS_FreeValue(ctx, followed);
            followed = JS_EXCEPTION;
        }
        JS_FreeValue(ctx, handlers[0]);
        JS_FreeValue(ctx, handlers[1]);
    }
    JS_FreeValue(ctx, promise);
    return followed;
}

void lk_module_set_current_realm(JSContext *ctx, JSContext *(*current)(JSContext *ctx))
{
    module_classes(JS_GetRuntime(ctx))->current_realm = current;
}

void lk_module_set_file_realm(JSContext *ctx, JSContext *file)
{
    module_classes(JS_GetRuntime(ctx))->file_realm = file;
}

JSValue lk_module_import_from(JSContext *ctx, JSValueConst specifier, JSValueConst referrer)
{
    ModuleState *state = module_state(ctx);
    if (state->is_disposed)
        return module_throw_disposed(ctx);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSAtom from = JS_ValueToAtom(ctx, referrer);
    ModuleEntry *entry = from == JS_ATOM_NULL ? NULL : module_entry_resolve(ctx, state, specifier, JS_UNDEFINED, from, false);
    JS_FreeAtom(ctx, from);
    JSValue promise = JS_EXCEPTION;
    if (entry) {
        bool becomes_main = state->graph && JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_GRAPH_MAIN])) && !module_key_is_builtin(ctx, entry->key);
        if (becomes_main)
            module_value_set(ctx, state, MODULE_GRAPH_MAIN, JS_AtomToString(ctx, entry->key));
        promise = module_load_start(ctx, state, entry, true);
        if (becomes_main && JS_IsException(promise))
            lk_field_clear(ctx->rt, &state->values[MODULE_GRAPH_MAIN]);
    }
    lk_scope_close(runtime, mark);
    return promise;
}

static JSValue module_old_import_meta(JSContext *ctx, JSValueConst function, bool is_before_body, void *opaque);

void lk_module_install(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    module_classes(rt);
    if (!module_placeholder(ctx, module_state(ctx)))
        abort();
    JS_SetModuleLoaderFunc(rt, module_normalize_to_placeholder, module_load_placeholder, NULL);
    JS_SetImportCallFunc(rt, module_import_call, NULL);
    JS_SetImportMetaFunc(rt, module_old_import_meta, NULL);
    JS_SetDynamicCodeHooks(rt, &(JSDynamicCodeHooks){ .ensure_can_compile = module_ensure_can_compile }, NULL);
}

void lk_module_clear(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    while (!list_empty(&state->entries))
        module_entry_evict(ctx, state, list_entry(state->entries.next, ModuleEntry, link));
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_REQUIRE_MAP])))
        JS_FreeValue(ctx, js_map_clear(ctx, WriteBarrier_get(&state->values[MODULE_REQUIRE_MAP]), 0, NULL, 0));
}

/// Kept in `dfs_index`, which only means something while modules are linked or run.
enum { MODULE_GOES = INT_MIN };

static bool module_add_old_meta(JSContext *ctx, ModuleState *state, JSAtom name, JSValueConst meta)
{
    if (js_resize_array(ctx, (void **)&state->old_metas, sizeof(*state->old_metas), &state->old_meta_size, state->old_meta_count + 1))
        return false;
    state->old_metas[state->old_meta_count++] = (ModuleOldMeta){ JS_DupAtom(ctx, name), { JS_UNDEFINED } };
    WriteBarrier_set(ctx->rt, &state->old_metas[state->old_meta_count - 1].meta, state->realm, meta);
    return true;
}

/// A name that only the table holds is that of no code any more. The notes of the JIT on a watched run hold code too, 512 pieces at most (`T2_NOTES`),
/// until the next full collection: measured over 3,000 deletions, no more than one entry stays for it with the settings that we ship.
static void module_drop_old_metas(JSContext *ctx, ModuleState *state)
{
    int kept = 0;
    for (int i = 0; i < state->old_meta_count; i++) {
        ModuleOldMeta *old = &state->old_metas[i];
        if (!js_is_only_mine(js_name_text(ctx, old->name))) {
            if (kept < i) {
                state->old_metas[kept].name = old->name;
                WriteBarrier_move(&state->old_metas[kept].meta, &old->meta);
                WriteBarrier_initialize(&old->meta, JS_UNDEFINED);
            }
            kept++;
            continue;
        }
        JSAtom name = old->name;
        JSValue meta = WriteBarrier_take(ctx->rt, &old->meta);
        old->name = JS_ATOM_NULL;
        JS_FreeAtom(ctx, name);
        JS_FreeValue(ctx, meta);
    }
    state->old_meta_count = kept;
}

/// `import.meta` in the code of a module that is gone. The engine finds that of the others by their name. Without a row nobody has kept the
/// object or written to it, so a new one is the same to a script.
static JSValue module_old_import_meta(JSContext *ctx, JSValueConst function, bool is_before_body, void *opaque)
{
    const JSCode *code = is_before_body ? NULL : js_function_code(function);
    ModuleState *state = module_state(ctx);
    if (!code || !state->has_let_go)
        return JS_UNDEFINED;
    const char *name = JS_AtomToCString(ctx, js_code_file(code));
    if (!name)
        return JS_EXCEPTION;
    size_t length = strlen(name), shown = lk_module_key_length(name, length);
    bool is_gone = shown < length && !js_find_loaded_module_by_name(ctx, js_code_file(code));
    JSValue key = is_gone ? JS_NewStringLen(ctx, name, shown) : JS_UNDEFINED;
    JS_FreeCString(ctx, name);
    if (!is_gone)
        return key;
    for (int i = 0; i < state->old_meta_count; i++) {
        if (state->old_metas[i].name == js_code_file(code)) {
            JS_FreeValue(ctx, key);
            return js_dup(WriteBarrier_get(&state->old_metas[i].meta));
        }
    }
    JSValue meta = JS_IsException(key) ? key : lk_module_import_meta(ctx, key);
    JS_FreeValue(ctx, key);
    if (!JS_IsException(meta) && !module_add_old_meta(ctx, state, js_code_file(code), meta)) {
        JS_FreeValue(ctx, meta);
        return JS_EXCEPTION;
    }
    return meta;
}

/// Whether a namespace has an export of a lazy module that nobody has read, one that it exports again or its own: module_namespace_read() needs
/// the definition for it.
static bool module_has_unread(const JSObject *namespace)
{
    uint32_t cursor = 0;
    JSAtom name;
    JSPlace place;
    while (js_next_own(namespace, &cursor, &name, &place)) {
        if (js_place_is_unmade(place))
            return true;
    }
    return false;
}

/// Whether only the engine's list has a definition. Its own deferred namespace has a reference to it too, which counts while somebody holds that
/// or evaluates one.
static bool module_is_unheld(const JSRuntime *rt, const JSModuleDef *definition)
{
    bool has_own = JS_IsObject(WriteBarrier_get(&definition->deferred_ns)) && js_is_only_mine(JS_VALUE_GET_PTR(WriteBarrier_get(&definition->deferred_ns))) && !rt->deferred_evaluations;
    return js_has_only_holders(definition, 1 + has_own);
}

static bool module_entry_may_go(const JSRuntime *rt, const ModuleEntry *entry)
{
    const JSModuleDef *definition = entry->definition;
    if (entry->status == MODULE_FETCHING || entry->status == MODULE_RUNNING || entry->waiting_count || entry->addresses_out || entry->has_arrived || entry->holders)
        return false;
    if (!definition)
        return true;
    if (definition->status == JS_MODULE_STATUS_LINKING || definition->status == JS_MODULE_STATUS_EVALUATING || definition->status == JS_MODULE_STATUS_EVALUATING_ASYNC)
        return false;
    if (definition->body || !module_is_unheld(rt, definition))
        return false;
    return !JS_IsObject(WriteBarrier_get(&definition->module_ns)) || js_is_only_mine(JS_VALUE_GET_PTR(WriteBarrier_get(&definition->module_ns))) || !module_has_unread(JS_VALUE_GET_OBJ(WriteBarrier_get(&definition->module_ns)));
}

static void module_definition_stays(JSModuleDef *definition, bool *has_changed)
{
    if (!definition || definition->dfs_index != MODULE_GOES)
        return;
    definition->dfs_index = 0;
    *has_changed = true;
}

/// Whoever is reached from a module that stays, stays: whatever a load works with is reached from its root. The `dfs_index` of a module that
/// is linked or run meanwhile is left alone.
static void module_mark_what_goes(JSContext *ctx, ModuleState *state)
{
    struct list_head *lists[] = { &state->entries, &state->evicted };
    struct list_head *el;
    list_for_each(el, &state->evicted) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        entry->goes = module_entry_may_go(ctx->rt, entry);
    }
    list_for_each(el, &state->loads)
        list_entry(el, ModuleLoad, link)->root->goes = false;
    list_for_each(el, &state->evicted) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (entry->definition && (entry->goes || entry->definition->dfs_index == MODULE_GOES))
            entry->definition->dfs_index = entry->goes ? MODULE_GOES : 0;
    }
    bool has_changed = true;
    while (has_changed) {
        has_changed = false;
        for (int k = 0; k < countof(lists); k++) {
            list_for_each(el, lists[k]) {
                ModuleEntry *entry = list_entry(el, ModuleEntry, link);
                JSModuleDef *definition = entry->definition;
                if (entry->goes && definition && definition->dfs_index != MODULE_GOES) {
                    entry->goes = false;
                    has_changed = true;
                }
                if (entry->goes || !definition || !entry->dependencies)
                    continue;
                for (int i = 0; i < definition->req_module_entries_count; i++) {
                    ModuleEntry *dependency = entry->dependencies[i];
                    if (dependency && dependency->goes) {
                        dependency->goes = false;
                        has_changed = true;
                        module_definition_stays(dependency->definition, &has_changed);
                    }
                }
            }
        }
        list_for_each(el, &ctx->loaded_modules) {
            JSModuleDef *definition = list_entry(el, JSModuleDef, link);
            if (definition->dfs_index == MODULE_GOES)
                continue;
            for (int i = 0; i < definition->req_module_entries_count; i++)
                module_definition_stays(definition->req_module_entries[i].module, &has_changed);
            for (int i = 0; i < definition->async_parent_modules_count; i++)
                module_definition_stays(definition->async_parent_modules[i], &has_changed);
            module_definition_stays(definition->cycle_root, &has_changed);
        }
    }
}

/// `export * as name from` makes a property that points to the other module until somebody reads it. Reads those of a namespace that a
/// script holds. The namespaces that come of it can have such properties too.
static bool module_fill_reexports(JSContext *ctx, const JSModuleDef *definition, bool *has_changed)
{
    if (!JS_IsObject(WriteBarrier_get(&definition->module_ns)) || js_is_only_mine(JS_VALUE_GET_PTR(WriteBarrier_get(&definition->module_ns))))
        return true;
    JSObject *namespace = JS_VALUE_GET_OBJ(WriteBarrier_get(&definition->module_ns));
    uint32_t cursor = 0;
    JSAtom name;
    JSPlace place;
    while (js_next_own(namespace, &cursor, &name, &place)) {
        if (!js_place_is_of_namespace(place))
            continue;
        if (js_place_fill_in(ctx, namespace, name, place) < 0)
            return false;
        *has_changed = true;
    }
    return true;
}

/// Before anything is marked: a namespace that a script gets hold of here can be that of a lazy module, which stays then.
static bool module_fill_old_namespaces(JSContext *ctx, ModuleState *state)
{
    struct list_head *el;
    bool has_changed = true;
    while (has_changed) {
        has_changed = false;
        list_for_each(el, &state->evicted) {
            const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->definition && !module_fill_reexports(ctx, entry->definition, &has_changed))
                return false;
        }
    }
    return true;
}

static LkInstance *module_meta_instance(JSContext *ctx, JSValueConst value);

/// An `import.meta` that a script could tell from a new one.
static bool module_keep_old_metas(JSContext *ctx, ModuleState *state)
{
    struct list_head *el;
    list_for_each(el, &state->evicted) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (!entry->goes || !entry->definition || !JS_IsObject(WriteBarrier_get(&entry->definition->meta_obj)))
            continue;
        const JSObject *meta = JS_VALUE_GET_OBJ(WriteBarrier_get(&entry->definition->meta_obj));
        LkInstance *instance = module_meta_instance(ctx, WriteBarrier_get(&entry->definition->meta_obj));
        const JSOwnWalk names = js_own_walk(meta);
        bool is_known = !js_is_only_mine(meta) || js_is_watched(meta) || js_own_walk_end(&names) || js_proto_of(meta) || !js_is_extensible(meta)
            || (instance && JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_META_REQUIRE))));
        if (is_known && !module_add_old_meta(ctx, state, entry->definition->module_name, WriteBarrier_get(&entry->definition->meta_obj)))
            return false;
    }
    return true;
}

/// Whether an evicted module may come back: the test runner and mocks do that.
static bool module_brings_back(const ModuleState *state)
{
    return isBunTest || state->keeps_old || state->has_mock_modules || state->has_left_mocks || state->factories;
}

/// Frees the evicted modules that nobody works with, and what we know of them. A closure that is left holds its variables, its code and its
/// realm by itself.
static void module_sweep(JSContext *ctx, ModuleState *state)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    state->deleted = 0;
    bool is_ready = module_fill_old_namespaces(ctx, state);
    if (is_ready) {
        module_mark_what_goes(ctx, state);
        is_ready = module_keep_old_metas(ctx, state);
    }
    if (!is_ready) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    struct list_head *el, *next;
    list_for_each_safe(el, next, &state->evicted) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (!entry->goes)
            continue;
        list_del(&entry->link);
        state->has_let_go = true;
        lk_field_clear(rt, &entry->promise);
        lk_field_clear(rt, &entry->error);
        lk_field_clear(rt, &entry->import_error);
        lk_field_clear(rt, &entry->module);
        if (entry->definition)
            js_free_module_def(ctx, entry->definition);
        module_entry_free(rt, entry);
    }
}

/// After a reload. Does nothing while a module is loaded or runs, the next reload does it for both then.
void lk_module_let_go_of_old(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    ModuleState *state = module_state(ctx);
    module_drop_old_metas(ctx, state);
    if (module_brings_back(state) || state->running || js_top_frame(rt) || rt->deferred_evaluations)
        return;
    if (list_empty(&state->loads) && list_empty(&state->arrivals) && list_empty(&state->ready_loads))
        module_sweep(ctx, state);
}

/// Scripts can be on the stack, and modules can be loaded or run. Whoever works with a module while a script runs has a load for it or holds it,
/// see module_hold().
static void module_sweep_deleted(JSContext *ctx, ModuleState *state)
{
    if (module_brings_back(state))
        return;
    module_drop_old_metas(ctx, state);
    module_sweep(ctx, state);
}

static JSValue module_sweep_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    ModuleState *state = module_state(ctx);
    state->will_sweep = false;
    module_sweep_deleted(ctx, state);
    return JS_UNDEFINED;
}

/// The program has deleted a module from the registry. It is freed in a job, when the script that did it has let go of it too. A script that
/// does not come back to the event loop gets a sweep now and then, seldom enough that it costs next to nothing for each module. Without memory
/// for the job the next deletion does it.
static void module_note_deleted(JSContext *ctx, ModuleState *state)
{
    if (module_brings_back(state))
        return;
    if (++state->deleted > state->entry_count / 8)
        module_sweep_deleted(ctx, state);
    if (state->will_sweep)
        return;
    state->will_sweep = JS_EnqueueJob(ctx, module_sweep_job, 0, NULL) >= 0;
    if (!state->will_sweep)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

static bool module_evict_atom(JSContext *ctx, ModuleState *state, JSAtom key)
{
    ModuleEntry *entry;
    bool found = false;
    while ((entry = module_entry_of_key(state, key))) {
        module_entry_evict(ctx, state, entry);
        found = true;
    }
    while ((entry = module_entry_find_source(state, key, JS_ATOM_NULL)))
        module_entry_evict(ctx, state, entry);
    module_cache_did_unload(JS_GetRuntime(ctx), key);
    return found;
}

bool lk_module_evict(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    bool found = atom != JS_ATOM_NULL && module_evict_atom(ctx, module_state(ctx), atom);
    JS_FreeAtom(ctx, atom);
    return found;
}

static bool module_entry_imports(const ModuleEntry *entry, const ModuleEntry *imported)
{
    if (!entry->definition || !entry->dependencies)
        return false;
    for (int i = 0; i < entry->definition->req_module_entries_count; i++)
        if (entry->dependencies[i] == imported)
            return true;
    return false;
}

void lk_module_forget_failed(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry **gone = js_malloc(ctx, sizeof(*gone) * (state->entry_count + 1));
    int count = 0;
    struct list_head *el, *next;
    if (atom != JS_ATOM_NULL && gone) {
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->key == atom) {
                module_entry_evict(ctx, state, entry);
                gone[count++] = entry;
            }
        }
    }
    for (int i = 0; i < count; i++) {
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            const JSModuleDef *definition = entry->definition;
            if (!module_entry_imports(entry, gone[i]) || module_is_synthetic(definition)
                || (definition->status == JS_MODULE_STATUS_EVALUATED && !definition->eval_has_exception && !module_is_in_unfinished_cycle(definition)))
                continue;
            module_entry_evict(ctx, state, entry);
            gone[count++] = entry;
        }
    }
    js_free(ctx, gone);
    JS_FreeAtom(ctx, atom);
}

static bool module_load_is_live(const ModuleLoad *load)
{
    return !load->is_done && !load->is_abandoned;
}

/// Whether a load has a module: it was asked for it, is about to visit it, has visited it or a module that imports it.
static bool module_load_has(const ModuleLoad *load, const ModuleEntry *entry)
{
    if (load->root == entry)
        return true;
    for (int i = 0; i < load->stack_count; i++)
        if (load->stack[i].entry == entry)
            return true;
    for (int i = 0; i < load->visited_count; i++)
        if (load->visited[i] == entry || module_entry_imports(load->visited[i], entry))
            return true;
    return false;
}

static bool module_entry_has_live_load(ModuleState *state, const ModuleEntry *entry)
{
    for (int i = 0; i < entry->waiting_count; i++)
        if (module_load_is_live(entry->waiting[i]))
            return true;
    struct list_head *el;
    list_for_each(el, &state->loads) {
        const ModuleLoad *load = list_entry(el, ModuleLoad, link);
        if (module_load_is_live(load) && module_load_has(load, entry))
            return true;
    }
    return false;
}

/// Whether a load is still at work on a module. One whose load has failed is not, and neither is one that is linked and
/// never runs, because a module before it has thrown.
static bool module_entry_is_loading(ModuleState *state, const ModuleEntry *entry)
{
    if (entry->status == MODULE_FAILED)
        return false;
    if (!entry->definition || entry->definition->status <= JS_MODULE_STATUS_LINKED)
        return module_entry_has_live_load(state, entry);
    return entry->definition->status != JS_MODULE_STATUS_EVALUATED;
}

static bool module_note_key(JSContext *ctx, JSValueConst set, JSAtom key)
{
    return JS_DefinePropertyValue(ctx, set, key, JS_TRUE, JS_PROP_C_W_E) >= 0;
}

/// Evicts an entry with the CommonJS module of the same key, or notes its key in `waiting` while it is loading.
/// `keeps_required` spares the CommonJS module.
static bool module_evict_or_wait(JSContext *ctx, ModuleState *state, ModuleEntry *entry, JSValueConst waiting, bool keeps_required)
{
    if (JS_IsObject(waiting) && module_entry_is_loading(state, entry)) {
        module_note_key(ctx, waiting, entry->key);
        return false;
    }
    if (!keeps_required) {
        JSValue name = JS_AtomToString(ctx, entry->key);
        if (JS_IsException(name))
            return false;
        module_map_delete(ctx, module_require_map(ctx, state), name);
        JS_FreeValue(ctx, name);
    }
    module_cache_did_unload(JS_GetRuntime(ctx), entry->key);
    module_entry_evict(ctx, state, entry);
    return true;
}

/// Adds the second module that a factory got in place of `entry` to a list of modules whose importers go: the loader finds it
/// under no key. Gives the new length.
static int module_list_twin(ModuleEntry **list, int count, const ModuleEntry *entry)
{
    if (!entry->twin)
        return count;
    for (int i = 0; i < count; i++)
        if (list[i] == entry->twin)
            return count;
    list[count] = entry->twin;
    return count + 1;
}

static void module_evict_graph(JSContext *ctx, JSValueConst key, bool keeps_module, bool keeps_required, JSValueConst waiting, bool keeps_source)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    struct list_head *el, *next;
    int forgotten = 0;
    list_for_each(el, &state->evicted) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        forgotten += entry->key == atom && entry->is_mock;
    }
    ModuleEntry **gone = js_malloc(ctx, sizeof(*gone) * ((state->entry_count + 1) * 2 + forgotten));
    int count = 0;
    if (atom != JS_ATOM_NULL && gone) {
        bool has_entry = false;
        list_for_each(el, &state->evicted) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (!keeps_module && entry->key == atom && entry->is_mock)
                gone[count++] = entry;
        }
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->key != atom)
                continue;
            if (keeps_source && entry->is_source && entry->has_source)
                continue;
            has_entry = true;
            count = module_list_twin(gone, count, entry);
            if (keeps_module || module_evict_or_wait(ctx, state, entry, waiting, keeps_required))
                gone[count++] = entry;
        }
        if (!has_entry && !keeps_module && !keeps_required)
            module_map_delete(ctx, module_require_map(ctx, state), key);
    }
    for (int i = 0; i < count; i++) {
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->twin && module_entry_imports(entry->twin, gone[i]))
                count = module_list_twin(gone, count, entry);
            if (entry->is_of_preload || entry->key == atom || !module_entry_imports(entry, gone[i]))
                continue;
            if (!JS_IsObject(waiting) && entry->definition->status != JS_MODULE_STATUS_EVALUATED)
                continue;
            if (module_evict_or_wait(ctx, state, entry, waiting, false))
                gone[count++] = entry;
        }
    }
    js_free(ctx, gone);
    JS_FreeAtom(ctx, atom);
}

void lk_module_forget_required(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    module_map_delete(ctx, module_require_map(ctx, module_state(ctx)), key);
}

void lk_module_evict_graph(JSContext *ctx, JSValueConst key, bool keeps_module, bool keeps_required, JSValueConst waiting)
{
    module_evict_graph(ctx, key, keeps_module, keeps_required, waiting, true);
}

void lk_module_evict_with_importers(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    if (isBunTest) {
        module_evict_graph(ctx, key, false, false, JS_UNDEFINED, false);
        return;
    }
    module_map_delete(ctx, module_require_map(ctx, module_state(ctx)), key);
    lk_module_evict(ctx, key);
}

static void module_entry_abandon(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    for (int i = 0; i < entry->waiting_count; i++)
        entry->waiting[i]->is_abandoned = true;
    module_evict_or_wait(ctx, state, entry, JS_UNDEFINED, false);
}

void lk_module_abandon(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry **gone = js_malloc(ctx, sizeof(*gone) * (state->entry_count + 1));
    int count = 0;
    struct list_head *el, *next;
    if (atom != JS_ATOM_NULL && gone) {
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->key == atom && entry->status == MODULE_FETCHING && !entry->has_arrived) {
                module_entry_abandon(ctx, state, entry);
                gone[count++] = entry;
            }
        }
    }
    for (int i = 0; i < count; i++) {
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (module_entry_imports(entry, gone[i]) && !module_entry_is_evaluated(entry)) {
                module_entry_abandon(ctx, state, entry);
                gone[count++] = entry;
            }
        }
    }
    js_free(ctx, gone);
    JS_FreeAtom(ctx, atom);
}

bool lk_module_is_in_package(const LkStringView *path)
{
    return module_contains(path, MODULE_PACKAGES);
}

static bool module_atom_is_in_package(JSContext *ctx, JSAtom key)
{
    JSValue name = JS_AtomToString(ctx, key);
    LkStringView view;
    bool is_in_package = lk_view(ctx, name, &view) && lk_module_is_in_package(&view);
    JS_FreeValue(ctx, name);
    return is_in_package;
}

/// What Vitest externalizes, so that `vi.resetModules()` keeps it: what lies in a package, apart from an ES module that
/// Node would read as CommonJS. That one Vitest inlines, and it is loaded again like a module of the project.
static bool module_is_externalized(JSContext *ctx, const ModuleEntry *entry)
{
    if (!module_atom_is_in_package(ctx, entry->key))
        return false;
    if (!entry->definition || entry->definition->init_func)
        return true;
    JSValue name = JS_AtomToString(ctx, entry->key);
    LkStringView view;
    if (!lk_view(ctx, name, &view)) {
        JS_FreeValue(ctx, name);
        return true;
    }
    int64_t query = module_index_of(&view, '?');
    if (query >= 0) {
        JSValue path = module_substring(ctx, name, 0, query);
        JS_FreeValue(ctx, name);
        name = path;
    }
    BunString path = lk_to_bun(ctx, name);
    bool is_esm_to_node = Bun__isESModuleByExtensionOrPackageType(ctx, &path);
    module_string_free(&path);
    JS_FreeValue(ctx, name);
    return is_esm_to_node;
}

void lk_module_evict_all(JSContext *ctx, bool keeps_packages)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    state->must_restore_loaded = true;
    module_cache_did_unload_all(JS_GetRuntime(ctx));
    struct list_head *el, *next;
    list_for_each_safe(el, next, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (!keeps_packages || !module_is_externalized(ctx, entry))
            module_entry_evict(ctx, state, entry);
    }
    JSMapState *map = JS_GetOpaque(module_require_map(ctx, state), JS_CLASS_MAP);
    if (!map)
        return;
    list_for_each_safe(el, next, &map->records) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        LkStringView view;
        if (!keeps_packages || !lk_view(ctx, WriteBarrier_get(&record->key), &view) || !lk_module_is_in_package(&view))
            map_delete_record(ctx->rt, map, record);
    }
}

/// `require.cache` as the preloads left it, as a Map of its own, so that no code of the program runs while it is made.
/// Undefined if it cannot be made.
static void module_keep_required(JSContext *ctx, ModuleState *state)
{
    lk_field_clear(JS_GetRuntime(ctx), &state->values[MODULE_REQUIRED_BY_PRELOADS]);
    JSMapState *map = JS_GetOpaque(module_require_map(ctx, state), JS_CLASS_MAP);
    JSValue kept = map ? js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, 0) : JS_EXCEPTION;
    bool succeeded = !JS_IsException(kept);
    if (succeeded) {
        struct list_head *el;
        list_for_each(el, &map->records) {
            const JSMapRecord *record = list_entry(el, JSMapRecord, link);
            if (succeeded && !record->empty)
                succeeded = module_map_set(ctx, kept, WriteBarrier_get(&record->key), WriteBarrier_get(&record->value));
        }
    }
    if (succeeded) {
        module_value_set(ctx, state, MODULE_REQUIRED_BY_PRELOADS, kept);
        return;
    }
    JS_FreeValue(ctx, kept);
    JS_FreeValue(ctx, JS_GetException(ctx));
}

void lk_module_keep_loaded(JSContext *ctx)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    struct list_head *el;
    list_for_each(el, &state->entries)
        list_entry(el, ModuleEntry, link)->is_of_preload = true;
    state->must_restore_loaded = false;
    module_keep_required(ctx, state);
}

JSValue lk_module_leave(JSContext *ctx, JSValueConst key, bool comes_back)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSValueConst map = module_require_map(ctx, state);
    JSValue required = module_map_has(ctx, map, key) ? module_map_get(ctx, map, key) : JS_UNDEFINED;
    module_map_delete(ctx, map, key);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    struct list_head *el;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (entry->key == atom)
            entry->is_aside = comes_back;
    }
    JS_FreeAtom(ctx, atom);
    lk_module_evict(ctx, key);
    return required;
}

bool lk_module_is_of_preload(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    const ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_of_key(module_state(ctx), atom);
    JS_FreeAtom(ctx, atom);
    return entry && entry->is_of_preload;
}

bool lk_module_is_loading(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    bool is_loading = false;
    struct list_head *el;
    list_for_each(el, &state->entries) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        is_loading = is_loading || (entry->key == atom && module_entry_is_loading(state, entry));
    }
    JS_FreeAtom(ctx, atom);
    return is_loading;
}

JSModuleDef *lk_module_linked(JSContext *ctx, JSValueConst key, bool *is_stale)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    state->keeps_old = true;
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *found = NULL;
    int count = 0;
    for (ModuleEntry *entry = state->table[atom & (state->table_size - 1)]; entry; entry = entry->hash_next) {
        if (entry->key == atom) {
            found = entry;
            count++;
        }
    }
    JS_FreeAtom(ctx, atom);
    if (count == 1 && found->is_source && found->has_source)
        count = 0;
    JSModuleDef *definition = count == 1 && found->definition && found->definition->status >= JS_MODULE_STATUS_LINKED
            && !module_is_ahead_of_factory(found->definition)
        ? found->definition
        : NULL;
    *is_stale = count && !definition;
    return definition;
}

bool lk_module_has_to_run(JSModuleDef *definition)
{
    if (definition->status != JS_MODULE_STATUS_LINKED || definition->init_func)
        return false;
    for (int i = 0; i < definition->req_module_entries_count; i++)
        if (definition->req_module_entries[i].module->status == JS_MODULE_STATUS_EVALUATING)
            return false;
    return true;
}

/// The variable behind an export, also behind one that is exported again, with the module that holds it. False with an
/// exception, or without one if the module has none by that name, or one that reads from a mock.
static bool module_export_variable(JSContext *ctx, JSModuleDef *definition, JSAtom name, JSBinding *variable, JSModuleDef **holder, int *index)
{
    JSExportEntry *exported;
    if (js_resolve_export(ctx, holder, &exported, definition, name) != JS_RESOLVE_RES_FOUND)
        return false;
    *index = exported - (*holder)->export_entries;
    *variable = js_export_binding_at(*holder, *index);
    return !js_binding_is_none(*variable) && !js_binding_is_live(*variable);
}

JSValue lk_module_unread_export(JSContext *ctx, JSModuleDef *definition, JSAtom name)
{
    JSModuleDef *holder;
    int index;
    JSBinding variable;
    bool is_there = module_export_variable(ctx, definition, name, &variable, &holder, &index);
    if (!is_there || !JS_IsUninitialized(js_binding_get(variable)))
        return JS_UNDEFINED;
    ModuleEntry *entry = module_entry_of_definition(module_state(ctx), holder);
    return entry && entry->is_lazy ? js_dup(WriteBarrier_get(&holder->private_value)) : JS_UNDEFINED;
}

bool lk_module_read_export(JSContext *ctx, JSModuleDef *definition, JSAtom name, JSValue *value)
{
    JSModuleDef *holder;
    int index;
    JSBinding variable;
    bool is_there = module_export_variable(ctx, definition, name, &variable, &holder, &index);
    if (!is_there)
        return false;
    if (JS_IsUninitialized(js_binding_get(variable))) {
        ModuleEntry *entry = module_entry_of_definition(module_state(ctx), holder);
        if (entry && entry->is_lazy && module_fill_export(ctx, entry, index) < 0)
            return false;
    }
    *value = js_dup(js_binding_get(variable));
    return true;
}

JSValue lk_module_commonjs_object(JSContext *ctx, JSValueConst key, JSValueConst exports)
{
    ctx = module_file_ctx(ctx);
    return module_object_for_key(ctx, key, js_dup(exports), true, JS_UNDEFINED);
}

void lk_module_note_failed_factory(JSContext *ctx)
{
    module_state(module_file_ctx(ctx))->has_failed_factory = true;
}

void lk_module_count_factory(JSContext *ctx, int change)
{
    ctx = module_file_ctx(ctx);
    module_state(ctx)->factories += change;
}

static void module_entry_bring_back(JSContext *ctx, ModuleState *state, ModuleEntry *entry)
{
    ModuleEntry *successor;
    while ((successor = module_entry_find(state, entry->key, entry->type)))
        module_entry_evict(ctx, state, successor);
    list_del(&entry->link);
    entry->is_evicted = entry->is_aside = false;
    module_entry_index(state, entry);
}

static void module_let_go_of_dependents(JSContext *ctx, ModuleState *state);

void lk_module_restore(JSContext *ctx, JSModuleDef *definition)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    ModuleEntry *entry = module_entry_of_definition(state, definition);
    if (!entry || !entry->is_evicted)
        return;
    module_entry_bring_back(ctx, state, entry);
    module_let_go_of_dependents(ctx, state);
}

/// Whether a module is linked to one that is gone and that the preloads did not load.
static bool module_entry_imports_evicted(const ModuleEntry *entry)
{
    if (!entry->definition)
        return false;
    for (int i = 0; i < entry->definition->req_module_entries_count; i++) {
        const ModuleEntry *dependency = entry->dependencies[i];
        if (dependency && dependency->is_evicted && !dependency->is_of_preload && !dependency->is_aside)
            return true;
    }
    return false;
}

bool lk_module_rejoin(JSContext *ctx, JSValueConst key, JSModuleDef *definition, JSValueConst required)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    const ModuleEntry *entry = definition ? module_entry_of_definition(state, definition) : NULL;
    if (entry && module_entry_imports_evicted(entry))
        return false;
    if (definition)
        lk_module_restore(ctx, definition);
    if (!JS_IsUndefined(required))
        module_map_set(ctx, module_require_map(ctx, state), key, required);
    return true;
}

void lk_module_begin_test_file(JSContext *ctx)
{
    module_state(module_file_ctx(ctx))->test_file++;
}

uint32_t lk_module_test_file(JSContext *ctx)
{
    return module_state(module_file_ctx(ctx))->test_file;
}

/// The test file that loaded what is under a key, 0 for a preload and for nothing. Who loaded it first counts, where the
/// ES module and the module of `require.cache` differ.
static uint32_t module_test_file_of(JSContext *ctx, ModuleState *state, JSAtom key)
{
    const ModuleEntry *entry = module_entry_of_key(state, key);
    JSValue name = JS_AtomToString(ctx, key);
    JSValueConst map = module_require_map(ctx, state);
    JSValue required = !JS_IsException(name) && module_map_has(ctx, map, name) ? module_map_get(ctx, map, name) : JS_UNDEFINED;
    LkInstance *instance = module_instance(ctx, required);
    uint32_t test_file = entry ? entry->test_file : 0;
    if (instance && (!entry || module_native(instance)->test_file < test_file))
        test_file = module_native(instance)->test_file;
    JS_FreeValue(ctx, required);
    JS_FreeValue(ctx, name);
    return test_file;
}

uint32_t lk_module_loaded_by(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    uint32_t test_file = atom == JS_ATOM_NULL ? 0 : module_test_file_of(ctx, module_state(ctx), atom);
    JS_FreeAtom(ctx, atom);
    return test_file;
}

static bool module_entry_imports_key(const ModuleEntry *entry, JSAtom key)
{
    if (!entry->definition || !entry->dependencies)
        return false;
    for (int i = 0; i < entry->definition->req_module_entries_count; i++)
        if (entry->dependencies[i] && entry->dependencies[i]->key == key)
            return true;
    return false;
}

bool lk_module_has_unevaluated_importer(JSContext *ctx, JSValueConst key, JSValueConst caller)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom imported = JS_ValueToAtom(ctx, key);
    JSAtom running = JS_IsString(caller) ? JS_ValueToAtom(ctx, caller) : JS_ATOM_NULL;
    bool found = false;
    struct list_head *el;
    list_for_each(el, &state->entries) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (found || entry->key == running || !entry->definition || module_is_synthetic(entry->definition) || entry->definition->status < JS_MODULE_STATUS_LINKED
            || entry->definition->status > JS_MODULE_STATUS_EVALUATING || !module_entry_imports_key(entry, imported))
            continue;
        const char *name = JS_AtomToCString(ctx, entry->key);
        found = name && !strstr(name, "/node_modules/");
        JS_FreeCString(ctx, name);
    }
    JS_FreeAtom(ctx, running);
    JS_FreeAtom(ctx, imported);
    return found;
}

/// Marks what has yet to run and imports the module `key`, itself or through others, with `walk`. True if one of them is
/// marked with `other`, which is `walk` itself if there is no other.
static bool module_mark_unfinished_importers(ModuleState *state, JSAtom key, uint32_t walk, uint32_t other)
{
    for (bool goes_on = true; goes_on;) {
        goes_on = false;
        struct list_head *el;
        list_for_each(el, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            const JSModuleDef *definition = entry->definition;
            if (entry->walk == walk || !definition || module_is_synthetic(definition) || !entry->dependencies || definition->status >= JS_MODULE_STATUS_EVALUATED)
                continue;
            bool imports = false;
            for (int i = 0; i < definition->req_module_entries_count && !imports; i++)
                imports = entry->dependencies[i] && (entry->dependencies[i]->key == key || entry->dependencies[i]->walk == walk);
            if (!imports)
                continue;
            if (entry->walk == other)
                return true;
            entry->walk = walk;
            goes_on = true;
        }
    }
    return false;
}

bool lk_module_have_unfinished_importer(JSContext *ctx, JSValueConst one, JSValueConst other)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom keys[] = { JS_ValueToAtom(ctx, one), JS_ValueToAtom(ctx, other) };
    uint32_t walk = ++state->walks;
    module_mark_unfinished_importers(state, keys[0], walk, walk);
    bool found = module_mark_unfinished_importers(state, keys[1], ++state->walks, walk);
    JS_FreeAtom(ctx, keys[0]);
    JS_FreeAtom(ctx, keys[1]);
    return found;
}

typedef struct ModuleKeys {
    JSAtom *atoms;
    int count;
    int size;
} ModuleKeys;

static bool module_keys_add(JSContext *ctx, ModuleKeys *keys, JSAtom key)
{
    for (int i = 0; i < keys->count; i++)
        if (keys->atoms[i] == key)
            return true;
    if (js_resize_array(ctx, (void **)&keys->atoms, sizeof(*keys->atoms), &keys->size, keys->count + 1))
        return false;
    keys->atoms[keys->count++] = JS_DupAtom(ctx, key);
    return true;
}

/// Whether the CommonJS module `requirer` has required `required`: `children` lists it, or it was the first to require
/// it, which is all that says so for an ES module.
static bool module_has_required(JSContext *ctx, JSValueConst requirer, JSValueConst required)
{
    LkInstance *parent = module_instance(ctx, requirer);
    LkInstance *child = module_instance(ctx, required);
    if (!parent || !child)
        return false;
    if (JS_IsObject(WriteBarrier_get(lk_slot(child, MODULE_SLOT_PARENT)))) {
        JSValue first = js_weakref_deref(ctx, WriteBarrier_get(lk_slot(child, MODULE_SLOT_PARENT)), 0, NULL);
        bool is_first = JS_IsSameValue(ctx, first, requirer);
        JS_FreeValue(ctx, first);
        if (is_first)
            return true;
    }
    JSValue *children;
    uint32_t count;
    if (!JS_IsObject(WriteBarrier_get(lk_slot(parent, MODULE_SLOT_CHILDREN))) || !js_get_fast_array(ctx, WriteBarrier_get(lk_slot(parent, MODULE_SLOT_CHILDREN)), &children, &count))
        return false;
    for (uint32_t i = 0; i < count; i++)
        if (JS_IsSameValue(ctx, children[i], required))
            return true;
    return false;
}

/// Whether `entry` is linked to the exports of `key`. A mock replaces those, not the module source of a file that has
/// been loaded, so an importer of the source alone stays as it is.
static bool module_entry_imports_exports_of(const ModuleEntry *entry, JSAtom key)
{
    if (!entry->definition || !entry->dependencies)
        return false;
    for (int i = 0; i < entry->definition->req_module_entries_count; i++) {
        const ModuleEntry *dependency = entry->dependencies[i];
        if (dependency && dependency->key == key && !(dependency->is_source && dependency->has_source))
            return true;
    }
    return false;
}

/// Adds the keys of the modules that import or require the one under `imported` and that a test file has loaded. With
/// `stays` those of the running test file are left out.
static bool module_add_importers(JSContext *ctx, ModuleState *state, ModuleKeys *keys, JSAtom imported, bool stays)
{
    ModuleKeys found = { 0 };
    bool succeeded = true;
    struct list_head *el;
    list_for_each(el, &state->entries) {
        const ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (succeeded && module_entry_imports_exports_of(entry, imported))
            succeeded = module_keys_add(ctx, &found, entry->key);
    }
    JSValue name = JS_AtomToString(ctx, imported);
    JSValueConst map = module_require_map(ctx, state);
    JSValue required = !JS_IsException(name) && module_map_has(ctx, map, name) ? module_map_get(ctx, map, name) : JS_UNDEFINED;
    JSMapState *records = JS_IsObject(required) ? JS_GetOpaque(map, JS_CLASS_MAP) : NULL;
    if (records) {
        list_for_each(el, &records->records) {
            const JSMapRecord *record = list_entry(el, JSMapRecord, link);
            if (!succeeded || record->empty || !module_has_required(ctx, WriteBarrier_get(&record->value), required))
                continue;
            JSAtom requirer = JS_ValueToAtom(ctx, WriteBarrier_get(&record->key));
            succeeded = requirer != JS_ATOM_NULL && module_keys_add(ctx, &found, requirer);
            JS_FreeAtom(ctx, requirer);
        }
    }
    JS_FreeValue(ctx, required);
    JS_FreeValue(ctx, name);
    for (int i = 0; i < found.count; i++) {
        uint32_t test_file = found.atoms[i] == imported ? 0 : module_test_file_of(ctx, state, found.atoms[i]);
        if (succeeded && test_file && !(stays && test_file == state->test_file))
            succeeded = module_keys_add(ctx, keys, found.atoms[i]);
        JS_FreeAtom(ctx, found.atoms[i]);
    }
    js_free(ctx, found.atoms);
    return succeeded;
}

void lk_module_evict_importers(JSContext *ctx, JSValueConst key, bool keeps_module, JSValueConst waiting)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleKeys gone = { 0 };
    bool succeeded = atom != JS_ATOM_NULL && module_keys_add(ctx, &gone, atom);
    if (succeeded && !keeps_module && !module_test_file_of(ctx, state, atom))
        state->must_restore_loaded = true;
    for (int i = 0; succeeded && i < gone.count; i++)
        succeeded = module_add_importers(ctx, state, &gone, gone.atoms[i], keeps_module && !i);
    for (int i = keeps_module; succeeded && i < gone.count; i++) {
        bool has_entry = false;
        struct list_head *el, *next;
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->key != gone.atoms[i])
                continue;
            if (entry->is_source && entry->has_source)
                continue;
            has_entry = true;
            module_evict_or_wait(ctx, state, entry, i ? waiting : JS_UNDEFINED, false);
        }
        if (!has_entry) {
            JSValue name = JS_AtomToString(ctx, gone.atoms[i]);
            if (!JS_IsException(name))
                module_map_delete(ctx, module_require_map(ctx, state), name);
            JS_FreeValue(ctx, name);
        }
    }
    for (int i = 0; i < gone.count; i++)
        JS_FreeAtom(ctx, gone.atoms[i]);
    js_free(ctx, gone.atoms);
    JS_FreeAtom(ctx, atom);
}

/// Whether `value` is what the preloads left in `require.cache` under `name`.
static bool module_is_required_by_preloads(JSContext *ctx, ModuleState *state, JSValueConst name, JSValueConst value)
{
    JSValueConst kept = WriteBarrier_get(&state->values[MODULE_REQUIRED_BY_PRELOADS]);
    if (!JS_IsObject(kept) || !module_map_has(ctx, kept, name))
        return false;
    JSValue preloaded = module_map_get(ctx, kept, name);
    bool is_same = JS_IsSameValue(ctx, preloaded, value);
    JS_FreeValue(ctx, preloaded);
    return is_same;
}

static void module_mark_replaced(JSContext *ctx, JSValueConst module)
{
    LkInstance *instance = module_instance(ctx, module);
    if (!instance)
        return;
    module_native(instance)->is_replaced = true;
    if (!JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PARENT))))
        return;
    JSValue parent = js_weakref_deref(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PARENT)), 0, NULL);
    LkInstance *requirer = module_instance(ctx, parent);
    if (requirer)
        module_native(requirer)->has_required_replaced = true;
    JS_FreeValue(ctx, parent);
}

/// Lets go of what `name` stands for in favour of what the preloads loaded: the module of `require.cache`, unless it is
/// theirs, and the ES modules that are not theirs. The caller holds `name`.
static void module_let_go(JSContext *ctx, ModuleState *state, JSValueConst name)
{
    JSValueConst map = module_require_map(ctx, state);
    if (module_map_has(ctx, map, name)) {
        JSValue current = module_map_get(ctx, map, name);
        if (!module_is_required_by_preloads(ctx, state, name, current)) {
            module_mark_replaced(ctx, current);
            module_map_delete(ctx, map, name);
        }
        JS_FreeValue(ctx, current);
    }
    JSAtom key = JS_ValueToAtom(ctx, name);
    if (key == JS_ATOM_NULL)
        return;
    ModuleEntry *entry = state->table[key & (state->table_size - 1)];
    while (entry) {
        if (entry->key == key && !entry->is_of_preload) {
            module_entry_evict(ctx, state, entry);
            entry = state->table[key & (state->table_size - 1)];
        } else {
            entry = entry->hash_next;
        }
    }
    JS_FreeAtom(ctx, key);
}

/// Reads no property, so that no code of the program runs.
static bool module_has_required_replaced(JSContext *ctx, JSValueConst module)
{
    LkInstance *instance = module_instance(ctx, module);
    if (!instance)
        return false;
    if (module_native(instance)->has_required_replaced)
        return true;
    JSValue *children;
    uint32_t count;
    if (!JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_CHILDREN))) || !js_get_fast_array(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_CHILDREN)), &children, &count))
        return false;
    for (uint32_t i = 0; i < count; i++) {
        LkInstance *child = module_instance(ctx, children[i]);
        if (child && module_native(child)->is_replaced)
            return true;
    }
    return false;
}

static void module_bring_back_preloaded(JSContext *ctx, ModuleState *state)
{
    struct list_head *el, *next;
    list_for_each_safe(el, next, &state->evicted) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (!entry->is_of_preload)
            continue;
        const ModuleEntry *current = module_entry_find(state, entry->key, entry->type);
        if (current && current->is_of_preload)
            continue;
        JSValue name = JS_AtomToString(ctx, entry->key);
        if (!JS_IsException(name))
            module_let_go(ctx, state, name);
        JS_FreeValue(ctx, name);
        module_entry_bring_back(ctx, state, entry);
    }
}

static void module_require_preloaded(JSContext *ctx, ModuleState *state)
{
    JSValueConst kept = WriteBarrier_get(&state->values[MODULE_REQUIRED_BY_PRELOADS]);
    JSMapState *preloaded = JS_IsObject(kept) ? JS_GetOpaque(kept, JS_CLASS_MAP) : NULL;
    if (!preloaded)
        return;
    struct list_head *el;
    list_for_each(el, &preloaded->records) {
        const JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (record->empty)
            continue;
        JSValueConst map = module_require_map(ctx, state);
        if (module_map_has(ctx, map, WriteBarrier_get(&record->key))) {
            JSValue current = module_map_get(ctx, map, WriteBarrier_get(&record->key));
            bool is_same = JS_IsSameValue(ctx, current, WriteBarrier_get(&record->value));
            JS_FreeValue(ctx, current);
            if (is_same)
                continue;
        }
        module_let_go(ctx, state, WriteBarrier_get(&record->key));
        module_map_set(ctx, map, WriteBarrier_get(&record->key), WriteBarrier_get(&record->value));
    }
}

/// Lets go of what is built on a module that is gone, until nothing changes.
static void module_let_go_of_dependents(JSContext *ctx, ModuleState *state)
{
    bool has_changed = true;
    while (has_changed) {
        has_changed = false;
        struct list_head *el, *next;
        list_for_each_safe(el, next, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            if (entry->is_of_preload || !module_entry_imports_evicted(entry))
                continue;
            has_changed = true;
            JSValue name = JS_AtomToString(ctx, entry->key);
            module_entry_evict(ctx, state, entry);
            if (!JS_IsException(name))
                module_let_go(ctx, state, name);
            JS_FreeValue(ctx, name);
            if (next != &state->entries && list_entry(next, ModuleEntry, link)->is_evicted)
                break;
        }
        JSMapState *map = JS_GetOpaque(module_require_map(ctx, state), JS_CLASS_MAP);
        if (!map || !JS_IsObject(WriteBarrier_get(&state->values[MODULE_REQUIRED_BY_PRELOADS])))
            continue;
        list_for_each_safe(el, next, &map->records) {
            const JSMapRecord *record = list_entry(el, JSMapRecord, link);
            if (record->empty || module_is_required_by_preloads(ctx, state, WriteBarrier_get(&record->key), WriteBarrier_get(&record->value)) || !module_has_required_replaced(ctx, WriteBarrier_get(&record->value)))
                continue;
            has_changed = true;
            JSValue name = js_dup(WriteBarrier_get(&record->key));
            module_let_go(ctx, state, name);
            JS_FreeValue(ctx, name);
        }
    }
}

void lk_module_restore_loaded(JSContext *ctx)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    if (!state->must_restore_loaded)
        return;
    state->must_restore_loaded = false;
    module_bring_back_preloaded(ctx, state);
    module_require_preloaded(ctx, state);
    module_let_go_of_dependents(ctx, state);
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static bool module_definition_re_exports(JSContext *ctx, ModuleState *state, const JSModuleDef *definition, JSAtom key, ModuleSeen *seen)
{
    module_seen_add(ctx, seen, definition);
    for (int at = 0; at < seen->count; at++) {
        definition = seen->definitions[at];
        if (module_is_live(definition)) {
            JSValue mock = lk_module_live_mock(ctx, WriteBarrier_get(&definition->module_ns));
            JSValue exports = lk_module_mock_exports(ctx, mock);
            const ModuleEntry *source = JS_IsObject(exports) ? module_entry_of_namespace(state, exports) : NULL;
            JS_FreeValue(ctx, exports);
            JS_FreeValue(ctx, mock);
            if (source)
                module_seen_add(ctx, seen, source->definition);
            continue;
        }
        int stars = definition->star_export_entries_count;
        for (int i = 0; i < stars + definition->export_entries_count; i++) {
            if (i >= stars && definition->export_entries[i - stars].export_type != JS_EXPORT_TYPE_INDIRECT)
                continue;
            int request = i < stars ? definition->star_export_entries[i].req_module_idx : definition->export_entries[i - stars].u.req_module_idx;
            const JSModuleDef *from = definition->req_module_entries[request].module;
            const ModuleEntry *source = from ? module_entry_of_definition(state, from) : NULL;
            if (!source)
                continue;
            if (source->key == key)
                return true;
            module_seen_add(ctx, seen, from);
        }
    }
    return false;
}

bool lk_module_re_exports(JSContext *ctx, JSValueConst namespace, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    const ModuleEntry *entry = module_entry_of_namespace(state, namespace);
    JSAtom atom = entry ? JS_ValueToAtom(ctx, key) : JS_ATOM_NULL;
    ModuleSeen seen = { 0 };
    bool re_exports = atom != JS_ATOM_NULL && module_definition_re_exports(ctx, state, entry->definition, atom, &seen);
    js_free(ctx, seen.definitions);
    JS_FreeAtom(ctx, atom);
    return re_exports;
}

void lk_module_mock_gone(JSContext *ctx, JSValueConst key)
{
    ModuleState *state = module_state(module_file_ctx(ctx));
    JSAtom atom = JS_IsUndefined(key) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
    struct list_head *el;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if ((JS_IsUndefined(key) || entry->key == atom) && entry->awaits_factory)
            entry->mock_is_gone = true;
    }
    JS_FreeAtom(ctx, atom);
}

void lk_module_mock_over_loading(JSContext *ctx, JSValueConst key)
{
    ModuleState *state = module_state(module_file_ctx(ctx));
    JSAtom atom = JS_ValueToAtom(ctx, key);
    struct list_head *el;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (entry->key == atom && !entry->is_mock && !entry->is_of_preload && entry->status != MODULE_NEW && entry->status != MODULE_FAILED
            && !(entry->definition && module_entry_is_evaluated(entry)))
            entry->is_left = state->has_left_mocks = true;
    }
    JS_FreeAtom(ctx, atom);
}

bool lk_module_is_evicted(JSContext *ctx, JSModuleDef *definition)
{
    const ModuleEntry *entry = module_entry_of_definition(module_state(module_file_ctx(ctx)), definition);
    return !entry || entry->is_evicted;
}

bool lk_module_is_mock(JSContext *ctx, JSModuleDef *definition)
{
    return module_is_live(definition);
}

bool lk_module_set_mock(JSContext *ctx, JSModuleDef *definition, JSValueConst mock)
{
    ctx = module_file_ctx(ctx);
    if (!module_add_live_exports(ctx, definition, mock))
        return false;
    lk_module_live_set_mock(ctx, WriteBarrier_get(&definition->module_ns), mock);
    return true;
}

bool lk_module_write_export(JSContext *ctx, JSModuleDef *definition, JSAtom name, JSValue value)
{
    JSModuleDef *holder;
    int index;
    JSBinding variable;
    bool is_there = module_export_variable(ctx, definition, name, &variable, &holder, &index);
    if (is_there)
        js_binding_set(ctx, variable, value);
    else
        JS_FreeValue(ctx, value);
    return is_there;
}

JSValue lk_module_import(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    entry = entry ? module_entry_for_caller(ctx, state, entry, true) : NULL;
    return entry ? module_load_start(ctx, state, entry, true) : JS_EXCEPTION;
}

bool lk_module_provide(JSContext *ctx, JSValueConst key, JSValueConst exports)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *entry = NULL;
    if (atom != JS_ATOM_NULL) {
        module_evict_atom(ctx, state, atom);
        entry = module_entry_get(ctx, state, atom, JS_ATOM_empty_string);
    }
    JS_FreeAtom(ctx, atom);
    module_hold(entry);
    bool succeeded = entry && module_entry_set_object(ctx, entry, exports);
    if (succeeded)
        entry->status = MODULE_READY;
    module_unhold(entry);
    return succeeded;
}

bool lk_module_is_loaded(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return false;
    bool is_loaded = module_entry_of_key(state, atom);
    JS_FreeAtom(ctx, atom);
    if (is_loaded)
        return true;
    return module_map_has(ctx, module_require_map(ctx, state), key);
}

uint32_t lk_module_path_length(JSContext *ctx, JSValueConst key)
{
    ctx = module_file_ctx(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, key);
    const ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_of_key(module_state(ctx), atom);
    JS_FreeAtom(ctx, atom);
    return entry ? entry->path_length : 0;
}

void JSC__JSGlobalObject__deleteModuleRegistryEntry(JSContext *ctx, const EncodedSlice *name)
{
    JSValue key = lk_from_slice(ctx, *name);
    if (!JS_IsException(key))
        lk_module_evict(ctx, key);
    JS_FreeValue(ctx, key);
}

static LkValue module_load_key(JSContext *ctx, JSAtom key)
{
    ModuleState *state = module_state(ctx);
    ModuleEntry *entry = key == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, key, JS_ATOM_empty_string);
    return lk_own(ctx, entry ? module_load_start(ctx, state, entry, false) : JS_EXCEPTION);
}

/// Whoever loads an entry point reports that it failed, not the tracker of rejections.
static LkValue module_entry_point_load(JSContext *ctx, LkValue promise)
{
    if (promise != LK_EMPTY)
        JSC__JSPromise__setHandled(promise);
    lk_drop_async_context_at_event_loop(ctx);
    return promise;
}

LkValue JSC__JSModuleLoader__loadAndEvaluateModule(JSContext *ctx, const BunString *key)
{
    ctx = module_file_ctx(ctx);
    JSValue name = lk_from_bun(ctx, key);
    JSAtom atom = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    LkValue promise = module_load_key(ctx, atom);
    JS_FreeAtom(ctx, atom);
    return module_entry_point_load(ctx, promise);
}

static LkValue module_resolve_and_load(JSContext *ctx, const BunString *specifier, bool wants_namespace)
{
    ctx = module_file_ctx(ctx);
    JSValue name = lk_from_bun(ctx, specifier);
    ModuleState *state = module_state(ctx);
    ModuleEntry *entry = JS_IsException(name) ? NULL : module_entry_resolve(ctx, state, name, JS_UNDEFINED, JS_ATOM_NULL, false);
    JS_FreeValue(ctx, name);
    return lk_own(ctx, entry ? module_load_start(ctx, state, entry, wants_namespace) : JS_EXCEPTION);
}

LkValue JSC__JSModuleLoader__resolveAndLoadAndEvaluateModule(JSContext *ctx, const BunString *specifier)
{
    return module_entry_point_load(ctx, module_resolve_and_load(ctx, specifier, false));
}

LkValue JSModuleLoader__import(JSContext *ctx, const BunString *specifier)
{
    return module_resolve_and_load(ctx, specifier, true);
}

LkValue Bun__loadBuiltinEntryPoint(JSContext *ctx, uint8_t entry_point)
{
    JSValue function = module_builtin_named(ctx, entry_point == 1 ? "internal:bake" : "internal:html");
    JSValue result = JS_IsException(function) ? function : JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
    if (!JS_IsException(function))
        JS_FreeValue(ctx, function);
    if (JS_IsPromise(result)) {
        js_promise_set_handled(ctx, result);
        return lk_own(ctx, result);
    }
    bool is_rejected = JS_IsException(result);
    if (is_rejected)
        result = JS_GetException(ctx);
    JSValue promise = JS_NewSettledPromise(ctx, is_rejected, result);
    JS_FreeValue(ctx, result);
    return lk_own(ctx, promise);
}

static int module_compare_awaiting(const void *a, const void *b)
{
    int64_t first = (*(ModuleEntry *const *)a)->definition->async_evaluation_timestamp;
    int64_t second = (*(ModuleEntry *const *)b)->definition->async_evaluation_timestamp;
    return (first > second) - (first < second);
}

/// 0 if the place is not known.
static int module_line_of_await(JSContext *ctx, JSModuleDef *definition, int *column)
{
    uint32_t position;
    *column = 0;
    if (!definition->body)
        return 0;
    JSCode *bytecode = module_bytecode(definition);
    return js_waiting_position(definition->body, bytecode, &position) ? js_code_position(ctx, bytecode, position, column) : 0;
}

static bool module_entry_is_settled(ModuleEntry *entry)
{
    if (entry->status == MODULE_FAILED || entry->has_import_error)
        return true;
    if (entry->status != MODULE_READY)
        return false;
    return module_is_synthetic(entry->definition) || entry->definition->status == JS_MODULE_STATUS_EVALUATED;
}

/// The modules that wait on an `await` of their own, not on one that they import, in the order they came to it. The caller
/// frees the list.
static ModuleEntry **module_awaiting(JSContext *ctx, ModuleState *state, int *count)
{
    ModuleEntry **awaiting = NULL;
    int size = 0;
    struct list_head *el;
    *count = 0;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        JSModuleDef *definition = entry->definition;
        if (!definition || definition->status != JS_MODULE_STATUS_EVALUATING_ASYNC || !definition->has_tla || definition->pending_async_dependencies)
            continue;
        if (js_resize_array(ctx, (void **)&awaiting, sizeof(*awaiting), &size, *count + 1))
            abort();
        awaiting[(*count)++] = entry;
    }
    if (*count)
        qsort(awaiting, *count, sizeof(*awaiting), module_compare_awaiting);
    return awaiting;
}

void Bun__forEachSuspendedTopLevelAwait(JSContext *ctx, void *context, void (*callback)(void *context, const BunString *url, int32_t line, int32_t column))
{
    ctx = module_file_ctx(ctx);
    int count;
    ModuleEntry **awaiting = module_awaiting(ctx, module_state(ctx), &count);
    for (int i = 0; i < count; i++) {
        BunString url = module_string_of_atom(ctx, awaiting[i]->key);
        int32_t column;
        int32_t line = module_line_of_await(ctx, awaiting[i]->definition, &column);
        if (line > 0)
            lk_error_remap_position(ctx, &url, &line, &column);
        callback(context, &url, line, column);
        module_string_free(&url);
    }
    js_free(ctx, awaiting);
}

static int module_compare_keys(const void *a, const void *b, void *opaque)
{
    JSContext *ctx = opaque;
    JSValue first = JS_AtomToString(ctx, (*(ModuleEntry *const *)a)->key);
    JSValue second = JS_AtomToString(ctx, (*(ModuleEntry *const *)b)->key);
    int order = JS_IsString(first) && JS_IsString(second) ? js_string_compare(JS_VALUE_GET_STRING(first), JS_VALUE_GET_STRING(second)) : 0;
    JS_FreeValue(ctx, first);
    JS_FreeValue(ctx, second);
    return order;
}

/// The modules whose source never came. The caller frees the list.
static ModuleEntry **module_fetching(JSContext *ctx, ModuleState *state, int *count)
{
    ModuleEntry **fetching = NULL;
    int size = 0;
    struct list_head *el;
    *count = 0;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (entry->status != MODULE_FETCHING || entry->has_arrived)
            continue;
        if (js_resize_array(ctx, (void **)&fetching, sizeof(*fetching), &size, *count + 1))
            abort();
        fetching[(*count)++] = entry;
    }
    if (*count)
        rqsort(fetching, *count, sizeof(*fetching), module_compare_keys, ctx);
    return fetching;
}

static JSValue module_add_notes(JSContext *ctx, JSValue notes, ModuleEntry **entries, int count, const char *text)
{
    for (int i = 0; i < count; i++) {
        JSValue key = JS_AtomToString(ctx, entries[i]->key);
        JSValue quoted = JS_IsException(key) ? JS_EXCEPTION : JS_JSONStringify(ctx, key, JS_UNDEFINED, JS_UNDEFINED);
        JS_FreeValue(ctx, key);
        notes = JS_ConcatString(ctx, notes, JS_ConcatString(ctx, JS_NewString(ctx, text), quoted));
    }
    return notes;
}

/// Evicts every module that has not finished loading, so that the next importer loads it again, and gives up the loads
/// that wait for it. Returns lines that begin with "\nnote: " and name the modules that the others were stuck on.
BunString Bun__evictUnfinishedModules(JSContext *ctx)
{
    ctx = module_file_ctx(ctx);
    enum { MOST_NOTES = 5 };
    ModuleState *state = module_state(ctx);
    int awaiting_count, fetching_count;
    ModuleEntry **awaiting = module_awaiting(ctx, state, &awaiting_count);
    ModuleEntry **fetching = module_fetching(ctx, state, &fetching_count);
    int first = min_int(awaiting_count, MOST_NOTES);
    int second = min_int(fetching_count, MOST_NOTES - first);
    JSValue notes = module_add_notes(ctx, JS_NewString(ctx, ""), awaiting, first, "\nnote: unsettled top-level await in ");
    notes = module_add_notes(ctx, notes, fetching, second, "\nnote: an onLoad() plugin or a mock.module() factory never settled for ");
    int left = awaiting_count + fetching_count - first - second;
    if (left) {
        char more[48];
        snprintf(more, sizeof(more), "\nnote: and %d more", left);
        notes = JS_ConcatString(ctx, notes, JS_NewString(ctx, more));
    }
    js_free(ctx, awaiting);
    js_free(ctx, fetching);
    struct list_head *el, *next;
    list_for_each_safe(el, next, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (module_entry_is_settled(entry))
            continue;
        for (int i = 0; i < entry->waiting_count; i++)
            entry->waiting[i]->is_abandoned = true;
        module_entry_evict(ctx, state, entry);
    }
    lk_module_mock_evict_loaded(ctx);
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    if (JS_IsException(notes))
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    BunString result = lk_to_bun(ctx, notes);
    JS_FreeValue(ctx, notes);
    return result;
}

static JSValueConst module_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? lk_decode(frame->argv[index]) : JS_UNDEFINED;
}

static LkValue module_returned(JSContext *ctx, JSValue value)
{
    return lk_own(ctx, value);
}

static bool module_text_is_builtin(JSContext *ctx, JSValueConst text, const char *prefix)
{
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, text);
    if (!name)
        return false;
    DynBuf buffer;
    js_dbuf_init(ctx, &buffer);
    dbuf_putstr(&buffer, prefix);
    dbuf_put(&buffer, (const uint8_t *)name, length);
    bool is_builtin = !dbuf_error(&buffer) && ModuleLoader__isBuiltin((const char *)buffer.buf, buffer.size);
    dbuf_free(&buffer);
    JS_FreeCString(ctx, name);
    return is_builtin;
}

static JSValue module_resolve_virtual(JSContext *ctx, JSValueConst specifier, JSValueConst from)
{
    if (!JS_IsString(specifier))
        return JS_UNDEFINED;
    BunString request = lk_to_bun(ctx, specifier);
    BunString importer = lk_to_bun(ctx, from);
    BunString key = { 0 };
    bool succeeded = !JS_HasException(ctx);
    if (succeeded)
        key = Bun__resolveVirtualModule(ctx, &request, &importer);
    module_string_free(&request);
    module_string_free(&importer);
    if (!succeeded)
        return JS_EXCEPTION;
    return key.tag == LK_BUN_STRING_DEAD ? JS_UNDEFINED : module_string_take(ctx, &key);
}

static JSValue module_resolved_or_thrown(JSContext *ctx, LkValue result)
{
    if (JS_HasException(ctx) || result == LK_EMPTY)
        return JS_EXCEPTION;
    JSValue value = lk_dup(result);
    return JS_IsString(value) ? value : JS_Throw(ctx, value);
}

static JSValue module_call_resolve_filename(JSContext *ctx, ModuleState *state, JSValueConst specifier, JSValueConst parent, JSValueConst options, bool is_for_require)
{
    JSValueConst override = WriteBarrier_get(&module_settings(ctx)[MODULE_RESOLVE_FILENAME]);
    if (!JS_IsFunction(ctx, override))
        return JS_ThrowTypeError(ctx, "Module._resolveFilename is not a function");
    JSValue constructor = module_builtin_named(ctx, "node:module");
    if (JS_IsException(constructor))
        return constructor;
    JSValueConst arguments[] = { specifier, parent, JS_FALSE, options };
    JSValue result = JS_Call(ctx, override, constructor, 4, arguments);
    JS_FreeValue(ctx, constructor);
    if (JS_IsException(result) || !is_for_require)
        return result;
    JSValue text = JS_ToStringFree(ctx, result);
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, text, &view)) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    if (module_index_of(&view, 0) >= 0) {
        JSValue thrown = module_throw_invalid_value(ctx, "The argument 'path' must be a string, Uint8Array, or URL without null bytes.", text);
        JS_FreeValue(ctx, text);
        return thrown;
    }
    if (!module_has_prefix(&view, "node:") && module_text_is_builtin(ctx, text, "node:"))
        return JS_ConcatString(ctx, JS_NewString(ctx, "node:"), text);
    return text;
}

/// The list that Rust gets counts against the limit that `BUN_FEATURE_FLAG_SYNTHETIC_MEMORY_LIMIT` sets, as a string does.
static JSValue module_resolve_with_paths(JSContext *ctx, JSValueConst specifier, JSValueConst from, JSValueConst paths, bool is_user_resolve)
{
    if (!JS_IsArray(paths))
        return module_throw_invalid_value(ctx, "The property 'options.paths' is invalid.", paths);
    if (!JS_IsString(specifier))
        return module_throw_invalid_type(ctx, "request", specifier);
    BunString *folders = NULL;
    int count = 0;
    int size = 0;
    bool succeeded = true;
    int64_t length = 0;
    for (int64_t i = 0; succeeded && JS_GetLength(ctx, paths, &length) >= 0 && i < length; i++) {
        JSValue path = JS_GetPropertyInt64(ctx, paths, i);
        succeeded = JS_IsString(path);
        if (!succeeded && !JS_IsException(path)) {
            char name[40];
            snprintf(name, sizeof(name), "paths[%lld]", (long long)i);
            module_throw_invalid_type(ctx, name, path);
        }
        if (succeeded && (size_t)(count + 1) * sizeof(*folders) > __atomic_load_n(&Bun__stringSyntheticAllocationLimit, __ATOMIC_RELAXED)) {
            JS_ThrowRangeError(ctx, "Out of memory");
            succeeded = false;
        }
        if (succeeded && js_resize_array(ctx, (void **)&folders, sizeof(*folders), &size, count + 1))
            succeeded = false;
        if (succeeded)
            folders[count++] = lk_to_bun(ctx, path);
        JS_FreeValue(ctx, path);
    }
    succeeded = succeeded && !JS_HasException(ctx);
    JSValue result = JS_EXCEPTION;
    if (succeeded)
        result = module_resolved_or_thrown(ctx, Bun__resolveSyncWithPaths(ctx, lk_peek(specifier), lk_peek(from), false, is_user_resolve, folders, count));
    for (int i = 0; i < count; i++)
        module_string_free(&folders[i]);
    js_free(ctx, folders);
    return result;
}

static JSValue module_resolve_for_require(JSContext *ctx, ModuleState *state, JSValueConst specifier, JSValueConst from, bool is_esm, bool is_user_resolve, JSValueConst paths, JSValueConst parent, JSValueConst options)
{
    JSValue virtual_key = module_resolve_virtual(ctx, specifier, from);
    if (!JS_IsUndefined(virtual_key))
        return virtual_key;
    if (!is_esm && !JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_RESOLVE_FILENAME])))
        return module_call_resolve_filename(ctx, state, specifier, parent, options, !is_user_resolve);
    if (!is_esm && !JS_IsUndefined(paths) && !JS_IsNull(paths) && !(JS_IsString(specifier) && module_text_is_builtin(ctx, specifier, "")))
        return module_resolve_with_paths(ctx, specifier, from, paths, is_user_resolve);
    if (!JS_IsString(specifier))
        return module_throw_invalid_type(ctx, is_user_resolve ? "request" : "id", specifier);
    return module_resolved_or_thrown(ctx, Bun__resolveSync(ctx, lk_peek(specifier), lk_peek(from), is_esm, is_user_resolve));
}

static bool module_list_child(JSContext *ctx, JSValueConst parent, JSValueConst child)
{
    LkInstance *requirer = module_instance(ctx, parent);
    LkInstance *listed = module_instance(ctx, child);
    if (!requirer || !listed)
        return true;
    JSValue children = js_dup(WriteBarrier_get(lk_slot(requirer, MODULE_SLOT_CHILDREN)));
    if (JS_IsUninitialized(children)) {
        children = JS_NewArray(ctx);
        if (JS_IsException(children))
            return false;
        module_slot_set(ctx, requirer, MODULE_SLOT_CHILDREN, js_dup(children));
    }
    JSValue *items;
    uint32_t count;
    bool succeeded;
    if (!module_native(requirer)->are_children_exposed && js_get_fast_array(ctx, children, &items, &count)) {
        bool is_listed = false;
        for (uint32_t i = count; module_native(listed)->was_added_as_child && !is_listed && i-- > 0;)
            is_listed = JS_VALUE_GET_PTR(items[i]) == JS_VALUE_GET_PTR(child);
        module_native(listed)->was_added_as_child = true;
        succeeded = is_listed || JS_DefinePropertyValueUint32(ctx, children, count, js_dup(child), JS_PROP_C_W_E) >= 0;
    } else {
        JSAtom index_of = JS_NewAtom(ctx, "indexOf");
        JSAtom push = JS_NewAtom(ctx, "push");
        JSValue index = JS_Invoke(ctx, children, index_of, 1, &child);
        succeeded = !JS_IsException(index);
        if (succeeded && JS_IsStrictEqual(ctx, index, js_int32(-1))) {
            JSValue pushed = JS_Invoke(ctx, children, push, 1, &child);
            succeeded = !JS_IsException(pushed);
            JS_FreeValue(ctx, pushed);
        }
        JS_FreeValue(ctx, index);
        JS_FreeAtom(ctx, index_of);
        JS_FreeAtom(ctx, push);
    }
    JS_FreeValue(ctx, children);
    return succeeded;
}

static JSValue module_exports_of_existing(JSContext *ctx, JSValue existing, JSValueConst parent)
{
    bool is_loaded = module_list_child(ctx, parent, existing) && (!module_instance(ctx, existing) || module_object_load(ctx, module_state(ctx), existing));
    JSValue exports = is_loaded ? JS_GetPropertyStr(ctx, existing, "exports") : JS_EXCEPTION;
    JS_FreeValue(ctx, existing);
    return exports;
}

static JSValue module_exports_of_answer(JSContext *ctx, JSValueConst key, JSValueConst object, bool is_mock);


static bool module_is_original_of_a_mock(JSContext *ctx, JSAtom key);

static JSValue module_require_builtin(JSContext *ctx, JSValueConst id)
{
    if (isBunTest) {
        JSValue mocked = lk_module_mock_require(ctx, id);
        if (!JS_IsUninitialized(mocked)) {
            JSAtom name = JS_ValueToAtom(ctx, id);
            bool is_original = name != JS_ATOM_NULL && module_is_original_of_a_mock(ctx, name);
            JS_FreeAtom(ctx, name);
            if (is_original)
                return mocked;
            JSValue exports = JS_IsException(mocked) ? mocked : module_exports_of_answer(ctx, id, mocked, true);
            JS_FreeValue(ctx, mocked);
            return exports;
        }
    }
    BunString key = lk_to_bun(ctx, id);
    ModuleSourceResult result = { 0 };
    bool is_found = Bun__fetchBuiltinModule(lk_context(ctx)->bun_vm, ctx, &key, true, &result);
    module_string_free(&key);
    if (is_found && !result.success)
        return JS_Throw(ctx, lk_dup(result.result.error));
    JSValue exports = JS_UNINITIALIZED;
    if (is_found && result.result.value.tag & MODULE_TAG_BUILTIN)
        exports = module_builtin_for_program(ctx, result.result.value.tag & (MODULE_TAG_BUILTIN - 1));
    module_result_free(&result);
    return JS_IsUninitialized(exports) ? JS_ThrowPlainError(ctx, "Failed to fetch builtin module") : exports;
}

/// Whether the key of a `require()` names a builtin. Outside of `bun test` those are not mocked for `require()`.
static bool module_is_builtin_name(JSContext *ctx, JSValueConst id)
{
    JSAtom key = JS_ValueToAtom(ctx, id);
    bool is_builtin = key != JS_ATOM_NULL && module_key_is_builtin(ctx, key);
    JS_FreeAtom(ctx, key);
    return is_builtin;
}

static JSValue module_require_addon(JSContext *ctx, ModuleState *state, JSValueConst id, size_t path_length, JSValueConst parent)
{
    JSValue filename = module_substring(ctx, id, 0, path_length);
    JSValue module = JS_IsException(filename) ? filename : module_object_for_key(ctx, id, JS_NewObject(ctx), true, parent);
    if (JS_IsException(module)) {
        JS_FreeValue(ctx, filename);
        return module;
    }
    JSValue process = JS_GetPropertyStr(ctx, ctx->global_obj, "process");
    JSAtom dlopen = JS_NewAtom(ctx, "dlopen");
    JSValueConst arguments[] = { module, filename };
    JSValue opened = JS_IsException(process) ? process : JS_Invoke(ctx, process, dlopen, 2, arguments);
    JSValue exports = JS_EXCEPTION;
    if (!JS_IsException(opened) && module_map_set(ctx, module_require_map(ctx, state), id, module))
        exports = JS_GetPropertyStr(ctx, module, "exports");
    JS_FreeValue(ctx, opened);
    JS_FreeAtom(ctx, dlopen);
    if (!JS_IsException(process))
        JS_FreeValue(ctx, process);
    JS_FreeValue(ctx, module);
    JS_FreeValue(ctx, filename);
    return exports;
}

typedef enum ModuleRequired {
    MODULE_REQUIRED_NOTHING,
    MODULE_REQUIRED_COMMONJS,
    MODULE_REQUIRED_ESM,
} ModuleRequired;

static ModuleRequired module_finish_required(JSContext *ctx, JSValueConst target, JSValue exports, bool is_typed)
{
    if (JS_IsException(exports) || !module_set_exports(ctx, target, exports))
        return MODULE_REQUIRED_NOTHING;
    ModuleObject *native = module_native(module_instance(ctx, target));
    native->has_evaluated = true;
    native->holds_typed_data = is_typed;
    return MODULE_REQUIRED_COMMONJS;
}

static ModuleRequired module_provide_entry(JSContext *ctx, ModuleState *state, JSValueConst key, ModuleSourceResult *result)
{
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    if (!entry) {
        module_result_free(result);
        return MODULE_REQUIRED_NOTHING;
    }
    if (entry->definition) {
        module_result_free(result);
        return MODULE_REQUIRED_ESM;
    }
    module_hold(entry);
    module_entry_accept(ctx, state, entry, result, true, false, false);
    bool is_failed = entry->status == MODULE_FAILED;
    if (is_failed)
        JS_Throw(ctx, js_dup(WriteBarrier_get(&entry->error)));
    if (entry->waiting_count) {
        JSValue pending = is_failed ? JS_GetException(ctx) : JS_UNDEFINED;
        module_entry_wake(ctx, state, entry);
        if (is_failed)
            JS_Throw(ctx, pending);
    }
    module_unhold(entry);
    return is_failed ? MODULE_REQUIRED_NOTHING : MODULE_REQUIRED_ESM;
}

static bool module_call_compile(JSContext *ctx, JSValueConst target, JSValueConst compile, JSValueConst key, ModuleSource *source)
{
    if (!JS_IsFunction(ctx, compile)) {
        JS_ThrowTypeError(ctx, "module._compile is not a function");
        return false;
    }
    JSValue code = lk_from_bun(ctx, &source->code);
    LkStringView text;
    if (JS_IsException(code) || !lk_view(ctx, code, &text))
        return false;
    int64_t start = module_index_of(&text, '\n');
    if (start >= 0) {
        size_t end = text.length >= (size_t)start + 4 ? text.length - 4 : (size_t)start;
        JSValue body = module_substring(ctx, code, start, end);
        JS_FreeValue(ctx, code);
        code = body;
    }
    JSValueConst arguments[] = { code, key };
    JSValue result = JS_IsException(code) ? code : JS_Call(ctx, compile, target, 2, arguments);
    if (!JS_IsException(code))
        JS_FreeValue(ctx, code);
    JS_FreeValue(ctx, result);
    return !JS_IsException(result);
}

static ModuleRequired module_use_result(JSContext *ctx, ModuleState *state, JSValueConst target, JSValueConst key, ModuleSourceResult *result, bool is_extension, bool is_typed)
{
    if (!result->success) {
        JS_Throw(ctx, lk_dup(result->result.error));
        return MODULE_REQUIRED_NOTHING;
    }
    ModuleResolvedSource *value = &result->result.value;
    if (value->is_commonjs_module) {
        ModuleSource source = module_source_take(ctx, value);
        module_result_free(result);
        JSValue compile = js_dup(WriteBarrier_get(lk_slot(module_instance(ctx, target), MODULE_SLOT_COMPILE)));
        bool succeeded = is_extension && !JS_IsUninitialized(compile) ? module_call_compile(ctx, target, compile, key, &source)
                                                                        : module_object_run(ctx, state, target, &source);
        JS_FreeValue(ctx, compile);
        module_source_free(&source);
        return succeeded ? MODULE_REQUIRED_COMMONJS : MODULE_REQUIRED_NOTHING;
    }
    if (module_tag_is_value(value->tag) && value->tag != MODULE_TAG_EXPORT_DEFAULT_ONLY) {
        JSValue exports = module_value_of_result(ctx, value);
        module_result_free(result);
        return module_finish_required(ctx, target, exports, is_typed);
    }
    if (value->tag == MODULE_TAG_CUSTOM_EXTENSION) {
        JSValue extension = lk_dup(value->cjs_custom_extension);
        module_result_free(result);
        JSValueConst arguments[] = { target, key };
        JSValue returned = JS_IsFunction(ctx, extension) ? JS_Call(ctx, extension, target, 2, arguments)
                                                         : JS_ThrowTypeError(ctx, "require.extension is not a function");
        JS_FreeValue(ctx, extension);
        JS_FreeValue(ctx, returned);
        return JS_IsException(returned) ? MODULE_REQUIRED_NOTHING : MODULE_REQUIRED_COMMONJS;
    }
    return module_provide_entry(ctx, state, key, result);
}

static JSValue module_exports_of_answer(JSContext *ctx, JSValueConst key, JSValueConst object, bool is_mock)
{
    if (is_mock && module_instance(ctx, object))
        return JS_GetPropertyStr(ctx, object, "exports");
    JSValue marker = JS_GetPropertyStr(ctx, object, "__esModule");
    if (JS_IsException(marker))
        return marker;
    if (JS_ToBoolFree(ctx, marker) > 0) {
        JSValue exported = JS_GetProperty(ctx, object, JS_ATOM_default);
        if (JS_IsException(exported))
            return exported;
        bool is_of_original = is_mock && !JS_IsUndefined(exported) && lk_module_mock_keeps_default(ctx, key, object, exported);
        if (!JS_IsUndefined(exported) && !is_of_original && !JS_HasException(ctx))
            return exported;
        JS_FreeValue(ctx, exported);
        if (JS_HasException(ctx))
            return JS_EXCEPTION;
    }
    return is_mock ? js_dup(object) : JS_UNINITIALIZED;
}

/// The answer of the plugins that an `import` waits for, if it is there but the loader has not heard of it yet. A `require()`
/// takes it and asks nobody again.
static JSValue module_answer_under_way(JSContext *ctx, ModuleState *state, JSValueConst key)
{
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_find(state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    if (!entry || entry->status != MODULE_FETCHING || !entry->addresses_out || !JS_IsPromise(WriteBarrier_get(&entry->promise)))
        return JS_UNINITIALIZED;
    JSValue answer = js_dup(WriteBarrier_get(&entry->promise));
    lk_plugin_hurry(ctx, answer);
    if (JS_PromiseState(ctx, answer) != JS_PROMISE_PENDING)
        return answer;
    JS_FreeValue(ctx, answer);
    return JS_UNINITIALIZED;
}

/// Whether an `import` has asked the plugins for a file, and none has answered. A `require()` takes it from the disk then.
static bool module_is_passed_on(JSContext *ctx, ModuleState *state, JSValueConst key)
{
    JSAtom atom = JS_ValueToAtom(ctx, key);
    const ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_find(state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    return entry && entry->status == MODULE_FETCHING && entry->is_passed_on;
}

static ModuleRequired module_ask_plugins_for_require(JSContext *ctx, ModuleState *state, JSValueConst target, JSValueConst key, const BunString *name, const BunString *type, bool *is_answered)
{
    *is_answered = false;
    if (!Bun__hasPlugins(ctx) && !isBunTest)
        return MODULE_REQUIRED_NOTHING;
    bool is_mock = false;
    if (!type && !isBunTest && module_is_passed_on(ctx, state, key))
        return MODULE_REQUIRED_NOTHING;
    JSValue value = type ? JS_UNINITIALIZED : module_answer_under_way(ctx, state, key);
    if (JS_IsUninitialized(value))
        value = lk_plugin_load(ctx, name, type, false, &is_mock);
    if (JS_IsPromise(value)) {
        JSPromiseStateEnum outcome = JS_PromiseState(ctx, value);
        JSValue settled = JS_PromiseResult(ctx, value);
        if (outcome != JS_PROMISE_PENDING)
            js_promise_set_handled(ctx, value);
        JS_FreeValue(ctx, value);
        value = settled;
        if (outcome == JS_PROMISE_REJECTED) {
            value = JS_Throw(ctx, settled);
        } else if (outcome == JS_PROMISE_PENDING) {
            JS_FreeValue(ctx, settled);
            JSAtom atom = JS_ValueToAtom(ctx, key);
            value = atom == JS_ATOM_NULL ? JS_EXCEPTION : module_throw_async_required(ctx, atom);
            JS_FreeAtom(ctx, atom);
        } else if (JS_IsUndefined(value) && !is_mock) {
            value = JS_UNINITIALIZED;
        }
    }
    if (JS_IsUninitialized(value))
        return MODULE_REQUIRED_NOTHING;
    *is_answered = true;
    if (JS_IsException(value))
        return MODULE_REQUIRED_NOTHING;
    ModuleAnswer answer = { .object = JS_UNDEFINED };
    bool succeeded = module_read_answer(ctx, name, type, value, is_mock, &answer);
    JS_FreeValue(ctx, value);
    if (!succeeded)
        return MODULE_REQUIRED_NOTHING;
    if (!answer.is_object)
        return module_use_result(ctx, state, target, key, &answer.result, false, type != NULL);
    JSValue exports = module_exports_of_answer(ctx, key, answer.object, is_mock);
    if (!JS_IsUninitialized(exports)) {
        JS_FreeValue(ctx, answer.object);
        return module_finish_required(ctx, target, exports, false);
    }
    JSAtom atom = JS_ValueToAtom(ctx, key);
    ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_get(ctx, state, atom, JS_ATOM_empty_string);
    JS_FreeAtom(ctx, atom);
    module_hold(entry);
    succeeded = entry && (entry->definition || module_entry_set_object(ctx, entry, answer.object));
    JS_FreeValue(ctx, answer.object);
    if (succeeded) {
        entry->status = MODULE_READY;
        module_entry_wake(ctx, state, entry);
    }
    module_unhold(entry);
    return succeeded ? MODULE_REQUIRED_ESM : MODULE_REQUIRED_NOTHING;
}

/// The module of an `import()` that waits in the queue.
typedef struct ModuleWaiting {
    JSContext *ctx;
    ModuleEntry *entry;
    JSAtom referrer;
} ModuleWaiting;

/// `import()` loads in a job, and in Bun its file is with the transpiler from the call on. A `require()` that is about to wait
/// for a file of its own asks for the files of those that still wait: a macro in the one may be answered only by the other.
/// Nothing is loaded, but a getter that the program has given to a built-in module can run. It can run or drop any of the jobs, so nobody looks at
/// them again once the first file is asked for: a module that has been loaded meanwhile is not new any more, and an `import()` that has begun to
/// wait for one that was being made is told.
static void module_fetch_waiting_imports(JSContext *ctx)
{
    if (isBunTest || Bun__hasPlugins(ctx))
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    ModuleWaiting *waiting = NULL;
    int count = 0, size = 0;
    struct list_head *el;
    list_for_each(el, &JS_GetRuntime(ctx)->job_list) {
        JSJobEntry *job = list_entry(el, JSJobEntry, link);
        if (job->job_func != module_import_job || JS_VALUE_GET_INT(WriteBarrier_get(&job->argv[5])) != JS_IMPORT_PHASE_EVALUATION)
            continue;
        ModuleState *state = module_state(job->ctx);
        if (state->is_disposed || state->enter_graph)
            continue;
        JSAtom referrer = JS_ValueToAtom(job->ctx, WriteBarrier_get(&job->argv[2]));
        ModuleEntry *entry = referrer == JS_ATOM_NULL ? NULL : module_entry_resolve(job->ctx, state, WriteBarrier_get(&job->argv[3]), WriteBarrier_get(&job->argv[4]), referrer, false);
        if (entry && entry->status == MODULE_NEW && !js_resize_array(ctx, (void **)&waiting, sizeof(*waiting), &size, count + 1)) {
            module_hold(entry);
            waiting[count++] = (ModuleWaiting){ JS_DupContext(job->ctx), entry, JS_DupAtom(ctx, referrer) };
        }
        JS_FreeAtom(job->ctx, referrer);
        module_swallow(job->ctx);
    }
    for (int i = 0; i < count; i++) {
        const ModuleWaiting *one = &waiting[i];
        ModuleState *state = module_state(one->ctx);
        if (one->entry->status == MODULE_NEW)
            module_entry_fetch(one->ctx, state, one->entry, one->referrer, false);
        module_swallow(one->ctx);
        if (one->entry->status != MODULE_FETCHING && one->entry->waiting_count)
            module_entry_wake(one->ctx, state, one->entry);
        module_unhold(one->entry);
        JS_FreeAtom(ctx, one->referrer);
        JS_FreeContext(one->ctx);
    }
    js_free(ctx, waiting);
    lk_scope_close(runtime, mark);
}

static ModuleRequired module_fetch_for_require(JSContext *ctx, ModuleState *state, JSValueConst target, JSValueConst key, JSValueConst referrer, JSValueConst type)
{
    void *bun_vm = lk_context(ctx)->bun_vm;
    BunString name = lk_to_bun(ctx, key);
    BunString importer = lk_to_bun(ctx, referrer);
    BunString attribute = JS_IsString(type) ? lk_to_bun(ctx, type) : (BunString){ 0 };
    const BunString *typed = module_string_is_empty(&attribute) ? NULL : &attribute;
    ModuleRequired required = MODULE_REQUIRED_NOTHING;
    bool is_answered = JS_HasException(ctx);
    ModuleSourceResult result = { 0 };
    if (!is_answered && isBunTest)
        required = module_ask_plugins_for_require(ctx, state, target, key, &name, typed, &is_answered);
    if (!is_answered && Bun__fetchBuiltinModule(bun_vm, ctx, &name, true, &result)) {
        is_answered = true;
        if (result.success && result.result.value.tag & MODULE_TAG_BUILTIN) {
            JSValue exports = module_builtin_for_program(ctx, result.result.value.tag & (MODULE_TAG_BUILTIN - 1));
            module_result_free(&result);
            required = module_finish_required(ctx, target, exports, false);
        } else {
            required = module_use_result(ctx, state, target, key, &result, false, false);
        }
    }
    ModuleEntry *loaded = NULL;
    if (!is_answered) {
        JSAtom atom = JS_ValueToAtom(ctx, key);
        loaded = atom == JS_ATOM_NULL ? NULL : module_entry_find(state, atom, JS_ATOM_empty_string);
        JS_FreeAtom(ctx, atom);
        if (loaded && loaded->status != MODULE_READY && !(loaded->status == MODULE_FAILED && !loaded->can_retry))
            loaded = NULL;
    }
    if (!is_answered && !loaded && !isBunTest)
        required = module_ask_plugins_for_require(ctx, state, target, key, &name, typed, &is_answered);
    if (!is_answered) {
        if (loaded) {
            required = MODULE_REQUIRED_ESM;
        } else {
            JSAtom cached_as = typed ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
            if (cached_as == JS_ATOM_NULL || !module_cache_answer(ctx, cached_as, &name, &result)) {
                module_fetch_waiting_imports(ctx);
                Bun__transpileFile(bun_vm, ctx, &name, &importer, typed, &result, false, true, MODULE_LOADER_NONE, LK_EMPTY);
                if (cached_as != JS_ATOM_NULL)
                    module_cache_keep(ctx, cached_as, &name, &result);
            }
            JS_FreeAtom(ctx, cached_as);
            if (module_refuses_url_source(ctx, key, &result))
                module_result_free(&result);
            else
                required = module_use_result(ctx, state, target, key, &result, false, typed != NULL);
        }
    }
    module_string_free(&attribute);
    module_string_free(&importer);
    module_string_free(&name);
    return required;
}

static JSValue module_exports_of_namespace(JSContext *ctx, JSValueConst namespace)
{
    JSAtom marker = JS_NewAtom(ctx, "__esModule");
    JSValue value = JS_GetProperty(ctx, namespace, marker);
    JSValue exports = JS_IsException(value) ? value : JS_GetPropertyStr(ctx, namespace, "module.exports");
    bool is_marked = !JS_IsException(value) && !JS_IsUndefined(value);
    JS_FreeValue(ctx, value);
    if (JS_IsException(exports) && !module_swallow(ctx)) {
        JS_FreeAtom(ctx, marker);
        return exports;
    }
    if (!is_marked) {
        JSPropertyDescriptor known;
        int exists = JS_GetOwnProperty(ctx, &known, namespace, marker);
        if (exists < 0)
            module_swallow(ctx);
        if (exists > 0)
            js_free_desc(ctx, &known);
        if (exists == 0)
            js_fields(JS_VALUE_GET_OBJ(namespace), opaque) = JS_VALUE_GET_OBJ(namespace);
    }
    JS_FreeAtom(ctx, marker);
    if (!JS_IsException(exports) && !JS_IsUndefined(exports) && !JS_IsNull(exports))
        return exports;
    if (!JS_IsException(exports))
        JS_FreeValue(ctx, exports);
    return js_dup(namespace);
}

static void module_forget_after_throw(JSContext *ctx, ModuleState *state, JSValueConst id)
{
    module_map_delete(ctx, module_require_map(ctx, state), id);
    JSAtom atom = JS_ValueToAtom(ctx, id);
    ModuleEntry *entry = atom == JS_ATOM_NULL ? NULL : module_entry_find(state, atom, JS_ATOM_empty_string);
    if (entry && ((entry->status == MODULE_NEW && module_entry_has_live_load(state, entry)) || (entry->status == MODULE_FETCHING && entry->has_arrived && entry->source.is_commonjs)))
        entry->threw_in_require = true;
    JS_FreeAtom(ctx, atom);
}

static JSValue module_require_new(JSContext *ctx, ModuleState *state, JSValueConst id, JSValueConst parent, JSValueConst parent_filename, JSValueConst options)
{
    JSValue module = module_object_for_key(ctx, id, JS_NewObject(ctx), false, parent);
    if (JS_IsException(module))
        return module;
    bool is_listed = module_map_set(ctx, module_require_map(ctx, state), id, module);
    JSValue type = is_listed && JS_IsObject(options) ? JS_GetPropertyStr(ctx, options, "type") : JS_UNDEFINED;
    ModuleRequired required = MODULE_REQUIRED_NOTHING;
    if (is_listed && !JS_IsException(type))
        required = module_fetch_for_require(ctx, state, module, id, parent_filename, type);
    JS_FreeValue(ctx, type);
    JSValue exports = JS_EXCEPTION;
    if (required == MODULE_REQUIRED_ESM) {
        JSAtom key = JS_ValueToAtom(ctx, id);
        JSValue namespace = key == JS_ATOM_NULL ? JS_EXCEPTION : module_require_esm(ctx, state, key);
        JS_FreeAtom(ctx, key);
        if (!JS_IsException(namespace)) {
            exports = module_exports_of_namespace(ctx, namespace);
            JS_FreeValue(ctx, namespace);
        }
        if (!JS_IsException(exports) && !module_set_exports(ctx, module, js_dup(exports))) {
            JS_FreeValue(ctx, exports);
            exports = JS_EXCEPTION;
        }
    } else if (required == MODULE_REQUIRED_COMMONJS) {
        return module_exports_of_existing(ctx, module, parent);
    }
    JS_FreeValue(ctx, module);
    if (JS_IsException(exports)) {
        JSValue error = JS_GetException(ctx);
        module_forget_after_throw(ctx, state, id);
        JS_Throw(ctx, error);
    }
    return exports;
}

static JSValue module_throw_disposed(JSContext *ctx)
{
    return JS_Throw(ctx, lk_error_with_code(ctx, "ERR_INVALID_STATE", "ModuleGraph has been disposed"));
}

static LkValue module_main_path(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    return module_has_own_main(ctx, state) ? lk_own(ctx, js_dup(WriteBarrier_get(&state->values[MODULE_GRAPH_MAIN]))) : BunObject_getter_main(ctx);
}

static JSValue module_require(JSContext *ctx, ModuleState *state, JSValueConst parent, JSValueConst specifier, JSValueConst options)
{
    if (state->is_disposed)
        return module_throw_disposed(ctx);
    bool has_parent = !JS_IsUndefined(parent) && !JS_IsNull(parent);
    JSValue parent_filename = has_parent ? JS_GetPropertyStr(ctx, parent, "filename") : JS_UNDEFINED;
    if (JS_IsException(parent_filename))
        return parent_filename;
    JSValue paths = JS_ToBool(ctx, options) > 0 ? JS_GetPropertyStr(ctx, options, "paths") : JS_UNDEFINED;
    JSValue id = JS_IsException(paths) ? paths : module_resolve_for_require(ctx, state, specifier, parent_filename, false, false, paths, parent, options);
    JS_FreeValue(ctx, paths);
    if (state->factories && !JS_IsException(id) && (isBunTest || !module_is_builtin_name(ctx, id)))
        id = lk_module_mock_redirect(ctx, id, JS_UNDEFINED);
    if (isBunTest && !JS_IsException(id))
        id = lk_module_mock_package_import(ctx, id, parent_filename, false);
    if (isBunTest)
        id = lk_module_mock_pending_require(ctx, id);
    LkStringView view;
    JSValue exports = JS_EXCEPTION;
    if (!JS_IsException(id) && lk_view(ctx, id, &view)) {
        int64_t query = module_index_of(&view, '?');
        size_t path_length = query < 0 ? view.length : (size_t)query;
        bool is_node = module_has_prefix(&view, "node:");
        JSValue existing = is_node && module_same_text(ctx, id, specifier) ? JS_UNDEFINED : module_map_get(ctx, module_require_map(ctx, state), is_node ? specifier : id);
        if (JS_ToBool(ctx, existing) > 0) {
            exports = module_exports_of_existing(ctx, existing, parent);
        } else {
            JS_FreeValue(ctx, existing);
            if (is_node)
                exports = module_require_builtin(ctx, id);
            else if (module_has_suffix(&view, path_length, ".node"))
                exports = module_require_addon(ctx, state, id, path_length, parent);
            else if (module_is_text(&view, "bun:test"))
                exports = Lokma__throwIfTestModuleIsUnnamed(ctx) ? JS_EXCEPTION : lk_test_module(ctx, parent_filename);
            else
                exports = module_require_new(ctx, state, id, parent, parent_filename, options);
        }
    }
    if (!JS_IsException(id))
        JS_FreeValue(ctx, id);
    JS_FreeValue(ctx, parent_filename);
    return exports;
}

/// The default of `Module.prototype.require` works in the context that the module object belongs to, whoever calls it.
static LkValue module_overridable_require_host(JSContext *ctx, LkCallFrame *frame)
{
    LkValue map = lk_own(ctx, lk_module_require_map(lk_context_host(ctx)));
    LkInstance *instance = module_instance(ctx, lk_decode(frame->this_value));
    ctx = instance ? module_realm_of(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_REALM))) : module_caller_ctx(ctx);
    ModuleState *state = module_state(ctx);
    JSAtom tracing = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(JS_GetRuntime(ctx), LK_PRIVATE_traceRequire)));
    LkValue trace = lk_own(ctx, JS_GetProperty(ctx, lk_decode(map), tracing));
    JS_FreeAtom(ctx, tracing);
    if (trace == LK_EMPTY)
        return LK_EMPTY;
    if (trace != LK_UNDEFINED && lk_peek(module_argument(frame, 2)) != trace) {
        LkValue arguments[] = { frame->this_value, lk_peek(module_argument(frame, 0)), lk_peek(module_argument(frame, 1)) };
        return lk_call(ctx, trace, LK_UNDEFINED, 3, arguments);
    }
    return module_returned(ctx, module_require(ctx, state, lk_decode(frame->this_value), module_argument(frame, 0), module_argument(frame, 1)));
}

/// What a program has put into `Module.prototype.require` runs in place of the engine's own.
static LkValue module_require_host(JSContext *ctx, LkCallFrame *frame)
{
    const WriteBarrier *settings = module_settings(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&settings[MODULE_CONSTRUCTOR_PROTOTYPE])))
        return module_overridable_require_host(ctx, frame);
    LkValue function = lk_own(ctx, JS_GetPropertyStr(ctx, WriteBarrier_get(&settings[MODULE_CONSTRUCTOR_PROTOTYPE]), "require"));
    if (function == LK_EMPTY)
        return LK_EMPTY;
    if (function == lk_peek(WriteBarrier_get(&settings[MODULE_OVERRIDABLE_REQUIRE])))
        return module_overridable_require_host(ctx, frame);
    return Bun__JSValue__call(ctx, function, frame->this_value, frame->argc, frame->argv);
}

static LkValue module_resolve_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst module = lk_decode(frame->this_value);
    JSValueConst options = module_argument(frame, 1);
    JSValue paths = JS_IsObject(options) && !JS_IsFunction(ctx, options) ? JS_GetPropertyStr(ctx, options, "paths") : JS_UNDEFINED;
    if (JS_IsException(paths))
        return LK_EMPTY;
    JSValue filename = JS_GetPropertyStr(ctx, module, "filename");
    JSValue empty = JS_IsUndefined(options) || JS_IsNull(options) ? JS_NewObject(ctx) : js_dup(options);
    JSValue result = JS_EXCEPTION;
    if (!JS_IsException(filename) && !JS_IsException(empty))
        result = module_resolve_for_require(ctx, module_state(ctx), module_argument(frame, 0), filename, false, true, paths, module, empty);
    JS_FreeValue(ctx, empty);
    JS_FreeValue(ctx, paths);
    JS_FreeValue(ctx, filename);
    return module_returned(ctx, result);
}

static LkValue module_resolve_paths_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst request = module_argument(frame, 0);
    if (!JS_IsString(request))
        return module_returned(ctx, module_throw_invalid_type(ctx, "request", request));
    if (module_text_is_builtin(ctx, request, ""))
        return LK_NULL;
    JSValueConst module = module_requirer_of(ctx, lk_decode(frame->this_value));
    JSValue filename = JS_IsUndefined(module) ? JS_UNDEFINED : js_dup(WriteBarrier_get(lk_slot(module_instance(ctx, module), MODULE_SLOT_FILENAME)));
    if (!JS_IsString(filename)) {
        JS_FreeValue(ctx, filename);
        return module_returned(ctx, JS_NewArray(ctx));
    }
    LkStringView view;
    lk_view(ctx, request, &view);
    uint32_t first = view.length ? module_unit(&view, 0) : 0;
    uint32_t second = view.length > 1 ? module_unit(&view, 1) : 0;
    bool is_relative = first == '.' && (view.length == 1 || second == '.' || second == '/' || (MODULE_SEPARATOR == '\\' && second == '\\'));
    if (!is_relative) {
        BunString path = lk_to_bun(ctx, filename);
        JS_FreeValue(ctx, filename);
        LkValue paths = Resolver__nodeModulePathsJSValue(&path, ctx, true);
        module_string_free(&path);
        return paths;
    }
    JSValue folder = module_node_dirname(ctx, filename);
    JS_FreeValue(ctx, filename);
    JSValue paths = JS_IsException(folder) ? folder : js_create_array(ctx, 1, vc(&folder));
    JS_FreeValue(ctx, folder);
    return module_returned(ctx, paths);
}

static JSValue module_load_extension(JSContext *ctx, const LkCallFrame *frame, uint8_t loader)
{
    JSValueConst target = module_argument(frame, 0);
    if (!module_instance(ctx, target))
        return JS_ThrowTypeError(ctx, "Module._extensions['.js'] must be called with a CommonJS module object");
    JSValue key = JS_ToString(ctx, module_argument(frame, 1));
    LkStringView view;
    if (JS_IsException(key) || !lk_view(ctx, key, &view)) {
        JS_FreeValue(ctx, key);
        return JS_EXCEPTION;
    }
    if (module_index_of(&view, 0) >= 0) {
        JSValue thrown = module_throw_invalid_value(ctx, "The argument 'path' must be a string, Uint8Array, or URL without null bytes.", key);
        JS_FreeValue(ctx, key);
        return thrown;
    }
    ModuleState *state = module_state(ctx);
    BunString name = lk_to_bun(ctx, key);
    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    ModuleSourceResult result = { 0 };
    Bun__transpileFile(lk_context(ctx)->bun_vm, ctx, &name, &empty, &empty, &result, false, false, loader, LK_EMPTY);
    module_string_free(&name);
    ModuleRequired required = module_use_result(ctx, state, target, key, &result, true, true);
    if (required == MODULE_REQUIRED_ESM) {
        JSAtom atom = JS_ValueToAtom(ctx, key);
        JSValue namespace = atom == JS_ATOM_NULL ? JS_EXCEPTION : module_require_esm(ctx, state, atom);
        JS_FreeAtom(ctx, atom);
        JSValue exports = JS_IsException(namespace) ? namespace : module_exports_of_namespace(ctx, namespace);
        if (!JS_IsException(namespace))
            JS_FreeValue(ctx, namespace);
        if (JS_IsException(exports) || JS_SetPropertyStr(ctx, target, "exports", exports) < 0)
            required = MODULE_REQUIRED_NOTHING;
    }
    JS_FreeValue(ctx, key);
    return required == MODULE_REQUIRED_NOTHING ? JS_EXCEPTION : JS_UNDEFINED;
}

static LkValue module_load_js_host(JSContext *ctx, LkCallFrame *frame)
{
    return module_returned(ctx, module_load_extension(ctx, frame, MODULE_LOADER_JS));
}

static LkValue module_load_ts_host(JSContext *ctx, LkCallFrame *frame)
{
    return module_returned(ctx, module_load_extension(ctx, frame, MODULE_LOADER_TS));
}

static LkValue module_load_json_host(JSContext *ctx, LkCallFrame *frame)
{
    return module_returned(ctx, module_load_extension(ctx, frame, MODULE_LOADER_JSON));
}

static LkValue module_load_addon_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValue process = JS_GetPropertyStr(ctx, ctx->global_obj, "process");
    JSValue dlopen = JS_IsException(process) ? process : JS_GetPropertyStr(ctx, process, "dlopen");
    LkValue function = lk_own(ctx, dlopen);
    LkValue receiver = lk_own(ctx, process);
    return function == LK_EMPTY ? LK_EMPTY : lk_call(ctx, function, receiver, frame->argc, frame->argv);
}

static LkValue module_compile_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst module = lk_decode(frame->this_value);
    if (!module_instance(ctx, module))
        return LK_UNDEFINED;
    ctx = module_caller_ctx(ctx);
    if (module_refuses_strings(ctx))
        return LK_EMPTY;
    ModuleState *state = module_state(ctx);
    JSValue text = JS_ToString(ctx, module_argument(frame, 0));
    JSValue filename = JS_IsException(text) ? text : JS_ToString(ctx, module_argument(frame, 1));
    if (JS_IsException(filename)) {
        if (!JS_IsException(text))
            JS_FreeValue(ctx, text);
        return LK_EMPTY;
    }
    JSValue code;
    if (JS_IsUndefined(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])))
        code = JS_ConcatString(ctx, JS_ConcatString(ctx, JS_NewString(ctx, MODULE_WRAPPER_START), text), JS_NewString(ctx, "\n" MODULE_WRAPPER_END));
    else
        code = JS_ConcatString(ctx, JS_ConcatString(ctx, js_dup(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_BEFORE])), text), js_dup(WriteBarrier_get(&module_settings(ctx)[MODULE_WRAPPER_AFTER])));
    JSValue dirname = JS_IsException(code) ? code : module_node_dirname(ctx, module_argument(frame, 1));
    bool succeeded = !JS_IsException(dirname) && module_object_evaluate(ctx, state, module, code, NULL, filename, filename, dirname);
    if (!JS_IsException(dirname))
        JS_FreeValue(ctx, dirname);
    if (!JS_IsException(code))
        JS_FreeValue(ctx, code);
    JS_FreeValue(ctx, filename);
    return succeeded ? LK_UNDEFINED : LK_EMPTY;
}

LkValue jsFunctionCreateCommonJSModule(JSContext *ctx, LkCallFrame *frame)
{
    JSValue id = JS_ToString(ctx, module_argument(frame, 0));
    if (JS_IsException(id))
        return LK_EMPTY;
    JSValue module = module_object_for_key(ctx, id, js_dup(module_argument(frame, 1)), JS_ToBool(ctx, module_argument(frame, 2)) > 0, module_argument(frame, 3));
    JS_FreeValue(ctx, id);
    return module_returned(ctx, module);
}

LkValue jsFunctionEvaluateCommonJSModule(JSContext *ctx, LkCallFrame *frame)
{
    if (!module_instance(ctx, module_argument(frame, 0)))
        return LK_UNDEFINED;
    bool is_loaded = module_list_child(ctx, module_argument(frame, 1), module_argument(frame, 0))
        && module_object_load(ctx, module_state(ctx), module_argument(frame, 0));
    return is_loaded ? LK_NULL : LK_EMPTY;
}

LkValue jsFunctionRequireCommonJS(JSContext *ctx, LkCallFrame *frame)
{
    ModuleState *state = module_state(ctx);
    JSValueConst target = module_argument(frame, 1);
    JSValueConst options = module_argument(frame, 4);
    if (!module_instance(ctx, target))
        return module_returned(ctx, JS_ThrowTypeError(ctx, "Expected a CommonJS module"));
    int32_t argument_count = 0;
    JS_ToInt32(ctx, &argument_count, module_argument(frame, 3));
    JSValue type = argument_count >= 2 && JS_IsObject(options) ? JS_GetPropertyStr(ctx, options, "type") : JS_UNDEFINED;
    ModuleRequired required = JS_IsException(type) ? MODULE_REQUIRED_NOTHING : module_fetch_for_require(ctx, state, target, module_argument(frame, 0), module_argument(frame, 2), type);
    JS_FreeValue(ctx, type);
    if (required == MODULE_REQUIRED_ESM)
        return lk_peek(js_int32(-1));
    if (required == MODULE_REQUIRED_COMMONJS)
        return lk_own(ctx, js_dup(target));
    JSValue error = JS_GetException(ctx);
    module_forget_after_throw(ctx, state, module_argument(frame, 0));
    return module_returned(ctx, JS_Throw(ctx, error));
}

LkValue jsFunctionRequireNativeModule(JSContext *ctx, LkCallFrame *frame)
{
    return module_returned(ctx, module_require_builtin(ctx, module_argument(frame, 0)));
}

LkValue functionEsmLoadSync(JSContext *ctx, LkCallFrame *frame)
{
    JSAtom key = JS_ValueToAtom(ctx, module_argument(frame, 0));
    JSValue namespace = key == JS_ATOM_NULL ? JS_EXCEPTION : module_require_esm(ctx, module_state(ctx), key);
    JS_FreeAtom(ctx, key);
    return module_returned(ctx, namespace);
}

static ModuleEntry *module_evaluated_entry(JSContext *ctx, JSValueConst name)
{
    if (!JS_IsString(name))
        return NULL;
    JSAtom key = JS_ValueToAtom(ctx, name);
    ModuleEntry *entry = key == JS_ATOM_NULL ? NULL : module_entry_of_key(module_state(ctx), key);
    JS_FreeAtom(ctx, key);
    return module_entry_is_evaluated(entry) ? entry : NULL;
}

LkValue functionEsmNamespaceForCjs(JSContext *ctx, LkCallFrame *frame)
{
    ModuleEntry *entry = module_evaluated_entry(ctx, module_argument(frame, 0));
    return entry ? module_returned(ctx, module_namespace(ctx, entry)) : LK_UNDEFINED;
}

LkValue functionEsmRegistryHasEvaluated(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(module_evaluated_entry(ctx, module_argument(frame, 0)));
}

static bool module_delete_settled(JSContext *ctx, JSValueConst name)
{
    ModuleState *state = module_state(ctx);
    JSAtom key = JS_IsString(name) ? JS_ValueToAtom(ctx, name) : JS_ATOM_NULL;
    if (key == JS_ATOM_NULL)
        return false;
    bool is_settled = true;
    for (ModuleEntry *entry = state->table[key & (state->table_size - 1)]; entry; entry = entry->hash_next)
        if (entry->key == key && !module_entry_is_settled(entry))
            is_settled = false;
    bool is_deleted = is_settled && module_evict_atom(ctx, state, key);
    JS_FreeAtom(ctx, key);
    if (is_deleted)
        module_note_deleted(ctx, state);
    return is_deleted;
}

LkValue functionEsmRegistryDelete(JSContext *ctx, LkCallFrame *frame)
{
    return lk_bool(module_delete_settled(ctx, module_argument(frame, 0)));
}

static JSValue module_evaluated_keys(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    JSValue keys = JS_NewArray(ctx);
    uint32_t count = 0;
    struct list_head *el;
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (JS_IsException(keys) || module_entry_of_key(state, entry->key) != entry || !module_entry_is_evaluated(entry))
            continue;
        if (JS_DefinePropertyValueUint32(ctx, keys, count++, JS_AtomToString(ctx, entry->key), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, keys);
            return JS_EXCEPTION;
        }
    }
    return keys;
}

LkValue functionEsmRegistryEvaluatedKeys(JSContext *ctx, LkCallFrame *frame)
{
    return module_returned(ctx, module_evaluated_keys(ctx));
}

LkValue lk_module_cached_type(JSContext *ctx, JSValueConst specifier)
{
    JSAtom key = JS_ValueToAtom(ctx, specifier);
    if (key == JS_ATOM_NULL)
        return LK_EMPTY;
    BunString name = module_string_of_atom(ctx, key);
    const ModuleCached *cached = module_cache_find(ctx, key, &name);
    module_string_free(&name);
    JS_FreeAtom(ctx, key);
    if (!cached)
        return LK_NULL;
    return lk_own(ctx, JS_NewString(ctx, cached->is_commonjs ? "Program" : "BunTranspiledModule"));
}

LkValue jsFunctionEvictIsolationSourceProviderCache(JSContext *ctx, LkCallFrame *frame)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    if (JS_IsUndefined(module_argument(frame, 0))) {
        module_cache_clear(rt, module_classes(rt));
        return LK_UNDEFINED;
    }
    JSValue specifier = JS_ToString(ctx, module_argument(frame, 0));
    JSAtom key = JS_IsException(specifier) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, specifier);
    JS_FreeValue(ctx, specifier);
    if (key == JS_ATOM_NULL)
        return LK_EMPTY;
    module_cache_evict(rt, key);
    JS_FreeAtom(ctx, key);
    return LK_UNDEFINED;
}

LkValue functionIsHiddenFromRequireCache(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}

LkValue functionRequireCacheCompiledEntry(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue functionRequireCacheDidDelete(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue functionRequireCacheWillSet(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue functionImportMeta__resolveSyncPrivate(JSContext *ctx, LkCallFrame *frame)
{
    bool is_esm = lk_peek(module_argument(frame, 2)) == LK_TRUE;
    bool is_user_resolve = lk_peek(module_argument(frame, 3)) == LK_TRUE;
    return module_returned(ctx, module_resolve_for_require(ctx, module_state(ctx), module_argument(frame, 0), module_argument(frame, 1), is_esm, is_user_resolve, module_argument(frame, 4), module_argument(frame, 5), module_argument(frame, 6)));
}

static bool module_key_is_builtin(JSContext *ctx, JSAtom key)
{
    const char *name = JS_AtomToCString(ctx, key);
    bool is_builtin = name && (strncmp(name, "node:", 5) == 0 || strncmp(name, "bun:", 4) == 0);
    JS_FreeCString(ctx, name);
    return is_builtin;
}

static JSValue module_cache_lookup(JSContext *ctx, JSAtom key)
{
    ModuleState *state = module_state(ctx);
    JSValueConst map = module_require_map(ctx, state);
    JSValue name = JS_AtomToValue(ctx, key);
    if (JS_IsException(name))
        return name;
    JSValue entry = module_map_get(ctx, map, name);
    if (JS_ToBool(ctx, entry) <= 0) {
        JS_FreeValue(ctx, entry);
        entry = JS_UNDEFINED;
        ModuleEntry *loaded = module_is_symbol(ctx, key) || module_key_is_builtin(ctx, key) ? NULL : module_entry_of_key(state, key);
        if (module_entry_is_evaluated(loaded)) {
            JSValue namespace = module_namespace(ctx, loaded);
            entry = JS_IsException(namespace) ? namespace : module_object_for_key(ctx, name, namespace, true, JS_UNDEFINED);
            if (!JS_IsException(entry) && !module_map_set(ctx, map, name, entry)) {
                JS_FreeValue(ctx, entry);
                entry = JS_EXCEPTION;
            }
        }
    }
    JS_FreeValue(ctx, name);
    return entry;
}

static bool module_cache_contains(JSContext *ctx, JSAtom key)
{
    ModuleState *state = module_state(ctx);
    JSValue name = JS_AtomToValue(ctx, key);
    JSMapState *map = JS_GetOpaque(module_require_map(ctx, state), JS_CLASS_MAP);
    bool is_listed = map && !JS_IsException(name) && map_find_record(ctx, map, name);
    JS_FreeValue(ctx, name);
    return is_listed || (!module_is_symbol(ctx, key) && !module_key_is_builtin(ctx, key) && module_entry_is_evaluated(module_entry_of_key(state, key)));
}

static int module_cache_get_own_property(JSContext *caller, JSPropertyDescriptor *property, JSValueConst object, JSAtom key)
{
    if (!module_cache_contains(module_realm_of(object), key))
        return 0;
    if (property)
        *property = (JSPropertyDescriptor){ .flags = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE, .value = JS_UNDEFINED, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED };
    return 1;
}

static int module_cache_get_own_property_names(JSContext *caller, JSPropertyEnum **names, uint32_t *count, JSValueConst object)
{
    JSContext *ctx = module_realm_of(object);
    ModuleState *state = module_state(ctx);
    JSMapState *map = JS_GetOpaque(module_require_map(ctx, state), JS_CLASS_MAP);
    if (!map)
        return -1;
    uint32_t capacity = map->record_count + state->entry_count;
    JSPropertyEnum *list = js_malloc(ctx, sizeof(*list) * (capacity + 1));
    if (!list)
        return -1;
    uint32_t length = 0;
    struct list_head *el;
    list_for_each(el, &map->records) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (record->empty || length == capacity)
            continue;
        JSAtom key = JS_ValueToAtom(ctx, WriteBarrier_get(&record->key));
        if (key == JS_ATOM_NULL) {
            js_free_prop_enum(ctx, list, length);
            return -1;
        }
        list[length++] = (JSPropertyEnum){ .is_enumerable = true, .atom = key };
    }
    list_for_each(el, &state->entries) {
        ModuleEntry *entry = list_entry(el, ModuleEntry, link);
        if (module_entry_of_key(state, entry->key) != entry || !module_entry_is_evaluated(entry) || module_key_is_builtin(ctx, entry->key))
            continue;
        JSValue name = JS_AtomToString(ctx, entry->key);
        bool is_listed = !JS_IsException(name) && map_find_record(ctx, map, name);
        JS_FreeValue(ctx, name);
        if (!is_listed)
            list[length++] = (JSPropertyEnum){ .is_enumerable = true, .atom = JS_DupAtom(ctx, entry->key) };
    }
    *names = list;
    *count = length;
    return 0;
}

static int module_cache_delete_property(JSContext *caller, JSValueConst object, JSAtom key)
{
    JSContext *ctx = module_realm_of(object);
    JSValue name = JS_AtomToValue(ctx, key);
    if (JS_IsException(name))
        return -1;
    module_map_delete(ctx, module_require_map(ctx, module_state(ctx)), name);
    module_delete_settled(ctx, name);
    JS_FreeValue(ctx, name);
    return 1;
}

static int module_cache_define_own_property(JSContext *caller, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    JSContext *ctx = module_realm_of(object);
    return JS_DefineProperty(ctx, WriteBarrier_get(&module_state(ctx)->values[MODULE_REQUIRE_CACHE_INNER]), key, value, getter, setter, flags);
}

static int module_cache_has_property(JSContext *caller, JSValueConst object, JSAtom key)
{
    return module_cache_contains(module_realm_of(object), key);
}

static JSValue module_cache_get_property(JSContext *caller, JSValueConst object, JSAtom key, JSValueConst receiver)
{
    JSContext *ctx = module_realm_of(object);
    JSValue entry = module_cache_lookup(ctx, key);
    return JS_IsUndefined(entry) ? JS_GetProperty(ctx, WriteBarrier_get(&module_state(ctx)->values[MODULE_REQUIRE_CACHE_INNER]), key) : entry;
}

static int module_cache_set_property(JSContext *caller, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst receiver, int flags)
{
    JSContext *ctx = module_realm_of(object);
    JSValue name = JS_AtomToValue(ctx, key);
    bool succeeded = !JS_IsException(name) && module_map_set(ctx, module_require_map(ctx, module_state(ctx)), name, value);
    JS_FreeValue(ctx, name);
    return succeeded ? 1 : -1;
}

static const JSClassExoticMethods module_require_cache_methods = {
    .get_own_property = module_cache_get_own_property,
    .get_own_property_names = module_cache_get_own_property_names,
    .delete_property = module_cache_delete_property,
    .define_own_property = module_cache_define_own_property,
    .has_property = module_cache_has_property,
    .get_property = module_cache_get_property,
    .set_property = module_cache_set_property,
};

static LkValue module_inspect_cache_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValue cache = lk_module_require_cache(ctx);
    if (JS_IsException(cache))
        return LK_EMPTY;
    JSValue shown = JS_NewObject(ctx);
    if (!JS_IsException(shown) && JS_CopyDataProperties(ctx, shown, cache, JS_UNDEFINED, true)) {
        JS_FreeValue(ctx, shown);
        shown = JS_EXCEPTION;
    }
    JS_FreeValue(ctx, cache);
    return module_returned(ctx, shown);
}

JSValue lk_module_require_cache(JSContext *ctx)
{
    ctx = module_file_ctx(ctx);
    ModuleState *state = module_state(ctx);
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_REQUIRE_CACHE])))
        return js_dup(WriteBarrier_get(&state->values[MODULE_REQUIRE_CACHE]));
    JSValue inner = JS_NewObject(ctx);
    JSValue symbol = JS_NewSymbol(ctx, "nodejs.util.inspect.custom", true);
    JSAtom name = JS_IsException(symbol) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    bool succeeded = !JS_IsException(inner) && name != JS_ATOM_NULL
        && JS_DefinePropertyValue(ctx, inner, name, lk_new_host_function(ctx, "[nodejs.util.inspect.custom]", 0, module_inspect_cache_host, false), JS_PROP_C_W_E) >= 0;
    JS_FreeAtom(ctx, name);
    JSValue cache = succeeded ? module_new_realm_object(ctx, module_classes(JS_GetRuntime(ctx))->require_cache, JS_NULL) : JS_EXCEPTION;
    if (JS_IsException(cache)) {
        JS_FreeValue(ctx, inner);
        return cache;
    }
    module_value_set(ctx, state, MODULE_REQUIRE_CACHE_INNER, inner);
    module_value_set(ctx, state, MODULE_REQUIRE_CACHE, js_dup(cache));
    return cache;
}

static bool module_may_change_extensions(JSContext *ctx)
{
    JSAtom file = JS_GetScriptOrModuleName(ctx, 0);
    if (file == JS_ATOM_NULL)
        return true;
    JSValue name = JS_AtomToString(ctx, file);
    JS_FreeAtom(ctx, file);
    LkStringView view;
    bool is_allowed = !lk_view(ctx, name, &view)
#ifdef _WIN32
        || !(module_contains(&view, "dist\\build\\next-config-ts\\") || module_contains(&view, "@meteorjs\\babel"));
#else
        || !(module_contains(&view, "dist/build/next-config-ts/") || module_contains(&view, "@meteorjs/babel"));
#endif
    JS_FreeValue(ctx, name);
    return is_allowed;
}

static uint8_t module_loader_of_function(JSContext *ctx, JSValueConst function)
{
    LkHostFunctionData *data = JS_GetOpaque(function, lk_runtime(ctx)->host_function_class);
    if (!data)
        return MODULE_LOADER_NONE;
    if (data->function == module_load_js_host)
        return MODULE_LOADER_JS;
    if (data->function == module_load_ts_host)
        return MODULE_LOADER_TS;
    if (data->function == module_load_json_host)
        return MODULE_LOADER_JSON;
    return data->function == module_load_addon_host ? MODULE_LOADER_NAPI : MODULE_LOADER_NONE;
}

static bool module_extension_assigned(JSContext *ctx, JSAtom key, JSValueConst value)
{
    if (module_is_symbol(ctx, key))
        return true;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    BunString name = module_string_of_atom(ctx, key);
    JSValue text = JS_AtomToString(ctx, key);
    LkStringView view;
    if (lk_view(ctx, text, &view) && module_has_prefix(&view, ".")) {
        if (JS_IsFunction(ctx, value))
            NodeModuleModule__onRequireExtensionModify(ctx, &name, module_loader_of_function(ctx, value), lk_peek(value));
        else
            NodeModuleModule__onRequireExtensionModifyNonFunction(ctx, &name);
    }
    JS_FreeValue(ctx, text);
    module_string_free(&name);
    lk_scope_close(runtime, mark);
    return !JS_HasException(ctx);
}

static JSValueConst module_extension_table(JSValueConst object)
{
    return WriteBarrier_get(&module_state(module_realm_of(object))->values[MODULE_EXTENSION_TABLE]);
}

static int module_extensions_get_own_property(JSContext *ctx, JSPropertyDescriptor *property, JSValueConst object, JSAtom key)
{
    return JS_GetOwnProperty(ctx, property, module_extension_table(object), key);
}

static int module_extensions_get_own_property_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *count, JSValueConst object)
{
    return JS_GetOwnPropertyNames(ctx, names, count, module_extension_table(object), JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK);
}

static int module_extensions_delete_property(JSContext *ctx, JSValueConst object, JSAtom key)
{
    if (!module_may_change_extensions(ctx))
        return 1;
    int deleted = JS_DeleteProperty(ctx, module_extension_table(object), key, 0);
    if (deleted > 0 && !module_extension_assigned(module_realm_of(object), key, JS_UNDEFINED))
        return -1;
    return deleted;
}

static int module_extensions_define_own_property(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    if (!module_may_change_extensions(ctx))
        return 1;
    if (!module_extension_assigned(module_realm_of(object), key, flags & JS_PROP_HAS_VALUE ? value : JS_UNDEFINED))
        return -1;
    return JS_DefineProperty(ctx, module_extension_table(object), key, value, getter, setter, flags);
}

static int module_extensions_set_property(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst receiver, int flags)
{
    if (!module_may_change_extensions(ctx))
        return 1;
    if (!module_extension_assigned(module_realm_of(object), key, value))
        return -1;
    JSValueConst table = module_extension_table(object);
    bool is_direct = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);
    return JS_SetPropertyInternal2(ctx, table, key, js_dup(value), is_direct ? table : receiver, flags);
}

static const JSClassExoticMethods module_extensions_methods = {
    .get_own_property = module_extensions_get_own_property,
    .get_own_property_names = module_extensions_get_own_property_names,
    .delete_property = module_extensions_delete_property,
    .define_own_property = module_extensions_define_own_property,
    .set_property = module_extensions_set_property,
};

JSValue lk_module_extensions(JSContext *ctx)
{
    static const struct {
        const char *name;
        LkHostFunction *function;
    } loaders[] = {
        { ".js", module_load_js_host },
        { ".json", module_load_json_host },
        { ".node", module_load_addon_host },
        { ".ts", module_load_ts_host },
        { ".cts", module_load_ts_host },
        { ".mjs", module_load_js_host },
        { ".mts", module_load_ts_host },
    };
    ModuleState *state = module_state(ctx);
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_EXTENSIONS])))
        return js_dup(WriteBarrier_get(&state->values[MODULE_EXTENSIONS]));
    JSValue table = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(table))
        return table;
    JSValue shared[countof(loaders)];
    bool succeeded = true;
    for (size_t i = 0; i < countof(loaders); i++) {
        shared[i] = JS_UNDEFINED;
        for (size_t j = 0; j < i; j++)
            if (loaders[j].function == loaders[i].function)
                shared[i] = shared[j];
        if (JS_IsUndefined(shared[i]))
            shared[i] = lk_new_host_function(ctx, "", 2, loaders[i].function, false);
        else
            shared[i] = js_dup(shared[i]);
        succeeded = succeeded && JS_DefinePropertyValueStr(ctx, table, loaders[i].name, js_dup(shared[i]), JS_PROP_C_W_E) >= 0;
    }
    for (size_t i = 0; i < countof(loaders); i++)
        JS_FreeValue(ctx, shared[i]);
    JSValue extensions = succeeded ? module_new_realm_object(ctx, module_classes(JS_GetRuntime(ctx))->extensions, JS_NULL) : JS_EXCEPTION;
    if (JS_IsException(extensions)) {
        JS_FreeValue(ctx, table);
        return extensions;
    }
    module_value_set(ctx, state, MODULE_EXTENSION_TABLE, table);
    module_value_set(ctx, state, MODULE_EXTENSIONS, js_dup(extensions));
    return extensions;
}

typedef enum ModuleField {
    MODULE_FIELD_COMPILE,
    MODULE_FIELD_CHILDREN,
    MODULE_FIELD_FILENAME,
    MODULE_FIELD_ID,
    MODULE_FIELD_LOADED,
    MODULE_FIELD_PARENT,
    MODULE_FIELD_PATH,
    MODULE_FIELD_PATHS,
} ModuleField;

static JSValue module_get_parent(JSContext *ctx, LkInstance *instance)
{
    if (!JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_OTHER_PARENT))))
        return js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_OTHER_PARENT)));
    if (JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PARENT)))) {
        JSValue parent = js_weakref_deref(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PARENT)), 0, NULL);
        if (!JS_IsUndefined(parent))
            return parent;
    }
    LkStringView id;
    if (!JS_IsString(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_ID))) || !lk_view(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_ID)), &id) || !module_is_text(&id, "."))
        return JS_UNDEFINED;
    module_slot_set(ctx, instance, MODULE_SLOT_OTHER_PARENT, JS_NULL);
    return JS_NULL;
}

static JSValue module_get_paths(JSContext *ctx, LkInstance *instance)
{
    if (JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PATHS)))) {
        BunString filename = lk_to_bun(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME)));
        JSValue paths = JS_HasException(ctx) ? JS_EXCEPTION : lk_dup(Resolver__nodeModulePathsJSValue(&filename, ctx, true));
        module_string_free(&filename);
        if (JS_IsException(paths))
            return paths;
        module_slot_set(ctx, instance, MODULE_SLOT_PATHS, paths);
    }
    return js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_PATHS)));
}

static JSValue module_get_field(JSContext *ctx, JSValueConst this_value, int field)
{
    LkInstance *instance = module_instance(ctx, this_value);
    if (!instance)
        return JS_UNDEFINED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue value = JS_UNDEFINED;
    switch (field) {
    case MODULE_FIELD_COMPILE:
        value = js_dup(JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_COMPILE))) ? WriteBarrier_get(&module_state(ctx)->values[MODULE_COMPILE]) : WriteBarrier_get(lk_slot(instance, MODULE_SLOT_COMPILE)));
        break;
    case MODULE_FIELD_CHILDREN:
        if (JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_CHILDREN)))) {
            JSValue children = JS_NewArray(ctx);
            if (JS_IsException(children)) {
                value = children;
                break;
            }
            module_slot_set(ctx, instance, MODULE_SLOT_CHILDREN, children);
        }
        module_native(instance)->are_children_exposed = true;
        value = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_CHILDREN)));
        break;
    case MODULE_FIELD_FILENAME:
        value = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_FILENAME)));
        break;
    case MODULE_FIELD_ID:
        value = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_ID)));
        break;
    case MODULE_FIELD_LOADED:
        value = js_bool(module_native(instance)->has_evaluated);
        break;
    case MODULE_FIELD_PARENT:
        value = module_get_parent(ctx, instance);
        break;
    case MODULE_FIELD_PATH:
        value = js_dup(WriteBarrier_get(lk_slot(instance, MODULE_SLOT_DIRNAME)));
        break;
    case MODULE_FIELD_PATHS:
        value = module_get_paths(ctx, instance);
        break;
    }
    lk_scope_close(runtime, mark);
    return value;
}

static JSValue module_set_field(JSContext *ctx, JSValueConst this_value, JSValueConst value, int field)
{
    LkInstance *instance = module_instance(ctx, this_value);
    if (!instance)
        return JS_UNDEFINED;
    static const uint8_t slots[] = {
        [MODULE_FIELD_COMPILE] = MODULE_SLOT_COMPILE,
        [MODULE_FIELD_CHILDREN] = MODULE_SLOT_CHILDREN,
        [MODULE_FIELD_FILENAME] = MODULE_SLOT_FILENAME,
        [MODULE_FIELD_ID] = MODULE_SLOT_ID,
        [MODULE_FIELD_PATH] = MODULE_SLOT_DIRNAME,
        [MODULE_FIELD_PATHS] = MODULE_SLOT_PATHS,
    };
    switch (field) {
    case MODULE_FIELD_LOADED:
        module_native(instance)->has_evaluated = JS_ToBool(ctx, value) > 0;
        break;
    case MODULE_FIELD_PARENT: {
        if (module_instance(ctx, value)) {
            if (!module_set_parent(ctx, instance, value))
                return JS_EXCEPTION;
            module_slot_set(ctx, instance, MODULE_SLOT_OTHER_PARENT, JS_UNINITIALIZED);
        } else {
            module_slot_set(ctx, instance, MODULE_SLOT_PARENT, JS_UNDEFINED);
            if (module_instance(ctx, WriteBarrier_get(lk_slot(instance, MODULE_SLOT_OTHER_PARENT))))
                module_slot_set(ctx, instance, MODULE_SLOT_OTHER_PARENT, JS_UNINITIALIZED);
        }
        break;
    }
    case MODULE_FIELD_FILENAME:
    case MODULE_FIELD_ID:
    case MODULE_FIELD_PATH: {
        JSValue text = JS_ToString(ctx, value);
        if (JS_IsException(text))
            return text;
        module_slot_set(ctx, instance, slots[field], text);
        break;
    }
    case MODULE_FIELD_CHILDREN:
        module_native(instance)->are_children_exposed = true;
        module_slot_set(ctx, instance, MODULE_SLOT_CHILDREN, js_dup(value));
        break;
    default:
        module_slot_set(ctx, instance, slots[field], js_dup(value));
        break;
    }
    return JS_UNDEFINED;
}

static const JSCFunctionListEntry module_prototype_fields[] = {
    JS_CGETSET_MAGIC_DEF2("_compile", module_get_field, module_set_field, MODULE_FIELD_COMPILE, JS_PROP_CONFIGURABLE),
    JS_CGETSET_MAGIC_DEF2("children", module_get_field, module_set_field, MODULE_FIELD_CHILDREN, JS_PROP_CONFIGURABLE),
    JS_CGETSET_MAGIC_DEF2("filename", module_get_field, module_set_field, MODULE_FIELD_FILENAME, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("id", module_get_field, module_set_field, MODULE_FIELD_ID, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("loaded", module_get_field, module_set_field, MODULE_FIELD_LOADED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("parent", module_get_field, module_set_field, MODULE_FIELD_PARENT, JS_PROP_CONFIGURABLE),
    JS_CGETSET_MAGIC_DEF2("path", module_get_field, module_set_field, MODULE_FIELD_PATH, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("paths", module_get_field, module_set_field, MODULE_FIELD_PATHS, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
};

bool lk_module_is_require_cache(JSRuntime *rt, JSClassID class_id)
{
    return class_id == module_classes(rt)->require_cache;
}

bool lk_module_is_module_class(JSRuntime *rt, JSClassID class_id)
{
    return class_id == module_classes(rt)->object->id;
}

bool lk_module_is_field_getter(JSValueConst getter)
{
    return JS_IsObject(getter) && js_class_of(JS_VALUE_GET_OBJ(getter)) == JS_CLASS_C_FUNCTION
        && js_fields(JS_VALUE_GET_OBJ(getter), cfunc).c_function.getter_magic == module_get_field;
}

JSValue lk_module_prototype(JSContext *ctx)
{
    ModuleState *state = module_state(ctx);
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_OBJECT_PROTOTYPE])))
        return js_dup(WriteBarrier_get(&state->values[MODULE_OBJECT_PROTOTYPE]));
    JSValue prototype = JS_NewObject(ctx);
    JSValue compile = JS_IsException(prototype) ? prototype : lk_new_host_function(ctx, "_compile", 2, module_compile_host, false);
    if (JS_IsException(compile) || JS_SetPropertyFunctionList(ctx, prototype, module_prototype_fields, countof(module_prototype_fields)) < 0) {
        JS_FreeValue(ctx, compile);
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    module_value_set(ctx, state, MODULE_COMPILE, compile);
    module_value_set(ctx, state, MODULE_OBJECT_PROTOTYPE, js_dup(prototype));
    return prototype;
}

JSValue lk_module_compile_function(JSContext *ctx)
{
    JSValue prototype = lk_module_prototype(ctx);
    if (JS_IsException(prototype))
        return prototype;
    JS_FreeValue(ctx, prototype);
    return js_dup(WriteBarrier_get(&module_state(ctx)->values[MODULE_COMPILE]));
}

enum {
    MODULE_REQUIRE_FIELD_CACHE,
    MODULE_REQUIRE_FIELD_EXTENSIONS,
    MODULE_REQUIRE_FIELD_MAIN,
};

static JSValue module_get_require_field(JSContext *ctx, JSValueConst this_value, int field)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue value;
    if (field == MODULE_REQUIRE_FIELD_CACHE)
        value = lk_module_require_cache(ctx);
    else if (field == MODULE_REQUIRE_FIELD_EXTENSIONS)
        value = lk_module_extensions(ctx);
    else {
        LkValue main = module_main_path(ctx);
        value = main == LK_EMPTY ? JS_EXCEPTION : module_map_get(ctx, module_require_map(ctx, module_state(ctx)), lk_decode(main));
    }
    lk_scope_close(runtime, mark);
    return value;
}

static JSValue module_set_require_field(JSContext *ctx, JSValueConst this_value, JSValueConst value, int field)
{
    if (!JS_IsObject(this_value) || field == MODULE_REQUIRE_FIELD_MAIN)
        return JS_UNDEFINED;
    const char *name = field == MODULE_REQUIRE_FIELD_CACHE ? "cache" : "extensions";
    return JS_DefinePropertyValueStr(ctx, this_value, name, js_dup(value), JS_PROP_C_W_E) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static const JSCFunctionListEntry module_require_fields[] = {
    JS_CGETSET_MAGIC_DEF2("cache", module_get_require_field, module_set_require_field, MODULE_REQUIRE_FIELD_CACHE, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("extensions", module_get_require_field, module_set_require_field, MODULE_REQUIRE_FIELD_EXTENSIONS, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("main", module_get_require_field, module_set_require_field, MODULE_REQUIRE_FIELD_MAIN, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE),
};

static bool module_make_require_functions(JSContext *ctx, ModuleState *state)
{
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_REQUIRE])))
        return true;
    JSValue resolve = lk_new_host_function(ctx, "resolve", 1, module_resolve_host, false);
    JSValue require = lk_new_host_function(ctx, "require", 1, module_require_host, false);
    if (!JS_IsException(require))
        ((LkHostFunctionData *)JS_GetOpaque(require, lk_runtime(ctx)->host_function_class))->is_anonymous_in_stacks = true;
    JSValue resolve_prototype = JS_NewObjectProto(ctx, ctx->function_proto);
    JSValue require_prototype = JS_NewObjectProto(ctx, ctx->function_proto);
    bool succeeded = !JS_IsException(resolve) && !JS_IsException(require) && !JS_IsException(resolve_prototype) && !JS_IsException(require_prototype)
        && JS_DefinePropertyValueStr(ctx, resolve_prototype, "paths", lk_new_host_function(ctx, "paths", 1, module_resolve_paths_host, false), JS_PROP_C_W_E) >= 0
        && JS_DefinePropertyValue(ctx, resolve_prototype, JS_ATOM_Symbol_toStringTag, JS_NewString(ctx, "resolve"), JS_PROP_CONFIGURABLE) >= 0
        && JS_SetPropertyFunctionList(ctx, require_prototype, module_require_fields, countof(module_require_fields)) >= 0
        && JS_DefinePropertyValue(ctx, require_prototype, JS_ATOM_resolve, js_dup(resolve), JS_PROP_C_W_E) >= 0
        && JS_SetPrototype(ctx, resolve, resolve_prototype) >= 0
        && JS_SetPrototype(ctx, require, require_prototype) >= 0;
    if (!JS_IsException(resolve_prototype))
        JS_FreeValue(ctx, resolve_prototype);
    if (!JS_IsException(require_prototype))
        JS_FreeValue(ctx, require_prototype);
    if (succeeded) {
        module_value_set(ctx, state, MODULE_RESOLVE, resolve);
        module_value_set(ctx, state, MODULE_REQUIRE, require);
        return true;
    }
    if (!JS_IsException(resolve))
        JS_FreeValue(ctx, resolve);
    if (!JS_IsException(require))
        JS_FreeValue(ctx, require);
    return false;
}

/// One more function that does what the `require` of a module does, for `diagnostics_channel` to call
/// whatever `Module.prototype.require` has become.
LkValue createOriginalRequireFunction(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "require", 1, module_overridable_require_host, false));
}

JSValue lk_module_overridable_require(JSContext *ctx)
{
    ctx = lk_context_host(ctx);
    ModuleState *state = module_state(ctx);
    if (JS_IsUninitialized(WriteBarrier_get(&module_settings(ctx)[MODULE_OVERRIDABLE_REQUIRE]))) {
        JSValue function = lk_new_host_function(ctx, "require", 1, module_overridable_require_host, false);
        if (JS_IsException(function))
            return function;
        module_value_set(ctx, state, MODULE_OVERRIDABLE_REQUIRE, function);
    }
    return js_dup(WriteBarrier_get(&module_settings(ctx)[MODULE_OVERRIDABLE_REQUIRE]));
}

void lk_module_set_constructor_prototype(JSContext *ctx, JSValueConst prototype)
{
    module_value_set(ctx, module_state(lk_context_host(ctx)), MODULE_CONSTRUCTOR_PROTOTYPE, js_dup(prototype));
}

void lk_module_set_resolve_filename(JSContext *ctx, JSValueConst function)
{
    module_value_set(ctx, module_state(lk_context_host(ctx)), MODULE_RESOLVE_FILENAME, js_dup(function));
}

bool lk_module_set_wrapper(JSContext *ctx, JSValueConst start, JSValueConst end)
{
    LkStringView before;
    LkStringView after;
    JSValue first = JS_ToString(ctx, start);
    JSValue second = JS_IsException(first) ? first : JS_ToString(ctx, end);
    bool succeeded = !JS_IsException(second) && lk_view(ctx, first, &before) && lk_view(ctx, second, &after);
    bool is_default = succeeded && module_is_text(&before, MODULE_WRAPPER_START) && module_is_text(&after, MODULE_WRAPPER_END);
    if (succeeded && !is_default && module_refuses_strings(ctx))
        succeeded = false;
    if (succeeded) {
        ModuleState *state = module_state(lk_context_host(ctx));
        module_value_set(ctx, state, MODULE_WRAPPER_BEFORE, is_default ? JS_UNDEFINED : js_dup(first));
        module_value_set(ctx, state, MODULE_WRAPPER_AFTER, is_default ? JS_UNDEFINED : js_dup(second));
    }
    if (!JS_IsException(second))
        JS_FreeValue(ctx, second);
    if (!JS_IsException(first))
        JS_FreeValue(ctx, first);
    return succeeded;
}

static LkInstance *module_meta_instance(JSContext *ctx, JSValueConst value)
{
    return lk_instance_of(value, module_classes(JS_GetRuntime(ctx))->meta);
}

/// What reads of an `import.meta` go on to after its own properties. A script sees no prototype on it, as in JavaScriptCore,
/// until it gives it one. The caller owns the value. Each `import.meta` in a chain of prototypes takes native stack, so this
/// is where a chain that is too long ends with an exception.
static JSValue module_meta_above(JSContext *ctx, JSValueConst object)
{
    if (js_check_stack_overflow(JS_GetRuntime(ctx), 0))
        return JS_ThrowStackOverflow(ctx);
    JSObject *prototype = js_proto_of(JS_VALUE_GET_OBJ(object));
    return js_dup(prototype ? JS_MKPTR(JS_TAG_OBJECT, prototype) : WriteBarrier_get(lk_slot(module_meta_instance(ctx, object), MODULE_META_ABOVE)));
}

static int module_meta_has(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    if (js_has_own(JS_VALUE_GET_OBJ(object), atom))
        return true;
    JSValue above = module_meta_above(ctx, object);
    if (JS_IsException(above))
        return -1;
    int result = JS_HasProperty(ctx, above, atom);
    JS_FreeValue(ctx, above);
    return result;
}

static JSValue module_meta_get(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst receiver)
{
    JSValue above = module_meta_above(ctx, object);
    if (JS_IsException(above))
        return above;
    JSValue value = JS_GetPropertyInternal(ctx, above, atom, receiver, false);
    JS_FreeValue(ctx, above);
    return value;
}

static const JSClassExoticMethods module_meta_methods = {
    .has_property = module_meta_has,
    .get_property = module_meta_get,
};

static JSValue module_meta_url(JSContext *ctx, JSValueConst key)
{
    LkStringView view;
    if (!lk_view(ctx, key, &view))
        return JS_EXCEPTION;
    int64_t query = module_index_of(&view, '?');
    JSValue path = query < 0 ? js_dup(key) : module_substring(ctx, key, 0, query);
    BunString file = lk_to_bun(ctx, path);
    JS_FreeValue(ctx, path);
    BunString href = URL__getFileURLString(&file);
    module_string_free(&file);
    LkUrl url;
    if (query < 0 || !URL__fromString(&url, &href, NULL))
        return module_string_take(ctx, &href);
    module_string_free(&href);
    lk_view(ctx, key, &view);
    const uint8_t *characters = (const uint8_t *)view.characters + (query + 1) * (view.is_16_bit ? 2 : 1);
    EncodedSlice search = {
        (const unsigned char *)((uintptr_t)characters | (view.is_16_bit ? LK_SLICE_UTF16 : 0)),
        view.length - query - 1,
    };
    URL__setQuery(&url, &search);
    href = URL__href(&url);
    URL__deinit(&url);
    return module_string_take(ctx, &href);
}

static JSValue module_meta_text(JSContext *ctx, LkInstance *instance, ModuleMetaSlot slot)
{
    if (!JS_IsUndefined(WriteBarrier_get(lk_slot(instance, slot))))
        return js_dup(WriteBarrier_get(lk_slot(instance, slot)));
    JSValue value;
    if (slot == MODULE_META_URL) {
        value = module_meta_url(ctx, WriteBarrier_get(lk_slot(instance, MODULE_META_KEY)));
    } else if (slot == MODULE_META_PATH) {
        JSValue url = module_meta_text(ctx, instance, MODULE_META_URL);
        if (JS_IsException(url))
            return url;
        BunString href = lk_to_bun(ctx, url);
        JS_FreeValue(ctx, url);
        BunString path = URL__pathFromFileURL(&href);
        module_string_free(&href);
        value = module_string_take(ctx, &path);
    } else {
        JSValue path = module_meta_text(ctx, instance, MODULE_META_PATH);
        LkStringView view;
        if (JS_IsException(path) || !lk_view(ctx, path, &view))
            return JS_EXCEPTION;
        size_t end = view.length;
        bool ends_with_separator = end && module_unit(&view, end - 1) == MODULE_SEPARATOR;
        int64_t index = module_last_index_of(&view, MODULE_SEPARATOR, end - ends_with_separator);
        if (slot == MODULE_META_FILE)
            value = module_substring(ctx, path, index + 1, end);
        else
            value = module_substring(ctx, path, 0, ends_with_separator ? end - 1 : index < 0 ? (int64_t)end : index);
        JS_FreeValue(ctx, path);
    }
    if (!JS_IsException(value))
        lk_instance_set_slot(lk_runtime(ctx), instance, slot, js_dup(value));
    return value;
}

enum {
    MODULE_META_FIELD_ENV = MODULE_META_COUNT,
    MODULE_META_FIELD_MAIN,
};

static JSValue module_meta_env(JSContext *ctx)
{
    if (!isBunTest)
        return lk_process_env(ctx);
    ModuleState *state = module_state(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_META_ENV]))) {
        JSValue env = module_new_realm_object(ctx, module_classes(JS_GetRuntime(ctx))->env, ctx->class_proto[JS_CLASS_OBJECT]);
        if (JS_IsException(env))
            return env;
        lk_runtime(ctx)->module_env_class = module_classes(JS_GetRuntime(ctx))->env;
        module_value_set(ctx, state, MODULE_META_ENV, env);
    }
    return js_dup(WriteBarrier_get(&state->values[MODULE_META_ENV]));
}

static JSValue module_get_meta_field(JSContext *ctx, JSValueConst this_value, int field)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_meta_instance(ctx, this_value);
    JSValue value = JS_UNDEFINED;
    if (field == MODULE_META_FIELD_ENV) {
        value = module_meta_env(ctx);
    } else if (instance && field == MODULE_META_FIELD_MAIN) {
        value = JS_FALSE;
        ModuleState *state = module_state(ctx);
        if (module_has_own_main(ctx, state)) {
            value = js_bool(JS_IsStrictEqual(ctx, WriteBarrier_get(lk_slot(instance, MODULE_META_KEY)), WriteBarrier_get(&state->values[MODULE_GRAPH_MAIN])));
        } else if (Bun__isMainThreadVM()) {
            LkValue main = BunObject_getter_main(ctx);
            JSValue path = main == LK_EMPTY ? JS_EXCEPTION : module_meta_text(ctx, instance, MODULE_META_PATH);
            value = JS_IsException(path) ? path : js_bool(JS_IsStrictEqual(ctx, path, lk_decode(main)));
            JS_FreeValue(ctx, path);
        }
    } else if (instance && field == MODULE_META_REQUIRE) {
        if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, field)))) {
            JSValue path = module_meta_text(ctx, instance, MODULE_META_PATH);
            JSValue require = JS_IsException(path) ? path : lk_module_create_require(ctx, path);
            if (!JS_IsException(path))
                JS_FreeValue(ctx, path);
            if (JS_IsException(require))
                value = require;
            else
                lk_instance_set_slot(lk_runtime(ctx), instance, field, require);
        }
        if (!JS_IsException(value))
            value = js_dup(WriteBarrier_get(lk_slot(instance, field)));
    } else if (instance) {
        value = module_meta_text(ctx, instance, field);
    }
    lk_scope_close(runtime, mark);
    return value;
}

static JSValue module_first_of_paths(JSContext *ctx, JSValueConst value)
{
    if (!JS_IsObject(value))
        return js_dup(value);
    JSValue paths = JS_GetPropertyStr(ctx, value, "paths");
    if (JS_IsException(paths))
        return paths;
    JSValue first = js_dup(value);
    int64_t length = 0;
    if (JS_IsArray(paths) && JS_GetLength(ctx, paths, &length) >= 0 && length > 0) {
        JS_FreeValue(ctx, first);
        first = JS_GetPropertyUint32(ctx, paths, 0);
    }
    JS_FreeValue(ctx, paths);
    return first;
}

static JSValue module_path_of_meta(JSContext *ctx, JSValueConst this_value)
{
    JSValue path = JS_GetPropertyStr(ctx, this_value, "path");
    if (JS_IsException(path) || JS_IsString(path))
        return path;
    JS_FreeValue(ctx, path);
    return JS_UNDEFINED;
}

static LkValue module_meta_resolve_sync_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst this_value = lk_decode(frame->this_value);
    JSValueConst specifier = module_argument(frame, 0);
    if (JS_IsUndefined(specifier) || JS_IsNull(specifier))
        return module_returned(ctx, JS_ThrowTypeError(ctx, "expects a string"));
    bool is_esm = true;
    JSValue from = JS_UNDEFINED;
    if (frame->argc > 1) {
        if (JS_IsBool(module_argument(frame, 2)))
            is_esm = JS_ToBool(ctx, module_argument(frame, 2));
        if (JS_IsBool(module_argument(frame, 1)))
            is_esm = JS_ToBool(ctx, module_argument(frame, 1));
        else
            from = module_first_of_paths(ctx, module_argument(frame, 1));
        if (JS_IsException(from))
            return LK_EMPTY;
        if (!JS_IsString(from)) {
            JS_FreeValue(ctx, from);
            from = JS_IsString(this_value) ? js_dup(this_value) : JS_UNDEFINED;
        }
    } else if (JS_IsString(this_value)) {
        from = js_dup(this_value);
    } else if (!JS_IsObject(this_value)) {
        return module_returned(ctx, JS_ThrowTypeError(ctx, "import.meta.resolveSync must be bound to an import.meta object"));
    } else {
        from = module_path_of_meta(ctx, this_value);
        if (JS_IsException(from))
            return LK_EMPTY;
    }
    JSValue resolved = module_resolve_virtual(ctx, specifier, from);
    if (JS_IsUndefined(resolved))
        resolved = module_resolved_or_thrown(ctx, Bun__resolveSync(ctx, lk_peek(specifier), lk_peek(from), is_esm, false));
    JS_FreeValue(ctx, from);
    return module_returned(ctx, resolved);
}

static JSValue module_file_url_or_same(JSContext *ctx, JSValue value)
{
    LkStringView view;
    if (JS_IsException(value) || !lk_view(ctx, value, &view) || !module_is_absolute(&view))
        return value;
    BunString path = lk_to_bun(ctx, value);
    JS_FreeValue(ctx, value);
    BunString url = URL__getFileURLString(&path);
    module_string_free(&path);
    return module_string_take(ctx, &url);
}

static JSValue module_join_url(JSContext *ctx, const BunString *specifier, const BunString *from)
{
    JSValue text = lk_from_bun(ctx, from);
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, text, &view))
        return JS_EXCEPTION;
    BunString base = module_has_prefix(&view, "file://") ? lk_to_bun(ctx, text) : URL__getFileURLString(from);
    JS_FreeValue(ctx, text);
    LkUrl url;
    if (!URL__fromString(&url, &base, NULL)) {
        module_string_free(&base);
        return JS_ThrowTypeError(ctx, "`parent` is not a valid Filepath / URL");
    }
    URL__deinit(&url);
    BunString joined = URL__getHrefJoin(&base, specifier, false);
    module_string_free(&base);
    return module_string_take(ctx, &joined);
}

static JSValue module_meta_resolve(JSContext *ctx, JSValueConst text, JSValueConst from)
{
    LkStringView view;
    if (!lk_view(ctx, text, &view))
        return JS_EXCEPTION;
    bool is_path = module_has_prefix(&view, "./") || module_has_prefix(&view, "../") || module_has_prefix(&view, "/") || module_has_prefix(&view, "file://");
#ifdef _WIN32
    is_path = is_path || module_has_prefix(&view, ".\\") || module_has_prefix(&view, "..\\") || module_has_prefix(&view, "\\");
#endif
    if (!is_path && (module_has_prefix(&view, "node:") || module_has_prefix(&view, "bun:")))
        return js_dup(text);
    BunString specifier = lk_to_bun(ctx, text);
    BunString importer = lk_to_bun(ctx, from);
    BunString query = { 0 };
    ModuleStringResult result = { 0 };
    JSValue resolved = JS_UNINITIALIZED;
    if (!is_path)
        Bun__importMetaResolve(&result, ctx, &specifier, &importer, &query);
    else if ((!Bun__hasPlugins(ctx) || !Bun__resolveWithOnResolve(&result, ctx, &specifier, &importer, &query)) && !JS_HasException(ctx))
        resolved = module_join_url(ctx, &specifier, &importer);
    module_string_free(&importer);
    module_string_free(&specifier);
    if (JS_HasException(ctx))
        resolved = JS_EXCEPTION;
    if (JS_IsUninitialized(resolved)) {
        if (!result.success)
            resolved = JS_Throw(ctx, lk_dup(result.result.error));
        else
            resolved = module_file_url_or_same(ctx, lk_from_bun(ctx, &result.result.value));
        if (!module_string_is_empty(&query))
            resolved = JS_ConcatString(ctx, resolved, lk_from_bun(ctx, &query));
    }
    if (result.success)
        module_string_free(&result.result.value);
    module_string_free(&query);
    return resolved;
}

static LkValue module_meta_resolve_host(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst this_value = lk_decode(frame->this_value);
    JSValue specifier = JS_ToString(ctx, module_argument(frame, 0));
    if (JS_IsException(specifier))
        return LK_EMPTY;
    JSValue from = module_first_of_paths(ctx, module_argument(frame, 1));
    if (!JS_IsException(from) && !JS_IsString(from)) {
        JS_FreeValue(ctx, from);
        from = JS_IsObject(this_value) ? module_path_of_meta(ctx, this_value) : JS_UNDEFINED;
        if (JS_IsUndefined(from))
            from = JS_ThrowTypeError(ctx, "import.meta.resolve must be bound to an import.meta object");
    }
    JSValue resolved = JS_IsException(from) ? from : module_meta_resolve(ctx, specifier, from);
    if (!JS_IsException(from))
        JS_FreeValue(ctx, from);
    JS_FreeValue(ctx, specifier);
    return module_returned(ctx, resolved);
}

static const JSCFunctionListEntry module_meta_fields[] = {
    JS_CGETSET_MAGIC_DEF2("dir", module_get_meta_field, NULL, MODULE_META_DIR, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("dirname", module_get_meta_field, NULL, MODULE_META_DIR, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("env", module_get_meta_field, NULL, MODULE_META_FIELD_ENV, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("file", module_get_meta_field, NULL, MODULE_META_FILE, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("filename", module_get_meta_field, NULL, MODULE_META_PATH, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("main", module_get_meta_field, NULL, MODULE_META_FIELD_MAIN, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("path", module_get_meta_field, NULL, MODULE_META_PATH, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("require", module_get_meta_field, NULL, MODULE_META_REQUIRE, JS_PROP_ENUMERABLE),
    JS_CGETSET_MAGIC_DEF2("url", module_get_meta_field, NULL, MODULE_META_URL, JS_PROP_ENUMERABLE),
};

static bool module_make_meta_prototype(JSContext *ctx, ModuleState *state)
{
    if (!JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_META_PROTOTYPE])))
        return true;
    JSValue prototype = JS_NewObject(ctx);
    bool succeeded = !JS_IsException(prototype)
        && JS_SetPropertyFunctionList(ctx, prototype, module_meta_fields, countof(module_meta_fields)) >= 0
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_resolve, lk_new_host_function(ctx, "resolve", 0, module_meta_resolve_host, false), JS_PROP_WRITABLE | JS_PROP_ENUMERABLE) >= 0
        && JS_DefinePropertyValueStr(ctx, prototype, "resolveSync", lk_new_host_function(ctx, "resolveSync", 0, module_meta_resolve_sync_host, false), JS_PROP_WRITABLE | JS_PROP_ENUMERABLE) >= 0
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_toStringTag, JS_NewString(ctx, "ImportMeta"), JS_PROP_CONFIGURABLE) >= 0;
    if (!succeeded) {
        if (!JS_IsException(prototype))
            JS_FreeValue(ctx, prototype);
        return false;
    }
    module_value_set(ctx, state, MODULE_META_PROTOTYPE, prototype);
    return true;
}

JSValue lk_module_import_meta(JSContext *ctx, JSValueConst key)
{
    ModuleState *state = module_state(ctx);
    if (!module_make_meta_prototype(ctx, state))
        return JS_EXCEPTION;
    JSValue meta = lk_instance_create(ctx, module_classes(JS_GetRuntime(ctx))->meta, JS_NULL, NULL);
    if (!JS_IsException(meta)) {
        LkInstance *instance = module_meta_instance(ctx, meta);
        lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_META_KEY, js_dup(key));
        lk_instance_set_slot(lk_runtime(ctx), instance, MODULE_META_ABOVE, js_dup(WriteBarrier_get(&state->values[MODULE_META_PROTOTYPE])));
    }
    return meta;
}

static const char *const module_vite_names[] = { "BASE_URL", "MODE", "DEV", "PROD", "SSR" };

static int module_vite_variable(JSContext *ctx, JSAtom key)
{
    if (module_is_symbol(ctx, key))
        return -1;
    const char *name = JS_AtomToCString(ctx, key);
    int found = -1;
    for (int i = 0; name && i < (int)countof(module_vite_names); i++)
        if (strcmp(name, module_vite_names[i]) == 0)
            found = i;
    JS_FreeCString(ctx, name);
    return found;
}

static JSValue module_vite_default(JSContext *ctx, int variable)
{
    if (variable == 0)
        return JS_NewString(ctx, "/");
    if (variable == 1)
        return JS_NewString(ctx, "test");
    if (variable == 4) {
        JSAtom document = JS_NewAtom(ctx, "document");
        int exists = JS_HasProperty(ctx, ctx->global_obj, document);
        JS_FreeAtom(ctx, document);
        return exists < 0 ? JS_EXCEPTION : js_bool(!exists);
    }
    EncodedSlice name = { (const unsigned char *)"NODE_ENV", 8 };
    EncodedSlice value = { 0 };
    bool is_production = Bun__getEnvValue(ctx, &name, &value) && value.len == 10
        && memcmp((const void *)((uintptr_t)value.ptr & LK_SLICE_POINTER), "production", 10) == 0;
    return js_bool(variable == 2 ? !is_production : is_production);
}

static JSValue module_env_target(JSContext *ctx, JSValueConst object)
{
    if (js_check_stack_overflow(JS_GetRuntime(ctx), 0))
        return JS_ThrowStackOverflow(ctx);
    JSValue process = JS_GetPropertyStr(ctx, ctx->global_obj, "process");
    JSValue env = JS_IsObject(process) ? JS_GetPropertyStr(ctx, process, "env") : JS_UNDEFINED;
    if (JS_IsException(process))
        return process;
    JS_FreeValue(ctx, process);
    if (JS_IsException(env) || (JS_IsObject(env) && JS_GetClassID(env) != JS_GetClassID(object)))
        return env;
    JS_FreeValue(ctx, env);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    env = lk_process_env(ctx);
    lk_scope_close(runtime, mark);
    return env;
}

static int module_env_get_own_property(JSContext *caller, JSPropertyDescriptor *property, JSValueConst object, JSAtom key)
{
    JSContext *ctx = module_realm_of(object);
    JSValue env = module_env_target(ctx, object);
    if (JS_IsException(env))
        return -1;
    JSPropertyDescriptor own;
    int exists = JS_GetOwnProperty(ctx, &own, env, key);
    int flags = JS_PROP_C_W_E;
    JSValue value = JS_UNDEFINED;
    if (exists > 0) {
        flags = own.flags & JS_PROP_GETSET ? (own.flags & (JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE)) | JS_PROP_WRITABLE : own.flags & JS_PROP_C_W_E;
        value = own.flags & JS_PROP_GETSET ? JS_GetProperty(ctx, env, key) : js_dup(own.value);
        js_free_desc(ctx, &own);
        if (JS_IsException(value))
            exists = -1;
        else if (JS_IsFunction(ctx, value))
            exists = 0;
    }
    JS_FreeValue(ctx, env);
    if (exists < 0)
        return -1;
    int variable = module_vite_variable(ctx, key);
    if (!exists) {
        JS_FreeValue(ctx, value);
        if (variable < 0)
            return 0;
        flags = JS_PROP_C_W_E;
        value = module_vite_default(ctx, variable);
        if (JS_IsException(value))
            return -1;
    } else if (variable >= 2) {
        value = js_bool(JS_ToBoolFree(ctx, value) > 0);
    }
    if (property)
        *property = (JSPropertyDescriptor){ .flags = flags, .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED };
    else
        JS_FreeValue(ctx, value);
    return 1;
}

static int module_env_get_own_property_names(JSContext *caller, JSPropertyEnum **names, uint32_t *count, JSValueConst object)
{
    JSContext *ctx = module_realm_of(object);
    JSValue env = module_env_target(ctx, object);
    if (JS_IsException(env))
        return -1;
    JSPropertyEnum *own = NULL;
    uint32_t length = 0;
    int result = JS_GetOwnPropertyNames(ctx, &own, &length, env, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK);
    JS_FreeValue(ctx, env);
    if (result < 0)
        return -1;
    JSPropertyEnum *all = js_realloc(ctx, own, sizeof(*all) * (length + countof(module_vite_names)));
    if (!all) {
        js_free_prop_enum(ctx, own, length);
        return -1;
    }
    for (size_t i = 0; i < countof(module_vite_names); i++) {
        JSAtom name = JS_NewAtom(ctx, module_vite_names[i]);
        bool is_listed = false;
        for (uint32_t j = 0; j < length; j++)
            is_listed = is_listed || all[j].atom == name;
        if (is_listed)
            JS_FreeAtom(ctx, name);
        else
            all[length++] = (JSPropertyEnum){ .is_enumerable = true, .atom = name };
    }
    *names = all;
    *count = length;
    return 0;
}

static int module_env_delete_property(JSContext *caller, JSValueConst object, JSAtom key)
{
    JSContext *ctx = module_realm_of(object);
    JSValue env = module_env_target(ctx, object);
    int result = JS_IsException(env) ? -1 : JS_DeleteProperty(ctx, env, key, 0);
    JS_FreeValue(ctx, env);
    return result;
}

static int module_env_define_own_property(JSContext *caller, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    JSContext *ctx = module_realm_of(object);
    JSValue env = module_env_target(ctx, object);
    int result = JS_IsException(env) ? -1 : JS_DefineProperty(ctx, env, key, value, getter, setter, flags);
    JS_FreeValue(ctx, env);
    return result;
}

/// The last steps of OrdinarySet: the property is written to the receiver.
static int module_env_set_on_receiver(JSContext *ctx, JSValueConst receiver, JSAtom key, JSValueConst value, int flags)
{
    if (!JS_IsObject(receiver))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "not an object");
    int throws = flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT);
    JSPropertyDescriptor own;
    int exists = JS_GetOwnProperty(ctx, &own, receiver, key);
    if (exists < 0)
        return -1;
    if (!exists)
        return JS_DefinePropertyValue(ctx, receiver, key, js_dup(value), JS_PROP_C_W_E | throws);
    bool is_fixed = (own.flags & JS_PROP_GETSET) || !(own.flags & JS_PROP_WRITABLE);
    js_free_desc(ctx, &own);
    if (is_fixed)
        return JS_ThrowTypeErrorReadOnly(ctx, flags, key);
    return JS_DefineProperty(ctx, receiver, key, value, JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_VALUE | throws);
}

/// Whether `env` is the object that `process.env` is at the start, not one that the program has put there.
static bool module_env_is_of_the_process(JSContext *ctx, JSValueConst env)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue own = lk_process_env(ctx);
    lk_scope_close(runtime, mark);
    bool is_it = JS_IsObject(own) && JS_VALUE_GET_PTR(own) == JS_VALUE_GET_PTR(env);
    JS_FreeValue(ctx, own);
    return is_it;
}

/// A write to the view itself is a write to `process.env`. A write to an object that inherits from the view stays on that
/// object. If that object is the `process.env` of the process, Bun's `ImportMetaEnv` and `process.env` hand the write to each other until the
/// stack ends, so it is a `RangeError` here as well.
static int module_env_set_property(JSContext *caller, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst receiver, int flags)
{
    JSContext *ctx = module_realm_of(object);
    JSValue env = module_env_target(ctx, object);
    if (JS_IsException(env))
        return -1;
    int result;
    if (JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object)) {
        JSValue stored = module_vite_variable(ctx, key) >= 2 ? JS_NewString(ctx, JS_ToBool(ctx, value) > 0 ? "1" : "") : js_dup(value);
        result = JS_IsException(stored) ? -1 : JS_SetProperty(ctx, env, key, stored);
    } else if (JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(env) && module_env_is_of_the_process(ctx, env)) {
        JS_ThrowStackOverflow(caller);
        result = -1;
    } else {
        JSPropertyDescriptor own;
        int exists = module_env_get_own_property(caller, &own, object, key);
        if (exists < 0) {
            result = -1;
        } else if (exists) {
            bool is_writable = own.flags & JS_PROP_WRITABLE;
            js_free_desc(caller, &own);
            result = is_writable ? module_env_set_on_receiver(caller, receiver, key, value, flags) : JS_ThrowTypeErrorReadOnly(caller, flags, key);
        } else {
            JSValue above = JS_GetPrototype(caller, object);
            if (JS_IsException(above))
                result = -1;
            else if (JS_IsObject(above))
                result = JS_SetPropertyInternal2(caller, above, key, js_dup(value), receiver, flags);
            else
                result = module_env_set_on_receiver(caller, receiver, key, value, flags);
            JS_FreeValue(caller, above);
        }
    }
    JS_FreeValue(ctx, env);
    return result;
}

/// `ImportMetaEnv` cannot be frozen, sealed or made non-extensible.
static int module_env_prevent_extensions(JSContext *ctx, JSValueConst object)
{
    return false;
}

static const JSClassExoticMethods module_env_methods = {
    .get_own_property = module_env_get_own_property,
    .get_own_property_names = module_env_get_own_property_names,
    .delete_property = module_env_delete_property,
    .define_own_property = module_env_define_own_property,
    .set_property = module_env_set_property,
    .prevent_extensions = module_env_prevent_extensions,
};
