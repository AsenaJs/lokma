#include "harness.h"
#include "../glue/string.c"

#include <pthread.h>
#include <sanitizer/lsan_interface.h>

LkValue Bun__createErrorWithCode(JSContext *context, uint16_t code, const BunString *message)
{
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "number", JS_NewInt32(context, code));
    JS_SetPropertyStr(context, error, "message", lk_from_bun(context, message));
    return lk_own(context, error);
}

static int parsed;

JSValue json_parse(JSContext *context, JSValueConst value)
{
    parsed++;
    return js_json_parse(context, JS_UNDEFINED, 1, &value);
}

static bool threw_code(uint16_t code)
{
    if (!JS_HasException(ctx))
        return false;
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    give("expected", LK_NUMBER | code);
    return holds("thrown.number === expected");
}

static const uint16_t wide_abc[] = { 'a', 0x0107, 0xd83d, 0xde00 };

static BunString latin1(const char *text)
{
    return BunString__fromLatin1((const uint8_t *)text, strlen(text));
}

static BunString slice(const void *characters, size_t length, uint64_t bits)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE,
        .impl.encoded = { (const unsigned char *)((uintptr_t)characters | bits), length } };
}

static void drop(BunString string)
{
    if (string.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string.impl.wtf);
}

static bool is_text(const LkStringImpl *impl, const char *text)
{
    return string_views_equal(string_view_of_impl(impl), string_view_of_latin1(text, strlen(text)));
}

static bool is_wide_impl(const LkStringImpl *impl)
{
    return !(string_flags(impl) & LK_IMPL_8_BIT);
}

static void text_of(const char *name, LkValue value)
{
    CHECK(value != LK_EMPTY);
    give(name, value);
}

static void strings_are_made_from_bytes(void)
{
    BunString plain = latin1("caf\xe9");
    CHECK(plain.tag == LK_BUN_STRING_IMPL && plain.impl.wtf->length == 4 && !is_wide_impl(plain.impl.wtf));
    drop(plain);

    BunString wide = BunString__fromUTF16(wide_abc, 4);
    CHECK(wide.tag == LK_BUN_STRING_IMPL && wide.impl.wtf->length == 4 && is_wide_impl(wide.impl.wtf));
    drop(wide);

    static const uint16_t ascii[] = { 'h', 'i' };
    BunString narrowed = BunString__fromUTF16ToLatin1(ascii, 2);
    CHECK(!is_wide_impl(narrowed.impl.wtf) && is_text(narrowed.impl.wtf, "hi"));
    drop(narrowed);

    BunString eight = BunString__fromLatin1Unitialized(3);
    BunString sixteen = BunString__fromUTF16Unitialized(3);
    CHECK(eight.tag == LK_BUN_STRING_IMPL && sixteen.tag == LK_BUN_STRING_IMPL);
    memcpy((void *)eight.impl.wtf->characters, "abc", 3);
    CHECK(is_text(eight.impl.wtf, "abc") && is_wide_impl(sixteen.impl.wtf));
    drop(eight);
    drop(sixteen);

    CHECK(BunString__fromLatin1Unitialized((size_t)JS_STRING_LEN_MAX + 1).tag == LK_BUN_STRING_DEAD);
    CHECK(BunString__fromUTF16Unitialized((size_t)JS_STRING_LEN_MAX + 1).tag == LK_BUN_STRING_DEAD);
    CHECK(BunString__createAtom((const uint8_t *)"x", (size_t)JS_STRING_LEN_MAX + 1).tag == LK_BUN_STRING_DEAD);
    CHECK(BunString__fromLatin1((const uint8_t *)"", 0).tag == LK_BUN_STRING_EMPTY);
}

static void utf8_is_decoded_as_the_standard_says(void)
{
    BunString ascii = BunString__fromBytes((const uint8_t *)"abc", 3);
    CHECK(!is_wide_impl(ascii.impl.wtf) && is_text(ascii.impl.wtf, "abc"));
    drop(ascii);

    const struct {
        const char *bytes;
        const char *expected;
    } cases[] = {
        { "\xc5\xbc", "'\\u017c'" },
        { "\xf0\x9f\x98\x80", "'\\ud83d\\ude00'" },
        { "a\xff" "b", "'a\\ufffdb'" },
        { "\xf0\x90" "A", "'\\ufffdA'" },
        { "\xed\xa0\x80", "'\\ufffd\\ufffd\\ufffd'" },
        { "\xc0\xaf", "'\\ufffd\\ufffd'" },
        { "\xe2\x82", "'\\ufffd'" },
        { "\x80\x80", "'\\ufffd\\ufffd'" },
        { "\xf4\x90\x80\x80", "'\\ufffd\\ufffd\\ufffd\\ufffd'" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        BunString string = BunString__fromBytes((const uint8_t *)cases[i].bytes, strlen(cases[i].bytes));
        text_of("made", BunString__toJS(ctx, &string));
        text_of("again", BunString__createUTF8ForJS(ctx, (const uint8_t *)cases[i].bytes, strlen(cases[i].bytes)));
        text_of("expected", js(cases[i].expected));
        CHECK(holds("made === expected && again === expected"));
        drop(string);
    }
    text_of("made", BunString__createUTF8ForJS(ctx, (const uint8_t *)"", 0));
    CHECK(holds("made === ''"));
}

static void decoding_stays_inside_what_was_counted(void)
{
    const struct {
        const char *counted;
        const char *changed;
        size_t units;
        uint16_t expected[4];
    } cases[] = {
        { "\xc3\xa9\xc4\xb1", "abcd", 2, { 'a', 'b' } },
        { "abcd", "\xc3\xa9\xc4\xb1", 4, { 0xe9, 0x131, 0xfffd, 0xfffd } },
        { "\xc3\xa9\xc3\xa9\xc3\xa9", "ab\xf0\x9f\x98\x80", 3, { 'a', 'b', 0xfffd } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        size_t length = strlen(cases[i].counted);
        CHECK(strlen(cases[i].changed) == length);
        uint8_t bytes[8];
        memcpy(bytes, cases[i].counted, length);
        size_t count = lk_utf8_decode(bytes, length, NULL, 0);
        CHECK(count == cases[i].units);
        uint16_t *units = malloc(count * 2);
        memcpy(bytes, cases[i].changed, length);
        CHECK(lk_utf8_decode(bytes, length, units, count) == count);
        CHECK(!memcmp(units, cases[i].expected, count * 2));
        free(units);
    }
}

static void atoms_are_shared_and_go_away(void)
{
    BunString first = BunString__createAtom((const uint8_t *)"content-type", 12);
    BunString second = BunString__tryCreateAtom((const uint8_t *)"content-type", 12);
    CHECK(first.impl.wtf == second.impl.wtf);
    CHECK(string_flags(first.impl.wtf) & LK_IMPL_ATOM);
    CHECK(!WTFStringImpl__isThreadIsolated(first.impl.wtf));
    drop(second);
    size_t before = string_atoms.count;
    drop(first);
    CHECK(string_atoms.count == before - 1);

    CHECK(BunString__tryCreateAtom((const uint8_t *)"\xc5\xbc", 2).tag == LK_BUN_STRING_DEAD);
    BunString empty = BunString__createAtom((const uint8_t *)"", 0);
    CHECK(empty.impl.wtf == WTFStringImpl__empty());
    drop(empty);

    enum { COUNT = 500 };
    BunString many[COUNT];
    char name[16];
    for (int i = 0; i < COUNT; i++) {
        snprintf(name, sizeof(name), "atom%d", i);
        many[i] = BunString__createAtom((const uint8_t *)name, strlen(name));
    }
    for (int i = 0; i < COUNT; i += 2)
        drop(many[i]);
    for (int i = 1; i < COUNT; i += 2) {
        snprintf(name, sizeof(name), "atom%d", i);
        BunString again = BunString__createAtom((const uint8_t *)name, strlen(name));
        CHECK(again.impl.wtf == many[i].impl.wtf);
        drop(again);
        drop(many[i]);
    }
    CHECK(string_atoms.count == 0);
}

static int released;
static void *released_context;
static const void *released_characters;
static size_t released_length;

static void record_release(void *context, void *characters, size_t length)
{
    released++;
    released_context = context;
    released_characters = characters;
    released_length = length;
}

static int texts_given_back;

static void give_text_back(void *characters, void *opaque)
{
    texts_given_back++;
}

static void a_name_holds_the_text_of_an_addon(void)
{
    static char characters[] = "a name that an addon lends";
    texts_given_back = 0;
    size_t mark = lk_scope_open(runtime);
    LkValue text = lk_own(ctx, lk_new_shared_string(ctx, characters, sizeof(characters) - 1, false, give_text_back, NULL));
    lk_name_shared_text(ctx, lk_decode(text));
    lk_name_shared_text(ctx, lk_decode(text));
    LkStringImpl *name = (LkStringImpl *)JSC__JSString__addressOfAtom(js("'a name that an addon lends'"));
    CHECK(name->characters == characters && string_flags(name) & LK_IMPL_ATOM);
    lk_impl_ref(name);
    lk_scope_close(runtime, mark);
    lk_settle(runtime, mark);
    CHECK(texts_given_back == 0);
    lk_impl_deref(name);
    CHECK(texts_given_back == 1);
    mark = lk_scope_open(runtime);
    name = (LkStringImpl *)JSC__JSString__addressOfAtom(js("'a name that an addon lends'"));
    CHECK(name->characters != characters);
    lk_scope_close(runtime, mark);
}

static void a_long_text_is_copied_once(void)
{
    size_t outer = lk_scope_open(runtime);
    LkValue text = js("'\\u00e9'.repeat(200000)"), other = js("'x'.repeat(200000)"), few = js("'y'.repeat(2000)");
    LkStringImpl *first = lk_impl_of(lk_decode(text)), *second = lk_impl_of(lk_decode(text));
    CHECK(first == second && first->length == 200000);
    CHECK(WTFStringImpl__shareInPlace(first, ctx) == first && lk_impl_of(lk_decode(text)) == first);
    LkStringImpl *third = lk_impl_of(lk_decode(other)), *fourth = lk_impl_of(lk_decode(text));
    CHECK(third != first && fourth != first && runtime->text_impl == fourth);
    LkStringImpl *small = lk_impl_of(lk_decode(few)), *smaller = lk_impl_of(lk_decode(few));
    CHECK(small != smaller);
    for (int i = 0; i < 4; i++)
        lk_impl_deref(first);
    lk_impl_deref(third);
    lk_impl_deref(fourth);
    lk_impl_deref(small);
    lk_impl_deref(smaller);
    uint32_t depth = runtime->depth;
    runtime->depth = 1;
    lk_scope_close(runtime, outer);
    CHECK(!runtime->text_impl);
    runtime->depth = depth - 1;
}

static void external_characters_are_given_back(void)
{
    static const uint8_t bytes[] = "external";
    int context;
    released = 0;
    BunString string = BunString__createExternal(bytes, 8, true, &context, record_release);
    CHECK(string.impl.wtf->characters == bytes && WTFStringImpl__borrowsCharacters(string.impl.wtf));
    lk_impl_ref(string.impl.wtf);
    drop(string);
    CHECK(released == 0);
    drop(string);
    CHECK(released == 1 && released_context == &context && released_characters == bytes && released_length == 8);

    BunString wide = BunString__createExternal((const uint8_t *)wide_abc, 4, false, &context, record_release);
    CHECK(is_wide_impl(wide.impl.wtf));
    text_of("made", BunString__toJS(ctx, &wide));
    CHECK(holds("made === 'a\\u0107\\ud83d\\ude00'"));
    drop(wide);
    CHECK(released == 2 && released_length == 4);

    uint8_t *owned = malloc(5);
    memcpy(owned, "owned", 5);
    BunString adopted = BunString__createExternalGloballyAllocatedLatin1(owned, 5);
    CHECK(is_text(adopted.impl.wtf, "owned") && WTFStringImpl__borrowsCharacters(adopted.impl.wtf));
    drop(adopted);
    uint16_t *units = malloc(sizeof(wide_abc));
    memcpy(units, wide_abc, sizeof(wide_abc));
    BunString adopted_wide = BunString__createExternalGloballyAllocatedUTF16(units, 4);
    CHECK(is_wide_impl(adopted_wide.impl.wtf) && adopted_wide.impl.wtf->characters == units);
    drop(adopted_wide);
}

static void static_strings_are_never_freed(void)
{
    static const uint8_t bytes[] = "static";
    BunString string = BunString__createStaticExternal(bytes, 6, true);
    __lsan_ignore_object(string.impl.wtf);
    CHECK(string.impl.wtf->characters == bytes && string_is_static(string.impl.wtf));
    lk_impl_ref(string.impl.wtf);
    drop(string);
    drop(string);
    CHECK(string.impl.wtf->ref_count == LK_IMPL_STATIC);
    CHECK(WTFStringImpl__costDuringGC(string.impl.wtf) == 0);
    CHECK(WTFStringImpl__isThreadIsolated(string.impl.wtf) && WTFStringImpl__isThreadShareable(string.impl.wtf));
    CHECK(string.impl.wtf->hash_and_flags >> LK_IMPL_HASH_SHIFT == 0);
    Bun__WTFStringImpl__ensureHash(string.impl.wtf);
    CHECK(string.impl.wtf->hash_and_flags >> LK_IMPL_HASH_SHIFT == Bun__WTFStringHashLatin1(bytes, 6));

    BunString hashed = BunString__createStaticExternalLatin1WithHash(bytes, 6, Bun__WTFStringHashLatin1(bytes, 6));
    __lsan_ignore_object(hashed.impl.wtf);
    CHECK(WTFStringImpl__hash(hashed.impl.wtf) == Bun__WTFStringHashLatin1(bytes, 6));
    CHECK(WTFStringImpl__isThreadShareable(hashed.impl.wtf));
    BunString wide = BunString__createStaticExternalUTF16WithHash(wide_abc, 4, Bun__WTFStringHashUTF16(wide_abc, 4));
    __lsan_ignore_object(wide.impl.wtf);
    CHECK(is_wide_impl(wide.impl.wtf) && WTFStringImpl__isThreadShareable(wide.impl.wtf));
}

static void the_hash_ignores_the_encoding(void)
{
    static const uint16_t wide[] = { 'k', 'e', 'y' };
    CHECK(Bun__WTFStringHashLatin1((const uint8_t *)"key", 3) == Bun__WTFStringHashUTF16(wide, 3));
    CHECK(WTFStringImpl__hash(WTFStringImpl__empty()) == string_hash_view(string_view_of_latin1("", 0)));
    BunString string = latin1("key");
    CHECK(WTFStringImpl__hash(string.impl.wtf) == Bun__WTFStringHashUTF16(wide, 3));
    CHECK(string.impl.wtf->hash_and_flags & LK_IMPL_8_BIT);
    drop(string);
}

static void a_substring_keeps_its_base(void)
{
    BunString base = latin1("hello world");
    BunString part = BunString__createSubstringSharingImpl(&base, 6, 5);
    BunString smaller = BunString__createSubstringSharingImpl(&part, 1, 3);
    drop(base);
    CHECK(is_text(part.impl.wtf, "world") && is_text(smaller.impl.wtf, "orl"));
    CHECK(!WTFStringImpl__isThreadIsolated(part.impl.wtf) && !WTFStringImpl__borrowsCharacters(part.impl.wtf));
    drop(part);
    CHECK(is_text(smaller.impl.wtf, "orl"));
    CHECK(WTFStringImpl__costDuringGC(smaller.impl.wtf) == 11);
    drop(smaller);

    BunString wide = BunString__fromUTF16(wide_abc, 4);
    BunString tail = BunString__createSubstringSharingImpl(&wide, 2, 2);
    drop(wide);
    CHECK(is_wide_impl(tail.impl.wtf) && ((const uint16_t *)tail.impl.wtf->characters)[0] == 0xd83d);
    drop(tail);
}

static void a_part_of_the_text_that_was_asked_for_last_shares_its_characters(void)
{
    static const char *const texts[] = { "'x'.repeat(1 << 20)", "'世'.repeat(1 << 20)" };
    LkRuntime *runtime = lk_runtime(ctx);
    for (size_t i = 0; i < countof(texts); i++) {
        size_t mark = lk_scope_open(runtime);
        BunString whole;
        CHECK(BunString__fromJS(ctx, js(texts[i]), &whole));
        BunString part = BunString__createSubstringSharingImpl(&whole, 5, 1 << 19);
        size_t before = runtime->rt->malloc_state.malloc_size;
        JSValue value = lk_decode(BunString__toJS(ctx, &part));
        CHECK(JS_VALUE_GET_STRING(value)->kind == JS_STRING_KIND_SLICE && JS_VALUE_GET_STRING(value)->len == 1 << 19);
        CHECK(runtime->rt->malloc_state.malloc_size - before < 1000);
        drop(part);
        drop(whole);
        lk_scope_close(runtime, mark);
    }
}

static void a_part_of_a_slice_is_a_copy(void)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    BunString whole;
    CHECK(BunString__fromJS(ctx, js("('x'.repeat(4 << 20)).slice(1, 1 << 20)"), &whole));
    BunString part = BunString__createSubstringSharingImpl(&whole, 5, 1 << 19);
    JSValue value = lk_decode(BunString__toJS(ctx, &part));
    CHECK(JS_VALUE_GET_STRING(value)->kind != JS_STRING_KIND_SLICE && JS_VALUE_GET_STRING(value)->len == 1 << 19);
    drop(part);
    drop(whole);
    lk_scope_close(runtime, mark);
}

static void a_part_of_a_lent_text_shares_its_characters(void)
{
    static const char *const texts[] = { "'x'.repeat(1 << 20)", "'世'.repeat(1 << 20)" };
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    for (size_t i = 0; i < countof(texts); i++) {
        LkValue text = js(texts[i]);
        lk_lend_text(ctx, lk_decode(text));
        LkStringView view;
        CHECK(lk_view(ctx, lk_decode(text), &view));
        uintptr_t bits = (uintptr_t)view.characters + ((size_t)5 << view.is_16_bit);
        BunString part = { .tag = LK_BUN_STRING_SLICE,
            .impl.encoded = { (const unsigned char *)(bits | (view.is_16_bit ? LK_SLICE_UTF16 : 0)), 1 << 19 } };
        size_t before = runtime->rt->malloc_state.malloc_size;
        JSValue value = lk_decode(BunString__toJS(ctx, &part));
        CHECK(JS_VALUE_GET_STRING(value)->kind == JS_STRING_KIND_SLICE && JS_VALUE_GET_STRING(value)->len == 1 << 19);
        CHECK(runtime->rt->malloc_state.malloc_size - before < 1000);
    }
    CHECK(runtime->lent[0] && runtime->lent[1]);
    uint32_t depth = runtime->depth;
    runtime->depth = 1;
    lk_scope_close(runtime, mark);
    CHECK(!runtime->lent[0] && !runtime->lent[1]);
    runtime->depth = depth - 1;
}

static void strings_cross_threads_as_copies(void)
{
    BunString string = latin1("shared");
    BunString copy = BunString__threadIsolatedCopy(&string);
    CHECK(copy.impl.wtf != string.impl.wtf && is_text(copy.impl.wtf, "shared"));
    drop(copy);

    LkStringImpl *before = string.impl.wtf;
    CHECK(!WTFStringImpl__isThreadShareable(before));
    BunString__makeThreadShareable(&string);
    CHECK(string.impl.wtf == before && WTFStringImpl__isThreadShareable(before));
    CHECK(before->ref_count == LK_IMPL_REF);
    drop(string);

    BunString atom = BunString__createAtom((const uint8_t *)"name", 4);
    LkStringImpl *original = atom.impl.wtf;
    BunString__makeThreadShareable(&atom);
    CHECK(atom.impl.wtf != original && WTFStringImpl__isThreadShareable(atom.impl.wtf));
    drop(atom);

    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    CHECK(BunString__threadIsolatedCopy(&empty).tag == LK_BUN_STRING_EMPTY);
    BunString__makeThreadShareable(&empty);
    CHECK(empty.tag == LK_BUN_STRING_EMPTY);

    char text[300];
    memset(text, 'x', sizeof(text));
    BunString small = latin1("tiny");
    BunString large = BunString__fromLatin1((const uint8_t *)text, sizeof(text));
    CHECK(WTFStringImpl__shareInPlace(small.impl.wtf, ctx) == NULL);
    LkStringImpl *shared = WTFStringImpl__shareInPlace(large.impl.wtf, ctx);
    CHECK(shared == large.impl.wtf && WTFStringImpl__isThreadShareable(shared));
    lk_impl_deref(shared);
    int context;
    released = 0;
    BunString external = BunString__createExternal((const uint8_t *)text, sizeof(text), true, &context, record_release);
    CHECK(WTFStringImpl__shareInPlace(external.impl.wtf, ctx) == NULL);
    LkStringImpl *copied = WTFStringImpl__tryCopyToShare(external.impl.wtf);
    CHECK(copied != external.impl.wtf && WTFStringImpl__isThreadShareable(copied));
    lk_impl_deref(copied);
    drop(external);
    drop(small);
    drop(large);
}

static void *take_and_drop(void *string)
{
    for (int i = 0; i < 2000; i++) {
        lk_impl_ref(string);
        Bun__WTFStringImpl__ensureHash(string);
        lk_impl_deref(string);
    }
    return NULL;
}

static void several_threads_can_hold_a_string(void)
{
    BunString string = latin1("counted by many");
    BunString__makeThreadShareable(&string);
    pthread_t threads[4];
    for (int i = 0; i < 4; i++)
        pthread_create(&threads[i], NULL, take_and_drop, string.impl.wtf);
    for (int i = 0; i < 4; i++)
        pthread_join(threads[i], NULL);
    CHECK(string.impl.wtf->ref_count == LK_IMPL_REF);
    drop(string);
}

static void uninitialized_impls_and_well_formed_text(void)
{
    CHECK(WTFStringImpl__tryCreateUninitialized8(0) == WTFStringImpl__empty());
    CHECK(WTFStringImpl__tryCreateUninitialized16((size_t)JS_STRING_LEN_MAX + 1) == NULL);
    LkStringImpl *eight = WTFStringImpl__tryCreateUninitialized8(2);
    LkStringImpl *sixteen = WTFStringImpl__tryCreateUninitialized16(2);
    CHECK(eight && !is_wide_impl(eight) && sixteen && is_wide_impl(sixteen));
    lk_impl_deref(eight);
    lk_impl_deref(sixteen);

    static const uint16_t broken[] = { 0xd800, 'a', 0xd83d, 0xde00, 0xdc00, 0xd800 };
    static const uint16_t fixed[] = { 0xfffd, 'a', 0xd83d, 0xde00, 0xfffd, 0xfffd };
    BunString string = BunString__fromUTF16(broken, 6);
    LkStringImpl *result = WTFStringImpl__toWellFormed(string.impl.wtf);
    CHECK(string_views_equal(string_view_of_impl(result), string_view_of_utf16(fixed, 6)));
    CHECK(WTFStringImpl__toWellFormed(result) == result);
    lk_impl_deref(result);
}

static void a_value_becomes_a_bun_string(void)
{
    BunString out;
    CHECK(BunString__fromJS(ctx, js("12.5"), &out) && is_text(out.impl.wtf, "12.5"));
    drop(out);
    CHECK(BunString__fromJS(ctx, js("'x'.repeat(5000) + 'y'.repeat(5000)"), &out) && out.impl.wtf->length == 10000);
    drop(out);
    CHECK(BunString__fromJS(ctx, js("''"), &out) && out.tag == LK_BUN_STRING_EMPTY);
    CHECK(BunString__fromJS(ctx, js("'\\u0107'"), &out) && is_wide_impl(out.impl.wtf));
    drop(out);
    CHECK(!BunString__fromJS(ctx, js("Symbol('no')"), &out) && out.tag == LK_BUN_STRING_DEAD);
    CHECK(threw("TypeError"));

    LkStringImpl *impl = JSC__JSValue__toStringImpl(js("({ toString: () => 'made' })"), ctx);
    CHECK(impl && is_text(impl, "made"));
    lk_impl_deref(impl);
    CHECK(JSC__JSValue__toStringImpl(js("''"), ctx) == WTFStringImpl__empty());
    CHECK(JSC__JSValue__toStringImpl(js("({ toString() { throw new RangeError() } })"), ctx) == NULL);
    CHECK(threw("RangeError"));
}

static void a_bun_string_becomes_a_value(void)
{
    static const char utf8[] = "z\xc5\xbc";
    static const uint8_t high[] = { 0xe9 };
    BunString inputs[] = {
        slice("plain", 5, 0),
        slice(high, 1, 0),
        slice(wide_abc, 4, LK_SLICE_UTF16),
        slice(utf8, 3, LK_SLICE_UTF8),
        { .tag = LK_BUN_STRING_EMPTY },
    };
    const char *expected[] = { "'plain'", "'\\xe9'", "'a\\u0107\\ud83d\\ude00'", "'z\\u017c'", "''" };
    for (size_t i = 0; i < 5; i++) {
        text_of("made", BunString__toJS(ctx, &inputs[i]));
        text_of("expected", js(expected[i]));
        CHECK(holds("made === expected"));
        BunString moved = inputs[i];
        text_of("made", BunString__transferToJS(&moved, ctx));
        CHECK(holds("made === expected"));
        CHECK(moved.tag == (inputs[i].tag == LK_BUN_STRING_EMPTY ? LK_BUN_STRING_EMPTY : LK_BUN_STRING_DEAD));
    }

    BunString owned = latin1("moved");
    lk_impl_ref(owned.impl.wtf);
    LkStringImpl *impl = owned.impl.wtf;
    text_of("made", BunString__transferToJS(&owned, ctx));
    CHECK(holds("made === 'moved'") && owned.tag == LK_BUN_STRING_DEAD && impl->ref_count == LK_IMPL_REF);
    lk_impl_deref(impl);

    BunString dead = { .tag = LK_BUN_STRING_DEAD };
    CHECK(BunString__toJS(ctx, &dead) == LK_EMPTY);
    CHECK(threw_code(LK_ERR_STRING_TOO_LONG));
    BunString failed = { .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    CHECK(BunString__transferToJS(&failed, ctx) == LK_EMPTY && failed.tag == LK_BUN_STRING_OUT_OF_MEMORY);
    CHECK(threw_code(LK_ERR_MEMORY_ALLOCATION_FAILED));
    BunString huge = slice("x", (size_t)JS_STRING_LEN_MAX + 1, 0);
    CHECK(BunString__toJS(ctx, &huge) == LK_EMPTY);
    CHECK(threw_code(LK_ERR_STRING_TOO_LONG));
}

static void json_is_parsed(void)
{
    BunString object = latin1("{\"a\":[1,\"\\u0107\"]}");
    parsed = 0;
    text_of("made", BunString__toJSON(ctx, &object));
    CHECK(parsed == 1);
    CHECK(holds("made.a[0] === 1 && made.a[1] === '\\u0107'"));
    drop(object);
    BunString wide = BunString__fromBytes((const uint8_t *)"\"\xc5\xbc\"", 4);
    text_of("made", BunString__toJSON(ctx, &wide));
    CHECK(holds("made === '\\u017c'"));
    drop(wide);

    BunString broken = latin1("{");
    CHECK(BunString__toJSON(ctx, &broken) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    drop(broken);
    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    CHECK(BunString__toJSON(ctx, &empty) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    BunString dead = { .tag = LK_BUN_STRING_DEAD };
    CHECK(BunString__toJSON(ctx, &dead) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
}

static void arrays_and_properties(void)
{
    BunString strings[] = { slice("one", 3, 0), { .tag = LK_BUN_STRING_EMPTY }, slice(wide_abc, 2, LK_SLICE_UTF16) };
    text_of("made", BunString__createArray(ctx, strings, 3));
    CHECK(holds("JSON.stringify(made) === JSON.stringify(['one', '', 'a\\u0107'])"));
    text_of("made", BunString__createArray(ctx, strings, 0));
    CHECK(holds("Array.isArray(made) && made.length === 0"));
    BunString broken[] = { { .tag = LK_BUN_STRING_DEAD } };
    CHECK(BunString__createArray(ctx, broken, 1) == LK_EMPTY);
    CHECK(threw_code(LK_ERR_STRING_TOO_LONG));

    LkValue target = js("globalThis.target = { set key(v) { throw new Error('setter') } }");
    BunString key = slice("key", 3, 0);
    JSC__JSValue__putBunString(target, ctx, &key, js("'value'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(target, 'key').value === 'value'"));
    BunString index = slice("7", 1, 0);
    JSC__JSValue__putBunString(target, ctx, &index, js("'seventh'"));
    CHECK(holds("target[7] === 'seventh'"));

    LkValue headers = js("globalThis.headers = {}");
    BunString name = slice("set-cookie", 10, 0);
    CHECK(JSC__JSValue__upsertBunStringArray(headers, ctx, &name, js("'a'")) == LK_UNDEFINED);
    CHECK(holds("headers['set-cookie'] === 'a'"));
    CHECK(JSC__JSValue__upsertBunStringArray(headers, ctx, &name, js("'b'")) == LK_UNDEFINED);
    CHECK(holds("JSON.stringify(headers['set-cookie']) === JSON.stringify(['a', 'b'])"));
    CHECK(JSC__JSValue__upsertBunStringArray(headers, ctx, &name, js("'c'")) == LK_UNDEFINED);
    CHECK(holds("headers['set-cookie'].join() === 'a,b,c'"));
    CHECK(JSC__JSValue__upsertBunStringArray(headers, ctx, &index, js("1")) == LK_UNDEFINED);
    CHECK(JSC__JSValue__upsertBunStringArray(headers, ctx, &index, js("2")) == LK_UNDEFINED);
    CHECK(holds("headers[7].join() === '1,2'"));

    BunString trapped = slice("x", 1, 0);
    LkValue proxy = js("globalThis.behind = { x: 'own' }; new Proxy(behind, { get() { throw new Error('get') } })");
    CHECK(JSC__JSValue__upsertBunStringArray(proxy, ctx, &trapped, js("'next'")) == LK_UNDEFINED);
    CHECK(holds("behind.x.join() === 'own,next'"));
    LkValue getter = js("globalThis.computed = { get x() { return this === computed ? 'got' : 'wrong' } }");
    CHECK(JSC__JSValue__upsertBunStringArray(getter, ctx, &trapped, js("'more'")) == LK_UNDEFINED);
    CHECK(holds("computed.x.join() === 'got,more'"));
    LkValue setter_only = js("globalThis.blind = { set x(v) {} }");
    CHECK(JSC__JSValue__upsertBunStringArray(setter_only, ctx, &trapped, js("'seen'")) == LK_UNDEFINED);
    CHECK(holds("blind.x.length === 2 && blind.x[0] === undefined && blind.x[1] === 'seen'"));

    CHECK(JSC__JSValue__upsertBunStringArray(js("5"), ctx, &name, LK_TRUE) == LK_EMPTY);
    CHECK(threw("TypeError"));
    BunString thrower = slice("x", 1, 0);
    CHECK(JSC__JSValue__upsertBunStringArray(js("({ get x() { throw new RangeError() } })"), ctx, &thrower, LK_TRUE) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void values_become_js_strings(void)
{
    text_of("made", JSC__JSValue__jsEmptyString(ctx));
    CHECK(holds("made === ''"));
    LkValue same = js("'kept'");
    CHECK(JSC__JSValue__toStringOrNull(same, ctx) == same);
    text_of("made", JSC__JSValue__toStringOrNull(js("42"), ctx));
    CHECK(holds("made === '42'"));
    CHECK(JSC__JSValue__toStringOrNull(js("Symbol()"), ctx) == LK_EMPTY);
    CHECK(threw("TypeError"));

    LkValue rope = js("'a'.repeat(9000) + 'b'.repeat(9000)");
    CHECK((rope & LK_KIND_MASK) == LK_KIND_ROPE);
    CHECK(JSC__JSString__tryGetValueImpl(rope) == NULL);
    CHECK(!JSC__JSString__ownsItsCharacters(rope));
    CHECK(JSC__JSValue__toResolvedString(rope, ctx) == rope);
    LkStringImpl *impl = JSC__JSString__tryGetValueImpl(rope);
    CHECK(impl && impl->length == 18000 && ((const char *)impl->characters)[9000] == 'b');
    CHECK(JSC__JSString__ownsItsCharacters(rope));
    CHECK(JSC__JSString__lengthIfLatin1Rope(rope) == 0);
    give("made", rope);
    CHECK(holds("made === 'a'.repeat(9000) + 'b'.repeat(9000)"));

    LkValue other = js("'c'.repeat(9000) + '\\u0107'.repeat(9000)");
    LkStringImpl *resolved = JSC__JSString__resolve(other, ctx);
    CHECK(resolved && resolved->length == 18000 && is_wide_impl(resolved));
    CHECK(JSC__JSValue__toResolvedString(js("({ toString() { throw new RangeError() } })"), ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));

    CHECK(JSC__JSValue__stringIncludes(js("'haystack'"), ctx, js("'stack'")));
    CHECK(!JSC__JSValue__stringIncludes(js("'haystack'"), ctx, js("'needle'")));
    CHECK(JSC__JSValue__stringIncludes(js("'x\\u0107y'"), ctx, js("'\\u0107'")));
    CHECK(JSC__JSValue__stringIncludes(js("12345"), ctx, js("''")));
    CHECK(!JSC__JSValue__stringIncludes(js("'x'"), ctx, js("Symbol()")));
    CHECK(threw("TypeError"));

    text_of("made", JSC__JSValue__toUSVString(js("'a\\ud800b\\ud83d\\ude00'"), ctx));
    CHECK(holds("made === 'a\\ufffdb\\ud83d\\ude00'"));
    LkValue whole = js("'\\ud83d\\ude00'");
    CHECK(JSC__JSValue__toUSVString(whole, ctx) == whole);
}

static void views_borrow_the_characters(void)
{
    LkValue string = js("'view'");
    LkValue owner = LK_EMPTY;
    BunString view = JSC__JSString__view(string, ctx, &owner);
    CHECK(owner == string && view.tag == LK_BUN_STRING_SLICE && view.impl.encoded.len == 4);
    CHECK(!memcmp(string_slice_characters(view.impl.encoded), "view", 4));

    LkValue rope = js("'r'.repeat(9000) + '\\u0107'.repeat(9000)");
    view = JSC__JSString__view(rope, ctx, &owner);
    CHECK(view.impl.encoded.len == 18000 && (uintptr_t)view.impl.encoded.ptr & LK_SLICE_UTF16);
    CHECK((owner & LK_KIND_MASK) == LK_KIND_STRING && ((const uint16_t *)string_slice_characters(view.impl.encoded))[9000] == 0x0107);

    BunString out;
    LkValue held = LK_EMPTY;
    LkValue made = JSC__JSValue__toJSStringView(js("123"), ctx, &out, &held);
    CHECK(made != LK_EMPTY && held == made && out.impl.encoded.len == 3);
    CHECK(JSC__JSValue__toJSStringView(js("Symbol()"), ctx, &out, &held) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static LkValue borrowed_from(const char *source, JSValue *slot)
{
    size_t mark = lk_scope_open(runtime);
    LkValue string = js(source);
    *slot = lk_dup(string);
    lk_scope_close(runtime, mark);
    return string;
}

static void a_view_owns_its_characters(void)
{
    const char *sources[] = { "'slot'.repeat(2000)", "'s'.repeat(9000) + 't'.repeat(9000)" };
    for (size_t i = 0; i < 2; i++) {
        JSValue slot;
        LkValue owner = LK_EMPTY;
        BunString view = JSC__JSString__view(borrowed_from(sources[i], &slot), ctx, &owner);
        JS_FreeValue(ctx, slot);
        collect();
        CHECK(((const char *)string_slice_characters(view.impl.encoded))[view.impl.encoded.len - 1] == "tt"[i]);
        BunString out;
        LkValue held = LK_EMPTY;
        LkValue string = borrowed_from(sources[i], &slot);
        CHECK(JSC__JSValue__toJSStringView(string, ctx, &out, &held) != LK_EMPTY);
        JS_FreeValue(ctx, slot);
        collect();
        CHECK(((const char *)string_slice_characters(out.impl.encoded))[out.impl.encoded.len - 1] == "tt"[i]);
    }
}

static void atoms_of_js_strings(void)
{
    LkValue first = JSC__JSValue__toAtomString(js("'click'"), ctx);
    LkValue second = JSC__JSValue__toAtomString(js("'cli' + 'ck'"), ctx);
    CHECK(first != LK_EMPTY && second != LK_EMPTY);
    uintptr_t atom = JSC__JSString__addressOfAtom(first);
    CHECK(JSC__JSString__addressOfAtom(second) == atom);
    CHECK(is_text((const LkStringImpl *)atom, "click"));
    size_t pinned = runtime->length;
    for (int i = 0; i < 10; i++)
        CHECK(JSC__JSString__addressOfAtom(first) == atom);
    CHECK(runtime->length == pinned);
    CHECK(JSC__JSString__addressOfAtom(js("'other'")) != atom);
    CHECK(JSC__JSString__addressOfAtom(js("''")) == (uintptr_t)WTFStringImpl__empty());
    LkValue rope = js("'n'.repeat(9000) + 'm'.repeat(9000)");
    CHECK(((const LkStringImpl *)JSC__JSString__addressOfAtom(rope))->length == 18000);

    LkStringImpl *kept = (LkStringImpl *)atom;
    lk_impl_ref(kept);
    size_t mark = lk_scope_open(runtime);
    CHECK(JSC__JSString__addressOfAtom(first) == atom);
    lk_scope_close(runtime, mark);
    CHECK(JSC__JSString__addressOfAtom(first) == atom);
    lk_impl_deref(kept);

    EncodedSlice text = { (const unsigned char *)"created", 7 };
    LkValue created = JSC__JSString__createAtom(ctx, &text);
    text_of("made", created);
    CHECK(holds("made === 'created'"));
    CHECK(is_text((const LkStringImpl *)JSC__JSString__addressOfAtom(created), "created"));
    CHECK(JSC__JSValue__toAtomString(js("Symbol()"), ctx) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void identifiers(void)
{
    EncodedSlice plain = { (const unsigned char *)"name", 4 };
    LkStringImpl *name = JSC__Identifier__create(ctx, &plain);
    CHECK(is_text(name, "name") && string_flags(name) & LK_IMPL_ATOM);
    LkStringImpl *again = JSC__Identifier__fromStringImpl(ctx, name);
    CHECK(again == name);
    lk_impl_deref(again);
    BunString ordinary = latin1("name");
    LkStringImpl *found = JSC__Identifier__fromStringImpl(ctx, ordinary.impl.wtf);
    CHECK(found == name);
    lk_impl_deref(found);
    drop(ordinary);
    CHECK(!JSC__Identifier__isIndex(&name));
    lk_impl_deref(name);

    EncodedSlice utf8 = { (const unsigned char *)((uintptr_t)"\xc5\xbc" | LK_SLICE_UTF8), 2 };
    LkStringImpl *decoded = JSC__Identifier__create(ctx, &utf8);
    CHECK(decoded->length == 1 && is_wide_impl(decoded));
    lk_impl_deref(decoded);

    const struct {
        const char *text;
        bool index;
    } cases[] = { { "0", true }, { "17", true }, { "4294967294", true }, { "4294967295", false }, { "01", false },
        { "-1", false }, { "1.0", false }, { "", false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        EncodedSlice text = { (const unsigned char *)cases[i].text, strlen(cases[i].text) };
        LkStringImpl *atom = JSC__Identifier__create(ctx, &text);
        CHECK(JSC__Identifier__isIndex(&atom) == cases[i].index);
        LkStringImpl *unless = JSC__Identifier__createUnlessIndex(ctx, &text);
        CHECK(!unless == cases[i].index);
        if (unless)
            lk_impl_deref(unless);
        lk_impl_deref(atom);
    }

    static const uint16_t narrow[] = { 'w', 0xe9 };
    BunString wide = BunString__fromUTF16(narrow, 2);
    LkStringImpl *latin = JSC__Identifier__latin1AtomFor(ctx, wide.impl.wtf);
    CHECK(latin && !is_wide_impl(latin) && latin->length == 2);
    CHECK(JSC__Identifier__latin1AtomFor(ctx, latin) == NULL);
    lk_impl_deref(latin);
    drop(wide);
    BunString beyond = BunString__fromUTF16(wide_abc, 4);
    CHECK(JSC__Identifier__latin1AtomFor(ctx, beyond.impl.wtf) == NULL);
    drop(beyond);
}

static void js_strings_are_built(void)
{
    text_of("made", JSC__JSString__createByCopying(ctx, (const uint8_t *)"copy\xe9", 5, true));
    CHECK(holds("made === 'copy\\xe9'"));
    uint8_t unaligned[1 + sizeof(wide_abc)];
    memcpy(unaligned + 1, wide_abc, sizeof(wide_abc));
    text_of("made", JSC__JSString__createByCopying(ctx, unaligned + 1, sizeof(wide_abc), false));
    CHECK(holds("made === 'a\\u0107\\ud83d\\ude00'"));
    static const uint16_t low[] = { 'o', 'k' };
    LkValue narrowed = JSC__JSString__createByCopying(ctx, (const uint8_t *)low, 4, false);
    CHECK(!JS_VALUE_GET_STRING(lk_decode(narrowed))->is_wide_char);
    text_of("made", narrowed);
    CHECK(holds("made === 'ok'"));
    text_of("made", JSC__JSString__createByCopying(ctx, (const uint8_t *)"", 0, false));
    CHECK(holds("made === ''"));

    text_of("made", JSC__JSString__createFromCodeUnit(ctx, 0x0107));
    CHECK(holds("made === '\\u0107'"));
    text_of("made", JSC__JSString__singleLatin1Character(ctx, 0xe9));
    CHECK(holds("made === '\\xe9'"));

    BunString string = latin1("adopted");
    lk_impl_ref(string.impl.wtf);
    lk_impl_ref(string.impl.wtf);
    text_of("made", JSC__JSString__adopt(ctx, string.impl.wtf));
    CHECK(holds("made === 'adopted'"));
    text_of("made", JSC__JSString__adoptShared(ctx, string.impl.wtf));
    CHECK(holds("made === 'adopted'") && string.impl.wtf->ref_count == LK_IMPL_REF);
    text_of("made", JSC__JSString__createSharing(ctx, string.impl.wtf));
    CHECK(holds("made === 'adopted'") && string.impl.wtf->ref_count == LK_IMPL_REF);

    CHECK(JSC__JSString__cachedFor(ctx, string.impl.wtf) == LK_EMPTY);
    LkValue made = JSC__JSString__createSharing(ctx, string.impl.wtf);
    JSC__JSString__cache(ctx, made);
    CHECK(JSC__JSString__cachedFor(ctx, string.impl.wtf) == made);
    BunString different = latin1("another");
    CHECK(JSC__JSString__cachedFor(ctx, different.impl.wtf) == LK_EMPTY);
    JSC__JSString__cache(ctx, JSC__JSString__createSharing(ctx, different.impl.wtf));
    CHECK(JSC__JSString__cachedFor(ctx, string.impl.wtf) == LK_EMPTY);
    drop(different);
    drop(string);

    uint8_t *characters = NULL;
    LkValue raw = JSC__JSString__tryCreateUninitializedLatin1(ctx, 3, &characters);
    CHECK(raw != LK_EMPTY && characters);
    memcpy(characters, "raw", 3);
    text_of("made", raw);
    CHECK(holds("made === 'raw'"));
    CHECK(JSC__JSString__tryCreateUninitializedLatin1(ctx, UINT32_MAX, &characters) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));

    text_of("made", JSC__JSString__concat(ctx, js("'a'"), js("'\\u0107'"), js("'c'.repeat(9000)")));
    CHECK(holds("made === 'a\\u0107' + 'c'.repeat(9000)"));
    LkValue half = js("'h'.repeat(2 ** 29)");
    CHECK(JSC__JSString__concat(ctx, half, half, js("''")) == LK_EMPTY);
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static void lengths_numbers_and_substrings(void)
{
    CHECK(JSC__JSString__length(js("'four'")) == 4);
    CHECK(JSC__JSString__length(js("'x'.repeat(9000) + 'y'.repeat(9000)")) == 18000);
    CHECK(JSC__JSString__isEmpty(js("''")) && !JSC__JSString__isEmpty(js("'x'")));
    CHECK(JSC__JSString__toInt32(js("'12.9'"), ctx) == 12);
    CHECK(JSC__JSString__toInt32(js("'0x10'"), ctx) == 16);
    CHECK(JSC__JSString__toInt32(js("'4294967297'"), ctx) == 1);
    CHECK(JSC__JSString__toInt32(js("'no'"), ctx) == 0);

    LkValue base = js("'0123456789'.repeat(1000)");
    CHECK(JSC__JSValue__toResolvedString(base, ctx) == base);
    text_of("made", JSC__JSString__substringOfResolved(base, ctx, 3, 4));
    CHECK(holds("made === '3456'"));
    LkValue large = JSC__JSString__substringOfResolved(base, ctx, 1, 9000);
    text_of("made", large);
    CHECK(holds("made === '0123456789'.repeat(1000).slice(1, 9001)"));
    uint32_t ranges[][2] = { { 0, 2 }, { 9998, 2 }, { 0, 0 } };
    LkValue parts[3];
    JSC__JSString__substringsOfResolved(base, ctx, ranges, 3, parts);
    text_of("first", parts[0]);
    text_of("second", parts[1]);
    text_of("third", parts[2]);
    CHECK(holds("first === '01' && second === '89' && third === ''"));

    LkValue wide = js("'ab\\u0107'");
    text_of("made", JSC__JSString__substringOfResolved(wide, ctx, 0, 2));
    CHECK(holds("made === 'ab'"));
}

typedef struct Copy {
    StringIterator iterator;
    char to[20000];
    int whole;
    int pieces;
} Copy;

static void copy_whole(StringIterator *iterator, const void *characters, uint32_t length)
{
    Copy *copy = (Copy *)iterator;
    copy->whole++;
    memcpy(copy->to, characters, length);
}

static void copy_piece(StringIterator *iterator, const void *characters, uint32_t length, uint32_t offset)
{
    Copy *copy = (Copy *)iterator;
    copy->pieces++;
    memcpy(copy->to + offset, characters, length);
}

static void stop_at_once(StringIterator *iterator, const void *characters, uint32_t length, uint32_t offset)
{
    Copy *copy = (Copy *)iterator;
    copy->pieces++;
    iterator->stop = true;
}

static void ropes_are_read_in_place(void)
{
    static Copy copy;
    copy = (Copy){ .iterator = { .append8 = copy_whole, .append16 = copy_whole, .write8 = copy_piece, .write16 = copy_piece } };
    LkValue rope = js("globalThis.rope = 'l'.repeat(9000) + 'r'.repeat(9000)");
    CHECK(JSC__JSString__lengthIfLatin1Rope(rope) == 18000);
    JSC__JSString__iterate(rope, &copy.iterator);
    CHECK(copy.pieces == 2 && copy.to[0] == 'l' && copy.to[8999] == 'l' && copy.to[9000] == 'r' && copy.to[17999] == 'r');

    copy.iterator.write8 = stop_at_once;
    copy.pieces = 0;
    JSC__JSString__iterate(rope, &copy.iterator);
    CHECK(copy.pieces == 1);
    JSC__JSString__iterate(js("'flat'"), &copy.iterator);
    CHECK(copy.whole == 1 && !memcmp(copy.to, "flat", 4));
    CHECK(JSC__JSString__lengthIfLatin1Rope(js("'flat'")) == 0);
    CHECK(JSC__JSString__lengthIfLatin1Rope(js("'l'.repeat(9000) + '\\u0107'.repeat(9000)")) == 0);

    BunString leaves[8];
    CHECK(JSC__JSString__leavesOfRope(rope, leaves, 8) == 2);
    CHECK(leaves[0].impl.encoded.len == 9000 && *(const char *)string_slice_characters(leaves[1].impl.encoded) == 'r');
    CHECK(JSC__JSString__leavesOfRope(rope, leaves, 1) == 0);
    CHECK(JSC__JSString__leavesOfRope(js("'flat'"), leaves, 8) == 0);
    CHECK(JSC__JSString__leavesOfRope(js("'x'.repeat(9000) + '\\ud83d' + ('\\ude00' + 'y'.repeat(9000))"), leaves, 8) == 0);
    CHECK(JSC__JSString__leavesOfRope(js("'x'.repeat(9000) + 'y'.repeat(9000) + 'z'.repeat(9000)"), leaves, 8) == 3);

    uint16_t first[5];
    LkValue short_first = js("'abc'.repeat(1) + 'd'.repeat(9000) + 'e'.repeat(9000)");
    CHECK(JSC__JSString__firstCharacters(short_first, first, 5) == 5 && first[0] == 'a' && first[4] == 'd');
    CHECK(JSC__JSString__firstCharacters(js("'ab'"), first, 5) == 2 && first[1] == 'b');
    CHECK(JSC__JSString__firstCharacters(js("'\\u0107'"), first, 5) == 1 && first[0] == 0x0107);

    uint32_t version = JSC__JSString__addressVersion(rope);
    CHECK(JSC__JSString__addressVersion(rope) == version);
    CHECK(JSC__JSString__addressVersion(js("'l'.repeat(9000) + 'r'.repeat(9000)")) != version);
    give("copy", rope);
    CHECK(holds("copy.length === 18000"));
}

static void a_builder_collects_text(void)
{
    StringBuilder builder;
    StringBuilder__init(&builder);
    text_of("made", StringBuilder__toString(&builder, ctx));
    CHECK(holds("made === ''"));
    StringBuilder__appendLatin1(&builder, (const uint8_t *)"n=\xe9 ", 4);
    StringBuilder__appendInt(&builder, -12);
    StringBuilder__appendLChar(&builder, ' ');
    StringBuilder__appendUsize(&builder, SIZE_MAX);
    StringBuilder__appendLChar(&builder, ' ');
    const double numbers[] = { 0.1, -0.0, 1e21, 1e-7, NAN, -INFINITY, 100 };
    for (size_t i = 0; i < 7; i++) {
        StringBuilder__appendDouble(&builder, numbers[i]);
        StringBuilder__appendLChar(&builder, ';');
    }
    text_of("made", StringBuilder__toString(&builder, ctx));
    CHECK(holds("made === 'n=\\xe9 -12 18446744073709551615 ' + [0.1, -0, 1e21, 1e-7, NaN, -Infinity, 100].join(';') + ';'"));
    StringBuilder__deinit(&builder);

    StringBuilder__init(&builder);
    StringBuilder__ensureUnusedCapacity(&builder, 100);
    CHECK(builder.capacity >= 100 && builder.length == 0);
    StringBuilder__appendUChar(&builder, 'a');
    CHECK(!builder.is_16_bit);
    StringBuilder__appendUChar(&builder, 0x0107);
    CHECK(builder.is_16_bit);
    BunString strings[] = {
        latin1("-impl-"),
        slice("lat", 3, 0),
        slice(wide_abc, 4, LK_SLICE_UTF16),
        slice("\xc5\xbc", 2, LK_SLICE_UTF8),
        { .tag = LK_BUN_STRING_EMPTY },
        { .tag = LK_BUN_STRING_DEAD },
    };
    for (size_t i = 0; i < 6; i++)
        StringBuilder__appendString(&builder, &strings[i]);
    text_of("made", StringBuilder__toString(&builder, ctx));
    CHECK(holds("made === 'a\\u0107-impl-lata\\u0107\\ud83d\\ude00\\u017c'"));
    drop(strings[0]);

    StringBuilder__ensureUnusedCapacity(&builder, SIZE_MAX);
    CHECK(builder.overflowed);
    StringBuilder__appendString(&builder, &strings[1]);
    StringBuilder__appendLChar(&builder, 'z');
    CHECK(StringBuilder__toString(&builder, ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(holds("thrown.message === 'Out of memory'"));
    StringBuilder__deinit(&builder);
}

static void the_realm_of_another_context_works(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    LkValue atom = JSC__JSValue__toAtomString(lk_own(other, JS_NewString(other, "there")), other);
    CHECK(atom != LK_EMPTY && JSC__JSString__addressOfAtom(atom));
    lk_context_destroy(other);
    CHECK(is_text((const LkStringImpl *)JSC__JSString__addressOfAtom(atom), "there"));
}

static void a_text_that_gets_too_long_can_be_caught(void)
{
    js("globalThis.long = 'x'.repeat(2 ** 20); globalThis.edge = 'x'.repeat(2 ** 20 - 1);"
       "for (let i = 0; i < 10; i++) { edge += long; if (i < 9) long += long }"
       "globalThis.fails = make => { try { make(); return false } catch (error) { return error instanceof RangeError && error.message === 'Out of memory' } };"
       "undefined");
    CHECK(holds("long.length === 2 ** 29 && edge.length === 2 ** 30 - 1 && fails(() => edge + 'x') && fails(() => 'x' + edge)"));
    CHECK(holds("fails(() => long + long) && fails(() => `${long}${long}`) && fails(() => { long += long }) && long.length === 2 ** 29"));
    CHECK(holds("fails(() => 'x'.repeat(2 ** 30)) && fails(() => 'x'.padStart(2 ** 30)) && fails(() => 'x'.padEnd(2 ** 30))"));
    js("delete globalThis.long; delete globalThis.edge; delete globalThis.fails");
}

/// A long text that was put together is a rope. It has another tag than a flat text and is equal to it all the same.
static void a_rope_is_equal_to_its_text(void)
{
    CHECK(holds("const long = 'x'.repeat(9000), flat = (long + 'b').split('').join(''); long + 'b' == flat"));
    CHECK(JS_VALUE_GET_TAG(lk_decode(js("long + 'b'"))) == JS_TAG_STRING_ROPE && JS_VALUE_GET_TAG(lk_decode(js("flat"))) == JS_TAG_STRING);
    CHECK(holds("globalThis.joins = [(a, m, b) => a + m + b, (a, m, b) => `${a}${m}${b}`, (a, m, b) => a.concat(m, b), (a, m, b) => { let s = a; s += m; s += b; return s }];"
                "globalThis.wrong = (a, m, b, c) => { const text = [a, m, b].join(''), other = [a, m, c].join(''); return joins.filter(join => { const make = () => join(a, m, b); for (let i = 0; i < 60; i++) {"
                " if (!(make() == text) || !(text == make()) || !(make() == make()) || make() != text || text != make() || make() != make()) return true;"
                " if (make() == other || other == make() || !(make() != other) || !(other != make()) || (make() === text) !== (make() == text) || (make() === other) !== (make() == other)) return true;"
                " if (make() == null || make() == undefined || make() == Symbol.iterator || make() == {} || make() == 5 || make() == true) return true;"
                " if (make() != { toString: () => text } || !(new String(text) == make()) || !(make() == new String(text))) return true } return false }).length }; true"));
    CHECK(holds("wrong('a', 'm'.repeat(9000), 'b', 'c') === 0 && wrong('', 'm'.repeat(9000), 'b', 'c') === 0 && wrong('a', 'm'.repeat(9000), '', 'c') === 0"));
    CHECK(holds("wrong('\\u20ac', 'm'.repeat(9000), 'b', 'c') === 0 && wrong('a', '\\u20ac'.repeat(9000), 'b', '\\u20ac') === 0 && wrong('a', 'm'.repeat(600), 'b', 'c') === 0"));
    js("delete globalThis.joins; delete globalThis.wrong");
}

/// Digits are read as a BigInt when they meet one, not as a number that rounds them.
static void a_rope_of_digits_meets_a_bigint(void)
{
    CHECK(holds("const zeros = '0'.repeat(9000), digits = () => zeros + '9007199254740993', word = () => zeros + 'x'; [2n ** 53n + 1n].every(big => {"
                " for (let i = 0; i < 60; i++) if (digits() < big || digits() > big || big < digits() || big > digits() || !(digits() <= big) || !(digits() >= big) || !(big <= digits()) || !(big >= digits()) || !(digits() == big) || digits() != big) return false;"
                " return digits() > big - 1n && !(digits() <= big - 1n) && big - 1n < digits() && digits() < big + 1n && !(big + 1n <= digits()) })"));
    CHECK(holds("!(word() < 1n) && !(word() > 1n) && !(word() <= 1n) && !(word() >= 1n) && !(1n < word()) && !(1n >= word()) && word() != 1n && !(1n == word())"));
}

/// The engine has a limit for the size of a BigInt. A text just below it, that the parser refuses by its estimate, throws where it is
/// compared. A text beyond every BigInt is ordered by its sign.
static void too_many_digits_for_a_bigint_can_be_caught(void)
{
    CHECK(holds("const nines = '9'.repeat(312000), one = (nines + '1').split('').join(''); [() => nines + '1', () => one].every(make =>"
                " [() => make() < 1n, () => make() > 1n, () => make() <= 1n, () => make() >= 1n, () => 1n < make(), () => 1n > make(), () => make() == 1n, () => make() != 1n, () => 1n == make()].every(compare => {"
                " try { compare() } catch (error) { return error instanceof RangeError } return false }))"));
    CHECK(holds("(() => { const nines = '9'.repeat(400000), one = (nines + '1').split('').join(''); return [() => nines + '1', () => one].every(make =>"
                " [make() < 1n, make() > 1n, make() <= 1n, make() >= 1n, 1n < make(), 1n > make(), make() == 1n, make() != 1n, 1n == make()].map(Number).join('') === '010110010') })()"));
}

static uint32_t pieces_of(JSValueConst v, const void *wanted, bool *found)
{
    if (JS_VALUE_GET_PTR(v) == wanted)
        *found = true;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING)
        return 1;
    JSStringRope *r = JS_VALUE_GET_STRING_ROPE(v);
    CHECK(r->depth <= JS_STRING_ROPE_MAX_DEPTH && r->len == string_rope_get_len(r->left) + string_rope_get_len(r->right));
    return pieces_of(r->left, wanted, found) + pieces_of(r->right, wanted, found);
}

static JSValue letters(int length, char c)
{
    char text[1024];
    memset(text, c, length);
    return js_new_string8_len(ctx, text, length);
}

/// A text that grows at the front and at the end joins short pieces at both ends, also when others hold older states of it.
static void a_text_grows_at_both_ends(void)
{
    static char expected[80001];
    bool found = false;
    JSValue s = js_empty_string(rt), older = JS_UNDEFINED;
    for (int i = 0; i < 40000; i++) {
        s = JS_ConcatString(ctx, letters(1, 'a' + i % 26), s);
        s = JS_ConcatString(ctx, s, letters(1, 'A' + i % 26));
        expected[39999 - i] = 'a' + i % 26;
        expected[40000 + i] = 'A' + i % 26;
        if (i == 20000)
            older = js_dup(s);
    }
    CHECK(pieces_of(s, NULL, &found) < 2 * 80000 / 512 + 20);
    JSValue flat = JS_ToStringFree(ctx, s);
    CHECK(JS_VALUE_GET_STRING(flat)->len == 80000 && !memcmp(str8(JS_VALUE_GET_STRING(flat)), expected, 80000));
    JS_FreeValue(ctx, flat);
    flat = JS_ToStringFree(ctx, older);
    CHECK(JS_VALUE_GET_STRING(flat)->len == 40002 && !memcmp(str8(JS_VALUE_GET_STRING(flat)), expected + 19999, 40002));
    JS_FreeValue(ctx, flat);
    CHECK(holds("(() => { let s = '', wide = '', parts = []; for (let i = 0; i < 3000; i++) { s = `<${i}>${s}</${i}>`; if (i % 700 === 0) wide += '\\u20ac'; wide = i + wide; wide += 'z'; parts.push(i) }"
                " return s.startsWith('<2999><2998>') && s.endsWith('</2998></2999>') && s.length === 36780 && wide.split('\\u20ac').length === 6 && wide.split('z').length === 3001 })()"));
    CHECK(holds("(() => { let s = 'm'.repeat(600); const kept = []; for (let i = 0; i < 50; i++) { s = 'a' + s + 'b'; kept.push(s) } return kept.every((t, i) => t === 'a'.repeat(i + 1) + 'm'.repeat(600) + 'b'.repeat(i + 1)) })()"));
}

/// A template joins its parts as `+` does when one of them is long, and does not copy the long one each time.
static void a_template_grows_too(void)
{
    LkValue grown = js("(() => { let s = ''; for (let i = 0; i < 5000; i++) s = `<i>${s}</i>`; return s })()");
    bool found = false;
    CHECK(JS_VALUE_GET_TAG(lk_decode(grown)) == JS_TAG_STRING_ROPE && pieces_of(lk_decode(grown), NULL, &found) < 2 * 35000 / 512 + 20);
    give("grown", grown);
    CHECK(holds("grown.length === 35000 && grown === '<i>'.repeat(5000) + '</i>'.repeat(5000)"));
    CHECK(holds("(() => { const long = 'm'.repeat(8193), wide = '\\u20ac'.repeat(9000); return `a${long}b${wide}c` === 'a' + long + 'b' + wide + 'c' && long.concat() === long && long.concat('x', 1, null) === long + 'x1null' && `${long}` === long && ''.concat(long, long).length === 16386 })()"));
    js("globalThis.grown = 'a' + 'm'.repeat(9000) + 'b'; { const f = s => `<${s}>`; for (let i = 0; i < 9; i++) f(grown) }; undefined");
    CHECK(JS_VALUE_GET_TAG(lk_decode(js("grown"))) == JS_TAG_STRING_ROPE && string_rope_get_len(JS_VALUE_GET_STRING_ROPE(lk_decode(js("grown")))->right) == 1);
    js("delete globalThis.grown");
    CHECK(holds("(() => { const rope = n => { let s = 'm'.repeat(9000 + n); return 'a' + s + 'b' }, flat = n => ['a', 'm'.repeat(9000 + n), 'b'].join('');"
                " for (let i = 0; i < 60; i++) { const o = { [rope(0)]: 1, [rope(1)]() { return 2 }, get [rope(2)]() { return 3 } }; o[rope(0)] += 4; o[rope(0)]++; o[rope(3)] ??= 7; const { [rope(3)]: seven, ...others } = o;"
                " class C { static [rope(4)] = 8; [rope(5)] = 9; static [rope(6)]() {} } o[rope(7)] = class {}; ({ [rope(8)]: o.x } = { [flat(8)]: 10 });"
                " if (o[flat(0)] !== 6 || o[flat(1)]() !== 2 || o[flat(1)].name !== flat(1) || o[flat(2)] !== 3 || seven !== 7 || flat(3) in others || C[flat(4)] !== 8 || new C()[flat(5)] !== 9 || C[flat(6)].name !== flat(6) || o.x !== 10 || delete o[rope(0)] !== true || rope(0) in o) return false }"
                " const seen = []; const tag = (s, ...v) => v.length, once = { toString() { seen.push(1); return 'k' } }; return `<${once}>${rope(0)}` === '<k>' + flat(0) && seen.length === 1 && tag`${rope(0)}x${1}` === 2 })()"));
}

/// Templates and `concat` give ropes where they gave flat texts before.
static void a_rope_of_a_template_is_equal_to_its_text(void)
{
    CHECK(holds("(() => { const long = 'm'.repeat(9000), flat = ['a', long, 'b'].join('');"
                " return [() => `a${long}b`, () => 'a'.concat(long, 'b'), () => ('a' + long).concat('b')].every(make => { for (let i = 0; i < 20; i++) if (!(make() == flat && flat == make() && make() === flat && !(make() != flat) && !(make() < flat))) return false; return true }) })()"));
    CHECK(holds("(() => { const x = 'x'.repeat(9000); return ['bound '.concat(x), 'bound ' + x, `bound ${x}`].every(value => Object.defineProperty(function () {}.bind(), 'name', { value }).toString().startsWith('function xxx')) })()"));
    LkValue grown = js("(() => { let s = 'x'.repeat(9000); for (let i = 0; i < 5000; i++) s = s.concat('a', 'b'); return s })()");
    bool found = false;
    CHECK(JS_VALUE_GET_TAG(lk_decode(grown)) == JS_TAG_STRING_ROPE && pieces_of(lk_decode(grown), NULL, &found) < 2 * 19000 / 512 + 20);
}

/// What was put in order once is moved as a whole the next time.
static void a_rope_in_order_is_not_taken_apart(void)
{
    JSValue s = letters(600, 'x');
    for (int i = 0; i < 100; i++)
        s = JS_ConcatString(ctx, s, letters(600, 'x'));
    CHECK(JS_VALUE_GET_STRING_ROPE(s)->depth < JS_STRING_ROPE_MAX_DEPTH);
    JSValue ordered = js_dup(s);
    while (!js_rope_is_balanced(JS_VALUE_GET_STRING_ROPE(ordered))) {
        JSValue part = js_dup(JS_VALUE_GET_STRING_ROPE(ordered)->left);
        JS_FreeValue(ctx, ordered);
        ordered = part;
        CHECK(JS_VALUE_GET_TAG(ordered) == JS_TAG_STRING_ROPE);
    }
    CHECK(JS_VALUE_GET_STRING_ROPE(ordered)->depth > 5);
    for (int i = 0; i < 1000; i++)
        s = JS_ConcatString(ctx, s, letters(600, 'y'));
    bool found = false;
    CHECK(pieces_of(s, JS_VALUE_GET_PTR(ordered), &found) == 1101 && found);
    JS_FreeValue(ctx, ordered);
    JS_FreeValue(ctx, s);
}

static int given_back;

static void give_back(JSRuntime *runtime_of_text, void *characters, void *opaque)
{
    given_back++;
}

/// The characters of an external text belong to somebody else: they are copied, never written and never kept behind its death.
static void an_external_text_grows_by_copies(void)
{
    static const int sizes[] = { 1, 100, 512, 513, 9000 };
    for (size_t i = 0; i < countof(sizes); i++) {
        for (int wide = 0; wide < 2; wide++) {
            static uint16_t characters[9000];
            size_t bytes = (size_t)sizes[i] << wide;
            memset(characters, 'e', sizeof(characters));
            if (wide)
                for (int k = 0; k < sizes[i]; k++)
                    characters[k] = 0x20ac;
            given_back = 0;
            JSValue external = lk_new_external_string(ctx, characters, sizes[i], wide, give_back, NULL);
            JSValue s = js_dup(external);
            for (int k = 0; k < 300; k++) {
                s = JS_ConcatString(ctx, letters(1, 'a'), s);
                s = JS_ConcatString(ctx, s, k == 100 ? js_dup(external) : letters(1, 'b'));
            }
            JS_FreeValue(ctx, external);
            JSValue flat = JS_ToStringFree(ctx, s);
            CHECK(given_back == 1);
            JSString *p = JS_VALUE_GET_STRING(flat);
            int e = wide ? 0x20ac : 'e', wrong = 0, n = sizes[i];
            CHECK((int)p->len == 599 + 2 * n);
            for (int k = 0; k < (int)p->len; k++)
                wrong += string_get(p, k) != (k < 300 ? 'a' : k < 300 + n ? e : k < 400 + n ? 'b' : k < 400 + 2 * n ? e : 'b');
            CHECK(wrong == 0);
            for (size_t k = 0; k < bytes >> wide; k++)
                wrong += (wide ? characters[k] : ((uint8_t *)characters)[k]) != e;
            CHECK(wrong == 0);
            JS_FreeValue(ctx, flat);

            external = lk_new_external_string(ctx, characters, sizes[i], wide, give_back, NULL);
            s = JS_ConcatString(ctx, letters(600, 'm'), js_sub_string(ctx, JS_VALUE_GET_STRING(external), sizes[i] / 3, sizes[i]));
            JS_FreeValue(ctx, external);
            CHECK(given_back == 2);
            s = JS_ConcatString(ctx, letters(1, 'a'), JS_ConcatString(ctx, s, letters(1, 'b')));
            CHECK(string_rope_get_len(s) == 602u + sizes[i] - sizes[i] / 3);
            JS_FreeValue(ctx, s);
        }
    }
}

static void ropes_fail_cleanly(void)
{
    CHECK(holds("(() => { let s = 'x'.repeat(600); s = 'a' + s + 'b'; while (s.length < 2 ** 29) s = s + s; for (const f of [() => s + s, () => { let t = s; for (;;) t = t + s }]) try { f(); return false } catch (error) { if (!(error instanceof Error)) return false }"
                " return ('a' + s + 'b').length === s.length + 2 })()"));
    int failed = 0;
    for (size_t extra = 0; extra < 4000; extra += 40) {
        JSValue s = JS_ConcatString(ctx, JS_ConcatString(ctx, letters(1, 'a'), letters(600, 'm')), letters(1, 'b'));
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + extra);
        for (int i = 0; i < 40 && !JS_IsException(s); i++) {
            JSValue text = letters(100, 'c');
            s = JS_IsException(text) ? (JS_FreeValue(ctx, s), JS_EXCEPTION) : i & 1 ? JS_ConcatString(ctx, s, text) : JS_ConcatString(ctx, text, s);
        }
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(s)) {
            failed++;
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        JS_FreeValue(ctx, s);
    }
    CHECK(failed > 3);
}

RUN_TESTS(
    { "a part of the text that was asked for last shares its characters", a_part_of_the_text_that_was_asked_for_last_shares_its_characters },
    { "a part of a slice is a copy", a_part_of_a_slice_is_a_copy },
    { "a part of a lent text shares its characters", a_part_of_a_lent_text_shares_its_characters },
    { "strings are made from bytes", strings_are_made_from_bytes },
    { "utf-8 is decoded as the standard says", utf8_is_decoded_as_the_standard_says },
    { "decoding stays inside what was counted", decoding_stays_inside_what_was_counted },
    { "atoms are shared and go away", atoms_are_shared_and_go_away },
    { "a name holds the text of an addon", a_name_holds_the_text_of_an_addon },
    { "a long text is copied once", a_long_text_is_copied_once },
    { "external characters are given back", external_characters_are_given_back },
    { "static strings are never freed", static_strings_are_never_freed },
    { "the hash ignores the encoding", the_hash_ignores_the_encoding },
    { "a substring keeps its base", a_substring_keeps_its_base },
    { "strings cross threads as copies", strings_cross_threads_as_copies },
    { "several threads can hold a string", several_threads_can_hold_a_string },
    { "uninitialized impls and well-formed text", uninitialized_impls_and_well_formed_text },
    { "a value becomes a bun string", a_value_becomes_a_bun_string },
    { "a bun string becomes a value", a_bun_string_becomes_a_value },
    { "json is parsed", json_is_parsed },
    { "arrays and properties", arrays_and_properties },
    { "values become js strings", values_become_js_strings },
    { "views borrow the characters", views_borrow_the_characters },
    { "a view owns its characters", a_view_owns_its_characters },
    { "atoms of js strings", atoms_of_js_strings },
    { "identifiers", identifiers },
    { "js strings are built", js_strings_are_built },
    { "lengths, numbers and substrings", lengths_numbers_and_substrings },
    { "ropes are read in place", ropes_are_read_in_place },
    { "a builder collects text", a_builder_collects_text },
    { "a text that gets too long can be caught", a_text_that_gets_too_long_can_be_caught },
    { "the realm of another context works", the_realm_of_another_context_works },
    { "a rope is equal to its text", a_rope_is_equal_to_its_text },
    { "a rope of digits meets a BigInt", a_rope_of_digits_meets_a_bigint },
    { "too many digits for a BigInt can be caught", too_many_digits_for_a_bigint_can_be_caught },
    { "a text grows at both ends", a_text_grows_at_both_ends },
    { "a template grows too", a_template_grows_too },
    { "a rope of a template is equal to its text", a_rope_of_a_template_is_equal_to_its_text },
    { "a rope in order is not taken apart", a_rope_in_order_is_not_taken_apart },
    { "an external text grows by copies", an_external_text_grows_by_copies },
    { "ropes fail cleanly", ropes_fail_cleanly })
