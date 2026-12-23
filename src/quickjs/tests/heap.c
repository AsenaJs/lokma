#ifdef FORCE_GC_AT_MALLOC
#undef FORCE_GC_AT_MALLOC
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wbuiltin-macro-redefined"
#undef __SANITIZE_ADDRESS__
#undef __has_feature
#define __has_feature(feature) 0
#pragma clang diagnostic pop
#endif
#include "harness.h"

/// The heap of the engine between two full collections. No run of this file collects at every allocation, as the runs of the
/// other units do: nothing would grow old. The second run has the small blocks of the release, which the address sanitizer
/// replaces by one allocation each.
void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// How many shapes begin with a property of this name.
static int shapes_that_begin_with(const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    int count = 0;
    for (int i = 0; i < rt->shape_hash_size; i++)
        for (JSShape *shape = rt->shape_hash[i]; shape; shape = shape->shape_hash_next)
            count += shape->prop_count > 0 && get_shape_prop(shape)->atom == atom;
    JS_FreeAtom(ctx, atom);
    return count;
}

static void prepare(void)
{
    rt->keeps_shapes = true;
    js("globalThis.kept = null; undefined");
    collect();
}

static void a_shape_that_comes_again_stays(void)
{
    static const char make[] = "kept = make()";
    js("globalThis.make = () => ({ sku: 1, count: 2, price: 3, name: 4, tags: 5, done: 6 }); undefined");
    size_t mark = lk_scope_open(runtime);
    js(make);
    js("kept = null");
    lk_scope_close(runtime, mark);
    CHECK(shapes_that_begin_with("sku") == 0);

    mark = lk_scope_open(runtime);
    js(make);
    js("kept = null");
    lk_scope_close(runtime, mark);
    CHECK(shapes_that_begin_with("sku") == 6);

    mark = lk_scope_open(runtime);
    js(make);
    CHECK(shapes_that_begin_with("sku") == 6);
    JSShape *shape = JS_VALUE_GET_OBJ(lk_decode(js("kept")))->shape;
    CHECK(shape->prop_count == 6 && shape->prev_shape && shape->prev_shape->next_shape == shape && shape->prev_shape->prop_count == 5);
    CHECK(holds("JSON.stringify(kept) === '{\"sku\":1,\"count\":2,\"price\":3,\"name\":4,\"tags\":5,\"done\":6}'"));
    js("kept = null");
    lk_scope_close(runtime, mark);
    collect();
    CHECK(shapes_that_begin_with("sku") == 0);
    js("delete globalThis.make");
}

static void a_kept_shape_is_not_changed(void)
{
    CHECK(holds("(() => { const make = () => ({ sku: 1, count: 2, price: 3 }); let last;"
                "  for (let i = 0; i < 8; i++) {"
                "    const deleted = make(), frozen = make(), moved = make(), other = make(), grown = make(), hidden = make();"
                "    delete deleted.count; deleted.late = 4;"
                "    Object.freeze(frozen);"
                "    Object.setPrototypeOf(moved, null);"
                "    other.other = 4; grown.late = 4; grown.later = 5;"
                "    Object.defineProperty(hidden, 'late', { value: 4, enumerable: false });"
                "    last = [make(), deleted, frozen, moved, other, grown, hidden].map(o => Object.keys(o).join()"
                "      + Object.isFrozen(o) + (Object.getPrototypeOf(o) === null)).join(' ');"
                "    if (last !== 'sku,count,pricefalsefalse sku,price,latefalsefalse sku,count,pricetruefalse sku,count,pricefalsetrue '"
                "      + 'sku,count,price,otherfalsefalse sku,count,price,late,laterfalsefalse sku,count,pricefalsefalse') return false;"
                "  } return true })()"));
    CHECK(holds("(() => { const wide = n => { const o = {}; for (let i = 0; i < n; i++) o['p' + i] = i; return o };"
                "  for (let i = 0; i < 4; i++) for (const n of [47, 48, 49, 200]) { const o = wide(n);"
                "    if (Object.keys(o).length !== n || o['p' + (n - 1)] !== n - 1 || o['p' + n] !== undefined) return false }"
                "  return true })()"));
    collect();
}

static void a_freed_block_is_used_again(void)
{
    if (JS_ARENA_LARGE_BLOCKS_ONLY)
        return;
    js_flush_block_caches(rt);
    size_t used = rt->malloc_state.malloc_size, blocks = rt->malloc_state.malloc_count;
    for (size_t size = 1; size <= JS_ARENA_MAX_SMALL_SIZE - sizeof(JSMallocBlockHeader); size++) {
        uint8_t *first = js_malloc_rt(rt, size), *second = js_malloc_rt(rt, size);
        JSBlockCache *cache = &rt->arena_state.cache[container_of(first, JSMallocBlockHeader, user_data)->block_size_idx];
        size_t usable = js_malloc_usable_size_rt(rt, first);
        uint32_t before = cache->count;
        js_free_rt(rt, first);
        js_free_rt(rt, second);
        if (usable < size || cache->count != before + 2 || cache->head != second || js_malloc_rt(rt, size) != second || js_malloc_rt(rt, size) != first
            || cache->count != before || js_malloc_usable_size_rt(rt, first) != usable) {
            CHECK(!"a block of this size comes back");
            printf("     %zu bytes\n", size);
        }
        memset(first, 0xff, size);
        memset(second, 0xff, size);
        js_free_rt(rt, first);
        js_free_rt(rt, second);
    }
    CHECK(rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);

    void *many[3 * JS_BLOCK_CACHE_MAX];
    for (size_t i = 0; i < countof(many); i++)
        many[i] = js_malloc_rt(rt, 100);
    for (size_t i = 0; i < countof(many); i++)
        js_free_rt(rt, many[i]);
    int full = 0;
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        full += rt->arena_state.cache[i].count == JS_BLOCK_CACHE_MAX;
    CHECK(full == 1 && rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);
    js_flush_block_caches(rt);
    for (int i = 0; i < JS_ARENA_BLOCK_SIZE_COUNT; i++)
        CHECK(!rt->arena_state.cache[i].count && !rt->arena_state.cache[i].head);
    CHECK(rt->malloc_state.malloc_size == used && rt->malloc_state.malloc_count == blocks);
}

RUN_TESTS({ "prepare", prepare },
    { "a shape that comes again stays", a_shape_that_comes_again_stays },
    { "a kept shape is not changed", a_kept_shape_is_not_changed },
    { "a freed block is used again", a_freed_block_is_used_again })
