/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The functions of today's core/properties.c and core/shapes.c on the new core, for the shared half: engine.c includes this file behind JSAPI.c. Behaviour and texts are those of today's bodies.
/// What comes back as a JSValue is counted, a parameter that goes over is given back at the end, all others are borrowed.
#include "PropertyMethods.h"
#include "JSValueProperties.h"
#include "JSHostObject.h"
#include "JSCell.h"
#include "NativeExecutable.h"
#include "Interpreter.h"
#include "StructureInternals.h"

/// JS_PROP_ of quickjs.h and the attributes of a slot: writable, enumerable and configurable say the opposite.
static uint32_t js_attributes_of(int flags)
{
    return (flags & JS_PROP_WRITABLE ? 0 : ReadOnly) | (flags & JS_PROP_ENUMERABLE ? 0 : DontEnum) | (flags & JS_PROP_CONFIGURABLE ? 0 : DontDelete);
}
static int js_flags_of(uint32_t attributes)
{
    bool is_accessor = attributes & (Accessor | CustomAccessor);
    return (attributes & ReadOnly || is_accessor ? 0 : JS_PROP_WRITABLE) | (attributes & DontEnum ? 0 : JS_PROP_ENUMERABLE) | (attributes & DontDelete ? 0 : JS_PROP_CONFIGURABLE) | (is_accessor ? JS_PROP_GETSET : 0);
}
static JSObject *js_cell_object(JSValueConst v) { return (JSObject *)JSValue_asCell(v); }
static bool js_is_index(JSContext *ctx, JSAtom name, uint32_t *index)
{
    if (__JS_AtomIsTaggedInt(name)) {
        *index = __JS_AtomToUInt32(name);
        return true;
    }
    return JS_AtomIsArrayIndex(ctx, index, name);
}

JSAtom JSAtom_fromIndex(JSGlobalObject *ctx, uint32_t index) { return JS_NewAtomUInt32(ctx, index); }
bool JSValue_toArrayLength(JSGlobalObject *ctx, JSValue value, uint32_t *length) { return !JS_ToArrayLengthFree(ctx, length, js_dup(value), false); }
void JSGlobalObject_throwNotAnObject(JSGlobalObject *ctx, JSValue base, JSAtom name) { js_throw_not_an_object(ctx, base, name); }

/// The definition of an element of a typed array, that would be another than writable, enumerable, configurable and in bounds.
static int js_refuse_element(JSContext *ctx, const JSObject *o, PropertyRefusal refusal, JSAtom name, int flags)
{
    uint32_t index;
    if (!js_is_index(ctx, name, &index))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to store canonical numeric string property on a typed array");
    if (JSArrayBufferView_isDetached((const JSArrayBufferView *)o))
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "Underlying ArrayBuffer has been detached from the view or out-of-bounds");
    if (refusal == PropertyRefusal_NotExtensible)
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to store out-of-bounds property on a typed array at index: %.0f", (double)index);
    return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to store %s property on a typed array at index: %u", refusal == PropertyRefusal_ChangeAccessMechanism ? "accessor"
        : refusal == PropertyRefusal_ChangeConfigurable ? "non-configurable" : refusal == PropertyRefusal_ChangeEnumerable ? "non-enumerable" : "non-writable", index);
}

/// 0 or -1, as the flags say. A definition has another text than a write where a list may not grow.
static int js_refuse(JSContext *ctx, PropertyRefusal refusal, JSValueConst base, JSAtom name, int flags, bool defines)
{
    uint32_t index;
    bool is_array = js_is_object(base) && JSObject_isJSArray(js_cell_object(base));
    uint8_t type = js_is_object(base) ? js_cell_object(base)->cell.type : 0;
    if (defines && refusal != PropertyRefusal_None && refusal != PropertyRefusal_Threw && type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView) {
        int numeric = JS_AtomIsNumericIndex(ctx, name);
        if (numeric < 0)
            return -1;
        if (numeric > 0)
            return js_refuse_element(ctx, js_cell_object(base), refusal, name, flags);
    }
    switch (refusal) {
    case PropertyRefusal_None: return true;
    case PropertyRefusal_Ignored: return false;
    case PropertyRefusal_Threw: return -1;
    case PropertyRefusal_ReadOnly:
        if (is_array && name == JS_ATOM_length)
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "Array length is not writable");
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    case PropertyRefusal_NoSetter: return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    case PropertyRefusal_NotExtensible:
        if (!defines && is_array && js_is_index(ctx, name, &index))
            return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
        return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to define property on object that is not extensible.");
    case PropertyRefusal_NotConfigurable:
        return JS_ThrowTypeErrorOrFalse(ctx, flags, is_array && name == JS_ATOM_length ? "Unable to delete property." : "setter is forbidden");
    case PropertyRefusal_ChangeConfigurable: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change configurable attribute of unconfigurable property.");
    case PropertyRefusal_ChangeEnumerable: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change enumerable attribute of unconfigurable property.");
    case PropertyRefusal_ChangeAccessMechanism: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change access mechanism for an unconfigurable property.");
    case PropertyRefusal_ChangeWritable: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change writable attribute of unconfigurable property.");
    case PropertyRefusal_ChangeReadOnlyValue: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change value of a readonly property.");
    case PropertyRefusal_ChangeGetter: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change the getter of an unconfigurable property.");
    case PropertyRefusal_TrapReturnedFalse:
        if (!(flags & JS_PROP_THROW) && !((flags & JS_PROP_THROW_STRICT) && is_strict_mode(ctx)))
            return false;
        JS_ThrowTypeErrorAtom(ctx, defines ? "Proxy's 'defineProperty' trap returned falsy value for property '%s'" : "Proxy object's 'set' trap returned falsy value for property '%s'", name);
        return -1;
    case PropertyRefusal_ChangeSetter: return JS_ThrowTypeErrorOrFalse(ctx, flags, "Attempting to change the setter of an unconfigurable property.");
    }
    return -1;
}
void JSGlobalObject_throwPropertyRefusal(JSGlobalObject *ctx, PropertyRefusal refusal, JSValue base, JSAtom name) { js_refuse(ctx, refusal, base, name, JS_PROP_THROW, false); }

static bool js_is_module_ns(JSObject *p)
{
    JSClassID id = JSCell_classID(&p->cell);
    return id == JS_CLASS_MODULE_NS || id == JS_CLASS_DEFERRED_MODULE_NS;
}

static JSValue JS_GetPropertyInternal(JSContext *ctx, JSValueConst obj, JSAtom prop, JSValueConst this_obj, bool throw_ref_error)
{
    PropertySlot slot;
    if (js_is_exception(obj))
        return JS_EXCEPTION;
    JSValue value = JSValue_get(ctx, obj, prop, this_obj, &slot);
    if (js_is_exception(value) || slot.propertyType != PropertySlot_Unset)
        return js_dup(value);
    if (JS_HasException(ctx))
        return JS_EXCEPTION;
    return throw_ref_error ? JS_ThrowReferenceErrorNotDefined(ctx, prop) : JS_UNDEFINED;
}

static int JS_SetPropertyInternal2(JSContext *ctx, JSValueConst obj, JSAtom prop, JSValue val, JSValueConst this_obj, int flags)
{
    bool throws = flags & JS_PROP_THROW || (flags & JS_PROP_THROW_STRICT && is_strict_mode(ctx));
    if (flags & JS_PROP_NO_ADD && js_is_object(obj)) {
        int found = JS_HasProperty(ctx, obj, prop);
        if (!found)
            JS_ThrowReferenceErrorNotDefined(ctx, prop);
        if (found <= 0) {
            JS_FreeValue(ctx, val);
            return -1;
        }
    }
    PutPropertySlot slot = { .isStrictMode = throws };
    int answer = JSValue_put(ctx, obj, prop, val, this_obj, &slot);
    if (!answer && JS_HasException(ctx))
        answer = -1;
    JS_FreeValue(ctx, val);
    return answer;
}

/// Whoever asks only whether a property is there and how it may be used makes neither a static nor a late one.
static bool js_knows_attributes(JSContext *ctx, JSObject *p, JSAtom name, uint32_t *attributes)
{
    const Structure *s = JSCell_structure(&p->cell);
    if (Structure_typeInfo(s).flags & OverridesGetOwnPropertySlot || __JS_AtomIsTaggedInt(name))
        return false;
    return Structure_get(ctx->rt, JSCell_structure(&p->cell), name, attributes) != invalidOffset || (Structure_hasNonReifiedStaticProperties(s) && Structure_findPropertyHashEntry(s, name, attributes));
}
static int JS_GetOwnPropertyInternal2(JSContext *ctx, JSPropertyDescriptor *desc, JSObject *p, JSAtom prop, int *pflags);
/// A bit without its JS_PROP_HAS_ counts for a property that is new, as in today's JS_CreateProperty().
int JS_DefineProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop, JSValueConst val, JSValueConst getter, JSValueConst setter, int flags)
{
    uint32_t index;
    if (!js_is_object(this_obj)) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    JSObject *p = js_cell_object(this_obj);
    bool is_index = js_is_index(ctx, prop, &index);
    bool is_ordinary = flags & JS_PROP_NO_EXOTIC;
    int unsaid = flags & JS_PROP_C_W_E & ~(flags >> JS_PROP_HAS_SHIFT);
    if (unsaid) {
        int found;
        uint32_t attributes;
        if (!is_index && is_ordinary) {
            Structure *s = JSCell_structure(&p->cell);
            found = Structure_get(ctx->rt, s, prop, &attributes) != invalidOffset
                || (Structure_hasNonReifiedStaticProperties(s) && Structure_findPropertyHashEntry(s, prop, &attributes));
        } else if (!is_index && js_knows_attributes(ctx, p, prop, &attributes))
            found = true;
        else {
            PropertySlot slot;
            PropertySlot_init(&slot);
            slot.internalMethodType = InternalMethodType_GetOwnProperty;
            found = is_index ? (is_ordinary ? JSObject_getOwnPropertySlotByIndexOrdinary : JSObject_getOwnPropertySlotByIndex)(ctx, p, index, &slot)
                             : JSObject_getOwnPropertySlot(ctx, p, prop, &slot);
            if (JS_HasException(ctx))
                found = -1;
        }
        if (found < 0)
            return -1;
        if (!found)
            flags |= unsaid << JS_PROP_HAS_SHIFT;
    }
    PropertyDescriptor d = { val, JS_IsFunction(ctx, getter) ? getter : ValueUndefined, JS_IsFunction(ctx, setter) ? setter : ValueUndefined, js_attributes_of(flags), 0 };
    d.present = (flags & JS_PROP_HAS_VALUE ? Descriptor_hasValue : 0) | (flags & JS_PROP_HAS_WRITABLE ? Descriptor_hasWritable : 0) | (flags & JS_PROP_HAS_ENUMERABLE ? Descriptor_hasEnumerable : 0)
        | (flags & JS_PROP_HAS_CONFIGURABLE ? Descriptor_hasConfigurable : 0) | (flags & JS_PROP_HAS_GET ? Descriptor_hasGet : 0) | (flags & JS_PROP_HAS_SET ? Descriptor_hasSet : 0);
    PropertyRefusal refusal = is_index ? (is_ordinary ? JSObject_defineOwnIndexedPropertyOrdinary : JSObject_defineOwnIndexedProperty)(ctx, p, index, &d)
                                       : (is_ordinary ? JSObject_defineOwnPropertyOrdinary : JSObject_defineOwnProperty)(ctx, p, prop, &d);
    return js_refuse(ctx, refusal, this_obj, prop, flags, true);
}

/// Lists of the library and of the host are static tables of a class that their object alone has, as in JavaScriptCore (Lookup.h, reifyStaticProperty): nothing is made before somebody asks for a name.
/// When the target is ordinary, extensible, and has no own or reified slots yet, a leading non-alias prefix is attached lazily; aliases and restricted or populated targets are defined in order.
enum { JS_DEF_LATE_BYTECODE = 200 };
#ifndef JS_DEF_LATE
#define JS_DEF_LATE 12
#endif
static JSValue js_own_of_c(JSContext *ctx, JSValue owned)
{
    if (js_is_exception(owned))
        return ValueEmpty;
    JS_FreeValue(ctx, owned);
    return owned;
}
JSValue js_library_function(JSContext *ctx, JSAtom name, const JSCFunctionListEntry *e);
static JSValue js_accessor_function(JSContext *ctx, JSAtom name, const JSCFunctionListEntry *e, bool is_setter)
{
    JSCFunctionType function = is_setter ? e->u.getset.set : e->u.getset.get;
    bool has_magic = e->def_type == JS_DEF_CGETSET_MAGIC;
    if (!function.generic)
        return JS_UNDEFINED;
    JSValue made = JS_NewCFunction4(ctx, function.generic, JS_ATOM_empty_string, is_setter, is_setter ? (has_magic ? JS_CFUNC_setter_magic : JS_CFUNC_setter) : (has_magic ? JS_CFUNC_getter_magic : JS_CFUNC_getter),
                                    e->magic, ctx->function_proto, 0);
    if (!js_is_exception(made) && js_method_set_properties(ctx, made, name, is_setter ? JS_PROP_HAS_SET : JS_PROP_HAS_GET, JS_UNDEFINED)) {
        JS_FreeValue(ctx, made);
        return JS_EXCEPTION;
    }
    return made;
}
JSValue JSGlobalObject_valueOfStaticEntry(JSGlobalObject *caller, JSObject *o, JSAtom name, const JSCFunctionListEntry *e)
{
    JSContext *ctx = o->cell.type == GlobalObjectType ? (JSContext *)(void *)o : JSCell_structure(&o->cell)->realm;
    if (!ctx)
        ctx = caller;
    switch (e->def_type) {
    case JS_DEF_CFUNC: {
        JSValue script = js_library_function(ctx, name, e);
        if (script != ValueEmpty || JS_HasException(ctx))
            return script == ValueEmpty ? script : js_own_of_c(ctx, script);
    }
    __attribute__((fallthrough));
    case JS_DEF_PROP_STRING:
    case JS_DEF_OBJECT:
        return js_own_of_c(ctx, JS_InstantiateFunctionListItem2(ctx, o, name, (void *)e));
    case JS_DEF_CGETSET:
    case JS_DEF_CGETSET_MAGIC: {
        JSValue getter = js_accessor_function(ctx, name, e, false);
        if (js_is_exception(getter))
            return ValueEmpty;
        JSValue setter = js_accessor_function(ctx, name, e, true);
        if (js_is_exception(setter)) {
            JS_FreeValue(ctx, getter);
            return ValueEmpty;
        }
        GetterSetter *pair = GetterSetter_create(ctx->rt, ctx, getter, setter);
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        return JSValue_fromCell(pair);
    }
    case JS_DEF_ALIAS: {
        JSValueConst from = e->u.alias.base < 0 ? JSValue_fromCell(o) : e->u.alias.base ? ctx->class_proto[JS_CLASS_ARRAY] : ctx->global_obj;
        JSAtom other = VM_atomForStaticName(ctx->rt, e->u.alias.name);
        if (other == JS_ATOM_NULL)
            return ValueEmpty;
        JSValue value = JS_GetProperty(ctx, from, other);
        JS_FreeAtom(ctx, other);
        return js_own_of_c(ctx, value);
    }
    case JS_DEF_PROP_INT32: return js_int32(e->u.i32);
    case JS_DEF_PROP_INT64: return js_own_of_c(ctx, js_int64(e->u.i64));
    case JS_DEF_PROP_DOUBLE: return js_float64(e->u.f64);
    case JS_DEF_PROP_UNDEFINED: return JS_UNDEFINED;
    case JS_DEF_PROP_SYMBOL: return js_own_of_c(ctx, JS_AtomToValue(ctx, e->u.i32));
    case JS_DEF_PROP_BOOL: return js_bool(e->u.i32);
    case JS_DEF_LATE: return js_own_of_c(ctx, ((JSValue (*)(JSContext *, JSValueConst, JSAtom))(void *)(uintptr_t)e->u.u64)(ctx, JSValue_fromCell(o), name));
    case JS_DEF_LATE_BYTECODE: return js_own_of_c(ctx, js_bytecode_autoinit(ctx, o, name, (void *)(uintptr_t)e->magic));
    }
    abort();
}
typedef struct JSLateCell {
    CustomGetterSetter base;
    uint64_t opaque;
    uint8_t def_type;
} JSLateCell;
static JSValue js_late_slot_get(JSGlobalObject *ctx, JSValue base, JSAtom name);
static bool js_late_slot_put(JSGlobalObject *ctx, JSValue base, JSValue value, JSAtom name);
static JSValue js_late_slot_materialize(JSGlobalObject *caller, JSObject *o, JSAtom name, const JSLateCell *late)
{
    JSContext *ctx = o->cell.type == GlobalObjectType ? (JSContext *)(void *)o : JSCell_structure(&o->cell)->realm;
    if (!ctx)
        ctx = caller;
    JSValue marker = JSValue_fromCell(&late->base.cell);
    uint8_t def_type = late->def_type;
    uint64_t opaque = late->opaque;
    JSValue made = def_type == JS_DEF_LATE
        ? ((JSValue (*)(JSContext *, JSValueConst, JSAtom))(void *)(uintptr_t)opaque)(ctx, JSValue_fromCell(o), name)
        : js_bytecode_autoinit(ctx, o, name, (void *)(uintptr_t)opaque);
    JSValue value = js_own_of_c(ctx, made);
    if (value == ValueEmpty)
        return JS_EXCEPTION;
    uint32_t current = 0;
    JSValue now = JSObject_getDirect(ctx->rt, o, name, &current);
    if (now == marker)
        JSObject_putDirect(ctx->rt, o, name, value, current & ~(uint32_t)CustomValue, NULL);
    return value;
}
static JSValue js_late_slot_get(JSGlobalObject *ctx, JSValue base, JSAtom name)
{
    JSObject *o = js_cell_object(base);
    uint32_t attributes = 0;
    JSValue raw = JSObject_getDirect(ctx->rt, o, name, &attributes);
    if (raw == ValueEmpty || !(attributes & CustomValue))
        return raw == ValueEmpty ? ValueUndefined : raw;
    return js_late_slot_materialize(ctx, o, name, (const JSLateCell *)JSValue_asCell(raw));
}
static bool js_late_slot_put(JSGlobalObject *ctx, JSValue base, JSValue value, JSAtom name)
{
    JSObject *o = js_cell_object(base);
    uint32_t attributes = 0;
    JSValue raw = JSObject_getDirect(ctx->rt, o, name, &attributes);
    if (raw == ValueEmpty)
        return true;
    JSObject_putDirect(ctx->rt, o, name, value, attributes & ~(uint32_t)CustomValue, NULL);
    return true;
}
__attribute__((weak)) bool JSObject_makeLateProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name)
{
    uint32_t attributes = 0;
    JSValue raw = JSObject_getDirect(ctx->rt, o, name, &attributes);
    if (raw == ValueEmpty || !(attributes & CustomValue) || !JSValue_isCell(raw) || !JSCell_isCustomGetterSetter(JSValue_asCell(raw)))
        return true;
    const CustomGetterSetter *cgs = (const CustomGetterSetter *)JSValue_asCell(raw);
    if (cgs->getter != js_late_slot_get)
        return true;
    return !js_is_exception(js_late_slot_materialize(ctx, o, name, (const JSLateCell *)cgs));
}
static JSLateCell *js_late_cell_create(VM *vm, uint8_t def_type, uint64_t opaque)
{
    VMStructures *structures = VM_structures(vm);
    if (!structures->customGetterSetterStructure)
        structures->customGetterSetterStructure = Structure_create(vm, NULL, ValueNull, CustomGetterSetter_typeInfo, &CustomGetterSetter_info, 0, 0);
    JSLateCell *cell = Heap_allocate(vm, sizeof *cell, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    cell->base.getter = js_late_slot_get;
    cell->base.setter = js_late_slot_put;
    cell->opaque = opaque;
    cell->def_type = def_type;
    JSCell_initialize(&cell->base.cell, structures->customGetterSetterStructure);
    return JSCell_finishCreation(vm, cell);
}
static bool js_allows_late_slot(const JSObject *p, JSAtom name)
{
    const PropertyMethods *methods = JSObject_propertyMethods(p);
    if (!methods)
        return true;
    return methods == &JSFunction_propertyMethods && name != JS_ATOM_length && name != JS_ATOM_name && name != JS_ATOM_prototype;
}
static int js_define_static_entry(JSContext *ctx, JSValueConst obj, JSObject *p, JSAtom name, const JSCFunctionListEntry *e)
{
    JSContext *owner_realm = p->cell.type == GlobalObjectType ? (JSContext *)(void *)p : JSCell_structure(&p->cell)->realm;
    if ((e->def_type == JS_DEF_LATE || e->def_type == JS_DEF_LATE_BYTECODE) && js_allows_late_slot(p, name) && owner_realm == ctx) {
        uint32_t index;
        if (!js_is_index(ctx, name, &index)) {
            Structure *s = JSCell_structure(&p->cell);
            uint32_t existing = 0;
            bool has = Structure_get(ctx->rt, s, name, &existing) != invalidOffset
                || (Structure_hasNonReifiedStaticProperties(s) && Structure_findPropertyHashEntry(s, name, &existing));
            if (!has) {
                if (!Structure_isStructureExtensible(s))
                    return 0;
                JSLateCell *late = js_late_cell_create(ctx->rt, e->def_type, e->def_type == JS_DEF_LATE ? e->u.u64 : (uint64_t)(uintptr_t)e->magic);
                JSObject_putDirect(ctx->rt, p, name, JSValue_fromCell(late), attributesOfStaticEntry(e, name) | CustomValue, NULL);
                return 0;
            }
            uint32_t wanted = attributesOfStaticEntry(e, name);
            if (!(existing & DontDelete)) {
                JSLateCell *late = js_late_cell_create(ctx->rt, e->def_type, e->def_type == JS_DEF_LATE ? e->u.u64 : (uint64_t)(uintptr_t)e->magic);
                JSObject_putDirect(ctx->rt, p, name, JSValue_fromCell(late), wanted | CustomValue, NULL);
                return 0;
            }
            if (!(wanted & DontDelete) || ((existing ^ wanted) & DontEnum) || (existing & (Accessor | CustomAccessor)) || (existing & ReadOnly))
                return 0;
            JSLateCell *late = js_late_cell_create(ctx->rt, e->def_type, e->def_type == JS_DEF_LATE ? e->u.u64 : (uint64_t)(uintptr_t)e->magic);
            JSObject_putDirect(ctx->rt, p, name, JSValue_fromCell(late), wanted | CustomValue, NULL);
            return 0;
        }
    }
    JSValue value = JSGlobalObject_valueOfStaticEntry(ctx, p, name, e);
    if (value == ValueEmpty)
        return -1;
    int def_flags = js_flags_of(attributesOfStaticEntry(e, name)) & JS_PROP_C_W_E;
    if (e->def_type == JS_DEF_CGETSET || e->def_type == JS_DEF_CGETSET_MAGIC) {
        const GetterSetter *pair = (const GetterSetter *)JSValue_asCell(value);
        return JS_DefineProperty(ctx, obj, name, JS_UNDEFINED, GetterSetter_getterOrUndefined(pair), GetterSetter_setterOrUndefined(pair),
                                 def_flags | JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE) < 0 ? -1 : 0;
    }
    return JS_DefineProperty(ctx, obj, name, value, JS_UNDEFINED, JS_UNDEFINED,
                             def_flags | JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE) < 0 ? -1 : 0;
}
static bool js_is_lazy_def_type(uint8_t def_type)
{
    return def_type == JS_DEF_CFUNC || def_type == JS_DEF_PROP_STRING || def_type == JS_DEF_OBJECT || def_type == JS_DEF_LATE || def_type == JS_DEF_LATE_BYTECODE;
}
int JS_SetPropertyFunctionList(JSContext *ctx, JSValueConst obj, const JSCFunctionListEntry *tab, int len)
{
    if (!js_is_object(obj)) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    if (len <= 0)
        return 0;
    VM *vm = ctx->rt;
    JSObject *p = js_cell_object(obj);
    Structure *s = JSCell_structure(&p->cell);
    int lazy_end = 0;
    while (lazy_end < len && js_is_lazy_def_type(tab[lazy_end].def_type))
        lazy_end++;
    bool can_attach = lazy_end > 0 && lazy_end < UINT16_MAX && Structure_isStructureExtensible(s) && !JSObject_propertyMethods(p)
        && Structure_maxOffset(s) == invalidOffset && !Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified);
    if (can_attach) {
        bool has_static = Structure_hasNonReifiedStaticProperties(s);
        uint32_t cap = 4;
        while (cap < (uint32_t)lazy_end * 2)
            cap *= 2;
        JSAtom stack_seen[128];
        JSAtom *seen = cap <= countof(stack_seen) ? stack_seen : js_malloc(ctx, cap * sizeof *seen);
        if (!seen)
            return -1;
        memset(seen, 0, cap * sizeof *seen);
        uint32_t mask = cap - 1;
        int fail = 0;
        for (int i = 0; i < lazy_end; i++) {
            uint32_t index;
            JSAtom name = VM_atomForStaticName(vm, tab[i].name);
            if (name == JS_ATOM_NULL) {
                fail = -1;
                break;
            }
            bool blocked = js_is_index(ctx, name, &index) || (has_static && Structure_findPropertyHashEntry(s, name, NULL));
            if (!blocked) {
                uint32_t at = JSAtom_hash(name);
                while (seen[at & mask] && seen[at & mask] != name)
                    at++;
                if (seen[at & mask] == name)
                    blocked = true;
                else
                    seen[at & mask] = name;
            }
            if (blocked) {
                JS_FreeAtom(ctx, name);
                can_attach = false;
                break;
            }
        }
        for (uint32_t j = 0; j < cap; j++) {
            if (seen[j])
                JS_FreeAtom(ctx, seen[j]);
        }
        if (seen != stack_seen)
            js_free(ctx, seen);
        if (fail < 0)
            return -1;
    }
    int start = 0;
    if (can_attach) {
        TypeInfo type = Structure_typeInfo(s);
        type.flags |= HasStaticPropertyTable;
        DeferredWatchpointFire deferred;
        DeferredWatchpointFire_init(&deferred);
        JSObject_setStructure(vm, p, Structure_withClass(vm, s, type, ClassInfo_withStaticTable(vm, s->classInfo, tab, (uint32_t)lazy_end), &deferred));
        JSObject_didChangeChain(vm, p);
        Structure_fireDeferred(vm, s, &deferred);
        start = lazy_end;
    }
    for (int i = start; i < len; i++) {
        JSAtom name = VM_atomForStaticName(vm, tab[i].name);
        if (name == JS_ATOM_NULL)
            return -1;
        int ret = js_define_static_entry(ctx, obj, p, name, &tab[i]);
        JS_FreeAtom(ctx, name);
        if (ret < 0)
            return -1;
    }
    return 0;
}

/// JS_AUTOINIT_ID_PROTOTYPE is JSFunction_reifyLazyProperty() here (the scopes), the namespaces of modules answer by their class (the modules), JS_AUTOINIT_ID_HOST wants a lazy property (4.K).
static int JS_DefineAutoInitProperty(JSContext *ctx, JSValueConst this_obj, JSAtom prop, JSAutoInitIDEnum id, void *opaque, int flags)
{
    (void)prop;
    static const JSCFunctionListEntry late[] = {
#define LATE(name, id) { name, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE, JS_DEF_LATE_BYTECODE, id, { .i32 = 0 } }
        LATE("fromAsync", JS_BUILTIN_ARRAY_FROMASYNC), LATE("zip", JS_BUILTIN_ITERATOR_ZIP), LATE("zipKeyed", JS_BUILTIN_ITERATOR_ZIP_KEYED),
#undef LATE
    };
    if (!js_is_object(this_obj))
        return false;
    if (id == JS_AUTOINIT_ID_PROP)
        return JS_SetPropertyFunctionList(ctx, this_obj, opaque, 1) < 0 ? -1 : true;
    if (id != JS_AUTOINIT_ID_BYTECODE)
        core_door("JS_DefineAutoInitProperty: a namespace in one (the modules); for a property of the host there is js_define_late()");
    for (size_t i = 0; i < countof(late); i++) {
        if (late[i].magic == (int)(uintptr_t)opaque) {
            RELEASE_ASSERT((flags & JS_PROP_C_W_E) == late[i].prop_flags);
            return JS_SetPropertyFunctionList(ctx, this_obj, &late[i], 1) < 0 ? -1 : true;
        }
    }
    abort();
}

static JSValue js_custom_getter_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data)
{
    (void)argc, (void)argv, (void)magic;
    const CustomGetterSetter *pair = (const CustomGetterSetter *)JSValue_asCell(func_data[0]);
    JSAtom prop = JS_ValueToAtom(ctx, func_data[1]);
    if (prop == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue answer = pair->getter(ctx, this_val, prop);
    JS_FreeAtom(ctx, prop);
    return js_dup(answer);
}
static JSValue js_custom_setter_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *func_data)
{
    (void)magic;
    const CustomGetterSetter *pair = (const CustomGetterSetter *)JSValue_asCell(func_data[0]);
    JSAtom prop = JS_ValueToAtom(ctx, func_data[1]);
    if (prop == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue val = argc > 0 ? argv[0] : JS_UNDEFINED;
    bool ok = pair->setter(ctx, this_val, val, prop);
    JS_FreeAtom(ctx, prop);
    if (!ok && !JS_HasException(ctx))
        JS_ThrowTypeError(ctx, "Attempted to assign to readonly property.");
    return !ok || JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
}
static int JS_GetOwnPropertyInternal2(JSContext *ctx, JSPropertyDescriptor *desc, JSObject *p, JSAtom prop, int *pflags)
{
    PropertySlot slot;
    uint32_t index;
    uint32_t attributes;
    if (!desc && js_knows_attributes(ctx, p, prop, &attributes)) {
        if (pflags)
            *pflags = js_flags_of(attributes);
        return true;
    }
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    bool found = js_is_index(ctx, prop, &index) ? JSObject_getOwnPropertySlotByIndex(ctx, p, index, &slot) : JSObject_getOwnPropertySlot(ctx, p, prop, &slot);
    if (JS_HasException(ctx))
        return -1;
    if (!found)
        return false;
    if (pflags)
        *pflags = js_flags_of(slot.attributes);
    if (!desc)
        return true;
    *desc = (JSPropertyDescriptor){ js_flags_of(slot.attributes), JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    if (slot.attributes & Accessor) {
        const GetterSetter *pair = (GetterSetter *)JSValue_asCell(slot.value);
        desc->getter = js_dup(GetterSetter_getterOrUndefined(pair));
        desc->setter = js_dup(GetterSetter_setterOrUndefined(pair));
        return true;
    }
    if (slot.attributes & CustomAccessor) {
        const CustomGetterSetter *pair = (const CustomGetterSetter *)JSValue_asCell(slot.value);
        JSValue key = JS_AtomToValue(ctx, prop);
        if (js_is_exception(key))
            return -1;
        JSValueConst data[2] = { slot.value, key };
        if (pair->getter) {
            desc->getter = JS_NewCFunctionData(ctx, js_custom_getter_call, 0, 0, 2, data);
            if (js_is_exception(desc->getter) || js_method_set_properties(ctx, desc->getter, prop, JS_PROP_HAS_GET, JS_UNDEFINED)) {
                JS_FreeValue(ctx, desc->getter);
                desc->getter = JS_UNDEFINED;
                JS_FreeValue(ctx, key);
                return -1;
            }
        }
        if (pair->setter) {
            desc->setter = JS_NewCFunctionData(ctx, js_custom_setter_call, 1, 0, 2, data);
            if (js_is_exception(desc->setter) || js_method_set_properties(ctx, desc->setter, prop, JS_PROP_HAS_SET, JS_UNDEFINED)) {
                JS_FreeValue(ctx, desc->getter);
                JS_FreeValue(ctx, desc->setter);
                desc->getter = JS_UNDEFINED;
                desc->setter = JS_UNDEFINED;
                JS_FreeValue(ctx, key);
                return -1;
            }
        }
        JS_FreeValue(ctx, key);
        uint32_t current = 0;
        if (!JSObject_propertyMethods(p) && JSObject_getDirect(ctx->rt, p, prop, &current) == slot.value && (current & CustomAccessor)) {
            GetterSetter *cached = GetterSetter_create(ctx->rt, ctx, desc->getter, desc->setter);
            JSObject_putDirect(ctx->rt, p, prop, JSValue_fromCell(cached), (current & ~(uint32_t)CustomAccessor) | Accessor, NULL);
        }
        return true;
    }
    desc->value = js_dup(PropertySlot_getValue(ctx, &slot, prop, JSValue_fromCell(p)));
    return js_is_exception(desc->value) ? -1 : true;
}

typedef struct JSNameList { JSContext *ctx; JSPropertyEnum *data; uint32_t count, size, unknown, symbols; int flags; bool failed; } JSNameList;
static void js_add_name(JSNameList *list, JSAtom name, uint32_t attributes)
{
    JSAtomKindEnum kind = JS_AtomGetKind(list->ctx, name);
    bool is_known = attributes != OwnPropertyNames_attributesUnknown, is_enumerable = is_known && !(attributes & DontEnum);
    if (list->failed || !(list->flags >> kind & 1) || (is_known && list->flags & JS_GPN_ENUM_ONLY && !is_enumerable))
        return;
    if (list->count == list->size) {
        uint32_t size = list->size ? list->size * 2 : 8;
        JSPropertyEnum *data = js_realloc(list->ctx, list->data, size * sizeof *data);
        if (!data) {
            list->failed = true;
            return;
        }
        list->data = data;
        list->size = size;
    }
    list->symbols += is_known && kind != JS_ATOM_KIND_STRING;
    list->unknown += !is_known;
    list->data[list->count++] = (JSPropertyEnum){ .is_enumerable = is_enumerable, .atom = JS_DupAtom(list->ctx, name) };
}
static void js_add_index(void *opaque, uint32_t index, uint32_t attributes)
{
    JSNameList *list = opaque;
    if (list->failed || !(list->flags & JS_GPN_STRING_MASK))
        return;
    JSAtom name = JS_NewAtomUInt32(list->ctx, index);
    if (name == JS_ATOM_NULL) {
        list->failed = true;
        return;
    }
    js_add_name(list, name, attributes);
    JS_FreeAtom(list->ctx, name);
}
static void js_add_own_name(void *opaque, JSAtom name, uint32_t attributes) { js_add_name(opaque, name, attributes); }

/// Numbers, texts, symbols. Names that a trap gave stay in its order behind the object's own ones; each is asked for whether it is enumerable, if somebody wants to know.
static int JS_GetOwnPropertyNamesInternal(JSContext *ctx, JSPropertyEnum **ptab, uint32_t *plen, JSObject *p, int flags)
{
    JSNameList list = { .ctx = ctx, .flags = flags };
    const OwnPropertyNames to = { js_add_index, js_add_own_name, &list };
    *ptab = NULL;
    *plen = 0;
    if (!JSObject_getOwnPropertyNames(ctx, p, &to) || list.failed || (!list.data && !(list.data = js_malloc(ctx, sizeof *list.data)))) {
        js_free_prop_enum(ctx, list.data, list.count);
        return -1;
    }
    uint32_t known = list.count - list.unknown;
    if (flags & (JS_GPN_SET_ENUM | JS_GPN_ENUM_ONLY) && list.unknown) {
        uint32_t kept = known;
        for (uint32_t i = kept; i < list.count; i++) {
            int found_flags = 0, found = JS_GetOwnPropertyInternal2(ctx, NULL, p, list.data[i].atom, &found_flags);
            if (found < 0) {
                memmove(&list.data[kept], &list.data[i], (list.count - i) * sizeof *list.data);
                js_free_prop_enum(ctx, list.data, kept + list.count - i);
                return -1;
            }
            list.data[i].is_enumerable = found && found_flags & JS_PROP_ENUMERABLE;
            if (flags & JS_GPN_ENUM_ONLY && !list.data[i].is_enumerable)
                JS_FreeAtom(ctx, list.data[i].atom);
            else
                list.data[kept++] = list.data[i];
        }
        list.count = kept;
    }
    if (list.symbols && list.symbols < known) {
        JSPropertyEnum *symbols = js_malloc(ctx, list.symbols * sizeof *symbols);
        if (!symbols) {
            js_free_prop_enum(ctx, list.data, list.count);
            return -1;
        }
        uint32_t strings = 0, sym_count = 0;
        for (uint32_t i = 0; i < known; i++) {
            if (JS_AtomGetKind(ctx, list.data[i].atom) == JS_ATOM_KIND_STRING)
                list.data[strings++] = list.data[i];
            else
                symbols[sym_count++] = list.data[i];
        }
        memcpy(&list.data[strings], symbols, sym_count * sizeof *symbols);
        js_free(ctx, symbols);
    }
    *ptab = list.data;
    *plen = list.count;
    return 0;
}

int JS_PreventExtensions(JSContext *ctx, JSValueConst obj)
{
    if (!js_is_object(obj))
        return false;
    bool done = JSObject_preventExtensions(ctx, js_cell_object(obj));
    return JS_HasException(ctx) ? -1 : done;
}

/// A layout is a cell; a count on it is a protection.
static JSShape *js_dup_shape(JSShape *sh)
{
    Heap_protectCell(HeapCell_vm(sh), (JSCell *)(void *)sh);
    return sh;
}
/// The empty layout of an ordinary object with room for `prop_size` properties inside of it, as JSFinalObject::createStructure. The realm holds the ones it keeps, the caller has a count.
static JSShape *js_new_shape_nohash(JSContext *ctx, JSObject *proto, int hash_size, int prop_size)
{
    (void)hash_size;
    uint32_t inside = prop_size < 0 ? 0 : (uint32_t)prop_size;
    Structure *s = Structure_create(ctx->rt, ctx, proto ? JSValue_fromCell(proto) : ValueNull, JSFinalObject_typeInfo, &JSFinalObject_info, 0, inside < maxInlineCapacity ? inside : maxInlineCapacity);
    return js_dup_shape((JSShape *)(void *)s);
}

int JS_HasProperty(JSContext *ctx, JSValueConst obj, JSAtom prop)
{
    PropertySlot slot;
    uint32_t index;
    if (!js_is_object(obj))
        return false;
    JSObject *p = js_cell_object(obj);
    if (js_is_index(ctx, prop, &index)) {
        PropertySlot_init(&slot);
        slot.internalMethodType = InternalMethodType_HasProperty;
        bool found = JSObject_getPropertySlotByIndex(ctx, p, index, &slot);
        return JS_HasException(ctx) ? -1 : found;
    }
    for (JSObject *at = p; at;) {
        const Structure *s = JSCell_structure(&at->cell);
        if (Structure_typeInfo(s).flags & OverridesGetOwnPropertySlot) {
            PropertySlot_init(&slot);
            slot.internalMethodType = InternalMethodType_HasProperty;
            slot.thisValue = obj;
            bool found = JSObject_getOwnPropertySlot(ctx, at, prop, &slot);
            if (JS_HasException(ctx))
                return -1;
            if (found)
                return true;
            if (slot.isTaintedByOpaqueObject)
                return false;
            s = JSCell_structure(&at->cell);
        } else {
            uint32_t attributes;
            if (js_knows_attributes(ctx, at, prop, &attributes))
                return true;
        }
        if (at->cell.type >= FirstTypedArrayType && at->cell.type <= LastTypedArrayTypeExcludingDataView && JSAtom_isCanonicalNumericIndexString(ctx->rt, prop))
            return false;
        if (Structure_typeInfo(s).flags & OverridesGetPrototype)
            return false;
        JSValue proto = Structure_storedPrototype(s, at);
        at = js_is_object(proto) ? js_cell_object(proto) : NULL;
    }
    return false;
}

static int JS_SetPrototypeInternal(JSContext *ctx, JSValueConst obj, JSValueConst proto_val, bool throw_flag)
{
    if (throw_flag && JSValue_isUndefinedOrNull(obj)) {
        JS_ThrowTypeError(ctx, "Cannot set prototype of undefined or null");
        return -1;
    }
    if ((!throw_flag && !js_is_object(obj)) || (!js_is_object(proto_val) && proto_val != ValueNull)) {
        JS_ThrowTypeError(ctx, "Prototype value can only be an object or null");
        return -1;
    }
    if (!js_is_object(obj))
        return true;
    JSObject *p = js_cell_object(obj);
    if (JSObject_setPrototype(ctx, p, proto_val))
        return true;
    if (JS_HasException(ctx))
        return -1;
    if (!throw_flag)
        return false;
    Structure *s = JSCell_structure(&p->cell);
    JS_ThrowTypeError(ctx, p->cell.type == ProxyObjectType ? "proxy: bad prototype" : Structure_typeInfo(s).flags & IsImmutablePrototypeExoticObject ? "Cannot set prototype of immutable prototype object"
        : !Structure_isStructureExtensible(s) ? "Attempted to assign to readonly property." : "circular prototype chain");
    return -1;
}

JSValue JS_GetPrototype(JSContext *ctx, JSValueConst obj) { return js_dup(js_is_object(obj) ? JSObject_getPrototype(ctx, js_cell_object(obj)) : JS_GetPrototypePrimitive(ctx, obj)); }

int JS_IsExtensible(JSContext *ctx, JSValueConst obj)
{
    if (!js_is_object(obj))
        return false;
    bool answer = JSObject_isExtensible(ctx, js_cell_object(obj));
    return JS_HasException(ctx) ? -1 : answer;
}

/// Who can be called, and with `new`: getCallData() and getConstructData() of the frames.
bool JS_IsFunction(JSContext *ctx, JSValueConst val) { return (void)ctx, js_is_object(val) && getCallData(val).type != CallData_None; }
bool JS_IsConstructor(JSContext *ctx, JSValueConst val) { return (void)ctx, js_is_object(val) && js_has_flag(js_cell_object(val), JSObjectFlag_constructor); }
bool JS_SetConstructorBit(JSContext *ctx, JSValueConst func_obj, bool val)
{
    (void)ctx;
    if (!js_is_object(func_obj))
        return false;
    js_set_flag(js_cell_object(func_obj), JSObjectFlag_constructor, val);
    return true;
}
static bool JS_IsCFunction(JSContext *ctx, JSValueConst val, JSCFunction *func, int magic)
{
    (void)ctx;
    if (!js_is_object(val) || js_cell_object(val)->cell.type != JSFunctionType)
        return false;
    const JSCell *executable = JSFunction_executable((JSFunction *)(void *)js_cell_object(val));
    if (executable->type != NativeExecutableType)
        return false;
    const NativeExecutable *e = (const NativeExecutable *)(const void *)executable;
    return e->target.any == (void *)func && e->magic == magic;
}

static int JS_OrdinaryIsInstanceOf(JSContext *ctx, JSValueConst val, JSValueConst obj)
{
    if (!JS_IsFunction(ctx, obj))
        return false;
    if (JSCell_classInfo(JSValue_asCell(obj)) == &JSBoundFunction_info) {
        if (js_check_stack_overflow(ctx->rt, 0)) {
            JS_ThrowStackOverflow(ctx);
            return -1;
        }
        return JS_IsInstanceOf(ctx, val, JSValue_fromCell(((JSBoundFunction *)(void *)JSValue_asCell(obj))->targetFunction));
    }
    if (!js_is_object(val))
        return false;
    JSValue prototype = JS_GetProperty(ctx, obj, JS_ATOM_prototype);
    if (js_is_exception(prototype))
        return -1;
    int answer = false;
    if (!js_is_object(prototype)) {
        JS_ThrowTypeError(ctx, "operand 'prototype' property is not an object");
        answer = -1;
    }
    for (JSValue at = val; !answer;) {
        bool asked_a_trap = Structure_typeInfo(JSCell_structure(JSValue_asCell(at))).flags & OverridesGetPrototype;
        at = JSObject_getPrototype(ctx, js_cell_object(at));
        if (at == ValueException || (asked_a_trap && js_poll_interrupts(ctx)))
            answer = -1;
        else if (!js_is_object(at))
            break;
        else
            answer = at == prototype;
    }
    JS_FreeValue(ctx, prototype);
    return answer;
}
int JS_IsInstanceOf(JSContext *ctx, JSValueConst val, JSValueConst obj)
{
    if (!js_is_object(obj)) {
        JS_ThrowTypeError(ctx, "Right hand side of instanceof is not an object");
        return -1;
    }
    JSValue method = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_hasInstance);
    if (js_is_exception(method))
        return -1;
    if (JS_IsCFunction(ctx, method, js_function_hasInstance, 0) && JSCell_structure(JSValue_asCell(method))->realm == ctx) {
        JS_FreeValue(ctx, method);
        return JS_OrdinaryIsInstanceOf(ctx, val, obj);
    }
    if (!JSValue_isUndefinedOrNull(method)) {
        if (!JS_IsFunction(ctx, method)) {
            JS_FreeValue(ctx, method);
            js_throw_invalid_right_side(ctx, obj, "instanceof", "[Symbol.hasInstance] is not a function, undefined, or null.");
            return -1;
        }
        return JS_ToBoolFree(ctx, JS_CallFree(ctx, method, obj, 1, &val));
    }
    JS_FreeValue(ctx, method);
    if (!JS_IsFunction(ctx, obj)) {
        js_throw_invalid_right_side(ctx, obj, "instanceof", "is not a function.");
        return -1;
    }
    return JS_OrdinaryIsInstanceOf(ctx, val, obj);
}

/// An error that no `catch` sees: a mark in the ErrorInstance (asked of the library).
bool JS_IsUncatchableError(JSValueConst val) { return js_is_object(val) && js_cell_object(val)->cell.type == ErrorInstanceType && js_has_flag(js_cell_object(val), JSObjectFlag_uncatchableError); }
static void js_set_uncatchable_error(JSValueConst val, bool flag)
{
    if (js_is_object(val) && js_cell_object(val)->cell.type == ErrorInstanceType)
        js_set_flag(js_cell_object(val), JSObjectFlag_uncatchableError, flag);
}
void JS_ResetUncatchableError(JSContext *ctx)
{
    if (JS_HasException(ctx))
        js_set_uncatchable_error(js_exception_get(ctx->rt), false);
}

/// Object.seal and Object.freeze. An ordinary object changes at once (JSObject::seal, freeze), every other one name by name, as a script can see it.
static JSValue js_object_seal(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int freeze_flag)
{
    (void)this_val, (void)argc;
    JSValueConst obj = argv[0];
    const char *verb = freeze_flag ? "freeze" : "seal";
    if (!js_is_object(obj))
        return js_dup(obj);
    JSObject *p = js_cell_object(obj);
    uint8_t type = p->cell.type;
    if (js_is_module_ns(p))
        return JS_ThrowTypeError(ctx, "Cannot change module namespace object's binding to non-%s attribute", freeze_flag ? "writable" : "configurable");
    if ((type == FinalObjectType || type == ObjectType) && !JSObject_propertyMethods(p)) {
        (freeze_flag ? JSObject_freeze : JSObject_seal)(ctx, p);
        return JS_HasException(ctx) ? JS_EXCEPTION : js_dup(obj);
    }
    int done = JS_PreventExtensions(ctx, obj);
    if (done < 0)
        return JS_EXCEPTION;
    if (!done)
        return JS_ThrowTypeError(ctx, "Unable to prevent extension in Object.%s", verb);
    if (freeze_flag && type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView && js_view_may_change_length(p))
        return JS_ThrowTypeError(ctx, "Unable to prevent extension in Object.%s", verb);
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNamesInternal(ctx, &names, &count, p, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK))
        return JS_EXCEPTION;
    JSValue answer = js_dup(obj);
    for (uint32_t i = 0; i < count; i++) {
        if (freeze_flag < 2 && js_poll_round(ctx, i)) {
            JS_FreeValue(ctx, answer);
            answer = JS_EXCEPTION;
            break;
        }
        int flags = 0, asked = JS_PROP_THROW | JS_PROP_HAS_CONFIGURABLE;
        int found = freeze_flag ? JS_GetOwnPropertyInternal2(ctx, NULL, p, names[i].atom, &flags) : 0;
        if (found < 0) {
            JS_FreeValue(ctx, answer);
            answer = JS_EXCEPTION;
            break;
        }
        if (freeze_flag) {
            if (!found)
                continue;
            if (!(flags & JS_PROP_GETSET))
                asked |= JS_PROP_HAS_WRITABLE;
        }
        if (JS_DefineProperty(ctx, obj, names[i].atom, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, asked) < 0) {
            JS_FreeValue(ctx, answer);
            answer = JS_EXCEPTION;
            break;
        }
    }
    js_free_prop_enum(ctx, names, count);
    return answer;
}

/// The address behind an object of a class that was made at run time. A class of the library that JavaScriptCore has as a cell of its own kind has no such address: its functions read the cell (4.K).
static void **js_opaque_of(JSObject *p)
{
    const ClassInfo *info = JSObject_classInfoAlsoInSweep(&p->cell);
    if (!HostClass_of(info)) {
        fprintf(stderr, "the opaque of a %s: ", info->className);
        core_door("a class of the library that is a cell of its own kind");
    }
    return &((JSHostObject *)(void *)p)->opaque;
}
int JS_SetOpaque(JSValueConst obj, void *opaque)
{
    if (!js_is_object(obj) || JSCell_classID(JSValue_asCell(obj)) < JS_CLASS_INIT_COUNT)
        return -1;
    *js_opaque_of(js_cell_object(obj)) = opaque;
    return 0;
}
static void JS_SetOpaqueInternal(JSValueConst obj, void *opaque) { *js_opaque_of(js_cell_object(obj)) = opaque; }
void *JS_GetOpaque(JSValueConst obj, JSClassID class_id)
{
    if (!js_is_object(obj))
        return NULL;
    const ClassInfo *info = JSObject_classInfoAlsoInSweep(JSValue_asCell(obj));
    return info->classID == class_id && HostClass_of(info) ? ((JSHostObject *)(void *)js_cell_object(obj))->opaque : NULL;
}
void *JS_GetOpaque2(JSContext *ctx, JSValueConst obj, JSClassID class_id)
{
    void *p = JS_GetOpaque(obj, class_id);
    if (p)
        return p;
    if (!js_is_object(obj) && (class_id == JS_CLASS_WEAKMAP || class_id == JS_CLASS_WEAKSET || class_id == JS_CLASS_WEAK_REF || class_id == JS_CLASS_FINALIZATION_REGISTRY))
        JS_ThrowTypeErrorAtom(ctx, "Called %s function on non-object", js_class_name(ctx->rt, class_id));
    else if (!js_is_object(obj) && (class_id == JS_CLASS_MAP || class_id == JS_CLASS_SET))
        js_throw_not_an_object(ctx, obj, JS_ATOM_NULL);
    else
        JS_ThrowTypeErrorInvalidClass(ctx, class_id);
    return NULL;
}
void *JS_GetAnyOpaque(JSValueConst obj, JSClassID *class_id)
{
    if (!js_is_object(obj)) {
        *class_id = 0;
        return NULL;
    }
    const ClassInfo *info = JSObject_classInfoAlsoInSweep(JSValue_asCell(obj));
    *class_id = info->classID;
    return HostClass_of(info) ? ((JSHostObject *)(void *)js_cell_object(obj))->opaque : NULL;
}

int JS_SetPropertyValue(JSContext *ctx, JSValueConst this_obj, JSValue prop, JSValue val, int flags)
{
    if (js_key_of_nothing(ctx, this_obj, prop)) {
        JS_FreeValue(ctx, prop);
        JS_FreeValue(ctx, val);
        return -1;
    }
    JSAtom name = JS_ValueToAtom(ctx, prop);
    JS_FreeValue(ctx, prop);
    if (name == JS_ATOM_NULL) {
        JS_FreeValue(ctx, val);
        return -1;
    }
    int answer = JS_SetPropertyInternal(ctx, this_obj, name, val, flags);
    JS_FreeAtom(ctx, name);
    return answer;
}
static uint32_t js_string_obj_get_length(JSContext *ctx, JSValueConst obj)
{
    (void)ctx;
    JSValue text = ((JSInternalFieldObject *)(void *)js_cell_object(obj))->internalFields[JSWrapperObject_WrappedValue];
    return js_is_string(text) ? string_rope_get_len(text) : 0;
}
static bool js_is_es_module_atom(JSRuntime *rt, JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom))
        return false;
    JSAtom marker = VM_atomForStaticName(rt, "__esModule");
    JS_FreeAtomRT(rt, marker);
    return atom == marker;
}

/// Room for `n_alloc_props` names has no meaning here: those of a list lie in the static table, and the few that somebody asks for find room as in any object.
static JSValue JS_NewObjectProtoClassAlloc(JSContext *ctx, JSValueConst proto_val, JSClassID class_id, int n_alloc_props) { return (void)n_alloc_props, JS_NewObjectProtoClass(ctx, proto_val, class_id); }

/// Lists and objects out of values that go over, also when it fails.
static JSValue js_new_array_of_values(JSContext *ctx, int count, const JSValue *values)
{
    JSObject *list = JSArray_tryCreateWithValues(ctx, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | UndecidedShape), values, 1, (uint32_t)count);
    if (list)
        Heap_protectCell(ctx->rt, &list->cell);
    for (int i = 0; i < count; i++)
        JS_FreeValue(ctx, values[i]);
    return list ? JSValue_fromCell(list) : JS_ThrowOutOfMemory(ctx);
}
static JSValue js_new_array_around(JSContext *ctx, int count, int room, JSValue *elements)
{
    (void)room;
    JSValue list = js_new_array_of_values(ctx, count, elements);
    js_free(ctx, elements);
    return list;
}
static JSValue js_new_object_of_values(JSContext *ctx, JSShape *sh, const JSValue *values) { return JS_NewObjectFromShape(ctx, sh, JS_CLASS_OBJECT, (JSProperty *)(uintptr_t)values); }

/// JSObject::calculatedClassName, from what the stock bun says of some fifty objects; the file (LGPL) was not read.
static JSValue js_inquire(JSContext *ctx, JSObject *o, JSAtom name, bool is_own)
{
    for (JSObject *at = o; at;) {
        const Structure *s = JSCell_structure(&at->cell);
        const PropertyMethods *methods = Structure_typeInfo(s).flags & OverridesGetOwnPropertySlot ? JSObject_propertyMethods(at) : NULL;
        if (methods && methods->getOwnPropertySlot && !(methods == &JSFunction_propertyMethods && name != JS_ATOM_length && name != JS_ATOM_name && name != JS_ATOM_prototype)) {
            PropertySlot slot;
            PropertySlot_init(&slot);
            slot.internalMethodType = InternalMethodType_VMInquiry;
            slot.thisValue = JSValue_fromCell(o);
            bool found = JSObject_getOwnPropertySlot(ctx, at, name, &slot);
            if (JS_HasException(ctx))
                return ValueUndefined;
            if (found)
                return slot.propertyType == PropertySlot_Value ? slot.value : ValueUndefined;
            if (is_own || slot.isTaintedByOpaqueObject)
                return ValueUndefined;
            s = JSCell_structure(&at->cell);
        } else {
            uint32_t attributes = 0;
            JSValue direct = JSObject_getDirect(ctx->rt, at, name, &attributes);
            if (direct != ValueEmpty)
                return attributes & (Accessor | CustomAccessor | CustomValue) ? ValueUndefined : direct;
            if (Structure_hasNonReifiedStaticProperties(s)) {
                const JSCFunctionListEntry *entry = Structure_staticEntry(s, name);
                if (entry) {
                    if (entry->def_type == JS_DEF_LATE || entry->def_type == JS_DEF_LATE_BYTECODE || entry->def_type == JS_DEF_CGETSET || entry->def_type == JS_DEF_CGETSET_MAGIC)
                        return ValueUndefined;
                    PropertySlot slot;
                    PropertySlot_init(&slot);
                    slot.internalMethodType = InternalMethodType_VMInquiry;
                    bool found = JSObject_getOwnPropertySlotOrdinary(ctx, at, name, &slot);
                    return found && !JS_HasException(ctx) && slot.propertyType == PropertySlot_Value ? slot.value : ValueUndefined;
                }
            }
            if (is_own)
                return ValueUndefined;
        }
        if (Structure_typeInfo(s).flags & OverridesGetPrototype)
            return ValueUndefined;
        JSValue proto = Structure_storedPrototype(s, at);
        at = js_is_object(proto) ? js_cell_object(proto) : NULL;
    }
    return ValueUndefined;
}
static JSValue js_display_name(JSContext *ctx, JSObject *f)
{
    JSValue shown = js_inquire(ctx, f, VM_heldStaticName(ctx->rt, "displayName"), true);
    if (js_is_string(shown))
        return shown;
    const JSCell *executable = JSFunction_executable((JSFunction *)(void *)f);
    JSAtom name = executable->type == NativeExecutableType ? ((const NativeExecutable *)(const void *)executable)->name : ((const FunctionExecutable *)(const void *)executable)->unlinkedExecutable->ecmaName;
    return name == JS_ATOM_NULL ? ValueUndefined : js_own_of_c(ctx, JS_AtomToString(ctx, name));
}
static bool js_says_more_than_object(JSContext *ctx, JSValueConst text)
{
    JSString *object_name;
    if (!js_is_string(text) || !string_rope_get_len(text))
        return false;
    object_name = JSAtom_toJSString(ctx, JS_ATOM_Object);
    return !object_name || !JSCell_sameText(JSValue_asCell(text), &object_name->cell);
}
const char *JSObject_calculatedClassName(JSObject *o)
{
    const Structure *s = JSCell_structure(&o->cell);
    VM *vm = MarkedBlock_blockFor(s)->vm;
    JSContext *ctx = o->cell.type == GlobalObjectType ? (JSContext *)(void *)o : s->realm;
    if (o->cell.type == ProxyObjectType)
        return "ProxyObject";
    if (o->cell.type == GlobalObjectType)
        return "JSGlobalProxy";
    if (!ctx)
        return s->classInfo->className;
    JSValue constructor = js_inquire(ctx, o, JS_ATOM_constructor, false), text = ValueUndefined;
    if (js_is_object(constructor) && JSValue_asCell(constructor)->type == JSFunctionType)
        text = js_display_name(ctx, js_cell_object(constructor));
    if (!js_says_more_than_object(ctx, text))
        text = js_inquire(ctx, o, JS_ATOM_Symbol_toStringTag, false);
    if (!js_is_string(text) || !string_rope_get_len(text))
        return s->classInfo->className;
    size_t length;
    const char *letters = JS_ToCStringLen(ctx, &length, text);
    if (!letters)
        return s->classInfo->className;
    const char *held = VM_holdText(vm, letters, length);
    JS_FreeCString(ctx, letters);
    return held;
}
/// The element of a list that lies there as a value, counted. False for everything else, a hole among it: then the slow way is right.
static bool js_get_fast_array_element(JSContext *ctx, JSObject *p, uint32_t idx, JSValue *pval)
{
    uint8_t shape = JSObject_indexingShape(p);
    if (!JSObject_isJSArray(p) || !p->butterfly || (shape != Int32Shape && shape != DoubleShape && shape != ContiguousShape))
        return false;
    const IndexingHeader *header = Butterfly_indexingHeader(p->butterfly);
    if (idx >= header->publicLength || idx >= header->vectorLength)
        return false;
    JSValue value = Butterfly_valueOfSlot(shape, ((const JSValue *)(const void *)p->butterfly)[idx]);
    if (value == ValueEmpty)
        return false;
    *pval = js_dup(value);
    return true;
}
