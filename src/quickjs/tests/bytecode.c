#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkValue through_bytecode(const char *source, int strip, int read)
{
    JSValue code = JS_Eval(ctx, source, strlen(source), "/app/main.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(code))
        return LK_EMPTY;
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE | strip);
    JS_FreeValue(ctx, code);
    if (!bytes)
        return LK_EMPTY;
    JSValue function = JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_BYTECODE | read);
    js_free(ctx, bytes);
    return lk_own(ctx, JS_EvalFunction(ctx, function));
}

static const char *const source =
    "globalThis.made = {"
    "  named: class Named { field = 1; static name() {} },"
    "  derived: class Derived extends Array {},"
    "  anonymous: [class {}][0],"
    "  plain: function plain(a, b) { return a + b },"
    "  getter: class Getter { static get name() { throw new Error('the getter ran') } },"
    "  arrow: () => 1,"
    "  generator: function* generator() {},"
    "  async: async function later() {},"
    "  method: { method() { return super.toString } }.method,"
    "  arrowInConstructor: new (class { constructor() { this.arrow = () => super.toString } })().arrow,"
    "}; undefined";

static void a_stripped_class_does_not_look_native(void)
{
    static const int modes[] = { JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_DEBUG };
    for (int i = 0; i < 2; i++) {
        CHECK(through_bytecode(source, modes[i], 0) == LK_UNDEFINED);
        CHECK(holds("Object.values(made).every(f => !Function.prototype.toString.call(f).includes('[native code]'))"));
        CHECK(holds("Function.prototype.toString.call(made.named) === 'class { [bytecode] }'"));
        CHECK(holds("String(made.derived) === 'class Derived { [bytecode] }'"));
        CHECK(holds("String(made.anonymous) === 'class { [bytecode] }'"));
        CHECK(holds("String(made.getter) === 'class { [bytecode] }'"));
        CHECK(holds("Object.defineProperty(made.derived, 'name', { value: 'Long'.repeat(5000) + 'Name'.repeat(5000) });"
                    "String(made.derived) === 'class ' + made.derived.name + ' { [bytecode] }'"));
        CHECK(holds("String(made.plain) === 'function plain() { [bytecode] }'"));
        CHECK(holds("String(made.arrow) === 'function arrow() { [bytecode] }'"));
        CHECK(holds("String(made.generator) === 'function *generator() { [bytecode] }'"));
        CHECK(holds("String(made.async) === 'async function later() { [bytecode] }'"));
        CHECK(holds("String(made.method) === 'function method() { [bytecode] }'"));
        CHECK(holds("String(made.arrowInConstructor).startsWith('function ')"));
        CHECK(holds("new made.named().field === 1 && new made.derived(3).length === 3 && made.plain(1, 2) === 3"));
    }
    js("delete globalThis.made");
}

static void source_that_is_there_is_printed(void)
{
    CHECK(through_bytecode(source, 0, 0) == LK_UNDEFINED);
    CHECK(holds("Function.prototype.toString.call(made.named) === 'class Named { field = 1; static name() {} }'"));
    CHECK(holds("String(made.plain) === 'function plain(a, b) { return a + b }'"));
    js("delete globalThis.made");
}

static void a_builtin_looks_native_in_every_mode(void)
{
    static const int modes[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_DEBUG };
    for (int i = 0; i < 3; i++) {
        CHECK(through_bytecode(source, modes[i], JS_READ_OBJ_BUILTIN) == LK_UNDEFINED);
        CHECK(holds("String(made.plain) === 'function plain() { [native code] }'"));
        CHECK(holds("String(made.async) === 'function later() { [native code] }'"));
        CHECK(holds("String(made.getter) === 'function () { [native code] }'"));
        CHECK(holds("made.plain(1, 2) === 3"));
    }
    js("delete globalThis.made");
}

static void a_builtin_defines_properties_by_the_own_keys_of_its_literal(void)
{
    static const char *const builtin = "globalThis.define = o => { Object.defineProperty(o, 'a', { value: 1 });"
                                       " Object.defineProperties(o, { b: { get: () => 2 } });"
                                       " Reflect.defineProperty(o, 'c', { get: () => 3 }); return o; }; undefined";
    CHECK(through_bytecode(builtin, JS_WRITE_OBJ_STRIP_DEBUG, JS_READ_OBJ_BUILTIN) == LK_UNDEFINED);
    js("Object.prototype.get = function () {}; Object.prototype.value = 7; Object.prototype.writable = true");
    CHECK(holds("const made = define({}); made.a === 1 && made.b === 2 && made.c === 3"));
    CHECK(holds("let refused; try { Object.defineProperty({}, 'a', { value: 1 }) } catch (e) { refused = e.name } refused === 'TypeError'"));
    js("delete Object.prototype.get; delete Object.prototype.value; delete Object.prototype.writable; delete globalThis.define");
    CHECK(through_bytecode("globalThis.look = (o, k) => Object.getOwnPropertyDescriptor(o, k); undefined",
                           JS_WRITE_OBJ_STRIP_DEBUG, JS_READ_OBJ_BUILTIN) == LK_UNDEFINED);
    CHECK(holds("const trap = () => Object.create({ value: 42, configurable: true });"
                "look(new Proxy({ a: 1 }, { getOwnPropertyDescriptor: trap }), 'a').value === 42"));
    js("delete globalThis.look");
    CHECK(through_bytecode("globalThis.call = (f, a, b, c) => f(a, b, c); undefined", JS_WRITE_OBJ_STRIP_DEBUG, JS_READ_OBJ_BUILTIN)
          == LK_UNDEFINED);
    CHECK(holds("call(Object.defineProperty, {}, 'a', Object.create({ value: 42 })).a === 42"));
    js("delete globalThis.call");
}

static void a_function_of_a_builtin_has_no_prototype_of_its_own(void)
{
    CHECK(through_bytecode(source, JS_WRITE_OBJ_STRIP_DEBUG, JS_READ_OBJ_BUILTIN) == LK_UNDEFINED);
    CHECK(holds("!('prototype' in made.plain) && Object.getOwnPropertyNames(made.plain).join() === 'length,name'"));
    CHECK(holds("Object.getPrototypeOf(new made.plain()) === Object.prototype && new made.named().field === 1 && made.generator().next().done"));
    CHECK(holds("Object.defineProperties(made.plain, Object.getOwnPropertyDescriptors(class { })).prototype.constructor !== made.plain"));
    CHECK(through_bytecode(source, JS_WRITE_OBJ_STRIP_DEBUG, 0) == LK_UNDEFINED);
    CHECK(holds("made.plain.prototype.constructor === made.plain"));
    js("delete globalThis.made");
}

static void the_strings_of_a_tag_stay_frozen(void)
{
    static const int modes[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_DEBUG };
    for (int i = 0; i < 3; i++) {
        CHECK(through_bytecode("globalThis.told = (strings => strings)`a${1}\\u{zz}`; undefined", modes[i], 0) == LK_UNDEFINED);
        CHECK(holds("Object.isFrozen(told) && Object.isFrozen(told.raw) && told.length === 2 && told[1] === undefined && told.raw[1] === '\\\\u{zz}'"));
    }
    js("delete globalThis.told");
}

static void a_native_function_still_looks_native(void)
{
    CHECK(holds("String(Array.fromAsync) === 'function fromAsync() { [native code] }'"));
    CHECK(holds("String(Array.prototype.map).includes('[native code]') && String(Map).includes('[native code]')"));
    CHECK(holds("String((() => {}).bind()).includes('[native code]')"));
    CHECK(holds("String(new Proxy(class A {}, {})).includes('[native code]')"));
}

static void a_property_without_a_name_is_refused(void)
{
    JSValue object = lk_decode(js("({ null: 1 })"));
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, object, 0);
    CHECK(bytes != NULL);
    size_t at = 0;
    while (at + 2 < size && !(bytes[at] == BC_TAG_OBJECT && bytes[at + 1] == 1 && bytes[at + 2] == JS_ATOM_null << 1))
        at++;
    CHECK(at + 2 < size);
    if (at + 2 >= size)
        return;
    bytes[at + 2] = 0;
    memset(bytes + 1, 0xff, 4);
    CHECK(JS_IsException(JS_ReadObject(ctx, bytes, size, 0)));
    CHECK(threw("SyntaxError"));
    js_free(ctx, bytes);
}

RUN_TESTS({ "a stripped class does not look native", a_stripped_class_does_not_look_native },
    { "source that is there is printed", source_that_is_there_is_printed },
    { "a builtin looks native in every mode", a_builtin_looks_native_in_every_mode },
    { "a function of a builtin has no prototype of its own", a_function_of_a_builtin_has_no_prototype_of_its_own },
    { "the strings of a tag stay frozen", the_strings_of_a_tag_stay_frozen },
    { "a native function still looks native", a_native_function_still_looks_native },
    { "a builtin defines properties by the own keys of its literal", a_builtin_defines_properties_by_the_own_keys_of_its_literal },
    { "a property without a name is refused", a_property_without_a_name_is_refused })
