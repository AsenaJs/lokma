#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSValue copy_of(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    size_t size;
    uint8_t *bytes = JS_WriteObject(context, &size, argv[0], JS_WRITE_OBJ_REFERENCE);
    if (!bytes)
        return JS_EXCEPTION;
    JSValue copy = JS_ReadObject(context, bytes, size, JS_READ_OBJ_REFERENCE);
    js_free(context, bytes);
    return copy;
}

static void an_object_that_a_getter_changes_is_written_as_it_was(void)
{
    CHECK(holds("var o = { a: [0], b: 2, c: 'three' };"
                "Object.defineProperty(o.a, 0, { get() { for (let i = 0; i < 200; i++) o['k' + i] = i; return 1; }, enumerable: true });"
                "var c = clone(o); Object.keys(c).join() === 'a,b,c' && c.a[0] === 1 && c.b === 2 && c.c === 'three'"));
    CHECK(holds("var o = { a: [0], b: 'x'.repeat(100), c: {}, d: { n: 4 }, ['made' + 'name']: 5 };"
                "Object.defineProperty(o.a, 0, { get() { for (const k of ['b', 'c', 'd', 'madename']) delete o[k];"
                "  const junk = []; for (let i = 0; i < 100; i++) junk.push({ ['other' + i]: i }); return 1; }, enumerable: true });"
                "var c = clone(o); Object.keys(c).join() === 'a,b,c,d,madename' && c.b === 'x'.repeat(100) && c.d.n === 4 && c.madename === 5"));
    CHECK(holds("var o = { a: [0], b: { n: 1 } };"
                "Object.defineProperty(o.a, 0, { get() { o.b = { n: 2 }; delete o.a; return 1; }, enumerable: true });"
                "var c = clone(o); c.b.n === 1 && c.a[0] === 1"));
}

static void a_map_or_set_that_a_getter_changes_is_written_as_it_was(void)
{
    CHECK(holds("var a = [0], m = new Map([['k', a], [{ q: 1 }, { r: 2 }]]);"
                "Object.defineProperty(a, 0, { get() { m.clear(); for (let i = 0; i < 100; i++) m.set(i, { i }); return 1; }, enumerable: true });"
                "var c = clone(m); c.size === 2 && c.get('k')[0] === 1 && [...c.values()][1].r === 2 && [...c.keys()][1].q === 1"));
    CHECK(holds("var a = [0], s = new Set([a, { q: 1 }, 'last']);"
                "Object.defineProperty(a, 0, { get() { s.clear(); return 1; }, enumerable: true });"
                "var c = clone(s); c.size === 3 && [...c][1].q === 1 && [...c][2] === 'last'"));
    CHECK(holds("var m = new Map([[1, 2], [3, 4], [5, 6]]), i = m.keys(); i.next(); m.delete(1);"
                "var c = clone([m, 'after', new Set([7])]); c[0].size === 2 && c[0].get(5) === 6 && c[1] === 'after' && c[2].has(7)"));
    CHECK(holds("var s = new Set([1, 2, 3]), i = s.values(); i.next(); s.delete(1);"
                "var c = clone([s, 'after']); c[0].size === 2 && c[1] === 'after'"));
}

static void an_object_made_by_a_getter_is_not_taken_for_an_earlier_one(void)
{
    CHECK(holds("var a = [0, 0, 0, 0, 0, 0];"
                "for (let i = 0; i < a.length; i++) Object.defineProperty(a, i, { get() { return { n: i }; }, enumerable: true });"
                "var c = clone(a); c.every((v, i) => v.n === i) && new Set(c).size === a.length"));
    CHECK(holds("var a = [0, 1, 2, 3];"
                "for (let i = 0; i < a.length; i++) Object.defineProperty(a, i, { get() { return Symbol('s' + i); }, enumerable: true });"
                "var c = clone(a); c.every((v, i) => v.description === 's' + i)"));
}

static void a_getter_of_the_prototype_of_an_array_changes_the_container(void)
{
    CHECK(holds("var o = { a: [], b: 'kept', c: [1, 2] }, hole = new Array(3);"
                "Object.setPrototypeOf(hole, new Proxy(Array.prototype, { get(t, k) { delete o.b; delete o.c; return 9; } }));"
                "o.a = hole; var c = clone(o); c.b === 'kept' && c.c.join() === '1,2' && c.a.length === 3"));
    CHECK(holds("var b = new ArrayBuffer(64, { maxByteLength: 64 }), t = new Uint8Array(b, 8, 16), a = [0];"
                "Object.defineProperty(a, 0, { get() { b.resize(0); return 1; }, enumerable: true });"
                "var said = ''; try { clone([a, t]) } catch (e) { said = e.name } said === 'RangeError'"));
}

/// Without JS_WRITE_OBJ_REFERENCE an object is marked while it is written, and a refused one must not stay marked.
static void a_refused_object_is_refused_in_the_same_way_again(void)
{
    JSValue value = JS_Eval(ctx, "new SharedArrayBuffer(4)", 24, "sab.js", JS_EVAL_TYPE_GLOBAL);
    for (int i = 0; i < 2; i++) {
        size_t size;
        CHECK(JS_WriteObject(ctx, &size, value, 0) == NULL);
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        CHECK(text && !strstr(text, "circular"));
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, value);
}

static void a_write_that_fails_keeps_nothing(void)
{
    CHECK(holds("var a = [0], m = new Map([['k', { n: a }]]), o = { x: m, y: new Set([{ z: 1 }]), ['gone' + 'name']: 1 };"
                "Object.defineProperty(a, 0, { get() { delete o.gonename; throw new Error('stop'); }, enumerable: true });"
                "var said = ''; try { clone(o) } catch (e) { said = e.message } said === 'stop'"));
    CHECK(holds("var o = { a: { b: [new Map([[1, () => 1]])] } }, said = 0;"
                "for (let i = 0; i < 2; i++) try { clone(o) } catch (e) { said++ } said === 2"));
}

/// Every cut and every changed byte of a stream is read or refused. One change gives an object a name twice, which frees the first value while a
/// later reference still names it. The checksum is turned off the way the reader offers it, so that the changed
/// bytes reach the reader.
static void a_stream_that_was_damaged_is_refused_or_read(void)
{
    static const char source[] = "const shared = { s: 'x'.repeat(5) };"
                                 "[shared, [1, 2.5, -3n, 123456789012345678901234567890n], { shared, a: 'é€' }, new Map([[shared, new Set([shared, 1])]]),"
                                 " new Date(0), new Number(7), new String('s'), new Uint16Array([1, 2]), new ArrayBuffer(3), /a(b)c/g,"
                                 " Symbol.for('r'), Symbol('d'), Symbol.iterator, shared, (v => ({ x: v, y: {}, z: v }))({})]";
    JSValue value = JS_Eval(ctx, source, strlen(source), "stream.js", JS_EVAL_TYPE_GLOBAL);
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, value, JS_WRITE_OBJ_REFERENCE);
    JS_FreeValue(ctx, value);
    CHECK(bytes != NULL);
    if (!bytes)
        return;
    uint8_t *damaged = malloc(size);
    int read = 0, refused = 0;
    for (size_t length = 0; length < size; length++) {
        memcpy(damaged, bytes, length);
        if (length >= 5)
            memset(damaged + 1, 0xff, 4);
        JSValue copy = JS_ReadObject(ctx, damaged, length, JS_READ_OBJ_REFERENCE);
        CHECK(JS_IsException(copy));
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    for (size_t at = 5; at < size; at++) {
        for (int byte = 0; byte < 256; byte++) {
            memcpy(damaged, bytes, size);
            memset(damaged + 1, 0xff, 4);
            damaged[at] = byte;
            JSValue copy = JS_ReadObject(ctx, damaged, size, JS_READ_OBJ_REFERENCE);
            if (JS_IsException(copy)) {
                refused++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                read++;
                JS_FreeValue(ctx, copy);
            }
        }
    }
    CHECK(read > 0 && refused > 0);
    free(damaged);
    js_free(ctx, bytes);
    collect();
}

/// A symbol tag followed by the name of something else: a number, and the predefined text "null".
static void a_symbol_tag_names_a_symbol(void)
{
    static const uint8_t number[] = { BC_VERSION, 0xff, 0xff, 0xff, 0xff, 0, 23, 1 };
    static const uint8_t text[] = { BC_VERSION, 0xff, 0xff, 0xff, 0xff, 1, 0x81, 23, 2 };
    const struct {
        const uint8_t *bytes;
        size_t size;
    } streams[] = { { number, sizeof(number) }, { text, sizeof(text) } };
    for (int i = 0; i < 2; i++) {
        JSValue value = JS_ReadObject(ctx, streams[i].bytes, streams[i].size, 0);
        CHECK(JS_IsException(value));
        JS_FreeValue(ctx, value);
        JSValue error = JS_GetException(ctx);
        const char *message = JS_ToCString(ctx, error);
        CHECK(message && strstr(message, "invalid tag"));
        JS_FreeCString(ctx, message);
        JS_FreeValue(ctx, error);
    }
    CHECK(holds("var s = clone([Symbol.iterator, Symbol.for('x')]); s[0] === Symbol.iterator && s[1] === Symbol.for('x')"));
}

static void the_clone_is_there(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "clone", JS_NewCFunction(ctx, copy_of, "clone", 1));
    JS_FreeValue(ctx, global);
}

RUN_TESTS({ "the clone is there", the_clone_is_there },
    { "an object that a getter changes is written as it was", an_object_that_a_getter_changes_is_written_as_it_was },
    { "a map or set that a getter changes is written as it was", a_map_or_set_that_a_getter_changes_is_written_as_it_was },
    { "an object made by a getter is not taken for an earlier one", an_object_made_by_a_getter_is_not_taken_for_an_earlier_one },
    { "a getter of the prototype of an array changes the container", a_getter_of_the_prototype_of_an_array_changes_the_container },
    { "a refused object is refused in the same way again", a_refused_object_is_refused_in_the_same_way_again },
    { "a write that fails keeps nothing", a_write_that_fails_keeps_nothing },
    { "a stream that was damaged is refused or read", a_stream_that_was_damaged_is_refused_or_read },
    { "a symbol tag names a symbol", a_symbol_tag_names_a_symbol })
