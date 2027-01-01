#include "../module.h"
#include "../module_env.h"
#include "../module_live.h"
#include "../realm.h"

LkValue Bun__Mock__call(JSContext *ctx, LkValue state, LkValue this_value, const LkValue *arguments, size_t count);
LkValue Bun__Mock__construct(JSContext *ctx, LkValue state, LkValue new_target, const LkValue *arguments, size_t count);
bool JSC__JSValue__isClass(LkValue value, JSContext *ctx);
JSValue lk_node_vm_spy_target(JSContext *ctx, JSValueConst object, JSAtom name);
bool lk_process_env_force(JSContext *ctx, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags);

/// The bits of a property's attributes, as `test_runner/mock/engine.rs` has them.
enum {
    TEST_MOCK_READ_ONLY = 1 << 1,
    TEST_MOCK_DONT_ENUM = 1 << 2,
    TEST_MOCK_DONT_DELETE = 1 << 3,
    TEST_MOCK_ACCESSOR = 1 << 4,
};

typedef struct JSMockDescriptor {
    uint32_t kind;
    uint32_t attributes;
    LkValue value;
    LkValue getter;
    LkValue setter;
} JSMockDescriptor;

typedef struct TestMockRealm {
    JSValue realm;
    JSValue function_prototype;
    JSValue state_prototype;
} TestMockRealm;

typedef struct TestMockRuntime {
    JSAtom state_key;
    const LkClass *accessor;
} TestMockRuntime;

static void test_mock_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    TestMockRealm *state = opaque;
    JS_MarkValue(rt, state->realm, mark);
    JS_MarkValue(rt, state->function_prototype, mark);
    JS_MarkValue(rt, state->state_prototype, mark);
}

static void test_mock_realm_release(JSRuntime *rt, void *opaque)
{
    TestMockRealm *state = opaque;
    JS_FreeValueRT(rt, state->realm);
    JS_FreeValueRT(rt, state->function_prototype);
    JS_FreeValueRT(rt, state->state_prototype);
    state->realm = state->function_prototype = state->state_prototype = JS_UNINITIALIZED;
}

static const LkStateOps test_mock_realm_ops = {
    .size = sizeof(TestMockRealm),
    .mark = test_mock_realm_mark,
    .release = test_mock_realm_release,
};

static void test_mock_runtime_release(JSRuntime *rt, void *opaque)
{
    TestMockRuntime *state = opaque;
    JS_FreeAtomRT(rt, state->state_key);
    state->state_key = JS_ATOM_NULL;
}

static const LkStateOps test_mock_runtime_ops = {
    .size = sizeof(TestMockRuntime),
    .release = test_mock_runtime_release,
};

/// A context of `node:vm` shares the mocks of the realm that the thread runs its program in.
static TestMockRealm *test_mock_realm(JSContext *ctx)
{
    TestMockRealm *state = lk_state(lk_realm_default(ctx), LK_UNIT_MOCK, &test_mock_realm_ops);
    if (JS_VALUE_GET_TAG(state->realm) == JS_TAG_INT && JS_VALUE_GET_INT(state->realm) == 0)
        state->realm = state->function_prototype = state->state_prototype = JS_UNINITIALIZED;
    return state;
}

static TestMockRuntime *test_mock_runtime(void)
{
    return lk_runtime_state(lk_thread_runtime->rt, LK_UNIT_MOCK, &test_mock_runtime_ops);
}

static JSAtom test_mock_state_key(JSContext *ctx)
{
    TestMockRuntime *runtime = test_mock_runtime();
    if (runtime->state_key == JS_ATOM_NULL) {
        JSValue symbol = JS_NewPrivateSymbol(ctx, "mock state");
        if (!JS_IsException(symbol)) {
            runtime->state_key = JS_ValueToAtom(ctx, symbol);
            JS_FreeValue(ctx, symbol);
        }
    }
    return runtime->state_key;
}

static const LkClass *test_mock_accessor_class(void)
{
    TestMockRuntime *runtime = test_mock_runtime();
    if (!runtime->accessor)
        runtime->accessor = lk_class_register(lk_thread_runtime->rt, "MockAccessor", 2, NULL);
    return runtime->accessor;
}

static JSObject *test_mock_object(LkValue value)
{
    return JS_VALUE_GET_OBJ(lk_decode(value));
}

static bool test_mock_is_object(LkValue value)
{
    return lk_is_heap(value) && (value & LK_KIND_MASK) == LK_KIND_OBJECT;
}

static bool test_mock_is_function(const JSObject *p)
{
    if (js_class_of(p) == JS_CLASS_PROXY)
        return p->u.proxy_data->is_func;
    return js_class_of(p) == JS_CLASS_BYTECODE_FUNCTION || lk_thread_runtime->rt->class_array[js_class_of(p)].call != NULL;
}

static JSAtom test_mock_atom(JSContext *ctx, LkValue key)
{
    return JS_ValueToAtom(ctx, lk_decode(key));
}

static int test_mock_flags(uint32_t attributes)
{
    int flags = 0;
    if (!(attributes & TEST_MOCK_READ_ONLY))
        flags |= JS_PROP_WRITABLE;
    if (!(attributes & TEST_MOCK_DONT_ENUM))
        flags |= JS_PROP_ENUMERABLE;
    if (!(attributes & TEST_MOCK_DONT_DELETE))
        flags |= JS_PROP_CONFIGURABLE;
    return flags;
}

static uint32_t test_mock_attributes(int flags)
{
    uint32_t attributes = 0;
    if (flags & JS_PROP_GETSET)
        attributes |= TEST_MOCK_ACCESSOR;
    else if (!(flags & JS_PROP_WRITABLE))
        attributes |= TEST_MOCK_READ_ONLY;
    if (!(flags & JS_PROP_ENUMERABLE))
        attributes |= TEST_MOCK_DONT_ENUM;
    if (!(flags & JS_PROP_CONFIGURABLE))
        attributes |= TEST_MOCK_DONT_DELETE;
    return attributes;
}

static void test_mock_free_descriptor(JSContext *ctx, JSPropertyDescriptor *descriptor)
{
    JS_FreeValue(ctx, descriptor->value);
    JS_FreeValue(ctx, descriptor->getter);
    JS_FreeValue(ctx, descriptor->setter);
}

LkValue JSMock__realm(JSContext *ctx)
{
    TestMockRealm *state = test_mock_realm(ctx);
    return JS_IsUninitialized(state->realm) ? LK_EMPTY : lk_own(ctx, JS_DupValue(ctx, state->realm));
}

void JSMock__setRealm(JSContext *ctx, LkValue realm, LkValue function_prototype, LkValue state_prototype)
{
    TestMockRealm *state = test_mock_realm(ctx);
    JSValue former[] = { state->realm, state->function_prototype, state->state_prototype };
    state->realm = lk_dup(realm);
    state->function_prototype = lk_dup(function_prototype);
    state->state_prototype = lk_dup(state_prototype);
    for (int i = 0; i < 3; i++)
        JS_FreeValue(ctx, former[i]);
}

static LkValue test_mock_dispatch(JSContext *ctx, LkCallFrame *frame);

static LkValue test_mock_state_of(LkValue value)
{
    if (!test_mock_is_object(value))
        return LK_EMPTY;
    JSObject *p = test_mock_object(value);
    JSAtom key = test_mock_runtime()->state_key;
    if (js_class_of(p) != lk_thread_runtime->host_function_class || key == JS_ATOM_NULL)
        return LK_EMPTY;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, p, key);
    return shape ? lk_peek(property->u.value) : LK_EMPTY;
}

LkValue JSMock__createFunction(JSContext *ctx, LkValue mock_state)
{
    TestMockRealm *state = test_mock_realm(ctx);
    JSValue function = lk_new_host_function(ctx, "", 0, test_mock_dispatch, true);
    if (JS_IsException(function))
        return LK_EMPTY;
    JSAtom key = test_mock_state_key(ctx);
    if (key == JS_ATOM_NULL
        || JS_DeleteProperty(ctx, function, JS_ATOM_length, JS_PROP_THROW) < 0
        || JS_DeleteProperty(ctx, function, JS_ATOM_name, JS_PROP_THROW) < 0
        || JS_SetPrototype(ctx, function, state->function_prototype) < 0
        || JS_DefinePropertyValue(ctx, function, key, lk_dup(mock_state), 0) < 0) {
        JS_FreeValue(ctx, function);
        return LK_EMPTY;
    }
    return lk_own(ctx, function);
}

static LkValue test_mock_dispatch(JSContext *ctx, LkCallFrame *frame)
{
    LkValue state = test_mock_state_of(frame->callee);
    if (frame->new_target != LK_UNDEFINED)
        return Bun__Mock__construct(ctx, state, frame->new_target, frame->argv, frame->argc);
    return Bun__Mock__call(ctx, state, frame->this_value, frame->argv, frame->argc);
}

LkValue JSMock__stateOf(LkValue value)
{
    LkValue state = test_mock_state_of(value);
    return state == LK_EMPTY ? LK_EMPTY : lk_own_runtime(lk_thread_runtime, lk_dup(state));
}

LkValue JSMock__createObject(JSContext *ctx, LkValue prototype)
{
    return lk_own(ctx, JS_NewObjectProto(ctx, test_mock_is_object(prototype) ? lk_decode(prototype) : JS_NULL));
}

bool lk_mock_is_state(JSContext *ctx, LkValue object)
{
    TestMockRealm *state = test_mock_realm(ctx);
    if (!test_mock_is_object(object) || !JS_IsObject(state->state_prototype))
        return false;
    JSObject *prototype = test_mock_object(object)->shape->proto;
    return prototype == JS_VALUE_GET_OBJ(state->state_prototype);
}

LkValue JSMock__strictThis(JSContext *ctx, LkValue this_value)
{
    return lk_own(ctx, lk_dup(this_value));
}

LkValue JSMock__toPropertyKey(JSContext *ctx, LkValue value)
{
    return lk_own(ctx, JS_ToPropertyKey(ctx, lk_decode(value)));
}

LkValue JSMock__get(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value = JS_GetProperty(ctx, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    return lk_own(ctx, value);
}

void JSMock__put(JSContext *ctx, LkValue object, LkValue key, LkValue value, bool is_strict)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JS_SetPropertyInternal(ctx, lk_decode(object), atom, lk_dup(value), is_strict ? JS_PROP_THROW : 0);
    JS_FreeAtom(ctx, atom);
}

bool JSMock__hasProperty(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return false;
    int has = JS_HasProperty(ctx, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    return has > 0;
}

LkValue JSMock__getOwnValue(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    if (found <= 0)
        return LK_EMPTY;
    JSValue value;
    if (!(descriptor.flags & JS_PROP_GETSET))
        value = JS_DupValue(ctx, descriptor.value);
    else if (JS_IsUndefined(descriptor.getter))
        value = JS_UNDEFINED;
    else
        value = JS_Call(ctx, descriptor.getter, lk_decode(object), 0, NULL);
    test_mock_free_descriptor(ctx, &descriptor);
    return lk_own(ctx, value);
}

LkValue JSMock__ownKeys(JSContext *ctx, LkValue object)
{
    JSPropertyEnum *keys;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &keys, &count, lk_decode(object), JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0)
        return LK_EMPTY;
    JSValue array = JS_NewArray(ctx);
    for (uint32_t i = 0; i < count && !JS_IsException(array); i++) {
        JSValue key = JS_AtomToValue(ctx, keys[i].atom);
        if (JS_IsException(key) || JS_DefinePropertyValueUint32(ctx, array, i, key, JS_PROP_C_W_E | JS_PROP_THROW) < 0) {
            JS_FreeValue(ctx, array);
            array = JS_EXCEPTION;
        }
    }
    JS_FreePropertyEnum(ctx, keys, count);
    return lk_own(ctx, array);
}

bool JSMock__getOwnPropertyDescriptor(JSContext *ctx, LkValue object, LkValue key, JSMockDescriptor *out)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return false;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    if (found <= 0)
        return false;
    out->attributes = test_mock_attributes(descriptor.flags);
    if (descriptor.flags & JS_PROP_GETSET) {
        out->kind = 2;
        out->getter = lk_own(ctx, JS_DupValue(ctx, descriptor.getter));
        out->setter = lk_own(ctx, JS_DupValue(ctx, descriptor.setter));
    } else {
        out->kind = 1;
        out->value = lk_own(ctx, JS_DupValue(ctx, descriptor.value));
    }
    test_mock_free_descriptor(ctx, &descriptor);
    return true;
}

static int test_mock_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst getter, JSValueConst setter, uint32_t attributes)
{
    int flags = test_mock_flags(attributes) | JS_PROP_THROW | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE;
    if (attributes & TEST_MOCK_ACCESSOR)
        flags = (flags & ~JS_PROP_WRITABLE) | JS_PROP_HAS_GET | JS_PROP_HAS_SET;
    else
        flags |= JS_PROP_HAS_WRITABLE | JS_PROP_HAS_VALUE;
    return JS_DefineProperty(ctx, object, atom, value, getter, setter, flags);
}

void JSMock__defineOwnProperty(JSContext *ctx, LkValue object, LkValue key, const JSMockDescriptor *descriptor)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    uint32_t attributes = descriptor->attributes & ~TEST_MOCK_ACCESSOR;
    if (descriptor->kind == 2)
        attributes |= TEST_MOCK_ACCESSOR;
    test_mock_define(ctx, lk_decode(object), atom, lk_decode(descriptor->value), lk_decode(descriptor->getter), lk_decode(descriptor->setter), attributes);
    JS_FreeAtom(ctx, atom);
}

void JSMock__deleteProperty(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JS_DeleteProperty(ctx, lk_decode(object), atom, 0);
    JS_FreeAtom(ctx, atom);
}

static LkValue test_mock_accessor_create(JSContext *ctx, JSValueConst getter, JSValueConst setter)
{
    JSValue cell = lk_instance_create(ctx, test_mock_accessor_class(), JS_NULL, NULL);
    if (JS_IsException(cell))
        return LK_EMPTY;
    LkInstance *instance = lk_instance_of(cell, test_mock_accessor_class());
    lk_instance_set_slot(lk_runtime(ctx), instance, 0, JS_DupValue(ctx, getter));
    lk_instance_set_slot(lk_runtime(ctx), instance, 1, JS_DupValue(ctx, setter));
    return lk_own(ctx, cell);
}

LkValue JSMock__getOwnPropertyStorage(JSContext *ctx, LkValue object, LkValue key, uint32_t *attributes)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    if (found <= 0)
        return LK_EMPTY;
    *attributes = test_mock_attributes(descriptor.flags);
    LkValue storage = descriptor.flags & JS_PROP_GETSET
        ? test_mock_accessor_create(ctx, descriptor.getter, descriptor.setter)
        : lk_own(ctx, JS_DupValue(ctx, descriptor.value));
    test_mock_free_descriptor(ctx, &descriptor);
    return storage;
}

/// A property that the object itself answers for: the length of an array, the characters and the length of a String
/// object, `lastIndex`, the elements of a typed array. The engine reads the slot of some of them without asking for its
/// flags, so nothing else may ever stand there.
static bool test_mock_is_slot_of_engine(JSContext *ctx, JSObject *p, JSAtom atom)
{
    uint32_t index;
    if (JS_AtomIsArrayIndex(ctx, &index, atom)) {
        return is_typed_array(js_class_of(p))
            || (js_class_of(p) == JS_CLASS_STRING && index < js_string_obj_get_length(ctx, JS_MKPTR(JS_TAG_OBJECT, p)));
    }
    if (atom == JS_ATOM_length)
        return js_class_of(p) == JS_CLASS_ARRAY || js_class_of(p) == JS_CLASS_STRING;
    return atom == JS_ATOM_lastIndex && js_class_of(p) == JS_CLASS_REGEXP;
}

/// Writes the property whatever its attributes are and whether or not the object is extensible, as `putDirect` of
/// JavaScriptCore does.
static void test_mock_force(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst getter, JSValueConst setter, uint32_t attributes)
{
    int flags = test_mock_flags(attributes) | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE;
    if (attributes & TEST_MOCK_ACCESSOR)
        flags = (flags & ~JS_PROP_WRITABLE) | JS_PROP_HAS_GET | JS_PROP_HAS_SET;
    else
        flags |= JS_PROP_HAS_WRITABLE | JS_PROP_HAS_VALUE;
    if (lk_process_env_force(ctx, object, atom, value, getter, setter, flags))
        return;
    JSObject *p = JS_VALUE_GET_OBJ(object);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, p, atom);
    if (shape && !(shape->flags & JS_PROP_CONFIGURABLE)) {
        if (js_shape_prepare_update(ctx, p, &shape) < 0)
            return;
        shape->flags |= JS_PROP_CONFIGURABLE;
    }
    bool was_extensible = js_is_extensible(p);
    p->extensible = true;
    test_mock_define(ctx, object, atom, value, getter, setter, attributes);
    p->extensible = was_extensible;
}

void JSMock__setName(JSContext *ctx, LkValue function, LkValue name)
{
    test_mock_force(ctx, lk_decode(function), JS_ATOM_name, lk_decode(name), JS_UNDEFINED, JS_UNDEFINED,
        TEST_MOCK_READ_ONLY | TEST_MOCK_DONT_ENUM);
}

void JSMock__putOwnPropertyStorage(JSContext *ctx, LkValue object, LkValue key, LkValue storage, uint32_t attributes, bool is_opaque)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JSValue value = lk_decode(storage);
    JSValue getter = JS_UNDEFINED;
    JSValue setter = JS_UNDEFINED;
    if (attributes & TEST_MOCK_ACCESSOR) {
        LkInstance *cell = lk_instance_of(value, test_mock_accessor_class());
        getter = cell->slots[0];
        setter = cell->slots[1];
        value = JS_UNDEFINED;
    }
    if (is_opaque)
        test_mock_define(ctx, lk_decode(object), atom, value, getter, setter, attributes);
    else if (!test_mock_is_slot_of_engine(ctx, test_mock_object(object), atom))
        test_mock_force(ctx, lk_decode(object), atom, value, getter, setter, attributes);
    JS_FreeAtom(ctx, atom);
}

LkValue JSMock__createAccessor(JSContext *ctx, LkValue getter, LkValue setter)
{
    return test_mock_accessor_create(ctx, lk_decode(getter), lk_decode(setter));
}

bool JSMock__accessorContains(LkValue accessor, LkValue value, bool as_getter)
{
    if (!test_mock_is_object(accessor))
        return false;
    LkInstance *cell = lk_instance_of(lk_decode(accessor), test_mock_accessor_class());
    return cell && (lk_peek(cell->slots[0]) == value || (!as_getter && lk_peek(cell->slots[1]) == value));
}

void JSMock__removeOwnProperty(JSContext *ctx, LkValue object, LkValue key, bool is_opaque)
{
    JSMock__deleteProperty(ctx, object, key);
}

void JSMock__setArrayLength(JSContext *ctx, LkValue array, uint32_t length)
{
    JS_SetProperty(ctx, lk_decode(array), JS_ATOM_length, JS_NewUint32(ctx, length));
}

LkValue JSMock__intrinsic(JSContext *ctx, uint8_t which)
{
    switch (which) {
    case 0:
        return lk_own(ctx, JS_DupValue(ctx, ctx->class_proto[JS_CLASS_OBJECT]));
    case 1:
        return lk_own(ctx, JS_DupValue(ctx, ctx->function_proto));
    case 2:
        return lk_own(ctx, JS_DupValue(ctx, ctx->class_proto[JS_CLASS_REGEXP]));
    case 3:
        return lk_own(ctx, JS_AtomToValue(ctx, JS_ATOM_Symbol_toStringTag));
    default:
        return lk_own(ctx, JS_AtomToValue(ctx, JS_ATOM_Symbol_dispose));
    }
}

void JSMock__setPrototype(JSContext *ctx, LkValue object, LkValue prototype)
{
    JS_SetPrototype(ctx, lk_decode(object), lk_decode(prototype));
}

uint8_t JSMock__functionKind(LkValue value)
{
    if (!test_mock_is_object(value) || test_mock_object(value)->class_id == JS_CLASS_PROXY)
        return 0;
    return test_mock_is_function(test_mock_object(value)) && test_mock_state_of(value) == LK_EMPTY;
}

/// quickjs keeps the name of a function only in its `name` property, so there is none but for a proxy.
LkValue JSMock__intrinsicName(JSContext *ctx, LkValue function)
{
    bool is_proxy = test_mock_is_object(function) && test_mock_object(function)->class_id == JS_CLASS_PROXY;
    return lk_own(ctx, JS_NewString(ctx, is_proxy ? "mockConstructor" : ""));
}

bool JSMock__isPlainFunction(LkValue value)
{
    if (!test_mock_is_object(value) || !js_class_has_bytecode(test_mock_object(value)->class_id))
        return false;
    return !JSC__JSValue__isClass(value, js_code_realm(js_object_code(test_mock_object(value))));
}

LkValue JSMock__construct(JSContext *ctx, LkValue constructor, const LkValue *arguments, size_t count, LkValue new_target)
{
    JSValue inline_values[8];
    JSValue *values = count <= 8 ? inline_values : js_malloc(ctx, sizeof(JSValue) * count);
    if (!values)
        return LK_EMPTY;
    for (size_t i = 0; i < count; i++)
        values[i] = lk_decode(arguments[i]);
    JSValue result = JS_CallConstructor2(ctx, lk_decode(constructor), lk_decode(new_target), (int)count, vc(values));
    if (values != inline_values)
        js_free(ctx, values);
    return lk_own(ctx, result);
}

LkValue JSMock__spyTarget(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom name = JS_ValueToAtom(ctx, lk_decode(key));
    if (name == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue spied = lk_node_vm_spy_target(ctx, lk_decode(object), name);
    if (!JS_IsException(spied))
        spied = lk_module_env_behind(ctx, spied);
    JSValue target = JS_IsException(spied) ? JS_EXCEPTION : lk_module_live_holder(ctx, spied, name);
    JS_FreeValue(ctx, spied);
    JS_FreeAtom(ctx, name);
    return JS_IsException(target) ? LK_EMPTY : lk_own(ctx, target);
}

static bool test_mock_is_builtin_function(JSValueConst value)
{
    return JS_IsObject(value) && js_class_has_bytecode(js_class_of(JS_VALUE_GET_OBJ(value)))
        && js_code_is(js_object_code(JS_VALUE_GET_OBJ(value)), JSCodeFlag_builtin);
}

/// Only a getter of Bun's own modules is read. A getter of the program or a native one must not run here.
void JSMock__materializeGetter(JSContext *ctx, LkValue object, LkValue key)
{
    if (test_mock_object(object)->class_id == JS_CLASS_PROXY)
        return;
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JSPropertyDescriptor descriptor;
    if (JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom) > 0) {
        if ((descriptor.flags & JS_PROP_GETSET) && test_mock_is_builtin_function(descriptor.getter))
            JS_FreeValue(ctx, JS_GetProperty(ctx, lk_decode(object), atom));
        test_mock_free_descriptor(ctx, &descriptor);
    }
    JS_FreeAtom(ctx, atom);
}

uint8_t JSMock__lookupProperty(JSContext *ctx, LkValue object, LkValue key, uint32_t *attributes, LkValue *value)
{
    *attributes = 0;
    *value = LK_EMPTY;
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return 0;
    uint8_t found = 0;
    if (test_mock_object(object)->class_id == JS_CLASS_PROXY) {
        found = JS_HasProperty(ctx, lk_decode(object), atom) > 0 ? 1 | 2 | 4 : 0;
        JS_FreeAtom(ctx, atom);
        return found;
    }
    JSValue holder = JS_DupValue(ctx, lk_decode(object));
    for (bool is_own = true; JS_IsObject(holder); is_own = false) {
        if (!is_own && js_class_of(JS_VALUE_GET_OBJ(holder)) == JS_CLASS_PROXY) {
            if (JS_HasProperty(ctx, holder, atom) > 0)
                found = 1 | 4;
            break;
        }
        JSPropertyDescriptor descriptor;
        int has = JS_GetOwnProperty(ctx, &descriptor, holder, atom);
        if (has < 0)
            break;
        if (has) {
            *attributes = test_mock_attributes(descriptor.flags);
            found = 1 | (is_own ? 2 : 0) | (descriptor.flags & JS_PROP_GETSET ? 0 : 4);
            if (!(descriptor.flags & JS_PROP_GETSET) && js_class_of(JS_VALUE_GET_OBJ(holder)) != JS_CLASS_MODULE_NS)
                *value = lk_own(ctx, JS_DupValue(ctx, descriptor.value));
            test_mock_free_descriptor(ctx, &descriptor);
            break;
        }
        JSValue next = JS_GetPrototype(ctx, holder);
        JS_FreeValue(ctx, holder);
        holder = next;
    }
    JS_FreeValue(ctx, holder);
    JS_FreeAtom(ctx, atom);
    return found;
}

bool JSMock__isOpaqueProperty(JSContext *ctx, LkValue object, LkValue key)
{
    return test_mock_object(object)->class_id == JS_CLASS_PROXY;
}

/// Only a compiled executable has built-in objects whose properties cannot be replaced.
void JSMock__checkSpyIsAllowed(JSContext *ctx, LkValue object, LkValue key)
{
}

bool JSMock__isModuleNamespace(LkValue value)
{
    return test_mock_is_object(value) && test_mock_object(value)->class_id == JS_CLASS_MODULE_NS;
}

/// Writes the binding of the module that declares the export, which every importer reads.
static void test_mock_write_export(JSContext *ctx, LkValue object, LkValue key, LkValue value)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom);
    if (found > 0) {
        test_mock_free_descriptor(ctx, &descriptor);
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, test_mock_object(object), atom);
        if (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_VARREF && !js_is_live_binding(property->u.var_ref))
            set_value(ctx, property->u.var_ref->pvalue, lk_dup(value));
        else
            JS_ThrowTypeError(ctx, "Cannot replace an export of the module namespace object");
    } else if (found == 0) {
        JS_ThrowTypeError(ctx, "The module namespace object has no such export");
    }
    JS_FreeAtom(ctx, atom);
}

bool JSMock__replaceExport(JSContext *ctx, LkValue object, LkValue key, LkValue value)
{
    if (!JSMock__isModuleNamespace(object))
        return false;
    test_mock_write_export(ctx, object, key, value);
    return true;
}

void JSMock__restoreExport(JSContext *ctx, LkValue object, LkValue key, LkValue original)
{
    if (JSMock__isModuleNamespace(object))
        test_mock_write_export(ctx, object, key, original);
}

bool JSMock__canRedefine(JSContext *ctx, LkValue object, LkValue key)
{
    JSAtom atom = test_mock_atom(ctx, key);
    if (atom == JS_ATOM_NULL)
        return false;
    bool can = !test_mock_is_slot_of_engine(ctx, test_mock_object(object), atom);
    JS_FreeAtom(ctx, atom);
    return can;
}

static bool test_mock_tag_is(const char *tag, size_t length, const char *expected)
{
    return length == strlen(expected) && !memcmp(tag, expected, length);
}

static uint8_t test_mock_kind_of_tag(JSContext *ctx, JSValueConst value, const char *tag, size_t length)
{
    if (test_mock_tag_is(tag, length, "[object Object]"))
        return 2;
    if (test_mock_tag_is(tag, length, "[object Module]"))
        return 3;
    return JS_IsFunction(ctx, value) && memmem(tag, length, "Function", strlen("Function")) ? 4 : 0;
}

static bool test_mock_is_global(JSRuntime *rt, const JSObject *p)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (JS_IsObject(realm->global_obj) && JS_VALUE_GET_OBJ(realm->global_obj) == p)
            return true;
    }
    return false;
}

uint8_t JSMock__automockKind(JSContext *ctx, LkValue value)
{
    if (!test_mock_is_object(value) || test_mock_state_of(value) != LK_EMPTY)
        return 0;
    JSValue object = lk_decode(value);
    if (test_mock_is_global(ctx->rt, test_mock_object(value)))
        return 0;
    int is_array = js_is_array(ctx, object);
    if (is_array < 0)
        return 0;
    if (is_array)
        return 1;
    JSValue tag = js_object_toString(ctx, object, 0, NULL);
    if (JS_IsException(tag)) {
        JSValue error = JS_GetException(ctx);
        if (JS_IsUncatchableError(error)) {
            JS_Throw(ctx, error);
            return 0;
        }
        JS_FreeValue(ctx, error);
        if (JS_IsFunction(ctx, object))
            return 4;
        JSClassID class_id = test_mock_object(value)->class_id;
        return class_id == JS_CLASS_OBJECT || class_id == JS_CLASS_PROXY ? 2 : 0;
    }
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, tag);
    JS_FreeValue(ctx, tag);
    if (!text)
        return 0;
    uint8_t kind = test_mock_kind_of_tag(ctx, object, text, length);
    JS_FreeCString(ctx, text);
    return kind;
}

LkValue JSMock__resolvedPromise(JSContext *ctx, LkValue value)
{
    JSValueConst argument = lk_decode(value);
    return lk_own(ctx, js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&argument), 0));
}

LkValue JSMock__promiseResult(JSContext *ctx, LkValue promise)
{
    return lk_own(ctx, JS_PromiseResult(ctx, lk_decode(promise)));
}

LkValue JSMock__processEnv(JSContext *ctx)
{
    JSValue process = lk_realm_object(ctx, LK_REALM_PROCESS);
    if (JS_IsException(process))
        return LK_EMPTY;
    JSValue env = JS_GetPropertyStr(ctx, process, "env");
    JS_FreeValue(ctx, process);
    if (JS_IsException(env))
        return LK_EMPTY;
    if (!JS_IsObject(env)) {
        JS_FreeValue(ctx, env);
        env = lk_process_env(ctx);
    }
    return lk_own(ctx, env);
}

double JSMock__getCurrentUnixTimeMs(void)
{
    return (double)(js__gettimeofday_us() / 1000);
}

/// Only compiled code waits for the loader's promise in a way of its own.
bool JSMock__reactAheadOfProgram(JSContext *ctx, LkValue import, LkValue promise, LkValue did_settle)
{
    return false;
}
