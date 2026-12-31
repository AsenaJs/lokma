/// Our own wrapper for an object of a class that was made at run time (HostClass), akin to JavaScriptCore's JSCallbackObject: an address that belongs to whoever made the class. `classInfo` lies where JSDestructibleObject has it,
/// for the sweep; it is the one of the class itself, also when the object has got a list of static properties.
#ifndef LOKMA_JS_HOST_OBJECT_H
#define LOKMA_JS_HOST_OBJECT_H
#include "layout.h"
typedef struct JSHostObject {
    JSObject object;
    const ClassInfo *classInfo;
    void *opaque;
    /// JS_SetConstructorBit().
    bool isConstructor;
} JSHostObject;
/// `js_fields(p, name)` of the shared half. Only what is the same on both cores: the value of a number, text, boolean, symbol or BigInt as an object, and the address of a class of the host. The fields of
/// every other class have other names here, so whoever asks for them does not compile; js_fields_of() stops for a class that has neither.
void *js_fields_of(JSObject *p);
typedef union JSClassFields { WriteBarrier object_data; void *opaque; } JSClassFields;
#define js_fields(p, name) (((JSClassFields *)js_fields_of((JSObject *)(uintptr_t)(p)))->name)
#endif
