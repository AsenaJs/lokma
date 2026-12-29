#include "harness.h"
#include "../glue/strong.c"
#include "../glue/vm.c"

/// The flags of this unit turn the small blocks on: what the glue of the VM says about start pages can be seen only with them.
_Static_assert(!JS_ARENA_LARGE_BLOCKS_ONLY, "this unit asks for the small blocks");

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void the_capacity_of_a_heap_counts_the_start_pages(void)
{
    JSRuntime *other = JS_NewRuntime();
    static void *blocks[200];
    int count = 0;
    JSStartPage *page = other->start_pages.open;
    while (other->start_pages.open == page)
        blocks[count++] = js_malloc_rt(other, 200);
    size_t capacity = JSC__VM__heapCapacity(other);
    for (int i = 0; i < 3; i++)
        blocks[count++] = js_malloc_rt(other, 40);
    CHECK(JSC__VM__heapCapacity(other) == capacity && capacity > other->malloc_state.malloc_size);
    while (count)
        js_free_rt(other, blocks[--count]);
    JS_FreeRuntime(other);
}

RUN_TESTS(
    { "the capacity of a heap counts the start pages", the_capacity_of_a_heap_counts_the_start_pages })
