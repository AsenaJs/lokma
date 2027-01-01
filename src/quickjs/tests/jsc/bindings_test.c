/// The doors for variables of modules (bindings_today.h), the closure of `eval`, a ring through each field of a module and of a Proxy, and the writer of images. Built and run by bindings_test.sh.
#include "engine/quickjs.c"

static int failures;
#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); failures++; } } while (0)

static const char *source_of(const char *name)
{
    if (!strcmp(name, "a"))
        return "export let x = 1; export function f() { x = 2; return x }";
    if (!strcmp(name, "b"))
        return "export { x as y, f } from 'a'; export * as ns from 'a'; import * as imported from 'a'; export { imported }";
    if (!strcmp(name, "late"))
        return "globalThis.z = 1; throw 1; export let q = 2";
    return NULL;
}

static JSModuleDef *loader(JSContext *ctx, const char *name, void *opaque)
{
    const char *source = source_of(name);
    if (!source) {
        JS_ThrowReferenceError(ctx, "no module %s", name);
        return NULL;
    }
    JSValue value = JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(value))
        return NULL;
    JSModuleDef *m = JS_VALUE_GET_PTR(value);
    JS_FreeValue(ctx, value);
    return m;
}

static int32_t run(JSContext *ctx, const char *source, int flags)
{
    JSValue value = JS_Eval(ctx, source, strlen(source), "main", flags);
    int32_t number = -1;
    if (flags == JS_EVAL_TYPE_MODULE) {
        JSContext *ran;
        int status;
        while ((status = JS_ExecutePendingJob(JS_GetRuntime(ctx), &ran)) > 0) {
        }
        CHECK(status == 0 && JS_PromiseState(ctx, value) == JS_PROMISE_FULFILLED);
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue out = JS_GetPropertyStr(ctx, global, "out");
        JS_ToInt32(ctx, &number, out);
        JS_FreeValue(ctx, out);
        JS_FreeValue(ctx, global);
    } else if (!JS_IsException(value)) {
        JS_ToInt32(ctx, &number, value);
    }
    if (JS_IsException(value))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, value);
    return number;
}

static JSModuleDef *module_named(JSContext *ctx, const char *name)
{
    struct list_head *el;
    JSAtom atom = JS_NewAtom(ctx, name);
    JSModuleDef *found = NULL;
    list_for_each(el, &ctx->loaded_modules) {
        JSModuleDef *m = list_entry(el, JSModuleDef, link);
        if (m->module_name == atom)
            found = m;
    }
    JS_FreeAtom(ctx, atom);
    return found;
}

static int number_of(JSContext *ctx, JSValue value)
{
    int32_t number = -1;
    JS_ToInt32(ctx, &number, value);
    return number;
}

static int initialize_nothing(JSContext *ctx, JSModuleDef *m) { return 0; }

static JSValue reader_of_41(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv) { return JS_NewInt32(ctx, 41); }

static void test_resolve(JSContext *ctx)
{
    CHECK(run(ctx, "import { y, f } from 'b'; globalThis.read = () => y; globalThis.out = y", JS_EVAL_TYPE_MODULE) == 1);
    JSModuleDef *a = module_named(ctx, "a"), *b = module_named(ctx, "b"), *holder = NULL;
    JSAtom y = JS_NewAtom(ctx, "y"), x = JS_NewAtom(ctx, "x"), ns = JS_NewAtom(ctx, "ns"), nope = JS_NewAtom(ctx, "nope");
    JSBinding binding, direct;
    int index = -1;
    CHECK(!js_export_binding(ctx, b, y, &binding) && js_binding_is_none(binding));
    CHECK(js_export_binding(ctx, a, x, &direct));
    CHECK(js_resolve_binding(ctx, b, y, &binding, &holder, &index));
    CHECK(holder == a);
    CHECK(index >= 0 && index < a->export_entries_count && a->export_entries[index].export_name == x);
    CHECK(binding.environment == direct.environment && binding.scopeOffset == direct.scopeOffset);
    CHECK(number_of(ctx, js_binding_get(binding)) == 1);
    CHECK(!js_binding_is_live(binding));
    js_binding_set(ctx, binding, JS_NewString(ctx, "text that is counted"));
    JS_RunGC(JS_GetRuntime(ctx));
    CHECK(run(ctx, "read().length", JS_EVAL_TYPE_GLOBAL) == 20);
    js_binding_set(ctx, binding, JS_NewInt32(ctx, 7));
    CHECK(run(ctx, "read()", JS_EVAL_TYPE_GLOBAL) == 7);
    CHECK(!js_resolve_binding(ctx, b, nope, &binding, &holder, &index) && !JS_HasException(ctx));
    holder = NULL;
    CHECK(!js_resolve_binding(ctx, b, ns, &binding, &holder, &index) && !JS_HasException(ctx));
    CHECK(holder == b);
    JSAtom imported = JS_NewAtom(ctx, "imported");
    holder = NULL;
    index = -1;
    CHECK(!js_resolve_binding(ctx, b, imported, &binding, &holder, &index));
    CHECK(js_binding_is_none(binding) && !JS_HasException(ctx));
    CHECK(holder == b && index >= 0 && index < b->export_entries_count && b->export_entries[index].export_name == imported);
    JS_FreeAtom(ctx, imported);

    JSValue namespace = JS_GetModuleNamespace(ctx, a);
    JSObject *p = JS_VALUE_GET_OBJ(namespace);
    CHECK(js_property_binding(p, x, &binding) && binding.environment == direct.environment);
    CHECK(number_of(ctx, js_binding_get(binding)) == 7);
    CHECK(!js_property_binding(p, nope, &binding));
    JSValue plain = JS_NewObject(ctx);
    JS_SetProperty(ctx, plain, x, JS_NewInt32(ctx, 1));
    CHECK(!js_property_binding(JS_VALUE_GET_OBJ(plain), x, &binding) && js_binding_is_none(binding));
    JS_FreeValue(ctx, plain);
    JS_FreeValue(ctx, namespace);
    JS_FreeAtom(ctx, y);
    JS_FreeAtom(ctx, x);
    JS_FreeAtom(ctx, ns);
    JS_FreeAtom(ctx, nope);
}

static void test_before_declaration(JSContext *ctx)
{
    CHECK(run(ctx, "import('late').catch(() => { globalThis.out = 3 })", JS_EVAL_TYPE_MODULE) == 3);
    JSModuleDef *late = module_named(ctx, "late"), *holder;
    JSAtom q = JS_NewAtom(ctx, "q");
    JSBinding binding;
    int index;
    CHECK(late && js_resolve_binding(ctx, late, q, &binding, &holder, &index));
    CHECK(!js_binding_is_none(binding) && JS_IsUninitialized(js_binding_get(binding)));
    js_binding_set(ctx, binding, JS_NewInt32(ctx, 5));
    CHECK(number_of(ctx, js_binding_get(binding)) == 5);
    js_binding_set(ctx, binding, JS_UNINITIALIZED);
    CHECK(JS_IsUninitialized(js_binding_get(binding)));
    JS_FreeAtom(ctx, q);
}

static void test_make_export(JSContext *ctx)
{
    JSModuleDef *m = JS_NewCModule(ctx, "made", initialize_nothing);
    JSAtom plain = JS_NewAtom(ctx, "plain"), live = JS_NewAtom(ctx, "live");
    JSBinding binding, again;
    CHECK(js_binding_make_export(ctx, m, plain, plain, JS_UNDEFINED, &binding));
    CHECK(JS_IsUndefined(js_binding_get(binding)) && !js_binding_is_live(binding));
    CHECK(js_export_binding(ctx, m, plain, &again) && again.environment == binding.environment);
    js_binding_set(ctx, binding, JS_NewString(ctx, "counted as well"));
    CHECK(js_binding_make_export(ctx, m, JS_ATOM_NULL, live, JS_NewCFunction(ctx, reader_of_41, "reader", 0), &binding));
    CHECK(js_binding_is_live(binding) && JS_IsUninitialized(js_binding_get(binding)));
    CHECK(!js_binding_make_export(ctx, m, JS_ATOM_NULL, live, JS_NewCFunction(ctx, reader_of_41, "reader", 0), &again));
    CHECK(js_binding_is_none(again) && JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(run(ctx, "import { live, plain } from 'made'; globalThis.out = live + plain.length", JS_EVAL_TYPE_MODULE) == 56);
    JS_FreeAtom(ctx, plain);
    JS_FreeAtom(ctx, live);
}

static void test_arguments(JSContext *ctx)
{
    const char source[] = "(function(x) { return arguments })(7)";
    JSValue args = JS_Eval(ctx, source, sizeof(source) - 1, "arguments", JS_EVAL_TYPE_GLOBAL);
    JSObject *object = JS_VALUE_GET_OBJ(args);
    CHECK(js_class_of(object) == JS_CLASS_MAPPED_ARGUMENTS && convert_fast_array_to_array(ctx, object) == 0);
    JSAtom zero = JS_NewAtomUInt32(ctx, 0);
    JSBinding binding;
    CHECK(!js_property_binding(object, zero, &binding) && js_binding_is_none(binding));
    JS_FreeAtom(ctx, zero);
    JS_FreeValue(ctx, args);
}

static void test_source_export(JSContext *ctx)
{
    const char source[] = "export const original = 7";
    JSValue value = JS_Eval(ctx, source, sizeof(source) - 1, "extended", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *m = JS_VALUE_GET_PTR(value);
    JSAtom name = JS_NewAtom(ctx, "extra");
    JSBinding binding;
    CHECK(js_binding_make_export(ctx, m, name, name, JS_UNDEFINED, &binding));
    js_binding_set(ctx, binding, JS_NewInt32(ctx, 35));
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, value, JS_WRITE_OBJ_BYTECODE);
    CHECK(!bytes && JS_HasException(ctx));
    js_free(ctx, bytes);
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, value);
    CHECK(run(ctx, "import { original, extra } from 'extended'; globalThis.out = original + extra", JS_EVAL_TYPE_MODULE) == 42);
    JSBinding after;
    CHECK(js_export_binding(ctx, m, name, &after) && after.environment == binding.environment);
    JS_FreeAtom(ctx, name);
}

static void test_async_failure(JSContext *ctx)
{
    const char source[] = "await 0; throw { reason: 42 }";
    JSValue promise = JS_Eval(ctx, source, sizeof(source) - 1, "async_failure", JS_EVAL_TYPE_MODULE);
    CHECK(JS_PromiseState(ctx, promise) == JS_PROMISE_PENDING);
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_RunGC(rt);
    JSContext *ran;
    int status;
    while ((status = JS_ExecutePendingJob(rt, &ran)) > 0)
        JS_RunGC(rt);
    CHECK(status == 0 && JS_PromiseState(ctx, promise) == JS_PROMISE_REJECTED);
    JSModuleDef *m = module_named(ctx, "async_failure");
    JSValue error = JS_PromiseResult(ctx, promise);
    JS_FreeValue(ctx, promise);
    JS_RunGC(rt);
    JSValue again = js_evaluate_module(ctx, m);
    JSValue repeated = JS_PromiseResult(ctx, again);
    CHECK(JS_PromiseState(ctx, again) == JS_PROMISE_REJECTED && JS_IsStrictEqual(ctx, error, repeated));
    CHECK(JS_IsStrictEqual(ctx, error, WriteBarrier_get(&m->eval_exception)));
    JSValue reason = JS_GetPropertyStr(ctx, repeated, "reason");
    CHECK(number_of(ctx, reason) == 42);
    JS_FreeValue(ctx, reason);
    JS_FreeValue(ctx, repeated);
    JS_FreeValue(ctx, again);
    JS_FreeValue(ctx, error);
}

static void test_eval(JSContext *ctx)
{
    CHECK(run(ctx, "(function () { let v = 5; return (() => eval('v = v + 1'))() + v })()", JS_EVAL_TYPE_GLOBAL) == 12);
    CHECK(run(ctx, "var v = 100; (function () { let v = 5; return (0, eval)('v') })()", JS_EVAL_TYPE_GLOBAL) == 100);
}

static int64_t live_objects(JSRuntime *rt)
{
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(rt, &usage);
    return usage.obj_count;
}

/// A value that only its field holds. With `is_ring` it leads to the realm, and the realm to the module: JS_FreeRuntime() stops the process if the ring is still there. Without it, it is a
/// text that has to go with the module.
static void test_module_field(size_t field, const char *name, bool is_ring)
{
    fprintf(stderr, "%s in %s\n", is_ring ? "ring" : "text", name);
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JS_SetModuleLoaderFunc(rt, NULL, loader, NULL);
    JSValue made = JS_Eval(ctx, "import 'a'", 10, "ring", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *m = JS_VALUE_GET_PTR(made);
    JS_FreeValue(ctx, made);
    char *start = field == SIZE_MAX ? (char *)&m->req_module_entries[0].attributes : (char *)m + field;
    WriteBarrier_setOwned(rt, (WriteBarrier *)start, m, is_ring ? JS_NewCFunction(ctx, reader_of_41, "ring", 0) : JS_NewString(ctx, "a text that is counted"));
    CHECK(!JS_IsUndefined(WriteBarrier_get((WriteBarrier *)start)));
    JS_FreeContext(ctx);
    JS_RunGC(rt);
    JS_FreeRuntime(rt);
}

static void test_module_fields(bool is_ring)
{
    test_module_field(SIZE_MAX, "attributes of a request", is_ring);
#define FIELD(field) test_module_field(offsetof(JSModuleDef, field), #field, is_ring)
    FIELD(attributes);
    FIELD(module_ns);
    FIELD(deferred_ns);
    FIELD(func_obj);
    FIELD(promise);
    FIELD(resolving_funcs[0]);
    FIELD(resolving_funcs[1]);
    FIELD(eval_exception);
    FIELD(completion);
    FIELD(meta_obj);
    FIELD(private_value);
#undef FIELD
}

static void test_proxy_rings(JSContext *ctx)
{
    static const char *const sources[] = {
        "{ let target = {}; target.ring = new Proxy(target, {}); }",
        "{ let handler = {}; handler.ring = new Proxy({}, handler); }",
        "{ let made = Proxy.revocable({}, {}); made.proxy.ring = made; made.revoke(); }",
    };
    JSRuntime *rt = JS_GetRuntime(ctx);
    for (size_t i = 0; i < countof(sources); i++) {
        run(ctx, sources[i], JS_EVAL_TYPE_GLOBAL);
        JS_RunGC(rt);
        int64_t before = live_objects(rt);
        for (int j = 0; j < 10; j++)
            run(ctx, sources[i], JS_EVAL_TYPE_GLOBAL);
        CHECK(live_objects(rt) > before);
        JS_RunGC(rt);
        CHECK(live_objects(rt) == before);
    }
}

static void test_image_oom(JSContext *ctx)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    BCWriterState writer = { .ctx = ctx };
    js_dbuf_init(ctx, &writer.dbuf);
    js_seen_begin(ctx, &writer.seen);
    JSValue parents[countof(writer.seen.local) / 2];
    for (size_t i = 0; i < countof(parents); i++) {
        parents[i] = JS_NewObject(ctx);
        CHECK(js_seen_add(&writer.seen, JS_VALUE_GET_OBJ(parents[i])) == JS_SEEN_ADDED);
    }
    JSValue child = JS_NewObject(ctx);
    size_t limit = rt->malloc_state.malloc_limit;
    JS_SetMemoryLimit(rt, 1);
    int status = JS_WriteObjectRec(&writer, child);
    JS_SetMemoryLimit(rt, limit);
    CHECK(status < 0 && JS_HasException(ctx) && writer.dbuf.size == 0);
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(JS_WriteObjectRec(&writer, child) == 0 && !JS_HasException(ctx));
    JS_FreeValue(ctx, child);
    for (size_t i = countof(parents); i-- > 0;) {
        CHECK(js_seen_remove(&writer.seen, JS_VALUE_GET_OBJ(parents[i])));
        JS_FreeValue(ctx, parents[i]);
    }
    bc_writer_free(&writer);
    dbuf_free(&writer.dbuf);
}

static void test_image(JSContext *ctx)
{
    JSValue plain = JS_Eval(ctx, "({ a: 1, get: { b: [2, 'three'] }, [Symbol.iterator]: 4 })", 58, "image", JS_EVAL_TYPE_GLOBAL);
    JSValue hidden = JS_NewInt32(ctx, 5), ring, back;
    size_t size;
    JS_DeleteProperty(ctx, plain, JS_ATOM_Symbol_iterator, 0);
    JS_DefinePropertyValueStr(ctx, plain, "hidden", hidden, 0);
    uint8_t *bytes = JS_WriteObject(ctx, &size, plain, 0);
    CHECK(bytes);
    back = JS_ReadObject(ctx, bytes, size, 0);
    JSValue text = JS_JSONStringify(ctx, back, JS_UNDEFINED, JS_UNDEFINED);
    const char *letters = JS_ToCString(ctx, text);
    CHECK(letters && !strcmp(letters, "{\"a\":1,\"get\":{\"b\":[2,\"three\"]}}"));
    JS_FreeCString(ctx, letters);
    JS_FreeValue(ctx, text);
    JS_FreeValue(ctx, back);
    js_free(ctx, bytes);
    ring = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, ring, 0, js_dup(plain));
    JS_SetPropertyUint32(ctx, ring, 1, js_dup(plain));
    bytes = JS_WriteObject(ctx, &size, ring, 0);
    CHECK(bytes);
    js_free(ctx, bytes);
    JS_SetPropertyUint32(ctx, ring, 2, js_dup(ring));
    for (int i = 0; i < 2; i++) {
        CHECK(!JS_WriteObject(ctx, &size, ring, 0) && JS_HasException(ctx));
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    bytes = JS_WriteObject(ctx, &size, ring, JS_WRITE_OBJ_REFERENCE);
    CHECK(bytes);
    back = JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_REFERENCE);
    JSValue self = JS_GetPropertyUint32(ctx, back, 2);
    CHECK(JS_IsStrictEqual(ctx, self, back));
    JS_FreeValue(ctx, self);
    JS_FreeValue(ctx, back);
    js_free(ctx, bytes);
    JS_SetPropertyUint32(ctx, ring, 2, JS_UNDEFINED);
    bytes = JS_WriteObject(ctx, &size, ring, 0);
    CHECK(bytes);
    js_free(ctx, bytes);
    JSValue shared = js_array_buffer_constructor2(ctx, JS_UNDEFINED, 8, NULL, JS_CLASS_SHARED_ARRAY_BUFFER);
    CHECK(!JS_IsException(shared));
    JS_SetPropertyUint32(ctx, ring, 2, shared);
    for (int i = 0; i < 2; i++) {
        int flags = i ? JS_WRITE_OBJ_REFERENCE : 0;
        CHECK(!JS_WriteObject(ctx, &size, ring, flags) && JS_HasException(ctx));
        JS_FreeValue(ctx, JS_GetException(ctx));
        bytes = JS_WriteObject(ctx, &size, ring, flags | JS_WRITE_OBJ_SAB);
        CHECK(bytes && !JS_HasException(ctx));
        js_free(ctx, bytes);
    }
    JS_FreeValue(ctx, ring);
    JS_FreeValue(ctx, plain);
}

int main(void)
{
    test_module_fields(true);
    test_module_fields(false);
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JS_SetModuleLoaderFunc(rt, NULL, loader, NULL);
    test_resolve(ctx);
    test_before_declaration(ctx);
    test_make_export(ctx);
    test_arguments(ctx);
    test_source_export(ctx);
    test_async_failure(ctx);
    test_eval(ctx);
    test_proxy_rings(ctx);
    test_image_oom(ctx);
    test_image(ctx);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    printf("bindings: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
