/// The half of the MethodTable that answers for properties: own property, put, define, delete, own names, prototype, extensible. ClassInfo.methodTable.properties leads here. From our own description
/// and 4.4, and the behaviour of quickjs-ng; ClassInfo.h, JSObject.*, JSArray.*, JSFunction.*, StringObject.* and RegExpObject.* (LGPL) were not read.
///
/// JSObject_X() asks the class first; JSObject_XOrdinary() is the ordinary object's own answer, which a method calls to go on. A member that is NULL: the ordinary answer. Classes without a table of
/// their own have that of their parent. An answer `false` or `PropertyRefusal_Threw` may stand for an exception: VM.exception says so.
#ifndef LOKMA_PROPERTY_METHODS_H
#define LOKMA_PROPERTY_METHODS_H
#include "JSObjectElements.h"

/// Where own names go. Numbers first, in rising order, then the others in the order of birth; a proxy gives them as they come. Neither function makes a cell or changes an object.
typedef struct OwnPropertyNames { void (*index)(void *opaque, uint32_t index, uint32_t attributes); void (*name)(void *opaque, JSAtom name, uint32_t attributes); void *opaque; } OwnPropertyNames;
/// In the place of attributes, for a name that a trap gave: whoever wants the enumerable ones asks for the property, and a script sees the question.
#define OwnPropertyNames_attributesUnknown UINT32_MAX

typedef struct PropertyMethods {
    bool (*getOwnPropertySlot)(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot);
    bool (*getOwnPropertySlotByIndex)(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot);
    PropertyRefusal (*put)(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot);
    PropertyRefusal (*putByIndex)(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode);
    PropertyRefusal (*defineOwnProperty)(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *descriptor);
    PropertyRefusal (*defineOwnIndexedProperty)(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
    bool (*deleteProperty)(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot);
    bool (*deletePropertyByIndex)(JSGlobalObject *ctx, JSObject *o, uint32_t index);
    bool (*getOwnPropertyNames)(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names);
    /// ValueException: it threw.
    JSValue (*getPrototype)(JSGlobalObject *ctx, JSObject *o);
    bool (*setPrototype)(JSGlobalObject *ctx, JSObject *o, JSValue prototype);
    bool (*isExtensible)(JSGlobalObject *ctx, JSObject *o);
    bool (*preventExtensions)(JSGlobalObject *ctx, JSObject *o);
} PropertyMethods;

static inline const PropertyMethods *JSObject_propertyMethods(const JSObject *o) { return JSCell_structure(&o->cell)->classInfo->methodTable.properties; }

/// For ClassTable.c: PROPERTY_METHODS_OF(JSArray) is the address of the table of a class, NULL for one that has none. One line here for each class that answers by itself.
#define PROPERTY_METHODS_JSArray ~, &JSArray_propertyMethods
#define PROPERTY_METHODS_StringObject ~, &StringObject_propertyMethods
#define PROPERTY_METHODS_RegExpObject ~, &RegExpObject_propertyMethods
#define PROPERTY_METHODS_JSFunction ~, &JSFunction_propertyMethods
#define PROPERTY_METHODS_JSFunctionWithFields ~, &JSFunction_propertyMethods
#define PROPERTY_METHODS_JSBoundFunction ~, &JSFunction_propertyMethods
#define PROPERTY_METHODS_DirectArguments ~, &Arguments_propertyMethods
#define PROPERTY_METHODS_ScopedArguments ~, &Arguments_propertyMethods
#define PROPERTY_METHODS_ClonedArguments ~, &Arguments_propertyMethods
#define PROPERTY_METHODS_JSLexicalEnvironment ~, &JSLexicalEnvironment_propertyMethods
#define PROPERTY_METHODS_JSModuleEnvironment ~, &JSLexicalEnvironment_propertyMethods
#define PROPERTY_METHODS_ProxyObject ~, &ProxyObject_propertyMethods
#define PROPERTY_METHODS_JSModuleNamespaceObject ~, &JSModuleNamespaceObject_propertyMethods
#define PROPERTY_METHODS_ErrorInstance ~, &ErrorInstance_propertyMethods
#define PROPERTY_METHODS_JSGlobalObject ~, &JSGlobalObject_propertyMethods
#define PROPERTY_METHODS_JSGlobalLexicalEnvironment ~, &JSGlobalLexicalEnvironment_propertyMethods
#define PROPERTY_METHODS_JSInt8Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSUint8Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSUint8ClampedArray ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSInt16Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSUint16Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSInt32Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSUint32Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSFloat16Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSFloat32Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSFloat64Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSBigInt64Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_JSBigUint64Array ~, &JSArrayBufferView_propertyMethods
#define PROPERTY_METHODS_SECOND(a, b, ...) b
#define PROPERTY_METHODS_PICK(...) PROPERTY_METHODS_SECOND(__VA_ARGS__, NULL, NULL)
#define PROPERTY_METHODS_OF(name) PROPERTY_METHODS_PICK(PROPERTY_METHODS_##name)

/// This part.
extern const PropertyMethods JSArray_propertyMethods, StringObject_propertyMethods, RegExpObject_propertyMethods, JSFunction_propertyMethods, Arguments_propertyMethods, JSLexicalEnvironment_propertyMethods;
/// Classes with JSClassExoticMethods: those of the host (ClassTable_newClass) and, through ClassInfo_exoticMethods(), proxies. ExoticObject_propertyMethods lacks getPrototype and setPrototype.
extern const PropertyMethods ExoticObject_propertyMethods, ProxyObject_propertyMethods;
/// Asked of others: the modules namespaces of modules, the frames errors, the executables the names of a realm, the classes typed arrays.
extern const PropertyMethods JSModuleNamespaceObject_propertyMethods, ErrorInstance_propertyMethods, JSGlobalObject_propertyMethods, JSGlobalLexicalEnvironment_propertyMethods, JSArrayBufferView_propertyMethods;
/// A write by number with any receiver. `isStrictMode` is for a trap that throws with a text of its own.
PropertyRefusal JSObject_putByIndexWithReceiver(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode);
PropertyRefusal JSObject_putByIndexWithReceiverOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver, bool isStrictMode);
PropertyRefusal JSObject_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
/// Asked of the lists: the elements that the object has itself. The put is for an object that is the receiver, after the prototypes were asked.
bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot), JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index);
PropertyRefusal JSObject_putByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value);
PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor);
/// Asked of ClassTable.c, which knows HostClass, and of the library for ProxyObject.
const struct JSClassExoticMethods *ClassInfo_exoticMethods(const ClassInfo *info);
/// A class of the host with define_own_property: an assignment ends there, not in a property beside it.
bool JSObject_isDefinedByHost(const JSObject *o);
#endif
