#include "harness.h"
#include "../glue/test_runner.c"

#define FIELDS_AT 16

#ifdef FORCE_GC_AT_MALLOC
#define DEEP "1e3"
#define DEEP_STACK (64 * 1024)
#else
#define DEEP "1e5"
#define DEEP_STACK (256 * 1024)
#endif

#define CLASS(of_name, of_type, count) \
    const BindgenClass bindgen_class_##of_name = { .name = #of_name, .class_name = #of_name, .type = of_type, .fields_offset = FIELDS_AT, .field_count = count }

CLASS(ExpectAnything, BINDGEN_TYPE_DOM_WRAPPER, 0);
CLASS(ExpectAny, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectArrayContaining, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectCloseTo, BINDGEN_TYPE_DOM_WRAPPER, 2);
CLASS(ExpectObjectContaining, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectStringContaining, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectStringMatching, BINDGEN_TYPE_DOM_WRAPPER, 2);
CLASS(ExpectCustomAsymmetricMatcher, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectMatcherUtils, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(ExpectDeferred, BINDGEN_TYPE_DOM_WRAPPER, 0);
CLASS(ExpectStatic, BINDGEN_TYPE_DOM_WRAPPER, 0);
CLASS(Expect, BINDGEN_TYPE_DOM_WRAPPER, 0);
CLASS(URL, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(URLSearchParams, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(Headers, BINDGEN_TYPE_DOM_WRAPPER, 1);
CLASS(KeyObject, BINDGEN_TYPE_OBJECT, 1);
CLASS(CryptoKey, BINDGEN_TYPE_DOM_WRAPPER, 1);

static const BindgenClass *const classes[] = {
    &bindgen_class_ExpectAnything,
    &bindgen_class_ExpectAny,
    &bindgen_class_ExpectArrayContaining,
    &bindgen_class_ExpectCloseTo,
    &bindgen_class_ExpectObjectContaining,
    &bindgen_class_ExpectStringContaining,
    &bindgen_class_ExpectStringMatching,
    &bindgen_class_ExpectCustomAsymmetricMatcher,
    &bindgen_class_ExpectMatcherUtils,
    &bindgen_class_ExpectDeferred,
    &bindgen_class_ExpectStatic,
    &bindgen_class_Expect,
    &bindgen_class_URL,
    &bindgen_class_URLSearchParams,
    &bindgen_class_Headers,
    &bindgen_class_KeyObject,
    &bindgen_class_CryptoKey,
};

typedef struct Payload {
    uint8_t flags;
    uint8_t constructor_type;
} Payload;

static const LkClass *registered[countof(classes)];
static bool is_vitest;
static bool is_retired;
static bool creating_fails;
static int made_modules;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static size_t index_of_class(const BindgenClass *type)
{
    size_t i = 0;
    while (classes[i] != type)
        i++;
    return i;
}

static LkInstance *instance_of(LkValue v)
{
    const BindgenClass *type = bindgen_class_of(v);
    return type ? lk_instance_of(lk_decode(v), registered[index_of_class(type)]) : NULL;
}

const BindgenClass *bindgen_class_of(LkValue v)
{
    if (!bindgen_is_object(v))
        return NULL;
    for (size_t i = 0; i < countof(classes); i++)
        if (registered[i] && registered[i]->id == JS_VALUE_GET_OBJ(lk_decode(v))->class_id)
            return classes[i];
    return NULL;
}

bool bindgen_is_instance(LkValue v, const BindgenClass *type)
{
    return bindgen_class_of(v) == type;
}

void *bindgen_payload(LkValue v, const BindgenClass *type)
{
    return bindgen_is_instance(v, type) ? instance_of(v)->native : NULL;
}

LkValue bindgen_field(LkValue instance, uint32_t offset)
{
    JSValueConst held = instance_of(instance)->slots[(offset - FIELDS_AT) / sizeof(LkValue)];
    return JS_IsUninitialized(held) ? LK_EMPTY : lk_own(ctx, js_dup(held));
}

LkValue bindgen_prototype(JSContext *realm, const BindgenClass *type)
{
    return lk_own(realm, JS_NewAtomString(realm, type->name));
}

static LkValue instance_with(const BindgenClass *type, Payload payload, uint32_t argc, const LkValue *argv)
{
    size_t i = index_of_class(type);
    if (!registered[i])
        registered[i] = lk_class_register(rt, type->name, type->field_count, free);
    Payload *native = malloc(sizeof(*native));
    *native = payload;
    LkValue made = lk_own(ctx, lk_instance_create(ctx, registered[i], ctx->class_proto[JS_CLASS_OBJECT], native));
    for (uint32_t slot = 0; slot < type->field_count; slot++)
        lk_instance_set_slot(runtime, instance_of(made), slot, slot < argc ? lk_dup(argv[slot]) : JS_UNINITIALIZED);
    return made;
}

/// `make(name, flags, ...fields)`.
static LkValue make(JSContext *realm, LkCallFrame *frame)
{
    const char *name = JS_ToCString(ctx, lk_decode(frame->argv[0]));
    Payload payload = { .flags = JS_VALUE_GET_INT(lk_decode(frame->argv[1])) };
    LkValue made = LK_EMPTY;
    for (size_t i = 0; i < countof(classes); i++) {
        if (strcmp(classes[i]->name, name))
            continue;
        if (classes[i] == &bindgen_class_ExpectAny)
            payload.constructor_type = AsymmetricMatcherConstructorType__fromJS(realm, frame->argv[2]);
        made = instance_with(classes[i], payload, frame->argc - 2, frame->argv + 2);
    }
    JS_FreeCString(ctx, name);
    return made;
}

bool Expect_readFlagsAndProcessPromise(LkValue instance, JSContext *realm, uint8_t *flags, LkValue *value, uint8_t *constructor_type)
{
    const Payload *payload = instance_of(instance)->native;
    *flags = payload->flags;
    if (payload->constructor_type)
        *constructor_type = payload->constructor_type;
    return true;
}

bool ExpectCustomAsymmetricMatcher__execute(void *matcher, LkValue this_value, JSContext *realm, LkValue received)
{
    CHECK(matcher == instance_of(this_value)->native);
    LkValue answer = lk_call(realm, bindgen_field(this_value, FIELDS_AT), this_value, 1, &received);
    return answer != LK_EMPTY && JS_ToBool(realm, lk_decode(answer));
}

int8_t Expect__runEqualityTesters(JSContext *realm, LkValue a, LkValue b)
{
    LkValue arguments[] = { a, b };
    LkValue answer = lk_call(realm, bindgen_field(ExpectMatcherUtils__getSingleton(realm), FIELDS_AT), LK_UNDEFINED, 2, arguments);
    if (answer == LK_EMPTY)
        return 0;
    return answer == LK_UNDEFINED ? -1 : JS_ToBool(realm, lk_decode(answer));
}

LkValue ExpectMatcherUtils_createSigleton(JSContext *realm)
{
    return instance_with(&bindgen_class_ExpectMatcherUtils, (Payload){ 0 }, 0, NULL);
}

static LkValue make_module(JSContext *realm, const char *kind)
{
    if (creating_fails) {
        JS_ThrowTypeError(realm, "no module");
        return LK_EMPTY;
    }
    made_modules++;
    LkValue module = lk_own(realm, JS_NewObject(realm));
    JS_SetPropertyStr(realm, lk_decode(module), "kind", JS_NewString(realm, kind));
    return module;
}

LkValue Bun__Jest__createTestModuleObject(JSContext *realm)
{
    return make_module(realm, "bun");
}

LkValue Bun__Jest__createVitestModuleObject(JSContext *realm)
{
    return make_module(realm, "vitest");
}

bool Bun__VM__isRunningVitestEntry(void *bun_vm)
{
    return is_vitest;
}

static bool same_field(LkValue a, LkValue b)
{
    return js_strict_eq(ctx, lk_decode(bindgen_field(a, FIELDS_AT)), lk_decode(bindgen_field(b, FIELDS_AT)));
}

LkValue lk_node_buffer_constructor(JSContext *realm)
{
    return lk_own(realm, JS_Eval(realm, "globalThis.Buffer", strlen("globalThis.Buffer"), "test.js", JS_EVAL_TYPE_GLOBAL));
}

LkValue Bun__Bindgen__URLMemberFunction__hasSameHrefAs(JSContext *realm, LkValue self, LkValue other)
{
    return lk_bool(same_field(self, other));
}

bool Bun__Bindgen__URLSearchParamsMemberFunction__hasSamePairsAs(JSContext *realm, LkValue self, LkValue other)
{
    return same_field(self, other);
}

bool Bun__Bindgen__HeadersMemberFunction__hasSameFieldsAs(JSContext *realm, LkValue self, LkValue other)
{
    return same_field(self, other);
}

LkValue bindgen_Jest_jsJest(JSContext *realm, LkCallFrame *frame)
{
    LkValue module = lk_own(realm, JS_NewObject(realm));
    JS_SetPropertyStr(realm, lk_decode(module), "path", lk_dup(frame->argv[0]));
    return module;
}

static bool is_same_key(const BindgenClass *type, LkValue a, LkValue b)
{
    bool is_key = bindgen_is_instance(a, type);
    return is_key == bindgen_is_instance(b, type) && (!is_key || same_field(a, b));
}

int Bun__Temporal__deepEquals(LkValue one, LkValue two)
{
    return -1;
}

bool lk_crypto_keys_equal(LkValue a, LkValue b)
{
    return is_same_key(&bindgen_class_KeyObject, a, b) && is_same_key(&bindgen_class_CryptoKey, a, b);
}

bool lk_mock_is_state(JSContext *realm, LkValue object)
{
    JSValue marker = JS_GetPropertyStr(realm, lk_decode(object), "isMockState");
    bool is_state = JS_IsBool(marker);
    JS_FreeValue(realm, marker);
    return is_state;
}

JSContext *lk_realm_default(JSContext *realm)
{
    return ctx;
}

bool lk_realm_is_retired(JSContext *realm)
{
    return is_retired && realm == ctx;
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    if (!strncmp(name, "internal:test/environment", length))
        return 3;
    return strncmp(name, "internal:test/globals", length) ? -1 : 4;
}

LkValue lk_builtin_module(JSContext *realm, uint32_t id)
{
    return lk_peek(js_int32(id));
}

static int lasting_realms;

JSContext *lk_realm_lasting(JSContext *context)
{
    lasting_realms++;
    return context;
}

static LkHostFunction *reaction_function;

static JSValue react(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    size_t mark = lk_scope_open(runtime);
    LkValue arguments[] = { lk_peek(argv[0]), lk_peek(data[0]) };
    LkCallFrame frame = { .ctx = realm, .argc = 2, .argv = arguments };
    JSValue result = lk_dup(reaction_function(realm, &frame));
    lk_scope_close(runtime, mark);
    return result;
}

void JSC__JSValue___then(LkValue value, JSContext *realm, LkValue context, LkHostFunction *on_fulfilled, LkHostFunction *on_rejected)
{
    CHECK(on_fulfilled == on_rejected);
    reaction_function = on_fulfilled;
    JSValueConst data = lk_decode(context);
    JSValue handler = JS_NewCFunctionData(realm, react, 1, 0, 1, &data);
    JS_FreeValue(realm, JS_PromiseThen(realm, lk_decode(value), handler, handler));
    JS_FreeValue(realm, handler);
}

typedef bool Compare(LkValue a, LkValue b, JSContext *ctx);

static LkValue run_comparison(LkCallFrame *frame, Compare *compare)
{
    bool same = compare(frame->argv[0], frame->argv[1], ctx);
    return JS_HasException(ctx) ? LK_EMPTY : lk_bool(same);
}

static LkValue to_equal(JSContext *realm, LkCallFrame *frame)
{
    return run_comparison(frame, JSC__JSValue__jestDeepEquals);
}

static LkValue to_strict_equal(JSContext *realm, LkCallFrame *frame)
{
    return run_comparison(frame, JSC__JSValue__jestStrictDeepEquals);
}

static LkValue bun_strict(JSContext *realm, LkCallFrame *frame)
{
    return run_comparison(frame, JSC__JSValue__strictDeepEquals);
}

static LkValue node_strict(JSContext *realm, LkCallFrame *frame)
{
    return run_comparison(frame, Bun__deepEqualsNodeStrict);
}

static LkValue node_without_prototype(JSContext *realm, LkCallFrame *frame)
{
    return run_comparison(frame, Bun__deepEqualsNodeStrictSkipProto);
}

/// `matchObject(object, pattern, replaceWhen)` gives `[matched, shown]`.
static LkValue match_object(JSContext *realm, LkCallFrame *frame)
{
    LkValue shown = LK_EMPTY;
    bool matched = JSC__JSValue__jestDeepMatch(frame->argv[0], frame->argv[1], realm, bindgen_argument(frame, 2) != LK_FALSE, &shown);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    JSValue items[] = { js_bool(matched), lk_dup(shown) };
    return lk_own(ctx, JS_NewArrayFrom(ctx, 2, items));
}

/// Sets what the equality testers are, or removes them.
static LkValue set_tester(JSContext *realm, LkCallFrame *frame)
{
    LkInstance *utils = instance_of(ExpectMatcherUtils__getSingleton(realm));
    lk_instance_set_slot(runtime, utils, 0, frame->argc ? lk_dup(frame->argv[0]) : JS_UNINITIALIZED);
    return LK_UNDEFINED;
}

static LkValue detach(JSContext *realm, LkCallFrame *frame)
{
    JS_DetachArrayBuffer(realm, lk_decode(frame->argv[0]));
    return LK_UNDEFINED;
}

static LkValue collect_garbage(JSContext *realm, LkCallFrame *frame)
{
    JS_RunGC(rt);
    return LK_UNDEFINED;
}

static void give_function(const char *name, LkHostFunction *function)
{
    give(name, lk_own(ctx, lk_new_host_function(ctx, name, 2, function, false)));
}

static void give_functions(void)
{
    give_function("make", make);
    give_function("toEqual", to_equal);
    give_function("toStrictEqual", to_strict_equal);
    give_function("bunStrict", bun_strict);
    give_function("node", node_strict);
    give_function("nodeLoosePrototype", node_without_prototype);
    give_function("matchObject", match_object);
    give_function("setTester", set_tester);
    give_function("detach", detach);
    give_function("gc", collect_garbage);
    give_function("deepEquals", functionBunDeepEquals);
    give_function("deepMatch", functionBunDeepMatch);
    give_function("shapesOf", jsFunctionShapesOfObjects);
    give_function("changedOf", jsFunctionIndexesOfChangedObjects);
    give_function("deleteOwn", jsFunctionDeleteOwnProperty);
    js("var any = (type, not) => make('ExpectAny', not ? 4 : 0, type);"
       "var anything = not => make('ExpectAnything', not ? 4 : 0);"
       "var arrayContaining = (items, not) => make('ExpectArrayContaining', not ? 4 : 0, items);"
       "var objectContaining = (pattern, not) => make('ExpectObjectContaining', not ? 4 : 0, pattern);"
       "var stringContaining = (text, not) => make('ExpectStringContaining', not ? 4 : 0, text);"
       "var stringMatching = (pattern, not) => make('ExpectStringMatching', not ? 4 : 0, pattern, new RegExp(pattern));"
       "var closeTo = (number, digits = 2, not) => make('ExpectCloseTo', not ? 4 : 0, number, digits);"
       "var custom = (matches, not) => make('ExpectCustomAsymmetricMatcher', not ? 4 : 0, matches);");
}

typedef struct Row {
    const char *a;
    const char *b;
    /// `toEqual`, `toStrictEqual`, `Bun.deepEquals`, the strict one, that of Node: 1 for equal.
    const char *expected;
} Row;

static bool answer_of(const char *function, const Row *row)
{
    char source[2048];
    snprintf(source, sizeof(source), "%s(%s, %s)", function, row->a, row->b);
    LkValue answer = js(source);
    CHECK(answer != LK_EMPTY);
    if (answer == LK_EMPTY) {
        printf("     %s threw\n", source);
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    return answer == LK_TRUE;
}

static void check_rows(const Row *rows, size_t count)
{
    static const char *const functions[] = { "toEqual", "toStrictEqual", "deepEquals", "bunStrict", "node" };
    for (size_t i = 0; i < count; i++)
        for (size_t j = 0; j < countof(functions); j++) {
            bool is_right = answer_of(functions[j], &rows[i]) == (rows[i].expected[j] == '1');
            CHECK(is_right);
            if (!is_right)
                printf("     %s(%s, %s)\n", functions[j], rows[i].a, rows[i].b);
        }
}

static void compares_primitives_and_plain_objects(void)
{
    give_functions();
    static const Row rows[] = {
        { "1", "1", "11111" },
        { "1", "1.5", "00000" },
        { "0", "-0", "00000" },
        { "NaN", "NaN", "11111" },
        { "'a' + 'b'", "'ab'", "11111" },
        { "'\\u00e9'", "'\\u00e9\\u4e2d'.slice(0, 1)", "11111" },
        { "10n ** 30n", "10n ** 30n", "11111" },
        { "null", "undefined", "00000" },
        { "({ a: 1, b: { c: [1, 2] } })", "({ b: { c: [1, 2] }, a: 1 })", "11111" },
        { "({ a: 1 })", "({ a: 2 })", "00000" },
        { "({ a: undefined })", "({})", "10100" },
        { "({})", "({ a: undefined })", "10100" },
        { "({ a: undefined, b: 1 })", "({ b: 1, c: undefined })", "10100" },
        { "({ a: undefined })", "({ b: undefined })", "10100" },
        { "({ [Symbol.iterator]: 1 })", "({ [Symbol.iterator]: 1 })", "11111" },
        { "({ [Symbol.iterator]: 1 })", "({})", "00000" },
        { "Object.create(null)", "({})", "11110" },
        { "Object.create({ a: 1 })", "({ a: 1 })", "00000" },
        { "Object.create({ a: 1 })", "({})", "11111" },
        { "({ get a() { return 1 } })", "({ a: 1 })", "11111" },
        { "({ get a() { return 2 } })", "({ a: 1 })", "00000" },
        { "({ 1: 'a', 0: 'b' })", "({ 0: 'b', 1: 'a' })", "11111" },
        { "Object.defineProperty({}, 'a', { value: 1 })", "({})", "11111" },
        { "Object.defineProperty({}, 'a', { value: 1 })", "({ a: 1 })", "00000" },
        { "Object.fromEntries(Array.from({ length: 50 }, (_, i) => ['k' + i, i]))", "Object.fromEntries(Array.from({ length: 50 }, (_, i) => ['k' + (49 - i), 49 - i]))", "11111" },
        { "(() => { const o = { get x() { return 1 } }; for (let i = 0; i < 50; i++) o['k' + i] = i; return o })()",
          "(() => { const o = {}; for (let i = 50; i--;) o['k' + i] = i; Object.defineProperty(o, 'x', { get: () => 1, enumerable: true }); return o })()", "11111" },
    };
    check_rows(rows, countof(rows));
}

static void a_global_is_of_a_class_of_its_own(void)
{
    JSContext *other = JS_NewContext(JS_GetRuntime(ctx));
    JSValue global = JS_GetGlobalObject(other);
    CHECK(JS_SetPropertyStr(other, global, "a", JS_NewInt32(other, 1)) >= 0);
    give("otherGlobal", lk_own(ctx, js_dup(global)));
    CHECK(holds("deepEquals(otherGlobal, { ...otherGlobal })"));
    CHECK(holds("!bunStrict(otherGlobal, { ...otherGlobal })"));
    CHECK(holds("bunStrict(otherGlobal, otherGlobal)"));
    js("otherGlobal = undefined");
    JS_FreeValue(other, global);
    JS_FreeContext(other);
    other = JS_NewContext(JS_GetRuntime(ctx));
    JSValue replaced = other->global_obj;
    JSClassID id = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &id);
    JSClassDef definition = { .class_name = "Object" };
    CHECK(JS_NewClass(JS_GetRuntime(ctx), id, &definition) == 0);
    other->global_obj = JS_NewObjectClass(other, id);
    give("replacedGlobal", lk_own(ctx, js_dup(other->global_obj)));
    CHECK(holds("!bunStrict(replacedGlobal, {}) && deepEquals(replacedGlobal, {})"));
    js("replacedGlobal = undefined");
    JS_FreeValue(other, other->global_obj);
    other->global_obj = replaced;
    JS_FreeContext(other);
}

static void compares_classes_by_name(void)
{
    static const Row rows[] = {
        { "new (class A {})", "new (class A {})", "11110" },
        { "new (class A {})", "new (class B {})", "10100" },
        { "new (class {})", "({})", "11110" },
        { "new (class {})", "new (class {})", "11110" },
        { "new (class A { static name = 'Q' })", "new (class Q {})", "10100" },
        { "new (class A { static name = 'Q' })", "new (class A { static name = 'Z' })", "11110" },
        { "new (class extends Object { static name = 'Q' })", "new (class Q {})", "10100" },
        { "new (class extends Object { static name = 'Q' })", "({})", "11110" },
        { "(() => { const Q = class {}; return new Q })()", "new (class Q {})", "11110" },
        { "new (class A { static displayName = 'Q' })", "new (class Q {})", "11110" },
        { "({ constructor: class A {} })", "({ constructor: class A {} })", "00000" },
        { "({ [Symbol.toStringTag]: 'X' })", "({ [Symbol.toStringTag]: 'X' })", "11111" },
        { "new (class A { #x = 1 })", "new (class A { #x = 2 })", "11110" },
        { "Object.assign(new (class Foo {}), { constructor: 5 })", "({ constructor: 5 })", "10100" },
        { "Object.assign(new (class Foo {}), { constructor: 5 })", "Object.assign(new (class Foo {}), { constructor: 5 })", "11110" },
    };
    check_rows(rows, countof(rows));
    js("var Same = class Same { constructor(x) { this.x = x } }; var Other = class Same { constructor(x) { this.x = x } }");
    CHECK(holds("node(new Same(1), new Same(1)) && !node(new Same(1), new Other(1)) && nodeLoosePrototype(new Same(1), new Other(1))"));
    CHECK(holds("node({ constructor: 1 }, { constructor: 1 }) && !node({ constructor: 1 }, Object.create(null, { constructor: { value: 1, enumerable: true } }))"));
    CHECK(holds("!node({ constructor: Map, a: 1 }, { a: 1 })"));
    js("globalThis.Buffer = function Buffer() {}; globalThis.owning = own => Object.create(own, { constructor: { value: Buffer } });");
    CHECK(holds("node(owning({ q: 1 }), owning({ w: 2 }))"));
    js("Object.defineProperty(globalThis, 'Buffer', { configurable: true, get() { throw new RangeError('no Buffer') } }); globalThis.Own = function () {};");
    CHECK(holds("(() => { const own = { constructor: Own }; try { node(own, { constructor: Own }); return false } catch (error) { return error instanceof RangeError } })()"));
    js("delete globalThis.Buffer; delete globalThis.Own; delete globalThis.owning");
    CHECK(holds("node(Object.defineProperty({}, 'constructor', { configurable: true, get() { delete this.constructor; return function X() {} } }), {})"));
    js("Same.prototype.listed = 1");
    CHECK(holds("toEqual(new Same(1), new Other(1))"));
    CHECK(holds("!toEqual(Object.defineProperty(new Same(1), 'y', { get: () => 1, enumerable: true }), Object.defineProperty(new Other(1), 'y', { get: () => 1, enumerable: true }))"));
}

static void compares_arrays(void)
{
    static const Row rows[] = {
        { "[1, [2, 3]]", "[1, [2, 3]]", "11111" },
        { "[1]", "[1, undefined]", "10100" },
        { "[1, undefined]", "[1]", "10100" },
        { "[, 1]", "[undefined, 1]", "10100" },
        { "[, 1]", "[, 1]", "11111" },
        { "[1]", "[1, 2]", "00000" },
        { "[]", "({})", "00000" },
        { "Object.assign([1], { a: 1 })", "[1]", "11110" },
        { "Object.assign([1], { [Symbol.iterator]: 1 })", "[1]", "00000" },
        { "Object.assign([1], { a: undefined })", "[1]", "11110" },
        { "new Proxy([1], {})", "[1]", "10101" },
        { "(function () { return arguments })(1)", "[1]", "00000" },
        { "(function () { return arguments })(1)", "(function () { return arguments })(1)", "11111" },
        { "(function () { return arguments })(1)", "(function () { return arguments })(2)", "00000" },
        { "(() => { const a = [1, 2]; a[100000] = 3; return a })()", "(() => { const a = [1, 2]; a[100000] = 3; return a })()", "11111" },
        { "Object.defineProperty([1], 0, { get: () => 1 })", "[1]", "00000" },
    };
    check_rows(rows, countof(rows));
    is_vitest = true;
    CHECK(holds("!toEqual([1], [1, undefined]) && deepEquals([1], [1, undefined])"));
    is_vitest = false;
}

static void compares_collections(void)
{
    static const Row rows[] = {
        { "new Set([1, { a: 1 }])", "new Set([{ a: 1 }, 1])", "11111" },
        { "new Set([1])", "new Set([2])", "00000" },
        { "new Set([1])", "new Set([1, 2])", "00000" },
        { "new Set([1])", "[1]", "00000" },
        { "new Map([[{ a: 1 }, 1], ['b', { c: 2 }]])", "new Map([['b', { c: 2 }], [{ a: 1 }, 1]])", "11111" },
        { "new Map([['a', 1]])", "new Map([['a', 2]])", "00000" },
        { "new Map([['a', undefined]])", "new Map([['a', undefined]])", "11111" },
        { "new Map([['a', undefined]])", "new Map([['b', undefined]])", "00000" },
        { "Object.assign(new Map, { x: 1 })", "new Map", "11110" },
        { "new WeakMap", "new WeakMap", "11110" },
        { "Promise.resolve(1)", "Promise.resolve(2)", "11110" },
    };
    check_rows(rows, countof(rows));
    js("var growing = new Set([{ get a() { if (growing.size < 5) growing.add({ b: growing.size }); return 1 } }]);");
    CHECK(holds("!toEqual(growing, new Set([{ a: 2 }]))"));
    js("var shrinking = new Map([[{ get a() { shrinking.clear(); gc(); return 1 } }, 1], [2, 2]]);");
    CHECK(holds("toEqual(shrinking, new Map([[2, 2], [{ a: 1 }, 1]]))"));
}

static void compares_buffers(void)
{
    static const Row rows[] = {
        { "new Uint8Array([1, 2]).buffer", "new Uint8Array([1, 2]).buffer", "11111" },
        { "new Uint8Array([1, 2]).buffer", "new Uint8Array([1, 3]).buffer", "00000" },
        { "new ArrayBuffer(4)", "new SharedArrayBuffer(4)", "00000" },
        { "new ArrayBuffer(0)", "new ArrayBuffer(0)", "11111" },
        { "new Uint8Array([1, 2])", "new Uint8Array([1, 2])", "11111" },
        { "new Uint8Array([1, 2])", "new Int8Array([1, 2])", "00000" },
        { "new Uint8Array([1, 2])", "[1, 2]", "00000" },
        { "new Uint8Array([9, 1, 2]).subarray(1)", "new Uint8Array([1, 2])", "11111" },
        { "new BigInt64Array([1n])", "new BigInt64Array([1n])", "11111" },
        { "new Float32Array([0])", "new Float32Array([-0])", "10100" },
        { "new Float64Array([NaN])", "new Float64Array([NaN])", "01011" },
        { "new Float16Array([1.5])", "new Float16Array([1.5])", "11111" },
        { "Object.assign(new Uint8Array([1]), { x: 1 })", "new Uint8Array([1])", "10100" },
        { "Object.assign(new Uint8Array([1]), { x: 1 })", "Object.assign(new Uint8Array([1]), { x: 1 })", "11111" },
        { "new DataView(new ArrayBuffer(4))", "new DataView(new ArrayBuffer(8))", "11110" },
        { "new DataView(new Uint8Array([1, 2, 3]).buffer, 1)", "new DataView(new Uint8Array([2, 3]).buffer)", "11111" },
    };
    check_rows(rows, countof(rows));
    js("var gone = [new ArrayBuffer(4), new ArrayBuffer(4)]; var views = gone.map(b => new DataView(b)); gone.forEach(detach)");
    CHECK(holds("!toEqual(...gone)"));
    js("deepEquals(...gone)");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'Cannot perform Construct on a detached ArrayBuffer'"));
    js("node(...views)");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'Cannot perform get DataView.prototype.byteLength on a detached or out-of-bounds ArrayBuffer'"));
}

static void compares_other_built_ins(void)
{
    static const Row rows[] = {
        { "new Date(1)", "new Date(1)", "11111" },
        { "new Date(1)", "new Date(2)", "00000" },
        { "new Date(NaN)", "new Date(NaN)", "00001" },
        { "Object.assign(new Date(1), { a: 1 })", "new Date(1)", "11110" },
        { "/a/g", "/a/g", "11111" },
        { "/a/g", "/a/i", "00000" },
        { "/a/", "/b/", "00000" },
        { "Object.assign(/a/g, { lastIndex: 1 })", "/a/g", "11110" },
        { "Object(1)", "Object(1)", "11111" },
        { "Object(1)", "Object(2)", "00000" },
        { "Object(1)", "1", "00000" },
        { "Object(true)", "Object(1)", "00000" },
        { "Object(1n)", "Object(1n)", "11111" },
        { "Object(1n)", "({})", "00000" },
        { "Object(Symbol.iterator)", "Object(Symbol.iterator)", "11111" },
        { "Object(Symbol.iterator)", "Object(Symbol.match)", "00000" },
        { "Object('a')", "Object('a')", "11111" },
        { "Object('a')", "Object('b')", "00000" },
        { "Object.assign(Object('a'), { x: 1 })", "Object('a')", "10100" },
        { "new (class S extends String {})('a')", "new (class S extends String {})('a')", "11110" },
        { "new (class S extends String {})('a')", "Object('a')", "00000" },
        { "new (class S extends String {})('a')", "new (class S extends String {})('b')", "00000" },
        { "Object.assign(new (class S extends String {})('a'), { x: 1 })", "new (class S extends String {})('a')", "10100" },
        { "String.prototype", "({})", "10100" },
        { "Object('')", "String.prototype", "00000" },
        { "String.prototype", "Object('')", "00000" },
        { "() => 1", "() => 1", "00000" },
        { "make", "toEqual", "00000" },
        { "globalThis", "globalThis", "11111" },
        { "globalThis", "({})", "00000" },
    };
    check_rows(rows, countof(rows));
    CHECK(holds("nodeLoosePrototype(new (class S extends String {})('a'), Object('a'))"));
    CHECK(holds("deepEquals(Object(''), String.prototype, true, true)"));
}

static void compares_errors(void)
{
    static const Row rows[] = {
        { "new Error('a')", "new Error('a')", "11111" },
        { "new Error('a')", "new Error('b')", "00000" },
        { "new Error('a')", "new TypeError('a')", "00000" },
        { "new Error('a')", "({ message: 'a' })", "00000" },
        { "new Error('a', { cause: undefined })", "new Error('a')", "10100" },
        { "new Error('a', { cause: 1 })", "new Error('a', { cause: 1 })", "11111" },
        { "new Error('a', { cause: { b: 1 } })", "new Error('a', { cause: { b: 2 } })", "00000" },
        { "Object.assign(new Error('a'), { code: 1 })", "Object.assign(new Error('a'), { code: 1 })", "11111" },
        { "Object.assign(new Error('a'), { code: 1 })", "new Error('a')", "00000" },
        { "Object.assign(new Error('a'), { name: 'X' })", "new Error('a')", "00000" },
        { "Object.defineProperty(new Error('a'), 'stack', { value: 'x' })", "new Error('a')", "11111" },
        { "new AggregateError([1], 'a')", "new AggregateError([2], 'a')", "11111" },
        { "new Error", "new Error('')", "00000" },
        { "new Error", "new Error", "11111" },
        { "Object.defineProperty(new Error('a'), 'name', { value: undefined })", "new Error('a')", "11111" },
        { "Object.defineProperty(new TypeError('a'), 'name', { value: undefined })", "new TypeError('a')", "00000" },
    };
    check_rows(rows, countof(rows));
    CHECK(holds("toEqual(Object.defineProperty(new Error('a'), 'stack', { value: 'x', enumerable: true }), new Error('a'))"));
    is_vitest = true;
    CHECK(holds("!toEqual(new AggregateError([1], 'a'), new AggregateError([2], 'a'))"));
    CHECK(holds("toStrictEqual(new Error('a', { cause: 1 }), new Error('a')) && !toStrictEqual(new Error('a'), new Error('a', { cause: 1 }))"));
    is_vitest = false;
}

static void compares_cycles(void)
{
    js("var ring = n => { const a = { n }; a.self = a; a.list = [a]; return a }");
    CHECK(holds("toEqual(ring(1), ring(1)) && toStrictEqual(ring(1), ring(1)) && node(ring(1), ring(1)) && !toEqual(ring(1), ring(2))"));
    CHECK(holds("(() => { const a = {}, b = {}; a.x = b; b.x = a; const c = {}; c.x = c; return !toEqual(a, c) })()"));
    CHECK(holds("(() => { const s = new Set, t = new Set; s.add(s); t.add(t); return toEqual([s], [t]) })()"));
    js("var deep = () => { let a = {}; for (let i = 0; i < " DEEP "; i++) a = { a }; return a }; var deeper = [deep(), deep()]");
    JS_SetMaxStackSize(rt, DEEP_STACK);
    js("toEqual(...deeper)");
    JS_SetMaxStackSize(rt, JS_DEFAULT_STACK_SIZE);
    CHECK(threw("RangeError"));
    JS_SetMaxStackSize(rt, DEEP_STACK);
    js("deepMatch(...deeper)");
    JS_SetMaxStackSize(rt, JS_DEFAULT_STACK_SIZE);
    CHECK(threw("RangeError"));
    js("deeper = undefined");
}

static void comparisons_pass_on_what_is_thrown(void)
{
    js("var bad = { get a() { throw new SyntaxError('no') } }");
    static const char *const sources[] = {
        "toEqual(bad, { a: 1 })",
        "toEqual({ a: 1, get b() { return 1 } }, bad)",
        "toEqual(new Map([[1, bad]]), new Map([[1, { a: 1 }]]))",
        "toEqual(new Set([bad]), new Set([{ a: 1 }]))",
        "toEqual(new Error('a', { cause: bad }), new Error('a', { cause: { a: 1 } }))",
        "node({ get constructor() { throw new SyntaxError } }, {})",
        "toEqual(new Proxy({}, { ownKeys() { throw new SyntaxError } }), {})",
        "matchObject(bad, { a: 1 })",
        "matchObject({ a: 1 }, bad)",
        "toEqual({ a: 1 }, { a: custom(() => { throw new SyntaxError }, true) })",
        "toEqual({ a: 1 }, { a: { asymmetricMatch() { throw new SyntaxError } } })",
        "deepMatch(bad, { a: 1 })",
    };
    for (size_t i = 0; i < countof(sources); i++) {
        CHECK(js(sources[i]) == LK_EMPTY);
        CHECK(threw("SyntaxError"));
    }
}

static void asks_the_built_in_matchers(void)
{
    static const char *const matching[] = {
        "toEqual({ a: 1 }, { a: anything() })",
        "toEqual({ a: anything() }, { a: 1 })",
        "!toEqual({ a: null }, { a: anything() })",
        "toEqual({ a: null }, { a: anything(true) })",
        "toEqual(['a', Object('a')], [any(String), any(String)])",
        "toEqual([1, Object(1), 1n, true, Object(true), Symbol()], [any(Number), any(Number), any(BigInt), any(Boolean), any(Boolean), any(Symbol)])",
        "toEqual([[], new Proxy([], {}), Promise.resolve()], [any(Array), any(Array), any(Promise)])",
        "toEqual([{}, null, []], [any(Object), any(Object), any(Object)])",
        "!toEqual([() => 1], [any(Object)]) && toEqual([() => 1], [any(Function)])",
        "toEqual([new Date], [any(Date)]) && !toEqual([1], [any(Date)]) && toEqual([1], [any(Date, true)])",
        "!toEqual([1], [any(String)])",
        "toEqual('abc', stringContaining('bc')) && !toEqual('abc', stringContaining('x')) && !toEqual(1, stringContaining('1'))",
        "toEqual('a\\u4e2dbc', stringContaining('bc')) && toEqual('a\\u4e2dbc', stringContaining('\\u4e2db')) && !toEqual('abc', stringContaining('\\u4e2d')) && toEqual('', stringContaining(''))",
        "toEqual('abc', stringContaining(new String('bc'))) && !toEqual('abc', stringContaining(new String('x')))",
        "toEqual('abc', stringMatching('^a')) && !toEqual('abc', stringMatching('^b')) && toEqual('abc', stringMatching('^b', true)) && !toEqual(1, stringMatching('1'))",
        "toEqual([1, 2, { a: 3 }], arrayContaining([{ a: 3 }, 1])) && !toEqual([1], arrayContaining([2])) && toEqual([], arrayContaining([])) && !toEqual({}, arrayContaining([]))",
        "toEqual({ a: 1, b: { c: 2 } }, objectContaining({ b: { c: 2 } })) && !toEqual({ b: { c: 2, d: 3 } }, objectContaining({ b: { c: 2 } })) && !toEqual(1, objectContaining({}))",
        "toEqual({ b: { c: 2, d: 3 } }, objectContaining({ b: objectContaining({ c: any(Number) }) }))",
        "toEqual(1.001, closeTo(1)) && !toEqual(1.1, closeTo(1)) && toEqual(Infinity, closeTo(Infinity)) && toEqual(1.1, closeTo(1, 0)) && !toEqual(Infinity, closeTo(-Infinity))",
        "!toEqual('1', closeTo(1)) && !toEqual('1', closeTo(1, 2, true)) && toEqual(5, closeTo(1, 2, true))",
        "toEqual(3, custom(n => n === 3)) && !toEqual(3, custom(n => n === 4, true))",
        "toEqual([, 1], [any(String, true), 1]) && toEqual([custom(v => v === undefined)], []) && !toEqual([], [custom(v => v === undefined)])",
        "toEqual(new Map([[1, 'a']]), new Map([[1, any(String)]])) && toEqual(new Set(['a']), new Set([any(String)]))",
        "!deepEquals({ a: 1 }, { a: anything() })",
        "toStrictEqual({ a: 1 }, { a: anything() })",
        "toEqual(Object.defineProperty([], 0, { get: () => 'x' }), []) && toEqual(Object.defineProperty([], 0, { get: () => 'x' }), [any(String)])",
    };
    for (size_t i = 0; i < countof(matching); i++) {
        bool is_right = holds(matching[i]);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", matching[i]);
    }
    js("var asks = { a: any(String), get z() { return 1 } }; var inherits = Object.create(Object.defineProperty({}, 'a', { value: 'x' }), { z: { value: 1, enumerable: true } })");
    CHECK(holds("toEqual(asks, inherits) && !toEqual(inherits, asks) && !toStrictEqual(asks, inherits)"));
    CHECK(holds("!toEqual(asks, Object.defineProperty(inherits, 'a', { value: 'x' }))"));
}

static void asks_objects_with_a_match_method(void)
{
    js("var even = { asymmetricMatch: n => n % 2 === 0 }; class Odd { asymmetricMatch(n) { return n % 2 === 1 } }");
    CHECK(holds("toEqual({ a: 2 }, { a: even }) && !toEqual({ a: 1 }, { a: even }) && toEqual([even], [4]) && toEqual(3, new Odd)"));
    CHECK(holds("toEqual({ a: even }, { a: even }) && !toEqual({ asymmetricMatch: 1 }, { asymmetricMatch: n => true })"));
    CHECK(holds("toEqual({ asymmetricMatch: 1, x: 1 }, { asymmetricMatch: n => true })"));
    CHECK(holds("!deepEquals({ a: 2 }, { a: even })"));
    CHECK(holds("!toEqual(1, { get asymmetricMatch() { return () => true } })"));
    CHECK(holds("matchObject({ a: 2, b: 1 }, { a: even })[0] && !matchObject({ a: 1 }, { a: even })[0]"));
}

static void asks_the_equality_testers(void)
{
    js("var asked = []; var Volume = class { constructor(n) { this.n = n } }");
    js("setTester((a, b) => { asked.push([a, b]); if (a instanceof Volume && b instanceof Volume) return Math.round(a.n) === Math.round(b.n) })");
    CHECK(holds("toEqual({ v: new Volume(1.1) }, { v: new Volume(0.9) }) && !toEqual(new Volume(1), new Volume(3))"));
    CHECK(holds("matchObject({ v: new Volume(1.1), x: 1 }, { v: new Volume(0.9) })[0]"));
    CHECK(holds("!deepEquals(new Volume(1.1), new Volume(0.9))"));
    js("asked.length = 0; toEqual(new Uint8Array([7, 8]), new Uint8Array([7, 8]))");
    CHECK(holds("asked.length === 3 && asked[2][0] === 8"));
    js("setTester((a, b) => { if (a === b && a === 1) return false })");
    CHECK(holds("!toEqual({ a: 1 }, { a: 1 })"));
    js("setTester(() => { throw new SyntaxError }); toEqual(1, 1)");
    CHECK(threw("SyntaxError"));
    js("setTester()");
    CHECK(holds("toEqual({ a: 1 }, { a: 1 })"));
}

static void compares_nodes_of_a_document(void)
{
    js("var Node = class Node { nodeType = 1; nodeName = 'P'; constructor(id) { this.id = id; this.unique = {} ; this.unique[id] = Math.random() } isEqualNode(other) { return this.id === other.id } }");
    CHECK(holds("toEqual(new Node(1), new Node(1)) && !toEqual(new Node(1), new Node(2)) && !deepEquals(new Node(1), new Node(1))"));
    CHECK(holds("toEqual(new Proxy(new Node(1), {}), new Node(1)) && toStrictEqual(new Node(1), new Node(1))"));
    CHECK(holds("!toStrictEqual(new Node(1), new (class Node2 extends Node {})(1)) && toEqual(new Node(1), new (class Node2 extends Node {})(1))"));
    CHECK(holds("matchObject(new Node(1), new Node(1))[0] && matchObject(new Node(1), { id: 1 })[0]"));
}

static void compares_what_bun_objects_hold(void)
{
    CHECK(holds("toEqual(make('URL', 0, 'a'), make('URL', 0, 'a')) && !toEqual(make('URL', 0, 'a'), make('URL', 0, 'b'))"));
    CHECK(holds("!toEqual(Object.assign(make('URL', 0, 'a'), { x: 1 }), make('URL', 0, 'a'))"));
    CHECK(holds("toEqual(make('URL', 0, 'a'), make('Headers', 0, 'a')) && !toStrictEqual(make('URL', 0, 'a'), make('Headers', 0, 'a'))"));
    CHECK(holds("!deepEquals(make('URLSearchParams', 0, 'a'), make('URLSearchParams', 0, 'b')) && node(make('Headers', 0, 'a'), make('Headers', 0, 'a'))"));
    CHECK(holds("toEqual(make('KeyObject', 0, 'a'), make('KeyObject', 0, 'a')) && !toEqual(make('KeyObject', 0, 'a'), make('KeyObject', 0, 'b')) && !toEqual({}, make('KeyObject', 0, 'b'))"));
    CHECK(holds("toEqual(make('CryptoKey', 0, 'a'), make('CryptoKey', 0, 'a')) && !toEqual(make('CryptoKey', 0, 'a'), make('CryptoKey', 0, 'b')) && !toEqual({}, make('CryptoKey', 0, 'b'))"));
}

static void matches_objects(void)
{
    static const char *const matching[] = {
        "deepMatch({ a: 1 }, { a: 1, b: 2 }) && !deepMatch({ a: 1, b: 2 }, { a: 1 }) && !deepMatch({ a: undefined }, {})",
        "deepMatch({ a: { b: 1 } }, { a: { b: 1, c: 2 } }) && !deepMatch({ a: { b: 2 } }, { a: { b: 1 } })",
        "deepMatch({ a: [{ b: 1 }] }, { a: [{ b: 1, c: 2 }] }) && !deepMatch({ a: [1] }, { a: [1, 2] })",
        "deepMatch({ a: 'x' }, Object.create({ a: 'x' }))",
        "(() => { class A { #x = 1 } return deepMatch(new A, new A) && !deepMatch(new A, {}) && deepMatch({}, new A) })()",
        "(() => { class A { #x; constructor(x) { this.#x = x } } return !deepMatch(new A(1), new A(2)) && deepMatch(new A(2), new A(2)) && !deepMatch(new A(1), new Proxy(new A(1), {})) })()",
        "(() => { class A { #m() {} } return deepMatch(new A, {}) && deepMatch({}, new A) })()",
        "deepMatch({ __proto__: null }, {}) && !deepMatch(JSON.parse('{\"__proto__\":1}'), {})",
        "(() => { const a = {}; a.a = a; const b = {}; b.a = b; return deepMatch(a, b) })()",
        "matchObject({ a: 1, b: 2 }, { a: any(Number) })[0] && !matchObject({ a: 1 }, { a: any(String) })[0] && matchObject({ a: any(Number) }, { a: 1 })[0]",
        "matchObject(new Proxy({ a: 1 }, {}), { a: 1 })[0]",
        "!matchObject(Object.assign([1], { x: 1 }), [1])[0]",
        "!deepMatch([], {}) && !deepMatch([], { length: 0 }) && !deepMatch([1], { 0: 1 })",
        "!deepMatch([1], (function () { return arguments })(1)) && !deepMatch([1], new Uint8Array([1]))",
        "!deepMatch([], new Proxy([], {})) && !deepMatch(new Proxy([], {}), []) && !deepMatch(new Proxy([1], {}), new Proxy([1], {}))",
        "!deepMatch(Object.create([]), {}) && !deepMatch(Object.create(new Proxy([], {})), [])",
        "deepMatch([], Object.create([])) && deepMatch([1], { __proto__: Array.prototype, 0: 1 }) && deepMatch(Object.create(Array.prototype), [])",
        "deepMatch(Object.setPrototypeOf([1], null), { 0: 1 }) && deepMatch([1], [1])",
        "!deepMatch(Object.setPrototypeOf([1], null), [1]) && deepMatch(Object.setPrototypeOf([1], null), Object.setPrototypeOf([1], null))",
        "deepMatch([], Array.prototype) && deepMatch(Array.prototype, [])",
        "!matchObject({}, [])[0] && !toEqual(new Uint8Array([1]), objectContaining([1]))",
        "deepMatch(new Proxy({ x: 1 }, { has: () => false }), { x: 1 })",
    };
    for (size_t i = 0; i < countof(matching); i++) {
        bool is_right = holds(matching[i]);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", matching[i]);
    }
    js("deepMatch({})");
    CHECK(threw("TypeError"));
    js("deepMatch(1, {})");
    CHECK(threw("TypeError"));
    js("deepEquals(1)");
    CHECK(threw("TypeError"));
    JSContext *other = lk_context_create(rt, NULL);
    give("foreign", lk_own(other, JS_NewArray(other)));
    CHECK(holds("deepMatch([], foreign) && deepMatch(foreign, []) && !deepMatch(foreign, {})"));
    js("foreign = undefined");
    lk_context_destroy(other);
}

static void shows_the_matchers_in_place_of_what_they_matched(void)
{
    js("var id = any(Number); var received = { id: 7, name: 'x', in: { id: 8, kept: { z: 1 } }, list: [{ id: 9 }, 2] };"
       "var [matched, shown] = matchObject(received, { id, in: { id }, list: [{ id }, 2] })");
    CHECK(holds("matched && shown !== received && received.id === 7 && received.in.id === 8 && received.list[0].id === 9"));
    CHECK(holds("shown.id === id && shown.in.id === id && shown.list[0].id === id && Array.isArray(shown.list) && shown.list[1] === 2"));
    CHECK(holds("shown.in.kept === received.in.kept && Object.keys(shown).join() === 'id,name,in,list'"));
    CHECK(holds("matchObject(received, { name: 'x' })[1] === received && matchObject(received, { id }, false)[1] === received"));
    CHECK(holds("(() => { const [ok, seen] = matchObject(received, { id, name: 'y' }, false); return !ok && seen.id === id && seen.name === 'x' })()"));
    CHECK(holds("(() => { const a = { id: 1 }; a.self = a; const p = { id }; p.self = p; const [ok, seen] = matchObject(a, p); return ok && seen.id === id && seen.self.self === seen.self && seen.self.id === id })()"));
    CHECK(holds("(() => { class A { id = 1; get x() { return 2 } } const [, seen] = matchObject(new A, { id }); return seen instanceof A && seen.id === id && seen.x === 2 })()"));
    CHECK(holds("(() => { const held = []; held.length = 3; held[0] = 1; const [, seen] = matchObject(held, Object.assign([id], { length: 3 })); return seen.length === 3 && !(1 in seen) && seen[0] === id })()"));
}

static void tells_the_type_of_a_constructor(void)
{
    static const struct {
        const char *source;
        int8_t type;
    } rows[] = {
        { "Number", TEST_RUNNER_OF_NUMBER }, { "Boolean", TEST_RUNNER_OF_BOOLEAN }, { "String", TEST_RUNNER_OF_STRING },
        { "Symbol", TEST_RUNNER_OF_SYMBOL }, { "BigInt", TEST_RUNNER_OF_BIGINT }, { "Promise", TEST_RUNNER_OF_PROMISE },
        { "Array", TEST_RUNNER_OF_ARRAY }, { "Object", TEST_RUNNER_OF_OBJECT }, { "Date", TEST_RUNNER_OF_INSTANCE },
        { "(class extends Array {})", TEST_RUNNER_OF_INSTANCE }, { "1", 0 }, { "'String'", 0 },
    };
    for (size_t i = 0; i < countof(rows); i++)
        CHECK(AsymmetricMatcherConstructorType__fromJS(ctx, js(rows[i].source)) == rows[i].type);
    js("var was = Object.getOwnPropertyDescriptor(String.prototype, 'constructor'); Object.defineProperty(String.prototype, 'constructor', { get() { throw new SyntaxError }, configurable: true })");
    CHECK(AsymmetricMatcherConstructorType__fromJS(ctx, js("Date")) == -1);
    CHECK(threw("SyntaxError"));
    js("Object.defineProperty(String.prototype, 'constructor', was)");
}

static void makes_and_runs_regular_expressions(void)
{
    js("var RealRegExp = RegExp; RegExp = null");
    give("made", ExpectStringMatching__compile(ctx, js("'a+\\u4e2d'")));
    js("RegExp = RealRegExp");
    CHECK(holds("made instanceof RegExp && made.source === 'a+\\u4e2d' && made.test('aa\\u4e2d')"));
    CHECK(ExpectStringMatching__compile(ctx, js("'('")) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(ExpectStringMatching__compile(ctx, js("Symbol()")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(JSC__JSValue__toMatch(js("/b/"), ctx, js("'abc'")));
    CHECK(!JSC__JSValue__toMatch(js("/x/"), ctx, js("'abc'")));
    CHECK(!JSC__JSValue__toMatch(js("/1/"), ctx, js("1")));
    CHECK(!JSC__JSValue__toMatch(js("({})"), ctx, js("'1'")));
    js("var global = /a/g");
    CHECK(JSC__JSValue__toMatch(js("global"), ctx, js("'ab'")) && holds("global.lastIndex === 1"));
    CHECK(!JSC__JSValue__toMatch(js("global"), ctx, js("'ab'")) && holds("global.lastIndex === 0"));
    give("made", SnapshotFormat__toRegExp(ctx, js("'x'")));
    CHECK(holds("made.source === 'x'"));
    LkValue invalid = js("'(' + ''");
    CHECK(SnapshotFormat__toRegExp(ctx, invalid) == invalid && !JS_HasException(ctx));
    CHECK(SnapshotFormat__toRegExp(ctx, LK_TRUE) == LK_TRUE);
    LkValue object = js("({})");
    size_t held = runtime->length;
    CHECK(SnapshotFormat__toRegExp(ctx, invalid) == invalid && runtime->length == held + 1);
    CHECK(SnapshotFormat__toRegExp(ctx, object) == object && runtime->length == held + 2);
}

static LkValue calls_what_it_wraps(JSContext *realm, LkCallFrame *frame)
{
    return lk_call(realm, Bun__JSWrappingFunction__getWrappedFunction(frame->callee, realm), frame->this_value, frame->argc, frame->argv);
}

static void wraps_a_matcher_of_the_program(void)
{
    BunString name = lk_to_bun(ctx, lk_decode(js("'toBe\\u4e2d'")));
    give("wrapper", Bun__JSWrappingFunction__create(ctx, &name, calls_what_it_wraps, js("globalThis.matcher = function (n) { return [this.x, n] }")));
    lk_impl_deref(name.impl.wtf);
    collect();
    CHECK(holds("wrapper.name === 'toBe\\u4e2d' && wrapper.length === 0 && Object.getPrototypeOf(wrapper) === Object.prototype"));
    CHECK(holds("Reflect.ownKeys(wrapper).join() === 'length,name' && wrapper.call === undefined && ({ x: 1, wrapper }).wrapper(2).join() === '1,2'"));
    js("new wrapper");
    CHECK(threw("TypeError"));
    CHECK(Bun__JSWrappingFunction__getWrappedFunction(js("wrapper"), ctx) == js("matcher"));
    CHECK(Bun__JSWrappingFunction__getWrappedFunction(js("matcher"), ctx) == LK_EMPTY && Bun__JSWrappingFunction__getWrappedFunction(LK_TRUE, ctx) == LK_EMPTY);
    js("wrapper = matcher = undefined");
}

static void makes_the_modules_once(void)
{
    creating_fails = true;
    CHECK(Bun__Jest__vitestModuleObject(ctx) == LK_EMPTY);
    CHECK(threw("TypeError"));
    creating_fails = false;
    LkValue module = Bun__Jest__testModuleObject(ctx);
    CHECK(module != LK_EMPTY && module == Bun__Jest__testModuleObject(ctx) && module == lk_native_module_BunTest(ctx));
    LkValue vitest = Bun__Jest__vitestModuleObject(ctx);
    CHECK(vitest != module && vitest == lk_native_module_BunTestVitest(ctx) && made_modules == 2);
    give("bunModule", module);
    give("vitestModule", vitest);
    CHECK(holds("bunModule.kind === 'bun' && vitestModule.kind === 'vitest'"));
    js("bunModule = vitestModule = undefined");
    CHECK(ExpectMatcherUtils__getSingleton(ctx) == ExpectMatcherUtils__getSingleton(ctx));
    give("name", Expect__getPrototype(ctx));
    CHECK(holds("name === 'Expect'"));
    give("name", ExpectStatic__getPrototype(ctx));
    CHECK(holds("name === 'ExpectStatic'"));
    give("module", lk_own(ctx, lk_test_module(ctx, lk_decode(js("'/a.test.ts'")))));
    CHECK(holds("module.path === '/a.test.ts'"));
    CHECK(Bun__TestEnvironment__setupFunction(ctx) == lk_peek(js_int32(3)));
    CHECK(Bun__TestGlobals__getRestoreFunction(ctx) == lk_peek(js_int32(4)));
    CHECK(jsFunctionTestEnvironmentModuleOfLastingRealm(ctx, NULL) == lk_peek(js_int32(3)) && lasting_realms == 1);
}

static void a_module_that_failed_is_empty(void)
{
    TestRunnerRealm *realm = test_runner_realm(ctx);
    JSValue made = realm->module;
    realm->module = JS_UNDEFINED;
    creating_fails = true;
    CHECK(Bun__Jest__testModuleObject(ctx) == LK_EMPTY);
    CHECK(threw("TypeError"));
    give("module", Bun__Jest__testModuleObject(ctx));
    creating_fails = false;
    CHECK(holds("Object.keys(module).length === 0"));
    JS_FreeValue(ctx, realm->module);
    realm->module = made;
}

static void knows_the_objects_of_a_retired_realm(void)
{
    static const char *const sources[] = { "({})", "() => 1", "Promise.resolve()", "Math.max", "make", "(() => 1).bind(null)", "new Proxy(() => 1, {})", "new (class A {})" };
    for (size_t i = 0; i < countof(sources); i++) {
        LkValue value = js(sources[i]);
        CHECK(!Bun__JSValue__isFromRetiredTestIsolationRealm(value));
        is_retired = true;
        CHECK(Bun__JSValue__isFromRetiredTestIsolationRealm(value));
        is_retired = false;
    }
    is_retired = true;
    CHECK(!Bun__JSValue__isFromRetiredTestIsolationRealm(js("'text' + 1")));
    JSContext *other = lk_context_create(rt, NULL);
    LkValue foreign = lk_own(other, JS_NewObject(other));
    CHECK(!Bun__JSValue__isFromRetiredTestIsolationRealm(foreign));
    js("var loop = {}; Object.setPrototypeOf(loop, new Proxy(loop, {}))");
    CHECK(!Bun__JSValue__isFromRetiredTestIsolationRealm(js("loop")));
    js("loop = undefined");
    is_retired = false;
    lk_context_destroy(other);
}

static void reacts_to_promises(void)
{
    js("var log = []; var deferred = { name: 'deferred' }; var settled = (...all) => { log.push(all) }");
    js("var fulfil, reject; var first = new Promise(f => fulfil = f), second = new Promise((_, r) => reject = r)");
    CHECK(!ExpectDeferred__isHandled(js("second")));
    ExpectDeferred__callWhenSettled(ctx, js("first"), js("settled"), js("deferred"));
    ExpectDeferred__callWhenSettled(ctx, js("second"), js("settled"), js("deferred"));
    CHECK(ExpectDeferred__isHandled(js("second")));
    js("Promise.prototype.then = null; fulfil(1); reject(2)");
    give("chained", ExpectDeferred__then(ctx, js("first"), js("n => { log.push(n); return n + 1 }")));
    jobs();
    CHECK(holds("log.length === 3 && log[0][0] === 1 && log[0][1] === deferred && log.some(l => l[0] === 2 && l[1] === deferred && l.length === 2) && log.includes(1)"));
    CHECK(holds("chained instanceof Promise && chained.constructor === Promise && chained !== first"));
    LkValue chained = js("chained");
    CHECK(JS_PromiseState(ctx, lk_decode(chained)) == JS_PROMISE_FULFILLED);
    CHECK(lk_own(ctx, JS_PromiseResult(ctx, lk_decode(chained))) == lk_peek(js_int32(2)));
}

static void takes_only_a_deferred_matcher(void)
{
    CHECK(ExpectDeferred__takeThrown(ctx) == LK_EMPTY);
    js("throw new SyntaxError");
    CHECK(ExpectDeferred__takeThrown(ctx) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    js("throw 1");
    CHECK(ExpectDeferred__takeThrown(ctx) == LK_EMPTY && JS_HasException(ctx));
    CHECK(lk_own(ctx, JS_GetException(ctx)) == lk_peek(js_int32(1)));
    js("var thrownMatcher = make('ExpectDeferred', 0); throw thrownMatcher");
    CHECK(ExpectDeferred__takeThrown(ctx) == js("thrownMatcher"));
    CHECK(!JS_HasException(ctx));
}

static void sets_a_cause_if_there_is_none(void)
{
    js("var bare = new Error('a'), caused = new Error('b', { cause: 1 }), frozen = Object.freeze(new Error('c')), bad = { get cause() { throw 1 } }");
    static const char *const names[] = { "bare", "caused", "frozen", "bad", "1" };
    for (size_t i = 0; i < countof(names); i++) {
        ExpectDeferred__setCauseIfNone(ctx, js(names[i]), js("'why'"));
        CHECK(!JS_HasException(ctx));
    }
    CHECK(holds("bare.cause === 'why' && caused.cause === 1 && !('cause' in frozen)"));
}

static void knows_the_kinds_of_a_snapshot(void)
{
    static const struct {
        const char *source;
        uint8_t kind;
    } rows[] = {
        { "({})", TEST_RUNNER_KIND_OBJECT }, { "[]", TEST_RUNNER_KIND_LIST }, { "new Map", TEST_RUNNER_KIND_MAP }, { "new Set", TEST_RUNNER_KIND_SET },
        { "new Date", TEST_RUNNER_KIND_DATE }, { "new TypeError", TEST_RUNNER_KIND_ERROR }, { "/a/", TEST_RUNNER_KIND_REGEXP },
        { "(function () { return arguments })()", TEST_RUNNER_KIND_ARGUMENTS }, { "new WeakMap", TEST_RUNNER_KIND_WEAK_MAP },
        { "new WeakSet", TEST_RUNNER_KIND_WEAK_SET }, { "({ [Symbol.toStringTag]: 'Function' })", TEST_RUNNER_KIND_FUNCTION },
        { "Object(Symbol())", TEST_RUNNER_KIND_SYMBOL }, { "Promise.resolve()", TEST_RUNNER_KIND_PROMISE }, { "new ArrayBuffer(1)", TEST_RUNNER_KIND_LIST },
        { "new Uint8Array(1)", TEST_RUNNER_KIND_LIST }, { "new BigInt64Array(1)", TEST_RUNNER_KIND_OBJECT },
        { "Object.create(Error.prototype)", TEST_RUNNER_KIND_ERROR }, { "Object.assign(new Error, { [Symbol.toStringTag]: 'X' })", TEST_RUNNER_KIND_ERROR },
        { "({ [Symbol.toStringTag]: '\\u4e2d' })", TEST_RUNNER_KIND_OBJECT },
    };
    for (size_t i = 0; i < countof(rows); i++)
        CHECK(SnapshotFormat__kindOf(ctx, js(rows[i].source)) == rows[i].kind);
    SnapshotFormat__kindOf(ctx, js("var endless = new Proxy({}, { getPrototypeOf: () => endless }); endless"));
    CHECK(threw("RangeError"));
    SnapshotFormat__kindOf(ctx, js("({ get [Symbol.toStringTag]() { throw new SyntaxError } })"));
    CHECK(threw("SyntaxError"));
    CHECK(SnapshotFormat__isShortenedByWidth(ctx, js("new Set")) && !SnapshotFormat__isShortenedByWidth(ctx, js("new Date")) && !SnapshotFormat__isShortenedByWidth(ctx, js("'x'")));
}

typedef struct Shown {
    JSValue list;
    int limit;
    bool throws;
} Shown;

static bool show(void *context, LkValue first, LkValue second)
{
    Shown *shown = context;
    JSValue items[] = { first == LK_EMPTY ? js_new_string8(ctx, "(empty)") : lk_dup(first), lk_dup(second) };
    JSValue pair = JS_NewArrayFrom(ctx, 2, items);
    JSValue pushed = JS_Invoke(ctx, shown->list, JS_ATOM_push, 1, vc(&pair));
    JS_FreeValue(ctx, pair);
    JS_FreeValue(ctx, pushed);
    if (shown->throws)
        JS_ThrowSyntaxError(ctx, "no");
    return --shown->limit != 0 && !shown->throws;
}

static void show_properties(LkValue object, bool is_for_vitest, bool is_sorted, uint32_t max_width, Shown *shown)
{
    shown->list = JS_NewArray(ctx);
    SnapshotFormat__forEachProperty(ctx, object, is_for_vitest, is_sorted, max_width, shown, show);
    give("shown", lk_own(ctx, shown->list));
}

static void walks_the_properties_of_a_snapshot(void)
{
    LkValue object = js("var mark = Symbol('m'); ({ [mark]: 0, b: 1, a: 2, 10: 3, 9: 4, '\\u4e2d': 5, '\\u00e9': 6 })");
    show_properties(object, false, true, UINT32_MAX, &(Shown){ 0 });
    CHECK(holds("shown.map(([k]) => String(k)).join() === '10,9,a,b,\\u00e9,\\u4e2d,Symbol(m)' && shown[6][0] === mark && shown[0][1] === 3"));
    show_properties(object, false, false, UINT32_MAX, &(Shown){ 0 });
    CHECK(holds("shown.map(([k]) => String(k)).join() === '9,10,b,a,\\u4e2d,\\u00e9,Symbol(m)'"));
    show_properties(object, false, false, 2, &(Shown){ 0 });
    CHECK(holds("shown.length === 3 && shown[2][0] === '(empty)' && shown[2][1] === 5"));
    show_properties(object, false, false, UINT32_MAX, &(Shown){ .limit = 3 });
    CHECK(holds("shown.length === 3"));
    show_properties(object, false, false, UINT32_MAX, &(Shown){ .throws = true });
    CHECK(threw("SyntaxError"));
    CHECK(holds("shown.length === 1"));
    show_properties(js("({ get a() { throw new SyntaxError } })"), false, false, UINT32_MAX, &(Shown){ 0 });
    CHECK(threw("SyntaxError"));
    show_properties(js("'ab'"), false, false, UINT32_MAX, &(Shown){ 0 });
    CHECK(holds("shown.join('|') === '0,a|1,b'"));
    show_properties(LK_NULL, false, false, UINT32_MAX, &(Shown){ 0 });
    CHECK(threw("TypeError"));
    LkValue mock = js("Object.create({ isMockState: true }, { calls: { value: [], enumerable: true } })");
    show_properties(mock, false, true, UINT32_MAX, &(Shown){ 0 });
    CHECK(holds("shown.map(([k]) => k).join() === 'calls'"));
    show_properties(mock, true, true, UINT32_MAX, &(Shown){ 0 });
    CHECK(holds("shown.map(([k]) => k).join() === 'calls,lastCall,settledResults'"));
}

static void reads_members_for_a_snapshot(void)
{
    CHECK(SnapshotFormat__toNumber(ctx, js("12n")) == 12 && SnapshotFormat__toNumber(ctx, js("2n ** 70n")) == 0x1p70 && SnapshotFormat__toNumber(ctx, js("'1.5'")) == 1.5);
    SnapshotFormat__toNumber(ctx, js("Symbol()"));
    CHECK(threw("TypeError"));
    CHECK(SnapshotFormat__hasIndex(ctx, js("[1]"), 0) && !SnapshotFormat__hasIndex(ctx, js("[1]"), 1));
    CHECK(!SnapshotFormat__hasIndex(ctx, js("'a'"), 0));
    CHECK(threw("TypeError"));
    CHECK(SnapshotFormat__lengthOf(ctx, js("({ length: 1.5 })")) == 2 && SnapshotFormat__lengthOf(ctx, js("'abc'")) == 3 && SnapshotFormat__lengthOf(ctx, js("({})")) == 0
        && SnapshotFormat__lengthOf(ctx, js("({ length: 1e20 })")) == UINT32_MAX && SnapshotFormat__lengthOf(ctx, js("({ length: -1 })")) == 0 && SnapshotFormat__lengthOf(ctx, js("({ length: 0n })")) == 0);
    SnapshotFormat__lengthOf(ctx, js("({ length: 5n })"));
    CHECK(threw("TypeError"));
    SnapshotFormat__lengthOf(ctx, LK_UNDEFINED);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === \"Cannot read properties of undefined (reading 'length')\""));
    CHECK(SnapshotFormat__get(ctx, js("({ ab: 7 })"), (const uint8_t *)"ab", 2) == lk_peek(js_int32(7)));
    CHECK(SnapshotFormat__get(ctx, js("'abc'"), (const uint8_t *)"length", 6) == lk_peek(js_int32(3)));
    CHECK(SnapshotFormat__get(ctx, LK_NULL, (const uint8_t *)"x", 1) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === \"Cannot read properties of null (reading 'x')\""));
    CHECK(SnapshotFormat__getIndex(ctx, js("[5]"), 0) == lk_peek(js_int32(5)) && SnapshotFormat__getIndex(ctx, js("[5]"), 9) == LK_UNDEFINED);
    CHECK(SnapshotFormat__getIndex(ctx, LK_UNDEFINED, 12) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === \"Cannot read properties of undefined (reading '12')\""));
    CHECK(SnapshotFormat__getByValue(ctx, js("({ [mark]: 1 })"), js("mark")) == lk_peek(js_int32(1)));
    CHECK(SnapshotFormat__getByValue(ctx, LK_NULL, js("mark")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === \"Cannot read properties of null (reading 'a symbol')\""));
    CHECK(SnapshotFormat__hasByValue(ctx, js("({ a: 1 })"), js("'a'")) && !SnapshotFormat__hasByValue(ctx, js("({ a: 1 })"), js("'b'")));
    CHECK(!SnapshotFormat__hasByValue(ctx, LK_NULL, js("'b'")));
    CHECK(threw("TypeError"));
    give("target", js("({})"));
    SnapshotFormat__define(ctx, js("target"), js("'__proto__'"), js("1"));
    SnapshotFormat__define(ctx, js("target"), js("'3'"), js("4"));
    CHECK(holds("Object.keys(target).join() === '3,__proto__' && target[3] === 4"));
    give("list", js("var held = {}; [held, 1]"));
    CHECK(SnapshotFormat__includes(js("list"), 2, js("held")) && !SnapshotFormat__includes(js("list"), 1, lk_peek(js_int32(1))) && !SnapshotFormat__includes(js("held"), 1, js("held")));
}

static bool walk(const char *collection, const char *method, uint32_t max_width, Shown *shown)
{
    shown->list = JS_NewArray(ctx);
    bool walked = SnapshotFormat__forEachOfCollection(ctx, js(collection), js(method), max_width, shown, show);
    give("shown", lk_own(ctx, shown->list));
    return walked;
}

static void walks_the_items_of_a_collection(void)
{
    CHECK(walk("new Map([['a', 1], ['b', 2]])", "Map.prototype.entries", 9, &(Shown){ 0 }) && holds("shown.join('|') === 'a,1|b,2'"));
    CHECK(walk("new Map([['a', 1], ['b', 2], ['c', 3]])", "Map.prototype.entries", 1, &(Shown){ 0 }) && holds("shown.length === 2 && shown[1][0] === '(empty)'"));
    CHECK(walk("new Set(['a', 'b'])", "Set.prototype.values", 9, &(Shown){ 0 }) && holds("shown.map(([k, v]) => k + v).join() === 'aundefined,bundefined'"));
    CHECK(!walk("new Set(['a'])", "Set.prototype.entries", 9, &(Shown){ 0 }));
    CHECK(!walk("new Set(['a'])", "Map.prototype.entries", 9, &(Shown){ 0 }));
    CHECK(!walk("new Map", "() => 1", 9, &(Shown){ 0 }));
    CHECK(!walk("[1]", "Map.prototype.entries", 9, &(Shown){ 0 }));
    CHECK(walk("new Map([[1, 1], [2, 2]])", "Map.prototype.entries", 9, &(Shown){ .throws = true }));
    CHECK(threw("SyntaxError"));
    CHECK(holds("shown.length === 1"));
}

static void sees_which_objects_changed(void)
{
    js("var watched = [{ a: 1 }, { get b() { return 1 } }, function f() {}, [1], { c: 1 }, { d: 1 }, { e: 1 }, { f: 1 }]; var shapes = shapesOf(watched)");
    CHECK(holds("changedOf(watched, shapes).join() === '3'"));
    js("watched[0].a = 2; watched[1].x = 1; delete watched[4].c; Object.freeze(watched[5]); Object.setPrototypeOf(watched[6], null); gc()");
    CHECK(holds("changedOf(watched, shapes).join() === '0,1,3,4,5,6'"));
    js("watched[0].a = 1");
    CHECK(holds("changedOf(watched, shapes).join() === '1,3,4,5,6'"));
    js("var fixed = Object.defineProperty({ y: 2 }, 'x', { value: 1 }), twin = Object.defineProperty({ y: 2 }, 'x', { value: 1 })");
    CHECK(holds("deleteOwn(fixed, 'x') && !('x' in fixed) && fixed.y === 2 && !Object.getOwnPropertyDescriptor(twin, 'x').configurable && deleteOwn(fixed, 'none')"));
    CHECK(holds("deleteOwn(new Proxy({ x: 1 }, {}), 'x')"));
}

RUN_TESTS(
    { "compares primitives and plain objects", compares_primitives_and_plain_objects },
    { "compares classes by name", compares_classes_by_name },
    { "a global is of a class of its own", a_global_is_of_a_class_of_its_own },
    { "compares arrays", compares_arrays },
    { "compares collections", compares_collections },
    { "compares buffers", compares_buffers },
    { "compares other built-ins", compares_other_built_ins },
    { "compares errors", compares_errors },
    { "compares cycles", compares_cycles },
    { "comparisons pass on what is thrown", comparisons_pass_on_what_is_thrown },
    { "asks the built-in matchers", asks_the_built_in_matchers },
    { "asks objects with a match method", asks_objects_with_a_match_method },
    { "asks the equality testers", asks_the_equality_testers },
    { "compares nodes of a document", compares_nodes_of_a_document },
    { "compares what the objects of Bun hold", compares_what_bun_objects_hold },
    { "matches objects", matches_objects },
    { "shows the matchers in place of what they matched", shows_the_matchers_in_place_of_what_they_matched },
    { "tells the type of a constructor", tells_the_type_of_a_constructor },
    { "makes and runs regular expressions", makes_and_runs_regular_expressions },
    { "wraps a matcher of the program", wraps_a_matcher_of_the_program },
    { "makes the modules once", makes_the_modules_once },
    { "a module that failed is empty", a_module_that_failed_is_empty },
    { "knows the objects of a retired realm", knows_the_objects_of_a_retired_realm },
    { "reacts to promises", reacts_to_promises },
    { "takes only a deferred matcher", takes_only_a_deferred_matcher },
    { "sets a cause if there is none", sets_a_cause_if_there_is_none },
    { "knows the kinds of a snapshot", knows_the_kinds_of_a_snapshot },
    { "walks the properties of a snapshot", walks_the_properties_of_a_snapshot },
    { "reads members for a snapshot", reads_members_for_a_snapshot },
    { "walks the items of a collection", walks_the_items_of_a_collection },
    { "sees which objects changed", sees_which_objects_changed })
