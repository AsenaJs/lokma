#include "harness.h"
#include "../glue/foreach_property.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSValueConst test_field_getter;

bool lk_module_is_field_getter(JSValueConst getter)
{
    return JS_IsObject(getter) && JS_IsObject(test_field_getter) && JS_VALUE_GET_PTR(getter) == JS_VALUE_GET_PTR(test_field_getter);
}

static const LkClass *test_accessor_class;
static uint32_t test_scripts_ended;
static bool test_is_ending;

LkValue Lokma__GetterSetter__create(JSContext *context, LkValue getter, LkValue setter)
{
    JSValue accessor = lk_instance_create(context, test_accessor_class, JS_NULL, NULL);
    if (JS_IsException(accessor))
        return LK_EMPTY;
    LkInstance *instance = lk_instance_of(accessor, test_accessor_class);
    if (getter)
        lk_instance_set_slot(lk_runtime(context), instance, 0, lk_dup(getter));
    if (setter)
        lk_instance_set_slot(lk_runtime(context), instance, 1, lk_dup(setter));
    return lk_own(context, accessor);
}

bool JSGlobalObject__clearExceptionExceptTermination(JSContext *context)
{
    if (test_is_ending) {
        test_scripts_ended++;
        return false;
    }
    if (JS_HasException(context))
        JS_FreeValue(context, JS_GetException(context));
    return true;
}

static void test_each(JSContext *context, void *opaque, const EncodedSlice *key, LkValue value, bool is_symbol, bool is_private_symbol)
{
    CHECK(!is_private_symbol);
    ++*(int *)opaque;
    LkInstance *accessor = lk_instance_of(lk_decode(value), test_accessor_class);
    const char *kind = "value";
    if (accessor)
        kind = JS_IsUndefined(accessor->slots[1]) ? "getter" : JS_IsUndefined(accessor->slots[0]) ? "setter" : "both";
    LkValue arguments[] = {
        lk_own(context, lk_from_slice(context, *key)),
        lk_own(context, JS_NewString(context, kind)),
        accessor ? LK_UNDEFINED : value,
        lk_bool(is_symbol),
    };
    lk_call(context, js("record"), LK_UNDEFINED, countof(arguments), arguments);
}

typedef void TestWalk(LkValue value, JSContext *context, void *opaque, ForeachPropertyEach *each);

static void test_sorted_calling_getters(LkValue value, JSContext *context, void *opaque, ForeachPropertyEach *each)
{
    JSC__JSValue__forEachPropertyOrderedCallingGetters(value, context, opaque, each);
}

static int walk(LkValue object, TestWalk *each_property)
{
    int count = 0;
    js("names = []; values = []");
    each_property(object, ctx, &count, test_each);
    return count;
}

static bool shows(const char *source, TestWalk *each_property, const char *expected)
{
    LkValue object = js(source);
    CHECK(object != LK_EMPTY);
    walk(object, each_property);
    if (JS_HasException(ctx))
        return false;
    give("wanted", lk_own(ctx, JS_NewString(ctx, expected)));
    if (holds("names.join(' ') === wanted"))
        return true;
    const char *text = JS_ToCString(ctx, lk_decode(js("names.join(' ')")));
    printf("     %s\n     expected %s\n     got      %s\n", source, expected, text ? text : "?");
    JS_FreeCString(ctx, text);
    return false;
}

static void test_start(void)
{
    test_accessor_class = lk_class_register(rt, "GetterSetter", 2, NULL);
    js("var names, values, wanted;"
       "function record(key, kind, value, isSymbol) {"
       "  names.push((isSymbol ? `[Symbol(${key})]` : key) + '=' + kind);"
       "  values.push(value);"
       "}");
}

/// Made with `Bun.inspect` of the stock Bun 1.5.0, as it is and with `sorted: true`.
static const struct {
    const char *source;
    const char *plain;
    const char *sorted;
} test_shapes[] = {
    { "({ a: 1, b: 2 })",
        "a=value b=value",
        "a=value b=value" },
    { "({})",
        "",
        "" },
    { "({ b: 1, a: 2, 10: 3, 2: 4 })",
        "2=value 10=value b=value a=value",
        "10=value 2=value a=value b=value" },
    { "({ [Symbol('s')]: 1, a: 2, [Symbol('t')]: 3, b: 4 })",
        "[Symbol(s)]=value a=value [Symbol(t)]=value b=value",
        "a=value b=value [Symbol(s)]=value [Symbol(t)]=value" },
    { "({ [Symbol('s')]: 1, 5: 2, a: 3 })",
        "5=value a=value [Symbol(s)]=value",
        "5=value a=value [Symbol(s)]=value" },
    { "({ get a() { return 1; }, b: 2 })",
        "a=getter b=value",
        "a=getter b=value" },
    { "({ set a(v) {}, get b() { return 1; }, get c() { return 1; }, set c(v) {} })",
        "a=setter b=getter c=both",
        "a=setter b=getter c=both" },
    { "({ [Symbol('s')]: 1, get a() { return 1; }, [Symbol.toStringTag]: 'Tag' })",
        "a=getter [Symbol(s)]=value [Symbol(Symbol.toStringTag)]=value",
        "[Symbol(Symbol.toStringTag)]=value a=getter [Symbol(s)]=value" },
    { "({ a: 1, [Symbol.toStringTag]: 'Tag' })",
        "a=value",
        "[Symbol(Symbol.toStringTag)]=value a=value" },
    { "({ constructor: 1, a: 2 })",
        "a=value",
        "a=value" },
    { "({ ['__proto__']: 1, a: 2 })",
        "__proto__=value a=value",
        "__proto__=value a=value" },
    { "({ __esModule: true, a: 1 })",
        "__esModule=value a=value",
        "__esModule=value a=value" },
    { "Object.create({ __esModule: true, a: 1 }, { b: { value: 1, enumerable: true } })",
        "b=value a=value",
        "b=value" },
    { "Object.create(null, { a: { value: 1, enumerable: true }, b: { value: 2 } })",
        "a=value",
        "a=value" },
    { "Object.create({ a: 1, b: 2 })",
        "a=value b=value",
        "" },
    { "Object.create({ get a() { return 1; }, b: 2 })",
        "a=getter b=value",
        "" },
    { "Object.assign(Object.create({ a: 1, b: 2 }), { b: 3 })",
        "b=value a=value",
        "b=value" },
    { "Object.defineProperty(Object.create({ a: 1, b: 2 }), 'a', { value: 1 })",
        "b=value",
        "" },
    { "Object.defineProperty({}, 'hidden', { value: 1 })",
        "",
        "" },
    { "Object.defineProperty({ a: 1 }, 'hidden', { get() { return 1; } })",
        "a=value",
        "a=value" },
    { "Object.create(Object.create(Object.create(Object.create(Object.create(Object.create(Object.create({ p8: 1 }, { p7: { value: 1, enumerable: true } }), { p6: { value: 1, enumerable: true } }), { p5: { value: 1, enumerable: true } }), { p4: { value: 1, enumerable: true } }), { p3: { value: 1, enumerable: true } }), { p2: { value: 1, enumerable: true } }), { p1: { value: 1, enumerable: true } })",
        "p1=value p2=value p3=value p4=value p5=value p6=value",
        "p1=value" },
    { "[1, 2, 3, 4, 5, 6, 7, 8].reduce((proto, i) => Object.create(proto, { ['p' + i]: { get() { return i; }, enumerable: true } }), {})",
        "p8=getter p7=getter p6=getter p5=getter p4=getter",
        "p8=getter" },
    { "Object.create(Object.create({ deep: 1 }))",
        "deep=value",
        "" },
    { "new (class A { x = 1; #secret = 2; foo() {} get bar() { return 1; } })()",
        "x=value foo=value bar=getter",
        "x=value" },
    { "new (class A { x = 1; foo() {} [Symbol('m')]() {} bar() {} })()",
        "x=value foo=value [Symbol(m)]=value bar=value",
        "x=value" },
    { "new (class A { #secret = 2; foo() {} })()",
        "foo=value",
        "" },
    { "new (class A { foo() {} static bar() {} })()",
        "foo=value",
        "" },
    { "new (class B extends class A { a = 1; foo() {} shared() {} } { b = 2; bar() {} shared() {} })()",
        "a=value b=value bar=value shared=value foo=value",
        "a=value b=value" },
    { "new (class B extends class A { get x() { return 1; } foo() {} } { bar() {} })()",
        "bar=value x=getter foo=value",
        "" },
    { "new (class A { set only(v) {} })()",
        "only=setter",
        "" },
    { "new (class A { get [Symbol.toStringTag]() { return 'T'; } a = 1; })()",
        "a=value",
        "a=value" },
    { "new (class A { constructor() { this.z = 1; this.y = 2; delete this.z; this.z = 3; } })()",
        "y=value z=value",
        "y=value z=value" },
    { "new (function Old() { this.a = 1; })()",
        "a=value",
        "a=value" },
    { "Object.freeze({ a: 1, b: [1] })",
        "a=value b=value",
        "a=value b=value" },
    { "(() => { const o = { a: 1 }; o.self = o; return o; })()",
        "a=value self=value",
        "a=value self=value" },
    { "({ f() {}, g: () => {}, h: class K {}, async i() {}, *j() {} })",
        "f=value g=value h=value i=value j=value",
        "f=value g=value h=value i=value j=value" },
    { "Object.create(function () {})",
        "length=value name=value prototype=value",
        "" },
    { "Object.create(Object.assign(function () {}, { a: 1 }))",
        "length=value name=value prototype=value a=value",
        "" },
    { "Object.create(new Proxy({ a: 1, b: 2 }, {}))",
        "a=value b=value",
        "" },
    { "Object.create(new Proxy({ a: 1 }, { get(t, k) { if (k === 'a') throw 1; return t[k]; } }))",
        "",
        "" },
    { "Object.create(Object.setPrototypeOf(new Uint8Array(0), { 0: 42, '-0': 1, '1.5': 2, 'NaN': 3, x: 4, '01': 5 }))",
        "x=value 01=value",
        "" },
    { "({ '\\u{1f600}': 1, '\\uffee': 2, z: 3 })",
        "\U0001f600=value \uffee=value z=value",
        "z=value \U0001f600=value \uffee=value" },
    { "Object.create(new Proxy({ a: 1 }, { getPrototypeOf() { return { c: 1 }; } }))",
        "a=value c=value",
        "" },
    { "({ __proto__: { x: 1, [Symbol('in proto')]: 2, y: 3 }, own: 1 })",
        "own=value x=value [Symbol(in proto)]=value y=value",
        "own=value" },
    { "({ __proto__: { x: 1, [Symbol('in proto')]: 2, y: 3, get z() { return 1; } }, own: 1 })",
        "own=value x=value y=value z=getter [Symbol(in proto)]=value",
        "own=value" },
    { "({ undefined: undefined, null: null, 'a b': 1, 'ü': 2, '你': 3 })",
        "undefined=value null=value a b=value ü=value 你=value",
        "a b=value null=value undefined=value ü=value 你=value" },
    { "({ get throws() { throw new Error('x'); }, a: 1 })",
        "throws=getter a=value",
        "a=value throws=getter" },
    { "({ __proto__: { get throws() { throw new Error('x'); } }, a: 1 })",
        "a=value throws=getter",
        "a=value" },
    { "({ length: 3, name: 'n' })",
        "length=value name=value",
        "length=value name=value" },
    { "({ then: 1, toString() { return 'x'; }, valueOf: 2 })",
        "then=value toString=value valueOf=value",
        "then=value toString=value valueOf=value" },
    { "({ __proto__: { constructor: 5, toString: 1 } })",
        "toString=value",
        "" },
    { "(() => { const o = { a: 1, b: 2, c: 3 }; delete o.b; o.b = 4; return o; })()",
        "a=value c=value b=value",
        "a=value b=value c=value" },
    { "(() => { const o = {}; for (let i = 0; i < 40; i++) o['k' + i] = i; return o; })()",
        "k0=value k1=value k2=value k3=value k4=value k5=value k6=value k7=value k8=value k9=value k10=value k11=value k12=value k13=value k14=value k15=value k16=value k17=value k18=value k19=value k20=value k21=value k22=value k23=value k24=value k25=value k26=value k27=value k28=value k29=value k30=value k31=value k32=value k33=value k34=value k35=value k36=value k37=value k38=value k39=value",
        "k0=value k1=value k10=value k11=value k12=value k13=value k14=value k15=value k16=value k17=value k18=value k19=value k2=value k20=value k21=value k22=value k23=value k24=value k25=value k26=value k27=value k28=value k29=value k3=value k30=value k31=value k32=value k33=value k34=value k35=value k36=value k37=value k38=value k39=value k4=value k5=value k6=value k7=value k8=value k9=value" },
    { "Object.create({ [Symbol.toStringTag]: 'P', a: 1 })",
        "a=value",
        "" },
    { "Object.create({ [Symbol.toStringTag]: 'P', get a() { return 1; } })",
        "a=getter [Symbol(Symbol.toStringTag)]=value",
        "" },
    { "Object.create(Object.defineProperty({ get a() { return 1; } }, '__esModule', { value: true }))",
        "a=getter",
        "" },
    { "Object.create(Object.create(null, { hidden: { value: 1 } }))",
        "hidden=value",
        "" },
    { "Object.create(Object.create({ far: 1 }), { hidden: { value: 1 } })",
        "far=value",
        "" },
    { "Object.create(Object.create({ far: 1 }, { near: { value: 1 } }), { hidden: { value: 1 } })",
        "near=value far=value",
        "" },
    { "Reflect.construct(Object, [], class Named { m() {} })",
        "m=value",
        "" },
};

static void test_shapes_of_bun(void)
{
    for (size_t i = 0; i < countof(test_shapes); i++) {
        size_t mark = lk_scope_open(runtime);
        CHECK(shows(test_shapes[i].source, JSC__JSValue__forEachProperty, test_shapes[i].plain));
        CHECK(shows(test_shapes[i].source, JSC__JSValue__forEachPropertyOrdered, test_shapes[i].sorted));
        lk_scope_close(runtime, mark);
    }
}

static void test_not_indexed(void)
{
    TestWalk *each = JSC__JSValue__forEachPropertyNonIndexed;
    CHECK(shows("Object.assign([1, 2], { [Symbol('s')]: 2, extra: 1 })", each, "extra=value [Symbol(s)]=value"));
    CHECK(shows("Object.defineProperty([1], 'get', { get() { return 1; }, enumerable: true })", each, "get=getter"));
    CHECK(shows("Object.assign([, , 3], { x: 1 })", each, "x=value"));
    CHECK(shows("(() => { const a = [1]; a[5000000] = 2; a.x = 1; return a; })()", each, "x=value"));
    CHECK(shows("[1, 2, 3]", each, ""));
    CHECK(shows("Object.assign(new Uint8Array(4), { x: 1 })", each, "x=value"));
    CHECK(shows("Object.defineProperty([1], 'hidden', { value: 1 })", each, ""));
    CHECK(shows("new (class List extends Array { method() {} })()", each, ""));
    CHECK(shows("(function () { arguments.x = 1; return arguments; })(1, 2)", each, "x=value"));
}

static void test_description_of_a_symbol(void)
{
    TestWalk *each = JSC__JSValue__forEachProperty;
    CHECK(shows("Object(Symbol('b'))", each, "description=value toString=value valueOf=value [Symbol(Symbol.toPrimitive)]=value"));
    CHECK(holds("values[0] === 'b'"));
    CHECK(shows("Object.create(Object(Symbol('b')))", each, "description=value toString=value valueOf=value [Symbol(Symbol.toPrimitive)]=value"));
    CHECK(holds("values[0] === undefined"));
}

static void test_calling_getters(void)
{
    TestWalk *each = JSC__JSValue__forEachPropertyCallingOwnGetters;
    CHECK(shows("({ get a() { return this.b + 1; }, b: 2 })", each, "a=value b=value"));
    CHECK(holds("values.join() === '3,2'"));
    CHECK(shows("({ get a() { throw 1; }, set b(v) {}, c: 1 })", each, "a=getter b=value c=value"));
    CHECK(holds("values[1] === undefined"));
    CHECK(shows("({ __proto__: { get far() { return 1; } }, get near() { return 2; } })", each, "near=value far=getter"));
    each = test_sorted_calling_getters;
    CHECK(shows("({ c: 1, get b() { return 5; }, get a() { throw 1; } })", each, "a=getter b=value c=value"));
    CHECK(holds("values[1] === 5"));
}

static void test_sure_of_hidden(void)
{
    static const struct {
        const char *source;
        bool is_sure;
    } cases[] = {
        { "({ a: 1 })", true },
        { "({})", true },
        { "({ get a() { return 1; } })", false },
        { "({ 1: 1 })", false },
        { "[1]", false },
        { "Object.defineProperty({ a: 1 }, 'b', { value: 1 })", false },
        { "(() => {})", false },
        { "new Error('x')", false },
        { "new Proxy({}, {})", false },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        int count = 0;
        js("names = []; values = []");
        CHECK(JSC__JSValue__forEachPropertyOrderedCallingGetters(js(cases[i].source), ctx, &count, test_each) == cases[i].is_sure);
    }
}

static void test_with_hidden(void)
{
    TestWalk *each = JSC__JSValue__forEachPropertyOrderedWithNonEnumerable;
    CHECK(shows("Object.defineProperty({ z: 1 }, 'a', { value: 1 })", each, "a=value z=value"));
    CHECK(shows("Object.defineProperty({ z: 1 }, Symbol.toStringTag, { value: 1 })", each, "z=value"));
    CHECK(shows("Object.assign([7], { x: 1 })", each, "0=value x=value"));
    CHECK(shows("Object.assign(function () {}, { x: 1 })", each, "x=value"));
    CHECK(shows("Object.assign(class { static method() {} }, { x: 1 })", each, "method=value x=value"));
    CHECK(shows("Object.assign(new String('ab'), { x: 1 })", each, "x=value"));
    CHECK(shows("Object.assign(/x/, { x: 1 })", each, "x=value"));
    CHECK(shows("new Proxy({ a: 1 }, {})", each, ""));
    CHECK(shows("new Proxy({ a: 1 }, { ownKeys() { throw new TypeError('trap'); } })", each, ""));
    CHECK(shows("Object.assign(new Uint8Array(4), { x: 1 })", each, "x=value"));
    give("large", js("Object.assign(new Uint8Array(50000000), { x: 1 })"));
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (16 << 20));
    CHECK(shows("large", each, "x=value"));
    JS_SetMemoryLimit(rt, 0);
    js("delete globalThis.large");
}

static LkValue test_native_getter(JSContext *context, LkCallFrame *frame)
{
    LkValue own = lk_own(context, JS_GetPropertyStr(context, lk_decode(frame->this_value), "own"));
    if (own == LK_UNDEFINED) {
        JS_ThrowTypeError(context, "wrong receiver");
        return LK_EMPTY;
    }
    return own;
}

static void test_native_accessor(void)
{
    LkValue prototype = js("({ method() {} })");
    JSAtom name = JS_NewAtom(ctx, "href");
    JS_DefinePropertyGetSet(ctx, lk_decode(prototype), name, lk_new_host_function(ctx, "get href", 0, test_native_getter, false), JS_UNDEFINED, JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, name);
    give("prototype", prototype);
    CHECK(shows("Object.assign(Object.create(prototype), { own: 6 })", JSC__JSValue__forEachProperty, "own=value method=value href=value"));
    CHECK(holds("values[2] === 6"));
    CHECK(shows("Object.create(prototype)", JSC__JSValue__forEachProperty, "method=value href=value"));
    CHECK(holds("values[1] === undefined"));
    CHECK(shows("prototype", JSC__JSValue__forEachPropertyOrdered, "href=value method=value"));
    js("delete globalThis.prototype");
}

static void test_field_of_a_module(void)
{
    LkValue object = js("Object.create({ get field() { return 5 } })");
    give("fielded", object);
    CHECK(shows("fielded", JSC__JSValue__forEachProperty, "field=getter"));
    test_field_getter = lk_decode(js("Object.getOwnPropertyDescriptor(Object.getPrototypeOf(fielded), 'field').get"));
    CHECK(shows("fielded", JSC__JSValue__forEachProperty, "field=value"));
    CHECK(holds("values[0] === 5"));
    test_field_getter = JS_UNDEFINED;
    js("delete globalThis.fielded");
}

static void test_changes_while_walking(void)
{
    js("changing = { a: 1, b: { c: 1 }, d: 3 };"
       "oldRecord = record;"
       "record = (...given) => { oldRecord(...given); for (let i = 0; i < 50; i++) changing['k' + i] = i; delete changing.b; delete changing.d; }");
    CHECK(shows("changing", JSC__JSValue__forEachProperty, "a=value b=value d=value"));
    CHECK(holds("values[1].c === 1 && values[2] === 3"));
    js("changing = { get a() { return 1; }, b: 2, c: 3 }; record = (...given) => { oldRecord(...given); delete changing.b; }");
    CHECK(shows("changing", JSC__JSValue__forEachProperty, "a=getter c=value"));
    js("changed = { a: 1, b: 2, c: 3 }; changing = Object.create(changed);"
       "record = (...given) => { oldRecord(...given); if (given[0] === 'a') Object.defineProperty(changed, 'b', { get() { throw 1; }, enumerable: true }); }");
    CHECK(shows("changing", JSC__JSValue__forEachProperty, "a=value c=value"));
    js("changed = { a: 1, b: 2, c: 3 }; changing = Object.create(changed);"
       "record = (...given) => { oldRecord(...given); if (given[0] === 'a') Object.defineProperty(changed, 'b', { get() { return 7; }, enumerable: true }); }");
    CHECK(shows("changing", JSC__JSValue__forEachProperty, "a=value b=value c=value"));
    CHECK(holds("values[1] === 7"));
    js("record = oldRecord");
}

static void test_exception_stops(void)
{
    static const char *const sources[] = {
        "({ a: 1, b: 2 })", "({ get a() { return 1; }, b: 2 })", "Object.create({ a: 1, b: 2 })", "Object.assign([], { a: 1, b: 2 })",
    };
    TestWalk *const walks[] = {
        JSC__JSValue__forEachProperty, JSC__JSValue__forEachPropertyNonIndexed, JSC__JSValue__forEachPropertyCallingOwnGetters,
        JSC__JSValue__forEachPropertyOrdered, test_sorted_calling_getters, JSC__JSValue__forEachPropertyOrderedWithNonEnumerable,
    };
    js("oldRecord = record; record = () => { throw new RangeError('stop'); }");
    for (size_t i = 0; i < countof(sources); i++) {
        for (size_t j = 0; j < countof(walks); j++) {
            int count = walk(js(sources[i]), walks[j]);
            CHECK(count <= 1);
            CHECK(!count || threw("RangeError"));
        }
    }
    js("record = oldRecord");
    walk(js("Object.create(new Proxy({}, { ownKeys() { throw new TypeError('trap'); } }))"), JSC__JSValue__forEachProperty);
    CHECK(threw("TypeError"));
    walk(js("Object.create(new Proxy({}, { getPrototypeOf() { throw new TypeError('trap'); } }))"), JSC__JSValue__forEachProperty);
    CHECK(threw("TypeError"));
}

static void test_termination_stays(void)
{
    test_is_ending = true;
    test_scripts_ended = 0;
    CHECK(walk(js("({ get a() { throw new RangeError('end'); }, b: 1 })"), JSC__JSValue__forEachPropertyCallingOwnGetters) == 0);
    CHECK(test_scripts_ended == 1);
    CHECK(threw("RangeError"));
    test_is_ending = false;
}

static void test_not_objects(void)
{
    static const char *const sources[] = { "1", "'text'", "null", "undefined", "Symbol('s')", "10n" };
    for (size_t i = 0; i < countof(sources); i++) {
        CHECK(walk(js(sources[i]), JSC__JSValue__forEachProperty) == 0);
        CHECK(walk(js(sources[i]), JSC__JSValue__forEachPropertyOrdered) == 0);
        CHECK(!JSC__JSValue__forEachPropertyOrderedCallingGetters(js(sources[i]), ctx, NULL, test_each));
    }
}

static void test_globals(void)
{
    js("globalThis.mine = 1");
    walk(js("globalThis"), JSC__JSValue__forEachProperty);
    CHECK(holds("names.includes('mine=value') && !names.includes('Array=value') && !names.includes('hasOwnProperty=value')"));
    JSContext *other = lk_context_create(rt, NULL);
    JSValue global = JS_GetGlobalObject(other);
    JS_FreeValue(other, JS_Eval(other, "globalThis.theirs = 1", 21, "other.js", JS_EVAL_TYPE_GLOBAL));
    give("other", lk_peek(global));
    walk(js("other"), JSC__JSValue__forEachProperty);
    CHECK(holds("names.includes('theirs=value') && !names.includes('Array=value')"));
    CHECK(shows("Object.create(other)", JSC__JSValue__forEachProperty, ""));
    CHECK(shows("Object.assign(Object.create(other.Object.prototype), { a: 1 })", JSC__JSValue__forEachProperty, "a=value"));
    js("Object.setPrototypeOf(globalThis, { inherited: 1 })");
    walk(js("globalThis"), JSC__JSValue__forEachProperty);
    CHECK(holds("names.includes('inherited=value')"));
    walk(js("Object.create(globalThis)"), JSC__JSValue__forEachProperty);
    CHECK(holds("names.includes('inherited=value')"));
    js("Object.setPrototypeOf(globalThis, Object.prototype)");
    js("delete globalThis.other; delete globalThis.mine; names = values = undefined");
    JS_FreeValue(other, global);
    lk_context_destroy(other);
}

RUN_TESTS({ "start", test_start }, { "shapes that Bun prints", test_shapes_of_bun }, { "without indices", test_not_indexed },
    { "getters are called", test_calling_getters }, { "a symbol shows its description", test_description_of_a_symbol },
   { "sure to have no hidden property", test_sure_of_hidden },
    { "hidden properties", test_with_hidden }, { "accessors of native classes", test_native_accessor },
    { "the getters of a module are values", test_field_of_a_module },
    { "the object changes", test_changes_while_walking }, { "an exception stops the walk", test_exception_stops },
    { "the termination stays", test_termination_stays }, { "what is no object", test_not_objects }, { "global objects", test_globals })
