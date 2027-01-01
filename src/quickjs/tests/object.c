#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

enum { HEAD_AT = sizeof(JSGCObjectHeader), HEAD_SIZE = 2 * sizeof(uint16_t) };

/// The flags of this unit turn the small blocks on: without the lists of freed ones no object is born in used memory.
_Static_assert(!JS_ARENA_LARGE_BLOCKS_ONLY, "this unit asks for the small blocks");

/// Leaves a block behind in which every bit is set, for each number of properties that an object may hold in its own block.
/// The next object gets one of them.
static void leave_dirty_memory(void)
{
    void *blocks[JS_PROPS_INSIDE_MAX + 1];
    for (int i = 0; i <= JS_PROPS_INSIDE_MAX; i++) {
        size_t size = JS_PROPS_AT + sizeof(JSProperty) * i;
        blocks[i] = js_malloc(ctx, size);
        memset(blocks[i], 0xff, size);
    }
    for (int i = 0; i <= JS_PROPS_INSIDE_MAX; i++)
        js_free(ctx, blocks[i]);
}

static bool is_dirty(const void *block)
{
    for (size_t i = HEAD_AT; i < HEAD_AT + HEAD_SIZE; i++)
        if (((const uint8_t *)block)[i] != 0xff)
            return false;
    return true;
}

/// This is what fails if objects come from blocks of another size than those that the other tests make dirty.
static void an_object_is_born_in_dirty_memory(void)
{
    leave_dirty_memory();
    JSValue object = JS_NewObject(ctx);
    size_t size = js_malloc_usable_size_rt(rt, JS_VALUE_GET_OBJ(object));
    JS_FreeValue(ctx, object);
    leave_dirty_memory();
    void *block = js_malloc(ctx, size);
    CHECK(is_dirty(block));
    js_free(ctx, block);
}

/// Compares the whole word and not flag by flag, so that a flag which is new in the engine is asked for too.
static bool is_born_with(JSValueConst value, JSClassID class_id, bool is_exotic, bool is_fast_array)
{
    JSObject expected;
    memset(&expected, 0, sizeof(expected));
    expected.extensible = true;
    expected.is_exotic = is_exotic;
    expected.fast_array = is_fast_array;
    expected.class_id = class_id;
    const uint8_t *head = (uint8_t *)JS_VALUE_GET_OBJ(value) + HEAD_AT, *wanted = (uint8_t *)&expected + HEAD_AT;
    if (memcmp(head, wanted, HEAD_SIZE) == 0)
        return true;
    printf("     class %d: %02x %02x %02x %02x and not %02x %02x %02x %02x\n", class_id, head[0], head[1], head[2], head[3],
           wanted[0], wanted[1], wanted[2], wanted[3]);
    return false;
}

static bool has_elements(JSClassID class_id)
{
    return class_id == JS_CLASS_ARRAY || class_id == JS_CLASS_ARGUMENTS || class_id == JS_CLASS_MAPPED_ARGUMENTS ||
           (class_id >= JS_CLASS_UINT8C_ARRAY && class_id <= JS_CLASS_FLOAT64_ARRAY);
}

/// The classes whose birth does not ask whether the class is exotic.
static bool is_plain(JSClassID class_id)
{
    return class_id == JS_CLASS_OBJECT || class_id == JS_CLASS_C_FUNCTION || class_id == JS_CLASS_DATAVIEW;
}

static void flags_and_class_of_every_kind(void)
{
    int seen = 0;
    js("WebAssembly");
    for (int class_id = JS_CLASS_OBJECT; class_id < rt->class_count; class_id++) {
        if (!rt->class_array[class_id].class_id)
            continue;
        bool elements = has_elements(class_id);
        leave_dirty_memory();
        JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, class_id);
        CHECK(!JS_IsException(object));
        CHECK(is_born_with(object, class_id, elements || (!is_plain(class_id) && rt->class_array[class_id].exotic), elements));
        JS_VALUE_GET_OBJ(object)->class_id = JS_CLASS_OBJECT;
        JS_FreeValue(ctx, object);
        seen++;
    }
    CHECK(seen >= JS_CLASS_INIT_COUNT - 1);
}

static void flags_after_an_object_that_had_them_all(void)
{
    JSValue before = JS_NewObject(ctx);
    JSObject *object = JS_VALUE_GET_OBJ(before);
    object->is_prototype = object->is_constructor = object->is_uncatchable_error = object->tmp_mark = object->is_HTMLDDA = true;
    object->has_immutable_prototype = true;
    object->extensible = false;
    JS_FreeValue(ctx, before);
    JSValue after = JS_NewObject(ctx), list = JS_NewArray(ctx);
    CHECK(is_born_with(after, JS_CLASS_OBJECT, false, false));
    CHECK(is_born_with(list, JS_CLASS_ARRAY, true, true));
    JS_FreeValue(ctx, after);
    JS_FreeValue(ctx, list);
}

static void scripts_see_new_objects_as_new(void)
{
    CHECK(holds("var kinds = [() => ({}), () => [], () => Object.create(null), () => new Map, () => new Date, () => /a/, () => new Error('e'),"
                " () => () => 1, () => class {}, () => new Uint8Array(1), () => Object(1), () => Object('t'), () => Promise.resolve(1),"
                " function () { return arguments }];"
                "for (let i = 0; i < 100; i++) for (const make of kinds) Object.preventExtensions(make());"
                "kinds.every(make => { const o = make(); o.added = 1; return Object.isExtensible(o) && o.added === 1 })"));
    CHECK(holds("kinds.every(make => Object.getPrototypeOf(Object.setPrototypeOf(make(), null)) === null)"));
    CHECK(holds("var isConstructor = o => { try { Reflect.construct(Object, [], o); return true } catch { return false } };"
                "kinds.map(make => isConstructor(make())).join() === kinds.map((make, i) => i === 8).join()"));
}

static void ready_intrinsic_structures(void)
{
    CHECK(holds("Array.isArray([]) && Object.getPrototypeOf([]) === Array.prototype && Object.getOwnPropertyDescriptor([], 'length').writable"));
    CHECK(holds("(function (x) { 'use strict'; x = 2; return arguments[0] === 1 && Object.getPrototypeOf(arguments) === Object.prototype"
                " && typeof Object.getOwnPropertyDescriptor(arguments, 'callee').get === 'function' })(1)"));
    CHECK(holds("(function mapped(x) { x = 2; return arguments[0] === 2 && arguments.callee === mapped"
                " && arguments[Symbol.iterator] === Array.prototype.values })(1)"));
    CHECK(holds("(() => { const f = (function sum(a, b) { return a + b }).bind(null, 2);"
                " return Object.getPrototypeOf(f) === Function.prototype && f.name === 'bound sum' && f.length === 1 && f(3) === 5 })()"));
}

RUN_TESTS(
    { "ready intrinsic structures", ready_intrinsic_structures },
    { "an object is born in dirty memory", an_object_is_born_in_dirty_memory },
    { "the flags and the class of every kind of object", flags_and_class_of_every_kind },
    { "an object in the memory of one that had every flag", flags_after_an_object_that_had_them_all },
    { "scripts see new objects as new", scripts_see_new_objects_as_new })
