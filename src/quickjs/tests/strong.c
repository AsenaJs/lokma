#include "harness.h"
#include "../glue/strong.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void keeps_its_value(void)
{
    LkValue *strong;
    {
        size_t mark = lk_scope_open(runtime);
        strong = Bun__StrongRef__new(ctx, js("({ name: 'kept' })"));
        lk_scope_close(runtime, mark);
    }
    collect();
    give("kept", Bun__StrongRef__get(strong));
    CHECK(holds("kept.name === 'kept'"));
    js("kept = undefined");
    Bun__StrongRef__delete(strong);
}

static void a_value_that_was_read_outlives_the_handle(void)
{
    LkValue *strong = Bun__StrongRef__new(ctx, js("({ name: 'first' })"));
    LkValue read = Bun__StrongRef__get(strong);
    size_t mark = lk_scope_open(runtime);
    Bun__StrongRef__set(strong, ctx, js("({ name: 'second' })"));
    lk_scope_close(runtime, mark);
    give("read", read);
    CHECK(holds("read.name === 'first'"));
    js("read = undefined");
    Bun__StrongRef__delete(strong);
}

static void lets_go_of_its_value(void)
{
    js("globalThis.weak = undefined");
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("(() => { const made = {}; weak = new WeakRef(made); return made })()"));
    CHECK(holds("weak.deref() !== undefined"));
    Bun__StrongRef__delete(strong);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() === undefined"));
}

static void protects(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue value = js("(() => { const made = []; weak = new WeakRef(made); return made })()");
    Bun__JSValue__protect(value);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() !== undefined"));
    mark = lk_scope_open(runtime);
    Bun__JSValue__unprotect(value);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() === undefined"));
}

static void holds_numbers_and_strings(void)
{
    LkValue *strong = Bun__StrongRef__new(ctx, js("1.5"));
    CHECK(Bun__StrongRef__get(strong) == js("1.5"));
    Bun__StrongRef__set(strong, ctx, js("'text' + 1"));
    give("text", Bun__StrongRef__get(strong));
    CHECK(holds("text === 'text1'"));
    Bun__StrongRef__delete(strong);
}

RUN_TESTS({ "keeps its value", keeps_its_value },
    { "a value that was read outlives the handle", a_value_that_was_read_outlives_the_handle },
    { "lets go of its value", lets_go_of_its_value },
    { "protects", protects },
    { "holds numbers and strings", holds_numbers_and_strings })
