#include "../bindgen.h"
#include "../realm.h"

#include <math.h>

extern const BindgenClass bindgen_class_ExpectAnything;
extern const BindgenClass bindgen_class_ExpectAny;
extern const BindgenClass bindgen_class_ExpectArrayContaining;
extern const BindgenClass bindgen_class_ExpectCloseTo;
extern const BindgenClass bindgen_class_ExpectObjectContaining;
extern const BindgenClass bindgen_class_ExpectStringContaining;
extern const BindgenClass bindgen_class_ExpectStringMatching;
extern const BindgenClass bindgen_class_ExpectCustomAsymmetricMatcher;
extern const BindgenClass bindgen_class_ExpectMatcherUtils;
extern const BindgenClass bindgen_class_ExpectDeferred;
extern const BindgenClass bindgen_class_ExpectStatic;
extern const BindgenClass bindgen_class_Expect;
extern const BindgenClass bindgen_class_URL;
extern const BindgenClass bindgen_class_URLSearchParams;
extern const BindgenClass bindgen_class_Headers;

BINDGEN_HOST_CALL LkValue Bun__Bindgen__URLMemberFunction__hasSameHrefAs(JSContext *ctx, LkValue self, LkValue other);
BINDGEN_HOST_CALL bool Bun__Bindgen__URLSearchParamsMemberFunction__hasSamePairsAs(JSContext *ctx, LkValue self, LkValue other);
BINDGEN_HOST_CALL bool Bun__Bindgen__HeadersMemberFunction__hasSameFieldsAs(JSContext *ctx, LkValue self, LkValue other);
LkValue bindgen_Jest_jsJest(JSContext *ctx, LkCallFrame *frame);

bool Expect_readFlagsAndProcessPromise(LkValue instance, JSContext *ctx, uint8_t *flags, LkValue *value, uint8_t *constructor_type);
bool ExpectCustomAsymmetricMatcher__execute(void *matcher, LkValue this_value, JSContext *ctx, LkValue received);
int8_t Expect__runEqualityTesters(JSContext *ctx, LkValue a, LkValue b);
LkValue ExpectMatcherUtils_createSigleton(JSContext *ctx);
LkValue lk_node_buffer_constructor(JSContext *ctx);
LkValue Bun__Jest__createTestModuleObject(JSContext *ctx);
LkValue Bun__Jest__createVitestModuleObject(JSContext *ctx);
bool Bun__VM__isRunningVitestEntry(void *bun_vm);

void JSC__JSValue___then(LkValue value, JSContext *ctx, LkValue context, LkHostFunction *on_fulfilled, LkHostFunction *on_rejected);
int32_t lk_builtin_module_id(const char *name, size_t length);
LkValue lk_builtin_module(JSContext *ctx, uint32_t id);
JSContext *lk_realm_default(JSContext *ctx);
bool lk_realm_is_retired(JSContext *ctx);

/// Whether `object` is the `mock` of a mock function. Unit `test-mock`.
bool lk_mock_is_state(JSContext *ctx, LkValue object);
/// False if one of them is a KeyObject or a CryptoKey and the other is not one with the same key. True for any two other
/// objects. Unit `crypto-key`.
bool lk_crypto_keys_equal(LkValue a, LkValue b);

/// The answers of a comparison. A negative one leaves an exception pending.
enum {
    TEST_RUNNER_THREW = -1,
    TEST_RUNNER_DIFFERENT = 0,
    TEST_RUNNER_EQUAL = 1,
    TEST_RUNNER_UNDECIDED = 2,
};

/// `AsymmetricMatcherConstructorType` in src/runtime/test_runner/expect.rs.
enum {
    TEST_RUNNER_OF_SYMBOL = 1,
    TEST_RUNNER_OF_STRING = 2,
    TEST_RUNNER_OF_OBJECT = 3,
    TEST_RUNNER_OF_ARRAY = 4,
    TEST_RUNNER_OF_BIGINT = 5,
    TEST_RUNNER_OF_BOOLEAN = 6,
    TEST_RUNNER_OF_NUMBER = 7,
    TEST_RUNNER_OF_PROMISE = 8,
    TEST_RUNNER_OF_INSTANCE = 9,
};

/// `Flags` in src/runtime/test_runner/expect.rs.
#define TEST_RUNNER_FLAG_NOT (1u << 2)

#define TEST_RUNNER_LONGEST_CHAIN 40000
#define TEST_RUNNER_ENUMERABLE (JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY)

typedef struct TestRunnerRealm {
    bool is_ready;
    WriteBarrier matcher_utils;
    WriteBarrier module;
    WriteBarrier vitest_module;
} TestRunnerRealm;

typedef struct TestRunnerAtoms {
    JSAtom asymmetric_match;
    JSAtom is_equal_node;
    JSAtom node_type;
    JSAtom node_name;
    /// A private name.
    JSAtom wrapped_function;
} TestRunnerAtoms;

typedef struct TestRunnerMode {
    bool is_strict;
    bool has_matchers;
    /// The rules of `assert.deepStrictEqual`.
    bool is_node;
    bool skips_prototype;
} TestRunnerMode;

typedef struct TestRunnerPairs {
    struct {
        JSObject *first;
        JSObject *second;
    } *items;
    size_t length;
    size_t capacity;
    uintptr_t stack_start;
} TestRunnerPairs;

typedef struct TestRunnerValues {
    JSValue *items;
    size_t length;
    size_t capacity;
} TestRunnerValues;

typedef struct TestRunnerNames {
    JSAtom *items;
    size_t length;
    size_t capacity;
} TestRunnerNames;

static const TestRunnerMode test_runner_to_equal = { .has_matchers = true };
static const TestRunnerMode test_runner_to_strict_equal = { .is_strict = true, .has_matchers = true };
static const TestRunnerMode test_runner_bun_equal = { 0 };
static const TestRunnerMode test_runner_bun_strict = { .is_strict = true };
static const TestRunnerMode test_runner_bun_strict_without_prototype = { .is_strict = true, .skips_prototype = true };
static const TestRunnerMode test_runner_node_strict = { .is_strict = true, .is_node = true };
static const TestRunnerMode test_runner_node_strict_without_prototype = { .is_strict = true, .is_node = true, .skips_prototype = true };

static int test_runner_compare(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSValueConst a, JSValueConst b, bool is_tracked);

static void test_runner_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    TestRunnerRealm *realm = opaque;
    if (!realm->is_ready)
        return;
    WriteBarrier_mark(rt, &realm->matcher_utils, mark);
    WriteBarrier_mark(rt, &realm->module, mark);
    WriteBarrier_mark(rt, &realm->vitest_module, mark);
}

static void test_runner_realm_release(JSRuntime *rt, void *opaque)
{
    TestRunnerRealm *realm = opaque;
    if (!realm->is_ready)
        return;
    lk_field_clear(rt, &realm->matcher_utils);
    lk_field_clear(rt, &realm->module);
    lk_field_clear(rt, &realm->vitest_module);
}

static const LkStateOps test_runner_realm_ops = {
    .size = sizeof(TestRunnerRealm),
    .mark = test_runner_realm_mark,
    .release = test_runner_realm_release,
};

static TestRunnerRealm *test_runner_realm(JSContext *ctx)
{
    TestRunnerRealm *realm = lk_state(lk_realm_default(ctx), LK_UNIT_TEST, &test_runner_realm_ops);
    if (!realm->is_ready) {
        WriteBarrier_initialize(&realm->matcher_utils, JS_UNDEFINED);
        WriteBarrier_initialize(&realm->module, JS_UNDEFINED);
        WriteBarrier_initialize(&realm->vitest_module, JS_UNDEFINED);
        realm->is_ready = true;
    }
    return realm;
}

static void test_runner_atoms_release(JSRuntime *rt, void *opaque)
{
    TestRunnerAtoms *atoms = opaque;
    JS_FreeAtomRT(rt, atoms->asymmetric_match);
    JS_FreeAtomRT(rt, atoms->is_equal_node);
    JS_FreeAtomRT(rt, atoms->node_type);
    JS_FreeAtomRT(rt, atoms->node_name);
    JS_FreeAtomRT(rt, atoms->wrapped_function);
    *atoms = (TestRunnerAtoms){ 0 };
}

static const LkStateOps test_runner_atoms_ops = {
    .size = sizeof(TestRunnerAtoms),
    .release = test_runner_atoms_release,
};

static JSAtom test_runner_new_atom(JSContext *ctx, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        abort();
    return atom;
}

static JSAtom test_runner_new_private_atom(JSContext *ctx, const char *name)
{
    JSValue symbol = JS_NewPrivateSymbol(ctx, name);
    JSAtom atom = JS_IsException(symbol) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, symbol);
    if (atom == JS_ATOM_NULL)
        abort();
    JS_FreeValue(ctx, symbol);
    return atom;
}

static const TestRunnerAtoms *test_runner_atoms(JSContext *ctx)
{
    TestRunnerAtoms *atoms = lk_runtime_state(ctx->rt, LK_UNIT_TEST, &test_runner_atoms_ops);
    if (atoms->asymmetric_match == JS_ATOM_NULL) {
        atoms->asymmetric_match = test_runner_new_atom(ctx, "asymmetricMatch");
        atoms->is_equal_node = test_runner_new_atom(ctx, "isEqualNode");
        atoms->node_type = test_runner_new_atom(ctx, "nodeType");
        atoms->node_name = test_runner_new_atom(ctx, "nodeName");
        atoms->wrapped_function = test_runner_new_private_atom(ctx, "wrapped function");
    }
    return atoms;
}

static void *test_runner_reserve(void *items, size_t length, size_t *capacity, size_t size)
{
    if (length < *capacity)
        return items;
    *capacity = *capacity ? *capacity * 2 : 16;
    items = realloc(items, *capacity * size);
    if (!items)
        abort();
    return items;
}

static void test_runner_push_pair(TestRunnerPairs *pairs, JSObject *first, JSObject *second)
{
    pairs->items = test_runner_reserve(pairs->items, pairs->length, &pairs->capacity, sizeof(*pairs->items));
    pairs->items[pairs->length].first = first;
    pairs->items[pairs->length++].second = second;
}

/// Takes over the reference.
static void test_runner_push_value(TestRunnerValues *values, JSValue v)
{
    values->items = test_runner_reserve(values->items, values->length, &values->capacity, sizeof(*values->items));
    values->items[values->length++] = v;
}

static void test_runner_values_free(JSContext *ctx, TestRunnerValues *values)
{
    for (size_t i = 0; i < values->length; i++)
        JS_FreeValue(ctx, values->items[i]);
    free(values->items);
}

static void test_runner_push_name(JSContext *ctx, TestRunnerNames *names, JSAtom name)
{
    names->items = test_runner_reserve(names->items, names->length, &names->capacity, sizeof(*names->items));
    names->items[names->length++] = JS_DupAtom(ctx, name);
}

static void test_runner_names_free(JSContext *ctx, TestRunnerNames *names)
{
    for (size_t i = 0; i < names->length; i++)
        JS_FreeAtom(ctx, names->items[i]);
    free(names->items);
}

static bool test_runner_names_have(const TestRunnerNames *names, size_t length, JSAtom name)
{
    for (size_t i = 0; i < length; i++)
        if (names->items[i] == name)
            return true;
    return false;
}

/// The object behind a value, NULL for a primitive.
static JSObject *test_runner_object(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(v) : NULL;
}

static JSValueConst test_runner_value(JSObject *object)
{
    return safe_const(JS_MKPTR(JS_TAG_OBJECT, object));
}

static bool test_runner_has_class(JSValueConst v, JSClassID id)
{
    JSObject *object = test_runner_object(v);
    return object && js_class_of(object) == id;
}

/// The answer, or that an exception is pending.
static int test_runner_unless_threw(JSContext *ctx, int answer)
{
    return JS_HasException(ctx) ? TEST_RUNNER_THREW : answer;
}

/// Drops what is pending, unless it ends the program.
static void test_runner_swallow(JSContext *ctx)
{
    if (JS_HasException(ctx) && !JS_IsUncatchableError(js_exception_get(ctx->rt)))
        JS_FreeValue(ctx, JS_GetException(ctx));
}

static const BindgenClass *test_runner_class_of(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT ? bindgen_class_of(lk_peek(v)) : NULL;
}

static bool test_runner_may_be_matcher(JSValueConst v)
{
    const BindgenClass *type = test_runner_class_of(v);
    return type && type->type == BINDGEN_TYPE_DOM_WRAPPER;
}

static LkValue test_runner_field(LkValue instance, const BindgenClass *type, uint32_t index)
{
    return bindgen_field(instance, type->fields_offset + index * sizeof(LkValue));
}

/// A function of the program or of the engine, not an object of Bun that can be called.
static bool test_runner_is_function(JSContext *ctx, JSObject *object)
{
    return js_class_of(object) != JS_CLASS_PROXY && JS_IsFunction(ctx, test_runner_value(object)) && !test_runner_class_of(test_runner_value(object));
}

enum {
    TEST_RUNNER_ABSENT,
    TEST_RUNNER_DATA,
    TEST_RUNNER_ACCESSOR,
};

static no_inline int test_runner_peek_binding(JSBinding binding, JSValue *value)
{
    if (js_binding_is_live(binding))
        return TEST_RUNNER_ACCESSOR;
    if (JS_IsUninitialized(js_binding_get(binding)))
        return TEST_RUNNER_ABSENT;
    *value = js_dup(js_binding_get(binding));
    return TEST_RUNNER_DATA;
}

/// What `object` has itself under `name`, without running a getter or a trap. The caller owns `*value`.
static int test_runner_peek_own(JSContext *ctx, JSObject *object, JSAtom name, JSValue *value)
{
    *value = JS_UNDEFINED;
    if (js_class_of(object) == JS_CLASS_PROXY)
        return TEST_RUNNER_ABSENT;
    JSBinding binding;
    if (js_hidden_export(object, name, &binding))
        return test_runner_peek_binding(binding, value);
    JSPlace place;
    if (!js_find_own(ctx, object, name, &place))
        return TEST_RUNNER_ABSENT;
    switch (place.attributes & JS_PROP_TMASK) {
    case JS_PROP_GETSET:
        return TEST_RUNNER_ACCESSOR;
    case JS_PROP_VARREF:
        return test_runner_peek_binding(js_place_binding(place), value);
    case JS_PROP_AUTOINIT:
        *value = JS_GetProperty(ctx, test_runner_value(object), name);
        if (!JS_IsException(*value))
            return TEST_RUNNER_DATA;
        test_runner_swallow(ctx);
        *value = JS_UNDEFINED;
        return TEST_RUNNER_ABSENT;
    default:
        *value = js_dup(js_place_get(object, place));
        return TEST_RUNNER_DATA;
    }
}

/// As `test_runner_peek_own`, also in the prototypes, up to a proxy.
static int test_runner_peek(JSContext *ctx, JSObject *object, JSAtom name, JSValue *value)
{
    *value = JS_UNDEFINED;
    for (; object && js_class_of(object) != JS_CLASS_PROXY; object = js_proto_of(object)) {
        int found = test_runner_peek_own(ctx, object, name, value);
        if (found != TEST_RUNNER_ABSENT)
            return found;
    }
    return TEST_RUNNER_ABSENT;
}

/// The realm whose `Object.prototype` this is.
static JSContext *test_runner_realm_of_object_prototype(JSRuntime *rt, const JSObject *object)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (test_runner_object(realm->class_proto[JS_CLASS_OBJECT]) == object)
            return realm;
    }
    return NULL;
}

static JSContext *test_runner_realm_of_global(JSRuntime *rt, const JSObject *object)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (test_runner_object(realm->global_obj) == object)
            return realm;
    }
    return NULL;
}

/// The realm that a function runs in, and for another object the one of the `Object.prototype` that it inherits from.
/// NULL also after `TEST_RUNNER_LONGEST_CHAIN` steps: a proxy can close a chain into a cycle.
static JSContext *test_runner_realm_of(JSRuntime *rt, JSObject *object)
{
    LkRuntime *runtime = lk_runtime_of(rt);
    for (int steps = 0; object && steps <= TEST_RUNNER_LONGEST_CHAIN; steps++) {
        if (js_class_of(object) == JS_CLASS_PROXY) {
            const JSProxyData *proxy = js_fields(object, proxy_data);
            object = proxy->is_revoked ? NULL : test_runner_object(WriteBarrier_get(&proxy->target));
            continue;
        }
        if (js_class_of(object) == JS_CLASS_BOUND_FUNCTION) {
            object = test_runner_object(WriteBarrier_get(&js_fields(object, bound_function)->func_obj));
            continue;
        }
        if (js_class_of(object) == JS_CLASS_C_FUNCTION)
            return js_fields(object, cfunc).realm;
        if (js_class_of(object) == runtime->host_function_class)
            return ((LkHostFunctionData *)js_fields(object, opaque))->realm;
        JSCode *code = js_function_code(test_runner_value(object));
        if (code)
            return js_code_realm(code);
        JSContext *realm = test_runner_realm_of_object_prototype(rt, object);
        if (realm)
            return realm;
        object = js_proto_of(object);
    }
    return NULL;
}

/// The entry that a private method leaves in an object. JavaScriptCore has none.
static bool test_runner_is_brand(JSContext *ctx, JSAtom name)
{
    if (JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_PRIVATE)
        return false;
    char text[ATOM_GET_STR_BUF_SIZE];
    return !strcmp(JS_AtomGetStr(ctx, text, sizeof(text), name), "<brand>");
}

/// Adds the names that `object` has itself, and leaves out those that are there already.
static int test_runner_list_own(JSContext *ctx, JSValueConst object, int flags, TestRunnerNames *names)
{
    JSPropertyEnum *listed;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &listed, &count, object, flags) < 0)
        return -1;
    size_t before = names->length;
    for (uint32_t i = 0; i < count; i++)
        if (!test_runner_names_have(names, before, listed[i].atom) && !((flags & JS_GPN_PRIVATE_MASK) && test_runner_is_brand(ctx, listed[i].atom)))
            test_runner_push_name(ctx, names, listed[i].atom);
    JS_FreePropertyEnum(ctx, listed, count);
    return 0;
}

static bool test_runner_is_array_prototype(JSRuntime *rt, const JSObject *object)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list)
        if (test_runner_object(list_entry(el, JSContext, link)->class_proto[JS_CLASS_ARRAY]) == object)
            return true;
    return false;
}

/// Whether `object` or what it inherits from, up to a proxy, is the `Array.prototype` of a realm.
static bool test_runner_inherits_array_prototype(JSRuntime *rt, const JSObject *object)
{
    for (; object && js_class_of(object) != JS_CLASS_PROXY; object = js_proto_of(object))
        if (test_runner_is_array_prototype(rt, object))
            return true;
    return false;
}

/// Lists the names of `object` and then those of its prototypes. `meets_array_prototype`, if asked for, is set if an
/// `Array.prototype` is among them, also behind a proxy.
static int test_runner_list_chain(JSContext *ctx, JSValueConst object, int flags, TestRunnerNames *names, bool *meets_array_prototype)
{
    JSValue current = js_dup(object);
    for (int depth = 0; JS_IsObject(current); depth++) {
        if (depth > TEST_RUNNER_LONGEST_CHAIN) {
            JS_FreeValue(ctx, current);
            JS_ThrowStackOverflow(ctx);
            return -1;
        }
        if (meets_array_prototype && test_runner_is_array_prototype(ctx->rt, JS_VALUE_GET_OBJ(current)))
            *meets_array_prototype = true;
        if (test_runner_list_own(ctx, current, flags, names) < 0) {
            JS_FreeValue(ctx, current);
            return -1;
        }
        current = JS_GetPrototypeFree(ctx, current);
    }
    return JS_IsException(current) ? -1 : 0;
}

static int test_runner_list_all(JSContext *ctx, JSValueConst object, int flags, TestRunnerNames *names)
{
    return test_runner_list_chain(ctx, object, flags, names, NULL);
}

static bool test_runner_is_listed(JSContext *ctx, const JSOwnWalk *walk, int at)
{
    JSAtom name = js_own_walk_name(walk, at);
    return name != JS_ATOM_NULL && (js_own_walk_attributes(walk, at) & JS_PROP_ENUMERABLE) && JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_PRIVATE;
}

/// The enumerable names of an array or a buffer that are no index.
static void test_runner_list_own_without_indexes(JSContext *ctx, JSObject *object, TestRunnerNames *names)
{
    const JSOwnWalk walk = js_own_walk(object);
    for (int i = 0; i < js_own_walk_end(&walk); i++) {
        uint32_t index;
        if (test_runner_is_listed(ctx, &walk, i) && !JS_AtomIsArrayIndex(ctx, &index, js_own_walk_name(&walk, i)))
            test_runner_push_name(ctx, names, js_own_walk_name(&walk, i));
    }
}

/// Whether the object has properties beside the characters of a boxed string or the elements of a typed array.
static bool test_runner_has_extra_properties(const JSObject *object)
{
    return js_count_own(object) > (js_class_of(object) == JS_CLASS_STRING ? 1 : 0);
}

/// Like `JSObject::getIfPropertyExists`: asks a proxy with `has` first and then with `get`. A proxy hides private names.
/// Returns whether there is one, and the caller owns `*value`.
static int test_runner_get_if_exists(JSContext *ctx, JSValueConst object, JSAtom name, JSValue *value)
{
    *value = JS_UNDEFINED;
    if (JS_AtomGetKind(ctx, name) == JS_ATOM_KIND_PRIVATE)
        return test_runner_peek(ctx, JS_VALUE_GET_OBJ(object), name, value) == TEST_RUNNER_DATA;
    int has = JS_HasProperty(ctx, object, name);
    if (has <= 0)
        return has;
    *value = JS_GetProperty(ctx, object, name);
    if (!JS_IsException(*value))
        return 1;
    *value = JS_UNDEFINED;
    return -1;
}

static int test_runner_has_own(JSContext *ctx, JSValueConst object, JSAtom name)
{
    return JS_GetOwnProperty(ctx, NULL, object, name);
}

static int test_runner_same_free(JSContext *ctx, JSValue a, JSValue b)
{
    int same = JS_IsException(a) || JS_IsException(b) ? TEST_RUNNER_THREW : js_strict_eq(ctx, a, b);
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);
    return same;
}

/// Whether `Object.prototype.toString` says the same of both.
static int test_runner_same_tag(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    JSValue first = js_object_toString(ctx, a, 0, NULL);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    return test_runner_same_free(ctx, first, js_object_toString(ctx, b, 0, NULL));
}

static bool test_runner_is_text(JSValueConst v)
{
    return JS_IsString(v) && !JS_IsEmptyString(v);
}

/// The name in the text of a class. The engine keeps it nowhere else once a static member is called `name`. Undefined for
/// any other function, and for a class without one.
static JSValue test_runner_declared_class_name(JSContext *ctx, const JSCode *code)
{
    static const char keyword[] = "class", heritage[] = "extends";
    size_t start = sizeof(keyword) - 1;
    if (!code || !js_code_text(code) || js_code_text_length(code) <= start || memcmp(js_code_text(code), keyword, start) || !lre_is_space((uint8_t)js_code_text(code)[start]))
        return JS_UNDEFINED;
    while (start < js_code_text_length(code) && lre_is_space((uint8_t)js_code_text(code)[start]))
        start++;
    size_t end = start;
    while (end < js_code_text_length(code) && ((uint8_t)js_code_text(code)[end] >= 0x80 || lre_is_id_continue_byte(js_code_text(code)[end])))
        end++;
    if (end == start || (end - start == sizeof(heritage) - 1 && !memcmp(js_code_text(code) + start, heritage, end - start)))
        return JS_UNDEFINED;
    return lk_new_utf8(ctx, js_code_text(code) + start, end - start);
}

/// The name that a function shows in an inspector: `displayName`, or the one that it was declared with. A static member `name`,
/// which is enumerable, is not that. Undefined without one.
static JSValue test_runner_function_name(JSContext *ctx, JSObject *function)
{
    JSValue name = JS_UNDEFINED;
    JSAtom display_name = JS_NewAtom(ctx, "displayName");
    if (display_name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    test_runner_peek_own(ctx, function, display_name, &name);
    JS_FreeAtom(ctx, display_name);
    if (test_runner_is_text(name))
        return name;
    JS_FreeValue(ctx, name);
    const JSCode *code = js_function_code(test_runner_value(function));
    if (code && js_code_name(code) != JS_ATOM_NULL && js_code_name(code) != JS_ATOM_empty_string)
        return JS_AtomToString(ctx, js_code_name(code));
    name = test_runner_declared_class_name(ctx, code);
    if (!JS_IsUndefined(name))
        return name;
    JSPlace place;
    if (!js_find_own(ctx, function, JS_ATOM_name, &place) || (place.attributes & JS_PROP_ENUMERABLE))
        return JS_UNDEFINED;
    test_runner_peek_own(ctx, function, JS_ATOM_name, &name);
    if (test_runner_is_text(name))
        return name;
    JS_FreeValue(ctx, name);
    return JS_UNDEFINED;
}

static bool test_runner_may_name_class(JSContext *ctx, JSValueConst constructor)
{
    return JS_IsFunction(ctx, constructor) && !test_runner_has_class(constructor, JS_CLASS_PROXY);
}

/// `JSObject::calculatedClassName`. Runs no JavaScript.
static JSValue test_runner_class_name(JSContext *ctx, JSObject *object)
{
    if (js_class_of(object) == JS_CLASS_PROXY)
        return JS_NewString(ctx, "ProxyObject");
    if (test_runner_realm_of_global(ctx->rt, object))
        return JS_NewString(ctx, "GlobalObject");
    JSValue constructor, name = JS_UNDEFINED;
    test_runner_peek_own(ctx, object, JS_ATOM_constructor, &constructor);
    if (!test_runner_may_name_class(ctx, constructor)) {
        JS_FreeValue(ctx, constructor);
        test_runner_peek(ctx, js_proto_of(object), JS_ATOM_constructor, &constructor);
    }
    if (test_runner_may_name_class(ctx, constructor))
        name = test_runner_function_name(ctx, JS_VALUE_GET_OBJ(constructor));
    JS_FreeValue(ctx, constructor);
    if (JS_IsException(name))
        return name;
    if (JS_IsString(name)) {
        JSValue plain = JS_AtomToString(ctx, JS_ATOM_Object);
        bool is_plain = js_strict_eq(ctx, name, plain);
        JS_FreeValue(ctx, plain);
        if (!is_plain)
            return name;
        JS_FreeValue(ctx, name);
    }
    JSValue tag;
    test_runner_peek(ctx, object, JS_ATOM_Symbol_toStringTag, &tag);
    if (JS_IsString(tag))
        return tag;
    JS_FreeValue(ctx, tag);
    return JS_AtomToString(ctx, js_class_name(ctx->rt, js_class_of(object)));
}

static int test_runner_same_class_name(JSContext *ctx, JSObject *a, JSObject *b)
{
    JSValue first = test_runner_class_name(ctx, a);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    return test_runner_same_free(ctx, first, test_runner_class_name(ctx, b));
}

static bool test_runner_is_vitest(JSContext *ctx)
{
    return Bun__VM__isRunningVitestEntry(lk_runtime(ctx)->bun_vm);
}

/// Whether `expect.addEqualityTesters()` added any. The singleton is not made for the question.
static bool test_runner_has_testers(JSContext *ctx)
{
    JSValueConst utils = WriteBarrier_get(&test_runner_realm(ctx)->matcher_utils);
    if (!JS_IsObject(utils))
        return false;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool has = test_runner_field(lk_peek(utils), &bindgen_class_ExpectMatcherUtils, 0) != LK_EMPTY;
    lk_scope_close(runtime, mark);
    return has;
}

static LkValue test_runner_undefined_if_empty(JSValueConst v)
{
    return JS_IsUninitialized(v) ? LK_UNDEFINED : lk_peek(v);
}

/// Undecided when every tester returned undefined.
static int test_runner_ask_testers(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    int8_t verdict = Expect__runEqualityTesters(ctx, test_runner_undefined_if_empty(a), test_runner_undefined_if_empty(b));
    lk_scope_close(runtime, mark);
    return test_runner_unless_threw(ctx, verdict < 0 ? TEST_RUNNER_UNDECIDED : verdict != 0);
}

/// `value.includes(part)` for two strings.
static int test_runner_text_includes(JSContext *ctx, LkValue value, LkValue part)
{
    LkStringView text, sought;
    if (!lk_view(ctx, lk_decode(value), &text) || !lk_view(ctx, lk_decode(part), &sought))
        return TEST_RUNNER_THREW;
    if (sought.length > text.length)
        return false;
    if (!sought.length)
        return true;
    if (!text.is_16_bit && !sought.is_16_bit)
        return memmem(text.characters, text.length, sought.characters, sought.length) != NULL;
    const uint8_t *text8 = text.characters, *sought8 = sought.characters;
    const uint16_t *text16 = text.characters, *sought16 = sought.characters;
    for (size_t start = 0; start <= text.length - sought.length; start++) {
        size_t i = 0;
        while (i < sought.length && (text.is_16_bit ? text16[start + i] : text8[start + i]) == (sought.is_16_bit ? sought16[i] : sought8[i]))
            i++;
        if (i == sought.length)
            return true;
    }
    return false;
}

static int test_runner_regexp_matches(JSContext *ctx, JSValueConst regexp, JSValueConst text)
{
    JSValue match = js_regexp_exec(ctx, regexp, 1, &text);
    if (JS_IsException(match))
        return TEST_RUNNER_THREW;
    bool matched = !JS_IsNull(match);
    JS_FreeValue(ctx, match);
    return matched;
}

static int test_runner_match_any(JSContext *ctx, LkValue matcher, uint8_t constructor_type, LkValue other)
{
    JSValueConst value = lk_decode(other);
    switch (constructor_type) {
    case TEST_RUNNER_OF_SYMBOL:
        if (JS_IsSymbol(value))
            return true;
        break;
    case TEST_RUNNER_OF_STRING:
        if (JS_IsString(value) || test_runner_has_class(value, JS_CLASS_STRING))
            return true;
        break;
    case TEST_RUNNER_OF_BIGINT:
        if (JS_IsBigInt(value))
            return true;
        break;
    case TEST_RUNNER_OF_BOOLEAN:
        if (JS_IsBool(value) || test_runner_has_class(value, JS_CLASS_BOOLEAN))
            return true;
        break;
    case TEST_RUNNER_OF_NUMBER:
        if (JS_IsNumber(value) || test_runner_has_class(value, JS_CLASS_NUMBER))
            return true;
        break;
    case TEST_RUNNER_OF_PROMISE:
        if (test_runner_has_class(value, JS_CLASS_PROMISE))
            return true;
        break;
    case TEST_RUNNER_OF_ARRAY: {
        int is_array = js_is_array(ctx, value);
        if (is_array)
            return is_array;
        break;
    }
    case TEST_RUNNER_OF_OBJECT:
        return JS_IsNull(value) || (JS_IsObject(value) && !JS_IsFunction(ctx, value));
    }
    return JS_IsInstanceOf(ctx, value, lk_decode(test_runner_field(matcher, &bindgen_class_ExpectAny, 0)));
}

static uint32_t test_runner_array_length(JSObject *array)
{
    JSValueConst length = js_array_length(array);
    return JS_VALUE_GET_TAG(length) == JS_TAG_INT ? (uint32_t)JS_VALUE_GET_INT(length) : (uint32_t)JS_VALUE_GET_FLOAT64(length);
}

static int test_runner_array_has(JSContext *ctx, JSValueConst array, uint32_t length, JSValueConst expected)
{
    int found = false;
    for (uint32_t i = 0; i < length && !found; i++) {
        JSValue item = JS_GetPropertyUint32(ctx, array, i);
        if (JS_IsException(item))
            return TEST_RUNNER_THREW;
        TestRunnerPairs stack = { 0 };
        found = test_runner_compare(ctx, &test_runner_to_equal, &stack, expected, item, true);
        free(stack.items);
        JS_FreeValue(ctx, item);
    }
    return found;
}

static int test_runner_match_array_containing(JSContext *ctx, LkValue matcher, LkValue other)
{
    JSValueConst expected = lk_decode(test_runner_field(matcher, &bindgen_class_ExpectArrayContaining, 0));
    JSValueConst received = lk_decode(other);
    if (!JS_IsArray(expected) || !JS_IsArray(received))
        return false;
    uint32_t expected_length = test_runner_array_length(JS_VALUE_GET_OBJ(expected));
    uint32_t received_length = test_runner_array_length(JS_VALUE_GET_OBJ(received));
    int found = true;
    for (uint32_t i = 0; i < expected_length && found > 0; i++) {
        JSValue item = JS_GetPropertyUint32(ctx, expected, i);
        if (JS_IsException(item))
            return TEST_RUNNER_THREW;
        found = test_runner_array_has(ctx, received, received_length, item);
        JS_FreeValue(ctx, item);
    }
    return found;
}

static double test_runner_number(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_INT ? JS_VALUE_GET_INT(v) : JS_VALUE_GET_FLOAT64(v);
}

static int test_runner_match_close_to(JSContext *ctx, LkValue matcher, LkValue other)
{
    double received = test_runner_number(lk_decode(other));
    double expected = test_runner_number(lk_decode(test_runner_field(matcher, &bindgen_class_ExpectCloseTo, 0)));
    if (isinf(received) && received == expected)
        return true;
    int32_t digits;
    if (JS_ToInt32(ctx, &digits, lk_decode(test_runner_field(matcher, &bindgen_class_ExpectCloseTo, 1))) < 0)
        return TEST_RUNNER_THREW;
    return fabs(expected - received) < 0.5 * pow(10.0, -(double)digits);
}

static int test_runner_contains_object(JSContext *ctx, JSValueConst received, JSValueConst pattern);

/// What the matcher says, before `not` turns it around. `*flags` loses `not` where the matcher has seen to it.
static int test_runner_match_builtin(JSContext *ctx, LkValue matcher, LkValue other, uint8_t *flags)
{
    static const BindgenClass *const types[] = {
        &bindgen_class_ExpectAnything,
        &bindgen_class_ExpectAny,
        &bindgen_class_ExpectStringContaining,
        &bindgen_class_ExpectStringMatching,
        &bindgen_class_ExpectArrayContaining,
        &bindgen_class_ExpectObjectContaining,
        &bindgen_class_ExpectCloseTo,
        &bindgen_class_ExpectCustomAsymmetricMatcher,
    };
    const BindgenClass *type = NULL;
    for (size_t i = 0; i < countof(types) && !type; i++)
        if (bindgen_is_instance(matcher, types[i]))
            type = types[i];
    if (!type)
        return TEST_RUNNER_UNDECIDED;
    uint8_t constructor_type = 0;
    if (!Expect_readFlagsAndProcessPromise(matcher, ctx, flags, &other, &constructor_type))
        return false;
    JSValueConst received = lk_decode(other);
    if (type == &bindgen_class_ExpectAnything)
        return other != LK_UNDEFINED && other != LK_NULL;
    if (type == &bindgen_class_ExpectAny)
        return test_runner_match_any(ctx, matcher, constructor_type, other);
    if (type == &bindgen_class_ExpectStringContaining) {
        if (!JS_IsString(received))
            return false;
        JSValue part = JS_ToString(ctx, lk_decode(test_runner_field(matcher, type, 0)));
        if (JS_IsException(part))
            return TEST_RUNNER_THREW;
        int found = test_runner_text_includes(ctx, other, lk_peek(part));
        JS_FreeValue(ctx, part);
        return found;
    }
    if (type == &bindgen_class_ExpectStringMatching) {
        JSValueConst pattern = lk_decode(test_runner_field(matcher, type, 1));
        if (!JS_IsString(received) || !test_runner_has_class(pattern, JS_CLASS_REGEXP))
            return false;
        return test_runner_regexp_matches(ctx, pattern, received);
    }
    if (type == &bindgen_class_ExpectArrayContaining)
        return test_runner_match_array_containing(ctx, matcher, other);
    if (type == &bindgen_class_ExpectObjectContaining) {
        JSValueConst pattern = lk_decode(test_runner_field(matcher, type, 0));
        return JS_IsObject(pattern) && JS_IsObject(received) ? test_runner_contains_object(ctx, received, pattern) : false;
    }
    if (type == &bindgen_class_ExpectCloseTo) {
        if (JS_IsNumber(received))
            return test_runner_match_close_to(ctx, matcher, other);
        *flags &= ~TEST_RUNNER_FLAG_NOT;
        return false;
    }
    *flags &= ~TEST_RUNNER_FLAG_NOT;
    return ExpectCustomAsymmetricMatcher__execute(bindgen_payload(matcher, type), matcher, ctx, other);
}

/// Undecided if `matcher` is none.
static int test_runner_match(JSContext *ctx, JSValueConst matcher, JSValueConst other)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    uint8_t flags = 0;
    int matched = test_runner_match_builtin(ctx, lk_peek(matcher), test_runner_undefined_if_empty(other), &flags);
    lk_scope_close(runtime, mark);
    if (matched >= 0 && matched != TEST_RUNNER_UNDECIDED && (flags & TEST_RUNNER_FLAG_NOT))
        matched = !matched;
    return test_runner_unless_threw(ctx, matched);
}

/// The classes whose instances JavaScriptCore has under the types `FinalObjectType` and `ObjectType`.
static bool test_runner_is_ordinary(JSValueConst value)
{
    const JSObject *object = JS_VALUE_GET_OBJ(value);
    switch (js_class_of(object)) {
    case JS_CLASS_OBJECT:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_BIG_INT:
    case JS_CLASS_WEAK_REF:
    case JS_CLASS_FINALIZATION_REGISTRY:
    case JS_CLASS_DISPOSABLE_STACK:
    case JS_CLASS_ASYNC_DISPOSABLE_STACK:
        return true;
    }
    if (js_class_of(object) < JS_CLASS_INIT_COUNT || js_class_of(object) == lk_thread_runtime->host_function_class)
        return false;
    const BindgenClass *type = test_runner_class_of(value);
    return !type || type->type == BINDGEN_TYPE_OBJECT;
}

/// Looks for `asymmetricMatch` without running a getter or a trap. `*method` is owned, and undefined if it cannot be called.
static bool test_runner_find_match_method(JSContext *ctx, JSValueConst value, JSValue *method)
{
    *method = JS_UNDEFINED;
    JSAtom name = test_runner_atoms(ctx)->asymmetric_match;
    JSObject *end = test_runner_object(ctx->class_proto[JS_CLASS_OBJECT]);
    for (JSObject *object = test_runner_object(value); object && object != end && test_runner_is_ordinary(test_runner_value(object)); object = js_proto_of(object)) {
        int found = test_runner_peek_own(ctx, object, name, method);
        if (found == TEST_RUNNER_ABSENT)
            continue;
        if (found == TEST_RUNNER_DATA && JS_IsFunction(ctx, *method))
            return true;
        JS_FreeValue(ctx, *method);
        *method = JS_UNDEFINED;
        return true;
    }
    return false;
}

/// Whether both have the same prototype and the same properties in the same order, whatever their values.
static bool test_runner_same_layout(JSValueConst a, JSValueConst b)
{
    const JSObject *first = test_runner_object(a), *second = test_runner_object(b);
    if (!first || !second || js_class_of(first) != js_class_of(second) || js_proto_of(first) != js_proto_of(second))
        return false;
    if (js_same_structure(first, second))
        return true;
    const JSOwnWalk p = js_own_walk(first), q = js_own_walk(second);
    if (js_own_walk_end(&p) != js_own_walk_end(&q))
        return false;
    for (int i = 0; i < js_own_walk_end(&p); i++)
        if (js_own_walk_name(&p, i) != js_own_walk_name(&q, i) || js_own_walk_attributes(&p, i) != js_own_walk_attributes(&q, i))
            return false;
    return true;
}

/// Jest and Vitest take any object with an `asymmetricMatch()` for a matcher. Undecided if neither or both have one.
static int test_runner_match_by_method(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    JSValue of_a, of_b;
    bool found_a = test_runner_find_match_method(ctx, a, &of_a);
    bool found_b = test_runner_find_match_method(ctx, b, &of_b);
    bool is_a = !JS_IsUndefined(of_a), is_b = !JS_IsUndefined(of_b);
    int matched = TEST_RUNNER_UNDECIDED;
    if (is_a != is_b && !(found_a && found_b && test_runner_same_layout(a, b))) {
        JSValueConst other = is_a ? b : a;
        if (JS_IsUninitialized(other))
            other = JS_UNDEFINED;
        JSValue result = JS_Call(ctx, is_a ? of_a : of_b, is_a ? a : b, 1, &other);
        matched = JS_IsException(result) ? TEST_RUNNER_THREW : JS_ToBoolFree(ctx, result);
    }
    JS_FreeValue(ctx, of_a);
    JS_FreeValue(ctx, of_b);
    return matched;
}

/// The step that comes before the values are looked at. `expected` is asked first.
static int test_runner_match_either(JSContext *ctx, JSValueConst received, JSValueConst expected)
{
    if (test_runner_may_be_matcher(expected))
        return test_runner_match(ctx, expected, received);
    if (test_runner_may_be_matcher(received))
        return test_runner_match(ctx, received, expected);
    return test_runner_match_by_method(ctx, received, expected);
}

static bool test_runner_may_be_node(JSContext *ctx, const JSObject *object)
{
    if (js_class_of(object) == JS_CLASS_PROXY)
        return true;
    return js_class_of(object) == JS_CLASS_OBJECT && js_proto_of(object) != test_runner_object(ctx->class_proto[JS_CLASS_OBJECT]);
}

/// `isDomNode` of Jest and Vitest. Nothing of the object runs unless it has an `isEqualNode`. The caller owns `*is_equal_node`.
static int test_runner_is_node(JSContext *ctx, JSObject *object, JSValue *is_equal_node)
{
    const TestRunnerAtoms *atoms = test_runner_atoms(ctx);
    *is_equal_node = JS_UNDEFINED;
    if (!test_runner_may_be_node(ctx, object))
        return false;
    JSObject *target = object;
    while (target && js_class_of(target) == JS_CLASS_PROXY) {
        if (js_fields(target, proxy_data)->is_revoked)
            return false;
        target = test_runner_object(WriteBarrier_get(&js_fields(target, proxy_data)->target));
    }
    JSValue found;
    int has = target ? test_runner_peek(ctx, target, atoms->is_equal_node, &found) : TEST_RUNNER_ABSENT;
    if (has == TEST_RUNNER_ABSENT)
        return false;
    JS_FreeValue(ctx, found);
    JSValue type = JS_GetProperty(ctx, test_runner_value(object), atoms->node_type);
    bool is_number = JS_IsNumber(type);
    JS_FreeValue(ctx, type);
    if (JS_IsException(type) || !is_number)
        return JS_IsException(type) ? TEST_RUNNER_THREW : false;
    JSValue name = JS_GetProperty(ctx, test_runner_value(object), atoms->node_name);
    bool is_string = JS_IsString(name);
    JS_FreeValue(ctx, name);
    if (JS_IsException(name) || !is_string)
        return JS_IsException(name) ? TEST_RUNNER_THREW : false;
    JSValue method = JS_GetProperty(ctx, test_runner_value(object), atoms->is_equal_node);
    if (JS_IsException(method))
        return TEST_RUNNER_THREW;
    if (JS_IsFunction(ctx, method)) {
        *is_equal_node = method;
        return true;
    }
    JS_FreeValue(ctx, method);
    return false;
}

enum {
    TEST_RUNNER_NODES_EQUAL,
    TEST_RUNNER_NODES_STRICT,
    /// For `toMatchObject`, where a plain object still matches a node by its properties.
    TEST_RUNNER_NODES_MATCH,
};

static int test_runner_same_property(JSContext *ctx, JSValueConst a, JSValueConst b, JSAtom name)
{
    JSValue first = JS_GetProperty(ctx, a, name);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    return test_runner_same_free(ctx, first, JS_GetProperty(ctx, b, name));
}

static int test_runner_compare_nodes(JSContext *ctx, JSObject *a, JSObject *b, int kind)
{
    if (js_is_only_mine(js_name_text(ctx, test_runner_atoms(ctx)->is_equal_node)))
        return TEST_RUNNER_UNDECIDED;
    JSValue method, other_method = JS_UNDEFINED;
    int result = TEST_RUNNER_UNDECIDED;
    int is_first = test_runner_is_node(ctx, a, &method);
    int is_second = is_first < 0 ? is_first : test_runner_is_node(ctx, b, &other_method);
    if (is_second < 0) {
        result = TEST_RUNNER_THREW;
    } else if (kind == TEST_RUNNER_NODES_MATCH ? is_first && is_second : is_first || is_second) {
        result = test_runner_same_tag(ctx, test_runner_value(a), test_runner_value(b));
        if (result == TEST_RUNNER_EQUAL && !(is_first && is_second))
            result = TEST_RUNNER_UNDECIDED;
        if (result == TEST_RUNNER_EQUAL && kind == TEST_RUNNER_NODES_STRICT)
            result = test_runner_same_property(ctx, test_runner_value(a), test_runner_value(b), JS_ATOM_constructor);
        if (result == TEST_RUNNER_EQUAL) {
            JSValueConst argument = test_runner_value(b);
            JSValue answer = JS_Call(ctx, method, test_runner_value(a), 1, &argument);
            result = JS_IsException(answer) ? TEST_RUNNER_THREW : JS_ToBoolFree(ctx, answer);
        }
    }
    JS_FreeValue(ctx, method);
    JS_FreeValue(ctx, other_method);
    return result;
}

/// How the value of a name that only `value`'s owner lists compares with what `object` inherits under it. As in Jest, a matcher
/// gets that, and not what the object hides.
static int test_runner_match_unlisted(JSContext *ctx, TestRunnerPairs *stack, JSValueConst value, JSValueConst object, JSAtom name)
{
    bool is_built_in = test_runner_may_be_matcher(value);
    if (!is_built_in) {
        JSValue method;
        test_runner_find_match_method(ctx, value, &method);
        bool has_method = !JS_IsUndefined(method);
        JS_FreeValue(ctx, method);
        if (!has_method)
            return false;
    }
    int is_hidden = test_runner_has_own(ctx, object, name);
    if (is_hidden)
        return is_hidden < 0 ? TEST_RUNNER_THREW : false;
    JSValue received;
    int has = test_runner_get_if_exists(ctx, object, name, &received);
    if (has <= 0)
        return has;
    int matched = is_built_in ? test_runner_match(ctx, value, received) : test_runner_compare(ctx, &test_runner_to_equal, stack, value, received, true);
    JS_FreeValue(ctx, received);
    return matched == TEST_RUNNER_UNDECIDED ? false : matched;
}

static bool test_runner_is_error_stack(const JSObject *object, JSAtom name)
{
    return name == JS_ATOM_stack && js_class_of(object) == JS_CLASS_ERROR;
}

static int test_runner_compare_paired(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b, JSAtom name)
{
    if (test_runner_is_error_stack(a, name))
        return true;
    JSValue first = JS_GetProperty(ctx, test_runner_value(a), name);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    JSValue second = JS_GetProperty(ctx, test_runner_value(b), name);
    int same = JS_IsException(second) ? TEST_RUNNER_THREW : test_runner_compare(ctx, mode, stack, first, second, true);
    JS_FreeValue(ctx, first);
    JS_FreeValue(ctx, second);
    return same;
}

static int test_runner_compare_unpaired(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b, JSAtom name, bool is_in_first)
{
    if (mode->is_strict)
        return false;
    if (test_runner_is_error_stack(a, name))
        return true;
    JSValueConst owner = test_runner_value(is_in_first ? a : b), another = test_runner_value(is_in_first ? b : a);
    JSValue value = JS_GetProperty(ctx, owner, name);
    if (JS_IsException(value))
        return TEST_RUNNER_THREW;
    if (JS_IsUndefined(value))
        return true;
    int same;
    if (js_class_of(a) != JS_CLASS_ERROR || name == JS_ATOM___proto__) {
        same = mode->has_matchers && is_in_first ? test_runner_match_unlisted(ctx, stack, value, another, name) : false;
    } else {
        JSValue other;
        same = test_runner_get_if_exists(ctx, another, name, &other);
        if (same > 0)
            same = test_runner_compare(ctx, mode, stack, is_in_first ? value : other, is_in_first ? other : value, true);
        JS_FreeValue(ctx, other);
    }
    JS_FreeValue(ctx, value);
    return same;
}

static int test_runner_order_atoms(const void *a, const void *b)
{
    JSAtom first = *(const JSAtom *)a, second = *(const JSAtom *)b;
    return first < second ? -1 : first > second;
}

/// The names from `start` on, for many questions about them.
typedef struct TestRunnerRest {
    JSAtom *sorted;
    size_t length;
} TestRunnerRest;

static TestRunnerRest test_runner_rest(const TestRunnerNames *names, size_t start)
{
    TestRunnerRest rest = { .length = names->length - start };
    if (!rest.length)
        return rest;
    rest.sorted = malloc(rest.length * sizeof(JSAtom));
    if (!rest.sorted)
        abort();
    memcpy(rest.sorted, names->items + start, rest.length * sizeof(JSAtom));
    qsort(rest.sorted, rest.length, sizeof(JSAtom), test_runner_order_atoms);
    return rest;
}

static bool test_runner_rest_has(const TestRunnerRest *rest, JSAtom name)
{
    return rest->length && bsearch(&name, rest->sorted, rest->length, sizeof(JSAtom), test_runner_order_atoms);
}

static int test_runner_compare_second_unpaired(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, const TestRunnerNames *names_a, JSObject *b, const TestRunnerNames *names_b, size_t in_same_order)
{
    TestRunnerRest rest = test_runner_rest(names_a, in_same_order);
    int same = true;
    for (size_t i = in_same_order; i < names_b->length && same > 0; i++)
        if (!test_runner_rest_has(&rest, names_b->items[i]))
            same = test_runner_compare_unpaired(ctx, mode, stack, a, b, names_b->items[i], false);
    free(rest.sorted);
    return same;
}

/// Pairs the names with each other: a lookup would also find what an object inherits or hides.
static int test_runner_compare_listed(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, const TestRunnerNames *names_a, JSObject *b, const TestRunnerNames *names_b)
{
    if (mode->is_strict && names_a->length != names_b->length)
        return false;
    size_t in_same_order = 0;
    while (in_same_order < names_a->length && in_same_order < names_b->length && names_a->items[in_same_order] == names_b->items[in_same_order])
        in_same_order++;
    TestRunnerRest rest = test_runner_rest(names_b, in_same_order);
    size_t paired = 0;
    int same = true;
    for (size_t i = 0; i < names_a->length && same > 0; i++) {
        JSAtom name = names_a->items[i];
        bool is_paired = i < in_same_order || test_runner_rest_has(&rest, name);
        paired += is_paired;
        same = is_paired ? test_runner_compare_paired(ctx, mode, stack, a, b, name) : test_runner_compare_unpaired(ctx, mode, stack, a, b, name, true);
    }
    free(rest.sorted);
    if (same <= 0 || paired == names_b->length)
        return same;
    return test_runner_compare_second_unpaired(ctx, mode, stack, a, names_a, b, names_b, in_same_order);
}

/// Compares what each object lists: with `is_own` only what it has itself.
static int test_runner_compare_properties(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b, bool is_own, int flags)
{
    TestRunnerNames names_a = { 0 }, names_b = { 0 };
    int (*list)(JSContext *, JSValueConst, int, TestRunnerNames *) = is_own ? test_runner_list_own : test_runner_list_all;
    int same = TEST_RUNNER_THREW;
    if (!list(ctx, test_runner_value(a), flags, &names_a) && !list(ctx, test_runner_value(b), flags, &names_b))
        same = test_runner_compare_listed(ctx, mode, stack, a, &names_a, b, &names_b);
    test_runner_names_free(ctx, &names_a);
    test_runner_names_free(ctx, &names_b);
    return same;
}

/// The value of an enumerable property that the object has itself. Returns 0 if there is none.
static int test_runner_get_own_enumerable(JSContext *ctx, JSObject *object, JSAtom name, JSValue *value)
{
    *value = JS_UNDEFINED;
    int flags;
    int has = JS_GetOwnPropertyFlagsInternal(ctx, &flags, object, name);
    if (has <= 0 || !(flags & JS_PROP_ENUMERABLE))
        return has < 0 ? -1 : 0;
    *value = JS_GetProperty(ctx, test_runner_value(object), name);
    if (!JS_IsException(*value))
        return 1;
    *value = JS_UNDEFINED;
    return -1;
}

/// What Node compares of arrays and buffers beside their elements.
static int test_runner_compare_beside_indexes(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    TestRunnerNames names_a = { 0 }, names_b = { 0 };
    test_runner_list_own_without_indexes(ctx, a, &names_a);
    test_runner_list_own_without_indexes(ctx, b, &names_b);
    int same = names_a.length == names_b.length;
    for (size_t i = 0; i < names_a.length && same > 0; i++) {
        JSValue first = JS_UNDEFINED, second;
        same = test_runner_get_own_enumerable(ctx, b, names_a.items[i], &second);
        if (same > 0)
            same = test_runner_get_own_enumerable(ctx, a, names_a.items[i], &first);
        if (same > 0)
            same = test_runner_compare(ctx, mode, stack, first, second, true);
        JS_FreeValue(ctx, first);
        JS_FreeValue(ctx, second);
    }
    test_runner_names_free(ctx, &names_a);
    test_runner_names_free(ctx, &names_b);
    return same;
}

static JSMapState *test_runner_map(JSObject *object)
{
    return js_fields(object, map_state);
}

/// Goes through the records of a Map or a Set while the program can change it. The record that it stands on is held.
typedef struct TestRunnerRecords {
    JSContext *ctx;
    JSMapState *map;
    JSMapRecord *current;
} TestRunnerRecords;

static bool test_runner_next_record(TestRunnerRecords *records)
{
    JSMapRecord *previous = records->current;
    struct list_head *el = previous ? previous->link.next : records->map->records.next;
    while (el != &records->map->records && list_entry(el, JSMapRecord, link)->empty)
        el = el->next;
    records->current = el == &records->map->records ? NULL : list_entry(el, JSMapRecord, link);
    if (records->current)
        records->current->ref_count++;
    if (previous)
        map_decref_record(records->ctx->rt, previous);
    return records->current;
}

static void test_runner_end_records(TestRunnerRecords *records)
{
    if (records->current)
        map_decref_record(records->ctx->rt, records->current);
    records->current = NULL;
}

/// Looks through all of `map` for a key that equals `key`. With `found_value` the caller owns the value of that key.
static int test_runner_find_equal_key(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSValueConst key, JSMapState *map, JSValue *found_value)
{
    TestRunnerRecords records = { ctx, map };
    int found = false;
    while (!found && test_runner_next_record(&records)) {
        JSValue other = js_dup(WriteBarrier_get(&records.current->key));
        JSValue value = js_dup(WriteBarrier_get(&records.current->value));
        found = test_runner_compare(ctx, mode, stack, key, other, false);
        JS_FreeValue(ctx, other);
        if (found > 0 && found_value)
            *found_value = value;
        else
            JS_FreeValue(ctx, value);
    }
    test_runner_end_records(&records);
    return found;
}

static int test_runner_compare_sets(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    JSMapState *first = test_runner_map(a), *second = test_runner_map(b);
    if (first->record_count != second->record_count)
        return false;
    TestRunnerRecords records = { ctx, first };
    int same = true;
    while (same > 0 && test_runner_next_record(&records)) {
        if (map_find_record(ctx, second, WriteBarrier_get(&records.current->key)))
            continue;
        JSValue key = js_dup(WriteBarrier_get(&records.current->key));
        same = test_runner_find_equal_key(ctx, mode, stack, key, second, NULL);
        JS_FreeValue(ctx, key);
    }
    test_runner_end_records(&records);
    return same > 0 && mode->is_node ? TEST_RUNNER_UNDECIDED : same;
}

static int test_runner_compare_maps(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    JSMapState *first = test_runner_map(a), *second = test_runner_map(b);
    if (first->record_count != second->record_count)
        return false;
    TestRunnerRecords records = { ctx, first };
    int same = true;
    while (same > 0 && test_runner_next_record(&records)) {
        JSValue key = js_dup(WriteBarrier_get(&records.current->key));
        JSValue value = js_dup(WriteBarrier_get(&records.current->value));
        const JSMapRecord *match = map_find_record(ctx, second, key);
        JSValue other = match ? js_dup(WriteBarrier_get(&match->value)) : JS_UNDEFINED;
        if (JS_IsUndefined(other))
            same = test_runner_find_equal_key(ctx, mode, stack, key, second, &other);
        if (same > 0)
            same = test_runner_compare(ctx, mode, stack, value, other, false);
        JS_FreeValue(ctx, other);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, key);
    }
    test_runner_end_records(&records);
    return same > 0 && mode->is_node ? TEST_RUNNER_UNDECIDED : same;
}

static int test_runner_compare_array_buffers(JSContext *ctx, const TestRunnerMode *mode, JSObject *a, JSObject *b)
{
    const JSArrayBuffer *first = js_fields(a, array_buffer), *second = js_fields(b, array_buffer);
    if (first->byte_length != second->byte_length || first->shared != second->shared)
        return false;
    if (first->detached || second->detached) {
        if (mode->has_matchers)
            return false;
        JS_ThrowTypeError(ctx, "Cannot perform Construct on a detached ArrayBuffer");
        return TEST_RUNNER_THREW;
    }
    if (first->byte_length && memcmp(first->data, second->data, first->byte_length))
        return false;
    return mode->is_node ? TEST_RUNNER_UNDECIDED : true;
}

static size_t test_runner_view_length(JSObject *view)
{
    const JSTypedArray *data = js_fields(view, typed_array);
    if (dataview_is_oob(view))
        return 0;
    return data->track_rab ? js_fields(data->buffer, array_buffer)->byte_length - data->offset : data->length;
}

static int test_runner_compare_data_views(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    const JSTypedArray *first = js_fields(a, typed_array), *second = js_fields(b, typed_array);
    const JSArrayBuffer *first_buffer = js_fields(first->buffer, array_buffer), *second_buffer = js_fields(second->buffer, array_buffer);
    if (first_buffer->detached || second_buffer->detached) {
        JS_ThrowTypeError(ctx, "Cannot perform get DataView.prototype.byteLength on a detached or out-of-bounds ArrayBuffer");
        return TEST_RUNNER_THREW;
    }
    size_t length = test_runner_view_length(a);
    if (length != test_runner_view_length(b))
        return false;
    if (length && memcmp(first_buffer->data + first->offset, second_buffer->data + second->offset, length))
        return false;
    return test_runner_compare_beside_indexes(ctx, mode, stack, a, b);
}

static int test_runner_compare_dates(const TestRunnerMode *mode, JSObject *a, JSObject *b)
{
    double first = test_runner_number(WriteBarrier_get(&js_fields(a, object_data))), second = test_runner_number(WriteBarrier_get(&js_fields(b, object_data)));
    if (!mode->is_node)
        return first == second;
    return first == second || (isnan(first) && isnan(second)) ? TEST_RUNNER_UNDECIDED : TEST_RUNNER_DIFFERENT;
}

static int test_runner_compare_regexps(JSContext *ctx, const TestRunnerMode *mode, JSObject *a, JSObject *b)
{
    const JSRegExp *first = &js_fields(a, regexp), *second = &js_fields(b, regexp);
    if (!js_string_eq(first->pattern, second->pattern) || lre_get_flags(str8(first->bytecode)) != lre_get_flags(str8(second->bytecode)))
        return false;
    if (!mode->is_node)
        return true;
    JSValue first_index, second_index;
    test_runner_peek_own(ctx, a, JS_ATOM_lastIndex, &first_index);
    test_runner_peek_own(ctx, b, JS_ATOM_lastIndex, &second_index);
    bool same = js_same_value(ctx, first_index, second_index);
    JS_FreeValue(ctx, first_index);
    JS_FreeValue(ctx, second_index);
    return same ? TEST_RUNNER_UNDECIDED : TEST_RUNNER_DIFFERENT;
}

/// Which of the built-in errors it is: the first of their prototypes that it inherits from. -1 is a plain `Error`.
static int test_runner_error_type(JSRuntime *rt, const JSObject *error)
{
    for (const JSObject *object = js_proto_of(error); object; object = js_proto_of(object)) {
        struct list_head *el;
        list_for_each(el, &rt->context_list) {
            JSContext *realm = list_entry(el, JSContext, link);
            for (int i = 0; i < JS_NATIVE_ERROR_COUNT; i++)
                if (test_runner_object(realm->native_error_proto[i]) == object)
                    return i;
        }
    }
    return -1;
}

/// `ErrorInstance::sanitizedNameString`: of the error or of its prototype, without a getter. An object or undefined ends
/// the search and counts as none.
static JSValue test_runner_error_name(JSContext *ctx, JSObject *error)
{
    JSObject *object = error;
    for (int depth = 0; object && depth < 2; depth++, object = js_proto_of(object)) {
        JSValue name;
        if (test_runner_peek_own(ctx, object, JS_ATOM_name, &name) != TEST_RUNNER_DATA)
            continue;
        if (!JS_IsObject(name) && !JS_IsUndefined(name))
            return JS_ToStringFree(ctx, name);
        JS_FreeValue(ctx, name);
        break;
    }
    return JS_AtomToString(ctx, JS_ATOM_Error);
}

/// `ErrorInstance::sanitizedMessageString`: the error's own, without a getter. Undefined, unlike an empty one, if there is
/// none, or it is an object.
static JSValue test_runner_error_message(JSContext *ctx, JSObject *error)
{
    JSValue message;
    if (test_runner_peek_own(ctx, error, JS_ATOM_message, &message) == TEST_RUNNER_DATA && !JS_IsObject(message))
        return JS_ToStringFree(ctx, message);
    JS_FreeValue(ctx, message);
    return JS_UNDEFINED;
}

static int test_runner_same_error_text(JSContext *ctx, JSObject *a, JSObject *b, JSValue (*read)(JSContext *, JSObject *))
{
    JSValue first = read(ctx, a);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    return test_runner_same_free(ctx, first, read(ctx, b));
}

/// `cause` is not enumerable. In strict mode an undefined one differs from none.
static int test_runner_compare_causes(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b, bool is_vitest)
{
    JSValueConst first = test_runner_value(a), second = test_runner_value(b);
    if (mode->is_strict && !is_vitest) {
        int first_has = JS_HasProperty(ctx, first, JS_ATOM_cause);
        int second_has = first_has < 0 ? first_has : JS_HasProperty(ctx, second, JS_ATOM_cause);
        if (second_has < 0)
            return TEST_RUNNER_THREW;
        if (first_has != second_has)
            return false;
    }
    JSValue first_cause = JS_GetProperty(ctx, first, JS_ATOM_cause);
    if (JS_IsException(first_cause))
        return TEST_RUNNER_THREW;
    JSValue second_cause = JS_GetProperty(ctx, second, JS_ATOM_cause);
    int same = TEST_RUNNER_THREW;
    if (!JS_IsException(second_cause))
        same = (is_vitest && JS_IsUndefined(second_cause)) || test_runner_compare(ctx, mode, stack, first_cause, second_cause, true);
    if (JS_HasException(ctx))
        same = TEST_RUNNER_THREW;
    JS_FreeValue(ctx, first_cause);
    JS_FreeValue(ctx, second_cause);
    return same;
}

static int test_runner_compare_errors(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    int type = test_runner_error_type(ctx->rt, a);
    if (type != test_runner_error_type(ctx->rt, b))
        return false;
    int same = test_runner_same_error_text(ctx, a, b, test_runner_error_name);
    if (same > 0)
        same = test_runner_same_error_text(ctx, a, b, test_runner_error_message);
    if (same <= 0)
        return same;
    bool is_vitest = mode->has_matchers && test_runner_is_vitest(ctx);
    same = test_runner_compare_causes(ctx, mode, stack, a, b, is_vitest);
    if (same > 0 && is_vitest && type == JS_AGGREGATE_ERROR)
        same = test_runner_compare_paired(ctx, mode, stack, a, b, JS_ATOM_errors);
    if (same <= 0)
        return same;
    return test_runner_compare_properties(ctx, mode, stack, a, b, false, TEST_RUNNER_ENUMERABLE);
}

static bool test_runner_same_floats(const JSObject *a, const JSObject *b)
{
    for (uint32_t i = 0; i < js_elements_length(a); i++) {
        double first, second;
        if (js_class_of(a) == JS_CLASS_FLOAT16_ARRAY) {
            first = fromfp16(((uint16_t *)js_view_memory(a))[i]);
            second = fromfp16(((uint16_t *)js_view_memory(b))[i]);
        } else if (js_class_of(a) == JS_CLASS_FLOAT32_ARRAY) {
            first = ((float *)js_view_memory(a))[i];
            second = ((float *)js_view_memory(b))[i];
        } else {
            first = ((double *)js_view_memory(a))[i];
            second = ((double *)js_view_memory(b))[i];
        }
        if (first != second)
            return false;
    }
    return true;
}

static int test_runner_compare_elements(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    uint32_t length = js_elements_length(a);
    int same = true;
    for (uint32_t i = 0; i < length && same > 0; i++) {
        JSValue first = JS_GetPropertyUint32(ctx, test_runner_value(a), i);
        if (JS_IsException(first))
            return TEST_RUNNER_THREW;
        JSValue second = JS_GetPropertyUint32(ctx, test_runner_value(b), i);
        same = JS_IsException(second) ? TEST_RUNNER_THREW : test_runner_compare(ctx, mode, stack, first, second, true);
        JS_FreeValue(ctx, first);
        JS_FreeValue(ctx, second);
    }
    return same;
}

static int test_runner_compare_typed_arrays(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    if (js_elements_length(a) != js_elements_length(b))
        return false;
    bool has_extra = mode->is_strict && (test_runner_has_extra_properties(a) || test_runner_has_extra_properties(b));
    if (js_elements_length(a)) {
        bool is_float = js_class_of(a) == JS_CLASS_FLOAT16_ARRAY || js_class_of(a) == JS_CLASS_FLOAT32_ARRAY || js_class_of(a) == JS_CLASS_FLOAT64_ARRAY;
        int same = true;
        if (mode->has_matchers && test_runner_has_testers(ctx))
            same = test_runner_compare_elements(ctx, mode, stack, a, b);
        else if (js_view_memory(a) == js_view_memory(b))
            same = true;
        else if (is_float && !mode->is_strict)
            same = test_runner_same_floats(a, b);
        else
            same = !memcmp(js_view_memory(a), js_view_memory(b), (size_t)js_elements_length(a) << typed_array_size_log2(js_class_of(a)));
        if (same <= 0)
            return same;
    }
    if (mode->is_node)
        return test_runner_compare_beside_indexes(ctx, mode, stack, a, b);
    return has_extra ? TEST_RUNNER_UNDECIDED : true;
}

/// Whether this is the `String.prototype` of a realm, the one object that JavaScriptCore has as `DerivedStringObjectType`.
static bool test_runner_is_string_prototype(JSRuntime *rt, const JSObject *object)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list)
        if (test_runner_object(list_entry(el, JSContext, link)->class_proto[JS_CLASS_STRING]) == object)
            return true;
    return false;
}

static int test_runner_compare_string_objects(JSContext *ctx, const TestRunnerMode *mode, JSObject *a, JSObject *b)
{
    if (test_runner_is_string_prototype(ctx->rt, a))
        return TEST_RUNNER_UNDECIDED;
    bool ignores_class = mode->is_strict && mode->skips_prototype;
    if (js_class_of(b) != JS_CLASS_STRING || (test_runner_is_string_prototype(ctx->rt, b) && !ignores_class))
        return false;
    if (!mode->is_node && !mode->skips_prototype) {
        int same = test_runner_same_class_name(ctx, a, b);
        if (same <= 0)
            return same;
    }
    JSValue first = JS_ToString(ctx, test_runner_value(a));
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    int same = test_runner_same_free(ctx, first, JS_ToString(ctx, test_runner_value(b)));
    if (same > 0 && mode->is_strict && (test_runner_has_extra_properties(a) || test_runner_has_extra_properties(b)))
        return TEST_RUNNER_UNDECIDED;
    return same;
}

/// Boxed primitives other than strings.
static int test_runner_compare_boxes(JSContext *ctx, JSObject *a, JSObject *b)
{
    if (js_class_of(a) != js_class_of(b) || !js_same_value(ctx, WriteBarrier_get(&js_fields(a, object_data)), WriteBarrier_get(&js_fields(b, object_data))))
        return false;
    return TEST_RUNNER_UNDECIDED;
}

static bool test_runner_same_url(JSContext *ctx, LkValue a, LkValue b)
{
    return Bun__Bindgen__URLMemberFunction__hasSameHrefAs(ctx, a, b) != LK_FALSE;
}

static bool test_runner_same_pairs(JSContext *ctx, LkValue a, LkValue b)
{
    return Bun__Bindgen__URLSearchParamsMemberFunction__hasSamePairsAs(ctx, a, b);
}

static bool test_runner_same_fields(JSContext *ctx, LkValue a, LkValue b)
{
    return Bun__Bindgen__HeadersMemberFunction__hasSameFieldsAs(ctx, a, b);
}

/// Two objects of the same kind of class: what URL, URLSearchParams and Headers hold is no property.
static int test_runner_compare_wrappers(JSContext *ctx, const TestRunnerMode *mode, LkValue a, LkValue b)
{
    static const struct {
        const BindgenClass *type;
        bool (*is_same)(JSContext *ctx, LkValue a, LkValue b);
    } kinds[] = {
        { &bindgen_class_URL, test_runner_same_url },
        { &bindgen_class_URLSearchParams, test_runner_same_pairs },
        { &bindgen_class_Headers, test_runner_same_fields },
    };
    for (size_t i = 0; i < countof(kinds); i++) {
        bool is_first = bindgen_is_instance(a, kinds[i].type), is_second = bindgen_is_instance(b, kinds[i].type);
        if (is_first != is_second)
            return mode->is_strict ? TEST_RUNNER_DIFFERENT : TEST_RUNNER_UNDECIDED;
        if (!is_first)
            continue;
        LkRuntime *runtime = lk_runtime(ctx);
        size_t mark = lk_scope_open(runtime);
        int same = test_runner_unless_threw(ctx, kinds[i].is_same(ctx, a, b));
        lk_scope_close(runtime, mark);
        return same > 0 ? TEST_RUNNER_UNDECIDED : same;
    }
    return TEST_RUNNER_UNDECIDED;
}

static bool test_runner_is_opaque(const JSObject *object)
{
    return js_class_of(object) == JS_CLASS_WEAKMAP || js_class_of(object) == JS_CLASS_WEAKSET || js_class_of(object) == JS_CLASS_PROMISE;
}

/// Rust, in `src/temporal/hooks.rs`.
int Bun__Temporal__deepEquals(LkValue one, LkValue two);

/// What the class of `a` says about the two. Undecided: compare the properties.
static int test_runner_compare_by_class(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    bool is_same_class = js_class_of(a) == js_class_of(b);
    int result = TEST_RUNNER_UNDECIDED;
    switch (js_class_of(a)) {
    case JS_CLASS_SET:
        result = is_same_class ? test_runner_compare_sets(ctx, mode, stack, a, b) : false;
        break;
    case JS_CLASS_MAP:
        result = is_same_class ? test_runner_compare_maps(ctx, mode, stack, a, b) : false;
        break;
    case JS_CLASS_ARRAY_BUFFER:
    case JS_CLASS_SHARED_ARRAY_BUFFER:
        if (js_class_of(b) != JS_CLASS_ARRAY_BUFFER && js_class_of(b) != JS_CLASS_SHARED_ARRAY_BUFFER)
            return false;
        result = test_runner_compare_array_buffers(ctx, mode, a, b);
        break;
    case JS_CLASS_DATAVIEW:
        if (mode->is_node)
            result = is_same_class ? test_runner_compare_data_views(ctx, mode, stack, a, b) : false;
        break;
    case JS_CLASS_DATE:
        result = is_same_class ? test_runner_compare_dates(mode, a, b) : false;
        break;
    case JS_CLASS_REGEXP:
        result = is_same_class ? test_runner_compare_regexps(ctx, mode, a, b) : false;
        break;
    case JS_CLASS_ERROR:
        result = is_same_class ? test_runner_compare_errors(ctx, mode, stack, a, b) : false;
        break;
    case JS_CLASS_STRING:
        result = test_runner_compare_string_objects(ctx, mode, a, b);
        break;
    case JS_CLASS_NUMBER:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_BIG_INT:
        result = test_runner_compare_boxes(ctx, a, b);
        break;
    default:
        if (is_typed_array(js_class_of(a))) {
            result = is_same_class ? test_runner_compare_typed_arrays(ctx, mode, stack, a, b) : false;
        } else if (test_runner_is_function(ctx, a)) {
            result = false;
        } else {
            int temporal = js_class_of(a) < JS_CLASS_INIT_COUNT && js_class_of(b) < JS_CLASS_INIT_COUNT ? -1
                : Bun__Temporal__deepEquals(lk_peek(test_runner_value(a)), lk_peek(test_runner_value(b)));
            if (temporal >= 0)
                return temporal ? TEST_RUNNER_EQUAL : TEST_RUNNER_DIFFERENT;
            const BindgenClass *type = test_runner_class_of(test_runner_value(a)), *other = test_runner_class_of(test_runner_value(b));
            JSContext *realm = type ? NULL : test_runner_realm_of_global(ctx->rt, a);
            if (realm && lk_realm_default(realm) == realm)
                result = false;
            else if (js_class_of(a) >= JS_CLASS_INIT_COUNT && !lk_crypto_keys_equal(lk_peek(test_runner_value(a)), lk_peek(test_runner_value(b))))
                result = false;
            else if (type && other && type->type == other->type && (type->type == BINDGEN_TYPE_DOM_WRAPPER || type->type == BINDGEN_TYPE_AS_JSON))
                result = test_runner_compare_wrappers(ctx, mode, lk_peek(test_runner_value(a)), lk_peek(test_runner_value(b)));
        }
    }
    if (result == TEST_RUNNER_UNDECIDED && mode->is_node && (test_runner_is_opaque(a) || test_runner_is_opaque(b)))
        return false;
    return result;
}

/// The order makes no difference to two wrappers.
static bool test_runner_is_asked_both_ways(JSObject *a, JSObject *b)
{
    const BindgenClass *type = test_runner_class_of(test_runner_value(a)), *other = test_runner_class_of(test_runner_value(b));
    if (!type || !other || type->type != other->type)
        return true;
    return type->type != BINDGEN_TYPE_AS_JSON && type->type != BINDGEN_TYPE_DOM_WRAPPER;
}

/// `wellKnownConstructors` in lib/internal/util/comparisons.js of Node, of any realm.
static bool test_runner_is_well_known_constructor(JSValueConst v)
{
    const JSObject *object = test_runner_object(v);
    if (!object || js_class_of(object) != JS_CLASS_C_FUNCTION)
        return false;
    JSCFunctionType function = js_fields(object, cfunc).c_function;
    int magic = js_fields(object, cfunc).magic;
    return function.constructor_or_func == js_object_constructor || function.constructor_or_func == js_array_constructor
        || function.constructor_or_func == js_regexp_constructor || function.constructor_or_func == js_promise_constructor
        || function.constructor_or_func == js_string_constructor || function.constructor_or_func == js_symbol_constructor
        || function.constructor_or_func == js_bigint_constructor || function.constructor_or_func == js_boolean_constructor
        || function.constructor_or_func == js_number_constructor || function.constructor_or_func == js_date_constructor
        || function.constructor_or_func == js_array_buffer_constructor || function.constructor_or_func == js_dataview_constructor
        || function.constructor_magic == js_map_constructor || function.constructor_magic == js_typed_array_constructor
        || (function.constructor_magic == js_function_constructor && magic == JS_FUNC_NORMAL)
        || (function.constructor_magic == js_error_constructor && magic == JS_PLAIN_ERROR);
}

/// The rule of Node for constructors and prototypes. Who has the constructor is asked before a getter can change it, and of a
/// proxy after its trap for `get` ran.
static int test_runner_same_origin(JSContext *ctx, JSValueConst a, JSValueConst b)
{
    bool is_proxy = test_runner_has_class(a, JS_CLASS_PROXY);
    int has_own = is_proxy ? false : test_runner_has_own(ctx, a, JS_ATOM_constructor);
    if (has_own < 0)
        return TEST_RUNNER_THREW;
    JSValue constructor = JS_GetProperty(ctx, a, JS_ATOM_constructor);
    if (JS_IsException(constructor))
        return TEST_RUNNER_THREW;
    int is_shared = test_runner_is_well_known_constructor(constructor);
    if (!is_shared && (has_own || is_proxy) && JS_IsFunction(ctx, constructor)) {
        LkValue buffer = lk_node_buffer_constructor(ctx);
        if (buffer == LK_EMPTY) {
            JS_FreeValue(ctx, constructor);
            return TEST_RUNNER_THREW;
        }
        is_shared = lk_peek(constructor) == buffer;
    }
    if (!is_shared && !JS_IsUndefined(constructor)) {
        if (is_proxy)
            has_own = test_runner_has_own(ctx, a, JS_ATOM_constructor);
        is_shared = has_own < 0 ? TEST_RUNNER_THREW : !has_own;
    }
    if (is_shared < 0) {
        JS_FreeValue(ctx, constructor);
        return TEST_RUNNER_THREW;
    }
    if (is_shared)
        return test_runner_same_free(ctx, constructor, JS_GetProperty(ctx, b, JS_ATOM_constructor));
    JS_FreeValue(ctx, constructor);
    JSValue prototype = JS_GetPrototype(ctx, a);
    if (JS_IsException(prototype))
        return TEST_RUNNER_THREW;
    return test_runner_same_free(ctx, prototype, JS_GetPrototype(ctx, b));
}

/// The own element, or uninitialized for a hole, an accessor and past the end. The caller owns it.
static JSValue test_runner_element(JSContext *ctx, JSObject *array, uint32_t index)
{
    JSValue value;
    if (js_has_fast_elements(array))
        return js_get_fast_array_element(ctx, array, index, &value) ? value : JS_UNINITIALIZED;
    JSAtom name = JS_NewAtomUInt32(ctx, index);
    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    int found = test_runner_peek_own(ctx, array, name, &value);
    JS_FreeAtom(ctx, name);
    return found == TEST_RUNNER_DATA ? value : JS_UNINITIALIZED;
}

static int test_runner_compare_items(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b, uint32_t index)
{
    JSValue first = test_runner_element(ctx, a, index);
    if (JS_IsException(first))
        return TEST_RUNNER_THREW;
    JSValue second = test_runner_element(ctx, b, index);
    if (JS_IsException(second)) {
        JS_FreeValue(ctx, first);
        return TEST_RUNNER_THREW;
    }
    bool lacks_first = JS_IsUninitialized(first), lacks_second = JS_IsUninitialized(second);
    int same = TEST_RUNNER_UNDECIDED;
    if (mode->is_strict && (lacks_first || lacks_second))
        same = lacks_first && lacks_second;
    else if (!mode->is_strict && (lacks_first || lacks_second) && (JS_IsUndefined(first) || JS_IsUndefined(second)))
        same = true;
    if (same == TEST_RUNNER_UNDECIDED && mode->has_matchers) {
        if (lacks_first && test_runner_may_be_matcher(second))
            first = JS_GetPropertyUint32(ctx, test_runner_value(a), index);
        else if (lacks_second && test_runner_may_be_matcher(first))
            second = JS_GetPropertyUint32(ctx, test_runner_value(b), index);
        if (JS_IsException(first) || JS_IsException(second))
            same = TEST_RUNNER_THREW;
    }
    if (same == TEST_RUNNER_UNDECIDED)
        same = test_runner_compare(ctx, mode, stack, first, second, true);
    JS_FreeValue(ctx, first);
    JS_FreeValue(ctx, second);
    return same;
}

static int test_runner_compare_arrays(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    uint32_t length = test_runner_array_length(a), other_length = test_runner_array_length(b);
    if (length != other_length && (mode->is_strict || (mode->has_matchers && test_runner_is_vitest(ctx))))
        return false;
    int same = true;
    for (uint32_t i = 0; i < length && same > 0; i++)
        same = test_runner_compare_items(ctx, mode, stack, a, b, i);
    for (uint32_t i = length; i < other_length && same > 0; i++) {
        JSValue extra = test_runner_element(ctx, b, i);
        same = JS_IsException(extra) ? TEST_RUNNER_THREW : JS_IsUninitialized(extra) || JS_IsUndefined(extra);
        JS_FreeValue(ctx, extra);
    }
    if (same <= 0)
        return same;
    if (mode->is_node)
        return test_runner_compare_beside_indexes(ctx, mode, stack, a, b);
    return test_runner_compare_properties(ctx, mode, stack, a, b, true, JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY);
}

/// Whether the shape lists every property of the object and none of them runs code when it is read. Only those are then
/// compared, and not what the prototypes list.
static bool test_runner_is_plain(JSContext *ctx, JSObject *object)
{
    if (js_is_exotic(object) || js_class_of(object) == JS_CLASS_REGEXP || js_class_of(object) == JS_CLASS_ERROR || test_runner_is_function(ctx, object))
        return false;
    const JSOwnWalk walk = js_own_walk(object);
    for (int i = 0; i < js_own_walk_end(&walk); i++) {
        uint32_t index;
        JSAtom name = js_own_walk_name(&walk, i);
        if (name == JS_ATOM_NULL)
            continue;
        if ((js_own_walk_attributes(&walk, i) & JS_PROP_TMASK) != JS_PROP_NORMAL || name == JS_ATOM___proto__ || JS_AtomIsArrayIndex(ctx, &index, name))
            return false;
    }
    return true;
}

/// Collects what has to be compared before any of it is, because comparing runs code of the program. False if a name is missing.
static bool test_runner_pair_plain(JSContext *ctx, const TestRunnerMode *mode, JSObject *a, JSObject *b, TestRunnerValues *values)
{
    size_t paired = 0;
    const JSOwnWalk of_a = js_own_walk(a), of_b = js_own_walk(b);
    for (int i = 0; i < js_own_walk_end(&of_a); i++) {
        if (!test_runner_is_listed(ctx, &of_a, i))
            continue;
        JSValueConst value = js_own_walk_value(&of_a, i);
        JSPlace found;
        if (!js_find_own(ctx, b, js_own_walk_name(&of_a, i), &found) || !(found.attributes & JS_PROP_ENUMERABLE)) {
            if (!mode->is_strict && JS_IsUndefined(value))
                continue;
            return false;
        }
        paired += mode->is_strict || !JS_IsUndefined(js_place_get(b, found));
        test_runner_push_value(values, js_dup(value));
        test_runner_push_value(values, js_dup(js_place_get(b, found)));
    }
    for (int i = 0; i < js_own_walk_end(&of_b); i++) {
        if (!test_runner_is_listed(ctx, &of_b, i) || (!mode->is_strict && JS_IsUndefined(js_own_walk_value(&of_b, i))))
            continue;
        if (!paired)
            return false;
        paired--;
    }
    return true;
}

static int test_runner_compare_plain(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    TestRunnerValues values = { 0 };
    int same = test_runner_pair_plain(ctx, mode, a, b, &values);
    bool same_is_equal = !(mode->has_matchers && test_runner_has_testers(ctx));
    for (size_t i = 0; i < values.length && same > 0; i += 2)
        if (!same_is_equal || !js_same_value(ctx, values.items[i], values.items[i + 1]))
            same = test_runner_compare(ctx, mode, stack, values.items[i], values.items[i + 1], true);
    test_runner_values_free(ctx, &values);
    return same;
}

static int test_runner_compare_objects(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSObject *a, JSObject *b)
{
    JSValueConst first = test_runner_value(a), second = test_runner_value(b);
    if (mode->is_node) {
        int same = mode->skips_prototype ? true : test_runner_same_origin(ctx, first, second);
        if (same > 0)
            same = test_runner_same_tag(ctx, first, second);
        if (same <= 0)
            return same;
    }
    int decided = test_runner_compare_by_class(ctx, mode, stack, a, b);
    if (decided == TEST_RUNNER_UNDECIDED && test_runner_is_asked_both_ways(a, b))
        decided = test_runner_compare_by_class(ctx, mode, stack, b, a);
    if (decided != TEST_RUNNER_UNDECIDED)
        return decided;
    int is_array = js_is_array(ctx, first);
    int other_is_array = is_array < 0 ? is_array : js_is_array(ctx, second);
    if (other_is_array < 0)
        return TEST_RUNNER_THREW;
    if (is_array != other_is_array)
        return false;
    if (is_array && js_class_of(a) == JS_CLASS_ARRAY && js_class_of(b) == JS_CLASS_ARRAY)
        return test_runner_compare_arrays(ctx, mode, stack, a, b);
    if (mode->has_matchers && (test_runner_may_be_node(ctx, a) || test_runner_may_be_node(ctx, b))) {
        int same = test_runner_compare_nodes(ctx, a, b, mode->is_strict ? TEST_RUNNER_NODES_STRICT : TEST_RUNNER_NODES_EQUAL);
        if (same != TEST_RUNNER_UNDECIDED)
            return same;
    }
    if (mode->is_strict && !mode->is_node && !mode->skips_prototype) {
        int same = test_runner_same_class_name(ctx, a, b);
        if (same <= 0)
            return same;
    }
    if (test_runner_is_plain(ctx, a) && test_runner_is_plain(ctx, b))
        return test_runner_compare_plain(ctx, mode, stack, a, b);
    return test_runner_compare_properties(ctx, mode, stack, a, b, mode->is_node, TEST_RUNNER_ENUMERABLE);
}

/// `Bun__deepEquals`. An uninitialized value stands for a hole. `stack` has the objects that are being compared.
static int test_runner_compare(JSContext *ctx, const TestRunnerMode *mode, TestRunnerPairs *stack, JSValueConst a, JSValueConst b, bool is_tracked)
{
    if (lk_quadratic_work_is_too_deep(ctx->rt, &stack->stack_start)) {
        JS_ThrowStackOverflow(ctx);
        return TEST_RUNNER_THREW;
    }
    if (mode->has_matchers) {
        int matched = test_runner_match_either(ctx, a, b);
        if (matched == TEST_RUNNER_UNDECIDED && test_runner_has_testers(ctx))
            matched = test_runner_ask_testers(ctx, a, b);
        if (matched != TEST_RUNNER_UNDECIDED)
            return matched;
    }
    if (JS_IsUninitialized(a) || JS_IsUninitialized(b))
        return JS_IsUninitialized(a) && JS_IsUninitialized(b);
    if (js_same_value(ctx, a, b))
        return true;
    JSObject *first = test_runner_object(a), *second = test_runner_object(b);
    if (!first || !second)
        return false;
    for (size_t i = 0; i < stack->length; i++) {
        if (stack->items[i].first == first)
            return stack->items[i].second == second;
        if (stack->items[i].second == second)
            return false;
    }
    size_t length = stack->length;
    if (is_tracked)
        test_runner_push_pair(stack, first, second);
    int same = test_runner_compare_objects(ctx, mode, stack, first, second);
    stack->length = length;
    return same;
}

static bool test_runner_equal(JSContext *ctx, const TestRunnerMode *mode, LkValue a, LkValue b)
{
    TestRunnerPairs stack = { 0 };
    int same = test_runner_compare(ctx, mode, &stack, lk_decode(a), lk_decode(b), true);
    free(stack.items);
    return same == TEST_RUNNER_EQUAL;
}

bool JSC__JSValue__jestDeepEquals(LkValue value, LkValue other, JSContext *ctx)
{
    return test_runner_equal(ctx, &test_runner_to_equal, value, other);
}

bool JSC__JSValue__jestStrictDeepEquals(LkValue value, LkValue other, JSContext *ctx)
{
    return test_runner_equal(ctx, &test_runner_to_strict_equal, value, other);
}

bool JSC__JSValue__strictDeepEquals(LkValue value, LkValue other, JSContext *ctx)
{
    return test_runner_equal(ctx, &test_runner_bun_strict, value, other);
}

/// `assert.deepStrictEqual` and `util.isDeepStrictEqual`.
bool Bun__deepEqualsNodeStrict(LkValue value, LkValue other, JSContext *ctx)
{
    return test_runner_equal(ctx, &test_runner_node_strict, value, other);
}

bool Bun__deepEqualsNodeStrictSkipProto(LkValue value, LkValue other, JSContext *ctx)
{
    return test_runner_equal(ctx, &test_runner_node_strict_without_prototype, value, other);
}

/// `Bun.deepEquals(a, b, strict, skipPrototype)`.
LkValue functionBunDeepEquals(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc < 2) {
        JS_ThrowTypeError(ctx, "Bun.deepEquals() expects 2 values to compare");
        return LK_EMPTY;
    }
    const TestRunnerMode *mode = &test_runner_bun_equal;
    if (bindgen_argument(frame, 2) == LK_TRUE)
        mode = bindgen_argument(frame, 3) == LK_TRUE ? &test_runner_bun_strict_without_prototype : &test_runner_bun_strict;
    bool same = test_runner_equal(ctx, mode, frame->argv[0], frame->argv[1]);
    return JS_HasException(ctx) ? LK_EMPTY : lk_bool(same);
}

/// Pairs of a value and its pattern, each at most once, with the copy that `test_runner_replace_matched` makes.
typedef struct TestRunnerPairTable {
    struct {
        LkValue value;
        LkValue pattern;
        JSValue copy;
    } *items;
    size_t length;
    size_t capacity;
    uint32_t *buckets;
    size_t bucket_count;
} TestRunnerPairTable;

static size_t test_runner_bucket(const TestRunnerPairTable *table, LkValue value, LkValue pattern)
{
    size_t bucket = (((value >> 3) * 0x9e3779b97f4a7c15ull ^ (pattern >> 3)) * 0x9e3779b97f4a7c15ull >> 32) & (table->bucket_count - 1);
    for (;; bucket = (bucket + 1) & (table->bucket_count - 1)) {
        uint32_t entry = table->buckets[bucket];
        if (!entry || (table->items[entry - 1].value == value && table->items[entry - 1].pattern == pattern))
            return bucket;
    }
}

/// The place of the pair plus one, 0 if it is not there.
static size_t test_runner_find_pair(const TestRunnerPairTable *table, LkValue value, LkValue pattern)
{
    return table->bucket_count ? table->buckets[test_runner_bucket(table, value, pattern)] : 0;
}

/// Keeps both alive. False if the pair was there.
static bool test_runner_add_pair(TestRunnerPairTable *table, LkValue value, LkValue pattern)
{
    if (test_runner_find_pair(table, value, pattern))
        return false;
    if (table->length * 2 >= table->bucket_count) {
        table->bucket_count = table->bucket_count ? table->bucket_count * 2 : 32;
        free(table->buckets);
        table->buckets = calloc(table->bucket_count, sizeof(*table->buckets));
        if (!table->buckets)
            abort();
        for (size_t i = 0; i < table->length; i++)
            table->buckets[test_runner_bucket(table, table->items[i].value, table->items[i].pattern)] = i + 1;
    }
    table->items = test_runner_reserve(table->items, table->length, &table->capacity, sizeof(*table->items));
    table->buckets[test_runner_bucket(table, value, pattern)] = table->length + 1;
    lk_dup(value);
    lk_dup(pattern);
    table->items[table->length].value = value;
    table->items[table->length].pattern = pattern;
    table->items[table->length++].copy = JS_UNDEFINED;
    return true;
}

static void test_runner_pair_table_free(JSContext *ctx, TestRunnerPairTable *table)
{
    for (size_t i = 0; i < table->length; i++) {
        JS_FreeValue(ctx, lk_decode(table->items[i].value));
        JS_FreeValue(ctx, lk_decode(table->items[i].pattern));
        JS_FreeValue(ctx, table->items[i].copy);
    }
    free(table->items);
    free(table->buckets);
}

/// A property that was compared. If `value` is the matcher that it matched, `pattern_of_value` is undefined.
typedef struct TestRunnerRecord {
    JSAtom name;
    LkValue holder;
    LkValue pattern;
    LkValue value;
    LkValue pattern_of_value;
} TestRunnerRecord;

typedef struct TestRunnerMatching {
    bool has_matchers;
    /// Inside of `expect.objectContaining()`, where nested objects have to be equal.
    bool is_containing;
    bool records;
    TestRunnerPairTable seen;
    TestRunnerRecord *recorded;
    size_t recorded_length;
    size_t recorded_capacity;
} TestRunnerMatching;

static void test_runner_record(JSContext *ctx, TestRunnerMatching *state, JSValueConst holder, JSValueConst pattern, JSAtom name, JSValueConst value, JSValueConst pattern_of_value)
{
    if (!state->records)
        return;
    state->recorded = test_runner_reserve(state->recorded, state->recorded_length, &state->recorded_capacity, sizeof(*state->recorded));
    state->recorded[state->recorded_length++] = (TestRunnerRecord){
        .name = JS_DupAtom(ctx, name),
        .holder = lk_peek(js_dup(holder)),
        .pattern = lk_peek(js_dup(pattern)),
        .value = lk_peek(js_dup(value)),
        .pattern_of_value = lk_peek(js_dup(pattern_of_value)),
    };
}

static void test_runner_matching_free(JSContext *ctx, TestRunnerMatching *state)
{
    for (size_t i = 0; i < state->recorded_length; i++) {
        const TestRunnerRecord *record = &state->recorded[i];
        JS_FreeAtom(ctx, record->name);
        JS_FreeValue(ctx, lk_decode(record->holder));
        JS_FreeValue(ctx, lk_decode(record->pattern));
        JS_FreeValue(ctx, lk_decode(record->value));
        JS_FreeValue(ctx, lk_decode(record->pattern_of_value));
    }
    free(state->recorded);
    test_runner_pair_table_free(ctx, &state->seen);
}

/// `hasPropertyInObject` of Jest, but it stops at the `Object.prototype` of any realm.
static int test_runner_has_below_object_prototype(JSContext *ctx, JSValueConst object, JSAtom name)
{
    JSValue current = js_dup(object);
    for (int depth = 0; JS_IsObject(current) && !test_runner_realm_of_object_prototype(ctx->rt, JS_VALUE_GET_OBJ(current)); depth++) {
        int has = depth > TEST_RUNNER_LONGEST_CHAIN ? -1 : test_runner_has_own(ctx, current, name);
        if (depth > TEST_RUNNER_LONGEST_CHAIN)
            JS_ThrowStackOverflow(ctx);
        if (has) {
            JS_FreeValue(ctx, current);
            return has;
        }
        current = JS_GetPrototypeFree(ctx, current);
    }
    int result = JS_IsException(current) ? -1 : 0;
    JS_FreeValue(ctx, current);
    return result;
}

static int test_runner_match_object(JSContext *ctx, TestRunnerMatching *state, JSValueConst object, JSValueConst pattern);

static int test_runner_match_values(JSContext *ctx, TestRunnerMatching *state, JSValueConst object, JSValueConst pattern, JSAtom name, JSValueConst value, JSValueConst expected)
{
    if (state->has_matchers) {
        int matched = test_runner_match_either(ctx, value, expected);
        if (matched == TEST_RUNNER_EQUAL && test_runner_may_be_matcher(expected))
            test_runner_record(ctx, state, object, pattern, name, expected, JS_UNDEFINED);
        if (matched != TEST_RUNNER_UNDECIDED)
            return matched;
    }
    if (JS_IsObject(expected) && JS_IsObject(value)) {
        if (state->has_matchers && state->is_containing) {
            TestRunnerPairs stack = { 0 };
            int same = test_runner_compare(ctx, &test_runner_to_equal, &stack, value, expected, true);
            free(stack.items);
            return same;
        }
        test_runner_record(ctx, state, object, pattern, name, value, expected);
        if (!test_runner_add_pair(&state->seen, lk_peek(value), lk_peek(expected)))
            return true;
        return test_runner_match_object(ctx, state, value, expected);
    }
    if (state->has_matchers && test_runner_has_testers(ctx)) {
        int verdict = test_runner_ask_testers(ctx, value, expected);
        if (verdict != TEST_RUNNER_UNDECIDED)
            return verdict;
    }
    return js_same_value(ctx, value, expected);
}

static int test_runner_match_property(JSContext *ctx, TestRunnerMatching *state, JSValueConst object, JSValueConst pattern, JSAtom name)
{
    if (name == JS_ATOM___proto__ && !state->is_containing) {
        int is_own = test_runner_has_own(ctx, pattern, name);
        int has = is_own > 0 ? test_runner_has_below_object_prototype(ctx, object, name) : is_own;
        if (is_own < 0 || (is_own && has <= 0))
            return has;
    }
    JSValue value, expected;
    int has = test_runner_get_if_exists(ctx, object, name, &value);
    if (has <= 0)
        return has;
    if (JS_AtomGetKind(ctx, name) == JS_ATOM_KIND_PRIVATE)
        test_runner_get_if_exists(ctx, pattern, name, &expected);
    else
        expected = JS_GetProperty(ctx, pattern, name);
    if (JS_IsException(expected)) {
        JS_FreeValue(ctx, value);
        return TEST_RUNNER_THREW;
    }
    int matched = test_runner_match_values(ctx, state, object, pattern, name, value, expected);
    JS_FreeValue(ctx, value);
    JS_FreeValue(ctx, expected);
    return matched;
}

static uint32_t test_runner_length_if_array(JSValueConst v)
{
    return JS_IsArray(v) ? test_runner_array_length(JS_VALUE_GET_OBJ(v)) : 0;
}

#define TEST_RUNNER_PATTERN_NAMES (TEST_RUNNER_ENUMERABLE | JS_GPN_PRIVATE_MASK)

/// Arrays have to have the same length and as many names. `wants_array`: the private one of `Array.prototype` is among those of
/// the pattern.
static int test_runner_same_array_size(JSContext *ctx, JSValueConst object, JSValueConst pattern, const TestRunnerNames *names, bool wants_array)
{
    int is_array = js_is_array(ctx, object);
    if (is_array > 0)
        is_array = js_is_array(ctx, pattern);
    if (is_array <= 0)
        return is_array < 0 ? TEST_RUNNER_THREW : true;
    if (test_runner_length_if_array(object) != test_runner_length_if_array(pattern))
        return false;
    TestRunnerNames own = { 0 };
    bool has_array_prototype = false;
    int same = TEST_RUNNER_THREW;
    if (test_runner_list_chain(ctx, object, TEST_RUNNER_PATTERN_NAMES, &own, &has_array_prototype) == 0)
        same = own.length + has_array_prototype == names->length + wants_array;
    test_runner_names_free(ctx, &own);
    return same;
}

/// `Bun__deepMatch`. In JavaScriptCore an `Array.prototype` has an enumerable private name, so a pattern that inherits from
/// one matches only what does so too, and a proxy hides that on either side.
static int test_runner_match_object(JSContext *ctx, TestRunnerMatching *state, JSValueConst object, JSValueConst pattern)
{
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return TEST_RUNNER_THREW;
    }
    if (state->has_matchers && !state->is_containing && test_runner_has_testers(ctx)) {
        int verdict = test_runner_ask_testers(ctx, object, pattern);
        if (verdict != TEST_RUNNER_UNDECIDED)
            return verdict;
    }
    JSObject *first = JS_VALUE_GET_OBJ(object), *second = JS_VALUE_GET_OBJ(pattern);
    if (first == second)
        return true;
    if (state->has_matchers && test_runner_may_be_node(ctx, first) && test_runner_may_be_node(ctx, second)) {
        int same = test_runner_compare_nodes(ctx, first, second, TEST_RUNNER_NODES_MATCH);
        if (same != TEST_RUNNER_UNDECIDED)
            return same;
    }
    TestRunnerNames names = { 0 };
    bool wants_array = false;
    int matched = TEST_RUNNER_THREW;
    if (test_runner_list_chain(ctx, pattern, TEST_RUNNER_PATTERN_NAMES, &names, &wants_array) == 0)
        matched = test_runner_same_array_size(ctx, object, pattern, &names, wants_array);
    for (size_t i = 0; i < names.length && matched > 0; i++)
        matched = test_runner_match_property(ctx, state, object, pattern, names.items[i]);
    if (matched > 0 && wants_array)
        matched = test_runner_inherits_array_prototype(ctx->rt, second) && test_runner_inherits_array_prototype(ctx->rt, first);
    test_runner_names_free(ctx, &names);
    return matched;
}

static int test_runner_contains_object(JSContext *ctx, JSValueConst received, JSValueConst pattern)
{
    TestRunnerMatching state = { .has_matchers = true, .is_containing = true };
    int matched = test_runner_match_object(ctx, &state, received, pattern);
    test_runner_matching_free(ctx, &state);
    return matched;
}

/// `Bun.deepMatch(subset, object)`.
LkValue functionBunDeepMatch(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc < 2) {
        JS_ThrowTypeError(ctx, "Bun.deepMatch() expects 2 values to compare");
        return LK_EMPTY;
    }
    if (!bindgen_is_object(frame->argv[0]) || !bindgen_is_object(frame->argv[1])) {
        JS_ThrowTypeError(ctx, "Bun.deepMatch() expects 2 objects to compare");
        return LK_EMPTY;
    }
    TestRunnerMatching state = { 0 };
    int matched = test_runner_match_object(ctx, &state, lk_decode(frame->argv[1]), lk_decode(frame->argv[0]));
    test_runner_matching_free(ctx, &state);
    return matched < 0 ? LK_EMPTY : lk_bool(matched);
}

/// Undefined if the object is neither a plain one nor an array.
static JSValue test_runner_shallow_copy(JSContext *ctx, JSValueConst object)
{
    JSObject *source = JS_VALUE_GET_OBJ(object);
    JSValue copy;
    if (js_class_of(source) == JS_CLASS_ARRAY)
        copy = JS_NewArray(ctx);
    else if (js_class_of(source) == JS_CLASS_OBJECT)
        copy = JS_NewObjectProto(ctx, js_proto_of(source) ? test_runner_value(js_proto_of(source)) : JS_NULL);
    else
        return JS_UNDEFINED;
    if (JS_IsException(copy))
        return copy;
    TestRunnerNames names = { 0 };
    int result = test_runner_list_own(ctx, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK, &names);
    for (size_t i = 0; i < names.length && result >= 0; i++) {
        if (js_class_of(source) == JS_CLASS_ARRAY && names.items[i] == JS_ATOM_length)
            continue;
        JSPropertyDescriptor found;
        result = JS_GetOwnProperty(ctx, &found, object, names.items[i]);
        if (result <= 0)
            continue;
        int flags = JS_PROP_CONFIGURABLE | JS_PROP_HAS_CONFIGURABLE | (found.flags & JS_PROP_ENUMERABLE) | JS_PROP_HAS_ENUMERABLE;
        if (found.flags & JS_PROP_GETSET)
            flags |= JS_PROP_HAS_GET | JS_PROP_HAS_SET;
        else
            flags |= JS_PROP_HAS_VALUE | JS_PROP_WRITABLE | JS_PROP_HAS_WRITABLE;
        result = JS_DefineProperty(ctx, copy, names.items[i], found.value, found.getter, found.setter, flags);
        js_free_desc(ctx, &found);
    }
    test_runner_names_free(ctx, &names);
    if (result >= 0 && js_class_of(source) == JS_CLASS_ARRAY)
        result = JS_SetProperty(ctx, copy, JS_ATOM_length, js_uint32(test_runner_array_length(source)));
    if (result >= 0)
        return copy;
    JS_FreeValue(ctx, copy);
    return JS_EXCEPTION;
}

/// The pairs that hold a matched matcher, and those that lead to one. It repeats because of cycles.
static void test_runner_find_changed(const TestRunnerMatching *state, TestRunnerPairTable *changed)
{
    for (size_t i = 0; i < state->recorded_length; i++)
        if (state->recorded[i].pattern_of_value == LK_UNDEFINED)
            test_runner_add_pair(changed, state->recorded[i].holder, state->recorded[i].pattern);
    for (bool grows = true; grows;) {
        grows = false;
        for (size_t i = state->recorded_length; i-- > 0;) {
            const TestRunnerRecord *record = &state->recorded[i];
            if (record->pattern_of_value != LK_UNDEFINED && test_runner_find_pair(changed, record->value, record->pattern_of_value)
                && test_runner_add_pair(changed, record->holder, record->pattern))
                grows = true;
        }
    }
}

/// `root` with its matched properties replaced by the matchers. Only what changes is copied. The caller owns the result.
static JSValue test_runner_replace_matched(JSContext *ctx, const TestRunnerMatching *state, LkValue root, LkValue pattern)
{
    TestRunnerPairTable changed = { 0 };
    test_runner_find_changed(state, &changed);
    bool threw = false;
    for (size_t i = 0; i < changed.length && !threw; i++) {
        JSValue copy = test_runner_shallow_copy(ctx, lk_decode(changed.items[i].value));
        threw = JS_IsException(copy);
        if (!threw)
            changed.items[i].copy = copy;
    }
    for (size_t i = 0; i < state->recorded_length && !threw; i++) {
        const TestRunnerRecord *record = &state->recorded[i];
        size_t holder = test_runner_find_pair(&changed, record->holder, record->pattern);
        if (!holder || JS_IsUndefined(changed.items[holder - 1].copy))
            continue;
        JSValueConst value = lk_decode(record->value);
        if (record->pattern_of_value != LK_UNDEFINED) {
            size_t nested = test_runner_find_pair(&changed, record->value, record->pattern_of_value);
            if (!nested || JS_IsUndefined(changed.items[nested - 1].copy))
                continue;
            value = changed.items[nested - 1].copy;
        }
        threw = JS_DefinePropertyValue(ctx, changed.items[holder - 1].copy, record->name, js_dup(value), JS_PROP_C_W_E) < 0;
    }
    size_t place = test_runner_find_pair(&changed, root, pattern);
    JSValue result = JS_EXCEPTION;
    if (!threw)
        result = place && !JS_IsUndefined(changed.items[place - 1].copy) ? js_dup(changed.items[place - 1].copy) : lk_dup(root);
    test_runner_pair_table_free(ctx, &changed);
    return result;
}

bool JSC__JSValue__jestDeepMatch(LkValue value, LkValue subset, JSContext *ctx, bool replace_when, LkValue *shown)
{
    TestRunnerMatching state = { .has_matchers = true, .records = shown != NULL };
    int matched = test_runner_match_object(ctx, &state, lk_decode(value), lk_decode(subset));
    if (matched >= 0 && shown) {
        JSValue replaced = matched == replace_when ? test_runner_replace_matched(ctx, &state, value, subset) : lk_dup(value);
        if (JS_IsException(replaced))
            matched = TEST_RUNNER_THREW;
        else
            *shown = lk_own(ctx, replaced);
    }
    test_runner_matching_free(ctx, &state);
    return matched == TEST_RUNNER_EQUAL;
}

bool JSC__JSValue__toMatch(LkValue regexp, JSContext *ctx, LkValue value)
{
    if (!test_runner_has_class(lk_decode(regexp), JS_CLASS_REGEXP) || !JS_IsString(lk_decode(value)))
        return false;
    return test_runner_regexp_matches(ctx, lk_decode(regexp), lk_decode(value)) == TEST_RUNNER_EQUAL;
}

/// Whether `object` is that built-in function of this realm, whatever the program did to its properties.
static bool test_runner_is_intrinsic(JSContext *ctx, const JSObject *object, JSCFunctionType function)
{
    return js_class_of(object) == JS_CLASS_C_FUNCTION && js_fields(object, cfunc).realm == ctx && js_fields(object, cfunc).c_function.generic == function.generic;
}

/// Whether `constructor` is what the prototype of the class has as its `constructor`.
static int test_runner_is_constructor_of(JSContext *ctx, JSClassID id, LkValue constructor)
{
    JSValue value;
    if (test_runner_get_if_exists(ctx, ctx->class_proto[id], JS_ATOM_constructor, &value) < 0)
        return TEST_RUNNER_THREW;
    bool is_same = lk_peek(value) == constructor;
    JS_FreeValue(ctx, value);
    return is_same;
}

int8_t AsymmetricMatcherConstructorType__fromJS(JSContext *ctx, LkValue value)
{
    static const struct {
        JSClassID id;
        int8_t type;
    } looked_up[] = {
        { JS_CLASS_STRING, TEST_RUNNER_OF_STRING },
        { JS_CLASS_SYMBOL, TEST_RUNNER_OF_SYMBOL },
        { JS_CLASS_BIG_INT, TEST_RUNNER_OF_BIGINT },
    };
    const JSObject *object = test_runner_object(lk_decode(value));
    if (!object)
        return 0;
    if (test_runner_is_intrinsic(ctx, object, (JSCFunctionType){ .constructor_or_func = js_number_constructor }))
        return TEST_RUNNER_OF_NUMBER;
    if (test_runner_is_intrinsic(ctx, object, (JSCFunctionType){ .constructor_or_func = js_boolean_constructor }))
        return TEST_RUNNER_OF_BOOLEAN;
    for (size_t i = 0; i < countof(looked_up); i++) {
        int is_same = test_runner_is_constructor_of(ctx, looked_up[i].id, value);
        if (is_same)
            return is_same < 0 ? -1 : looked_up[i].type;
    }
    if (value == lk_peek(ctx->promise_ctor))
        return TEST_RUNNER_OF_PROMISE;
    if (value == lk_peek(ctx->array_ctor))
        return TEST_RUNNER_OF_ARRAY;
    if (test_runner_is_intrinsic(ctx, object, (JSCFunctionType){ .constructor_or_func = js_object_constructor }))
        return TEST_RUNNER_OF_OBJECT;
    return TEST_RUNNER_OF_INSTANCE;
}

/// `new RegExp(source)`, whatever the program did to `RegExp`.
static JSValue test_runner_new_regexp(JSContext *ctx, JSValueConst source)
{
    JSValue pattern = JS_ToString(ctx, source);
    if (JS_IsException(pattern))
        return pattern;
    JSValue code = js_compile_regexp(ctx, pattern, JS_UNDEFINED);
    if (JS_IsException(code)) {
        JS_FreeValue(ctx, pattern);
        return code;
    }
    return js_regexp_constructor_internal(ctx, JS_UNDEFINED, pattern, code);
}

LkValue ExpectStringMatching__compile(JSContext *ctx, LkValue source)
{
    return lk_own(ctx, test_runner_new_regexp(ctx, lk_decode(source)));
}

/// A native function that knows a function of the program: a matcher of `expect.extend()`. `new` refuses it.
LkValue Bun__JSWrappingFunction__create(JSContext *ctx, const BunString *name, LkHostFunction *function, LkValue wrapped)
{
    JSValue text = lk_from_bun(ctx, name);
    if (JS_IsException(text))
        return LK_EMPTY;
    JSValue wrapper = lk_new_host_function(ctx, "", 0, function, false);
    if (JS_IsException(wrapper)) {
        JS_FreeValue(ctx, text);
        return LK_EMPTY;
    }
    if (JS_DefinePropertyValue(ctx, wrapper, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0
        || JS_SetPrototype(ctx, wrapper, ctx->class_proto[JS_CLASS_OBJECT]) < 0
        || JS_DefinePropertyValue(ctx, wrapper, test_runner_atoms(ctx)->wrapped_function, lk_dup(wrapped), 0) < 0) {
        JS_FreeValue(ctx, wrapper);
        return LK_EMPTY;
    }
    return lk_own(ctx, wrapper);
}

/// LK_EMPTY if `value` was not made by `Bun__JSWrappingFunction__create`.
LkValue Bun__JSWrappingFunction__getWrappedFunction(LkValue value, JSContext *ctx)
{
    JSObject *object = test_runner_object(lk_decode(value));
    JSValue wrapped;
    if (!object || test_runner_peek_own(ctx, object, test_runner_atoms(ctx)->wrapped_function, &wrapped) != TEST_RUNNER_DATA)
        return LK_EMPTY;
    return lk_own(ctx, wrapped);
}

LkValue ExpectMatcherUtils__getSingleton(JSContext *ctx)
{
    TestRunnerRealm *realm = test_runner_realm(ctx);
    if (!JS_IsObject(WriteBarrier_get(&realm->matcher_utils))) {
        LkValue made = ExpectMatcherUtils_createSigleton(lk_realm_default(ctx));
        if (made == LK_EMPTY)
            return LK_EMPTY;
        WriteBarrier_setOwned(ctx->rt, &realm->matcher_utils, lk_realm_default(ctx), lk_dup(made));
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(&realm->matcher_utils)));
}

LkValue Expect__getPrototype(JSContext *ctx)
{
    return bindgen_prototype(ctx, &bindgen_class_Expect);
}

LkValue ExpectStatic__getPrototype(JSContext *ctx)
{
    return bindgen_prototype(ctx, &bindgen_class_ExpectStatic);
}

/// The exports of `bun:test` that all files share. If making them throws, the next call gets an empty object.
LkValue Bun__Jest__testModuleObject(JSContext *ctx)
{
    TestRunnerRealm *realm = test_runner_realm(ctx);
    if (!JS_IsObject(WriteBarrier_get(&realm->module))) {
        LkValue made = Bun__Jest__createTestModuleObject(lk_realm_default(ctx));
        if (made == LK_EMPTY) {
            JSValue thrown = JS_GetException(ctx);
            JSValue empty = JS_NewObject(ctx);
            if (JS_IsException(empty))
                JS_FreeValue(ctx, JS_GetException(ctx));
            else
                WriteBarrier_setOwned(ctx->rt, &realm->module, lk_realm_default(ctx), empty);
            JS_Throw(ctx, thrown);
            return LK_EMPTY;
        }
        WriteBarrier_setOwned(ctx->rt, &realm->module, lk_realm_default(ctx), lk_dup(made));
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(&realm->module)));
}

LkValue Bun__Jest__vitestModuleObject(JSContext *ctx)
{
    TestRunnerRealm *realm = test_runner_realm(ctx);
    if (!JS_IsObject(WriteBarrier_get(&realm->vitest_module))) {
        LkValue made = Bun__Jest__createVitestModuleObject(lk_realm_default(ctx));
        if (made == LK_EMPTY)
            return LK_EMPTY;
        WriteBarrier_setOwned(ctx->rt, &realm->vitest_module, lk_realm_default(ctx), lk_dup(made));
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(&realm->vitest_module)));
}

/// `import "bun:test"`. Its named exports are the properties of this object.
LkValue lk_native_module_BunTest(JSContext *ctx)
{
    return Bun__Jest__testModuleObject(ctx);
}

/// `import "vitest"` under `bun test`.
LkValue lk_native_module_BunTestVitest(JSContext *ctx)
{
    return Bun__Jest__vitestModuleObject(ctx);
}

/// What `Bun.jest(filename)` answers, for `require("bun:test")`. The caller owns the value.
JSValue lk_test_module(JSContext *ctx, JSValueConst filename)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue argument = lk_peek(filename);
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = &argument };
    JSValue module = lk_dup(bindgen_Jest_jsJest(ctx, &frame));
    lk_scope_close(runtime, mark);
    return module;
}

bool Bun__JSValue__isFromRetiredTestIsolationRealm(LkValue value)
{
    JSObject *object = test_runner_object(lk_decode(value));
    JSContext *realm = object ? test_runner_realm_of(lk_thread_runtime->rt, object) : NULL;
    return realm && lk_context(realm) && lk_realm_is_retired(realm);
}

enum {
    TEST_RUNNER_CALLBACK,
    TEST_RUNNER_DEFERRED,
    TEST_RUNNER_REACTION_SIZE,
};

/// Calls the function with what the promise settled with, and the `ExpectDeferred`.
static LkValue test_runner_settled(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst reaction = lk_decode(bindgen_argument(frame, 1));
    LkValue callback = lk_own(ctx, JS_GetPropertyUint32(ctx, reaction, TEST_RUNNER_CALLBACK));
    LkValue arguments[] = { bindgen_argument(frame, 0), lk_own(ctx, JS_GetPropertyUint32(ctx, reaction, TEST_RUNNER_DEFERRED)) };
    return lk_call(ctx, callback, LK_UNDEFINED, 2, arguments);
}

void ExpectDeferred__callWhenSettled(JSContext *ctx, LkValue promise, LkValue function, LkValue deferred)
{
    JSValue held[TEST_RUNNER_REACTION_SIZE] = { [TEST_RUNNER_CALLBACK] = lk_dup(function), [TEST_RUNNER_DEFERRED] = lk_dup(deferred) };
    LkValue reaction = lk_own(ctx, JS_NewArrayFrom(ctx, countof(held), held));
    if (reaction != LK_EMPTY)
        JSC__JSValue___then(promise, ctx, reaction, test_runner_settled, test_runner_settled);
}

/// `promise.then(onFulfilled)` without `Promise.prototype`, which the program can change.
LkValue ExpectDeferred__then(JSContext *ctx, LkValue promise, LkValue on_fulfilled)
{
    return lk_own(ctx, JS_PromiseThen(ctx, lk_decode(promise), lk_decode(on_fulfilled), JS_UNDEFINED));
}

LkValue ExpectDeferred__takeThrown(JSContext *ctx)
{
    if (!JS_HasException(ctx) || !JS_IsObject(js_exception_get(ctx->rt)))
        return LK_EMPTY;
    if (!bindgen_is_instance(lk_peek(js_exception_get(ctx->rt)), &bindgen_class_ExpectDeferred))
        return LK_EMPTY;
    return lk_own(ctx, JS_GetException(ctx));
}

bool ExpectDeferred__isHandled(LkValue promise)
{
    const JSPromiseData *data = js_promise_of(lk_decode(promise));
    return data->is_handled;
}

void ExpectDeferred__setCauseIfNone(JSContext *ctx, LkValue error, LkValue cause)
{
    if (!bindgen_is_object(error))
        return;
    JSValue existing = JS_GetProperty(ctx, lk_decode(error), JS_ATOM_cause);
    if (JS_IsUndefined(existing) || JS_IsNull(existing))
        JS_SetPropertyInternal(ctx, lk_decode(error), JS_ATOM_cause, lk_dup(cause), 0);
    JS_FreeValue(ctx, existing);
    test_runner_swallow(ctx);
}

/// `Kind` in src/runtime/test_runner/pretty_format.rs.
enum {
    TEST_RUNNER_KIND_OBJECT,
    TEST_RUNNER_KIND_ARGUMENTS,
    TEST_RUNNER_KIND_LIST,
    TEST_RUNNER_KIND_MAP,
    TEST_RUNNER_KIND_SET,
    TEST_RUNNER_KIND_WEAK_MAP,
    TEST_RUNNER_KIND_WEAK_SET,
    TEST_RUNNER_KIND_DATE,
    TEST_RUNNER_KIND_ERROR,
    TEST_RUNNER_KIND_REGEXP,
    TEST_RUNNER_KIND_FUNCTION,
    TEST_RUNNER_KIND_SYMBOL,
    TEST_RUNNER_KIND_PROMISE,
};

/// What `Object.prototype.toString` gives. The first is asked for by its place, and the first four are what Vitest shortens.
static const struct {
    const char *text;
    uint8_t kind;
} test_runner_tags[] = {
    { "[object Object]", TEST_RUNNER_KIND_OBJECT },
    { "[object Array]", TEST_RUNNER_KIND_LIST },
    { "[object Map]", TEST_RUNNER_KIND_MAP },
    { "[object Set]", TEST_RUNNER_KIND_SET },
    { "[object Date]", TEST_RUNNER_KIND_DATE },
    { "[object Error]", TEST_RUNNER_KIND_ERROR },
    { "[object RegExp]", TEST_RUNNER_KIND_REGEXP },
    { "[object Arguments]", TEST_RUNNER_KIND_ARGUMENTS },
    { "[object WeakMap]", TEST_RUNNER_KIND_WEAK_MAP },
    { "[object WeakSet]", TEST_RUNNER_KIND_WEAK_SET },
    { "[object Function]", TEST_RUNNER_KIND_FUNCTION },
    { "[object GeneratorFunction]", TEST_RUNNER_KIND_FUNCTION },
    { "[object Symbol]", TEST_RUNNER_KIND_SYMBOL },
    { "[object Promise]", TEST_RUNNER_KIND_PROMISE },
    { "[object ArrayBuffer]", TEST_RUNNER_KIND_LIST },
    { "[object DataView]", TEST_RUNNER_KIND_LIST },
    { "[object Float32Array]", TEST_RUNNER_KIND_LIST },
    { "[object Float64Array]", TEST_RUNNER_KIND_LIST },
    { "[object Int8Array]", TEST_RUNNER_KIND_LIST },
    { "[object Int16Array]", TEST_RUNNER_KIND_LIST },
    { "[object Int32Array]", TEST_RUNNER_KIND_LIST },
    { "[object Uint8Array]", TEST_RUNNER_KIND_LIST },
    { "[object Uint8ClampedArray]", TEST_RUNNER_KIND_LIST },
    { "[object Uint16Array]", TEST_RUNNER_KIND_LIST },
    { "[object Uint32Array]", TEST_RUNNER_KIND_LIST },
};

#define TEST_RUNNER_SHORTENED_TAGS 4
#define TEST_RUNNER_MOST_PROXIES 1000

/// The place in `test_runner_tags`, or its size. -1: it threw.
static int test_runner_tag_of(JSContext *ctx, LkValue value)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue text = lk_own(ctx, js_object_toString(ctx, lk_decode(value), 0, NULL));
    LkStringView view;
    int tag = -1;
    if (text != LK_EMPTY && lk_view(ctx, lk_decode(text), &view))
        for (tag = 0; tag < countof(test_runner_tags); tag++)
            if (!view.is_16_bit && view.length == strlen(test_runner_tags[tag].text) && !memcmp(view.characters, test_runner_tags[tag].text, view.length))
                break;
    lk_scope_close(runtime, mark);
    return tag;
}

/// `object instanceof Error`. A chain that traps never end is a RangeError, as in V8.
static uint8_t test_runner_kind_by_prototype(JSContext *ctx, LkValue object)
{
    JSValue current = lk_dup(object);
    int proxies = 0;
    while (JS_IsObject(current)) {
        if (js_class_of(JS_VALUE_GET_OBJ(current)) == JS_CLASS_PROXY && ++proxies > TEST_RUNNER_MOST_PROXIES) {
            JS_FreeValue(ctx, current);
            JS_ThrowStackOverflow(ctx);
            return TEST_RUNNER_KIND_OBJECT;
        }
        current = JS_GetPrototypeFree(ctx, current);
        if (JS_IsObject(current) && js_strict_eq(ctx, current, ctx->class_proto[JS_CLASS_ERROR])) {
            JS_FreeValue(ctx, current);
            return TEST_RUNNER_KIND_ERROR;
        }
    }
    JS_FreeValue(ctx, current);
    return TEST_RUNNER_KIND_OBJECT;
}

uint8_t SnapshotFormat__kindOf(JSContext *ctx, LkValue object)
{
    int tag = test_runner_tag_of(ctx, object);
    if (tag < 0)
        return TEST_RUNNER_KIND_OBJECT;
    if (tag > 0 && tag < countof(test_runner_tags))
        return test_runner_tags[tag].kind;
    return test_runner_kind_by_prototype(ctx, object);
}

bool SnapshotFormat__isShortenedByWidth(JSContext *ctx, LkValue value)
{
    int tag = test_runner_tag_of(ctx, value);
    return tag >= 0 && tag < TEST_RUNNER_SHORTENED_TAGS;
}

static double test_runner_big_to_double(JSContext *ctx, JSValueConst v)
{
    if (JS_VALUE_GET_TAG(v) == JS_TAG_SHORT_BIG_INT)
        return JS_VALUE_GET_SHORT_BIG_INT(v);
    return js_bigint_to_float64(ctx, JS_VALUE_GET_PTR(v));
}

double SnapshotFormat__toNumber(JSContext *ctx, LkValue value)
{
    JSValue numeric = JS_ToNumeric(ctx, lk_decode(value));
    if (JS_IsException(numeric))
        return 0;
    double number = JS_IsBigInt(numeric) ? test_runner_big_to_double(ctx, numeric) : test_runner_number(numeric);
    JS_FreeValue(ctx, numeric);
    return number;
}

typedef bool TestRunnerEach(void *context, LkValue first, LkValue second);

typedef struct TestRunnerKey {
    JSAtom atom;
    JSValue text;
} TestRunnerKey;

static int test_runner_order_keys(const void *a, const void *b)
{
    const TestRunnerKey *first = a, *second = b;
    return js_string_compare(JS_VALUE_GET_STRING(first->text), JS_VALUE_GET_STRING(second->text));
}

/// Puts the symbols behind the strings, and the strings in order if asked to.
static bool test_runner_arrange(JSContext *ctx, TestRunnerNames *names, bool is_sorted)
{
    TestRunnerNames arranged = { 0 };
    for (int wants_symbols = 0; wants_symbols < 2; wants_symbols++)
        for (size_t i = 0; i < names->length; i++)
            if ((JS_AtomGetKind(ctx, names->items[i]) != JS_ATOM_KIND_STRING) == wants_symbols)
                test_runner_push_name(ctx, &arranged, names->items[i]);
    test_runner_names_free(ctx, names);
    *names = arranged;
    size_t count = 0;
    while (count < names->length && JS_AtomGetKind(ctx, names->items[count]) == JS_ATOM_KIND_STRING)
        count++;
    if (!is_sorted || count < 2)
        return true;
    TestRunnerKey *keys = calloc(count, sizeof(*keys));
    if (!keys)
        abort();
    size_t made = 0;
    for (; made < count; made++) {
        keys[made] = (TestRunnerKey){ names->items[made], JS_AtomToString(ctx, names->items[made]) };
        if (JS_IsException(keys[made].text))
            break;
    }
    bool is_complete = made == count;
    if (is_complete)
        qsort(keys, count, sizeof(*keys), test_runner_order_keys);
    for (size_t i = 0; i < made; i++) {
        if (is_complete)
            names->items[i] = keys[i].atom;
        JS_FreeValue(ctx, keys[i].text);
    }
    free(keys);
    return is_complete;
}

/// The names of `fn.mock` that Jest and Vitest have as properties of its own.
static void test_runner_add_names_of_mock(JSContext *ctx, TestRunnerNames *names, bool is_for_vitest, JSAtom last_call)
{
    test_runner_push_name(ctx, names, last_call);
    if (is_for_vitest) {
        JSAtom settled_results = test_runner_new_atom(ctx, "settledResults");
        test_runner_push_name(ctx, names, settled_results);
        JS_FreeAtom(ctx, settled_results);
    }
}

/// Hands over one property. False: that was the last.
static bool test_runner_show_property(JSContext *ctx, JSValueConst object, JSAtom name, bool is_hidden_if_undefined, void *context, TestRunnerEach *each)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool goes_on = false;
    LkValue member = lk_own(ctx, JS_GetProperty(ctx, object, name));
    if (member == LK_UNDEFINED && is_hidden_if_undefined) {
        goes_on = true;
    } else if (member != LK_EMPTY) {
        LkValue key = lk_own(ctx, JS_AtomGetKind(ctx, name) == JS_ATOM_KIND_STRING ? JS_AtomToString(ctx, name) : JS_AtomToValue(ctx, name));
        goes_on = key != LK_EMPTY && each(context, key, member) && !JS_HasException(ctx);
    }
    lk_scope_close(runtime, mark);
    return goes_on;
}

void SnapshotFormat__forEachProperty(JSContext *ctx, LkValue value, bool is_for_vitest, bool is_sorted, uint32_t max_width, void *context, TestRunnerEach *each)
{
    if (bindgen_is_nullish(value)) {
        JS_ThrowTypeError(ctx, "Cannot convert undefined or null to object");
        return;
    }
    JSValue object = JS_ToObject(ctx, lk_decode(value));
    if (JS_IsException(object))
        return;
    TestRunnerNames names = { 0 };
    JSAtom last_call = JS_ATOM_NULL;
    if (test_runner_list_own(ctx, object, TEST_RUNNER_ENUMERABLE, &names) == 0) {
        if (lk_mock_is_state(ctx, lk_peek(object))) {
            last_call = test_runner_new_atom(ctx, "lastCall");
            test_runner_add_names_of_mock(ctx, &names, is_for_vitest, last_call);
        }
        bool goes_on = test_runner_arrange(ctx, &names, is_sorted);
        for (size_t i = 0; i < names.length && goes_on; i++) {
            if (i == max_width) {
                each(context, LK_EMPTY, lk_peek(js_int64(names.length - max_width)));
                break;
            }
            goes_on = test_runner_show_property(ctx, object, names.items[i], names.items[i] == last_call && !is_for_vitest, context, each);
        }
    }
    JS_FreeAtom(ctx, last_call);
    test_runner_names_free(ctx, &names);
    JS_FreeValue(ctx, object);
}

static bool test_runner_throw_no_object(JSContext *ctx)
{
    JS_ThrowTypeError(ctx, "Cannot use the 'in' operator on a value that is not an object");
    return false;
}

static void test_runner_throw_cannot_read(JSContext *ctx, LkValue value, const char *name)
{
    JS_ThrowTypeError(ctx, "Cannot read properties of %s (reading '%s')", value == LK_NULL ? "null" : "undefined", name);
}

bool SnapshotFormat__hasIndex(JSContext *ctx, LkValue value, uint32_t index)
{
    if (!bindgen_is_object(value))
        return test_runner_throw_no_object(ctx);
    JSAtom name = JS_NewAtomUInt32(ctx, index);
    if (name == JS_ATOM_NULL)
        return false;
    int has = JS_HasProperty(ctx, lk_decode(value), name);
    JS_FreeAtom(ctx, name);
    return has > 0;
}

/// How often `for (let i = 0; i < value.length; i++)` runs, so a fraction rounds up.
uint32_t SnapshotFormat__lengthOf(JSContext *ctx, LkValue value)
{
    if (bindgen_is_nullish(value)) {
        test_runner_throw_cannot_read(ctx, value, "length");
        return 0;
    }
    JSValue length = JS_GetProperty(ctx, lk_decode(value), JS_ATOM_length);
    if (JS_IsException(length))
        return 0;
    JSValue numeric = JS_ToNumeric(ctx, length);
    JS_FreeValue(ctx, length);
    if (JS_IsException(numeric))
        return 0;
    if (JS_IsBigInt(numeric)) {
        bool is_positive = test_runner_big_to_double(ctx, numeric) > 0;
        JS_FreeValue(ctx, numeric);
        if (is_positive)
            JS_ThrowTypeError(ctx, "Cannot mix BigInt and other types, use explicit conversions");
        return 0;
    }
    double count = ceil(test_runner_number(numeric));
    if (count >= UINT32_MAX)
        return UINT32_MAX;
    return count > 0 ? (uint32_t)count : 0;
}

LkValue SnapshotFormat__get(JSContext *ctx, LkValue value, const uint8_t *name, size_t length)
{
    JSValue text = lk_new_latin1(ctx, name, length);
    if (JS_IsException(text))
        return LK_EMPTY;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue member = LK_EMPTY;
    if (bindgen_is_nullish(value)) {
        const char *shown = JS_AtomToCString(ctx, atom);
        if (shown)
            test_runner_throw_cannot_read(ctx, value, shown);
        JS_FreeCString(ctx, shown);
    } else {
        member = lk_own(ctx, JS_GetProperty(ctx, lk_decode(value), atom));
    }
    JS_FreeAtom(ctx, atom);
    return member;
}

LkValue SnapshotFormat__getIndex(JSContext *ctx, LkValue value, uint32_t index)
{
    if (bindgen_is_nullish(value)) {
        char shown[16];
        snprintf(shown, sizeof(shown), "%u", index);
        test_runner_throw_cannot_read(ctx, value, shown);
        return LK_EMPTY;
    }
    return lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(value), index));
}

LkValue SnapshotFormat__getByValue(JSContext *ctx, LkValue value, LkValue key)
{
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(key));
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue member = LK_EMPTY;
    if (!bindgen_is_nullish(value)) {
        member = lk_own(ctx, JS_GetProperty(ctx, lk_decode(value), atom));
    } else if (JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_STRING) {
        test_runner_throw_cannot_read(ctx, value, "a symbol");
    } else {
        const char *shown = JS_AtomToCString(ctx, atom);
        if (shown)
            test_runner_throw_cannot_read(ctx, value, shown);
        JS_FreeCString(ctx, shown);
    }
    JS_FreeAtom(ctx, atom);
    return member;
}

bool SnapshotFormat__hasByValue(JSContext *ctx, LkValue value, LkValue key)
{
    if (!bindgen_is_object(value))
        return test_runner_throw_no_object(ctx);
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(key));
    if (atom == JS_ATOM_NULL)
        return false;
    int has = JS_HasProperty(ctx, lk_decode(value), atom);
    JS_FreeAtom(ctx, atom);
    return has > 0;
}

void SnapshotFormat__define(JSContext *ctx, LkValue object, LkValue key, LkValue value)
{
    if (!bindgen_is_object(object))
        return;
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(key));
    if (atom == JS_ATOM_NULL)
        return;
    JS_DefinePropertyValue(ctx, lk_decode(object), atom, lk_dup(value), JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
}

/// The pattern as it is if it is no string or no valid source.
LkValue SnapshotFormat__toRegExp(JSContext *ctx, LkValue pattern)
{
    if (!bindgen_is_string(pattern))
        return lk_own(ctx, lk_dup(pattern));
    LkValue regexp = lk_own(ctx, test_runner_new_regexp(ctx, lk_decode(pattern)));
    if (regexp != LK_EMPTY)
        return regexp;
    test_runner_swallow(ctx);
    return JS_HasException(ctx) ? LK_EMPTY : lk_own(ctx, lk_dup(pattern));
}

/// Whether `method` is the built-in `Map.prototype.entries` for a Map, or `Set.prototype.values` for a Set.
static bool test_runner_iterates(const JSObject *collection, const JSObject *method)
{
    if (!method || js_class_of(method) != JS_CLASS_C_FUNCTION || js_fields(method, cfunc).c_function.generic_magic != js_create_map_iterator)
        return false;
    if (js_class_of(collection) == JS_CLASS_MAP)
        return js_fields(method, cfunc).magic == JS_ITERATOR_KIND_KEY_AND_VALUE << 2;
    return js_fields(method, cfunc).magic == ((JS_ITERATOR_KIND_KEY << 2) | MAGIC_SET);
}

bool SnapshotFormat__forEachOfCollection(JSContext *ctx, LkValue value, LkValue method, uint32_t max_width, void *context, TestRunnerEach *each)
{
    JSObject *collection = test_runner_object(lk_decode(value));
    if (!collection || (js_class_of(collection) != JS_CLASS_MAP && js_class_of(collection) != JS_CLASS_SET))
        return false;
    if (!test_runner_iterates(collection, test_runner_object(lk_decode(method))))
        return false;
    LkRuntime *runtime = lk_runtime(ctx);
    TestRunnerRecords records = { ctx, test_runner_map(collection) };
    bool goes_on = true;
    for (uint32_t shown = 0; goes_on && test_runner_next_record(&records); shown++) {
        size_t mark = lk_scope_open(runtime);
        LkValue first = lk_own(ctx, js_dup(WriteBarrier_get(&records.current->key)));
        LkValue second = lk_own(ctx, js_dup(WriteBarrier_get(&records.current->value)));
        bool is_too_wide = shown == max_width;
        goes_on = each(context, is_too_wide ? LK_EMPTY : first, second) && !is_too_wide && !JS_HasException(ctx);
        lk_scope_close(runtime, mark);
    }
    test_runner_end_records(&records);
    return true;
}

size_t BunTest__openScope(JSContext *ctx)
{
    return lk_scope_open(lk_runtime(ctx));
}

void BunTest__closeScope(JSContext *ctx, size_t mark)
{
    lk_scope_close(lk_runtime(ctx), mark);
}

static LkValue test_runner_builtin_module(JSContext *ctx, const char *name)
{
    int32_t id = lk_builtin_module_id(name, strlen(name));
    if (id < 0) {
        JS_ThrowTypeError(ctx, "Cannot find module '%s'", name);
        return LK_EMPTY;
    }
    return lk_builtin_module(ctx, id);
}

LkValue Bun__TestEnvironment__setupFunction(JSContext *ctx)
{
    return test_runner_builtin_module(ctx, "internal:test/environment");
}

/// This module's copy in the realm that outlives the test files, so that a DOM package is loaded once for all of them.
LkValue jsFunctionTestEnvironmentModuleOfLastingRealm(JSContext *ctx, LkCallFrame *frame)
{
    return Bun__TestEnvironment__setupFunction(lk_realm_lasting(ctx));
}

LkValue Bun__TestGlobals__getRestoreFunction(JSContext *ctx)
{
    return test_runner_builtin_module(ctx, "internal:test/globals");
}

/// The built-in objects are read-only only in a program that is compiled ahead of time, which this engine cannot do.
LkValue jsFunctionHasReadOnlyBuiltins(JSContext *ctx, LkCallFrame *frame)
{
    return LK_FALSE;
}

/// Its prototype, whether it can be extended, and the name, the flags and the content of each property. False if that does
/// not tell whether the object has changed.
static bool test_runner_describe(JSContext *ctx, JSObject *object, TestRunnerValues *values)
{
    if (js_is_exotic(object))
        return false;
    JSObject *prototype = js_proto_of(object);
    test_runner_push_value(values, prototype ? js_dup(test_runner_value(prototype)) : JS_NULL);
    test_runner_push_value(values, js_bool(js_is_extensible(object)));
    uint32_t cursor = 0;
    JSAtom name;
    JSPlace place;
    while (js_next_own(object, &cursor, &name, &place)) {
        JSValue first = JS_UNDEFINED, second = JS_UNDEFINED;
        JSBinding binding;
        JSObject *getter, *setter;
        switch (place.attributes & JS_PROP_TMASK) {
        case JS_PROP_NORMAL:
            first = js_dup(js_place_get(object, place));
            break;
        case JS_PROP_VARREF:
            binding = js_place_binding(place);
            if (!JS_IsUninitialized(js_binding_get(binding)))
                first = js_dup(js_binding_get(binding));
            break;
        case JS_PROP_GETSET:
            js_place_get_accessor(object, place, &getter, &setter);
            if (getter)
                first = js_dup(test_runner_value(getter));
            if (setter)
                second = js_dup(test_runner_value(setter));
            break;
        }
        test_runner_push_value(values, __JS_AtomIsTaggedInt(name) ? js_uint32(__JS_AtomToUInt32(name)) : JS_AtomToValue(ctx, name));
        test_runner_push_value(values, js_int32(place.attributes));
        test_runner_push_value(values, first);
        test_runner_push_value(values, second);
    }
    return true;
}

/// For each object an array that describes it, or null if no description tells whether it has changed.
LkValue jsFunctionShapesOfObjects(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst objects = lk_decode(bindgen_argument(frame, 0));
    TestRunnerValues shapes = { 0 };
    uint32_t length = test_runner_length_if_array(objects);
    bool threw = false;
    for (uint32_t i = 0; i < length && !threw; i++) {
        JSValue object = JS_GetPropertyUint32(ctx, objects, i);
        TestRunnerValues values = { 0 };
        JSValue shape = JS_NULL;
        if (JS_IsObject(object) && test_runner_describe(ctx, JS_VALUE_GET_OBJ(object), &values)) {
            shape = JS_NewArrayFrom(ctx, values.length, values.items);
            values.length = 0;
        }
        test_runner_values_free(ctx, &values);
        JS_FreeValue(ctx, object);
        threw = JS_IsException(shape);
        if (!threw)
            test_runner_push_value(&shapes, shape);
    }
    if (threw) {
        test_runner_values_free(ctx, &shapes);
        return LK_EMPTY;
    }
    JSValue result = JS_NewArrayFrom(ctx, shapes.length, shapes.items);
    free(shapes.items);
    return lk_own(ctx, result);
}

static bool test_runner_has_changed(JSContext *ctx, JSValueConst object, JSValueConst shape)
{
    if (!JS_IsArray(shape) || !JS_IsObject(object))
        return true;
    const JSObject *before = JS_VALUE_GET_OBJ(shape);
    TestRunnerValues values = { 0 };
    bool is_same = test_runner_describe(ctx, JS_VALUE_GET_OBJ(object), &values) && values.length == js_elements_length(before);
    for (size_t i = 0; i < values.length && is_same; i++)
        is_same = lk_peek(values.items[i]) == lk_peek(js_elements_as_values(before)[i]);
    test_runner_values_free(ctx, &values);
    return !is_same;
}

LkValue jsFunctionIndexesOfChangedObjects(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst objects = lk_decode(bindgen_argument(frame, 0)), shapes = lk_decode(bindgen_argument(frame, 1));
    TestRunnerValues changed = { 0 };
    uint32_t length = test_runner_length_if_array(objects);
    for (uint32_t i = 0; i < length; i++) {
        JSValue object = JS_GetPropertyUint32(ctx, objects, i);
        JSValue shape = JS_GetPropertyUint32(ctx, shapes, i);
        if (test_runner_has_changed(ctx, object, shape))
            test_runner_push_value(&changed, js_uint32(i));
        JS_FreeValue(ctx, object);
        JS_FreeValue(ctx, shape);
    }
    JSValue result = JS_NewArrayFrom(ctx, changed.length, changed.items);
    free(changed.items);
    return lk_own(ctx, result);
}

/// Deletes a property also if it is not configurable.
LkValue jsFunctionDeleteOwnProperty(JSContext *ctx, LkCallFrame *frame)
{
    JSObject *object = test_runner_object(lk_decode(bindgen_argument(frame, 0)));
    JSAtom name = JS_ValueToAtom(ctx, lk_decode(bindgen_argument(frame, 1)));
    if (name == JS_ATOM_NULL)
        return LK_EMPTY;
    JSPlace place;
    int result = 0;
    if (js_class_of(object) != JS_CLASS_PROXY && js_find_own(ctx, object, name, &place) && !(place.attributes & JS_PROP_CONFIGURABLE))
        result = js_change_attributes(ctx, object, place, place.attributes | JS_PROP_CONFIGURABLE);
    if (!result)
        result = JS_DeleteProperty(ctx, test_runner_value(object), name, 0);
    JS_FreeAtom(ctx, name);
    return result < 0 ? LK_EMPTY : lk_bool(result);
}
