#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Whether running a script has moved the number.
static bool moves(const char *source)
{
    uint64_t before = rt->surroundings;
    js(source);
    CHECK(!JS_HasException(ctx));
    return rt->surroundings != before;
}

/// Twice: many a function, value or layout is only made when somebody wants it for the first time.
static bool stands_still(const char *source)
{
    moves(source);
    return !moves(source);
}

static void prepare(void)
{
    js("globalThis.A = class { m() { return 1; } get g() { return 2; } }; globalThis.B = class extends A { constructor() { super(); this.b = 1; } }; globalThis.b = new B(); globalThis.plain = { x: 1 };"
       "globalThis.n = 0; undefined");
}

/// What a program does all the time.
static void warm_programs_do_not_move_it(void)
{
    static const char *const usual[] = {
        "({ a: 1, b: 2 }).c = 3",
        "b.b = 5; b.m() + b.g",
        "new B().b",
        "[1, 2, 3].map(x => ({ x })).filter(o => o.x > 1).length",
        "{ const l = []; for (let i = 0; i < 100; i++) l.push(i); [...l].concat(l).join().length }",
        "JSON.stringify({ a: [1, { b: 2 }] })",
        "Object.freeze({ q: 1 })",
        "Object.keys(plain).length + Object.assign({}, plain, { y: 2 }).y",
        "(() => { const o = Object.create(A.prototype); o.own = 1; return o.m(); })()",
        "'abc'.replace(/b/g, 'x') + `${plain.x}`",
        "try { null.x } catch (e) { e.message }",
        "(function () { return this; }).call(5)",
        "n++; globalThis.n = n + 1",
        "new Map([[1, 2]]).get(1); new Set([1]).has(1); Promise.resolve(1).then(x => x); undefined",
        "A.prototype.m = A.prototype.m",
        "(class { m() {} }).name; undefined",
    };
    prepare();
    for (size_t i = 0; i < countof(usual); i++)
        if (!stands_still(usual[i])) {
            CHECK(!"it moves");
            printf("     %s\n", usual[i]);
        }
}

/// Whatever changes the layout of something that everybody takes for granted.
static void it_moves_with_each_layout(void)
{
    static const char *const changes[] = {
        "A.prototype.more = 1",
        "delete A.prototype.more",
        "Object.defineProperty(A.prototype, 'm', { get: () => 3, configurable: true })",
        "Object.defineProperty(A.prototype, 'm', { enumerable: true })",
        "Object.freeze(B.prototype)",
        "Object.preventExtensions(A.prototype)",
        "Object.setPrototypeOf(Object.getPrototypeOf(Object.getPrototypeOf(new (class X extends Array {})())), null)",
        "Object.prototype.above = 1",
        "delete Object.prototype.above",
        "Array.prototype[5] = 1",
        "delete Array.prototype[5]",
        "Array.prototype.push(1); Array.prototype.length = 0",
        "Array.extra = 1",
        "Map.prototype.extra = 1",
        "Function.prototype.extra = 1",
        "Object.defineProperty(Object, Symbol.hasInstance, { value: () => true, configurable: true })",
    };
    prepare();
    for (size_t i = 0; i < countof(changes); i++)
        if (!moves(changes[i])) {
            CHECK(!"it stands still");
            printf("     %s\n", changes[i]);
        }
}

/// Arrays are walked in the usual way until somebody writes a value, which changes no layout.
static void it_moves_when_a_loop_means_something_else(void)
{
    js("globalThis.next = Object.getPrototypeOf([][Symbol.iterator]()).next; undefined");
    CHECK(ctx->std_array_iterator);
    CHECK(moves("Object.getPrototypeOf([][Symbol.iterator]()).next = function () { return next.call(this); }"));
    CHECK(!ctx->std_array_iterator);
}

/// Machine code that has learned a step from layout to layout with ordinary objects takes it with a prototype too, whose layout is the same.
static void it_moves_when_machine_code_changes_a_prototype(void)
{
    static const char *const steps[] = {
        "globalThis.step = o => { o.z = 1; }",
        "globalThis.step = o => { o.n = o.m.bind(o); }",
        "globalThis.step = o => { o.a = 1; o.b = 2; o.c = 3; }",
        "globalThis.step = o => { o['k'] = 1; }",
        "globalThis.step = o => { delete o.m; }",
        "globalThis.step = o => Object.assign(o, { p: 1, q: 2 })",
    };
    js("globalThis.fresh = () => ({ x: 1, m() { return this; } }); globalThis.above = () => { const o = fresh(); Object.create(o); return o; }; undefined");
    for (size_t i = 0; i < countof(steps); i++) {
        js(steps[i]);
        js("for (let i = 0; i < 3000; i++) step(fresh()); globalThis.targets = Array.from({ length: 40 }, above); undefined");
        for (int k = 0; k < 40; k++) {
            char source[40];
            snprintf(source, sizeof(source), "step(targets[%d])", k);
            if (!moves(source)) {
                CHECK(!"machine code has changed a prototype and nobody has counted it");
                printf("     %s, the time %d\n", steps[i], k);
                break;
            }
        }
    }
}

/// The host can make a function a constructor, or none, and nothing moves where nothing changes.
static void flags_belong_to_a_layout(void)
{
    js("globalThis.C = class {}; new C(); undefined");
    JSValue proto = lk_decode(js("C.prototype")), array = ctx->array_ctor;
    uint64_t before = rt->surroundings;
    JS_SetConstructorBit(ctx, proto, true);
    CHECK(rt->surroundings != before);
    JS_SetConstructorBit(ctx, proto, false);
    before = rt->surroundings;
    JS_SetConstructorBit(ctx, array, false);
    CHECK(rt->surroundings != before);
    before = rt->surroundings;
    JS_SetConstructorBit(ctx, array, true);
    CHECK(rt->surroundings != before);
    CHECK(moves("Object.preventExtensions(C.prototype)"));
    CHECK(!moves("Object.preventExtensions(C.prototype)"));
}

/// The elements of a list without holes stand in no layout, also if the list is a prototype.
static void elements_are_values(void)
{
    js("globalThis.list = []; globalThis.child = Object.create(list); undefined");
    CHECK(!moves("list[0] = 1"));
    CHECK(moves("list[7] = 1"));
}

/// The prototypes of texts and symbols are none for the engine before some object has them as its own. Whoever rests on one of them has to ask for it each time.
static void it_does_not_know_the_prototypes_of_simple_values(void)
{
    CHECK(!js_is_surrounding(JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING])));
    CHECK(!moves("String.prototype.extra = 1"));
    js("Object.create(String.prototype)");
    CHECK(js_is_surrounding(JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_STRING])));
    CHECK(moves("String.prototype.another = 1"));
}

RUN_TESTS({ "warm programs do not move it", warm_programs_do_not_move_it }, { "it moves when a loop means something else", it_moves_when_a_loop_means_something_else },
    { "it moves when machine code changes a prototype", it_moves_when_machine_code_changes_a_prototype }, { "flags belong to a layout", flags_belong_to_a_layout },
    { "elements are values", elements_are_values }, { "it does not know the prototypes of simple values", it_does_not_know_the_prototypes_of_simple_values }, { "it moves with each layout", it_moves_with_each_layout })
