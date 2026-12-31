/// Named property operations and structure transitions follow the Lokma object and inline cache designs.
/// The LGPL JSObject and PropertySlot sources were not read. JSObjectElements handles indexed properties.
#ifndef LOKMA_JS_OBJECT_PROPERTIES_H
#define LOKMA_JS_OBJECT_PROPERTIES_H
#include "PropertySlot.h"
#include "InternalFunction.h"

/// A descriptor. An accessor that is `undefined` is ValueUndefined.
enum { Descriptor_hasValue = 1, Descriptor_hasWritable = 2, Descriptor_hasEnumerable = 4, Descriptor_hasConfigurable = 8, Descriptor_hasGet = 16, Descriptor_hasSet = 32 };
typedef struct PropertyDescriptor { JSValue value, getter, setter; uint32_t attributes; uint8_t present; } PropertyDescriptor;
typedef struct DeletePropertySlot { PropertyOffset cachedOffset; enum { DeletePropertySlot_Nonconfigurable, DeletePropertySlot_ConfigurableMiss, DeletePropertySlot_DeleteHit } type; bool isCacheable; } DeletePropertySlot;
/// Why a write or a definition was refused. The caller throws, in strict code or always, with the text of its own.
typedef enum PropertyRefusal { PropertyRefusal_None, PropertyRefusal_ReadOnly, PropertyRefusal_NoSetter, PropertyRefusal_NotExtensible, PropertyRefusal_NotConfigurable, PropertyRefusal_Threw,
    /// What a definition would change of a property that is not configurable.
    PropertyRefusal_ChangeConfigurable, PropertyRefusal_ChangeEnumerable, PropertyRefusal_ChangeAccessMechanism, PropertyRefusal_ChangeWritable, PropertyRefusal_ChangeReadOnlyValue,
    PropertyRefusal_ChangeGetter, PropertyRefusal_ChangeSetter,
    /// The trap 'set' or 'defineProperty' of a proxy gave something falsy.
    PropertyRefusal_TrapReturnedFalse,
    /// An accessor that drops an assignment (GetterSetter_ignoresAssignment): nobody throws, and Reflect.set says false.
    PropertyRefusal_Ignored,
} PropertyRefusal;

JSValue JSObject_getDirect(VM *vm, JSObject *o, JSAtom name, uint32_t *attributes);
/// Writes or adds without a question about ReadOnly or extensibility; the property has these attributes afterwards. A static property of the name is hidden by it.
void JSObject_putDirect(VM *vm, JSObject *o, JSAtom name, JSValue value, uint32_t attributes, PutPropertySlot *slot);
/// Each question goes to the class first (PropertyMethods.h); the forms ...Ordinary are the answers of an ordinary object.
/// The object itself. May make a static property (allocates, may throw: `slot` is unset then, and an exception is there).
bool JSObject_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
bool JSObject_getOwnPropertySlotOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
/// The object and its prototypes. No getter runs, but a trap of a proxy may, by slot->internalMethodType.
bool JSObject_getPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
/// The answer of a slot: a getter runs here.
JSValue PropertySlot_getValue(JSGlobalObject *ctx, const PropertySlot *slot, JSAtom name, JSValue thisValue);
PropertyRefusal JSObject_put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot);
PropertyRefusal JSObject_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *descriptor);
PropertyRefusal JSObject_putOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot);
PropertyRefusal JSObject_defineOwnPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *descriptor);
/// ValidateAndApplyPropertyDescriptor in two halves: may it be, and what lies there afterwards. `own` is NULL for a property that is not there.
PropertyRefusal PropertyDescriptor_validate(const PropertyDescriptor *descriptor, const PropertySlot *own, bool isExtensible);
void PropertyDescriptor_apply(VM *vm, JSGlobalObject *ctx, const PropertyDescriptor *descriptor, const PropertySlot *own, JSValue *value, uint32_t *attributes);
bool JSObject_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot), JSObject_deletePropertyOrdinary(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot);
void JSObject_reifyAllStaticProperties(JSGlobalObject *ctx, JSObject *o);
/// Behind every change of an object that a lookup through a chain could see: see VM_invalidateStructureChainIntegrity() in JSObjectProperties.c. Whoever gives an object a structure past the functions here calls it too.
void JSObject_didChangeChain(VM *vm, const JSObject *o);
/// Of an ordinary object: own names in the order of birth, the static ones that nobody asked for yet in front. `functor` makes no cell and changes no object.
void JSObject_forEachOwnProperty(JSGlobalObject *ctx, JSObject *o, void (*functor)(void *opaque, JSAtom name, uint32_t attributes), void *opaque_);
/// All own names, numbers too, whatever the class. False: an exception.
struct OwnPropertyNames;
bool JSObject_getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const struct OwnPropertyNames *names), JSObject_getOwnPropertyNamesOrdinary(JSGlobalObject *ctx, JSObject *o, const struct OwnPropertyNames *names);
bool JSObject_preventExtensions(JSGlobalObject *ctx, JSObject *o), JSObject_isExtensible(JSGlobalObject *ctx, JSObject *o);
/// Objects without a class that answers by itself; others go through the definitions one by one.
void JSObject_preventExtensionsOrdinary(JSGlobalObject *ctx, JSObject *o), JSObject_seal(JSGlobalObject *ctx, JSObject *o), JSObject_freeze(JSGlobalObject *ctx, JSObject *o);
/// False: it would make a ring, or the object is not extensible.
bool JSObject_setPrototype(JSGlobalObject *ctx, JSObject *o, JSValue prototype), JSObject_setPrototypeOrdinary(JSGlobalObject *ctx, JSObject *o, JSValue prototype);
/// What an error calls the object: the name of its constructor, else Symbol.toStringTag, else the name of the class. Asks slots alone, so no script runs. In UTF-8, until the next call.
const char *JSObject_calculatedClassName(JSObject *o);
/// ValueException: a trap threw.
JSValue JSObject_getPrototype(JSGlobalObject *ctx, JSObject *o);

/// Asked of others.
/// GetterSetter.c: a pair for an accessor; the two are functions or ValueUndefined. For undefined the pair holds a function of the realm (InternalFunction.h), never NULL.
GetterSetter *GetterSetter_create(VM *vm, JSGlobalObject *ctx, JSValue getter, JSValue setter);
JSValue GetterSetter_callGetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue);
/// An accessor without a setter whose assignment is dropped without a word, in strict code too, as attributes of the host are. The bit of the pair that JavaScriptCore leaves free.
static inline bool GetterSetter_ignoresAssignment(const GetterSetter *pair) { return pair->cell.flags & TypeInfoPerCellBit; }
/// False: it threw. A setter that is not there does not come here.
bool GetterSetter_callSetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue, JSValue value);
/// The texts: two texts with the same letters, or two big numbers of the same value.
bool JSCell_sameText(const JSCell *a, const JSCell *b);
/// The native functions, the library: the value of a row that is a function, a text, a symbol, an object with rows of its own, or another name for a property; for an accessor a GetterSetter. ValueEmpty: it threw.
JSValue JSGlobalObject_valueOfStaticEntry(JSGlobalObject *ctx, JSObject *o, JSAtom name, const JSCFunctionListEntry *entry);
/// The library: `length` of a list out of any value, with the conversions of a script. False: it threw, a RangeError for a value that is no length.
bool JSValue_toArrayLength(JSGlobalObject *ctx, JSValue value, uint32_t *length);
/// The texts: the name of a number that is above 2^31 or not; counted.
JSAtom JSAtom_fromIndex(JSGlobalObject *ctx, uint32_t index);
#endif
