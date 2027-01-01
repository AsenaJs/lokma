/// Native memory of generated objects (part 4.G23): a small object that holds much lets the heap collect, at its birth, when it grows and in every marking. On today's core an object goes with its
/// last holder, so there only the counts of the living are asked.
#include "harness.h"
#include "../glue/bindgen.c"
#include "builtins.h"
#include "GeneratedBindgenTest.c"
#include "GeneratedBlob.c"
#include "GeneratedEvent.c"
#include "GeneratedFetchHeaders.c"
#include "GeneratedMIMEType.c"
#include "GeneratedRemovable.c"
#include "GeneratedBindings+Tables.c"

#define JSC__VM__reportExtraMemoryAllocated units_count_extra_memory
#include "bindgen/units.h"
#undef JSC__VM__reportExtraMemoryAllocated
#include "bindgen/rust.h"
#include "bindgen/native.h"
#include "bindgen/web.h"
#include "bindgen/removable.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl) { free(impl); }
#ifndef LOKMA_CORE
void lk_name_shared_text(JSContext *context, JSValueConst text) { }
#endif

#define MB ((size_t)1 << 20)

#ifdef LOKMA_CORE
void JSC__VM__reportExtraMemoryAllocated(JSRuntime *vm, LkValue owner, size_t size)
{
    JSValue cell = lk_decode(owner);
    js_native_born(vm, JS_VALUE_HAS_REF_COUNT(cell) ? JS_VALUE_GET_PTR(cell) : NULL, size);
}
#else
void JSC__VM__reportExtraMemoryAllocated(JSRuntime *vm, LkValue owner, size_t size) { }
#endif

static bool count_note(void *opaque, const void *cell, JSCellSort sort)
{
    if (sort == JSCellSort_object && js_cell_is_held(cell) && bindgen_class_of(lk_peek(JS_MKPTR(JS_TAG_OBJECT, (void *)(uintptr_t)cell))) == &bindgen_class_TestNote)
        ++*(int *)opaque;
    return true;
}
static int living_notes(void)
{
    int count = 0;
    js_visit_cells(rt, count_note, &count);
    return count;
}

static LkValue __attribute__((noinline)) new_note(uint64_t size)
{
    return Bun__Bindgen__TestNoteClass__construct(ctx, LK_EMPTY, LK_NULL, size);
}
static void __attribute__((noinline)) keep_note(const char *name, uint64_t size)
{
    size_t mark = lk_scope_open(runtime);
    give(name, new_note(size));
    lk_scope_close(runtime, mark);
}
static void __attribute__((noinline)) clean_the_stack(void)
{
    volatile char bytes[16384];
    memset((char *)bytes, 0, sizeof(bytes));
}
static void collect_all(void)
{
    clean_the_stack();
    collect();
}

/// 400 objects that say 40 MB each, all forgotten: a heap that counted cells alone would keep every one.
static void much_in_small_objects(void)
{
    int most = 0;
    for (int i = 0; i < 400; i++) {
        size_t mark = lk_scope_open(runtime);
        new_note(40 * MB);
        lk_scope_close(runtime, mark);
        int living = living_notes();
        most = living > most ? living : most;
    }
    printf("     at most %d of 400 lived at a time\n", most);
    CHECK(most <= 4);
    collect_all();
    CHECK(living_notes() <= 1);
}

#ifdef LOKMA_CORE
static size_t extra(void) { return js_heap_sizes(rt).extra; }

static void each_marking_counts_it_once(void)
{
    collect_all();
    size_t before = extra();
    keep_note("kept", 64 * MB);
    for (int i = 0; i < 3; i++) {
        collect_all();
        CHECK(extra() >= before + 64 * MB && extra() < before + 65 * MB);
        Heap_collectNow(rt, CollectionScope_Eden);
        CHECK(extra() >= before + 64 * MB && extra() < before + 65 * MB);
    }
    js("delete globalThis.kept");
    collect_all();
    CHECK(extra() < before + MB);
}

/// An object that is old already says that it has grown: an eden collection does not go through it again.
static void an_old_object_grows(void)
{
    keep_note("grows", 1000);
    collect_all();
    size_t before = extra();
    LkValue note = js("grows");
    ((TestNote *)bindgen_payload(note, &bindgen_class_TestNote))->size += 5 * MB;
    JSC__VM__reportExtraMemoryAllocated(rt, note, 5 * MB);
    CHECK(extra() >= before + 5 * MB && extra() < before + 6 * MB);
    collect_all();
    CHECK(extra() >= before + 5 * MB && extra() < before + 6 * MB);
    js("delete globalThis.grows");
}

static void what_nobody_owns_counts_until_the_next_full_collection(void)
{
    collect_all();
    size_t before = extra();
    js_native_unowned(rt, 100000);
    CHECK(extra() == before + 100000);
    Heap_collectNow(rt, CollectionScope_Eden);
    CHECK(extra() >= before + 100000);
    collect_all();
    CHECK(extra() < before + 100000);
}

/// The struct of a generated object stands beside its cell. It is less than what a birth has to say to be heard, so it is counted by itself.
static void the_body_counts_like_a_cell(void)
{
    size_t body = bindgen_instance_size(&bindgen_class_TestNote);
    collect_all();
    size_t before = js_heap_sizes(rt).sinceLast, mark;
    for (int i = 0; i < 2000; i++) {
        mark = lk_scope_open(runtime);
        new_note(0);
        lk_scope_close(runtime, mark);
    }
    size_t born = js_heap_sizes(rt).sinceLast - before;
    CHECK(born >= 2000 * (body + sizeof(JSObject)));
    collect_all();
    size_t size = js_heap_sizes(rt).size, outside = extra();
    mark = lk_scope_open(runtime);
    JSValue list = JS_NewArray(ctx);
    for (int i = 0; i < 1000; i++)
        JS_SetPropertyUint32(ctx, list, i, lk_dup(new_note(0)));
    give("list", lk_own(ctx, list));
    lk_scope_close(runtime, mark);
    collect_all();
    size_t grown = js_heap_sizes(rt).size - size;
    printf("     a body has %zu bytes, 2,000 births counted %zu, 1,000 objects %zu\n", body, born, grown);
    CHECK(grown >= 1000 * (body + sizeof(JSObject)));
    CHECK(extra() < outside + 100000);
    js("delete globalThis.list");
}
#endif

/// 100,000 objects with 10 KB each, one after the other, as a server makes them for its requests.
static void a_server_forgets(void)
{
    int most = 0;
    for (int i = 0; i < 100000; i++) {
        size_t mark = lk_scope_open(runtime);
        new_note(10240);
        lk_scope_close(runtime, mark);
        if (i % 1000 == 999) {
            int living = living_notes();
            most = living > most ? living : most;
        }
    }
    printf("     at most %d of 100,000 lived at a time\n", most);
    CHECK(most * (size_t)10240 <= 64 * MB);
    collect_all();
}

#include <sys/resource.h>
/// 2,000 handles that are forgotten, where the process may have 256 files.
static void forgotten_handles_stay_few(void)
{
    struct rlimit limit, before;
    getrlimit(RLIMIT_NOFILE, &before);
    limit = before;
    limit.rlim_cur = 256;
    setrlimit(RLIMIT_NOFILE, &limit);
    collect_all();
    int most = 0;
    for (int i = 0; i < 2000; i++) {
        size_t mark = lk_scope_open(runtime);
        new_note(0);
        js_handle_opened(rt);
        lk_scope_close(runtime, mark);
        int living = living_notes();
        most = living > most ? living : most;
    }
    setrlimit(RLIMIT_NOFILE, &before);
    printf("     at most %d of 2,000 handles were open\n", most);
    CHECK(most <= 130);
}

int main(void)
{
    static LkTest tests[] = {
        { "much in small objects", much_in_small_objects },
#ifdef LOKMA_CORE
        { "each marking counts it once", each_marking_counts_it_once },
        { "an old object grows", an_old_object_grows },
        { "what nobody owns counts until the next full collection", what_nobody_owns_counts_until_the_next_full_collection },
        { "the body counts like a cell", the_body_counts_like_a_cell },
#endif
        { "a server forgets", a_server_forgets },
        { "forgotten handles stay few", forgotten_handles_stay_few },
    };
    return run_tests(tests, countof(tests), (void *)0x1234567890ull);
}
