#include "harness.h"

/// The doors of `engine/doors.h`, each held against what a script says or against a number typed here.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSObject *object(const char *source) { return JS_VALUE_GET_OBJ(lk_decode(js(source))); }

static void what_is_it(void)
{
    CHECK(js_class_of(object("[]")) == JS_CLASS_ARRAY && js_class_of(object("({})")) == JS_CLASS_OBJECT && js_class_of(object("/a/")) == JS_CLASS_REGEXP);
    JSObject *child = object("globalThis.base = {}; globalThis.child = Object.create(base)");
    CHECK(js_proto_of(child) == object("base"));
    CHECK(!js_proto_of(object("Object.create(null)")));
    CHECK(js_is_extensible(object("({})")) && !js_is_extensible(object("Object.preventExtensions({})")));
    CHECK(js_is_exotic(object("[]")) && !js_is_exotic(object("child")));
    CHECK(js_has_flag(object("(class {})"), JSObjectFlag_constructor) && !js_has_flag(object("(() => 1)"), JSObjectFlag_constructor));
    CHECK(js_has_flag(object("Object.prototype"), JSObjectFlag_immutablePrototype) && js_has_flag(object("base"), JSObjectFlag_prototype));
    for (JSObjectFlag flag = JSObjectFlag_extensible; flag <= JSObjectFlag_immutablePrototype; flag++) {
        JSObject *p = object("globalThis.flagged = {}");
        bool before = js_has_flag(p, flag);
        js_set_flag(p, flag, !before);
        CHECK(js_has_flag(p, flag) == !before);
        for (JSObjectFlag other = JSObjectFlag_extensible; other <= JSObjectFlag_immutablePrototype; other++)
            CHECK(other == flag || js_has_flag(p, other) == (other == JSObjectFlag_extensible));
        js_set_flag(p, flag, before);
        CHECK(js_has_flag(p, flag) == before);
    }
    CHECK(JS_VALUE_GET_INT(WriteBarrier_get(&js_fields(object("new Number(41)"), object_data))) == 41);
}

static void properties_are_found_and_changed(void)
{
    JSObject *p = object("globalThis.row = { a: 1, b: 'two', get c() { return 3 }, d: 4 }");
    JSAtom a = JS_NewAtom(ctx, "a"), b = JS_NewAtom(ctx, "b"), c = JS_NewAtom(ctx, "c"), d = JS_NewAtom(ctx, "d"), e = JS_NewAtom(ctx, "e");
    JSPlace place;
    JSObject *getter, *setter;
    CHECK(js_find_own(ctx, p, a, &place) && JS_VALUE_GET_INT(js_place_get(p, place)) == 1 && place.attributes == 7);
    js_place_set(ctx, p, place, JS_NewString(ctx, "other"));
    CHECK(holds("row.a === 'other'"));
    CHECK(js_find_own(ctx, p, a, &place));
    js_place_set(ctx, p, place, js_int32(10));
    CHECK(holds("row.a === 10"));
    CHECK(js_find_own(ctx, p, a, &place));
    CHECK(js_change_attributes(ctx, p, place, JS_PROP_CONFIGURABLE) == 0);
    CHECK(holds("var is = Object.getOwnPropertyDescriptor(row, 'a'); is.value === 10 && !is.writable && !is.enumerable && is.configurable"));
    CHECK(js_find_own(ctx, p, c, &place) && (place.attributes & JS_PROP_TMASK) == JS_PROP_GETSET);
    js_place_get_accessor(p, place, &getter, &setter);
    CHECK(getter == object("Object.getOwnPropertyDescriptor(row, 'c').get") && !setter);
    CHECK(js_change_attributes(ctx, p, place, JS_PROP_CONFIGURABLE) == 0);
    CHECK(js_find_own(ctx, p, c, &place) && place.attributes == (JS_PROP_CONFIGURABLE | JS_PROP_GETSET));
    CHECK(holds("row.c === 3 && !Object.getOwnPropertyDescriptor(row, 'c').enumerable"));
    CHECK(js_add_own(ctx, p, e, JS_PROP_GETSET, JS_NewString(ctx, "invalid")) == -1 && threw("TypeError"));
    CHECK(!js_find_own(ctx, p, e, &place) && !js_find_own(ctx, object("child"), JS_ATOM_toString, &place));
    CHECK(js_count_own(p) == 4 && js_remove_own(ctx, p, b) == 1 && js_count_own(p) == 3 && js_remove_own(ctx, p, b) == 1 && js_count_own(p) == 3);
    CHECK(js_add_own(ctx, p, e, JS_PROP_C_W_E, JS_NewString(ctx, "last")) == 0 && js_count_own(p) == 4);
    CHECK(holds("Object.getOwnPropertyNames(row).join() === 'a,c,d,e' && row.e === 'last'"));
    JSAtom name, names[] = { a, c, d, e };
    uint32_t cursor = 0, count = 0;
    while (js_next_own(p, &cursor, &name, &place)) {
        CHECK(count < 4 && name == names[count]);
        count++;
    }
    CHECK(count == 4 && place.attributes == 7 && JS_IsString(js_place_get(p, place)));
    CHECK(js_remove_own(ctx, object("Object.freeze({ a: 1 })"), a) == 0);
    JS_FreeAtom(ctx, a), JS_FreeAtom(ctx, b), JS_FreeAtom(ctx, c), JS_FreeAtom(ctx, d), JS_FreeAtom(ctx, e);
}

static void elements_are_read_and_written(void)
{
    JSObject *p = object("globalThis.list = [1, 'two', 3]");
    JSObject *bytes = object("globalThis.bytes = new Uint8Array([42])");
    CHECK(!js_elements_as_values(bytes) && !js_elements_birth(bytes) && JS_IsUndefined(js_element_get(bytes, 0)));
    CHECK(!js_element_set(ctx, bytes, 0, js_int32(7)) && holds("bytes[0] === 42"));
    CHECK(!js_elements_append(ctx, p, NULL, UINT32_MAX) && js_has_exception(rt));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(js_has_fast_elements(p) && js_elements_length(p) == 3 && JS_VALUE_GET_INT(js_elements_as_values(p)[2]) == 3 && !js_elements_as_doubles(p));
    CHECK(!js_has_fast_elements(object("var far = []; far[1000000] = 1; far")));
    CHECK(JS_IsString(js_element_get(p, 1)) && js_element_set(ctx, p, 1, JS_NewString(ctx, "zwei")) && holds("list[1] === 'zwei'"));
    CHECK(!js_element_set(ctx, p, 3, js_int32(4)) && holds("list.length === 3"));
    for (int round = 0; round < 40; round++) {
        JSValue more[3] = { js_int32(round), JS_NewString(ctx, "text"), js_bool(true) };
        CHECK(js_elements_append(ctx, p, more, 3));
    }
    CHECK(js_elements_append(ctx, p, NULL, 0));
    CHECK(holds("list.length === 123 && list[3] === 0 && list[120] === 39 && list[121] === 'text' && list[122] === true && Object.keys(list).length === 123"));
    CHECK(js_elements_set_length(ctx, p, 2) && holds("list.length === 2 && list.join() === '1,zwei' && list.push(5) === 3") && !js_elements_set_length(ctx, p, 4));
    CHECK(js_elements_set_length(ctx, p, 0) && holds("list.length === 0 && list[0] === undefined"));
    JSPlace length;
    CHECK(holds("list.push(1, 2, 3) === 3"));
    CHECK(js_find_own(ctx, p, JS_ATOM_length, &length));
    js_place_set(ctx, p, length, js_int32(1));
    CHECK(js_elements_length(p) == 1 && holds("list.length === 1 && !(1 in list)"));
    CHECK(js_find_own(ctx, p, JS_ATOM_length, &length));
    js_place_set(ctx, p, length, js_int32(-1));
    CHECK(threw("RangeError") && holds("list.length === 1"));
    JSAtom index = JS_NewAtomUInt32(ctx, 2);
    CHECK(js_add_own(ctx, p, index, JS_PROP_C_W_E, JS_NewString(ctx, "invalid")) == -1 && threw("TypeError"));
    JS_FreeAtom(ctx, index);
    CHECK(js_change_attributes(ctx, p, length, JS_PROP_CONFIGURABLE) == -1 && threw("TypeError"));
    CHECK(js_change_attributes(ctx, p, length, 0) == 0);
    CHECK(js_find_own(ctx, p, JS_ATOM_length, &length));
    CHECK(js_change_attributes(ctx, p, length, JS_PROP_WRITABLE) == -1 && threw("TypeError"));
    js_place_set(ctx, p, length, js_int32(0));
    CHECK(threw("TypeError") && holds("list.length === 1 && list[0] === 1 && !(2 in list)"));
    JSValue made = js_allocate_fast_array(ctx, 2);
    js_elements_birth(JS_VALUE_GET_OBJ(made))[0] = js_int32(7);
    js_elements_birth(JS_VALUE_GET_OBJ(made))[1] = js_int32(8);
    give("made", lk_own(ctx, made));
    CHECK(holds("made.join() === '7,8'"));
}

static void texts_are_read_and_made(void)
{
    JSString *narrow = JS_VALUE_GET_STRING(lk_decode(js("'abc'"))), *wide = JS_VALUE_GET_STRING(lk_decode(js("'a\\u0416'"))), *text;
    CHECK(js_text_length(narrow) == 3 && !js_text_is_wide(narrow) && !memcmp(js_text_letters(ctx, narrow), "abc", 3));
    CHECK(js_text_length(wide) == 2 && js_text_is_wide(wide) && ((const uint16_t *)js_text_letters(ctx, wide))[1] == 0x416);
    CHECK(js_text_kind(JS_VALUE_GET_STRING(lk_decode(js("Symbol()")))) == JS_ATOM_TYPE_SYMBOL && js_text_kind(JS_VALUE_GET_STRING(lk_decode(js("Symbol.for('x')")))) == JS_ATOM_TYPE_GLOBAL_SYMBOL);
    JSAtom length = js_text_atom(ctx, JS_VALUE_GET_STRING(lk_decode(js("Symbol.iterator"))));
    CHECK(length == JS_ATOM_Symbol_iterator);
    for (int isWide = 0; isWide < 2; isWide++) {
        void *letters;
        CHECK(!js_text_begin(ctx, JS_STRING_LEN_MAX + 1u, isWide, &letters) && threw("RangeError"));
        CHECK(!js_text_begin(ctx, UINT32_MAX, isWide, &letters) && threw("RangeError"));
        CHECK((text = js_text_begin(ctx, 9, isWide, &letters)));
        for (int i = 0; i < 9; i++)
            isWide ? (void)(((uint16_t *)letters)[i] = 0x410 + i) : (void)(((uint8_t *)letters)[i] = 'a' + i);
        give("made", lk_own(ctx, JS_MKPTR(JS_TAG_STRING, js_text_finish(ctx, text, 4))));
        CHECK(holds(isWide ? "made === '\\u0410\\u0411\\u0412\\u0413' && ({ [made]: 1 })['\\u0410\\u0411\\u0412\\u0413'] === 1" : "made === 'abcd' && made.length === 4 && ({ abcd: 1 })[made] === 1"));
    }
    CHECK(((const char *)js_text_letters(ctx, JS_VALUE_GET_STRING(lk_decode(js("btoa('ab')")))))[4] == '\0');
}

static JSValue asks_who_calls(JSContext *of, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const JSValue *values;
    CallFrame *caller = js_caller_frame(js_top_frame(rt));
    CHECK(js_frame_arguments(caller, &values) == 2 && JS_VALUE_GET_INT(values[1]) == 12);
    return js_dup(js_frame_function(caller));
}

static void captured_variables_and_frames(void)
{
    JSObject *p = object("globalThis.count = (() => { let n = 5; return () => n })()");
    CHECK(JS_VALUE_GET_INT(js_captured_get(p, 0)) == 5);
    js_captured_set(ctx, p, 0, JS_NewString(ctx, "six"));
    CHECK(holds("count() === 'six'"));
    give("asks", lk_own(ctx, JS_NewCFunction(ctx, asks_who_calls, "asks", 0)));
    CHECK(holds("const outer = function (a, b) { const said = asks(); return said }; outer(11, 12) === outer"));
}

static void views_give_all_at_once(void)
{
    JSViewSpan span;
    JSObject *p = object("globalThis.memory = new ArrayBuffer(32, { maxByteLength: 64 }); new Uint8Array(memory).forEach((_, i, all) => all[i] = i); new Int16Array(memory, 4, 5)");
    CHECK(js_view_of(p, &span) && span.length == 5 && span.byteLength == 10 && span.vector[0] == 4 && !span.isShared && span.type == JS_CLASS_INT16_ARRAY - JS_CLASS_UINT8C_ARRAY);
    CHECK(js_view_length(p) == 5 && js_view_memory(p) == span.vector);
    CHECK(js_view_of(object("globalThis.tracks = new DataView(memory, 8)"), &span) && span.byteLength == 24 && span.length == 24 && span.vector[0] == 8);
    CHECK(js_view_of(object("globalThis.fixed = new DataView(memory, 30, 2)"), &span) && span.byteLength == 2 && span.vector[1] == 31);
    js("memory.resize(16)");
    CHECK(js_view_of(object("tracks"), &span) && span.byteLength == 8);
    js("memory.resize(8)");
    CHECK(js_view_of(object("tracks"), &span) && !span.byteLength && !span.length);
    CHECK(!js_view_of(object("fixed"), &span) && !span.vector && !span.length && !span.byteLength);
    CHECK(js_view_of(object("new Float64Array(new SharedArrayBuffer(24))"), &span) && span.isShared && span.length == 3 && span.byteLength == 24);
    js("globalThis.gone = new Uint8Array(8); gone.buffer.transfer()");
    CHECK(!js_view_of(object("gone"), &span) && !span.vector && !span.byteLength);
    CHECK(js_view_of(object("new Uint32Array(0)"), &span) && !span.length);
    p = object("new Uint8Array(4)");
    void *memory = js_view_memory(p);
    js_view_set(p, NULL, 0);
    CHECK(!js_view_length(p) && !js_view_memory(p));
    js_view_set(p, memory, 4);
}

static void the_library_is_untouched_or_not(void)
{
    static const struct {
        JSUntouched what;
        const char *object, *touch, *repair;
    } rows[] = {
        { Untouched_arrayIteratorProtocol, "globalThis.o = []", "Object.defineProperty(o, Symbol.iterator, { get() { throw 1 } })", NULL },
        { Untouched_arrayIteratorProtocol, "globalThis.o = []", "Object.setPrototypeOf(o, null)", NULL },
        { Untouched_arrayPrototype, "globalThis.o = []", "Object.setPrototypeOf(o, {})", NULL },
        { Untouched_arraySpecies, "globalThis.o = [1]", "o.constructor = Object", NULL },
        { Untouched_promiseThen, "globalThis.o = Promise.resolve()", "o.then = 1", NULL },
        { Untouched_promiseSpecies, "globalThis.o = Promise.resolve()", "o.constructor = Object", NULL },
        { Untouched_regExpPrimordialProperties, "globalThis.o = /a/", "o.exec = 1", NULL },
        { Untouched_regExpReplace, "globalThis.o = /a/", "globalThis.kept = RegExp.prototype[Symbol.replace]; RegExp.prototype[Symbol.replace] = () => 1", "RegExp.prototype[Symbol.replace] = kept" },
        { Untouched_regExpSplit, "globalThis.o = /a/", "globalThis.kept = RegExp.prototype.constructor; RegExp.prototype.constructor = Object", "RegExp.prototype.constructor = kept" },
        { Untouched_regExpSplit, "globalThis.o = /a/", "globalThis.kept = RegExp.prototype[Symbol.split]; RegExp.prototype[Symbol.split] = () => []", "RegExp.prototype[Symbol.split] = kept" },
        { Untouched_regExpSplit, "globalThis.o = /a/", "Object.defineProperty(o, Symbol.split, { get() { throw 1 } })", NULL },
        { Untouched_regExpMatch, "globalThis.o = /a/", "Object.defineProperty(o, Symbol.match, { get() { throw 1 } })", NULL },
        { Untouched_regExpMatch, "globalThis.o = /a/", "globalThis.kept = RegExp.prototype[Symbol.match]; RegExp.prototype[Symbol.match] = () => 1", "RegExp.prototype[Symbol.match] = kept" },
        { Untouched_regExpMatch, "globalThis.o = /a/", "Object.defineProperty(RegExp.prototype, Symbol.match, { get() { return 1 } })", NULL },
    };
    CHECK(js_is_untouched(ctx, NULL, Untouched_promiseResolve));
    CHECK(js_is_untouched(ctx, object("Promise"), Untouched_promiseResolve));
    CHECK(!js_is_untouched(ctx, object("(class extends Promise { static resolve() {} })"), Untouched_promiseResolve));
    CHECK(!js_is_untouched(ctx, object("({})"), Untouched_arrayIteratorProtocol));
    js("globalThis.o = /a/g; for (const name of ['exec', 'flags', 'constructor', Symbol.match, Symbol.replace, Symbol.split]) o[name]; RegExp[Symbol.species]; 'a'.replace(o, 'b')");
    CHECK(js_is_untouched(ctx, NULL, Untouched_regExpMatch));
    CHECK(js_is_untouched(ctx, NULL, Untouched_promiseThen) && js_is_untouched(ctx, NULL, Untouched_promiseSpecies));
    CHECK(!js_is_untouched(ctx, NULL, Untouched_arraySpecies));
    CHECK(!js_is_untouched(ctx, NULL, Untouched_regExpPrimordialProperties) && !js_is_untouched(ctx, NULL, Untouched_regExpReplace) && !js_is_untouched(ctx, NULL, Untouched_regExpSplit));
    for (size_t i = 0; i < countof(rows); i++) {
        JSObject *p = object(rows[i].object);
        CHECK(js_is_untouched(ctx, p, rows[i].what));
        js(rows[i].touch);
        CHECK(!js_is_untouched(ctx, p, rows[i].what));
        if (rows[i].repair) {
            js(rows[i].repair);
            CHECK(js_is_untouched(ctx, p, rows[i].what));
        }
    }
    CHECK(js_is_untouched(ctx, NULL, Untouched_arrayIteratorProtocol) && js_is_untouched(ctx, NULL, Untouched_arrayPrototype));
    JSObject *proto = object("Promise.prototype.then; Promise.prototype");
    JSPlace then;
    CHECK(js_find_own(ctx, proto, JS_ATOM_then, &then) && (then.attributes & JS_PROP_TMASK) == JS_PROP_NORMAL);
    js_place_set(ctx, proto, then, JS_UNDEFINED);
    CHECK(!js_is_untouched(ctx, NULL, Untouched_promiseThen));
    js("Array.prototype[3] = 1; delete Array.prototype[3]");
    CHECK(!js_is_untouched(ctx, NULL, Untouched_arrayPrototype) && js_is_untouched(ctx, NULL, Untouched_arrayIteratorProtocol));
    js("Array.prototype[Symbol.iterator] = function* () {}");
    CHECK(!js_is_untouched(ctx, NULL, Untouched_arrayIteratorProtocol) && !js_is_untouched(ctx, object("[]"), Untouched_arraySpecies));
}

static void ready_objects(void)
{
    JSAtom names[] = { JS_ATOM_value, JS_ATOM_done };
    uint32_t kinds[] = { JS_PROP_GETSET, JS_PROP_VARREF, JS_PROP_AUTOINIT };
    for (size_t i = 0; i < countof(kinds); i++) {
        uint32_t invalid[] = { JS_PROP_C_W_E, JS_PROP_ENUMERABLE | kinds[i] };
        CHECK(!js_structure_from_names(ctx, NULL, JS_CLASS_OBJECT, names, invalid, 2));
        CHECK(threw("TypeError"));
    }
    uint32_t attributes[] = { JS_PROP_C_W_E, JS_PROP_ENUMERABLE };
    JSAtom repeated[] = { JS_ATOM_done, JS_ATOM_done };
    CHECK(!js_structure_from_names(ctx, NULL, JS_CLASS_OBJECT, repeated, attributes, 2) && threw("TypeError"));
    CHECK(!js_structure_from_names(ctx, NULL, JS_CLASS_ARRAY, names, attributes, 2) && threw("TypeError"));
    CHECK(!js_structure_from_names(ctx, NULL, JS_CLASS_ARRAY, NULL, NULL, 0) && threw("TypeError"));
    JSAtom fields[] = { JS_ATOM_length, JS_ATOM_index };
    uint32_t array_flags[] = { JS_PROP_WRITABLE | JS_PROP_LENGTH, JS_PROP_C_W_E };
    Structure *array = js_structure_from_names(ctx, NULL, JS_CLASS_ARRAY, fields, array_flags, 2);
    CHECK(array);
    JSValue bad[] = { js_int32(-1), JS_NewString(ctx, "invalid") };
    CHECK(!js_new_with(ctx, array, JS_CLASS_ARRAY, bad, 2) && threw("RangeError"));
    JSValue items[] = { js_int32(0), js_int32(7) };
    JSObject *result = js_new_with(ctx, array, JS_CLASS_ARRAY, items, 2);
    CHECK(result);
    give("result", lk_own(ctx, JS_MKPTR(JS_TAG_OBJECT, result)));
    CHECK(holds("Array.isArray(result) && result.index === 7 && result.length === 0 && (result[1] = 3, result.length === 2)"));
    js_structure_free(rt, array);
    Structure *structure = js_structure_from_names(ctx, object("base"), JS_CLASS_OBJECT, names, attributes, 2);
    CHECK(structure);
    for (int round = 0; round < 2; round++) {
        JSValue owned[] = { JS_NewString(ctx, "made"), js_bool(round) };
        JSObject *made = js_new_with(ctx, structure, JS_CLASS_OBJECT, owned, 2);
        CHECK(made && js_proto_of(made) == object("base"));
        give("made", lk_own(ctx, JS_MKPTR(JS_TAG_OBJECT, made)));
        CHECK(holds("made.value === 'made' && Object.keys(made).join() === 'value,done' && !Object.getOwnPropertyDescriptor(made, 'done').writable"));
        CHECK(holds(round ? "made.done === true" : "made.done === false"));
        CHECK(holds("made.more = 1; Object.keys(made).length === 3"));
    }
    js_structure_free(rt, structure);
    js_structure_free(rt, NULL);
    JSAtom keys[9];
    uint32_t flags[9];
    JSValue values[9];
    for (int i = 0; i < 9; i++) {
        keys[i] = JS_NewAtomUInt32(ctx, i);
        flags[i] = JS_PROP_C_W_E;
        values[i] = JS_NewString(ctx, "nine");
    }
    structure = js_structure_from_names(ctx, NULL, JS_CLASS_OBJECT, keys, flags, 9);
    CHECK(structure);
    JSObject *nine = js_new_with(ctx, structure, JS_CLASS_OBJECT, values, 9);
    CHECK(nine);
    give("nine", lk_own(ctx, JS_MKPTR(JS_TAG_OBJECT, nine)));
    CHECK(holds("Object.keys(nine).length === 9 && nine[8] === 'nine'"));
    js_structure_free(rt, structure);
    for (int i = 0; i < 9; i++)
        JS_FreeAtom(ctx, keys[i]);
}

static void functions_that_wait(void)
{
    js("globalThis.told = ''; globalThis.waits = async function (on) { try { told += await on } catch (error) { told += '!' + error } };"
       "globalThis.first = waits(new Promise(() => {}).then ? globalThis.never = new Promise(() => {}) : 0)");
    JSWaiting *waiting = js_waiting_of(JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, js_async_handler_of(js_promise_first(js_promise_of(lk_decode(js("never")))))));
    CHECK(waiting && JS_VALUE_GET_OBJ(js_waiting_function(waiting)) == object("waits"));
    CHECK(!js_waiting_of(lk_decode(js("waits"))) && !js_waiting_of(JS_UNDEFINED));
    js_waiting_settle(ctx, waiting, JS_NewString(ctx, "thrown"), true);
    CHECK(waiting->func_state.throw_flag);
    JSValue taken = js_async_take_value(rt, waiting);
    CHECK(JS_IsString(taken));
    JS_FreeValue(ctx, taken);
    js("globalThis.steps = async function* () { yield 1; yield 2 }; globalThis.walk = steps(); walk.next()");
    CHECK(JS_VALUE_GET_OBJ(js_waiting_generator_function(lk_decode(js("walk")))) == object("steps"));
    js("walk.return()");
    jobs();
    CHECK(JS_IsUndefined(js_waiting_generator_function(lk_decode(js("walk")))));
}

static JSValue says_eleven(JSContext *of, JSValueConst func, JSValueConst this_val, int argc, JSValueConst *argv, int flags) { return js_int32(11); }
static int marks;
static void counts_marks(JSRuntime *of, JSValueConst value, JS_MarkFunc *mark) { marks++; }
static int has_everything(JSContext *of, JSValueConst value, JSAtom name) { return true; }

static void the_class_table(void)
{
    static const JSClassExoticMethods exotic = { .has_property = has_everything };
    JSClassID id = 0;
    JSClassDef class = { "Doors" };
    JS_NewClassID(rt, &id);
    CHECK(JS_NewClass(rt, id, &class) == 0);
    const char *name = JS_AtomToCString(ctx, js_class_name(rt, id));
    CHECK(!strcmp(name, "Doors"));
    JS_FreeCString(ctx, name);
    js_class_set_call(rt, id, says_eleven);
    js_class_set_mark(rt, id, counts_marks);
    js_class_set_exotic(rt, id, &exotic);
    give("host", lk_own(ctx, JS_NewObjectClass(ctx, id)));
    CHECK(holds("host() === 11 && 'anything' in host"));
    collect();
    CHECK(marks);
}

static void the_exception_that_waits(void)
{
    CHECK(!js_has_exception(rt) && JS_IsUninitialized(js_exception_get(rt)));
    JS_ThrowTypeError(ctx, "first");
    CHECK(js_has_exception(rt) && JS_IsError(js_exception_get(rt)));
    JSValue taken = js_exception_take(rt);
    CHECK(!js_has_exception(rt) && JS_IsError(taken));
    JSValue earlier = JS_NewString(ctx, "earlier");
    js_exception_set(ctx, js_dup(earlier));
    js_exception_set(ctx, taken);
    CHECK(threw("TypeError") && !js_has_exception(rt) && js_is_only_mine(JS_VALUE_GET_PTR(earlier)));
    JS_FreeValue(ctx, earlier);
}

static void a_walk_and_the_rest(void)
{
    JSSeenObjects seen;
    JSObject *a = object("base"), *b = object("child");
    js_seen_begin(ctx, &seen);
    CHECK(js_seen_add(&seen, a) == JS_SEEN_ADDED && js_seen_add(&seen, a) == JS_SEEN_DUPLICATE && js_seen_add(&seen, b) == JS_SEEN_ADDED);
    JSSeenObjects other;
    js_seen_begin(ctx, &other);
    CHECK(!js_seen_remove(&other, b) && js_seen_add(&other, a) == JS_SEEN_ADDED && js_seen_remove(&other, a));
    js_seen_end(&other);
    CHECK(js_seen_add(&seen, a) == JS_SEEN_DUPLICATE);
    CHECK(js_seen_remove(&seen, a) && !js_seen_remove(&seen, a) && js_seen_add(&seen, a) == JS_SEEN_ADDED);
    CHECK(js_seen_remove(&seen, a) && js_seen_remove(&seen, b));
    JSValue roots[257];
    size_t failures_injected = 0;
    for (size_t i = 0; i < countof(roots); i++) {
        roots[i] = JS_NewObject(ctx);
        JSObject *p = JS_VALUE_GET_OBJ(roots[i]);
        if (seen.count == seen.capacity / 2) {
            failures_injected++;
            size_t limit = rt->malloc_state.malloc_limit;
            JS_SetMemoryLimit(rt, 1);
            JSSeenResult result = js_seen_add(&seen, p);
            JS_SetMemoryLimit(rt, limit);
            CHECK(result == JS_SEEN_ERROR && js_has_exception(rt));
            JS_FreeValue(ctx, JS_GetException(ctx));
            CHECK(seen.count == i && !js_seen_remove(&seen, p));
            CHECK(js_seen_add(&seen, JS_VALUE_GET_OBJ(roots[0])) == JS_SEEN_DUPLICATE && !js_has_exception(rt));
        }
        CHECK(js_seen_add(&seen, p) == JS_SEEN_ADDED);
    }
    CHECK(failures_injected == 6);
    for (size_t i = 0; i < countof(roots); i += 2)
        CHECK(js_seen_remove(&seen, JS_VALUE_GET_OBJ(roots[i])));
    for (size_t i = 0; i < countof(roots); i++)
        CHECK(js_seen_add(&seen, JS_VALUE_GET_OBJ(roots[i])) == (i % 2 ? JS_SEEN_DUPLICATE : JS_SEEN_ADDED));
    for (size_t i = countof(roots); i-- > 0;) {
        CHECK(js_seen_remove(&seen, JS_VALUE_GET_OBJ(roots[i])));
        JS_FreeValue(ctx, roots[i]);
    }
    js_seen_end(&seen);
    JSValue text = JS_NewString(ctx, "only mine");
    CHECK(js_is_only_mine(JS_VALUE_GET_PTR(text)));
    JSValue twice = js_dup(text);
    CHECK(!js_is_only_mine(JS_VALUE_GET_PTR(text)));
    JS_FreeValue(ctx, twice);
    JS_FreeValue(ctx, text);
    js_force_poll(ctx);
    int before = ctx->interrupt_counter;
    CHECK(js_poll_interrupts(ctx) == 0 && ctx->interrupt_counter > before);
}

RUN_TESTS({ "what is it", what_is_it },
    { "properties are found and changed", properties_are_found_and_changed },
    { "elements are read and written", elements_are_read_and_written },
    { "texts are read and made", texts_are_read_and_made },
    { "captured variables and frames", captured_variables_and_frames },
    { "views give all at once", views_give_all_at_once },
    { "ready objects", ready_objects },
    { "functions that wait", functions_that_wait },
    { "the class table", the_class_table },
    { "the exception that waits", the_exception_that_waits },
    { "a walk and the rest", a_walk_and_the_rest },
    { "the library is untouched or not", the_library_is_untouched_or_not })
