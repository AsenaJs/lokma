#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// The flags of this unit turn the small blocks on, which a build with the address sanitizer leaves out.
_Static_assert(!JS_ARENA_LARGE_BLOCKS_ONLY, "this unit asks for the small blocks");

static JSBlockCache *cache_of(size_t size)
{
    return &rt->arena_state.cache[arena_get_size_index(((size + 7) & ~(size_t)7) + sizeof(JSMallocBlockHeader))];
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

RUN_TESTS(
    { "zeroed memory comes from the list of freed blocks", zeroed_memory_comes_from_the_list },
    { "a block that grows takes a freed one and becomes one", a_block_that_grows_takes_a_freed_one },
    { "a list has an end, in bytes and in blocks", a_list_has_an_end },
    { "the free hook hears of a block that moves", the_free_hook_hears_of_a_block_that_moves },
    { "scripts that grow and shrink", scripts_that_grow_and_shrink })
