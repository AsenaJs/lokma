/// The C++ interface of V8 for addons, on quickjs-ng: the isolate, handles, globals, modules and the functions of `node`.
///
/// Ports `src/jsc/bindings/v8/` of Bun: `V8Isolate.cpp`, `V8HandleScope.cpp`, `V8EscapableHandleScopeBase.cpp`,
/// `v8_api_internal.cpp`, `v8_internal.cpp`, `node.cpp` and `shim/{Handle,HandleScopeBuffer,GlobalInternals,Map}.cpp`.
/// The functions have the names that a C++ compiler gives those of the headers. `v8.h` has the layouts.

#include "v8.h"

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

void *Bun__VirtualMachine__uvLoop(void *bun_vm);
const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context);
bool lk_error_throw_site(JSContext *ctx, JSValueConst error, const JSFunctionBytecode **code, int *line, int *column);
void Bun__napi_suppress_crash_on_abort_if_desired(void);

enum {
    V8_KIND_NULL = 3,
    V8_KIND_UNDEFINED = 4,
    V8_KIND_FALSE = 98,
    V8_KIND_TRUE = 99,
    V8_KIND_HOLE = 5,
};

enum {
    V8_MOST_SLOTS = 1 << 26,
    V8_FEWEST_SLOTS = 1 << 16,
    V8_CELLS_PER_BLOCK = 256,
    V8_DROPPED_LIMIT = 1024,
};

enum {
    V8_WEAK_WITH_PARAMETER,
    V8_WEAK_WITH_INTERNAL_FIELDS,
};

#define V8_MAP(number) { .map = (const char *)&v8_object_map + 1, .unused = 0xaaaaaaaa, .type = number }

const V8Map v8_object_map = V8_MAP(V8_TYPE_OBJECT);
const V8Map v8_string_map = V8_MAP(V8_TYPE_STRING);
const V8Map v8_context_map = V8_MAP(V8_TYPE_CONTEXT);
const V8Map v8_number_map = V8_MAP(V8_TYPE_NUMBER);
const V8Map v8_oddball_map = V8_MAP(V8_TYPE_ODDBALL);

#define V8_ODDBALL(which, bits)                                                                      \
    {                                                                                               \
        .cell = { .map = (const char *)&v8_oddball_map + 1, .value = bits, .is_held = true },       \
        .kind = (V8Address)which << 32                                                              \
    }

static const V8Oddball v8_undefined = V8_ODDBALL(V8_KIND_UNDEFINED, LK_UNDEFINED);
static const V8Oddball v8_null = V8_ODDBALL(V8_KIND_NULL, LK_NULL);
static const V8Oddball v8_true = V8_ODDBALL(V8_KIND_TRUE, LK_TRUE);
static const V8Oddball v8_false = V8_ODDBALL(V8_KIND_FALSE, LK_FALSE);
static const V8Oddball v8_hole = V8_ODDBALL(V8_KIND_HOLE, LK_UNDEFINED);

static _Noreturn void v8_fatal(const char *message)
{
    fprintf(stderr, "FATAL ERROR: %s\n", message);
    fflush(stderr);
    Bun__napi_suppress_crash_on_abort_if_desired();
    abort();
}

static bool v8_is_map(const V8Cell *cell, const V8Map *map)
{
    return cell->map == (const char *)map + 1;
}

/// The counted cell that a word names. Null for a small integer, an oddball and a context.
static V8Cell *v8_cell_of(V8Address word)
{
    if (!(word & 1))
        return NULL;
    V8Cell *cell = (V8Cell *)(word - 1);
    return v8_is_map(cell, &v8_oddball_map) || v8_is_map(cell, &v8_context_map) ? NULL : cell;
}

static size_t v8_table_start(const V8Isolate *isolate, LkValue key)
{
    return (size_t)((key * 0x9e3779b97f4a7c15ull) >> 32) & (isolate->table_size - 1);
}

static V8Cell *v8_table_find(const V8Isolate *isolate, LkValue key)
{
    if (!isolate->table_size)
        return NULL;
    for (size_t i = v8_table_start(isolate, key); isolate->table[i]; i = (i + 1) & (isolate->table_size - 1)) {
        if (isolate->table[i]->value == key)
            return isolate->table[i];
    }
    return NULL;
}

static void v8_table_put(V8Isolate *isolate, V8Cell *cell)
{
    size_t i = v8_table_start(isolate, cell->value);
    while (isolate->table[i])
        i = (i + 1) & (isolate->table_size - 1);
    isolate->table[i] = cell;
}

static void v8_table_add(V8Isolate *isolate, V8Cell *cell)
{
    if (isolate->table_count * 2 >= isolate->table_size) {
        V8Cell **previous = isolate->table;
        size_t size = isolate->table_size;
        isolate->table_size = size ? size * 2 : 256;
        isolate->table = calloc(isolate->table_size, sizeof(*isolate->table));
        if (!isolate->table)
            abort();
        for (size_t i = 0; i < size; i++) {
            if (previous[i])
                v8_table_put(isolate, previous[i]);
        }
        free(previous);
    }
    v8_table_put(isolate, cell);
    isolate->table_count++;
    cell->is_listed = true;
}

static void v8_table_remove(V8Isolate *isolate, V8Cell *cell)
{
    size_t mask = isolate->table_size - 1;
    size_t hole = v8_table_start(isolate, cell->value);
    while (isolate->table[hole] != cell)
        hole = (hole + 1) & mask;
    for (size_t i = (hole + 1) & mask; isolate->table[i]; i = (i + 1) & mask) {
        size_t start = v8_table_start(isolate, isolate->table[i]->value);
        if (((i - start) & mask) >= ((i - hole) & mask)) {
            isolate->table[hole] = isolate->table[i];
            hole = i;
        }
    }
    isolate->table[hole] = NULL;
    isolate->table_count--;
    cell->is_listed = false;
}

static V8Cell *v8_cell_new(V8Isolate *isolate, const V8Map *map)
{
    if (!isolate->free_cells) {
        struct { void *next; V8Cell cells[V8_CELLS_PER_BLOCK]; } *block = malloc(sizeof(*block));
        if (!block)
            abort();
        block->next = isolate->cell_blocks;
        isolate->cell_blocks = block;
        for (size_t i = 0; i < V8_CELLS_PER_BLOCK; i++) {
            block->cells[i].next_free = isolate->free_cells;
            isolate->free_cells = &block->cells[i];
        }
    }
    V8Cell *cell = isolate->free_cells;
    isolate->free_cells = cell->next_free;
    *cell = (V8Cell){ .map = (const char *)map + 1, .references = 1, .is_held = true };
    return cell;
}

static void v8_weak_free(V8Isolate *isolate, V8Cell *cell)
{
    V8Weak *weak = cell->weak;
    if (!weak)
        return;
    cell->weak = NULL;
    napi_watch_stop(isolate->runtime, &weak->watch);
    if (weak->fields)
        v8_fields_release(isolate->runtime->rt, weak->fields);
    free(weak);
}

static void v8_cell_destroy(V8Isolate *isolate, V8Cell *cell)
{
    v8_weak_free(isolate, cell);
    if (cell->is_listed)
        v8_table_remove(isolate, cell);
    JSValue value = cell->is_held && !v8_is_map(cell, &v8_number_map) ? lk_decode(cell->value) : JS_UNDEFINED;
    cell->map = NULL;
    cell->next_free = isolate->free_cells;
    isolate->free_cells = cell;
    JS_FreeValueRT(isolate->runtime->rt, value);
}

static void v8_cell_release(V8Isolate *isolate, V8Cell *cell)
{
    if (--cell->references)
        return;
    if (cell->weak && !list_empty(&cell->weak->globals)) {
        cell->is_held = false;
        JS_FreeValueRT(isolate->runtime->rt, lk_decode(cell->value));
    } else {
        v8_cell_destroy(isolate, cell);
    }
}

static int v8_compare_cells(const void *a, const void *b)
{
    uintptr_t first = *(const uintptr_t *)a;
    uintptr_t second = *(const uintptr_t *)b;
    return (first > second) - (first < second);
}

/// Releases what was let go of and is named by no slot any more.
static void v8_sweep(V8Isolate *isolate)
{
    size_t count = isolate->dropped_count;
    V8Cell **dropped = isolate->dropped;
    bool *is_named = calloc(count + 1, 1);
    if (!is_named)
        abort();
    isolate->dropped = NULL;
    isolate->dropped_count = isolate->dropped_capacity = 0;
    qsort(dropped, count, sizeof(*dropped), v8_compare_cells);
    for (const V8Address *word = isolate->slots; word < isolate->handles.next; word++) {
        const V8Cell *cell = (const V8Cell *)(*word - 1);
        V8Cell **found = *word & 1 ? bsearch(&cell, dropped, count, sizeof(cell), v8_compare_cells) : NULL;
        if (found)
            is_named[found - dropped] = true;
    }
    size_t kept = 0;
    for (size_t first = 0, end; first < count; first = end) {
        bool named = false;
        for (end = first; end < count && dropped[end] == dropped[first]; end++)
            named |= is_named[end];
        V8Cell *cell = dropped[first];
        for (size_t i = first + (named ? 1 : 0); i < end; i++)
            v8_cell_release(isolate, cell);
        if (named)
            dropped[kept++] = cell;
    }
    free(is_named);
    isolate->dropped = dropped;
    isolate->dropped_count = kept;
    isolate->dropped_capacity = count;
    isolate->dropped_limit = kept * 2 > V8_DROPPED_LIMIT ? kept * 2 : V8_DROPPED_LIMIT;
}

/// Lets go of a reference once no slot names the cell: the inline code copies the word of a global into a slot without
/// telling anybody.
static void v8_drop(V8Isolate *isolate, V8Cell *cell)
{
    if (isolate->dropped_count == isolate->dropped_capacity) {
        size_t capacity = isolate->dropped_capacity ? isolate->dropped_capacity * 2 : 64;
        V8Cell **dropped = realloc(isolate->dropped, capacity * sizeof(*dropped));
        if (!dropped)
            abort();
        isolate->dropped = dropped;
        isolate->dropped_capacity = capacity;
    }
    isolate->dropped[isolate->dropped_count++] = cell;
    if (isolate->dropped_count >= isolate->dropped_limit)
        v8_sweep(isolate);
}

static void v8_drop_all(V8Isolate *isolate)
{
    while (isolate->dropped_count)
        v8_cell_release(isolate, isolate->dropped[--isolate->dropped_count]);
}

/// Adds a reference. False if the cell belongs to weak globals only and its object is gone.
static bool v8_cell_hold(V8Isolate *isolate, V8Cell *cell)
{
    if (!cell->is_held) {
        if (!cell->weak || !napi_watch_is_alive(isolate->runtime->rt, &cell->weak->watch))
            return false;
        lk_dup(cell->value);
        cell->is_held = true;
    }
    cell->references++;
    return true;
}

/// Adds a reference that lasts until no slot names the cell.
static bool v8_cell_keep(V8Isolate *isolate, V8Cell *cell)
{
    if (!v8_cell_hold(isolate, cell))
        return false;
    v8_drop(isolate, cell);
    return true;
}

static LkValue v8_value(V8Address word)
{
    if (!(word & 1))
        return LK_NUMBER | (uint32_t)(word >> 32);
    V8Cell *cell = (V8Cell *)(word - 1);
    if (v8_is_map(cell, &v8_number_map))
        return lk_peek(__JS_NewFloat64(cell->number));
    if (unlikely(!cell->is_held) && (!cell->weak || !v8_cell_keep(cell->weak->isolate, cell)))
        return LK_UNDEFINED;
    return cell->value;
}

static JSValue v8_get(V8Local local)
{
    return lk_decode(v8_value(*local));
}

/// Makes `slot` own a reference, in place of the one that it owned.
static void v8_slot_own(V8Isolate *isolate, V8Address *slot, V8Cell *cell)
{
    size_t index = slot - isolate->slots;
    V8Cell *previous = isolate->owners[index];
    isolate->owners[index] = cell;
    if (isolate->top <= slot)
        isolate->top = slot + 1;
    if (previous)
        v8_cell_release(isolate, previous);
}

/// Releases what the slots of closed scopes own. V8 lets a callback return a value from an inner scope, so what its
/// return value names goes to the slot of the return value.
static void v8_trim(V8Isolate *isolate)
{
    while (isolate->top > isolate->handles.next) {
        size_t index = --isolate->top - isolate->slots;
        V8Cell *cell = isolate->owners[index];
        if (!cell)
            continue;
        isolate->owners[index] = NULL;
        if (isolate->frame && *isolate->frame->returned == v8_tag(cell))
            v8_slot_own(isolate, isolate->frame->returned, cell);
        else
            v8_cell_release(isolate, cell);
    }
}

static V8Address *v8_words(V8Isolate *isolate, size_t count)
{
    v8_trim(isolate);
    V8Address *words = isolate->handles.next;
    if ((size_t)(isolate->handles.limit - words) < count)
        v8_fatal("v8::HandleScope::CreateHandle() too many handles");
    isolate->handles.next = words + count;
    if (isolate->high_water < words + count)
        isolate->high_water = words + count;
    return words;
}

/// The cell of a heap value, with a reference more. Takes the reference of `value`.
static V8Cell *v8_cell_for(V8Isolate *isolate, JSValue value)
{
    LkValue key = lk_peek(value);
    bool is_text = JS_IsString(value);
    if (!lk_is_heap(key)) {
        V8Cell *cell = v8_cell_new(isolate, &v8_object_map);
        cell->value = key;
        return cell;
    }
    V8Cell *cell = v8_table_find(isolate, key);
    if (cell && !cell->is_held && !napi_watch_is_alive(isolate->runtime->rt, &cell->weak->watch)) {
        v8_table_remove(isolate, cell);
        cell = NULL;
    }
    if (!cell) {
        cell = v8_cell_new(isolate, is_text ? &v8_string_map : &v8_object_map);
        cell->value = key;
        v8_table_add(isolate, cell);
        return cell;
    }
    if (cell->is_held)
        JS_FreeValueRT(isolate->runtime->rt, value);
    cell->is_held = true;
    cell->references++;
    return cell;
}

/// Makes `word` name `value`, whose reference it takes. The cell has a reference more; there is none for what needs no
/// cell of its own.
static V8Cell *v8_cell_of_value(V8Isolate *isolate, JSValue value, V8Address *word)
{
    V8Cell *cell = NULL;
    switch (JS_VALUE_GET_NORM_TAG(value)) {
    case JS_TAG_INT:
        *word = v8_small(JS_VALUE_GET_INT(value));
        return NULL;
    case JS_TAG_BOOL:
        *word = v8_tag(JS_VALUE_GET_BOOL(value) ? &v8_true : &v8_false);
        return NULL;
    case JS_TAG_NULL:
        *word = v8_tag(&v8_null);
        return NULL;
    case JS_TAG_UNDEFINED:
        *word = v8_tag(&v8_undefined);
        return NULL;
    case JS_TAG_FLOAT64: {
        JSValue number = JS_NewNumber(isolate->env->ctx, JS_VALUE_GET_FLOAT64(value));
        if (JS_VALUE_GET_TAG(number) == JS_TAG_INT) {
            *word = v8_small(JS_VALUE_GET_INT(number));
            return NULL;
        }
        cell = v8_cell_new(isolate, &v8_number_map);
        cell->number = JS_VALUE_GET_FLOAT64(value);
        break;
    }
    default:
        cell = v8_cell_for(isolate, value);
    }
    *word = v8_tag(cell);
    return cell;
}

static void v8_word_set(V8Isolate *isolate, V8Address *word, JSValue value)
{
    V8Cell *cell = v8_cell_of_value(isolate, value, word);
    if (cell)
        v8_slot_own(isolate, word, cell);
}

static V8Local v8_local(V8Isolate *isolate, JSValue value)
{
    if (JS_IsException(value)) {
        v8_failed(isolate);
        return NULL;
    }
    V8Address *slot = v8_words(isolate, 1);
    v8_word_set(isolate, slot, value);
    return slot;
}

static const LkStateOps v8_context_ops = { .size = sizeof(V8Realm) };

static V8Address v8_context_word(JSContext *ctx)
{
    V8Realm *realm = lk_state(ctx, LK_UNIT_V8, &v8_context_ops);
    if (!realm->cell.map) {
        realm->cell = (V8Cell){
            .map = (const char *)&v8_context_map + 1,
            .value = LK_UNDEFINED,
            .is_held = true,
            .realm = lk_context_host(ctx),
        };
        realm->fields = v8_tag(&realm->data);
        realm->data.map = (const char *)&v8_object_map + 1;
        realm->data.length = v8_small(V8_EMBEDDER_FIELDS);
        for (int i = 0; i < V8_EMBEDDER_FIELDS; i++)
            realm->data.values[i] = v8_tag(&v8_undefined);
    }
    return v8_tag(realm);
}

static V8Local v8_local_context(V8Isolate *isolate, JSContext *ctx)
{
    V8Address *slot = v8_words(isolate, 1);
    *slot = v8_context_word(ctx);
    return slot;
}

static JSContext *v8_context_of(V8Local context)
{
    const V8Cell *cell = context && *context & 1 ? (const V8Cell *)(*context - 1) : NULL;
    if (!cell || !v8_is_map(cell, &v8_context_map))
        v8_fatal("a v8::Local<v8::Context> does not name a context");
    return cell->realm;
}

static JSContext *v8_realm(const V8Isolate *isolate)
{
    if (unlikely(isolate->entered) && isolate->entered->frame == isolate->frame)
        return isolate->entered->ctx;
    return isolate->frame ? isolate->frame->ctx : isolate->env->ctx;
}

static void v8_failed(V8Isolate *isolate)
{
    V8TryCatch *tried = isolate->try_catch;
    JSRuntime *rt = isolate->runtime->rt;
    if (!tried || tried->frame != isolate->frame || !JS_HasException(isolate->env->ctx) || JS_IsUncatchableError(rt->current_exception))
        return;
    JSContext *ctx = v8_realm(isolate);
    JSValue error = JS_GetException(ctx);
    const JSFunctionBytecode *code;
    JS_FreeAtomRT(rt, tried->file);
    tried->line = tried->column = 0;
    tried->file = JS_ATOM_NULL;
    if (lk_error_throw_site(ctx, error, &code, &tried->line, &tried->column))
        tried->file = code ? JS_DupAtomRT(rt, code->filename) : JS_ATOM_NULL;
    V8Cell *previous = tried->has_caught || tried->holds_earlier ? v8_cell_of(tried->exception) : NULL;
    v8_cell_of_value(isolate, error, &tried->exception);
    tried->has_caught = true;
    tried->holds_earlier = false;
    if (previous)
        v8_cell_release(isolate, previous);
}

static V8MaybeBool v8_maybe(JSContext *ctx, int result)
{
    if (result >= 0)
        return (V8MaybeBool){ true, result > 0 };
    v8_failed(v8_isolate_of(ctx));
    return (V8MaybeBool){ 0 };
}

static V8Local v8_from_napi(V8Isolate *isolate, napi_value value)
{
    return v8_local(isolate, value ? lk_dup((LkValue)(uintptr_t)value) : JS_EXCEPTION);
}

static size_t v8_open(V8Isolate *isolate)
{
    return isolate->handles.next - isolate->slots;
}

/// Gives pages back to the system, and they are empty afterwards. On macOS MADV_DONTNEED does neither, so new pages take their place there.
static void v8_forget_pages(void *memory, size_t used)
{
    size_t size = (used + 0xffff) & ~(size_t)0xffff;
#ifdef __APPLE__
    if (mmap(memory, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) == MAP_FAILED)
        v8_fatal("no memory for the handles of an addon");
#else
    madvise(memory, size, MADV_DONTNEED);
#endif
}

static void v8_close(V8Isolate *isolate, size_t mark)
{
    if (isolate->high_water < isolate->handles.next)
        isolate->high_water = isolate->handles.next;
    isolate->handles.next = isolate->slots + mark;
    v8_trim(isolate);
    if (mark)
        return;
    v8_drop_all(isolate);
    size_t used = isolate->high_water - isolate->slots;
    if (used > V8_FEWEST_SLOTS) {
        v8_forget_pages(isolate->slots, used * sizeof(*isolate->slots));
        v8_forget_pages(isolate->owners, used * sizeof(*isolate->owners));
    }
    isolate->high_water = isolate->slots;
}

static void v8_reserve(V8Isolate *isolate)
{
    for (size_t capacity = V8_MOST_SLOTS; capacity >= V8_FEWEST_SLOTS; capacity /= 2) {
        size_t size = capacity * (sizeof(*isolate->slots) + sizeof(*isolate->owners));
        void *memory = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (memory == MAP_FAILED)
            continue;
        isolate->capacity = capacity;
        isolate->slots = memory;
        isolate->owners = (V8Cell **)(isolate->slots + capacity);
        return;
    }
    abort();
}

static void v8_isolate_release(JSRuntime *rt, void *opaque)
{
    V8Isolate *isolate = opaque;
    if (!isolate->is_ready)
        return;
    isolate->is_ending = true;
    v8_gc_callbacks_free(isolate);
    isolate->frame = NULL;
    while (!list_empty(&isolate->globals)) {
        V8Global *global = list_entry(isolate->globals.next, V8Global, link);
        V8Cell *cell = global->cell;
        bool is_weak = global->state == V8_GLOBAL_WEAK;
        list_del(&global->link);
        if (is_weak)
            list_del(&global->weak_link);
        *global = (V8Global){ .value = v8_tag(&v8_undefined), .state = V8_GLOBAL_STRONG };
        if (cell && !is_weak)
            v8_drop(isolate, cell);
        else if (cell && !cell->references && list_empty(&cell->weak->globals))
            v8_cell_destroy(isolate, cell);
    }
    v8_close(isolate, 0);
    JS_FreeValueRT(rt, isolate->api_symbols);
    JS_FreeValueRT(rt, isolate->api_privates);
    isolate->api_symbols = isolate->api_privates = JS_UNDEFINED;
    JS_FreeAtomRT(rt, isolate->store_key);
    isolate->store_key = JS_ATOM_NULL;
    v8_cell_release(isolate, v8_cell_of(isolate->roots[V8_ROOT_EMPTY_STRING]));
    NapiEnv__deref(isolate->env);
}

static void v8_isolate_destroy(JSRuntime *rt, void *opaque)
{
    V8Isolate *isolate = opaque;
    if (!isolate->is_ready)
        return;
    munmap(isolate->slots, isolate->capacity * (sizeof(*isolate->slots) + sizeof(*isolate->owners)));
    while (isolate->cell_blocks) {
        void *next = *(void **)isolate->cell_blocks;
        free(isolate->cell_blocks);
        isolate->cell_blocks = next;
    }
    free(isolate->table);
    free(isolate->dropped);
}

static const LkStateOps v8_isolate_ops = {
    .size = sizeof(V8Isolate),
    .release = v8_isolate_release,
    .destroy = v8_isolate_destroy,
};

/// A function of the C library's allocator. `malloc` and `free` of a whole program are its own, and memory that changes
/// hands has to be freed where it came from.
static void *v8_addon_allocator(const char *name)
{
    void *function = dlsym(RTLD_DEFAULT, name);
    if (!function)
        v8_fatal("the allocator of the C library is not there");
    return function;
}

/// Without `ctx` the realm is that of the first addon. Null if no addon was loaded.
static V8Isolate *v8_isolate_ready(JSRuntime *rt, JSContext *ctx)
{
    V8Isolate *isolate = lk_runtime_state(rt, LK_UNIT_V8, &v8_isolate_ops);
    if (likely(isolate->is_ready))
        return isolate;
    napi_env env = lk_napi_env_for_v8(ctx);
    if (!env)
        return NULL;
    isolate->env = env;
    NapiEnv__ref(env);
    isolate->allocate = (void *(*)(size_t))v8_addon_allocator("malloc");
    isolate->deallocate = (void (*)(void *))v8_addon_allocator("free");
    isolate->runtime = lk_runtime_of(rt);
    isolate->dropped_limit = V8_DROPPED_LIMIT;
    isolate->event_loop = Bun__Bindgen__DomContextNative__identifier(Bun__Bindgen__DomContextNative__ofRealm(env->ctx));
    init_list_head(&isolate->globals);
    init_list_head(&isolate->gc_callbacks);
    isolate->api_symbols = isolate->api_privates = JS_UNDEFINED;
    JSValue store_key = JS_NewSymbolInternal(env->ctx, NULL, JS_ATOM_TYPE_PRIVATE);
    isolate->store_key = JS_ValueToAtom(env->ctx, store_key);
    JS_FreeValue(env->ctx, store_key);
    v8_reserve(isolate);
    isolate->top = isolate->high_water = isolate->handles.next = isolate->slots;
    isolate->handles.limit = isolate->slots + isolate->capacity;
    isolate->roots[V8_ROOT_UNDEFINED] = v8_tag(&v8_undefined);
    isolate->roots[V8_ROOT_HOLE] = v8_tag(&v8_hole);
    isolate->roots[V8_ROOT_NULL] = v8_tag(&v8_null);
    isolate->roots[V8_ROOT_TRUE] = v8_tag(&v8_true);
    isolate->roots[V8_ROOT_FALSE] = v8_tag(&v8_false);
    isolate->roots[V8_ROOT_EMPTY_STRING] = v8_tag(v8_cell_for(isolate, js_empty_string(rt)));
    v8_template_classes(isolate);
    isolate->is_ready = true;
    return isolate;
}

static V8Isolate *v8_isolate_of(JSContext *ctx)
{
    return v8_isolate_ready(ctx->rt, ctx);
}

static V8Isolate *v8_current(void)
{
    return lk_thread_runtime ? v8_isolate_ready(lk_thread_runtime->rt, NULL) : NULL;
}

static V8Isolate *v8_if_ready(LkRuntime *runtime)
{
    V8Isolate *isolate = runtime->states[LK_UNIT_V8].state;
    return isolate && isolate->is_ready ? isolate : NULL;
}

size_t lk_v8_open(LkRuntime *runtime)
{
    V8Isolate *isolate = v8_if_ready(runtime);
    return isolate ? v8_open(isolate) : 0;
}

void lk_v8_close(LkRuntime *runtime, size_t mark)
{
    V8Isolate *isolate = v8_if_ready(runtime);
    if (isolate)
        v8_close(isolate, mark);
}

/// `node::node_module`.
typedef struct V8Module {
    int version;
    unsigned flags;
    void *library;
    const char *file_name;
    void (*enter)(V8Local exports, V8Local module, void *data);
    void (*enter_context)(V8Local exports, V8Local module, V8Local context, void *data);
    const char *name;
    void *data;
    struct V8Module *next;
} V8Module;

bool lk_v8_run_module(JSContext *ctx, const void *opaque, JSValueConst object)
{
    const V8Module *module = opaque;
    const char *name = module->name ? module->name : "";
    if (module->version != V8_NODE_ABI) {
        JS_ThrowPlainError(ctx,
            "The module '%s' was compiled against a different Node.js ABI version using NODE_MODULE_VERSION %d. This version of Bun "
            "requires NODE_MODULE_VERSION %d. Please try re-compiling or re-installing the module.",
            name, module->version, V8_NODE_ABI);
        return false;
    }
    JSValue exports = JS_GetPropertyStr(ctx, unsafe_unconst(object), "exports");
    if (JS_IsException(exports))
        return false;
    JSValue target = JS_ToObject(ctx, exports);
    JS_FreeValue(ctx, exports);
    if (JS_IsException(target))
        return false;
    if (!module->enter && !module->enter_context) {
        JS_FreeValue(ctx, target);
        JS_ThrowPlainError(ctx, "The module '%s' has no declared entry point.", name);
        return false;
    }
    V8Isolate *isolate = v8_isolate_of(ctx);
    size_t mark = v8_open(isolate);
    V8Address *arguments = v8_words(isolate, 4);
    arguments[3] = v8_tag(&v8_undefined);
    V8Frame frame = { .previous = isolate->frame, .ctx = ctx, .returned = &arguments[3] };
    v8_word_set(isolate, &arguments[0], target);
    v8_word_set(isolate, &arguments[1], JS_DupValue(ctx, object));
    arguments[2] = v8_context_word(ctx);
    isolate->frame = &frame;
    if (module->enter_context)
        module->enter_context(&arguments[0], &arguments[1], &arguments[2], module->data);
    else
        module->enter(&arguments[0], &arguments[1], module->data);
    isolate->frame = frame.previous;
    v8_close(isolate, mark);
    return !JS_HasException(ctx);
}

/// Runs in a static constructor of the addon: the module waits for `process.dlopen`.
V8_EXPORT void node_module_register(void *module)
{
    napi_module queued = { .nm_flags = NAPI_MODULE_OF_V8, .nm_priv = module };
    napi_module_register(&queued);
}

/// `node::AddEnvironmentCleanupHook(v8::Isolate*, void (*)(void*), void*)`. An addon that another realm or module graph
/// loads again adds the same hook again. All of them share the isolate, so it runs once.
V8_EXPORT void _ZN4node25AddEnvironmentCleanupHookEPN2v87IsolateEPFvPvES3_(V8Isolate *isolate, void (*hook)(void *), void *data)
{
    if (!napi_env_find_hook(isolate->env, hook, NULL, data))
        napi_add_env_cleanup_hook(isolate->env, hook, data);
}

/// `node::RemoveEnvironmentCleanupHook(v8::Isolate*, void (*)(void*), void*)`.
V8_EXPORT void _ZN4node28RemoveEnvironmentCleanupHookEPN2v87IsolateEPFvPvES3_(V8Isolate *isolate, void (*hook)(void *), void *data)
{
    napi_remove_env_cleanup_hook(isolate->env, hook, data);
}

/// `node::GetCurrentEventLoop(v8::Isolate*)`.
V8_EXPORT void *_ZN4node19GetCurrentEventLoopEPN2v87IsolateE(V8Isolate *isolate)
{
    return Bun__VirtualMachine__uvLoop(isolate->runtime->bun_vm);
}

/// `node::async_context`.
typedef struct V8AsyncIds {
    double id;
    double trigger_id;
} V8AsyncIds;

/// `node::AsyncHooksGetExecutionAsyncId(v8::Local<v8::Context>)`. Bun gives no numbers to async operations, 0 is none.
V8_EXPORT double _ZN4node29AsyncHooksGetExecutionAsyncIdEN2v85LocalINS0_7ContextEEE(V8Local context)
{
    return 0;
}

/// `node::EmitAsyncInit(v8::Isolate*, v8::Local<v8::Object>, v8::Local<v8::String>, double)`, as `napi_async_init`.
V8_EXPORT V8AsyncIds _ZN4node13EmitAsyncInitEPN2v87IsolateENS0_5LocalINS0_6ObjectEEENS3_INS0_6StringEEEd(V8Isolate *isolate,
    V8Local resource, V8Local name, double trigger_id)
{
    return (V8AsyncIds){ 0, 0 };
}

/// `node::EmitAsyncDestroy(v8::Isolate*, node::async_context)`: there is nobody to tell.
V8_EXPORT void _ZN4node16EmitAsyncDestroyEPN2v87IsolateENS_13async_contextE(V8Isolate *isolate, V8AsyncIds ids)
{
}

/// `v8::Isolate::GetCurrent()`.
V8_EXPORT V8Isolate *_ZN2v87Isolate10GetCurrentEv(void)
{
    return v8_current();
}

/// `v8::Isolate::TryGetCurrent()`.
V8_EXPORT V8Isolate *_ZN2v87Isolate13TryGetCurrentEv(void)
{
    return v8_current();
}

/// `v8::internal::Internals::GetCurrentIsolate()`.
V8_EXPORT V8Isolate *_ZN2v88internal9Internals17GetCurrentIsolateEv(void)
{
    return v8_current();
}

/// `v8::internal::IsolateFromNeverReadOnlySpaceObject(unsigned long)`: a value lives in the isolate of its thread.
V8_EXPORT V8Isolate *_ZN2v88internal35IsolateFromNeverReadOnlySpaceObjectEm(V8Address object)
{
    return v8_current();
}

/// `v8::Isolate::GetCurrentContext()`.
V8_EXPORT V8Local _ZN2v87Isolate17GetCurrentContextEv(V8Isolate *isolate)
{
    return v8_local_context(isolate, v8_realm(isolate));
}

/// `v8::Isolate::GetEnteredOrMicrotaskContext()`.
V8_EXPORT V8Local _ZN2v87Isolate28GetEnteredOrMicrotaskContextEv(V8Isolate *isolate)
{
    return v8_local_context(isolate, v8_realm(isolate));
}

/// `v8::Isolate::IsInUse()`.
V8_EXPORT bool _ZN2v87Isolate7IsInUseEv(V8Isolate *isolate)
{
    return true;
}

/// `v8::Isolate::ThrowException(v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v87Isolate14ThrowExceptionENS_5LocalINS_5ValueEEE(V8Isolate *isolate, V8Local exception)
{
    JSContext *ctx = v8_realm(isolate);
    JS_Throw(ctx, JS_DupValue(ctx, v8_get_or_undefined(exception)));
    return v8_local(isolate, JS_UNDEFINED);
}

/// `v8::Isolate::ThrowError(v8::Local<v8::String>)`.
V8_EXPORT V8Local _ZN2v87Isolate10ThrowErrorENS_5LocalINS_6StringEEE(V8Isolate *isolate, V8Local message)
{
    JSContext *ctx = v8_realm(isolate);
    JSValue error = napi_new_error(ctx, JS_PLAIN_ERROR, JS_DupValue(ctx, v8_get(message)));
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return v8_local(isolate, JS_UNDEFINED);
}

/// `v8::Context::GetIsolate()`.
V8_EXPORT V8Isolate *_ZN2v87Context10GetIsolateEv(V8Local context)
{
    return v8_isolate_of(v8_context_of(context));
}

/// `v8::Context::Global()`.
V8_EXPORT V8Local _ZN2v87Context6GlobalEv(V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_GetGlobalObject(ctx));
}

/// `v8::HandleScope::Extend(v8::Isolate*)`: the inline code asks for more slots than there are.
V8_EXPORT V8Address *_ZN2v811HandleScope6ExtendEPNS_7IsolateE(V8Isolate *isolate)
{
    v8_fatal("v8::HandleScope::CreateHandle() too many handles");
}

/// `v8::HandleScope::DeleteExtensions(v8::Isolate*)`: the inline destructor has moved `next` back.
V8_EXPORT void _ZN2v811HandleScope16DeleteExtensionsEPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    v8_trim(isolate);
}

/// `v8::HandleScope::Initialize(v8::Isolate*)`.
V8_EXPORT void _ZN2v811HandleScope10InitializeEPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    scope->isolate = isolate;
    scope->previous_next = isolate->handles.next;
    scope->previous_limit = isolate->handles.limit;
    isolate->handles.level++;
}

/// `v8::HandleScope::HandleScope(v8::Isolate*)`.
V8_EXPORT V8Scope *_ZN2v811HandleScopeC1EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    _ZN2v811HandleScope10InitializeEPNS_7IsolateE(scope, isolate);
    return scope;
}

/// The same constructor for a class that derives from it.
V8_EXPORT V8Scope *_ZN2v811HandleScopeC2EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    _ZN2v811HandleScope10InitializeEPNS_7IsolateE(scope, isolate);
    return scope;
}

/// `v8::HandleScope::~HandleScope()`.
V8_EXPORT V8Scope *_ZN2v811HandleScopeD1Ev(V8Scope *scope)
{
    V8Isolate *isolate = scope->isolate;
    if (!isolate)
        return scope;
    isolate->handles.next = scope->previous_next;
    isolate->handles.limit = scope->previous_limit;
    isolate->handles.level--;
    v8_trim(isolate);
    return scope;
}

/// The same destructor for a class that derives from it.
V8_EXPORT V8Scope *_ZN2v811HandleScopeD2Ev(V8Scope *scope)
{
    _ZN2v811HandleScopeD1Ev(scope);
    return scope;
}

/// `v8::HandleScope::CreateHandle(v8::internal::Isolate*, unsigned long)`.
V8_EXPORT V8Address *_ZN2v811HandleScope12CreateHandleEPNS_8internal7IsolateEm(V8Isolate *isolate, V8Address value)
{
    V8Address *slot = v8_words(isolate, 1);
    *slot = value;
    return slot;
}

/// `v8::HandleScope::CreateHandle(v8::Isolate*, unsigned long)`.
V8_EXPORT V8Address *_ZN2v811HandleScope12CreateHandleEPNS_7IsolateEm(V8Isolate *isolate, V8Address value)
{
    return _ZN2v811HandleScope12CreateHandleEPNS_8internal7IsolateEm(isolate, value);
}

/// `v8::HandleScope::CreateHandleForCurrentIsolate(unsigned long)`.
V8_EXPORT V8Address *_ZN2v811HandleScope29CreateHandleForCurrentIsolateEm(V8Address value)
{
    return _ZN2v811HandleScope12CreateHandleEPNS_8internal7IsolateEm(v8_current(), value);
}

/// `v8::HandleScope::NumberOfHandles(v8::Isolate*)`.
V8_EXPORT int _ZN2v811HandleScope15NumberOfHandlesEPNS_7IsolateE(V8Isolate *isolate)
{
    return isolate->handles.next - isolate->slots;
}

/// `v8::EscapableHandleScopeBase::EscapableHandleScopeBase(v8::Isolate*)`: the slot that `Escape` fills lies outside of
/// the scope.
V8_EXPORT V8Scope *_ZN2v824EscapableHandleScopeBaseC2EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    scope->escape_slot = v8_words(isolate, 1);
    *scope->escape_slot = v8_tag(&v8_hole);
    _ZN2v811HandleScope10InitializeEPNS_7IsolateE(scope, isolate);
    return scope;
}

/// The same constructor for an object of that very class.
V8_EXPORT V8Scope *_ZN2v824EscapableHandleScopeBaseC1EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    _ZN2v824EscapableHandleScopeBaseC2EPNS_7IsolateE(scope, isolate);
    return scope;
}

/// `v8::EscapableHandleScope::EscapableHandleScope(v8::Isolate*)`, inline in the headers of today.
V8_EXPORT V8Scope *_ZN2v820EscapableHandleScopeC1EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    _ZN2v824EscapableHandleScopeBaseC2EPNS_7IsolateE(scope, isolate);
    return scope;
}

/// The same constructor for a class that derives from it.
V8_EXPORT V8Scope *_ZN2v820EscapableHandleScopeC2EPNS_7IsolateE(V8Scope *scope, V8Isolate *isolate)
{
    _ZN2v824EscapableHandleScopeBaseC2EPNS_7IsolateE(scope, isolate);
    return scope;
}

/// `v8::EscapableHandleScope::~EscapableHandleScope()`.
V8_EXPORT V8Scope *_ZN2v820EscapableHandleScopeD1Ev(V8Scope *scope)
{
    _ZN2v811HandleScopeD1Ev(scope);
    return scope;
}

/// The same destructor for a class that derives from it.
V8_EXPORT V8Scope *_ZN2v820EscapableHandleScopeD2Ev(V8Scope *scope)
{
    _ZN2v811HandleScopeD1Ev(scope);
    return scope;
}

/// `v8::EscapableHandleScopeBase::EscapeSlot(unsigned long*)`.
V8_EXPORT V8Address *_ZN2v824EscapableHandleScopeBase10EscapeSlotEPm(V8Scope *scope, const V8Address *value)
{
    V8Isolate *isolate = scope->isolate;
    if (*scope->escape_slot != v8_tag(&v8_hole))
        v8_fatal("EscapableHandleScope::Escape Escape value set twice");
    if (!value) {
        *scope->escape_slot = v8_tag(&v8_undefined);
        return NULL;
    }
    V8Address word = *value;
    V8Cell *cell = v8_cell_of(word);
    if (cell && !v8_cell_hold(isolate, cell)) {
        cell = NULL;
        word = v8_tag(&v8_undefined);
    }
    *scope->escape_slot = word;
    if (cell)
        v8_slot_own(isolate, scope->escape_slot, cell);
    return scope->escape_slot;
}

/// `v8::api_internal::ToLocalEmpty()`.
V8_EXPORT void _ZN2v812api_internal12ToLocalEmptyEv(void)
{
    v8_fatal("v8::ToLocalChecked Empty MaybeLocal");
}

/// `v8::api_internal::FromJustIsNothing()`.
V8_EXPORT void _ZN2v812api_internal17FromJustIsNothingEv(void)
{
    v8_fatal("v8::FromJust Maybe value is Nothing");
}

/// `v8::api_internal::GlobalizeReference(v8::internal::Isolate*, unsigned long)`.
V8_EXPORT V8Address *_ZN2v812api_internal18GlobalizeReferenceEPNS_8internal7IsolateEm(V8Isolate *isolate, V8Address word)
{
    V8Global *global = calloc(1, sizeof(*global));
    if (!global)
        abort();
    V8Cell *cell = v8_cell_of(word);
    if (cell && !v8_cell_hold(isolate, cell)) {
        cell = NULL;
        word = v8_tag(&v8_undefined);
    }
    global->value = word;
    global->state = V8_GLOBAL_STRONG;
    global->cell = cell;
    global->isolate = isolate;
    list_add_tail(&global->link, &isolate->globals);
    return &global->value;
}

/// `v8::api_internal::CopyGlobalReference(unsigned long*)`.
V8_EXPORT V8Address *_ZN2v812api_internal19CopyGlobalReferenceEPm(V8Address *from)
{
    return _ZN2v812api_internal18GlobalizeReferenceEPNS_8internal7IsolateEm(((V8Global *)from)->isolate, *from);
}

/// `v8::api_internal::MoveGlobalReference(unsigned long**, unsigned long**)`: the inline code has moved the address.
V8_EXPORT void _ZN2v812api_internal19MoveGlobalReferenceEPPmS2_(V8Address **from, V8Address **to)
{
    V8Global *global = *to ? (V8Global *)*to : (V8Global *)*from;
    if (global && global->holder)
        global->holder = to;
}

static void v8_global_strengthen(V8Global *global)
{
    global->state = V8_GLOBAL_STRONG;
    list_del(&global->weak_link);
}

/// `v8::api_internal::DisposeGlobal(unsigned long*)`. A global of an isolate that has ended is only its memory.
V8_EXPORT void _ZN2v812api_internal13DisposeGlobalEPm(V8Address *location)
{
    V8Global *global = (V8Global *)location;
    if (!global)
        return;
    V8Isolate *isolate = global->isolate;
    if (isolate) {
        V8Cell *cell = global->cell;
        list_del(&global->link);
        if (global->state == V8_GLOBAL_WEAK) {
            v8_global_strengthen(global);
            if (!cell->references && list_empty(&cell->weak->globals) && !v8_cell_keep(isolate, cell)) {
                if (cell->is_listed)
                    v8_table_remove(isolate, cell);
                cell->references = 1;
                v8_weak_free(isolate, cell);
                cell->value = LK_UNDEFINED;
                cell->is_held = true;
                v8_drop(isolate, cell);
            }
        } else if (cell) {
            v8_drop(isolate, cell);
        }
    }
    free(global);
}

/// `v8::WeakCallbackInfo<void>`.
typedef struct V8WeakInfo {
    V8Isolate *isolate;
    void *parameter;
    V8WeakCallback **second_pass;
    void *fields[2];
} V8WeakInfo;

typedef struct V8SecondPass {
    V8WeakCallback *callback;
    V8WeakInfo info;
} V8SecondPass;

/// The object of weak globals is gone. A slot may still name the cell, so it stays for a while and is undefined.
static void v8_weak_collected(NapiWatch *watch)
{
    V8Weak *weak = list_entry(watch, V8Weak, watch);
    V8Isolate *isolate = weak->isolate;
    V8Cell *cell = weak->cell;
    if (cell->is_listed)
        v8_table_remove(isolate, cell);
    cell->value = LK_UNDEFINED;
    cell->is_held = true;
    cell->references = 1;
    cell->weak = NULL;
    size_t pool = lk_scope_open(isolate->runtime);
    size_t mark = v8_open(isolate);
    V8SecondPass *second = NULL;
    size_t count = 0;
    while (!list_empty(&weak->globals)) {
        V8Global *global = list_entry(weak->globals.next, V8Global, weak_link);
        v8_global_strengthen(global);
        global->value = v8_tag(&v8_undefined);
        global->cell = NULL;
        if (global->holder) {
            *global->holder = NULL;
            list_del(&global->link);
            free(global);
            continue;
        }
        V8WeakCallback *callback = global->callback;
        if (!callback || isolate->is_ending)
            continue;
        V8WeakCallback *after = NULL;
        V8WeakInfo info = { .isolate = isolate, .parameter = global->parameter, .second_pass = &after };
        if (global->callback_type == V8_WEAK_WITH_INTERNAL_FIELDS && weak->fields) {
            for (uint32_t i = 0; i < 2 && i < weak->fields->count; i++)
                info.fields[i] = weak->fields->fields[i].pointer;
        }
        callback(&info);
        if (!after)
            continue;
        second = realloc(second, (count + 1) * sizeof(*second));
        if (!second)
            abort();
        info.second_pass = NULL;
        second[count++] = (V8SecondPass){ after, info };
    }
    for (size_t i = 0; i < count; i++) {
        V8WeakCallback *ignored = NULL;
        second[i].info.second_pass = &ignored;
        second[i].callback(&second[i].info);
    }
    free(second);
    if (weak->fields)
        v8_fields_release(isolate->runtime->rt, weak->fields);
    free(weak);
    v8_drop(isolate, cell);
    v8_close(isolate, mark);
    lk_scope_close(isolate->runtime, pool);
}

/// `v8::api_internal::MakeWeak(unsigned long*, void*, void (*)(v8::WeakCallbackInfo<void> const&), v8::WeakCallbackType)`.
/// Only an object can be watched: any other value stays.
V8_EXPORT void _ZN2v812api_internal8MakeWeakEPmPvPFvRKNS_16WeakCallbackInfoIvEEENS_16WeakCallbackTypeE(V8Address *location,
    void *parameter, V8WeakCallback *callback, int type)
{
    V8Global *global = (V8Global *)location;
    if (!global || !global->isolate)
        return;
    global->parameter = parameter;
    global->callback = callback;
    global->callback_type = type;
    global->holder = NULL;
    V8Cell *cell = global->cell;
    if (global->state == V8_GLOBAL_WEAK || !cell || !cell->is_listed || !JS_IsObject(lk_decode(cell->value)))
        return;
    V8Isolate *isolate = global->isolate;
    if (!cell->weak) {
        V8Weak *weak = calloc(1, sizeof(*weak));
        if (!weak)
            abort();
        weak->isolate = isolate;
        weak->cell = cell;
        weak->fields = v8_fields_of(isolate, lk_decode(cell->value));
        if (weak->fields)
            weak->fields->references++;
        init_list_head(&weak->globals);
        cell->weak = weak;
        napi_watch_start(isolate->env->ctx, &weak->watch, lk_decode(cell->value), v8_weak_collected);
    }
    global->state = V8_GLOBAL_WEAK;
    list_add_tail(&global->weak_link, &cell->weak->globals);
    v8_drop(isolate, cell);
}

/// `v8::api_internal::MakeWeak(unsigned long**)`: the handle is empty once the object is gone.
V8_EXPORT void _ZN2v812api_internal8MakeWeakEPPm(V8Address **holder)
{
    if (!*holder)
        return;
    _ZN2v812api_internal8MakeWeakEPmPvPFvRKNS_16WeakCallbackInfoIvEEENS_16WeakCallbackTypeE(*holder, NULL, NULL, V8_WEAK_WITH_PARAMETER);
    ((V8Global *)*holder)->holder = holder;
}

/// `v8::api_internal::ClearWeak(unsigned long*)`: the parameter of `SetWeak`.
V8_EXPORT void *_ZN2v812api_internal9ClearWeakEPm(V8Address *location)
{
    V8Global *global = (V8Global *)location;
    if (!global)
        return NULL;
    void *parameter = global->parameter;
    global->parameter = NULL;
    global->callback = NULL;
    global->holder = NULL;
    if (global->state != V8_GLOBAL_WEAK)
        return parameter;
    v8_global_strengthen(global);
    if (!v8_cell_hold(global->isolate, global->cell)) {
        list_add_tail(&global->weak_link, &global->cell->weak->globals);
        global->state = V8_GLOBAL_WEAK;
    }
    return parameter;
}
