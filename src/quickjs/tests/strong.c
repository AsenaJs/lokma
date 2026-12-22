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
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("({ name: 'first' })"));
    lk_scope_close(runtime, mark);
    LkValue read = Bun__StrongRef__get(strong);
    mark = lk_scope_open(runtime);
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
    Bun__JSValue__protect(value);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() !== undefined"));
    mark = lk_scope_open(runtime);
    Bun__JSValue__unprotect(value);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() !== undefined"));
    mark = lk_scope_open(runtime);
    Bun__JSValue__unprotect(value);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() === undefined"));
    Bun__JSValue__protect(LK_TRUE);
    Bun__JSValue__unprotect(LK_TRUE);
}

static void protects_many_values_in_any_order(void)
{
    enum { COUNT = 2000 };
    LkValue values[COUNT];
    js("globalThis.refs = []");
    for (int i = 0; i < COUNT; i++) {
        size_t mark = lk_scope_open(runtime);
        values[i] = js("(() => { const made = {}; refs.push(new WeakRef(made)); return made })()");
        Bun__JSValue__protect(values[i]);
        if (i % 3 == 0)
            Bun__JSValue__protect(values[i]);
        lk_scope_close(runtime, mark);
    }
    CHECK(holds("refs.every(ref => ref.deref() !== undefined)"));
    size_t mark = lk_scope_open(runtime);
    for (int i = 0; i < COUNT; i++)
        Bun__JSValue__unprotect(values[i * 7 % COUNT]);
    lk_scope_close(runtime, mark);
    CHECK(holds("refs.every((ref, i) => (ref.deref() !== undefined) === (i % 3 === 0))"));
    mark = lk_scope_open(runtime);
    for (int i = COUNT; i-- > 0;)
        if (i % 3 == 0)
            Bun__JSValue__unprotect(values[i]);
    lk_scope_close(runtime, mark);
    CHECK(holds("refs.every(ref => ref.deref() === undefined)"));
    js("delete globalThis.refs");
}

static void an_empty_handle_holds_nothing(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue *strong = Bun__StrongRef__new(ctx, js("(() => { const made = {}; weak = new WeakRef(made); return made })()"));
    Bun__StrongRef__clear(strong);
    lk_scope_close(runtime, mark);
    CHECK(holds("weak.deref() === undefined"));
    CHECK(*strong == LK_EMPTY);
    Bun__StrongRef__set(strong, ctx, js("'again'"));
    give("text", Bun__StrongRef__get(strong));
    CHECK(holds("text === 'again'"));
    Bun__StrongRef__delete(strong);
}

static LkValue *held_by_a_native_object;

static void lets_go_of_the_handle(void *native)
{
    Bun__StrongRef__delete(held_by_a_native_object);
}

static void handles_that_nobody_deletes_do_not_keep_the_engine(void)
{
    const LkClass *owner = lk_class_register(rt, "Owner", 1, lets_go_of_the_handle);
    JSValue instance = lk_instance_create(ctx, owner, ctx->class_proto[JS_CLASS_OBJECT], NULL);
    lk_instance_set_slot(runtime, lk_instance_of(instance, owner), 0, js_dup(instance));
    held_by_a_native_object = Bun__StrongRef__new(ctx, js("(() => { const made = {}; made.itself = made; return made })()"));
    CHECK(Bun__StrongRef__new(ctx, lk_own(ctx, instance)) != NULL);
    Bun__JSValue__protect(js("(() => { const made = {}; made.itself = made; return made })()"));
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
    { "protects many values in any order", protects_many_values_in_any_order },
    { "an empty handle holds nothing", an_empty_handle_holds_nothing },
    { "holds numbers and strings", holds_numbers_and_strings },
    { "handles that nobody deletes do not keep the engine", handles_that_nobody_deletes_do_not_keep_the_engine })
