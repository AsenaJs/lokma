#include "harness.h"
#include "../glue/property.c"

#define TEST_ATOMS 16384

static LkStringImpl *test_atoms[TEST_ATOMS];
static size_t test_atom_count;

static uint32_t test_unit(const void *characters, size_t i, bool is_16_bit)
{
    return is_16_bit ? ((const uint16_t *)characters)[i] : ((const uint8_t *)characters)[i];
}

static bool test_impl_is(const LkStringImpl *impl, const void *characters, size_t length, bool is_16_bit)
{
    bool wide = !(atomic_load(&impl->hash_and_flags) & LK_IMPL_8_BIT);
    if (impl->length != length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (test_unit(impl->characters, i, wide) != test_unit(characters, i, is_16_bit))
            return false;
    return true;
}

typedef struct TestPrivateSymbols {
    JSValue symbols[LK_PRIVATE_COUNT];
    bool made[LK_PRIVATE_COUNT];
} TestPrivateSymbols;

static void test_private_symbols_release(JSRuntime *runtime_of_symbols, void *opaque)
{
    TestPrivateSymbols *state = opaque;
    for (int i = 0; i < LK_PRIVATE_COUNT; i++) {
        if (state->made[i])
            JS_FreeValueRT(runtime_of_symbols, state->symbols[i]);
        state->made[i] = false;
    }
}

static const LkStateOps test_private_symbols_ops = {
    .size = sizeof(TestPrivateSymbols),
    .release = test_private_symbols_release,
};

LkValue lk_private_symbol(JSRuntime *runtime_of_symbols, LkPrivateName name)
{
    TestPrivateSymbols *state = lk_runtime_state(runtime_of_symbols, LK_UNIT_MISC, &test_private_symbols_ops);
    if (!state->made[name]) {
        state->symbols[name] = JS_NewPrivateSymbol(ctx, "private");
        state->made[name] = true;
    }
    return lk_peek(state->symbols[name]);
}

LkStringImpl *JSC__Identifier__create(JSContext *context, const EncodedSlice *name)
{
    uintptr_t bits = (uintptr_t)name->ptr;
    bool is_16_bit = bits & LK_SLICE_UTF16;
    const void *characters = (const void *)(bits & LK_SLICE_POINTER);
    for (size_t i = 0; i < test_atom_count; i++) {
        if (test_impl_is(test_atoms[i], characters, name->len, is_16_bit)) {
            lk_impl_ref(test_atoms[i]);
            return test_atoms[i];
        }
    }
    LkStringImpl *impl = lk_impl_create(characters, name->len, is_16_bit);
    atomic_fetch_or(&impl->hash_and_flags, LK_IMPL_ATOM);
    if (test_atom_count == TEST_ATOMS)
        abort();
    test_atoms[test_atom_count++] = impl;
    return impl;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    for (size_t i = 0; i < test_atom_count; i++) {
        if (test_atoms[i] == impl) {
            test_atoms[i] = test_atoms[--test_atom_count];
            break;
        }
    }
    free(impl);
}

static JSClassID test_read_through_class;

bool lk_module_is_require_cache(JSRuntime *runtime_of_objects, JSClassID class_id)
{
    return class_id && class_id == test_read_through_class;
}

static JSValue test_read_through_get(JSContext *context, JSValueConst object, JSAtom atom, JSValueConst receiver)
{
    return JS_NewInt32(context, 7);
}

static JSClassExoticMethods test_read_through_methods = { .get_property = test_read_through_get };

static void test_read_through(void)
{
    JS_NewClassID(rt, &test_read_through_class);
    JS_NewClass(rt, test_read_through_class, &(JSClassDef){ .class_name = "ReadThrough", .exotic = &test_read_through_methods });
    LkValue object = lk_own(ctx, JS_NewObjectProtoClass(ctx, JS_NULL, test_read_through_class));
    give("read", JSC__JSValue__fastGet(object, ctx, PROPERTY_METHOD));
    CHECK(holds("read === 7"));
}

static void test_no_atom_is_left(void)
{
    if (!test_atom_count)
        return;
    printf("FAIL %zu names are left at exit\n", test_atom_count);
    fflush(stdout);
    _Exit(1);
}

static EncodedSlice latin1(const char *text)
{
    return (EncodedSlice){ (const unsigned char *)text, strlen(text) };
}

static EncodedSlice utf16(const uint16_t *units, size_t length)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)units | LK_SLICE_UTF16), length };
}

static EncodedSlice utf8(const char *text)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF8), strlen(text) };
}

static BunString bun(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = latin1(text) };
}

static const uint16_t wide[] = { 0x15f, 'e', 'y' };
static const uint16_t narrow_as_wide[] = { 'a' };

static bool name_is(const LkStringImpl *impl, const char *text)
{
    return test_impl_is(impl, text, strlen(text), false);
}

static bool string_is(const BunString *string, const char *text)
{
    return string->tag == LK_BUN_STRING_IMPL && name_is(string->impl.wtf, text);
}

static LkStringImpl *identifier(const char *text)
{
    EncodedSlice slice = latin1(text);
    return JSC__Identifier__create(ctx, &slice);
}

static LkValue number(int value)
{
    return lk_peek(JS_NewInt32(ctx, value));
}

static LkValue text(const char *characters)
{
    return lk_own(ctx, JS_NewString(ctx, characters));
}

static bool matches(const char *expression, LkValue value)
{
    if (value == LK_EMPTY)
        return false;
    give("value", value);
    return holds(expression);
}

static const uint8_t builtin_method = PROPERTY_METHOD;

static void iterates_own_properties(void)
{
    LkValue object = js("globalThis.object = { b: 1, a: 'two', 5: 3, '\\u015fey': 4, [Symbol('s')]: 6 };"
                        "Object.defineProperty(object, 'hidden', { value: 7 }); object");
    size_t count = 99;
    PropertyIterator *iterator = Bun__JSPropertyIterator__create(ctx, object, &count, true, false, false);
    CHECK(count == 4);
    CHECK(Bun__JSPropertyIterator__getLongestPropertyName(iterator, ctx, object) == 3);
    BunString name = { 0 };
    CHECK(matches("value === 3", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 0)));
    CHECK(string_is(&name, "5"));
    CHECK(matches("value === 1", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 1)));
    CHECK(string_is(&name, "b"));
    CHECK(matches("value === 'two'", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 2)));
    CHECK(string_is(&name, "a"));
    Bun__JSPropertyIterator__getName(iterator, &name, 3);
    CHECK(name.tag == LK_BUN_STRING_IMPL && test_impl_is(name.impl.wtf, wide, 3, true));
    CHECK(atomic_load(&name.impl.wtf->hash_and_flags) & LK_IMPL_ATOM);
    js("delete object.b; object.added = 1; 0");
    CHECK(Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 1) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    Bun__JSPropertyIterator__getName(iterator, &name, 1);
    CHECK(string_is(&name, "b"));
    Bun__JSPropertyIterator__deinit(iterator);
    iterator = Bun__JSPropertyIterator__create(ctx, object, &count, true, false, true);
    CHECK(count == 5);
    Bun__JSPropertyIterator__getName(iterator, &name, 4);
    CHECK(string_is(&name, "s") && (atomic_load(&name.impl.wtf->hash_and_flags) & LK_IMPL_SYMBOL));
    CHECK(matches("value === 6", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 4)));
    Bun__JSPropertyIterator__deinit(iterator);
    iterator = Bun__JSPropertyIterator__create(ctx, object, &count, true, true, false);
    CHECK(count == 3);
    Bun__JSPropertyIterator__getName(iterator, &name, 0);
    CHECK(string_is(&name, "a"));
    Bun__JSPropertyIterator__deinit(iterator);
}

static void iterates_the_names_of_arrays_without_their_elements(void)
{
    const char *sources[] = {
        "Object.assign([1, 2], { extra: 3, more: 4, [Symbol('s')]: 5 })",
        "Object.assign(new Uint8Array(1 << 20), { extra: 3, more: 4, [Symbol('s')]: 5 })",
        "(function () { return Object.assign(arguments, { extra: 3, more: 4, [Symbol('s')]: 5 }) })(1, 2)",
        "Object.assign([1, , 3], { extra: 3, more: 4, [Symbol('s')]: 5, 4294967294: 0 })",
    };
    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue object = js(sources[i]);
        size_t count = 0;
        BunString name = { 0 };
        PropertyIterator *iterator = Bun__JSPropertyIterator__create(ctx, object, &count, true, true, true);
        CHECK(count == 3);
        Bun__JSPropertyIterator__getName(iterator, &name, 0);
        CHECK(string_is(&name, "extra"));
        Bun__JSPropertyIterator__getName(iterator, &name, 1);
        CHECK(string_is(&name, "more"));
        Bun__JSPropertyIterator__getName(iterator, &name, 2);
        CHECK(string_is(&name, "s"));
        Bun__JSPropertyIterator__deinit(iterator);
        lk_scope_close(runtime, mark);
    }
}

static void iterates_nothing(void)
{
    size_t count = 99;
    CHECK(Bun__JSPropertyIterator__create(ctx, js("({})"), &count, true, false, false) == NULL);
    CHECK(count == 0 && !JS_HasException(ctx));
    count = 99;
    CHECK(Bun__JSPropertyIterator__create(ctx, js("new Proxy({}, { ownKeys() { throw new RangeError('no') } })"),
              &count, true, false, false)
        == NULL);
    CHECK(count == 0 && threw("RangeError"));
}

static void iterates_the_prototype_chain(void)
{
    LkValue object = js("globalThis.object = Object.create(Object.create({ far: 1, both: 'far' }, { near: { get() { return this.own }, enumerable: true } }));"
                        "object.own = 5; object.both = 'own'; object");
    size_t count = 0;
    PropertyIterator *iterator = Bun__JSPropertyIterator__create(ctx, object, &count, false, false, false);
    CHECK(count == 4);
    BunString name = { 0 };
    CHECK(matches("value === 'own'", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 1)));
    CHECK(string_is(&name, "both"));
    CHECK(matches("value === 5", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 2)));
    CHECK(string_is(&name, "near"));
    CHECK(matches("value === 1", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 3)));
    CHECK(string_is(&name, "far"));
    Bun__JSPropertyIterator__deinit(iterator);
    object = js("globalThis.loop = new Proxy({}, { getPrototypeOf() { return loop } }); loop");
    CHECK(Bun__JSPropertyIterator__create(ctx, object, &count, false, false, false) == NULL);
    CHECK(threw("RangeError"));
}

static void iterates_without_running_code(void)
{
    LkValue object = js("globalThis.ran = 0; Object.setPrototypeOf({ data: 1, get accessor() { ran++; return 2 } }, { inherited: 3 })");
    size_t count = 0;
    PropertyIterator *iterator = Bun__JSPropertyIterator__create(ctx, object, &count, false, false, false);
    CHECK(count == 3);
    BunString name = { 0 };
    CHECK(matches("value === 1", Bun__JSPropertyIterator__getNameAndValueNonObservable(iterator, ctx, object, &name, 0)));
    CHECK(string_is(&name, "data"));
    CHECK(Bun__JSPropertyIterator__getNameAndValueNonObservable(iterator, ctx, object, &name, 1) == LK_EMPTY);
    CHECK(matches("value === 3", Bun__JSPropertyIterator__getNameAndValueNonObservable(iterator, ctx, object, &name, 2)));
    CHECK(holds("ran === 0"));
    CHECK(matches("value === 2", Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 1)));
    CHECK(holds("ran === 1"));
    LkValue proxy = js("new Proxy({ data: 1 }, { get() { ran = 'trap' } })");
    CHECK(Bun__JSPropertyIterator__getNameAndValueNonObservable(iterator, ctx, proxy, &name, 0) == LK_EMPTY);
    CHECK(holds("ran === 1"));
    Bun__JSPropertyIterator__deinit(iterator);
}

static void iterates_a_throwing_getter(void)
{
    LkValue object = js("({ get bad() { throw new EvalError('bad') } })");
    size_t count = 0;
    PropertyIterator *iterator = Bun__JSPropertyIterator__create(ctx, object, &count, true, false, false);
    BunString name = { 0 };
    CHECK(Bun__JSPropertyIterator__getNameAndValue(iterator, ctx, object, &name, 0) == LK_EMPTY);
    CHECK(threw("EvalError"));
    Bun__JSPropertyIterator__deinit(iterator);
}

static void lists_names(void)
{
    LkValue object = js("globalThis.sym = Symbol('mine'); globalThis.object = { b: 1, 3: 2, [sym]: 3 };"
                        "Object.defineProperty(object, 'hidden', { value: 4, enumerable: false }); object");
    PropertyNames *names = JSC__JSObject__ownKeys(object, ctx);
    PropertySlice slice = JSC__PropertyNameArray__names(names);
    LkStringImpl *const *all = slice.ptr;
    CHECK(slice.len == 4 && name_is(all[0], "3") && name_is(all[1], "b") && name_is(all[2], "hidden") && name_is(all[3], "mine"));
    CHECK(JSC__PropertyNameArray__identifiers(names).ptr == slice.ptr);
    PropertyNames *again = JSC__JSObject__ownKeys(object, ctx);
    LkStringImpl *const *same = JSC__PropertyNameArray__names(again).ptr;
    CHECK(same[1] == all[1] && same[3] == all[3]);
    CHECK(matches("value === 3", JSC__JSObject__getIfOwnEnumerable(object, ctx, &all[3])));
    CHECK(JSC__JSObject__isOwnEnumerable(object, ctx, &all[1]));
    CHECK(!JSC__JSObject__isOwnEnumerable(object, ctx, &all[2]));
    CHECK(JSC__JSObject__getIfOwnEnumerable(object, ctx, &all[2]) == LK_EMPTY);
    JSC__PropertyNameArray__deref(again);
    JSC__PropertyNameArray__deref(names);
    names = JSC__JSObject__ownEnumerableNames(object, ctx, false);
    CHECK(JSC__PropertyNameArray__names(names).len == 2);
    JSC__PropertyNameArray__deref(names);
    LkValue array = js("Object.assign([1, 2], { extra: 3 })");
    names = JSC__JSObject__ownEnumerableNames(array, ctx, true);
    all = JSC__PropertyNameArray__names(names).ptr;
    CHECK(JSC__PropertyNameArray__names(names).len == 1 && name_is(all[0], "extra"));
    JSC__PropertyNameArray__deref(names);
    names = JSC__JSObject__ownEnumerableNames(array, ctx, false);
    CHECK(JSC__PropertyNameArray__names(names).len == 3);
    JSC__PropertyNameArray__deref(names);
    names = JSC__JSObject__ownEnumerableNames(js("({})"), ctx, false);
    CHECK(JSC__PropertyNameArray__names(names).len == 0 && JSC__PropertyNameArray__names(names).ptr != NULL);
    JSC__PropertyNameArray__deref(names);
    CHECK(JSC__JSObject__ownKeys(js("new Proxy({}, { ownKeys() { throw new RangeError('no') } })"), ctx) == NULL);
    CHECK(threw("RangeError"));
    CHECK(JSC__JSObject__ownEnumerableNames(js("new Proxy({}, { ownKeys() { throw new RangeError('no') } })"), ctx, false) == NULL);
    CHECK(threw("RangeError"));
}

static void lists_enumerable_keys_of_both_kinds_and_reads_them(void)
{
    LkValue object = js("globalThis.sym = Symbol('mine'); globalThis.ran = 0;"
                        "globalThis.object = Object.create({ inherited: 'far' });"
                        "Object.assign(object, { b: 1, 3: 2, '\\u011f': 'wide', [sym]: 4 });"
                        "Object.defineProperty(object, 'got', { get() { ran++; return 'got' }, enumerable: true });"
                        "Object.defineProperty(object, 'hidden', { value: 5 }); object");
    PropertyNames *names = JSC__JSObject__ownEnumerableKeys(object, ctx, false);
    PropertySlice slice = JSC__PropertyNameArray__identifiers(names);
    LkStringImpl *const *all = slice.ptr;
    CHECK(slice.len == 5 && name_is(all[0], "3") && name_is(all[1], "b") && name_is(all[3], "got") && name_is(all[4], "mine"));
    CHECK(holds("ran === 0"));
    CHECK(matches("value === 2", JSC__JSObject__getByIdentifier(object, ctx, &all[0])));
    CHECK(matches("value === 'wide'", JSC__JSObject__getByIdentifier(object, ctx, &all[2])));
    CHECK(matches("value === 'got'", JSC__JSObject__getByIdentifier(object, ctx, &all[3])));
    CHECK(matches("value === 4", JSC__JSObject__getByIdentifier(object, ctx, &all[4])));
    CHECK(holds("ran === 1"));
    JSC__PropertyNameArray__deref(names);
    LkStringImpl *inherited = identifier("inherited"), *absent = identifier("absent");
    CHECK(matches("value === 'far'", JSC__JSObject__getByIdentifier(object, ctx, &inherited)));
    CHECK(JSC__JSObject__getByIdentifier(object, ctx, &absent) == LK_UNDEFINED);
    CHECK(JSC__JSObject__getByIdentifier(js("({ get absent() { throw new RangeError } })"), ctx, &absent) == LK_EMPTY);
    CHECK(threw("RangeError"));
    lk_impl_deref(inherited);
    lk_impl_deref(absent);
    names = JSC__JSObject__ownEnumerableKeys(object, ctx, true);
    all = JSC__PropertyNameArray__names(names).ptr;
    CHECK(JSC__PropertyNameArray__names(names).len == 4 && name_is(all[0], "b"));
    JSC__PropertyNameArray__deref(names);
    LkValue array = js("Object.assign([1, 2], { extra: 3, [Symbol('tail')]: 4 })");
    names = JSC__JSObject__ownEnumerableKeys(array, ctx, true);
    all = JSC__PropertyNameArray__names(names).ptr;
    CHECK(JSC__PropertyNameArray__names(names).len == 2 && name_is(all[0], "extra") && name_is(all[1], "tail"));
    JSC__PropertyNameArray__deref(names);
    names = JSC__JSObject__ownEnumerableKeys(array, ctx, false);
    CHECK(JSC__PropertyNameArray__names(names).len == 4);
    JSC__PropertyNameArray__deref(names);
    CHECK(JSC__JSObject__ownEnumerableKeys(js("new Proxy({}, { ownKeys() { throw new RangeError('no') } })"), ctx, false) == NULL);
    CHECK(threw("RangeError"));
}

static void forgets_names_that_nobody_holds(void)
{
    LkStringImpl *kept = identifier("name0");
    PropertyCache *cache = property_cache(rt);
    cache->limit = 64;
    size_t before = test_atom_count;
    for (int round = 0; round < 4; round++) {
        size_t mark = lk_scope_open(runtime);
        char source[160];
        snprintf(source, sizeof(source),
            "globalThis.many = {}; for (let i = 0; i < 100; i++) many['name' + (%d * 100 + i)] = i; many", round);
        PropertyNames *names = JSC__JSObject__ownKeys(js(source), ctx);
        JSC__PropertyNameArray__deref(names);
        cache->limit = 64;
        lk_scope_close(runtime, mark);
    }
    PropertyNames *names = JSC__JSObject__ownKeys(js("({ name0: 1, [Symbol.for('held')]: 2 })"), ctx);
    LkStringImpl *const *all = JSC__PropertyNameArray__names(names).ptr;
    CHECK(all[0] == kept);
    cache->limit = 1;
    PropertyNames *again = JSC__JSObject__ownKeys(js("({})"), ctx);
    CHECK(matches("value === 2", JSC__JSObject__getIfOwnEnumerable(js("({ [Symbol.for('held')]: 2 })"), ctx, &all[1])));
    JSC__PropertyNameArray__deref(again);
    JSC__PropertyNameArray__deref(names);
    CHECK(cache->count < 4);
    CHECK(test_atom_count <= before + 1);
    lk_impl_deref(kept);
    cache->limit = PROPERTY_CACHE_START;
    js("many = undefined");
}

static void reads_a_long_name_once(void)
{
    LkValue object = js("({ ['n'.repeat(5000)]: 7, short: 1 })");
    PropertyNames *names = JSC__JSObject__ownKeys(object, ctx);
    LkStringImpl *const *all = JSC__PropertyNameArray__names(names).ptr;
    PropertyCache *cache = property_cache(rt);
    for (int round = 0; round < 2; round++)
        CHECK(matches("value === 7", JSC__JSObject__getOwnPropertyByImpl(object, ctx, all[0])));
    size_t kept = 0;
    for (int i = 0; i < PROPERTY_IMPL_CACHE; i++)
        kept += cache->impl_atoms[i].atom && cache->impl_atoms[i].impl == all[0];
    CHECK(kept == 1);
    CHECK(matches("value === 1", JSC__JSObject__getOwnPropertyByImpl(object, ctx, all[1])));
    for (int i = 0; i < PROPERTY_IMPL_CACHE; i++)
        CHECK(!cache->impl_atoms[i].atom || cache->impl_atoms[i].impl != all[1]);
    JSC__PropertyNameArray__deref(names);
}

static void reads_properties(void)
{
    LkValue object = js("globalThis.reads = 0; globalThis.object = Object.create({ method: 'inherited', far: 'far' });"
                        "object.own = 'own'; object['\\u015fey'] = 'wide'; object[7] = 'seven';"
                        "Object.defineProperty(object, 'got', { get() { reads++; return this === object }, configurable: true }); object");
    EncodedSlice own = latin1("own"), far = latin1("far"), got = latin1("got"), no = latin1("no"), seven = latin1("7"),
                 sey = utf16(wide, 3), sey8 = utf8("\xc5\x9f" "ey");
    CHECK(matches("value === 'own'", JSC__JSObject__getProperty(object, ctx, &own)));
    CHECK(matches("value === 'far'", JSC__JSObject__getProperty(object, ctx, &far)));
    CHECK(matches("value === 'wide'", JSC__JSObject__getProperty(object, ctx, &sey)));
    CHECK(matches("value === 'wide'", JSC__JSObject__getProperty(object, ctx, &sey8)));
    CHECK(matches("value === 'seven'", JSC__JSObject__getProperty(object, ctx, &seven)));
    CHECK(JSC__JSObject__getProperty(object, ctx, &no) == LK_UNDEFINED);
    CHECK(matches("value === true && reads === 1", JSC__JSObject__getPropertyIfExists(object, ctx, &got)));
    CHECK(matches("value === 'far'", JSC__JSObject__getPropertyIfExists(object, ctx, &far)));
    CHECK(JSC__JSObject__getPropertyIfExists(object, ctx, &no) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(matches("value === 'own'", JSC__JSObject__getOwnProperty(object, ctx, &own)));
    CHECK(matches("value === true && reads === 2", JSC__JSObject__getOwnProperty(object, ctx, &got)));
    CHECK(JSC__JSObject__getOwnProperty(object, ctx, &far) == LK_EMPTY && !JS_HasException(ctx));
    LkStringImpl *name = identifier("own"), *missing = identifier("no"), *inherited = identifier("far");
    CHECK(matches("value === 'own'", JSC__JSObject__getPropertyByImpl(object, ctx, name)));
    CHECK(matches("value === 'own'", JSC__JSObject__getOwnPropertyByImpl(object, ctx, name)));
    CHECK(JSC__JSObject__getPropertyByImpl(object, ctx, missing) == LK_UNDEFINED);
    CHECK(JSC__JSObject__getOwnPropertyByImpl(object, ctx, inherited) == LK_EMPTY);
    lk_impl_deref(name);
    lk_impl_deref(missing);
    lk_impl_deref(inherited);
    CHECK(matches("value === 'far'", JSC__JSObject__getIfExistsNamedBy(object, ctx, text("far"))));
    CHECK(JSC__JSObject__getIfExistsNamedBy(object, ctx, text("no")) == LK_EMPTY);
    LkValue proxy = js("globalThis.traps = []; new Proxy({ own: 1 }, {"
                       " has(t, k) { traps.push('has ' + k); return k in t },"
                       " get(t, k) { traps.push('get ' + k); return t[k] } })");
    CHECK(matches("value === 1 && traps.join() === 'has own,get own'", JSC__JSObject__getPropertyIfExists(proxy, ctx, &own)));
    js("traps.length = 0");
    CHECK(matches("value === 1 && traps.join() === 'get own'", JSC__JSObject__getOwnProperty(proxy, ctx, &own)));
    LkValue bad = js("({ get own() { throw new EvalError('bad') } })");
    CHECK(JSC__JSObject__getProperty(bad, ctx, &own) == LK_EMPTY);
    CHECK(threw("EvalError"));
    CHECK(JSC__JSObject__getPropertyIfExists(bad, ctx, &own) == LK_EMPTY);
    CHECK(threw("EvalError"));
    CHECK(JSC__JSObject__getOwnProperty(bad, ctx, &own) == LK_EMPTY);
    CHECK(threw("EvalError"));
}

static void reads_builtin_names(void)
{
    LkValue object = js("globalThis.object = Object.create({ method: 'GET' });"
                        "object.headers = 'h'; object[Symbol.iterator] = 'i'; object[Symbol.for('nodejs.util.inspect.custom')] = 'c';"
                        "object.default = 'd'; object");
    CHECK(matches("value === 'GET'", JSC__JSObject__getByBuiltinName(object, ctx, builtin_method)));
    CHECK(matches("value === 'i'", JSC__JSObject__getByBuiltinName(object, ctx, PROPERTY_ITERATOR)));
    CHECK(matches("value === 'c'", JSC__JSObject__getByBuiltinName(object, ctx, PROPERTY_INSPECT_CUSTOM)));
    CHECK(matches("value === 'd'", JSC__JSObject__getByBuiltinName(object, ctx, PROPERTY_DEFAULT)));
    CHECK(JSC__JSObject__getByBuiltinName(object, ctx, PROPERTY_STATUS) == LK_UNDEFINED);
    CHECK(matches("value === 'GET'", JSC__JSObject__getIfExistsByBuiltinName(object, ctx, builtin_method)));
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(object, ctx, PROPERTY_STATUS) == LK_EMPTY);
    CHECK(matches("value === 'h'", JSC__JSObject__getOwnDataByBuiltinName(object, ctx, PROPERTY_HEADERS)));
    CHECK(JSC__JSObject__getOwnDataByBuiltinName(object, ctx, builtin_method) == LK_EMPTY);
    CHECK(JSC__JSObject__getOwnDataByBuiltinName(js("({ get method() { return 1 } })"), ctx, builtin_method) == LK_EMPTY);
    CHECK(JSC__JSObject__getOwnDataByBuiltinName(js("new Proxy({}, { getOwnPropertyDescriptor() { throw new EvalError('no') } })"), ctx, builtin_method) == LK_EMPTY);
    CHECK(threw("EvalError"));
    for (uint8_t name = 0; name < PROPERTY_BUILTIN_COUNT; name++)
        CHECK(property_builtin_atom(ctx, name) != JS_ATOM_NULL);
    static const uint8_t private_names[] = { PROPERTY_INTERNAL, PROPERTY_SHARED_FD, PROPERTY_DEFAULT_TIMEOUT, PROPERTY_FD_IS_WRITE_ONLY, PROPERTY_DETAIL, PROPERTY_DECODE };
    static const LkPrivateName shared[] = { LK_PRIVATE_internal, LK_PRIVATE_sharedFd, LK_PRIVATE_defaultTimeout, LK_PRIVATE_fdIsWriteOnly, LK_PRIVATE_detail, LK_PRIVATE_decode };
    for (size_t i = 0; i < sizeof(private_names); i++) {
        size_t mark = lk_scope_open(runtime);
        JSValue target = JS_NewObject(ctx);
        JSAtom atom = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(rt, shared[i])));
        JS_DefinePropertyValue(ctx, target, atom, JS_NewInt32(ctx, (int)i), JS_PROP_C_W_E);
        JS_FreeAtom(ctx, atom);
        LkValue set_by_a_builtin = lk_own(ctx, target);
        CHECK(JSC__JSValue__fastGet(set_by_a_builtin, ctx, private_names[i]) == number((int)i));
        lk_scope_close(runtime, mark);
    }
}

static void reads_unless_the_object_prototype_was_polluted(void)
{
    js("Object.prototype.polluted = 'yes'; Object.prototype.method = 'yes'; 0");
    LkValue object = js("globalThis.object = Object.create({ inherited: 'in', method: 'POST' }); object.own = 'own';"
                        "Object.defineProperty(object, 'got', { get() { return this === object } }); object.nothing = undefined; object");
    EncodedSlice own = latin1("own"), inherited = latin1("inherited"), polluted = latin1("polluted"), got = latin1("got");
    CHECK(matches("value === 'own'", JSC__JSObject__getOption(object, ctx, &own)));
    CHECK(matches("value === 'in'", JSC__JSObject__getOption(object, ctx, &inherited)));
    CHECK(matches("value === true", JSC__JSObject__getOption(object, ctx, &got)));
    CHECK(JSC__JSObject__getOption(object, ctx, &polluted) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(matches("value === 'yes'", JSC__JSObject__getOption(js("Object.prototype"), ctx, &polluted)));
    CHECK(matches("value === 'own'", JSC__JSValue__getIfPropertyExistsImpl(object, ctx, (const unsigned char *)"own", 3)));
    CHECK(JSC__JSValue__getIfPropertyExistsImpl(object, ctx, (const unsigned char *)"polluted", 8) == PROPERTY_ABSENT);
    CHECK(JSC__JSValue__getIfPropertyExistsImpl(object, ctx, (const unsigned char *)"nothing", 7) == LK_UNDEFINED);
    CHECK(JSC__JSValue__getIfPropertyExistsImpl(number(1), ctx, (const unsigned char *)"own", 3) == PROPERTY_ABSENT);
    CHECK(JSC__JSValue__getIfPropertyExistsImpl(text("own"), ctx, (const unsigned char *)"length", 6) == PROPERTY_ABSENT);
    CHECK(matches("value === 'latin'", JSC__JSValue__getIfPropertyExistsImpl(js("({ '\\xe9': 'latin' })"), ctx, (const unsigned char *)"\xe9", 1)));
    CHECK(matches("value === 'POST'", JSC__JSValue__fastGet(object, ctx, builtin_method)));
    CHECK(JSC__JSValue__fastGet(js("({})"), ctx, builtin_method) == PROPERTY_ABSENT);
    CHECK(JSC__JSValue__fastGet(number(1), ctx, builtin_method) == PROPERTY_ABSENT);
    LkValue proxy = js("new Proxy({}, { get(t, k) { return 'trapped ' + k } })");
    CHECK(matches("value === 'trapped own'", JSC__JSObject__getOption(proxy, ctx, &own)));
    CHECK(JSC__JSValue__fastGet(js("({ get method() { throw new EvalError('bad') } })"), ctx, builtin_method) == LK_EMPTY);
    CHECK(threw("EvalError"));
    js("delete Object.prototype.polluted; delete Object.prototype.method; 0");
}

/// Bun asks for one option after the other, and what a script does at one of them holds for the next.
static void reads_options_that_scripts_change(void)
{
    EncodedSlice first = latin1("first"), second = latin1("second"), third = latin1("third"), own = latin1("own");
    LkValue deletes = js("({ get first() { delete this.second; return 1 }, second: 2 })");
    CHECK(matches("value === 2", JSC__JSObject__getOption(deletes, ctx, &second)));
    CHECK(matches("value === 1", JSC__JSObject__getOption(deletes, ctx, &first)));
    CHECK(JSC__JSObject__getOption(deletes, ctx, &second) == LK_EMPTY && !JS_HasException(ctx));
    LkValue grows = js("({ get first() { for (let i = 0; i < 40; i++) this['k' + i] = i; this.second = 'new';"
                       " Object.setPrototypeOf(this, { third: 'far' }); return 1 }, second: 2 })");
    CHECK(JSC__JSObject__getOption(grows, ctx, &third) == LK_EMPTY);
    CHECK(matches("value === 1", JSC__JSObject__getOption(grows, ctx, &first)));
    CHECK(matches("value === 'new'", JSC__JSObject__getOption(grows, ctx, &second)));
    CHECK(matches("value === 'far'", JSC__JSObject__getOption(grows, ctx, &third)));
    LkValue hides = js("({ __proto__: { method: 'far' }, method: undefined })");
    CHECK(JSC__JSValue__fastGet(hides, ctx, builtin_method) == LK_UNDEFINED);
    LkValue deep = js("({ __proto__: { __proto__: { __proto__: { __proto__: null, own: 'deep' } } } })");
    CHECK(matches("value === 'deep'", JSC__JSObject__getOption(deep, ctx, &own)));
    CHECK(JSC__JSObject__getOption(deep, ctx, &first) == LK_EMPTY && !JS_HasException(ctx));
    LkValue above_a_proxy = js("globalThis.traps = []; ({ first: 'plain', __proto__: new Proxy({}, { get(t, k, r) { traps.push(k); return r.first + ' ' + k } }) })");
    CHECK(matches("value === 'plain'", JSC__JSObject__getOption(above_a_proxy, ctx, &first)));
    CHECK(holds("traps.length === 0"));
    CHECK(matches("value === 'plain own'", JSC__JSObject__getOption(above_a_proxy, ctx, &own)));
    CHECK(holds("traps.join() === 'own'"));
    LkValue list = js("Object.assign(['zero'], { own: 'named' })");
    EncodedSlice zero = latin1("0"), length = latin1("length");
    CHECK(matches("value === 'named'", JSC__JSObject__getOption(list, ctx, &own)));
    CHECK(matches("value === 'zero'", JSC__JSObject__getOption(list, ctx, &zero)));
    CHECK(matches("value === 1", JSC__JSObject__getOption(list, ctx, &length)));
    CHECK(matches("value === 'number'", JSC__JSObject__getOption(js("({ 0: 'number' })"), ctx, &zero)));
    EncodedSlice prototype = latin1("prototype");
    CHECK(matches("value.constructor.prototype === value", JSC__JSObject__getOption(js("(function made_at_the_first_read() {})"), ctx, &prototype)));
    LkValue getter_of_a_prototype = js("({ __proto__: { get method() { return this.verb } }, verb: 'PUT' })");
    CHECK(matches("value === 'PUT'", JSC__JSValue__fastGet(getter_of_a_prototype, ctx, builtin_method)));
    js("delete globalThis.traps; 0");
}

static void reads_without_getters(void)
{
    LkValue object = js("globalThis.ran = 0; globalThis.object = Object.create({ far: 1 }); object.data = 'd'; object[3] = 'three';"
                        "Object.defineProperty(object, 'got', { get() { ran++ } }); object");
    LkStringImpl *data = identifier("data"), *got = identifier("got"), *far = identifier("far"), *three = identifier("3");
    CHECK(matches("value === 'd'", JSC__JSObject__getDirectByIdentifier(object, ctx, &data)));
    CHECK(JSC__JSObject__getDirectByIdentifier(object, ctx, &got) == LK_UNDEFINED);
    CHECK(JSC__JSObject__getDirectByIdentifier(object, ctx, &far) == LK_EMPTY);
    CHECK(JSC__JSObject__getDirectByIdentifier(object, ctx, &three) == LK_EMPTY);
    CHECK(matches("value === 'd'", JSC__JSObject__getFromFresh(object, ctx, &data)));
    CHECK(matches("value === 'three'", JSC__JSObject__getFromFresh(object, ctx, &three)));
    CHECK(JSC__JSObject__getFromFresh(object, ctx, &got) == LK_EMPTY);
    CHECK(JSC__JSObject__getFromFresh(object, ctx, &far) == LK_EMPTY);
    CHECK(matches("value === 'd'", JSC__JSObject__getFromFresh(js("['a', 'b', 'c', 'd']"), ctx, &three)));
    CHECK(matches("value === 'd'", JSC__JSObject__getDirectData(object, ctx, text("data"))));
    CHECK(JSC__JSObject__getDirectData(object, ctx, text("got")) == LK_EMPTY);
    CHECK(JSC__JSObject__getDirectData(object, ctx, text("far")) == LK_EMPTY);
    CHECK(JSC__JSObject__getDirectData(object, ctx, text("3")) == LK_EMPTY);
    CHECK(JSC__JSObject__getDirectData(js("[1]"), ctx, text("length")) == LK_EMPTY);
    CHECK(holds("ran === 0"));
    lk_impl_deref(data);
    lk_impl_deref(got);
    lk_impl_deref(far);
    lk_impl_deref(three);
    LkStringImpl *method = identifier("toString");
    CHECK(matches("value === Object.prototype.toString", JSC__JSObject__getDirectByIdentifier(js("Object.prototype"), ctx, &method)));
    lk_impl_deref(method);
}

static void reads_own_properties(void)
{
    BunString own = bun("own"), far = bun("far"), length = bun("length"), one = bun("1"), got = bun("got");
    LkValue object = js("globalThis.object = Object.create({ far: 1 }); object.own = 2;"
                        "Object.defineProperty(object, 'got', { get() { return this === object } }); object");
    CHECK(matches("value === 2", JSC__JSValue__getOwn(object, ctx, &own)));
    CHECK(matches("value === true", JSC__JSValue__getOwn(object, ctx, &got)));
    CHECK(JSC__JSValue__getOwn(object, ctx, &far) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(matches("value === 3", JSC__JSValue__getOwn(text("abc"), ctx, &length)));
    CHECK(matches("value === 'b'", JSC__JSValue__getOwn(text("abc"), ctx, &one)));
    CHECK(JSC__JSValue__getOwn(text("a"), ctx, &one) == LK_EMPTY);
    CHECK(JSC__JSValue__getOwn(number(1), ctx, &own) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(matches("value === Number", JSC__JSValue__getOwn(number(1), ctx, &(BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = latin1("constructor") })));
    CHECK(JSC__JSValue__getOwn(LK_UNDEFINED, ctx, &own) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(matches("value === Array.prototype.constructor", JSC__JSObject__ownConstructor(js("Array.prototype"), ctx)));
    CHECK(JSC__JSObject__ownConstructor(object, ctx) == LK_EMPTY);
    LkValue proxy = js("globalThis.traps = []; new Proxy({ constructor: 9 }, {"
                       " getOwnPropertyDescriptor(t, k) { traps.push(k); return Reflect.getOwnPropertyDescriptor(t, k) },"
                       " get() { traps.push('get') } })");
    CHECK(matches("value === 9 && traps.join() === 'constructor'", JSC__JSObject__ownConstructor(proxy, ctx)));
    CHECK(JSC__JSValue__hasOwnPropertyValue(object, ctx, text("own")));
    CHECK(!JSC__JSValue__hasOwnPropertyValue(object, ctx, text("far")));
    CHECK(JSC__JSValue__hasOwnPropertyValue(js("[1, 2]"), ctx, number(1)));
    LkValue keyed = js("globalThis.sym = Symbol(); ({ [sym]: 1 })");
    CHECK(JSC__JSValue__hasOwnPropertyValue(keyed, ctx, js("sym")));
    CHECK(!JSC__JSValue__hasOwnPropertyValue(object, ctx, js("({ toString() { throw new EvalError('key') } })")));
    CHECK(threw("EvalError"));
}

static void asks_for_the_prototype_and_the_iterator(void)
{
    CHECK(matches("value === Object.prototype", JSC__JSGlobalObject__objectPrototype(ctx)));
    CHECK(matches("value === Array.prototype", JSC__JSObject__prototype(js("[]"), ctx)));
    CHECK(JSC__JSObject__prototype(js("Object.create(null)"), ctx) == LK_NULL);
    CHECK(JSC__JSObject__prototype(js("new Proxy({}, { getPrototypeOf() { throw new EvalError('no') } })"), ctx) == LK_EMPTY);
    CHECK(threw("EvalError"));
    CHECK(matches("value === Array.prototype[Symbol.iterator]", JSC__JSObject__iteratorMethod(js("[]"), ctx)));
    CHECK(JSC__JSObject__iteratorMethod(js("({})"), ctx) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(JSC__JSObject__iteratorMethod(js("({ [Symbol.iterator]: null })"), ctx) == LK_EMPTY && !JS_HasException(ctx));
    CHECK(JSC__JSObject__iteratorMethod(js("({ [Symbol.iterator]: 1 })"), ctx) == LK_EMPTY);
    CHECK(matches("value === 'Symbol.iterator property should be callable'", lk_own(ctx, JS_GetPropertyStr(ctx, ctx->rt->current_exception, "message"))));
    CHECK(threw("TypeError"));
}

static void writes_properties(void)
{
    LkValue object = js("globalThis.ran = []; globalThis.object = Object.create({ set own(v) { ran.push(v) } }); object");
    EncodedSlice own = latin1("own"), hidden = latin1("hidden"), seven = latin1("7"), sey = utf16(wide, 3), a = utf16(narrow_as_wide, 1);
    JSC__JSValue__put(object, ctx, &own, number(1));
    CHECK(holds("ran.length === 0 && JSON.stringify(Object.getOwnPropertyDescriptor(object, 'own')) === '{\"value\":1,\"writable\":true,\"enumerable\":true,\"configurable\":true}'"));
    JSC__JSValue__putNonEnumerable(object, ctx, &hidden, number(2));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(object, 'hidden')) === '{\"value\":2,\"writable\":true,\"enumerable\":false,\"configurable\":true}'"));
    JSC__JSValue__put(object, ctx, &sey, text("wide"));
    JSC__JSValue__put(object, ctx, &a, text("a"));
    JSC__JSValue__put(object, ctx, &seven, text("seven"));
    CHECK(holds("object['\\u015fey'] === 'wide' && object.a === 'a' && object[7] === 'seven'"));
    JSC__JSValue__put(object, ctx, &hidden, number(3));
    CHECK(holds("object.hidden === 3 && Object.getOwnPropertyDescriptor(object, 'hidden').enumerable"));
    js("Object.defineProperty(object, 'own', { get() { return 0 }, configurable: true }); 0");
    JSC__JSValue__put(object, ctx, &own, number(4));
    CHECK(holds("object.own === 4 && ran.length === 0"));
    js("Object.defineProperty(object, 'own', { writable: false, configurable: false }); 0");
    JSC__JSValue__put(object, ctx, &own, number(5));
    CHECK(holds("object.own === 5 && Object.getOwnPropertyDescriptor(object, 'own').configurable"));
    LkValue frozen = js("globalThis.sealed = Object.freeze({ own: 1 }); sealed");
    JSC__JSValue__put(frozen, ctx, &own, number(2));
    JSC__JSValue__put(frozen, ctx, &hidden, number(3));
    JSC__JSObject__putDirectByBuiltinName(frozen, ctx, PROPERTY_INTERNAL, number(4), false);
    CHECK(holds("sealed.own === 2 && sealed.hidden === 3 && !Object.isExtensible(sealed)"));
    CHECK(JSC__JSValue__fastGet(frozen, ctx, PROPERTY_INTERNAL) == number(4));
    BunString key = bun("bun"), index = bun("9");
    JSC__JSValue__putMayBeIndex(object, ctx, &key, number(6));
    JSC__JSValue__putMayBeIndex(object, ctx, &index, number(9));
    CHECK(holds("object.bun === 6 && object[9] === 9"));
    LkValue array = js("globalThis.array = []; array");
    JSC__JSValue__putMayBeIndex(array, ctx, &index, number(1));
    CHECK(holds("array.length === 10 && array[9] === 1"));
    JSC__JSValue__putToPropertyKey(object, ctx, js("globalThis.sym = Symbol()"), number(8));
    JSC__JSValue__putToPropertyKey(object, ctx, number(10), number(10));
    CHECK(holds("object[sym] === 8 && object[10] === 10"));
    JSC__JSValue__putToPropertyKey(object, ctx, js("({ toString() { throw new EvalError('key') } })"), number(1));
    CHECK(threw("EvalError"));
    CHECK(JSC__JSValue__deleteProperty(object, ctx, &own));
    CHECK(holds("!Object.hasOwn(object, 'own')"));
    CHECK(JSC__JSValue__deleteProperty(object, ctx, &own));
    CHECK(!JSC__JSValue__deleteProperty(number(1), ctx, &own));
    CHECK(!JSC__JSValue__deleteProperty(js("Object.freeze({ own: 1 })"), ctx, &own) && !JS_HasException(ctx));
    CHECK(!JSC__JSValue__deleteProperty(js("new Proxy({}, { deleteProperty() { throw new EvalError('no') } })"), ctx, &own));
    CHECK(threw("EvalError"));
}

static void defines_or_throws(void)
{
    LkValue object = js("globalThis.object = {}; object");
    JSC__JSObject__defineOwnByBuiltinName(object, ctx, PROPERTY_ENCODING, text("hex"), false);
    JSC__JSObject__defineOwnByBuiltinName(object, ctx, PROPERTY_DECODE, number(1), false);
    CHECK(holds("const d = Object.getOwnPropertyDescriptor(object, 'encoding'); d.value === 'hex' && d.writable && d.configurable && !d.enumerable"));
    CHECK(holds("Reflect.ownKeys(object).join() === 'encoding'"));
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(object, ctx, PROPERTY_DECODE) == number(1));
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(js("Object.create(object)"), ctx, PROPERTY_DECODE) == number(1));
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(js("({})"), ctx, PROPERTY_DECODE) == LK_EMPTY && !JS_HasException(ctx));
    JSC__JSObject__defineOwnByBuiltinName(object, ctx, PROPERTY_DECODE, number(2), false);
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(object, ctx, PROPERTY_DECODE) == number(2));

    LkValue frozen = js("Object.freeze({ encoding: 1 })");
    JSC__JSObject__defineOwnByBuiltinName(frozen, ctx, PROPERTY_ENCODING, text("hex"), false);
    CHECK(threw("TypeError"));
    JSC__JSObject__defineOwnByBuiltinName(frozen, ctx, PROPERTY_DECODE, number(1), false);
    CHECK(threw("TypeError"));

    LkValue proxy = js("globalThis.heard = []; const hear = name => (...args) => (heard.push(name + ' ' + String(args[1])), Reflect[name](...args));"
                       "new Proxy(object, { get: hear('get'), has: hear('has'), defineProperty: hear('defineProperty'), getPrototypeOf: hear('getPrototypeOf') })");
    JSC__JSObject__defineOwnByBuiltinName(proxy, ctx, PROPERTY_ENCODING, text("utf8"), false);
    CHECK(holds("heard.join() === 'defineProperty encoding' && object.encoding === 'utf8'"));
    JSC__JSObject__defineOwnByBuiltinName(proxy, ctx, PROPERTY_DECODE, number(3), false);
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(proxy, ctx, PROPERTY_DECODE) == LK_EMPTY);
    CHECK(JSC__JSObject__getIfExistsByBuiltinName(object, ctx, PROPERTY_DECODE) == number(2));
    CHECK(holds("heard.length === 1"));
    CHECK(!JS_HasException(ctx));
}

static void writes_to_new_objects(void)
{
    LkValue object = js("globalThis.object = {}; object");
    EncodedSlice name = latin1("name"), two = latin1("2"), sey = utf16(wide, 3);
    CHECK(JSC__JSObject__putDirectMayBeIndex(object, ctx, &name, number(1)));
    CHECK(JSC__JSObject__putDirectMayBeIndex(object, ctx, &two, number(2)));
    CHECK(JSC__JSObject__putDirectMayBeIndex(object, ctx, &sey, number(3)));
    LkStringImpl *by = identifier("by"), *index = identifier("4");
    CHECK(JSC__JSObject__putDirectByIdentifier(object, ctx, &by, number(4)));
    CHECK(JSC__JSObject__putDirectByIdentifier(object, ctx, &index, number(5)));
    lk_impl_deref(by);
    lk_impl_deref(index);
    CHECK(JSC__JSObject__putDirectUnderAtom(object, ctx, text("atom"), number(6)));
    CHECK(JSC__JSObject__putDirectNamedBy(object, ctx, js("'ro' + 'pe'.repeat(1)"), number(7)));
    CHECK(JSC__JSObject__putDirectNamedBy(object, ctx, text("5"), number(8)));
    CHECK(holds("JSON.stringify(object) === '{\"2\":2,\"4\":5,\"5\":8,\"name\":1,\"\\u015fey\":3,\"by\":4,\"atom\":6,\"rope\":7}'"));
    JSC__JSObject__putDirectByBuiltinName(object, ctx, builtin_method, number(9), true);
    JSC__JSObject__putDirectByBuiltinName(object, ctx, PROPERTY_STATUS, number(10), false);
    CHECK(holds("object.method === 9 && object.status === 10 && Object.keys(object).includes('method') && !Object.keys(object).includes('status')"));
    JSC__JSObject__putDirectByBuiltinName(object, ctx, PROPERTY_INTERNAL, number(11), true);
    CHECK(holds("Object.getOwnPropertySymbols(object).length === 0 && !('internal' in object)"));
    CHECK(JSC__JSValue__fastGet(object, ctx, PROPERTY_INTERNAL) == number(11));
    JSC__JSObject__putToStringTag(object, ctx, text("Tagged"), false);
    CHECK(holds("String(object) === '[object Tagged]' && !Object.getOwnPropertyDescriptor(object, Symbol.toStringTag).writable"));
    JSC__JSObject__putToStringTag(object, ctx, text("Again"), true);
    CHECK(holds("String(object) === '[object Again]' && Object.getOwnPropertyDescriptor(object, Symbol.toStringTag).writable"));
    LkValue proxy = js("new Proxy({}, { defineProperty() { throw new EvalError('no') } })");
    CHECK(!JSC__JSObject__putDirectMayBeIndex(proxy, ctx, &name, number(1)));
    CHECK(threw("EvalError"));
}

static void replaces_what_a_property_was(void)
{
    EncodedSlice own = latin1("own"), length = latin1("length");
    LkValue fixed = js("globalThis.fixed = Object.defineProperty({}, 'own', { get() { return 'getter' }, set(v) {} }); fixed");
    CHECK(JSC__JSObject__putDirectMayBeIndex(fixed, ctx, &own, number(7)));
    CHECK(holds("fixed.own === 7 && Object.getOwnPropertyDescriptor(fixed, 'own').writable"));
    LkValue list = js("globalThis.list = Object.preventExtensions([1, 2]); list");
    JSC__JSValue__put(list, ctx, &length, js("({ valueOf() { globalThis.asked = true; return 1 } })"));
    CHECK(JSC__JSObject__putDirectMayBeIndex(list, ctx, &length, number(-1)));
    CHECK(holds("typeof asked === 'undefined' && list.join() === '1,2' && !Object.isExtensible(list)"));
}

static void sets_properties_as_code_does(void)
{
    LkValue object = js("globalThis.ran = []; globalThis.object = Object.create({ set own(v) { ran.push(v) } }); object");
    EncodedSlice own = latin1("own"), other = latin1("other"), sey = utf16(wide, 3);
    CHECK(JSC__JSObject__setProperty(object, ctx, &own, number(1)));
    CHECK(JSC__JSObject__setProperty(object, ctx, &other, number(2)));
    CHECK(JSC__JSObject__setProperty(object, ctx, &sey, number(3)));
    CHECK(holds("ran.join() === '1' && !Object.hasOwn(object, 'own') && object.other === 2 && object['\\u015fey'] === 3"));
    LkValue frozen = js("globalThis.frozen = Object.freeze({ other: 0 }); frozen");
    CHECK(JSC__JSObject__setProperty(frozen, ctx, &other, number(1)));
    CHECK(holds("frozen.other === 0"));
    CHECK(!JSC__JSObject__setProperty(js("({ set own(v) { throw new EvalError('no') } })"), ctx, &own, number(1)));
    CHECK(threw("EvalError"));
}

static LkValue test_host(JSContext *context, LkCallFrame *frame)
{
    return frame->this_value;
}

static void puts_native_functions(void)
{
    LkValue prototype = js("globalThis.proto = {}; proto");
    EncodedSlice name = latin1("Made"), getter = latin1("size");
    JSC__JSObject__putConstructor(prototype, ctx, &name, test_host);
    JSC__JSObject__putHiddenGetter(prototype, ctx, &getter, test_host);
    CHECK(holds("proto.constructor.name === 'Made' && proto.constructor.length === 0 && proto.constructor.prototype === proto"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(proto.constructor, 'prototype'), ['writable', 'enumerable', 'configurable']) === '{\"writable\":false,\"enumerable\":false,\"configurable\":false}'"));
    CHECK(holds("!Object.getOwnPropertyDescriptor(proto, 'constructor').enumerable && Object.getOwnPropertyDescriptor(proto, 'constructor').writable"));
    CHECK(holds("try { new proto.constructor(); false } catch (e) { e instanceof TypeError }"));
    CHECK(holds("Object.getOwnPropertyDescriptor(proto, 'size').get.name === 'get size' && Object.getOwnPropertyDescriptor(proto, 'size').set === undefined"));
    CHECK(holds("!Object.getOwnPropertyDescriptor(proto, 'size').enumerable && Object.getOwnPropertyDescriptor(proto, 'size').configurable"));
    CHECK(holds("globalThis.made = Object.create(proto); made.size === made"));
}

static void lists_keys_and_values(void)
{
    LkValue object = js("({ b: 1, a: 2, 1: 3, [Symbol()]: 4 })");
    CHECK(matches("value.join() === '1,b,a'", JSC__JSValue__keys(ctx, object)));
    CHECK(matches("value.join() === '3,1,2'", JSC__JSValue__values(ctx, object)));
    CHECK(matches("value.join() === '0,1'", JSC__JSValue__keys(ctx, text("ab"))));
    CHECK(matches("value.join() === 'a,b'", JSC__JSValue__values(ctx, text("ab"))));
    CHECK(JSC__JSValue__keys(ctx, LK_NULL) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(JSC__JSValue__values(ctx, LK_UNDEFINED) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void copies_enumerable_properties(void)
{
    LkValue object = js("globalThis.object = Object.create({ far: 1 }); object.own = 2; object[3] = 3; object[Symbol.for('s')] = 4;"
                        "Object.defineProperty(object, 'got', { get() { return 5 }, enumerable: true });"
                        "Object.defineProperty(object, 'hidden', { value: 6 }); object");
    CHECK(matches("value !== object && JSON.stringify(value) === '{\"3\":3,\"own\":2,\"got\":5}' && value[Symbol.for('s')] === 4 && Object.getPrototypeOf(value) === Object.prototype",
        JSC__JSObject__copyEnumerableProperties(object, ctx, false)));
    CHECK(matches("value !== object && Object.getPrototypeOf(value) === Object.prototype && Object.hasOwn(value, 'far') && value.far === 1 && value.own === 2",
        JSC__JSObject__copyEnumerableProperties(object, ctx, true)));
    CHECK(JSC__JSObject__copyEnumerableProperties(js("({ get a() { throw new EvalError('no') } })"), ctx, false) == LK_EMPTY);
    CHECK(threw("EvalError"));
}

static void follows_paths(void)
{
    LkValue object = js("globalThis.object = { a: { b: [5, { c: 'deep' }] }, '': { x: 1 }, t: { '': 2 }, '\\u015fey': { u: 3 }, n: null, s: 'text' }; object");
    CHECK(matches("value === 'deep'", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("a.b[1].c"))));
    CHECK(matches("value === 5", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("'a.b' + '[0]'"))));
    CHECK(matches("value === 1", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text(".x"))));
    CHECK(matches("value === 2", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("t."))));
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("..x")) == LK_EMPTY);
    CHECK(matches("value === object['']", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text(""))));
    CHECK(matches("value === 3", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("'\\u015fey.u'"))));
    CHECK(matches("value === 4", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("[]s.length"))));
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("[")) == LK_EMPTY);
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("a.z.c")) == LK_EMPTY);
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, text("n.c")) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    CHECK(matches("value === 'deep'", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("['a', 'b', 1, 'c']"))));
    CHECK(matches("value === object", JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("[]"))));
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("['a', {}]")) == LK_EMPTY);
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, js("['z', 'a']")) == LK_EMPTY);
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(object, ctx, number(1)) == LK_EMPTY);
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(js("({ get a() { throw new EvalError('no') } })"), ctx, text("a.b")) == LK_EMPTY);
    CHECK(threw("EvalError"));
    CHECK(JSC__JSValue__getIfPropertyExistsFromPath(js("({ a: 1 })"), ctx, js("new Proxy(['a'], { get() { throw new EvalError('no') } })")) == LK_EMPTY);
    CHECK(threw("EvalError"));
}

static void measures_length(void)
{
    static const struct {
        const char *source;
        double length;
    } cases[] = {
        { "'abc'", 3 },
        { "'ab' + 'c'.repeat(20000)", 20002 },
        { "[1, 2]", 2 },
        { "new Uint16Array(4)", 4 },
        { "new Map([[1, 2]])", 1 },
        { "new Set([1, 2, 3])", 3 },
        { "globalThis.k = {}; new WeakMap([[k, 1]])", 1 },
        { "new ArrayBuffer(9)", 9 },
        { "new SharedArrayBuffer(8)", 8 },
        { "({ length: '7' })", 7 },
        { "(function (a, b) {})", 2 },
        { "({})", INFINITY },
        { "new DataView(new ArrayBuffer(1))", INFINITY },
        { "Symbol()", INFINITY },
        { "10n ** 30n", INFINITY },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        size_t mark = lk_scope_open(runtime);
        CHECK(JSC__JSValue__getLengthIfPropertyExistsInternal(js(cases[i].source), ctx) == cases[i].length);
        lk_scope_close(runtime, mark);
    }
    CHECK(JSC__JSValue__getLengthIfPropertyExistsInternal(number(5), ctx) == 0);
    CHECK(JSC__JSValue__getLengthIfPropertyExistsInternal(LK_UNDEFINED, ctx) == 0);
    CHECK(JSC__JSValue__getLengthIfPropertyExistsInternal(js("({ get length() { throw new EvalError('no') } })"), ctx) == 0);
    CHECK(threw("EvalError"));
}

static void lists_the_slots_of_plain_objects(void)
{
    LkValue object = js("globalThis.object = { a: 1, b: 'two' }; object");
    CHECK(JSC__JSFinalObject__listing(object) == PROPERTY_LISTING_OF_STRUCTURE);
    CHECK(JSC__JSFinalObject__hasOnlyEnumerableSlots(object));
    CHECK(JSC__JSFinalObject__slotCount(object) == 2 && JSC__JSFinalObject__inlineSize(object) == 2 && JSC__JSFinalObject__outOfLineSize(object) == 0);
    PropertyOwn properties[4];
    CHECK(JSC__JSFinalObject__copyEnumerableSlots(object, ctx, properties) == 2);
    CHECK(name_is(properties[0].name, "a") && name_is(properties[1].name, "b"));
    CHECK(matches("value === 'two'", JSC__JSFinalObject__slot(object, properties[1].slot)));
    CHECK(JSC__JSFinalObject__inlineSlot(object, 0) == number(1));
    CHECK(JSC__JSFinalObject__slot(object, 2) == LK_EMPTY);
    JSC__JSFinalObject__setSlot(object, ctx, 1, number(3));
    JSC__JSFinalObject__setInlineSlot(object, ctx, 0, text("x"));
    CHECK(holds("object.a === 'x' && object.b === 3"));
    LkValue mixed = js("globalThis.sym = Symbol(); globalThis.mixed = { a: 1, get g() { return 2 }, [sym]: 3 };"
                       "Object.defineProperty(mixed, 'h', { value: 4 }); mixed");
    CHECK(JSC__JSFinalObject__listing(mixed) == PROPERTY_LISTING_OF_STRUCTURE);
    CHECK(!JSC__JSFinalObject__hasOnlyEnumerableSlots(mixed));
    CHECK(JSC__JSFinalObject__copyEnumerableSlots(mixed, ctx, properties) == 2);
    CHECK(name_is(properties[0].name, "a") && name_is(properties[1].name, "g"));
    CHECK(JSC__JSFinalObject__slot(mixed, properties[1].slot) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__listing(js("({ 1: 1 })")) == PROPERTY_LISTING_NONE);
    CHECK(JSC__JSFinalObject__listing(js("[]")) == PROPERTY_LISTING_NONE);
    CHECK(JSC__JSFinalObject__listing(js("Math")) == PROPERTY_LISTING_NONE);
    CHECK(!JSC__JSFinalObject__hasOnlyEnumerableSlots(js("new Proxy({}, {})")));
    CHECK(JSC__JSFinalObject__listing(js("const o = { a: 1, b: 2 }; delete o.a; o")) == PROPERTY_LISTING_OF_OBJECT);
}

static void a_structure_stays_as_it_was(void)
{
    LkValue object = js("globalThis.object = { first: 1, second: 2 }; object");
    LkValue structure = JSC__JSFinalObject__structure(object);
    uint32_t id = JSC__JSFinalObject__structureID(object);
    CHECK(JSC__Structure__slotCount(structure) == 2 && JSC__Structure__inlineCapacity(structure) == 2);
    CHECK(JSC__JSFinalObject__structureID(js("({ first: 'a', second: 'b' })")) == id);
    CHECK(JSC__JSFinalObject__structureID(js("({ second: 'b', first: 'a' })")) != id);
    for (int i = 0; i < 100; i++) {
        size_t mark = lk_scope_open(runtime);
        char source[64];
        snprintf(source, sizeof(source), "globalThis.kept%d = { k%d: 1 }", i, i);
        js(source);
        snprintf(source, sizeof(source), "kept%d", i);
        CHECK(JSC__JSFinalObject__structureID(js(source)) != id);
        lk_scope_close(runtime, mark);
    }
    js("object.first = 10");
    CHECK(JSC__JSFinalObject__structureID(object) == id);
    js("object.third = 3");
    CHECK(JSC__JSFinalObject__structureID(object) != id);
    js("delete object.first");
    CHECK(JSC__Structure__slotCount(structure) == 2);
    CHECK(matches("JSON.stringify(Object.keys(value)) === '[\"first\",\"second\"]'", structure));
    object = js("globalThis.lone = { x: 1 }; delete lone.x; lone.y = 1; lone");
    structure = JSC__JSFinalObject__structure(object);
    id = JSC__JSFinalObject__structureID(object);
    js("lone.z = 1; lone.w = 2; lone.v = 3; lone.u = 4; lone.t = 5");
    CHECK(JSC__JSFinalObject__structureID(object) != id);
    collect();
    CHECK(matches("Object.keys(value).join() === 'y'", structure));
    structure = JSC__JSFinalObject__structure(js("Object.create(null, { g: { get() { return 1 }, enumerable: true } })"));
    CHECK(matches("Object.getPrototypeOf(value) === null", structure));
}

static void numbers_structures_without_end(void)
{
    LkValue object = js("({ numbered: 1 })"), other = js("({ numbered: 1, twice: 2 })");
    uint32_t first = JSC__JSFinalObject__structureID(object), second = JSC__JSFinalObject__structureID(other);
    CHECK(first != second && JSC__JSFinalObject__structureID(object) == first);
    PropertyCache *cache = property_cache(rt);
    cache->structure_count = PROPERTY_STRUCTURE_LIMIT;
    uint32_t again = JSC__JSFinalObject__structureID(other);
    CHECK(again != first && again != second && cache->structure_count == 1);
    CHECK(JSC__JSFinalObject__structureID(object) != first);
    CHECK(JSC__JSFinalObject__structureID(object) != again);
}

static void creates_objects_from_shapes(void)
{
    LkValue object = js("globalThis.object = { a: 1, b: 'two' }; object");
    LkValue shape = JSC__JSFinalObject__shape(object);
    CHECK(shape != LK_EMPTY && JSC__Structure__slotCount(shape) == 2);
    CHECK(matches("value.a === undefined && value.b === undefined && Object.keys(value).join() === 'a,b'", JSC__JSFinalObject__createBlank(ctx, shape)));
    CHECK(JSC__JSFinalObject__shape(js("({ get a() { return 1 } })")) == LK_EMPTY);
    LkValue turned_back = js("globalThis.turned = { turned1: 1, turned2: 2 }; Object.defineProperty(turned, 'turned1', { get() { return 0 } });"
                             "Object.defineProperty(turned, 'turned1', { value: 3, writable: true, enumerable: true, configurable: true }); turned");
    CHECK(JSC__JSFinalObject__shape(turned_back) != LK_EMPTY);
    CHECK(matches("value.turned1 === 4 && value.turned2 === 5 && turned.turned1 === 3", js("({ turned1: 4, turned2: 5 })")));
    js("delete globalThis.turned; 0");
    CHECK(JSC__JSFinalObject__shape(js("Object.freeze({ a: 1 })")) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__shape(js("({ 1: 1 })")) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__shape(js("const gone = { a: 1 }; delete gone.a; gone")) == LK_EMPTY);
    CHECK(matches("JSON.stringify(value) === '{}'", JSC__JSFinalObject__createWithRoomFor(ctx, 100)));
    CHECK(!JSC__Structure__makesDictionary(1000000));
    LkValue empty = JSC__Structure__emptyWithRoomFor(ctx, 3);
    CHECK(JSC__Structure__slotCount(empty) == 0);
    js("globalThis.known = [{ alpha: 1 }, { alpha: 1, beta: 2 }, { alpha: 1, beta: 2, '\\u015fey': 3 }]; 0");
    PropertyBytes alpha = { (const uint8_t *)"alpha", 5 }, beta = { (const uint8_t *)"beta", 4 }, never = { (const uint8_t *)"never", 5 };
    PropertyUnits sey = { wide, 3 };
    LkValue one = JSC__Structure__existingTransitionLatin1(empty, ctx, &alpha);
    CHECK(one != LK_EMPTY && JSC__Structure__slotCount(one) == 1);
    LkValue two = JSC__Structure__existingTransitionLatin1(one, ctx, &beta);
    LkValue three = JSC__Structure__existingTransitionUTF16(two, ctx, &sey);
    CHECK(three != LK_EMPTY && JSC__Structure__slotCount(three) == 3);
    CHECK(JSC__Structure__existingTransitionLatin1(empty, ctx, &never) == LK_EMPTY);
    CHECK(JSC__Structure__existingTransitionLatin1(empty, ctx, &(PropertyBytes){ (const uint8_t *)"1", 1 }) == LK_EMPTY);
    LkValue blank = JSC__JSFinalObject__createBlank(ctx, three);
    JSC__JSFinalObject__setInlineSlot(blank, ctx, 2, number(5));
    CHECK(matches("Object.keys(value).join() === 'alpha,beta,\\u015fey' && value['\\u015fey'] === 5", blank));
}

static void deletes_from_a_new_object_without_moving_the_slots(void)
{
    LkValue object = js("globalThis.object = {}; for (let i = 0; i < 24; i++) object['p' + i] = i; object");
    CHECK(JSC__JSFinalObject__inlineSize(object) == 24);
    for (int i = 0; i < 20; i++) {
        char name[8];
        snprintf(name, sizeof(name), "p%d", i);
        EncodedSlice slice = latin1(name);
        CHECK(JSC__JSFinalObject__deleteProperty(object, ctx, &slice));
    }
    CHECK(JSC__JSFinalObject__inlineSize(object) == 24);
    CHECK(JSC__JSFinalObject__inlineSlot(object, 3) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__inlineSlot(object, 23) == number(23));
    JSC__JSFinalObject__setInlineSlot(object, ctx, 22, number(100));
    CHECK(holds("Object.keys(object).join() === 'p20,p21,p22,p23' && object.p22 === 100 && !('p3' in object)"));
    EncodedSlice none = latin1("none"), fixed = latin1("fixed");
    CHECK(JSC__JSFinalObject__deleteProperty(object, ctx, &none));
    js("Object.defineProperty(object, 'fixed', { value: 1 }); 0");
    CHECK(JSC__JSFinalObject__deleteProperty(object, ctx, &fixed));
    CHECK(holds("object.fixed === 1"));
    CHECK(holds("for (let i = 0; i < 30; i++) object['q' + i] = i; for (let i = 0; i < 30; i++) delete object['q' + i]; object.p20 === 20"));
    LkValue array = js("globalThis.array = [1]; array");
    EncodedSlice zero = latin1("0");
    CHECK(JSC__JSFinalObject__deleteProperty(array, ctx, &zero));
    CHECK(holds("!(0 in array)"));
}

static void creates_permanent_shapes_and_dictionaries(void)
{
    LkStringImpl *names[] = { identifier("one"), identifier("two") };
    PropertyImpls list = { names, 2 };
    LkValue prototype = js("globalThis.proto = { kind: 'p' }; proto");
    LkValue shape = JSC__Structure__createWithPermanentProperties(ctx, prototype, &list);
    CHECK(JSC__Structure__slotCount(shape) == 2);
    LkValue object = JSC__JSFinalObject__createBlank(ctx, shape);
    CHECK(matches("Object.getPrototypeOf(value) === proto && Object.keys(value).join() === 'one,two' && !(delete value.one) === true", object));
    EncodedSlice one = latin1("one");
    JSC__JSValue__put(object, ctx, &one, number(1));
    CHECK(matches("value.one === 1", object));
    LkValue dictionary = JSC__Structure__createDictionary(ctx, &list);
    CHECK(matches("Object.keys(value).join() === 'one,two'", JSC__JSFinalObject__createBlank(ctx, dictionary)));
    LkValue values[] = { number(1), text("2") };
    PropertyValues given = { values, 2 };
    CHECK(matches("JSON.stringify(value) === '{\"one\":1,\"two\":\"2\"}'", JSC__JSFinalObject__createDictionary(ctx, &list, &given)));
    lk_impl_deref(names[0]);
    lk_impl_deref(names[1]);
}

/// The most shapes in one place of the table. Whoever takes one out walks along the others.
static int longest_place(void)
{
    int longest = 0;
    for (int i = 0; i < rt->shape_hash_size; i++) {
        int n = 0;
        for (const JSShape *sh = rt->shape_hash[i]; sh; sh = sh->shape_hash_next)
            n++;
        longest = max_int(longest, n);
    }
    return longest;
}

/// Many objects that were changed alike, each for itself, and are handed to the host then, as `structuredClone` does. They share one shape again, and the
/// table has no place where they all stand.
static void many_that_were_changed_alike(void)
{
    enum { MANY = 400 };
    static const char *const changes[] = {
        "Object.defineProperty(o, 'b', { get: () => 1, configurable: true, enumerable: true }); Object.defineProperty(o, 'b', { value: 2, writable: true });",
        "Object.defineProperty(o, 'b', { enumerable: false }); Object.defineProperty(o, 'b', { enumerable: true });",
        "Object.setPrototypeOf(o, null); Object.setPrototypeOf(o, Object.prototype);",
    };
    for (size_t c = 0; c < countof(changes); c++) {
        char code[400];
        snprintf(code, sizeof code, "globalThis.all = Array.from({ length: %d }, (_, i) => { const o = { a: i, b: 2, c: 3 }; %s return o; }); 0", MANY, changes[c]);
        js(code);
        for (int i = 0; i < MANY; i++) {
            snprintf(code, sizeof code, "all[%d]", i);
            LkValue object = js(code), shape = JSC__JSFinalObject__shapeForCopy(object, ctx);
            CHECK(shape != LK_EMPTY && property_object(object)->shape == property_object(shape)->shape);
            snprintf(code, sizeof code, "value !== all[%d] && value.a === %d && value.b === 2 && value.c === 3", i, i);
            CHECK(matches(code, JSC__JSFinalObject__tryCopy(object, ctx, shape)));
        }
        CHECK(property_object(js("all[0]"))->shape == property_object(js("all[399]"))->shape);
        CHECK(longest_place() < 40);
        js("all[1].d = 4; delete all[2].a; Object.freeze(all[3]); all[4].b = 'x'; 0");
        CHECK(matches("value.d === 4 && !('d' in all[0]) && !('a' in all[2]) && all[0].a === 0 && Object.isFrozen(all[3]) && !Object.isFrozen(all[0]) && all[0].b === 2 && all[4].b === 'x'", js("all[1]")));
    }
    js("delete globalThis.all; 0");
}

static void copies_objects(void)
{
    LkValue object = js("globalThis.object = { a: 1, b: { c: 1 } }; object");
    LkValue shape = JSC__JSFinalObject__shapeForCopy(object, ctx);
    CHECK(shape != LK_EMPTY);
    CHECK(matches("value !== object && value.a === 1 && value.b === object.b", JSC__JSFinalObject__tryCopy(object, ctx, shape)));
    CHECK(matches("value.a === 2", JSC__JSFinalObject__tryCopy(js("({ a: 2, b: 0 })"), ctx, shape)));
    CHECK(JSC__JSFinalObject__tryCopy(js("({ a: 2 })"), ctx, shape) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__shapeForCopy(js("Object.create(null)"), ctx) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__shapeForCopy(js("new (class A { constructor() { this.a = 1 } })"), ctx) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__shapeForCopy(js("({ get a() { return 1 } })"), ctx) == LK_EMPTY);
    js("globalThis.A = class A { constructor(v) { this.x = v; this.y = v + 1 } }; 0");
    LkValue first = js("new A(1)");
    LkValue copy = JSC__JSObject__tryCopyEnumerableProperties(first, ctx);
    CHECK(matches("value.x === 1 && value.y === 2 && Object.getPrototypeOf(value) === Object.prototype", copy));
    LkValue plain = JSC__JSFinalObject__shape(copy);
    CHECK(matches("value.x === 5 && value.y === 6 && Object.getPrototypeOf(value) === Object.prototype", JSC__JSFinalObject__tryCopySlots(js("new A(5)"), ctx, plain)));
    CHECK(JSC__JSFinalObject__tryCopySlots(js("({ y: 1, x: 2 })"), ctx, plain) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__tryCopySlots(js("({ x: 1 })"), ctx, plain) == LK_EMPTY);
    CHECK(JSC__JSFinalObject__tryCopySlots(js("({ x: 1, get y() { return 1 } })"), ctx, plain) == LK_EMPTY);
    CHECK(matches("Reflect.ownKeys(value).length === 1 && Reflect.ownKeys(value)[0] === 'a'", JSC__JSObject__tryCopyEnumerableProperties(js("Object.defineProperty({ a: 1, [Symbol()]: 2 }, 'h', { value: 3 })"), ctx)));
    CHECK(JSC__JSObject__tryCopyEnumerableProperties(js("({ get a() { return 1 } })"), ctx) == LK_EMPTY);
    CHECK(JSC__JSObject__tryCopyEnumerableProperties(js("({ 0: 1 })"), ctx) == LK_EMPTY);
    CHECK(JSC__JSObject__tryCopyEnumerableProperties(js("[1]"), ctx) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
}

static void remembers_the_shape_of_request_headers(void)
{
    PropertyBytes names = { (const uint8_t *)"host:accept:", 12 }, others = { (const uint8_t *)"host:", 5 };
    CHECK(JSC__Structure__forRequestHeaders(ctx, &names) == LK_EMPTY);
    LkValue object = js("({ host: 'h', accept: 'a' })");
    JSC__Structure__rememberForRequestHeaders(ctx, &names, object);
    collect();
    LkValue shape = JSC__Structure__forRequestHeaders(ctx, &names);
    CHECK(shape != LK_EMPTY && JSC__Structure__slotCount(shape) == 2);
    CHECK(matches("Object.keys(value).join() === 'host,accept'", JSC__JSFinalObject__createBlank(ctx, shape)));
    CHECK(JSC__Structure__forRequestHeaders(ctx, &others) == LK_EMPTY);
    for (int i = 0; i < 6; i++) {
        size_t mark = lk_scope_open(runtime);
        JSC__Structure__rememberForRequestHeaders(ctx, &others, js("({ host: 'h' })"));
        lk_scope_close(runtime, mark);
    }
    JSC__Structure__rememberForRequestHeaders(ctx, &names, object);
    CHECK(JSC__Structure__forRequestHeaders(ctx, &names) != LK_EMPTY);
    js("Object.prototype.accept = 1");
    CHECK(JSC__Structure__forRequestHeaders(ctx, &names) == LK_EMPTY);
    JSC__Structure__rememberForRequestHeaders(ctx, &others, js("({ host: 'h' })"));
    CHECK(JSC__Structure__forRequestHeaders(ctx, &others) != LK_EMPTY);
    CHECK(JSC__Structure__forRequestHeaders(ctx, &names) == LK_EMPTY);
    js("delete Object.prototype.accept");
    CHECK(JSC__Structure__forRequestHeaders(ctx, &others) == LK_EMPTY);
    JSC__Structure__rememberForRequestHeaders(ctx, &others, js("({ get host() { return 1 } })"));
    CHECK(JSC__Structure__forRequestHeaders(ctx, &others) == LK_EMPTY);
}

static void has_no_compiled_objects(void)
{
    LkValue object = js("({})");
    CHECK(JSC__CompiledObject__copyEnumerableFields(object, ctx, NULL, 0, NULL, false) == -1);
    CHECK(JSC__CompiledObject__stringFields(object, NULL, 0) == -1);
    CHECK(JSC__CompiledObject__tryCopy(object, ctx, false) == LK_EMPTY);
    JSC__CompiledObject__rememberStructureOfCopy(object, ctx, object);
    CHECK(!JS_HasException(ctx));
}

static void lists_names_that_are_no_index(void)
{
    give("nonIndex", lk_own(ctx, lk_new_host_function(ctx, "getOwnNonIndexProperties", 2, jsFunctionGetOwnNonIndexProperties, false)));
    js("globalThis.all = 0; globalThis.onlyEnumerable = 2; globalThis.skipStrings = 8; globalThis.skipSymbols = 16; globalThis.mark = Symbol('mark')");
    js("globalThis.list = Object.assign([1, 2, 3], { a: 1, [mark]: 2 })");
    CHECK(holds("nonIndex(list, onlyEnumerable).length === 2 && nonIndex(list, onlyEnumerable)[0] === 'a' && nonIndex(list, onlyEnumerable)[1] === mark"));
    CHECK(holds("nonIndex(list, all)[0] === 'length' && nonIndex(list, all).length === 3"));
    CHECK(holds("nonIndex(list, onlyEnumerable | skipSymbols).join() === 'a'"));
    CHECK(holds("nonIndex(list, skipStrings).length === 1 && nonIndex(list, skipStrings)[0] === mark"));
    CHECK(holds("nonIndex(list, skipStrings | skipSymbols).length === 0"));
    CHECK(holds("nonIndex(Object.assign(new Uint8Array(4), { b: 1 }), onlyEnumerable).join() === 'b'"));
    CHECK(holds("nonIndex({ 7: 1, c: 1, '08': 1, '-1': 1 }, onlyEnumerable).join() === 'c,08,-1'"));
    CHECK(holds("nonIndex('text', onlyEnumerable).length === 0 && nonIndex('text', all).join() === 'length'"));
    CHECK(holds("nonIndex(new Proxy([5], { ownKeys: () => ['0', 'length', 'd'], getOwnPropertyDescriptor: (t, k) => k === 'length' ? Reflect.getOwnPropertyDescriptor(t, k)"
                " : { value: 1, enumerable: true, configurable: true } }), onlyEnumerable).join() === 'd'"));
    js("nonIndex(null, all)");
    CHECK(threw("TypeError"));
    js("nonIndex(new Proxy({}, { ownKeys() { throw new RangeError('keys') } }), all)");
    CHECK(threw("RangeError"));
    js("nonIndex({}, { valueOf() { throw new RangeError('filter') } })");
    CHECK(threw("RangeError"));
}

int main(void)
{
    atexit(test_no_atom_is_left);
    LkTest tests[] = {
        { "iterates own properties", iterates_own_properties },
        { "iterates the names of arrays without their elements", iterates_the_names_of_arrays_without_their_elements },
        { "iterates nothing", iterates_nothing },
        { "iterates the prototype chain", iterates_the_prototype_chain },
        { "iterates without running code", iterates_without_running_code },
        { "iterates a throwing getter", iterates_a_throwing_getter },
        { "lists names", lists_names },
        { "lists names that are no index", lists_names_that_are_no_index },
        { "lists enumerable keys of both kinds and reads them", lists_enumerable_keys_of_both_kinds_and_reads_them },
    { "forgets names that nobody holds", forgets_names_that_nobody_holds },
    { "many that were changed alike", many_that_were_changed_alike },
        { "reads a long name once", reads_a_long_name_once },
        { "reads properties", reads_properties },
        { "reads builtin names", reads_builtin_names },
        { "reads unless the object prototype was polluted", reads_unless_the_object_prototype_was_polluted },
        { "reads options that scripts change", reads_options_that_scripts_change },
        { "reads without getters", reads_without_getters },
        { "reads own properties", reads_own_properties },
        { "asks for the prototype and the iterator", asks_for_the_prototype_and_the_iterator },
        { "writes properties", writes_properties },
        { "defines or throws", defines_or_throws },
        { "writes to new objects", writes_to_new_objects },
        { "replaces what a property was", replaces_what_a_property_was },
        { "sets properties as code does", sets_properties_as_code_does },
        { "puts native functions", puts_native_functions },
        { "lists keys and values", lists_keys_and_values },
        { "copies enumerable properties", copies_enumerable_properties },
        { "follows paths", follows_paths },
        { "measures length", measures_length },
        { "lists the slots of plain objects", lists_the_slots_of_plain_objects },
        { "a structure stays as it was", a_structure_stays_as_it_was },
        { "numbers structures without end", numbers_structures_without_end },
        { "creates objects from shapes", creates_objects_from_shapes },
        { "deletes from a new object without moving the slots", deletes_from_a_new_object_without_moving_the_slots },
        { "creates permanent shapes and dictionaries", creates_permanent_shapes_and_dictionaries },
        { "copies objects", copies_objects },
        { "remembers the shape of request headers", remembers_the_shape_of_request_headers },
        { "has no compiled objects", has_no_compiled_objects },
        { "reads through an object that stands for a proxy", test_read_through },
    };
    return run_tests(tests, sizeof(tests) / sizeof(tests[0]), (void *)0x1234567890ull);
}
