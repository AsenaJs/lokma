static no_inline bool js_collect_young(JSRuntime *rt);
static void js_plan_young(JSRuntime *rt);

/// The most room that forgotten layouts can ask for.
#define JS_MOST_ROOM_FOR_LAYOUTS ((size_t)4 << 20)

/// How far the heap may grow after a collection of everything: by half, and by twice the size of the layouts that this collection has made the program learn again. Else learning alone fills the room of a small heap, and each collection leads to the next one.
static size_t js_room_after_collection(const JSRuntime *rt)
{
    size_t half = rt->malloc_state.malloc_size >> 1, layouts = rt->forgotten * 2;

    if (layouts > JS_MOST_ROOM_FOR_LAYOUTS)
        layouts = JS_MOST_ROOM_FOR_LAYOUTS;
    return half > layouts ? half : layouts;
}

/// Two small collections fit into the room before the next one of everything, or a heap of less than 2 MB would only ever be
/// walked as a whole, as one below twice JS_YOUNG_LEAST_STEP still is, and each time it would forget its layouts. Whoever sets a limit after a collection calls this and then js_plan_young().
/// A runtime with a limit of memory keeps the large step: with the small one objects grow old sooner, and a program that makes and drops
/// long lists may need a little more memory at its highest point.
static void js_set_young_step(JSRuntime *rt)
{
    size_t used = rt->malloc_state.malloc_size, limit = rt->malloc_gc_threshold, step = limit > used ? (limit - used) / 2 : 0;

    if (step < JS_YOUNG_LEAST_STEP)
        step = JS_YOUNG_LEAST_STEP;
    rt->young_step = step < JS_YOUNG_STEP && !rt->malloc_state.malloc_limit ? step : JS_YOUNG_STEP;
}

/// A small collection that came after less than JS_YOUNG_STEP has to find a quarter of garbage among what it looks at. Else that step rests
/// for the next collections of everything: for 1, then 3, 7 and at most 15. Garbage that is old when it dies is not found by looking more often.
static no_inline void js_judge_young(JSRuntime *rt, bool has_paid)
{
    if (rt->young_step == JS_YOUNG_STEP || rt->young_rest)
        return;
    rt->young_failures = has_paid ? 0 : rt->young_failures < 4 ? rt->young_failures + 1 : 4;
    if (has_paid)
        return;
    rt->young_rest = 1 << rt->young_failures;
    js_plan_young(rt);
}

/// A full collection that nobody has asked for by name. It is put off while something is being freed.
static no_inline void js_collect_all(JSRuntime *rt)
{
    if (rt->gc_phase != JS_GC_PHASE_NONE)
        return;
#ifdef ENABLE_DUMPS
    if (check_dump_flag(rt, JS_DUMP_GC)) {
        printf("GC: size=%zd\n", rt->malloc_state.malloc_size);
    }
#endif
    if (unlikely(rt->collection_hook))
        rt->collection_hook(rt, false);
    JS_RunGC(rt);
    if (rt->malloc_gc_threshold != SIZE_MAX)
        rt->malloc_gc_threshold = rt->malloc_state.malloc_size + js_room_after_collection(rt);
    js_set_young_step(rt);
    js_plan_young(rt);
    if (unlikely(rt->collection_hook))
        rt->collection_hook(rt, true);
}

/// Not while an error of out of memory is made: whoever asked for memory in vain may have taken a shape or an object apart, and puts it
/// together again when js_malloc() has answered.
static void js_trigger_gc(JSRuntime *rt, size_t size)
{
    bool force_gc;
#ifdef FORCE_GC_AT_MALLOC
    force_gc = true;
#else
    force_gc = ((rt->malloc_state.malloc_size + size) >
                rt->malloc_gc_threshold);
#endif
    if (force_gc && likely(!rt->in_out_of_memory)) {
        js_collect_all(rt);
    } else if (unlikely(rt->malloc_state.malloc_size + size > rt->young_threshold) && !rt->in_out_of_memory) {
        if (rt->collection_waits)
            js_collect_all(rt);
        else if (rt->malloc_gc_threshold != SIZE_MAX)
            js_judge_young(rt, js_collect_young(rt));
    }
}

void JS_SetCollectionHook(JSRuntime *rt, JSCollectionHook *hook)
{
    rt->collection_hook = hook;
}

static void js_free_counted_script(JSRuntime *rt, JSCountedScript *script)
{
    js_free_rt(rt, script->filename);
    js_free_rt(rt, script->ranges);
    js_free_rt(rt, script);
}

void JS_SetBlockCounting(JSRuntime *rt, bool is_on)
{
    if (is_on)
        rt->counts_blocks++;
    else if (rt->counts_blocks > 0)
        rt->counts_blocks--;
}

const JSCountedScript *JS_GetCountedScript(JSRuntime *rt, int index)
{
    return index >= 0 && index < rt->counted_count ? rt->counted[index] : NULL;
}

void JS_SetFreeHook(JSRuntime *rt, JSFreeHook *hook)
{
    rt->free_hook = hook;
}

static size_t js_malloc_usable_size_unknown(const void *ptr)
{
    return 0;
}

/* max overhead for size >= 64: 12.5% */
#define ARENA_BLOCK_SIZES(X) \
    X(16) X(24) X(32) X(40) X(48) X(56) X(64) X(72) X(80) X(88) X(96) X(104) X(112) X(120) X(128) \
    X(144) X(160) X(176) X(192) X(208) X(224) X(240) X(256) \
    X(288) X(320) X(352) X(384) X(416) X(448) X(480) X(512)

#define ARENA_ROOM(words, size) ((JS_ARENA_SIZE - sizeof(JSArena) - (words) * sizeof(uint64_t)) / (size))
#define ARENA_WORDS(size) (ARENA_ROOM(1, size) <= 64 ? 1 : ARENA_ROOM(2, size) <= 128 ? 2 : ARENA_ROOM(3, size) <= 192 ? 3 : 4)
#define ARENA_BLOCKS(size) ARENA_ROOM(ARENA_WORDS(size), size)

#define X(size) size,
static const uint16_t arena_block_sizes[JS_ARENA_BLOCK_SIZE_COUNT] = { ARENA_BLOCK_SIZES(X) };
#undef X

/// Where the first block of an arena stands, and how many there are, for each size.
#define X(size) sizeof(JSArena) + ARENA_WORDS(size) * sizeof(uint64_t),
static const uint8_t arena_blocks_at[JS_ARENA_BLOCK_SIZE_COUNT] = { ARENA_BLOCK_SIZES(X) };
#undef X
#define X(size) ARENA_BLOCKS(size),
static const uint8_t arena_block_counts[JS_ARENA_BLOCK_SIZE_COUNT] = { ARENA_BLOCK_SIZES(X) };
#undef X
#define X(size) _Static_assert(ARENA_BLOCKS(size) <= 64 * ARENA_WORDS(size) && ARENA_BLOCKS(size) <= UINT8_MAX, "every block has a bit");
ARENA_BLOCK_SIZES(X)
#undef X

static inline JSMallocBlockHeader *arena_zero_block(JSRuntime *rt)
{
    return (JSMallocBlockHeader *)rt->arena_state.zero_size_block;
}

static void js_arena_init(JSRuntime *rt)
{
    JSArenaState *s = &rt->arena_state;
    int i;
    arena_zero_block(rt)->u.block_idx = JS_ARENA_FREE_NIL;
    init_list_head(&rt->start_pages.pages);
    for (i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        init_list_head(&s->arena_list[i]);
        init_list_head(&s->free_arena_list[i]);
        s->cache[i].limit = min_int(JS_BLOCK_CACHE_BYTES / arena_block_sizes[i], JS_BLOCK_CACHE_MAX);
    }
}

static inline JSMallocBlockHeader *arena_get_block(JSArena *ar, unsigned int idx)
{
    return (JSMallocBlockHeader *)((uint8_t *)ar + arena_blocks_at[ar->block_size_idx] + (size_t)idx * arena_block_sizes[ar->block_size_idx]);
}

static no_inline JSArena *arena_new(JSRuntime *rt, int block_size_idx)
{
    JSMallocBlockHeader *b;
    JSArena *ar;
    int n_blocks = arena_block_counts[block_size_idx], i;

    ar = rt->mf.js_malloc(rt->malloc_state.opaque,
                          arena_blocks_at[block_size_idx] + (size_t)n_blocks * arena_block_sizes[block_size_idx]);
    if (!ar)
        return NULL;
    ar->block_size_idx = block_size_idx;
    ar->n_blocks = n_blocks;
    ar->n_used_blocks = 0;
    for (i = 0; i < n_blocks; i += 64)
        ar->free_bits[i / 64] = n_blocks - i >= 64 ? UINT64_MAX : ((uint64_t)1 << (n_blocks - i)) - 1;
    for (i = 0; i < n_blocks; i++) {
        b = arena_get_block(ar, i);
        b->u.block_idx = i;
        b->block_size_idx = block_size_idx;
    }
    list_add(&ar->link, &rt->arena_state.arena_list[block_size_idx]);
    list_add(&ar->free_link, &rt->arena_state.free_arena_list[block_size_idx]);
    return ar;
}

/// An arena with at least one free block. NULL without memory.
static inline JSArena *arena_with_room(JSRuntime *rt, int block_size_idx)
{
    struct list_head *head = &rt->arena_state.free_arena_list[block_size_idx];
    if (unlikely(list_empty(head)))
        return arena_new(rt, block_size_idx);
    return list_entry(head->next, JSArena, free_link);
}

static no_inline void *arena_malloc_large(JSRuntime *rt, size_t size)
{
    JSMallocBlockHeader *b;
    b = rt->mf.js_malloc(rt->malloc_state.opaque,
                         sizeof(JSMallocBlockHeader) + size);
    if (!b)
        return NULL;
    b->u.block_idx = JS_ARENA_FREE_NIL;
    b->block_size_idx = 0xff; /* fail safe */
    return b->user_data;
}

static no_inline void *arena_calloc_large(JSRuntime *rt, size_t size)
{
    JSMallocBlockHeader *b;
    b = rt->mf.js_calloc(rt->malloc_state.opaque, 1,
                         sizeof(JSMallocBlockHeader) + size);
    if (!b)
        return NULL;
    b->u.block_idx = JS_ARENA_FREE_NIL;
    b->block_size_idx = 0xff; /* fail safe */
    return b->user_data;
}

/// A block of its own. The small sizes come from js_malloc_batch().
static void js_count_steps_done(JSRuntime *rt, size_t steps);

/// Counts work that is done, where no error can be given: the next place that asks the host does it sooner, in every context. A step is about as
/// long as a turn of a loop in a script. This is the one means for a pass over a long value, so it stands where all of them come by: at a large
/// block of memory, at the C string of a text, at its hash, and at the search with an expression. It is a call, so a short function that runs often
/// counts with js_count_quietly().
static inline void js_count_steps(JSRuntime *rt, size_t steps)
{
    if (unlikely(steps >= 16))
        js_count_steps_done(rt, steps);
}

/// The steps for bytes that are written, copied, compared or cleared once.
static inline size_t js_steps_of_bytes(size_t size)
{
    return size / 256;
}

/// The steps for letters that are read one by one.
static inline size_t js_steps_of_letters(size_t length)
{
    return length / 32;
}

static void *js_arena_malloc(JSRuntime *rt, size_t size)
{
    if (unlikely(size == 0))
        return arena_zero_block(rt)->user_data;
    return arena_malloc_large(rt, size);
}

static inline JSStartPage *start_page_of(JSMallocBlockHeader *b)
{
    return (JSStartPage *)((uint8_t *)b - (size_t)(b->u.block_idx & ~JS_ARENA_IN_START_PAGE) * 8);
}

/// A block of the size from a start page, given back or new. NULL when no page may be added, or without memory.
static void *js_start_block(JSRuntime *rt, int block_size_idx)
{
    JSStartPages *start = &rt->start_pages;
    size_t block_size = arena_block_sizes[block_size_idx];
    JSStartPage *page = start->open;
    JSMallocBlockHeader *b;
    void *ptr = start->free[block_size_idx];

    if (ptr) {
        start->free[block_size_idx] = *(void **)ptr;
        start_page_of(container_of(ptr, JSMallocBlockHeader, user_data))->n_used_blocks++;
        return ptr;
    }
    if (!page || page->end + block_size > JS_ARENA_SIZE) {
        if (start->count >= JS_START_PAGES)
            return NULL;
        page = rt->mf.js_malloc(rt->malloc_state.opaque, JS_ARENA_SIZE);
        if (!page)
            return NULL;
        page->n_used_blocks = 0;
        page->end = (sizeof(JSStartPage) + JS_ARENA_ALIGN - 1) & ~(size_t)(JS_ARENA_ALIGN - 1);
        list_add(&page->link, &start->pages);
        start->open = page;
        start->count++;
    }
    b = (JSMallocBlockHeader *)((uint8_t *)page + page->end);
    b->u.block_idx = JS_ARENA_IN_START_PAGE | page->end / 8;
    b->block_size_idx = block_size_idx;
    page->end += block_size;
    page->n_used_blocks++;
    return b->user_data;
}

/// Takes a page that holds no block in use out of the lists and frees it.
static no_inline void js_start_drop_page(JSRuntime *rt, JSStartPage *page)
{
    JSStartPages *start = &rt->start_pages;

    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        void **from = &start->free[i];
        while (*from) {
            if ((uintptr_t)*from - (uintptr_t)page < JS_ARENA_SIZE)
                *from = *(void **)*from;
            else
                from = (void **)*from;
        }
    }
    if (start->open == page)
        start->open = NULL;
    start->count--;
    list_del(&page->link);
    rt->mf.js_free(rt->malloc_state.opaque, page);
}

/// A build with assertions stops at a block that is in the list already, which a second js_free() of it would put there again.
static no_inline void js_start_give_back(JSRuntime *rt, JSMallocBlockHeader *b)
{
    JSStartPage *page = start_page_of(b);

#ifndef NDEBUG
    for (void *next = rt->start_pages.free[b->block_size_idx]; next; next = *(void **)next)
        assert(next != b->user_data);
#endif
    *(void **)b->user_data = rt->start_pages.free[b->block_size_idx];
    rt->start_pages.free[b->block_size_idx] = b->user_data;
    if (unlikely(--page->n_used_blocks == 0))
        js_start_drop_page(rt, page);
}

/// What the start pages hold that a block can still be made of: what was given back, and the rest of the open page.
static size_t js_start_pages_room(JSRuntime *rt)
{
    JSStartPage *open = rt->start_pages.open;
    size_t room = open ? JS_ARENA_SIZE - open->end : 0;

    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        for (void *next = rt->start_pages.free[i]; next; next = *(void **)next)
            room += arena_block_sizes[i];
    return room;
}

static inline void arena_give_back(JSRuntime *rt, JSMallocBlockHeader *b)
{
    unsigned int block_idx = b->u.block_idx, block_size_idx = b->block_size_idx, used;
    JSArena *ar;

    if (unlikely(block_idx & JS_ARENA_IN_START_PAGE)) {
        js_start_give_back(rt, b);
        return;
    }
    ar = (JSArena *)((uint8_t *)b - (size_t)arena_block_sizes[block_size_idx] * block_idx - arena_blocks_at[block_size_idx]);
    assert(!(ar->free_bits[block_idx / 64] >> block_idx % 64 & 1));
    ar->free_bits[block_idx / 64] |= (uint64_t)1 << block_idx % 64;
    used = ar->n_used_blocks--;
    if (unlikely(used == ar->n_blocks))
        list_add(&ar->free_link, &rt->arena_state.free_arena_list[block_size_idx]);
    if (unlikely(used == 1)) {
        list_del(&ar->link);
        list_del(&ar->free_link);
        rt->mf.js_free(rt->malloc_state.opaque, ar);
    }
}

static void js_arena_free(JSRuntime *rt, void *ptr)
{
    JSMallocBlockHeader *b;

    if (!ptr)
        return;
    b = container_of(ptr, JSMallocBlockHeader, user_data);
    if (unlikely(b->u.block_idx == JS_ARENA_FREE_NIL)) {
        /* large or zero-size block */
        if (b == arena_zero_block(rt)) {
            /* nothing to do */
        } else {
            rt->mf.js_free(rt->malloc_state.opaque, b);
        }
    } else {
        arena_give_back(rt, b);
    }
}

static size_t js_arena_usable_size(JSRuntime *rt, const void *ptr)
{
    const JSMallocBlockHeader *b;

    if (!ptr)
        return 0;
    b = container_of(ptr, JSMallocBlockHeader, user_data);
    if (b->u.block_idx == JS_ARENA_FREE_NIL) {
        if (b == arena_zero_block(rt)) {
            return 0;
        } else {
            size_t size = rt->mf.js_malloc_usable_size(b);
            if (size != 0)
                size -= sizeof(JSMallocBlockHeader);
            return size;
        }
    } else {
        return arena_block_sizes[b->block_size_idx] - sizeof(JSMallocBlockHeader);
    }
}

static void *js_arena_realloc(JSRuntime *rt, void *ptr, size_t size)
{
    JSMallocBlockHeader *b, *nb;

    /* js_realloc_rt already handles ptr == NULL, size == 0 and small blocks */
    b = container_of(ptr, JSMallocBlockHeader, user_data);
    if (b == arena_zero_block(rt))
        return js_arena_malloc(rt, size);
    nb = rt->mf.js_realloc(rt->malloc_state.opaque, b,
                           sizeof(JSMallocBlockHeader) + size);
    if (!nb)
        return NULL;
    nb->u.block_idx = JS_ARENA_FREE_NIL;
    nb->block_size_idx = 0xff;
    return nb->user_data;
}

static void *js_arena_calloc(JSRuntime *rt, size_t count, size_t size)
{
    return arena_calloc_large(rt, count * size); /* overflow already checked by js_calloc_rt */
}

// normally a no-op, empty arenas are freed eagerly
static void js_arena_free_all(JSRuntime *rt)
{
    JSArenaState *s = &rt->arena_state;
    struct list_head *el, *el1;
    int i;

    memset(s->cache, 0, sizeof(s->cache));
    list_for_each_safe(el, el1, &rt->start_pages.pages) {
        rt->mf.js_free(rt->malloc_state.opaque, list_entry(el, JSStartPage, link));
    }
    init_list_head(&rt->start_pages.pages);
    rt->start_pages.open = NULL;
    rt->start_pages.count = 0;
    memset(rt->start_pages.free, 0, sizeof(rt->start_pages.free));
    for (i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        list_for_each_safe(el, el1, &s->arena_list[i]) {
            JSArena *ar = list_entry(el, JSArena, link);
            rt->mf.js_free(rt->malloc_state.opaque, ar);
        }
        init_list_head(&s->arena_list[i]);
        init_list_head(&s->free_arena_list[i]);
    }
}

void *js_calloc_rt(JSRuntime *rt, size_t count, size_t size)
{
    void *ptr;
    JSMallocState *s;

    /* Do not allocate zero bytes: behavior is platform dependent */
    assert(count != 0 && size != 0);

    if (size > 0)
        if (unlikely(count != (count * size) / size))
            return NULL;

    if (likely(count * size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader)) && !JS_ARENA_LARGE_BLOCKS_ONLY) {
        ptr = js_malloc_rt(rt, count * size);
        return likely(ptr) ? memset(ptr, 0, count * size) : NULL;
    }

    s = &rt->malloc_state;
    /* When malloc_limit is 0 (unlimited), malloc_limit - 1 will be SIZE_MAX. */
    if (unlikely(s->malloc_size + (count * size) > s->malloc_limit - 1))
        return NULL;

    ptr = js_arena_calloc(rt, count, size);
    if (!ptr)
        return NULL;

    js_count_steps(rt, js_steps_of_bytes(count * size));
    s->malloc_count++;
    s->malloc_size += js_arena_usable_size(rt, ptr) + MALLOC_OVERHEAD;
    return ptr;
}

#define I4(i) i, i, i, i
/// The index in arena_block_sizes for a size with its header, in steps of 8 bytes.
static const uint8_t arena_size_indexes[JS_ARENA_MAX_SMALL_SIZE / 8 + 1] = {
    0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    15, 15, 16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 21, 21, 22, 22,
    I4(23), I4(24), I4(25), I4(26), I4(27), I4(28), I4(29), I4(30),
};
#undef I4

static no_inline void *js_malloc_slow(JSRuntime *rt, size_t size)
{
    void *ptr;
    JSMallocState *s;

    /* Do not allocate zero bytes: behavior is platform dependent */
    if (unlikely(size == 0))
        return NULL;

    s = &rt->malloc_state;
    /* When malloc_limit is 0 (unlimited), malloc_limit - 1 will be SIZE_MAX. */
    if (unlikely(s->malloc_size + size > s->malloc_limit - 1))
        return NULL;

    ptr = js_arena_malloc(rt, size);
    if (!ptr)
        return NULL;

    js_count_steps(rt, js_steps_of_bytes(size));
    s->malloc_count++;
    s->malloc_size += js_arena_usable_size(rt, ptr) + MALLOC_OVERHEAD;
    return ptr;
}

#define JS_ARENA_BATCH 16

/// A block for a size whose list is empty: one of a start page, or one of an arena and up to 15 more into the list. A size that has
/// an arena with room is past its start and takes from there, where its blocks lie together. Nothing is read from a block that nobody has used for long.
static no_inline void *js_malloc_batch(JSRuntime *rt, int block_size_idx)
{
    JSMallocState *s = &rt->malloc_state;
    JSBlockCache *cache = &rt->arena_state.cache[block_size_idx];
    size_t block_size = arena_block_sizes[block_size_idx], size = block_size - sizeof(JSMallocBlockHeader) + MALLOC_OVERHEAD;
    void *ptr, *head = NULL;
    uint8_t *blocks;
    uint64_t bits;
    JSArena *ar;
    int left, word;

    assert(!cache->head && cache->count == 0);
    if (unlikely(s->malloc_size + size > s->malloc_limit - 1))
        return NULL;
    ptr = list_empty(&rt->arena_state.free_arena_list[block_size_idx]) ? js_start_block(rt, block_size_idx) : NULL;
    if (ptr) {
        s->malloc_count++;
        s->malloc_size += size;
        return ptr;
    }
    ar = arena_with_room(rt, block_size_idx);
    if (unlikely(!ar))
        return NULL;
    left = min_int(JS_ARENA_BATCH, ar->n_blocks - ar->n_used_blocks);
    ar->n_used_blocks += left;
    if (unlikely(ar->n_used_blocks == ar->n_blocks))
        list_del(&ar->free_link);
    cache->count = left - 1;
    blocks = arena_get_block(ar, 0)->user_data;
    for (word = 0; left > 0; word++) {
        for (bits = ar->free_bits[word]; bits && left > 0; bits &= bits - 1, left--) {
            ptr = blocks + (64 * word + ctz64(bits)) * block_size;
            *(void **)ptr = head;
            head = ptr;
        }
        ar->free_bits[word] = bits;
    }
    cache->head = *(void **)head;
    s->malloc_count++;
    s->malloc_size += size;
    return head;
}

void *js_malloc_rt(JSRuntime *rt, size_t size)
{
    size_t steps = (size + sizeof(JSMallocBlockHeader) + 7) / 8;

    if (likely(steps < countof(arena_size_indexes)) && !JS_ARENA_LARGE_BLOCKS_ONLY) {
        int index = arena_size_indexes[steps];
        JSBlockCache *cache = &rt->arena_state.cache[index];
        void *ptr = cache->head;
        if (likely(ptr != NULL) && likely(size != 0)) {
            cache->head = *(void **)ptr;
            cache->count--;
            rt->malloc_state.malloc_count++;
            rt->malloc_state.malloc_size += arena_block_sizes[index] - sizeof(JSMallocBlockHeader) + MALLOC_OVERHEAD;
            return ptr;
        }
        if (likely(size != 0))
            return js_malloc_batch(rt, index);
    }
    return js_malloc_slow(rt, size);
}

#ifdef J2_ASKS
static void j2_ask_freed(JSRuntime *rt, void *ptr, size_t size);
#endif
static no_inline void js_free_slow(JSRuntime *rt, void *ptr)
{
    JSMallocState *s;

    s = &rt->malloc_state;
    size_t free_size = js_arena_usable_size(rt, ptr) + MALLOC_OVERHEAD;
    if (unlikely(free_size > s->malloc_size)) {
        printf("js_free_rt: malloc_size underflow: freeing %zu but only %zu tracked\n", free_size, s->malloc_size);
        abort();
    }
    s->malloc_count--;
    s->malloc_size -= free_size;
    js_arena_free(rt, ptr);
}

static no_inline void js_free_to_arena(JSRuntime *rt, void *ptr)
{
    JSMallocBlockHeader *b = container_of(ptr, JSMallocBlockHeader, user_data);

    rt->malloc_state.malloc_count--;
    rt->malloc_state.malloc_size -= arena_block_sizes[b->block_size_idx] - sizeof(JSMallocBlockHeader) + MALLOC_OVERHEAD;
    arena_give_back(rt, b);
}

/// Puts a block that is not NULL into the list of its size.
static inline __attribute__((always_inline)) void js_free_block(JSRuntime *rt, void *ptr)
{
#ifdef J2_ASKS
    j2_ask_freed(rt, ptr, js_malloc_usable_size_rt(rt, ptr));
#endif
    JSMallocBlockHeader *b = container_of(ptr, JSMallocBlockHeader, user_data);

    if (unlikely(rt->free_hook))
        rt->free_hook(rt, ptr);
    assert(b->block_size_idx != JS_NOT_A_BLOCK);
    if (likely(b->u.block_idx != JS_ARENA_FREE_NIL)) {
        int index = b->block_size_idx;
        JSBlockCache *cache = &rt->arena_state.cache[index];
        if (likely(cache->count < cache->limit)) {
            *(void **)ptr = cache->head;
            cache->head = ptr;
            cache->count++;
            rt->malloc_state.malloc_count--;
            rt->malloc_state.malloc_size -= arena_block_sizes[index] - sizeof(JSMallocBlockHeader) + MALLOC_OVERHEAD;
            return;
        }
        js_free_to_arena(rt, ptr);
        return;
    }
    js_free_slow(rt, ptr);
}

void js_free_rt(JSRuntime *rt, void *ptr)
{
    if (ptr)
        js_free_block(rt, ptr);
}

/// Gives the blocks of the caches back to their arenas, so that empty arenas are freed.
static void js_flush_block_caches(JSRuntime *rt)
{
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++) {
        JSBlockCache *cache = &rt->arena_state.cache[i];
        void *ptr = cache->head;
        cache->head = NULL;
        cache->count = 0;
        while (ptr) {
            void *next = *(void **)ptr;
            js_arena_free(rt, ptr);
            ptr = next;
        }
    }
}

/// The block stays where it is if the size still fits, otherwise its contents move and it is free for the next one who asks.
static void *js_realloc_small(JSRuntime *rt, void *ptr, size_t size)
{
    JSMallocBlockHeader *b = container_of(ptr, JSMallocBlockHeader, user_data), *nb;
    size_t old_usable = arena_block_sizes[b->block_size_idx] - sizeof(JSMallocBlockHeader);
    void *new_ptr;

    if (size <= old_usable)
        return ptr;
    new_ptr = js_malloc_rt(rt, size);
    if (unlikely(!new_ptr))
        return NULL;
    /* carry the merged GC/refcount fields to the relocated block */
    nb = container_of(new_ptr, JSMallocBlockHeader, user_data);
    nb->gc_obj_type = b->gc_obj_type;
    nb->gc_age = b->gc_age;
    nb->gc_in_set = b->gc_in_set;
    nb->mark = b->mark;
    nb->ref_count = b->ref_count;
    memcpy(new_ptr, ptr, old_usable);
    js_free_rt(rt, ptr);
    return new_ptr;
}

void *js_realloc_rt(JSRuntime *rt, void *ptr, size_t size)
{
    size_t old_size;
    JSMallocState *s;
    void *old_ptr = ptr;

    if (!ptr) {
        if (size == 0)
            return NULL;
        return js_malloc_rt(rt, size);
    }
    if (unlikely(size == 0)) {
        js_free_rt(rt, ptr);
        return NULL;
    }
    assert(container_of(ptr, JSMallocBlockHeader, user_data)->block_size_idx != JS_NOT_A_BLOCK);
    if (likely(container_of(ptr, JSMallocBlockHeader, user_data)->u.block_idx != JS_ARENA_FREE_NIL))
        return js_realloc_small(rt, ptr, size);
    old_size = js_arena_usable_size(rt, ptr);
    s = &rt->malloc_state;
    /* When malloc_limit is 0 (unlimited), malloc_limit - 1 will be SIZE_MAX. */
    if (s->malloc_size + size - old_size > s->malloc_limit - 1)
        return NULL;

    ptr = js_arena_realloc(rt, ptr, size);
    if (!ptr)
        return NULL;

    js_count_steps(rt, js_steps_of_bytes(size));
    s->malloc_size += js_arena_usable_size(rt, ptr) - old_size;
    if (unlikely(rt->free_hook) && ptr != old_ptr)
        rt->free_hook(rt, old_ptr);
    return ptr;
}

size_t js_malloc_usable_size_rt(JSRuntime *rt, const void *ptr)
{
    return js_arena_usable_size(rt, ptr);
}

/**
 * This used to be implemented as malloc + memset, but using calloc
 * yields better performance in initial, bursty allocations, something useful
 * for QuickJS.
 *
 * More information: https://github.com/quickjs-ng/quickjs/pull/519
 */
void *js_mallocz_rt(JSRuntime *rt, size_t size)
{
    return js_calloc_rt(rt, 1, size);
}

/* Throw out of memory in case of error */
void *js_calloc(JSContext *ctx, size_t count, size_t size)
{
    void *ptr;
    ptr = js_calloc_rt(ctx->rt, count, size);
    if (unlikely(!ptr)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return ptr;
}

/* Throw out of memory in case of error */
void *js_malloc(JSContext *ctx, size_t size)
{
    void *ptr;
    ptr = js_malloc_rt(ctx->rt, size);
    if (unlikely(!ptr)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return ptr;
}

/* Throw out of memory in case of error */
void *js_mallocz(JSContext *ctx, size_t size)
{
    void *ptr;
    ptr = js_mallocz_rt(ctx->rt, size);
    if (unlikely(!ptr)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return ptr;
}

void js_free(JSContext *ctx, void *ptr)
{
    js_free_rt(ctx->rt, ptr);
}

/* Throw out of memory in case of error */
void *js_realloc(JSContext *ctx, void *ptr, size_t size)
{
    void *ret;
    ret = js_realloc_rt(ctx->rt, ptr, size);
    if (unlikely(!ret && size != 0)) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return ret;
}

size_t js_malloc_usable_size(JSContext *ctx, const void *ptr)
{
    return js_malloc_usable_size_rt(ctx->rt, ptr);
}

/* Throw out of memory exception in case of error */
char *js_strndup(JSContext *ctx, const char *s, size_t n)
{
    char *ptr;
    ptr = js_malloc(ctx, n + 1);
    if (ptr) {
        memcpy(ptr, s, n);
        ptr[n] = '\0';
    }
    return ptr;
}

char *js_strdup(JSContext *ctx, const char *str)
{
    return js_strndup(ctx, str, strlen(str));
}

static no_inline int js_realloc_array(JSContext *ctx, void **parray,
                                      int elem_size, int *psize, int req_size)
{
    int new_size;
    void *new_array;
    /* XXX: potential arithmetic overflow */
    new_size = max_int(req_size, *psize * 3 / 2);
    assert(elem_size > 0 && new_size > 0);
    new_array = js_realloc(ctx, *parray, (size_t)new_size * (size_t)elem_size);
    if (!new_array)
        return -1;
    *psize = new_size;
    *parray = new_array;
    return 0;
}

/* resize the array and update its size if req_size > *psize */
static inline int js_resize_array(JSContext *ctx, void **parray, int elem_size,
                                  int *psize, int req_size)
{
    if (unlikely(req_size > *psize))
        return js_realloc_array(ctx, parray, elem_size, psize, req_size);
    else
        return 0;
}

static void *js_dbuf_realloc(void *ctx, void *ptr, size_t size)
{
    return js_realloc(ctx, ptr, size);
}

static inline void js_dbuf_init(JSContext *ctx, DynBuf *s)
{
    dbuf_init2(s, ctx, js_dbuf_realloc);
}

static inline int is_digit(int c) {
    return c >= '0' && c <= '9';
}

static inline int string_get(JSString *p, int idx) {
    return p->is_wide_char ? str16(p)[idx] : str8(p)[idx];
}

typedef struct JSClassShortDef {
    JSAtom class_name;
    JSClassFinalizer *finalizer;
    JSClassGCMark *gc_mark;
} JSClassShortDef;

static JSClassShortDef const js_std_class_def[] = {
    { JS_ATOM_Object, NULL, NULL },                             /* JS_CLASS_OBJECT */
    { JS_ATOM_Array, js_array_finalizer, js_array_mark },       /* JS_CLASS_ARRAY */
    { JS_ATOM_Error, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_ERROR */
    { JS_ATOM_Number, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_NUMBER */
    { JS_ATOM_String, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_STRING */
    { JS_ATOM_Boolean, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_BOOLEAN */
    { JS_ATOM_Symbol, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_SYMBOL */
    { JS_ATOM_Arguments, js_array_finalizer, js_array_mark },   /* JS_CLASS_ARGUMENTS */
    { JS_ATOM_Arguments, js_mapped_arguments_finalizer, js_mapped_arguments_mark }, /* JS_CLASS_MAPPED_ARGUMENTS */
    { JS_ATOM_Date, js_object_data_finalizer, js_object_data_mark }, /* JS_CLASS_DATE */
    { JS_ATOM_Object, NULL, NULL },                             /* JS_CLASS_MODULE_NS */
    { JS_ATOM_Object, js_deferred_module_ns_finalizer, NULL },
    { JS_ATOM_Object, js_thrown_finalizer, js_thrown_mark },
    { JS_ATOM_Function, js_c_function_finalizer, js_c_function_mark }, /* JS_CLASS_C_FUNCTION */
    { JS_ATOM_Function, js_bytecode_function_finalizer, js_bytecode_function_mark }, /* JS_CLASS_BYTECODE_FUNCTION */
    { JS_ATOM_Function, js_bound_function_finalizer, js_bound_function_mark }, /* JS_CLASS_BOUND_FUNCTION */
    { JS_ATOM_Function, js_c_function_data_finalizer, js_c_function_data_mark }, /* JS_CLASS_C_FUNCTION_DATA */
    { JS_ATOM_Function, js_c_closure_finalizer, NULL},                           /* JS_CLASS_C_CLOSURE */
    { JS_ATOM_GeneratorFunction, js_bytecode_function_finalizer, js_bytecode_function_mark },  /* JS_CLASS_GENERATOR_FUNCTION */
    { JS_ATOM_ForInIterator, js_for_in_iterator_finalizer, js_for_in_iterator_mark },      /* JS_CLASS_FOR_IN_ITERATOR */
    { JS_ATOM_RegExp, js_regexp_finalizer, NULL },                              /* JS_CLASS_REGEXP */
    { JS_ATOM_ArrayBuffer, js_array_buffer_finalizer, NULL },                   /* JS_CLASS_ARRAY_BUFFER */
    { JS_ATOM_SharedArrayBuffer, js_array_buffer_finalizer, NULL },             /* JS_CLASS_SHARED_ARRAY_BUFFER */
    { JS_ATOM_Uint8ClampedArray, js_typed_array_finalizer, js_typed_array_mark }, /* JS_CLASS_UINT8C_ARRAY */
    { JS_ATOM_Int8Array, js_typed_array_finalizer, js_typed_array_mark },       /* JS_CLASS_INT8_ARRAY */
    { JS_ATOM_Uint8Array, js_typed_array_finalizer, js_typed_array_mark },      /* JS_CLASS_UINT8_ARRAY */
    { JS_ATOM_Int16Array, js_typed_array_finalizer, js_typed_array_mark },      /* JS_CLASS_INT16_ARRAY */
    { JS_ATOM_Uint16Array, js_typed_array_finalizer, js_typed_array_mark },     /* JS_CLASS_UINT16_ARRAY */
    { JS_ATOM_Int32Array, js_typed_array_finalizer, js_typed_array_mark },      /* JS_CLASS_INT32_ARRAY */
    { JS_ATOM_Uint32Array, js_typed_array_finalizer, js_typed_array_mark },     /* JS_CLASS_UINT32_ARRAY */
    { JS_ATOM_BigInt64Array, js_typed_array_finalizer, js_typed_array_mark },   /* JS_CLASS_BIG_INT64_ARRAY */
    { JS_ATOM_BigUint64Array, js_typed_array_finalizer, js_typed_array_mark },  /* JS_CLASS_BIG_UINT64_ARRAY */
    { JS_ATOM_Float16Array, js_typed_array_finalizer, js_typed_array_mark },    /* JS_CLASS_FLOAT16_ARRAY */
    { JS_ATOM_Float32Array, js_typed_array_finalizer, js_typed_array_mark },    /* JS_CLASS_FLOAT32_ARRAY */
    { JS_ATOM_Float64Array, js_typed_array_finalizer, js_typed_array_mark },    /* JS_CLASS_FLOAT64_ARRAY */
    { JS_ATOM_DataView, js_typed_array_finalizer, js_typed_array_mark },        /* JS_CLASS_DATAVIEW */
    { JS_ATOM_BigInt, js_object_data_finalizer, js_object_data_mark },      /* JS_CLASS_BIG_INT */
    { JS_ATOM_Map, js_map_finalizer, js_map_mark },             /* JS_CLASS_MAP */
    { JS_ATOM_Set, js_map_finalizer, js_map_mark },             /* JS_CLASS_SET */
    { JS_ATOM_WeakMap, js_map_finalizer, NULL },         /* JS_CLASS_WEAKMAP */
    { JS_ATOM_WeakSet, js_map_finalizer, NULL },         /* JS_CLASS_WEAKSET */
    { JS_ATOM_Iterator, NULL, NULL },                           /* JS_CLASS_ITERATOR */
    { JS_ATOM_IteratorConcat, js_iterator_concat_finalizer, js_iterator_concat_mark }, /* JS_CLASS_ITERATOR_CONCAT */
    { JS_ATOM_IteratorHelper, js_iterator_helper_finalizer, js_iterator_helper_mark }, /* JS_CLASS_ITERATOR_HELPER */
    { JS_ATOM_IteratorWrap, js_iterator_wrap_finalizer, js_iterator_wrap_mark }, /* JS_CLASS_ITERATOR_WRAP */
    { JS_ATOM_Map_Iterator, js_map_iterator_finalizer, js_map_iterator_mark }, /* JS_CLASS_MAP_ITERATOR */
    { JS_ATOM_Set_Iterator, js_map_iterator_finalizer, js_map_iterator_mark }, /* JS_CLASS_SET_ITERATOR */
    { JS_ATOM_Array_Iterator, js_array_iterator_finalizer, js_array_iterator_mark }, /* JS_CLASS_ARRAY_ITERATOR */
    { JS_ATOM_String_Iterator, js_array_iterator_finalizer, js_array_iterator_mark }, /* JS_CLASS_STRING_ITERATOR */
    { JS_ATOM_RegExp_String_Iterator, js_regexp_string_iterator_finalizer, js_regexp_string_iterator_mark }, /* JS_CLASS_REGEXP_STRING_ITERATOR */
    { JS_ATOM_Generator, js_generator_finalizer, js_generator_mark }, /* JS_CLASS_GENERATOR */
    { JS_ATOM_DisposableStack, js_disposable_stack_finalizer, js_disposable_stack_mark }, /* JS_CLASS_DISPOSABLE_STACK */
};

static int init_class_range(JSRuntime *rt, JSClassShortDef const *tab,
                            int start, int count)
{
    JSClassDef cm_s, *cm = &cm_s;
    int i, class_id;

    for(i = 0; i < count; i++) {
        class_id = i + start;
        memset(cm, 0, sizeof(*cm));
        cm->finalizer = tab[i].finalizer;
        cm->gc_mark = tab[i].gc_mark;
        if (JS_NewClass1(rt, class_id, cm, tab[i].class_name) < 0)
            return -1;
    }
    return 0;
}

