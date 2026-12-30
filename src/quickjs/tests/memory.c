#include "harness.h"

#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// The flags of this unit turn the small blocks on, which a build with the address sanitizer leaves out.
_Static_assert(!JS_ARENA_LARGE_BLOCKS_ONLY, "this unit asks for the small blocks");

static JSBlockCache *cache_of(size_t size)
{
    return &rt->arena_state.cache[arena_size_indexes[(size + sizeof(JSMallocBlockHeader) + 7) / 8]];
}

static void *freed_block(size_t size)
{
    void *block = js_malloc_rt(rt, size);
    memset(block, 0xff, size);
    js_free_rt(rt, block);
    return block;
}

static bool is_all(const void *block, uint8_t byte, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (((const uint8_t *)block)[i] != byte)
            return false;
    return true;
}

static void zeroed_memory_comes_from_the_list(void)
{
    for (size_t size = 1; size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader); size++) {
        void *freed = freed_block(size), *block = js_mallocz_rt(rt, size);
        CHECK(block == freed);
        CHECK(is_all(block, 0, size));
        js_free_rt(rt, block);
        CHECK(js_calloc_rt(rt, size, 1) == freed);
        js_free_rt(rt, freed);
    }
    CHECK(js_calloc_rt(rt, SIZE_MAX / 2, 3) == NULL);
    uint8_t *large = js_calloc_rt(rt, 3, 1000);
    CHECK(large && is_all(large, 0, 3000));
    js_free_rt(rt, large);
}

static void a_block_that_grows_takes_a_freed_one(void)
{
    for (size_t size = 1; size < JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader); size += 7) {
        uint8_t *block = js_malloc_rt(rt, size);
        size_t usable = js_malloc_usable_size_rt(rt, block);
        memset(block, 0x5a, usable);
        JS_REF_COUNT(block) = 7;
        JS_GC_TYPE(block) = JS_GC_OBJ_TYPE_SHAPE;
        JS_GC_AGE(block) = 1;
        JS_GC_MARK(block) = 1;
        CHECK(js_realloc_rt(rt, block, usable) == block);
        CHECK(js_realloc_rt(rt, block, 1) == block);
        bool stays_small = usable < JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader);
        void *freed = stays_small ? freed_block(usable + 1) : NULL;
        uint8_t *grown = js_realloc_rt(rt, block, usable + 1);
        CHECK(grown && grown != block && (!stays_small || grown == freed));
        CHECK(is_all(grown, 0x5a, usable));
        CHECK(JS_REF_COUNT(grown) == 7 && JS_GC_TYPE(grown) == JS_GC_OBJ_TYPE_SHAPE && JS_GC_AGE(grown) == 1 && JS_GC_MARK(grown) == 1);
        CHECK(js_malloc_rt(rt, size) == block);
        js_free_rt(rt, block);
        js_free_rt(rt, grown);
    }
    uint8_t *large = js_malloc_rt(rt, 600);
    memset(large, 0x5a, 600);
    large = js_realloc_rt(rt, large, 60000);
    CHECK(large && is_all(large, 0x5a, 600));
    CHECK(js_realloc_rt(rt, large, 0) == NULL);
}

/// Every size gets the smallest block that is large enough.
static void a_size_has_its_block(void)
{
    for (size_t size = 1; size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader); size++) {
        int index = (int)(cache_of(size) - rt->arena_state.cache);
        CHECK(arena_block_sizes[index] >= size + sizeof(JSMallocBlockHeader) && (index == 0 || arena_block_sizes[index - 1] < size + sizeof(JSMallocBlockHeader)));
    }
}

static void a_list_has_an_end(void)
{
    enum { COUNT = 600 };
    static void *blocks[COUNT];
    static const size_t sizes[] = { 8, 32, 72, 200, 504 };
    for (size_t k = 0; k < countof(sizes); k++) {
        js_flush_block_caches(rt);
        size_t size = sizes[k], count = rt->malloc_state.malloc_count, used = rt->malloc_state.malloc_size;
        JSBlockCache *cache = cache_of(size);
        uint32_t limit = cache->limit;
        CHECK(limit <= JS_BLOCK_CACHE_MAX && limit * (size + sizeof(JSMallocBlockHeader)) <= JS_BLOCK_CACHE_BYTES && limit >= 32);
        for (int i = 0; i < COUNT; i++)
            blocks[i] = js_malloc_rt(rt, size);
        for (int i = 0; i < COUNT; i++)
            js_free_rt(rt, blocks[i]);
        CHECK(cache->count == limit);
        uint32_t held = 0;
        for (void *block = cache->head; block; block = *(void **)block)
            held++;
        CHECK(held == limit);
        CHECK(rt->malloc_state.malloc_count == count && rt->malloc_state.malloc_size == used);
        js_flush_block_caches(rt);
        CHECK(cache->count == 0 && !cache->head);
        CHECK(rt->malloc_state.malloc_count == count && rt->malloc_state.malloc_size == used);
    }
}

static int bits_of(const JSArena *arena)
{
    int bits = 0;
    for (int i = 0; i < arena->n_blocks; i++)
        bits += arena->free_bits[i / 64] >> i % 64 & 1;
    return bits;
}

/// What the head of every arena says about its blocks, and whether it stands in the right lists.
static bool arenas_are_right(void)
{
    for (int size = 0; size < JS_ARENA_BLOCK_SIZE_COUNT; size++) {
        struct list_head *el;
        int with_room = 0, listed = 0;
        list_for_each(el, &rt->arena_state.arena_list[size]) {
            JSArena *arena = list_entry(el, JSArena, link);
            if (arena->block_size_idx != size || arena->n_used_blocks == 0 || bits_of(arena) != arena->n_blocks - arena->n_used_blocks)
                return false;
            for (int i = 0; i < arena->n_blocks; i++)
                if (arena_get_block(arena, i)->u.block_idx != i || arena_get_block(arena, i)->block_size_idx != size)
                    return false;
            with_room += arena->n_used_blocks < arena->n_blocks;
        }
        list_for_each(el, &rt->arena_state.free_arena_list[size])
            listed++;
        if (listed != with_room)
            return false;
    }
    return true;
}

static int arenas_of(int size)
{
    struct list_head *el;
    int count = 0;
    list_for_each(el, &rt->arena_state.arena_list[size])
        count++;
    return count;
}

/// What a runtime starts with stands in pages for all sizes; the tests of the arenas need one that has used them up.
static void past_the_start(void)
{
    js_flush_block_caches(rt);
    memset(rt->start_pages.free, 0, sizeof(rt->start_pages.free));
    rt->start_pages.open = NULL;
    rt->start_pages.count = JS_START_PAGES;
}

/// What the head of every start page says about its blocks: each names its own place, and those in use are the ones in no list.
static bool start_pages_are_right(JSRuntime *of)
{
    struct list_head *el;
    uint32_t pages = 0;
    list_for_each(el, &of->start_pages.pages) {
        JSStartPage *page = list_entry(el, JSStartPage, link);
        int blocks = 0, given_back = 0;
        size_t at = (sizeof(JSStartPage) + JS_ARENA_ALIGN - 1) & ~(size_t)(JS_ARENA_ALIGN - 1);
        while (at < page->end) {
            JSMallocBlockHeader *b = (JSMallocBlockHeader *)((uint8_t *)page + at);
            if (b->u.block_idx != (JS_ARENA_IN_START_PAGE | at / 8) || b->block_size_idx >= JS_ARENA_BLOCK_SIZE_COUNT)
                return false;
            at += arena_block_sizes[b->block_size_idx];
            blocks++;
        }
        for (int size = 0; size < JS_ARENA_BLOCK_SIZE_COUNT; size++)
            for (void *next = of->start_pages.free[size]; next; next = *(void **)next)
                given_back += (uintptr_t)next - (uintptr_t)page < JS_ARENA_SIZE;
        if (at != page->end || page->end > JS_ARENA_SIZE || page->n_used_blocks != blocks - given_back)
            return false;
        pages++;
    }
    return pages == of->start_pages.count && pages <= JS_START_PAGES;
}

static void a_runtime_starts_in_pages_for_all_sizes(void)
{
    JSRuntime *other = JS_NewRuntime();
    size_t bare = other->malloc_state.malloc_count;
    JSContext *context = JS_NewContext(other);
    JS_FreeContext(context);
    JS_RunGC(other);
    js_flush_block_caches(other);
#ifdef LOKMA_SHARES_NAMES
    CHECK(other->shared_names || other->malloc_state.malloc_count == bare);
#else
    CHECK(other->malloc_state.malloc_count == bare);
#endif
    size_t after_one = other->malloc_state.malloc_count;
    context = JS_NewContext(other);
    JS_FreeContext(context);
    JS_RunGC(other);
    js_flush_block_caches(other);
    CHECK(other->malloc_state.malloc_count == after_one && start_pages_are_right(other));
    context = JS_NewContext(other);
    CHECK(other && context && other->start_pages.count > 4 && start_pages_are_right(other));
    static const char source[] = "globalThis.list = []; for (let i = 0; i < 500; i++) list.push({ i, name: 'n' + i, at: [i] }); list = null; delete globalThis.Math";
    JSValue value = JS_Eval(context, source, sizeof(source) - 1, "start.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(value));
    JS_FreeValue(context, value);
    JS_RunGC(other);
    CHECK(start_pages_are_right(other));
    JS_FreeContext(context);
    JS_RunGC(other);
    js_flush_block_caches(other);
    CHECK(start_pages_are_right(other) && other->start_pages.count < JS_START_PAGES);
    JSContext *again = JS_NewContext(other);
    CHECK(again && start_pages_are_right(other));
    JS_FreeContext(again);
    JS_FreeRuntime(other);
}

static void start_pages_that_are_empty_go_back(void)
{
    JSRuntime *other = JS_NewRuntime();
    js_flush_block_caches(other);
    uint32_t pages = other->start_pages.count;
    size_t used = other->malloc_state.malloc_size, count = other->malloc_state.malloc_count;
    static void *blocks[3000];
    for (int turn = 0; turn < 3; turn++) {
        for (size_t i = 0; i < countof(blocks); i++) {
            size_t size = 8 + (i % 7) * 40;
            blocks[i] = js_malloc_rt(other, size);
            memset(blocks[i], (int)i, size);
        }
        CHECK(other->start_pages.count == JS_START_PAGES && start_pages_are_right(other));
        for (size_t i = 0; i < countof(blocks); i++)
            CHECK(is_all(blocks[i], (uint8_t)i, 8 + (i % 7) * 40));
        for (size_t i = 0; i < countof(blocks); i += 2)
            js_free_rt(other, blocks[i]);
        js_flush_block_caches(other);
        CHECK(start_pages_are_right(other));
        void *back = js_malloc_rt(other, 48);
        CHECK(back && start_pages_are_right(other));
        js_free_rt(other, back);
        for (size_t i = 1; i < countof(blocks); i += 2)
            js_free_rt(other, blocks[i]);
        js_flush_block_caches(other);
        CHECK(start_pages_are_right(other) && other->start_pages.count <= pages + 1);
        CHECK(other->malloc_state.malloc_size == used && other->malloc_state.malloc_count == count);
    }
    JS_FreeRuntime(other);
}

static void the_room_of_start_pages_counts_the_open_one(void)
{
    JSRuntime *other = JS_NewRuntime();
    static void *blocks[200];
    int count = 0;
    JSStartPage *page = other->start_pages.open;
    while (other->start_pages.open == page)
        blocks[count++] = js_malloc_rt(other, 200);
    size_t whole = other->malloc_state.malloc_size + js_start_pages_room(other);
    for (int i = 0; i < 3; i++)
        blocks[count++] = js_malloc_rt(other, 40);
    CHECK(other->malloc_state.malloc_size + js_start_pages_room(other) == whole);
    while (count)
        js_free_rt(other, blocks[--count]);
    js_flush_block_caches(other);
    CHECK(start_pages_are_right(other));
    JS_FreeRuntime(other);
}

static void a_second_free_of_a_start_block_stops_the_process(void)
{
    JSRuntime *other = JS_NewRuntime();
    fflush(NULL);
    pid_t child = fork();
    if (!child) {
        close(2);
        void *block = js_malloc_rt(other, 40);
        js_free_rt(other, block);
        js_flush_block_caches(other);
        js_free_rt(other, block);
        js_flush_block_caches(other);
        _exit(0);
    }
    int status = 0;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    JS_FreeRuntime(other);
}

static void layouts_have_no_room_until_one_is_written_down(void)
{
    static const char source[] = "var rows = []; for (var i = 0; i < 50; i++) { var o = {}; o.a = i; o.b = i; o.c = i; rows.push(o); }";
    JSRuntime *other = JS_NewRuntime();
    JSContext *context = JS_NewContext(other);
    other->keeps_shapes = false;
    JSValue value = JS_Eval(context, source, sizeof(source) - 1, "layouts.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(value) && !other->shape_history);
    JS_FreeValue(context, value);
    other->keeps_shapes = true;
    value = JS_Eval(context, source, sizeof(source) - 1, "layouts.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(value) && other->shape_history);
    JS_FreeValue(context, value);
    JS_FreeContext(context);
    JS_FreeRuntime(other);
}

#ifdef LOKMA_SHARES_NAMES
/// A limit just above what the runtime holds at its birth is kept when every built-in name is turned into a value. The copies come from
/// the C library, past the allocator of the runtime; their room is charged at birth, and without the charge the runtime would be born
/// with less than that room alone.
static void every_built_in_name_fits_under_the_limit(void)
{
    JSRuntime *other = JS_NewRuntimeWithSharedNames(NULL, NULL);
    size_t held_back = JS_GetHeldBackBytes(other), limit;
    static JSValue kept[JS_ATOM_END];
    CHECK(other && other->shared_names && held_back > 8192);
    CHECK(other->malloc_state.malloc_size > held_back + sizeof(JSRuntime) + other->atom_size * sizeof(*other->atom_array));
    JSContext *context = JS_NewContext(other);
    CHECK(context);
    JS_RunGC(other);
    limit = other->malloc_state.malloc_size + 4096;
    JS_SetMemoryLimit(other, limit);
    for (JSAtom atom = 1; atom < JS_ATOM_END; atom++) {
        kept[atom] = JS_AtomToValue(context, atom);
        CHECK(!JS_IsException(kept[atom]) && !js_atom_is_shared(other, atom));
    }
    size_t copies = 0;
    for (JSAtom atom = 1; atom < JS_ATOM_END; atom++)
        copies += js__malloc_usable_size(js_rc(other->atom_array[atom])) + 8;
    CHECK(copies <= held_back);
    CHECK(other->malloc_state.malloc_size <= limit);
    for (JSAtom atom = 1; atom < JS_ATOM_END; atom++)
        JS_FreeValue(context, kept[atom]);
    JS_FreeContext(context);
    JS_FreeRuntime(other);
}

static void *use_the_names(void *self)
{
    static const char source[] = "Object.keys({ length: 1, name: 2, message: 3 }).join() + typeof Symbol.iterator + Math[Symbol.toStringTag] + Reflect.ownKeys(globalThis).length";
    bool right = true;
    for (int round = 0; round < 20; round++) {
        JSRuntime *other = JS_NewRuntimeWithSharedNames(NULL, NULL);
        JSContext *context = JS_NewContext(other);
        JSValue value = JS_Eval(context, source, sizeof(source) - 1, "names.js", JS_EVAL_TYPE_GLOBAL);
        right &= !JS_IsException(value);
        JS_FreeValue(context, value);
        JS_FreeContext(context);
        JS_FreeRuntime(other);
    }
    return right ? self : NULL;
}

static void threads_share_the_names(void)
{
    pthread_t threads[8];
    for (size_t i = 0; i < countof(threads); i++)
        CHECK(!pthread_create(&threads[i], NULL, use_the_names, &threads[i]));
    for (size_t i = 0; i < countof(threads); i++) {
        void *right = NULL;
        CHECK(!pthread_join(threads[i], &right) && right);
    }
}
#endif

static void an_empty_list_takes_a_batch(void)
{
    static const size_t sizes[] = { 8, 16, 48, 72, 104, 248, 504 };
    past_the_start();
    for (size_t k = 0; k < countof(sizes); k++) {
        js_flush_block_caches(rt);
        JSBlockCache *cache = cache_of(sizes[k]);
        int size = cache - rt->arena_state.cache;
        size_t count = rt->malloc_state.malloc_count, used = rt->malloc_state.malloc_size;
        struct list_head *arenas = &rt->arena_state.free_arena_list[size];
        JSArena *first = list_empty(arenas) ? NULL : list_entry(arenas->next, JSArena, free_link);
        int room = first ? first->n_blocks - first->n_used_blocks : arena_block_counts[size];
        void *block = js_malloc_rt(rt, sizes[k]);
        CHECK(block && (int)cache->count == min_int(JS_ARENA_BATCH, room) - 1 && rt->malloc_state.malloc_count == count + 1);
        uint32_t held = 0;
        for (void *next = cache->head; next; next = *(void **)next) {
            CHECK(next != block && js_malloc_usable_size_rt(rt, next) == js_malloc_usable_size_rt(rt, block));
            held++;
        }
        CHECK(held == cache->count && arenas_are_right());
        static void *blocks[2000];
        void *spare = cache->head;
        blocks[0] = js_malloc_rt(rt, sizes[k]);
        CHECK(!spare || (blocks[0] == spare && cache->count == held - 1));
        memset(blocks[0], 0, sizes[k]);
        for (size_t i = 1; i < countof(blocks); i++) {
            blocks[i] = js_malloc_rt(rt, sizes[k]);
            memset(blocks[i], (int)i, sizes[k]);
        }
        CHECK(arenas_are_right() && arenas_of(size) >= (int)(countof(blocks) / arena_block_counts[size]));
        for (size_t i = 0; i < countof(blocks); i++)
            CHECK(is_all(blocks[i], (uint8_t)i, sizes[k]));
        for (size_t i = 0; i < countof(blocks); i += 2)
            js_free_rt(rt, blocks[i]);
        CHECK(arenas_are_right());
        for (size_t i = 1; i < countof(blocks); i += 2)
            js_free_rt(rt, blocks[i]);
        js_free_rt(rt, block);
        js_flush_block_caches(rt);
        CHECK(arenas_are_right());
        CHECK(rt->malloc_state.malloc_count == count && rt->malloc_state.malloc_size == used);
    }
}

static void a_batch_respects_the_limit(void)
{
    js_flush_block_caches(rt);
    size_t limit = rt->malloc_state.malloc_limit, count = rt->malloc_state.malloc_count;
    rt->malloc_state.malloc_limit = rt->malloc_state.malloc_size + 1;
    CHECK(js_malloc_rt(rt, 72) == NULL && js_mallocz_rt(rt, 200) == NULL);
    CHECK(cache_of(72)->count == 0 && !cache_of(72)->head && rt->malloc_state.malloc_count == count);
    rt->malloc_state.malloc_limit = limit;
    void *block = js_malloc_rt(rt, 72);
    CHECK(block);
    js_free_rt(rt, block);
    CHECK(arenas_are_right());
}

static int freed_count;
static const void *freed_last;

static void count_freed(JSRuntime *of, void *block)
{
    freed_count++;
    freed_last = block;
}

static void the_free_hook_hears_of_a_block_that_moves(void)
{
    void *block = js_malloc_rt(rt, 32);
    JS_SetFreeHook(rt, count_freed);
    CHECK(js_realloc_rt(rt, block, 30) == block && freed_count == 0);
    void *grown = js_realloc_rt(rt, block, 100);
    CHECK(freed_count == 1 && freed_last == block);
    JS_SetFreeHook(rt, NULL);
    js_free_rt(rt, grown);
}

static void scripts_that_grow_and_shrink(void)
{
    CHECK(holds("var right = true;"
                "for (let round = 0; round < 40; round++) {"
                " const objects = [], list = [];"
                " for (let i = 0; i < 700; i++) { const o = {}; for (let k = 0; k < i % 9; k++) o['k' + k] = i + k; objects.push(o); list.push(new Map([[i, o]]), Promise.resolve(i)); }"
                " for (let i = 0; i < 700; i++) for (let k = 0; k < i % 9; k++) right &&= objects[i]['k' + k] === i + k;"
                " for (let i = 0; i < 700; i++) right &&= list[i * 2].get(i) === objects[i];"
                "}"
                "right"));
}

#ifndef FORCE_GC_AT_MALLOC
/// All that a poor runtime may hold at a time. With a collection at every allocation this many objects take minutes.
enum { POOR_BYTES = 8 << 20, POOR_RESERVE = 256 << 10 };
static size_t poor_bytes;

static void *poor_got(void *block, size_t before)
{
    poor_bytes += block ? malloc_usable_size(block) - before : 0;
    return block;
}

static void *poor_malloc(void *opaque, size_t size)
{
    return poor_bytes + size > POOR_BYTES ? NULL : poor_got(malloc(size), 0);
}

static void *poor_calloc(void *opaque, size_t count, size_t size)
{
    return poor_bytes + count * size > POOR_BYTES ? NULL : poor_got(calloc(count, size), 0);
}

static void poor_free(void *opaque, void *block)
{
    poor_bytes -= block ? malloc_usable_size(block) : 0;
    free(block);
}

static void *poor_realloc(void *opaque, void *block, size_t size)
{
    size_t before = block ? malloc_usable_size(block) : 0;
    return poor_bytes - before + size > POOR_BYTES ? NULL : poor_got(realloc(block, size), before);
}

static void the_reserve_makes_the_error(void)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
    static const char source[] =
        "(rounds => { const told = [];"
        "  for (let round = 0; round < rounds; round++) {"
        "    let all = [], last = null;"
        "    try { for (;;) all.push({ a: 1, b: null }, last = { last }) } catch (error) { all = last = null; told.push(String(error)) }"
        "  }"
        "  return told.join() })(4)";
    for (int has_reserve = 0; has_reserve < 2; has_reserve++) {
        JSRuntime *poor_rt = JS_NewRuntime2(&poor, NULL);
        JSContext *poor_ctx = JS_NewContext(poor_rt);
        size_t before = poor_bytes, counted = poor_rt->malloc_state.malloc_size;
        JS_SetMemoryReserve(poor_rt, has_reserve ? POOR_RESERVE : 0);
        CHECK(poor_bytes - before >= (has_reserve ? POOR_RESERVE : 0) && poor_rt->malloc_state.malloc_size == counted);
        JSValue told = JS_Eval(poor_ctx, source, strlen(source), "poor.js", JS_EVAL_TYPE_GLOBAL);
        const char *text = JS_ToCString(poor_ctx, told);
        bool has_all = text && !strcmp(text, "RangeError: Out of memory,RangeError: Out of memory,RangeError: Out of memory,RangeError: Out of memory");
        if (has_reserve)
            CHECK(has_all);
        else
            CHECK(text && strstr(text, "null"));
        JS_FreeCString(poor_ctx, text);
        JS_FreeValue(poor_ctx, told);
        JS_RunGC(poor_rt);
        CHECK((poor_rt->reserve != NULL) == has_reserve);
        JS_FreeContext(poor_ctx);
        JS_FreeRuntime(poor_rt);
        CHECK(poor_bytes == 0);
    }
}
#endif

RUN_TESTS(
    { "zeroed memory comes from the list of freed blocks", zeroed_memory_comes_from_the_list },
    { "a block that grows takes a freed one and becomes one", a_block_that_grows_takes_a_freed_one },
    { "a size has its block", a_size_has_its_block },
    { "a list has an end, in bytes and in blocks", a_list_has_an_end },
    { "a runtime starts in pages for all sizes", a_runtime_starts_in_pages_for_all_sizes },
    { "start pages that are empty go back", start_pages_that_are_empty_go_back },
    { "the room of start pages counts the open one", the_room_of_start_pages_counts_the_open_one },
    { "a second free of a start block stops the process", a_second_free_of_a_start_block_stops_the_process },
    { "layouts have no room until one is written down", layouts_have_no_room_until_one_is_written_down },
#ifdef LOKMA_SHARES_NAMES
    { "every built-in name fits under the limit", every_built_in_name_fits_under_the_limit },
    { "threads share the names", threads_share_the_names },
#endif
    { "an empty list takes a batch", an_empty_list_takes_a_batch },
    { "a batch respects the limit", a_batch_respects_the_limit },
    { "the free hook hears of a block that moves", the_free_hook_hears_of_a_block_that_moves },
#ifndef FORCE_GC_AT_MALLOC
    { "the reserve makes the error", the_reserve_makes_the_error },
#endif
    { "scripts that grow and shrink", scripts_that_grow_and_shrink })
