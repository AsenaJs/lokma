#include "../lokma.h"

#include <stdio.h>

typedef struct NodeFsState {
    JSAtom dirent_kind;
} NodeFsState;

static void node_fs_state_release(JSRuntime *rt, void *opaque)
{
    NodeFsState *state = opaque;
    JS_FreeAtomRT(rt, state->dirent_kind);
    state->dirent_kind = JS_ATOM_NULL;
}

static const LkStateOps node_fs_state_ops = {
    .size = sizeof(NodeFsState),
    .release = node_fs_state_release,
};

static JSAtom node_fs_dirent_kind_atom(JSContext *ctx)
{
    NodeFsState *state = lk_runtime_state(JS_GetRuntime(ctx), LK_UNIT_NODE_FS, &node_fs_state_ops);
    if (state->dirent_kind == JS_ATOM_NULL) {
        JSValue symbol = JS_NewPrivateSymbol(ctx, "direntKind");
        if (JS_IsException(symbol))
            return JS_ATOM_NULL;
        state->dirent_kind = JS_ValueToAtom(ctx, symbol);
        JS_FreeValue(ctx, symbol);
    }
    return state->dirent_kind;
}

static JSAtom node_fs_atom(JSContext *ctx, const EncodedSlice *name)
{
    JSValue text = lk_from_slice(ctx, *name);
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    return atom;
}

static int node_fs_put_direct(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value)
{
    JSObject *p = JS_VALUE_GET_OBJ(object);
    JSProperty *property;
    JSShapeProperty *shape_property = find_own_property(&property, p, atom);
    if (!shape_property) {
        property = add_property(ctx, p, atom, JS_PROP_C_W_E);
        if (!property)
            return -1;
        property->u.value = JS_DupValue(ctx, value);
        return 0;
    }
    if (js_update_property_flags(ctx, p, &shape_property, shape_property->flags | JS_PROP_CONFIGURABLE))
        return -1;
    return JS_DefinePropertyValue(ctx, object, atom, JS_DupValue(ctx, value), JS_PROP_C_W_E | JS_PROP_THROW);
}

static JSValue node_fs_accessor(JSContext *ctx, const char *kind, const char *name, int length, LkHostFunction *function)
{
    char text[64];
    snprintf(text, sizeof(text), "%s %s", kind, name);
    return lk_new_host_function(ctx, text, length, function, false);
}

void JSC__JSObject__putHiddenAccessor(LkValue object, JSContext *ctx, const EncodedSlice *name, LkHostFunction *getter, LkHostFunction *setter)
{
    JSAtom atom = node_fs_atom(ctx, name);
    const char *text = atom == JS_ATOM_NULL ? NULL : JS_AtomToCString(ctx, atom);
    if (!text)
        abort();
    JSValue get = node_fs_accessor(ctx, "get", text, 0, getter);
    JSValue set = node_fs_accessor(ctx, "set", text, 1, setter);
    if (JS_IsException(get) || JS_IsException(set)
        || JS_DefinePropertyGetSet(ctx, lk_decode(object), atom, get, set, JS_PROP_CONFIGURABLE) < 0)
        abort();
    JS_FreeCString(ctx, text);
    JS_FreeAtom(ctx, atom);
}

void JSC__JSObject__putClassPrototype(LkValue constructor, JSContext *ctx, LkValue prototype)
{
    if (JS_DefinePropertyValue(ctx, lk_decode(constructor), JS_ATOM_prototype, lk_dup(prototype), 0) < 0
        || JS_DefinePropertyValue(ctx, lk_decode(prototype), JS_ATOM_constructor, lk_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        abort();
    JS_VALUE_GET_OBJ(lk_decode(prototype))->is_prototype = 1;
}

bool JSC__JSObject__mayBePrototype(LkValue object)
{
    JSObject *p = JS_VALUE_GET_OBJ(lk_decode(object));
    JSProperty *property;
    return p->is_prototype || find_own_property(&property, p, JS_ATOM_constructor);
}

bool JSC__JSObject__assignOwnValue(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    JSValue target = lk_decode(object);
    JSAtom atom = node_fs_atom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    int result;
    if (JS_VALUE_GET_OBJ(target)->class_id == JS_CLASS_OBJECT)
        result = node_fs_put_direct(ctx, target, atom, lk_decode(value));
    else
        result = JS_DefinePropertyValue(ctx, target, atom, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW);
    JS_FreeAtom(ctx, atom);
    return result >= 0;
}

int64_t JSC__JSValue__toBigInt64(LkValue value, JSContext *ctx)
{
    int64_t result;
    if (JS_ToBigInt64(ctx, &result, lk_decode(value)))
        return 0;
    return result;
}

void Bun__Dirent__putKind(LkValue object, JSContext *ctx, LkValue kind)
{
    JSAtom atom = node_fs_dirent_kind_atom(ctx);
    if (atom == JS_ATOM_NULL || node_fs_put_direct(ctx, lk_decode(object), atom, lk_decode(kind)) < 0)
        abort();
}

LkValue Bun__Dirent__getKind(LkValue object, JSContext *ctx)
{
    JSAtom atom = node_fs_dirent_kind_atom(ctx);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    for (JSObject *p = JS_VALUE_GET_OBJ(lk_decode(object)); p && p->class_id != JS_CLASS_PROXY; p = p->shape->proto) {
        JSProperty *property;
        if (find_own_property(&property, p, atom))
            return lk_own(ctx, JS_DupValue(ctx, property->u.value));
    }
    return LK_UNDEFINED;
}
