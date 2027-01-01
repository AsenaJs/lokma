#include "JSGlobalObject.h"
#include <assert.h>
#include <stdlib.h>
#include "native_errors.inc"

_Static_assert(offsetof(JSContext, object.cell) == 0);
_Static_assert(offsetof(JSContext, variableObject) == 0);
_Static_assert(offsetof(JSContext, variables.fields) <= UINT32_MAX);
_Static_assert(sizeof(((JSContext *)0)->native_error_proto) == JS_NATIVE_ERROR_COUNT * sizeof(JSValue));

int main(void)
{
    static JSRuntime runtime;
    static JSContext context;
    JSGlobalObject *realm = &context;
    realm->rt = &runtime;
    assert(JSGlobalObject_vm(realm) == &runtime);
    assert(JSGlobalObject_cell(realm) == &context.object.cell);
    assert(JSGlobalObject_variables(realm) == &context.variables);
    assert(JSGlobalObject_watchpoints(realm) == &context.watchpoints);
    assert(JSGlobalObject_arrays(realm) == &context.arrays);
    assert(JSGlobalObject_typedArrays(realm) == &context.typedArrays);
    static JSContext other;
    other.rt = &runtime;
    js_promise_intrinsics_ready(realm);
    assert(context.std_promise_then && context.std_promise_species && context.std_promise_resolve);
    assert(!other.std_promise_then && !other.std_promise_species && !other.std_promise_resolve);
    other.holds_jobs = true;
    js_promise_intrinsics_ready(&other);
    assert(!other.std_promise_then && !other.std_promise_species && !other.std_promise_resolve);
    assert(other.holds_jobs && !context.holds_jobs);
    init_list_head(&runtime.context_list);
    list_add_tail(&context.link, &runtime.context_list);
    list_add_tail(&other.link, &runtime.context_list);
    runtime.classes.size = 2;
    JSGlobalObject_growClassPrototypes(&runtime);
    assert(context.classProtoCount == 2 && other.classProtoCount == 2);
    assert(context.class_proto[0] == ValueNull && other.class_proto[1] == ValueNull);
    context.class_proto[0] = JSValue_fromInt32(7);
    other.class_proto[1] = JSValue_fromInt32(11);
    runtime.classes.size = 5;
    JSGlobalObject_growClassPrototypes(&runtime);
    assert(context.classProtoCount == 5 && other.classProtoCount == 5);
    assert(context.class_proto[0] == JSValue_fromInt32(7));
    assert(other.class_proto[1] == JSValue_fromInt32(11));
    for (int i = 2; i < 5; i++)
        assert(context.class_proto[i] == ValueNull && other.class_proto[i] == ValueNull);
    free(context.class_proto);
    free(other.class_proto);
#define SET_VALUE(name) realm->name = JSValue_fromInt32(++index);
    int index = 0;
    FOR_EACH_VALUE_OF_REALM(SET_VALUE)
#undef SET_VALUE
#define CHECK_VALUE(name) do { index++; assert(JSValue_isInt32(context.name)); } while (0);
    int count = index;
    index = 0;
#include "realm_values.inc"
#undef CHECK_VALUE
    assert(index == count);
    return 0;
}
