/// Reads and writes with a base of any kind. From our own description (E4) and quickjs-ng; JSCJSValue.h and JSObject.* (LGPL) were not read.
#include "JSValueProperties.h"
#include "JSGlobalObjectWatch.h"
#include "PropertyMethods.h"
#include "JSString.h"
#include "StructureInternals.h"
#include "frame.h"
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

static bool isObject(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType; }
static bool isText(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == StringType; }
static VM *vmOf(const JSObject *o) { return MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm; }

/// Where a search begins whose base is no object. NULL: undefined or null.
static JSObject *synthesizePrototype(JSGlobalObject *ctx, JSValue base)
{
    if (JSValue_isCell(base))
        return JSGlobalObject_prototypeForPrimitive(ctx, JSValue_asCell(base)->type);
    if (JSValue_isNumber(base))
        return JSGlobalObject_prototypeForPrimitive(ctx, NumberObjectType);
    if (JSValue_isBoolean(base))
        return JSGlobalObject_prototypeForPrimitive(ctx, BooleanObjectType);
    return NULL;
}

/// The two kinds of properties that a text has itself: ValueEmpty if this is none of them.
static JSValue ownPropertyOfText(JSGlobalObject *ctx, JSString *s, JSAtom uid)
{
    uint32_t length = JSString_length(s);
    if (uid == JS_ATOM_length)
        return JSValue_fromInt32((int32_t)length);
    if (!JSAtom_isInt(uid) || (uid & ~JSAtom_tagInt) >= length)
        return ValueEmpty;
    return JSString_getIndex(ctx, s, uid & ~JSAtom_tagInt);
}

JSValue JSValue_get(JSGlobalObject *ctx, JSValue base, JSAtom uid, JSValue thisValue, PropertySlot *slot)
{
    PropertySlot own;
    if (!slot)
        slot = &own;
    PropertySlot_init(slot);
    JSObject *o;
    if (isObject(base))
        o = (JSObject *)JSValue_asCell(base);
    else {
        if (isText(base)) {
            JSValue value = ownPropertyOfText(ctx, (JSString *)JSValue_asCell(base), uid);
            if (value != ValueEmpty) {
                PropertySlot_disableCaching(slot);
                if (value == ValueException)
                    return value;
                slot->attributes = DontDelete | ReadOnly | (uid == JS_ATOM_length ? DontEnum : 0);
                slot->propertyType = PropertySlot_Value;
                return slot->value = value;
            }
        }
        o = synthesizePrototype(ctx, base);
        if (!o) {
            PropertySlot_disableCaching(slot);
            JSGlobalObject_throwNotAnObject(ctx, base, uid);
            return ValueException;
        }
    }
    slot->thisValue = thisValue;
    VM *vm = vmOf(o);
    bool found = JSAtom_isInt(uid) ? JSObject_getPropertySlotByIndex(ctx, o, uid & ~JSAtom_tagInt, slot) : JSObject_getPropertySlot(ctx, o, uid, slot);
    if (!found)
        return VM_fields(vm)->exception ? ValueException : ValueUndefined;
    return PropertySlot_getValue(ctx, slot, uid, thisValue);
}

bool JSValue_put(JSGlobalObject *ctx, JSValue base, JSAtom uid, JSValue value, JSValue thisValue, PutPropertySlot *slot)
{
    if (slot) {
        slot->type = PutPropertySlot_Uncachable;
        slot->base = NULL;
        slot->offset = invalidOffset;
        slot->customSetter = NULL;
    }
    PropertyRefusal refusal = PropertyRefusal_ReadOnly;
    JSObject *o = isObject(base) ? (JSObject *)JSValue_asCell(base) : synthesizePrototype(ctx, base);
    if (!o) {
        JSGlobalObject_throwNotAnObject(ctx, base, uid);
        return false;
    }
    if (!isText(base) || uid != JS_ATOM_length) {
        if (!JSAtom_isInt(uid))
            refusal = JSObject_put(ctx, o, uid, value, thisValue, slot);
        else
            refusal = JSObject_putByIndexWithReceiver(ctx, o, uid & ~JSAtom_tagInt, value, thisValue, slot && slot->isStrictMode);
    }
    if (refusal != PropertyRefusal_None && refusal != PropertyRefusal_Threw && slot && slot->isStrictMode)
        JSGlobalObject_throwPropertyRefusal(ctx, refusal, base, uid);
    return refusal == PropertyRefusal_None;
}

bool JSObject_mightBeSpecialProperty(VM *vm, uint8_t type, JSAtom name)
{
    (void)vm;
    if (type == ArrayType || type == DerivedArrayType)
        return name == JS_ATOM_length || JSAtom_isInt(name);
    if (type == JSFunctionType)
        return name == JS_ATOM_length || name == JS_ATOM_name || name == JS_ATOM_prototype;
    if (type == RegExpObjectType)
        return name == JS_ATOM_lastIndex;
    return true;
}
