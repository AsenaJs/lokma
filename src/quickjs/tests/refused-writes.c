#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Whether `code` in strict mode throws a TypeError with `message`.
static bool refuses(const char *code, const char *message)
{
    give("code", lk_own(ctx, JS_NewString(ctx, code)));
    give("message", lk_own(ctx, JS_NewString(ctx, message)));
    if (holds("var seen = undefined; try { Function('\"use strict\";' + code)() } catch (error) { seen = error }"
              "seen instanceof TypeError && seen.message === message"))
        return true;
    const char *text = JS_ToCString(ctx, lk_decode(js("code + ': ' + seen")));
    printf("     %s\n", text);
    JS_FreeCString(ctx, text);
    return false;
}

static void assignments(void)
{
    static const char *const refused[] = {
        "({ get a() {} }).a = 1",
        "Object.create({ get a() {} }).a = 1",
        "Object.freeze({ a: 1 }).a = 2",
        "Object.create(Object.freeze({ a: 1 })).a = 2",
        "Object.freeze([1])[0] = 2",
        "Object.freeze([])[0] = 2",
        "Object.freeze([])[2147483648] = 1",
        "Object.freeze([]).push(1)",
        "Object.freeze([2, 1]).sort()",
        "'text'.length = 1",
        "'text'[0] = 1",
        "'text'.other = 1",
        "const c = 1; c = 2",
        "undefined = 1",
        "new Map().size = 1",
    };
    for (size_t i = 0; i < countof(refused); i++)
        CHECK(refuses(refused[i], "Attempted to assign to readonly property."));
    const char *message = "Attempting to define property on object that is not extensible.";
    CHECK(refuses("Object.freeze({}).a = 1", message));
    CHECK(refuses("Object.freeze([]).a = 1", message));
    CHECK(refuses("Object.defineProperty(Object.freeze({}), 'a', { value: 1 })", message));
    CHECK(refuses("delete Object.freeze({ a: 1 }).a", "Unable to delete property."));
    CHECK(refuses("Object.freeze([])[4294967295] = 1", message));
    CHECK(refuses("Object.freeze([1]).pop()", "Unable to delete property."));
    CHECK(refuses("Object.seal([1]).length = 0", "Unable to delete property."));
}

static void definitions(void)
{
    static const char *const refused[][2] = {
        { "{ value: 1 }, { value: 2 }", "Attempting to change value of a readonly property." },
        { "{ value: 1 }, { writable: true }", "Attempting to change writable attribute of unconfigurable property." },
        { "{ value: 1 }, { enumerable: true }", "Attempting to change enumerable attribute of unconfigurable property." },
        { "{ value: 1 }, { configurable: true }", "Attempting to change configurable attribute of unconfigurable property." },
        { "{ value: 1 }, { get() {} }", "Attempting to change access mechanism for an unconfigurable property." },
        { "{ get() {} }, { value: 1 }", "Attempting to change access mechanism for an unconfigurable property." },
        { "{ get() {} }, { get() {} }", "Attempting to change the getter of an unconfigurable property." },
        { "{ set(v) {} }, { set(v) {} }", "Attempting to change the setter of an unconfigurable property." },
        { "{ get() {} }, { get() {}, set: undefined }", "Attempting to change the getter of an unconfigurable property." },
        { "{ get() {} }, { get() {}, set(v) {} }", "Attempting to change the setter of an unconfigurable property." },
    };
    char code[256];
    for (size_t i = 0; i < countof(refused); i++) {
        snprintf(code, sizeof(code), "const o = {}; for (const how of [%s]) Object.defineProperty(o, 'a', how)", refused[i][0]);
        CHECK(refuses(code, refused[i][1]));
    }
    CHECK(refuses("Object.defineProperty(new String('abc'), 0, { value: 'x' })", "Attempting to change value of a readonly property."));
    CHECK(refuses("Object.defineProperty(new String('abc'), 0, { get() {} })", "Attempting to change access mechanism for an unconfigurable property."));
}

static void sloppy_code_does_not_throw(void)
{
    CHECK(holds("var frozen = Object.freeze({ a: 1 }); frozen.a = 2; frozen.b = 3; delete frozen.a; 'text'.other = 1; frozen.a === 1 && !('b' in frozen)"));
    CHECK(holds("Reflect.defineProperty(frozen, 'a', { value: 2 }) === false && Reflect.set(frozen, 'a', 2) === false"));
}

RUN_TESTS(
    { "assignments", assignments },
    { "definitions", definitions },
    { "sloppy code does not throw", sloppy_code_does_not_throw })
