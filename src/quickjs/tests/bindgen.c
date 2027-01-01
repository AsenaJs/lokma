#include "harness.h"

void lk_name_shared_text(JSContext *context, JSValueConst text)
{
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static bool is_out_of_memory;

static void *scarce_malloc(size_t size)
{
    return is_out_of_memory ? NULL : malloc(size);
}

static void *scarce_realloc(void *memory, size_t size)
{
    return is_out_of_memory ? NULL : realloc(memory, size);
}

#define malloc scarce_malloc
#define realloc scarce_realloc
#include "../glue/bindgen.c"
#undef malloc
#undef realloc

#include "builtins.h"
#include "GeneratedBindgenTest.c"
#include "GeneratedBlob.c"
#include "GeneratedEvent.c"
#include "GeneratedFetchHeaders.c"
#include "GeneratedMIMEType.c"
#include "GeneratedRemovable.c"
#include "GeneratedBindings+Tables.c"

#include "bindgen/units.h"
#include "bindgen/rust.h"
#include "bindgen/native.h"
#include "bindgen/web.h"
#include "bindgen/removable.h"

#include <sys/wait.h>
#include <unistd.h>

#ifdef FORCE_GC_AT_MALLOC
#define SHARDS 6
#else
#define SHARDS 1
#endif

static int shard;

static const char cases[] =
#include "cases.h"
    ;

typedef struct Binding {
    const char *name;
    LkValue (*create)(JSContext *realm);
} Binding;

static const Binding bindings[] = {
#define BINDING(name, create) { #name, create },
#include "bindings.h"
#undef BINDING
};

static LkValue native_gc(JSContext *realm, LkCallFrame *frame)
{
    collect();
    return LK_UNDEFINED;
}

static LkValue native_print(JSContext *realm, LkCallFrame *frame)
{
    const char *text = JS_ToCString(realm, lk_decode(frame->argv[0]));
    printf("%s\n", text);
    fflush(stdout);
    JS_FreeCString(realm, text);
    return LK_UNDEFINED;
}

static LkValue native_is_proxy(JSContext *realm, LkCallFrame *frame)
{
    return lk_bool(bindgen_has_class(frame->argv[0], JS_CLASS_PROXY));
}

/// What JavaScriptCore reports: a cell in steps of 16 bytes, and what the struct says that it has outside.
static LkValue native_shallow_size(JSContext *realm, LkCallFrame *frame)
{
    const BindgenClass *type = bindgen_class_of(frame->argv[0]);
    size_t cell = type->cell_size + (type->struct_size && !(type->flags & BINDGEN_REF_COUNTED) ? *type->struct_size : 0);
    size_t size = (cell + 15) & ~(size_t)15;
    if (type->flags & BINDGEN_REF_COUNTED)
        size += *type->struct_size;
    while (type && !type->memory_cost && !type->estimated_size)
        type = type->base;
    if (type)
        size += (type->memory_cost ? type->memory_cost : type->estimated_size)(bindgen_payload(frame->argv[0], type));
    return rust_number(size);
}

static LkValue native_extra_memory(JSContext *realm, LkCallFrame *frame)
{
    return rust_number(extra_memory);
}

static LkValue native_instances(JSContext *realm, LkCallFrame *frame)
{
    uint32_t *counts = calloc(bindgen_tables.class_count, sizeof(*counts));
    struct list_head *entry;
    list_for_each(entry, &rt->gc_obj_list)
    {
        JSGCObjectHeader *header = list_entry(entry, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT)
            continue;
        const BindgenClass *type = bindgen_class_of(lk_peek(JS_MKPTR(JS_TAG_OBJECT, header)));
        if (type)
            counts[type->index]++;
    }
    JSValue made = JS_NewObject(realm);
    for (uint32_t i = 0; i < bindgen_tables.class_count; i++)
        JS_DefinePropertyValueStr(realm, made, bindgen_tables.classes[i]->name, JS_NewUint32(realm, counts[i]), JS_PROP_C_W_E);
    free(counts);
    return lk_own(realm, made);
}

static LkValue native_private_options(JSContext *realm, LkCallFrame *frame)
{
    JSValue options = JS_NewObject(realm);
    JSAtom name = JS_ValueToAtom(realm, private_symbols[LK_PRIVATE_kResistStopPropagation]);
    JS_DefinePropertyValue(realm, options, name, JS_NewInt32(realm, 1), JS_PROP_C_W_E);
    JS_FreeAtom(realm, name);
    LkValue argument = lk_own(realm, options);
    return lk_call(realm, js2native_bindgen_bindgen_test_privateOptions(realm), LK_UNDEFINED, 1, &argument);
}

static void put(JSValue object, const char *name, JSValue value)
{
    JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E);
}

static void put_function(JSValue object, const char *name, LkHostFunction *function)
{
    put(object, name, lk_new_host_function(ctx, name, 0, function, false));
}

static void set_up(void)
{
    JS_SetSharedArrayBufferFunctions(rt, &(JSSharedArrayBufferFunctions){ shared_alloc, shared_free, shared_dup, NULL });
    promise_context_class = lk_class_register(rt, "NativePromiseContext", 0, promise_context_finalize);
    JSAtom description = JS_NewAtom(ctx, "kResistStopPropagation");
    private_symbols[LK_PRIVATE_kResistStopPropagation] = JS_NewSymbolFromAtom(ctx, description, JS_ATOM_TYPE_PRIVATE);
    JS_FreeAtom(ctx, description);
    JSValue made = JS_NewObject(ctx);
    for (size_t i = 0; i < countof(bindings); i++) {
        LkValue binding = bindings[i].create(ctx);
        CHECK(binding != LK_EMPTY);
        put(made, bindings[i].name, lk_dup(binding));
    }
    put_function(made, "privateOptionsFromBuiltin", native_private_options);
    put(made, "constructibleThisAndCallee", lk_new_host_function(ctx, "thisAndCallee", 1, bindgen_BindgenTest_jsThisAndCallee, true));
    JSValue native = JS_NewObject(ctx);
    put(native, "bindgen", made);
    put_function(native, "gc", native_gc);
    put_function(native, "print", native_print);
    put_function(native, "isProxy", native_is_proxy);
    put_function(native, "shallowSize", native_shallow_size);
    put_function(native, "extraMemory", native_extra_memory);
    put_function(native, "instances", native_instances);
    put_function(native, "eventBubbles", native_event_bubbles);
    put_function(native, "stop", native_stop);
    put(native, "later", lk_dup(js2native_bindgen_Blob_later(ctx)));
    JSValue classes = JS_NewObject(ctx);
    for (uint32_t i = 0; i < bindgen_tables.class_count; i++) {
        const BindgenClass *type = bindgen_tables.classes[i];
        if (type->flags & BINDGEN_HAS_CONSTRUCTOR)
            put(classes, type->name, lk_dup(bindgen_constructor(ctx, type)));
    }
    put(native, "classes", classes);
    put(native, "Blob", lk_dup(bindgen_constructor(ctx, &bindgen_class_Blob)));
    put(native, "shard", JS_NewInt32(ctx, shard));
    put(native, "shards", JS_NewInt32(ctx, SHARDS));
    give("native", lk_own(ctx, native));
}

static void print_exception(void)
{
    JSValue error = JS_GetException(ctx);
    JSValue stack = JS_GetPropertyStr(ctx, error, "stack");
    const char *text = JS_ToCString(ctx, error);
    const char *where = JS_ToCString(ctx, stack);
    printf("%s\n%s\n", text, where);
    JS_FreeCString(ctx, where);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, error);
}

static void run_cases_of_bun(void)
{
    set_up();
    JSValue result = JS_Eval(ctx, cases, sizeof(cases) - 1, "bindgen.test.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result))
        print_exception();
    CHECK(JS_IsUndefined(result) || JS_IsObject(result));
    JS_FreeValue(ctx, result);
    jobs();
    CHECK(holds("finished.cases > 150 && finished.ran === Math.ceil((finished.cases - native.shard) / native.shards)"));
    CHECK(holds("finished.failed === 0"));
}

#include "../realm.h"

static LkValue jsLevel(JSContext *realm, LkCallFrame *frame)
{
    return frame->this_value;
}

static LkValue setJSLevel(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static LkValue bindgen_Table_jsWidth(JSContext *realm, LkCallFrame *frame)
{
    return frame->this_value;
}

static LkValue bindgen_Table_setJSWidth(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

#include "table.h"

static void a_property_table_in_c(void)
{
    const LkLazyProperty *row = everyKindOfRow;
    CHECK(countof(everyKindOfRow) == 7);
    CHECK(row[0].kind == LK_LAZY_FUNCTION && row[0].function == bindgen_BindgenTest_jsIncrement && row[0].length == 1);
    CHECK(row[0].flags == (JS_PROP_WRITABLE | JS_PROP_ENUMERABLE));
    CHECK(row[1].kind == LK_LAZY_BUILTIN_FUNCTION && !strcmp(row[1].text, "builtin") && row[1].flags == JS_PROP_C_W_E);
    CHECK(row[2].kind == LK_LAZY_VALUE && row[2].flags == (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE));
    CHECK(row[2].value(ctx) == bindgen_constructor(ctx, &bindgen_class_TestCounter));
    CHECK(row[3].value(ctx) == rust_number(7) && row[3].flags == JS_PROP_ENUMERABLE);
    CHECK(row[4].kind == LK_LAZY_ACCESSOR && row[4].accessor.get == jsLevel && row[4].accessor.set == setJSLevel);
    CHECK((row[4].flags & (JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE)) == JS_PROP_ENUMERABLE);
    CHECK(row[5].kind == LK_LAZY_ACCESSOR && row[5].accessor.get == jsLevel && !row[5].accessor.set);
    CHECK(row[6].kind == LK_LAZY_ACCESSOR && row[6].accessor.get == bindgen_Table_jsWidth && row[6].accessor.set == bindgen_Table_setJSWidth);
}

static LkValue make_token(JSContext *realm, uint32_t id)
{
    LkValue token = bindgen_create(realm, &bindgen_class_TestToken, LK_EMPTY, NULL);
    ((TestToken *)bindgen_payload(token, &bindgen_class_TestToken))->id = id;
    return token;
}

static void rust_reaches_the_cell(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue token = make_token(ctx, 7);
    char *cell = Bun__Bindgen__cellMemory(token);
    CHECK(*(LkValue *)(void *)cell == token);
    CHECK(((TestToken *)(void *)(cell + bindgen_class_TestToken.payload_offset))->id == 7);
    CHECK(Bun__Bindgen__TestToken__fromJS(token) == (void *)(cell + bindgen_class_TestToken.payload_offset));
    CHECK(Bun__Bindgen__globalObjectOf(token) == ctx);
    CHECK(bindgen_class_of(token) == &bindgen_class_TestToken);
    CHECK(!bindgen_class_of(LK_UNDEFINED) && !bindgen_class_of(js("({})")));
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    lk_settle(runtime, runtime->length);
    CHECK(object_of_last_token == token);
    CHECK(last_token_died_as == token);
}

static void a_field_holds_its_value(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue note = js("new native.bindgen.TestNote({ text: 1 })");
    uint32_t field = FIELD(TestNote, 0);
    give("note", note);
    lk_scope_close(runtime, mark);
    collect();
    note = js("note");
    CHECK(holds("note.text.text === 1"));
    Bun__Bindgen__setInternalField(ctx, note, field, note);
    CHECK(Bun__Bindgen__internalField(note, field) == note);
    Bun__Bindgen__setInternalField(ctx, note, field, LK_UNDEFINED);
    CHECK(Bun__Bindgen__internalField(note, field) == LK_UNDEFINED);
    Bun__Bindgen__setInternalField(ctx, note, field, LK_EMPTY);
    CHECK(Bun__Bindgen__internalField(note, field) == LK_EMPTY);
    js("note = undefined");
}

static LkValue some_iterator(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static void who_iterates_an_object(void)
{
    LkValue object = js("globalThis.base = {}; globalThis.iterated = Object.create(base)");
    CHECK(!bindgen_is_iterated_by(object, some_iterator));
    give("some", bindgen_create_function(ctx, "some", 0, some_iterator));
    js("base[Symbol.iterator] = some");
    CHECK(bindgen_is_iterated_by(object, some_iterator));
    CHECK(!bindgen_is_iterated_by(object, native_gc));
    js("iterated[Symbol.iterator] = () => {}");
    CHECK(!bindgen_is_iterated_by(object, some_iterator));
    js("Object.defineProperty(iterated, Symbol.iterator, { get: () => some })");
    CHECK(!bindgen_is_iterated_by(object, some_iterator));
    CHECK(!bindgen_is_iterated_by(js("new Proxy(base, {})"), some_iterator));
}

static void a_fresh_live_property(void)
{
    JSValueConst prototype = lk_decode(bindgen_prototype(ctx, &bindgen_class_Blob));
    give("Live", lk_own(ctx, bindgen_new_constructor(ctx, &bindgen_class_Blob, prototype)));
}

static void a_live_property_is_like_one_of_bun(void)
{
    size_t mark = lk_scope_open(runtime);
    js("globalThis.of = () => Object.getOwnPropertyDescriptor(Live, 'kinds');"
       "globalThis.flags = () => [of().writable, of().enumerable, of().configurable].join();"
       "globalThis.names = () => Object.getOwnPropertyNames(Live).join();"
       "globalThis.all = 'length,name,file,SMALLEST,LARGEST,prototype,kinds';");
    a_fresh_live_property();
    CHECK(holds("flags() === 'false,true,true' && names() === all && Array.isArray(of().value) && Live.kinds !== Live.kinds"));
    CHECK(holds("(() => { 'use strict'; try { Live.kinds = 1 } catch (error) { return error instanceof TypeError } })()"));
    CHECK(holds("Reflect.set(Live, 'kinds', 1) === false && Array.isArray(Live.kinds)"));
    CHECK(holds("(() => { class Sub extends Live {} return Array.isArray(Sub.kinds) && !Reflect.set(Sub, 'kinds', 1) && !Object.hasOwn(Sub, 'kinds') })()"));
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { enumerable: true }) && Live.kinds !== Live.kinds && flags() === 'false,true,true'"));
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { enumerable: false }) && Live.kinds !== Live.kinds && flags() === 'false,false,true' && !Object.keys(Live).includes('kinds')"));
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { value: 5 }) && Live.kinds === 5 && flags() === 'false,false,true' && names() === all"));
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { value: 6 }) && Live.kinds === 6 && Reflect.set(Live, 'kinds', 1) === false"));
    a_fresh_live_property();
    CHECK(holds("Reflect.deleteProperty(Live, 'kinds') && Live.kinds === undefined && !('kinds' in Live) && names() === all.replace(',kinds', '')"));
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { value: 6, configurable: true }) && Live.kinds === 6 && flags() === 'false,false,true' && names() === all"));
    a_fresh_live_property();
    CHECK(holds("Object.isFrozen(Object.freeze(Live)) && flags() === 'false,true,false' && Live.kinds !== Live.kinds"));
    CHECK(holds("!Reflect.defineProperty(Live, 'kinds', { value: 1 }) && !Reflect.deleteProperty(Live, 'kinds') && Array.isArray(Live.kinds)"));
    CHECK(holds("!Reflect.defineProperty(Live, 'kinds', { get: () => 1 }) && !Reflect.defineProperty(Live, 'kinds', { configurable: true })"));
    CHECK(holds("!Reflect.defineProperty(Live, 'kinds', { writable: true }) && !Reflect.defineProperty(Live, 'kinds', { enumerable: false })"));
    CHECK(holds("(() => { 'use strict'; try { delete Live.kinds } catch (error) { return error instanceof TypeError } })()"));
    a_fresh_live_property();
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { writable: true }) && flags() === 'true,true,true' && Live.kinds !== Live.kinds"));
    CHECK(holds("Reflect.set(Live, 'kinds', 3) && Live.kinds === 3 && flags() === 'true,true,true' && names() === all"));
    a_fresh_live_property();
    CHECK(holds("Reflect.defineProperty(Live, 'kinds', { get: () => 7 }) && Live.kinds === 7 && of().writable === undefined && names() === all"));
    a_fresh_live_property();
    CHECK(holds("Object.preventExtensions(Live) && !Reflect.defineProperty(Live, 'other', { value: 1 }) && Reflect.defineProperty(Live, 'kinds', { value: 1 }) && Live.kinds === 1 && !Object.isExtensible(Live)"));
    CHECK(holds("Reflect.deleteProperty(Live, 'kinds') && !Reflect.defineProperty(Live, 'kinds', { value: 1 }) && !('kinds' in Live)"));
    a_fresh_live_property();
    CHECK(holds("(Live.other = 2, Live.other === 2 && Object.getOwnPropertyDescriptor(Live, 'other').writable)"));
    js("globalThis.Live = undefined");
    lk_scope_close(runtime, mark);
}

static void a_live_constructor_has_a_realm(void)
{
    size_t mark = lk_scope_open(runtime);
    JSContext *other = lk_context_create(rt, NULL);
    give("Bare", lk_own(ctx, bindgen_new_live_constructor(other, &bindgen_class_Blob)));
    give("Blob", bindgen_constructor(ctx, &bindgen_class_Blob));
    give("ofOther", bindgen_prototype(other, &bindgen_class_Blob));
    CHECK(holds("Object.getPrototypeOf(Reflect.construct(Blob, [new Uint8Array(1)], Bare)) === ofOther"));
    js("Bare = ofOther = undefined");
    lk_scope_close(runtime, mark);
    lk_context_destroy(other);
}

/// Whether exactly the living objects whose class says how much memory they hold stand in the list of the runtime. Says how many.
static bool all_that_report_are_listed(size_t *count)
{
    size_t listed = 0, found = 0;
    bool is_right = true;
    struct list_head *el;
    list_for_each(el, &runtime->reporting) {
        JSObject *object = JS_VALUE_GET_OBJ(lk_decode(list_entry(el, LkInstance, reporting)->wrapper));
        is_right &= object->u.opaque == list_entry(el, LkInstance, reporting);
        listed++;
    }
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_JS_OBJECT || !((JSObject *)header)->u.opaque)
            continue;
        const BindgenClass *type = bindgen_class_of(lk_peek(JS_MKPTR(JS_TAG_OBJECT, header)));
        while (type && !type->memory_cost && !type->estimated_size)
            type = type->base;
        found += type != NULL;
    }
    *count = listed;
    return is_right && listed == found;
}

static void who_reports_memory_is_listed(void)
{
    static const BindgenClass *const types[] = { &bindgen_class_TestRefCountedNote, &bindgen_class_TestNote, &bindgen_class_TestToken };
    size_t before, count, mark = lk_scope_open(runtime);
    collect();
    CHECK(all_that_report_are_listed(&before));
    for (size_t i = 0; i < countof(types); i++) {
        give("Type", bindgen_constructor(ctx, types[i]));
        js("globalThis.kept = []; globalThis.make = () => { try { kept.push(new Type('text', 1)); } catch { } };"
           "for (let i = 0; i < 90; i++) { make(); const last = kept.at(-1); if (last && i % 3 === 0) last.ring = { last, kept: [last] }; }");
        let_the_unheld_die();
        CHECK(all_that_report_are_listed(&count) && (types[i] == &bindgen_class_TestToken || count >= before + 90));
        js("for (let i = 0; i < kept.length; i += 2) kept[i] = null");
        let_the_unheld_die();
        CHECK(all_that_report_are_listed(&count));
        js("kept = Type = make = undefined");
        lk_scope_close(runtime, mark);
        collect();
        mark = lk_scope_open(runtime);
        CHECK(all_that_report_are_listed(&count) && count == before);
    }
    lk_scope_close(runtime, mark);
}

/// Whose prototype an instance gets: that of the class that is called, not that of the caller.
static void what_new_makes_has_the_realm_of_its_class(void)
{
    static const BindgenClass *const types[] = { &bindgen_class_TestRefCountedNote, &bindgen_class_TestNote };
    for (size_t i = 0; i < countof(types); i++) {
        size_t mark = lk_scope_open(runtime);
        JSContext *other = lk_context_create(rt, NULL);
        give("Here", bindgen_constructor(ctx, types[i]));
        give("There", bindgen_constructor(other, types[i]));
        give("here", bindgen_prototype(ctx, types[i]));
        give("there", bindgen_prototype(other, types[i]));
        js("globalThis.of = Object.getPrototypeOf; globalThis.make = (type, target) => Reflect.construct(type, ['text', 1], target ?? type)");
        CHECK(holds("here !== there && Here.prototype === here && There.prototype === there"));
        CHECK(holds("of(new Here('text', 1)) === here && of(new There('text', 1)) === there"));
        CHECK(holds("of(make(Here)) === here && of(make(There)) === there && of(make(Here, There)) === there && of(make(There, Here)) === here"));
        CHECK(holds("(class extends There {}).prototype !== there && of(of(new (class extends There {})('text', 1))) === there"));
        CHECK(holds("of(of(new (class extends Here {})('text', 1))) === here"));
        CHECK(holds("of(make(There, Object.defineProperty((function () {}).bind(), 'prototype', { value: here }))) === here"));
        CHECK(holds("of(make(There, Object.defineProperty((function () {}).bind(), 'prototype', { value: 1 }))) === here"));
        give("evalThere", lk_own(ctx, JS_GetPropertyStr(other, other->global_obj, "eval")));
        JS_SetPropertyStr(other, other->global_obj, "Here", lk_dup(bindgen_constructor(ctx, types[i])));
        CHECK(holds("of(evalThere(\"new Here('text', 1)\")) === here"));
        js("evalThere('delete globalThis.Here'); evalThere = undefined");
        lk_scope_close(runtime, mark);
        lk_context_destroy(other);
        collect();
        mark = lk_scope_open(runtime);
        CHECK(holds("of(new There('text', 1)) === there && of(make(There)) === there && of(make(Here, There)) === there"));
        js("Here = There = here = there = of = make = undefined");
        lk_scope_close(runtime, mark);
        collect();
    }
}

static void a_member_of_a_changed_class(void)
{
    size_t mark = lk_scope_open(runtime);
    give("Counter", bindgen_constructor(ctx, &bindgen_class_TestCounter));
    give("memberOf", lk_own(ctx, lk_new_host_function(ctx, "memberOf", 2, jsBindgenClassMember, false)));
    js("var saved = Object.getOwnPropertyDescriptors(Counter.prototype);"
       "delete Counter.prototype.count; Counter.prototype.increment = () => 'of the program';"
       "var counter = new Counter(5); var increment = memberOf(counter, 'increment'); var count = memberOf(counter, 'count');"
       "Object.defineProperties(Counter.prototype, saved);"
       "var refused = [[counter, 'missing'], [{}, 'count'], [counter]].map(values => { try { memberOf(...values); } catch (error) { return error.name; } });"
       "var thrown = new RangeError(); try { memberOf(counter, { toString() { throw thrown; } }); } catch (error) { var caught = error; }");
    CHECK(holds("increment.call(counter, 2) === 7 && count.call(counter) === 7"));
    CHECK(holds("increment.name === 'increment' && increment.length === saved.increment.value.length"));
    CHECK(holds("refused.join() === 'TypeError,TypeError,TypeError' && caught === thrown"));
    js("Counter = memberOf = counter = saved = increment = count = undefined");
    lk_scope_close(runtime, mark);
}

static int interrupt(JSContext *realm, void *stops)
{
    return *(bool *)stops;
}

static void when_a_script_has_to_stop(void)
{
    bool stops = false;
    CHECK(!Bun__Bindgen__mayHaveToStop(ctx) && bindgen_check_termination(ctx));
    JS_SetInterruptHandler(rt, interrupt, &stops);
    CHECK(!Bun__Bindgen__mayHaveToStop(ctx) && bindgen_check_termination(ctx));
    stops = true;
    CHECK(Bun__Bindgen__mayHaveToStop(ctx) && !bindgen_check_termination(ctx));
    JS_SetInterruptHandler(rt, NULL, NULL);
    CHECK(bindgen_reject_if_thrown(ctx, LK_EMPTY) == LK_EMPTY);
    CHECK(JS_HasException(ctx));
    CHECK(Bun__Bindgen__mayHaveToStop(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_ThrowPlainError(ctx, "refused");
    LkValue promise = bindgen_reject_if_thrown(ctx, LK_EMPTY);
    CHECK(JS_PromiseState(ctx, lk_decode(promise)) == JS_PROMISE_REJECTED);
    give("rejected", promise);
    js("rejected.catch(() => {}); rejected = undefined");
    jobs();
}

/// Script catches a RangeError, as with JavaScriptCore.
static void running_out_of_memory_can_be_caught(void)
{
    LkValue catches = js("(function (call) { try { call(); } catch (error) { return error instanceof RangeError && error.message === 'Out of memory'; } })");
    LkValue calls[] = {
        js("() => native.bindgen.sumArray([1, 2, 3])"),
        js("() => native.bindgen.describeAnything(new Uint8Array(3))"),
    };
    is_out_of_memory = true;
    for (size_t i = 0; i < countof(calls); i++)
        CHECK(lk_call(ctx, catches, LK_UNDEFINED, 1, &calls[i]) == LK_TRUE);
    is_out_of_memory = false;
    uint8_t *none = bindgen_scoped_bytes(ctx, INT32_MAX);
    CHECK(!none && threw("RangeError"));
    size_t limit = rt->malloc_state.malloc_size - 1;
    JS_SetMemoryLimit(rt, limit);
    CHECK(Bun__Bindgen__mayHaveToStop(ctx) && !Bun__Bindgen__isWithinHeapLimit(ctx));
    CHECK(rt->malloc_state.malloc_limit == limit);
    JS_SetMemoryLimit(rt, 0);
    CHECK(threw("RangeError"));
    CHECK(!Bun__Bindgen__mayHaveToStop(ctx) && Bun__Bindgen__isWithinHeapLimit(ctx));
}

static void a_removed_feature_is_not_reached(void)
{
    size_t mark = lk_scope_open(runtime);
    give("measure", js2native_bindgen_Removable_measure(ctx));
    give("Removable", bindgen_constructor(ctx, &bindgen_class_Removable));
    js("globalThis.calls = [];"
       "globalThis.counted = (name, value) => ({ toString() { calls.push(name); return String(value) }, valueOf() { calls.push(name); return value } });"
       "globalThis.Bare = (function () {}).bind();"
       "Object.defineProperty(Bare, 'prototype', { get() { calls.push('prototype'); return Removable.prototype } });"
       "globalThis.refused = call => { try { call() } catch (error) { return error.code === 'ERR_FEATURE_REMOVED' } return false }");
    CHECK(holds("measure(counted('text', 'abc'), counted('times', 2)) === 6 && calls.splice(0).join() === 'text,times'"));
    CHECK(holds("(globalThis.kept = new Removable(counted('start', 3))) instanceof Removable && calls.splice(0).join() === 'start'"));
    CHECK(holds("kept.add(counted('amount', 2)) === 5 && calls.splice(0).join() === 'amount'"));
    CHECK(holds("kept.count === 5 && (kept.count = counted('count', 9), kept.count === 9) && calls.splice(0).join() === 'count'"));
    CHECK(holds("Reflect.construct(Removable, [counted('start', 1)], Bare) instanceof Removable && calls.splice(0).join() === 'prototype,start'"));
    js("kept = undefined");
    lk_scope_close(runtime, mark);
    collect();
    lk_settle(runtime, runtime->length);
    CHECK(alive_removables == 0);

    mark = lk_scope_open(runtime);
    js("globalThis.kept = new Removable(1)");
    is_feature_removed = true;
    static const char *const refused[] = {
        "refused(() => measure(counted('text', 'abc'), counted('times', 2)))",
        "refused(() => new Removable(counted('start', 3)))",
        "refused(() => Reflect.construct(Removable, [counted('start', 1)], Bare))",
        "refused(() => kept.add(counted('amount', 2)))",
        "refused(() => kept.count)",
        "refused(() => { kept.count = counted('count', 9) })",
    };
    for (size_t i = 0; i < countof(refused); i++) {
        CHECK(holds(refused[i]));
        CHECK(holds("calls.splice(0).length === 0"));
    }
    js("kept = undefined");
    lk_scope_close(runtime, mark);
    collect();
    lk_settle(runtime, runtime->length);
    CHECK(alive_removables == 1);
    is_feature_removed = false;
    alive_removables = 0;
}

/// A runtime of its own, where another class takes the first id.
static void *in_another_thread(void *opaque)
{
    bool *is_right = opaque;
    JSRuntime *own = lk_runtime_create(NULL);
    JSContext *realm = lk_context_create(own, NULL);
    LkRuntime *own_runtime = lk_runtime_of(own);
    size_t mark = lk_scope_open(own_runtime);
    lk_class_register(own, "First", 0, NULL);
    LkValue square = bindgen_create(realm, &bindgen_class_TestSquare, LK_EMPTY, NULL);
    LkValue token = make_token(realm, 9);
    *is_right = bindgen_class_of(token) == &bindgen_class_TestToken && Bun__Bindgen__TestShape__fromJS(square)
        && !Bun__Bindgen__TestToken__fromJS(square) && ((TestToken *)Bun__Bindgen__TestToken__fromJS(token))->id == 9;
    lk_scope_close(own_runtime, mark);
    lk_context_destroy(realm);
    *is_right &= lk_runtime_destroy(own) == 0;
    return NULL;
}

static void every_thread_has_the_classes(void)
{
    bool are_right[3] = { 0 };
    int dropped = dropped_shapes;
    pthread_t threads[3];
    for (int i = 0; i < 3; i++)
        if (pthread_create(&threads[i], NULL, in_another_thread, &are_right[i]))
            abort();
    for (int i = 0; i < 3; i++) {
        CHECK(!pthread_join(threads[i], NULL));
        CHECK(are_right[i]);
    }
    CHECK(dropped_shapes == dropped);
}

static int run_shard(int index)
{
    shard = index;
    LkTest tests[] = {
        { "test/internal/bindgen.test.ts and own.ts", run_cases_of_bun },
        { "Rust reaches the cell by its first word", rust_reaches_the_cell },
        { "a field holds its value", a_field_holds_its_value },
        { "who iterates an object", who_iterates_an_object },
        { "when a script has to stop", when_a_script_has_to_stop },
        { "a property table in C", a_property_table_in_c },
        { "a live property is like one of Bun", a_live_property_is_like_one_of_bun },
        { "a live constructor has a realm", a_live_constructor_has_a_realm },
        { "who reports memory is listed", who_reports_memory_is_listed },
        { "what new makes has the realm of its class", what_new_makes_has_the_realm_of_its_class },
        { "a member of a changed class", a_member_of_a_changed_class },
        { "running out of memory can be caught", running_out_of_memory_can_be_caught },
        { "every thread has the classes", every_thread_has_the_classes },
        { "a removed feature is not reached", a_removed_feature_is_not_reached },
    };
    int failed = run_tests(tests, index == 0 ? countof(tests) : 1, (void *)0x1234567890ull);
    if (alive_counters || alive_ref_counted || live_blobs || live_buffers || live_natives || live_events) {
        printf("FAIL left alive: %d counters, %d counted, %d blobs, %d buffers, %u natives, %d events\n", alive_counters, alive_ref_counted, live_blobs, live_buffers, live_natives, live_events);
        return 1;
    }
    return failed;
}

/// The first shard runs in this process.
int main(void)
{
    pid_t children[SHARDS];
    for (int i = 1; i < SHARDS; i++) {
        children[i] = fork();
        if (children[i] == 0)
            return run_shard(i);
    }
    int failed = run_shard(0);
    for (int i = 1; i < SHARDS; i++) {
        int status;
        if (waitpid(children[i], &status, 0) < 0 || status != 0)
            failed = 1;
    }
    return failed;
}
