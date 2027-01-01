/// The doors of `library/weak.c` on the new core, backed by JSWeakObjectRef and JSFinalizationRegistry (`WeakClasses.h`).
/// Registry callbacks run as deferred host work through VM_runDeferredWork().
#ifndef LOKMA_DOORS_WEAK_H
#define LOKMA_DOORS_WEAK_H
#include "WeakClasses.h"

static bool is_valid_weakref_target(JSValueConst v) { return v != ValueEmpty && canBeHeldWeakly(v); }
/// The class table already registers WeakRef and FinalizationRegistry.
static int js_weak_classes_begin(JSRuntime *rt) { return (void)rt, 0; }
static inline JSObject *js_weak_this(JSContext *ctx, JSValueConst v, int class_id)
{
    if (js_is_object(v) && js_class_of((const JSObject *)(const void *)JSValue_asCell(v)) == class_id)
        return (JSObject *)(void *)JSValue_asCell(v);
    if (!js_is_object(v))
        JS_GetOpaque2(ctx, v, class_id);
    else
        JS_ThrowTypeErrorInvalidClass(ctx, class_id);
    return NULL;
}
/// WeakClasses_birth() creates the WeakRef without a target in the current job, so storing the target here keeps it alive until the job ends.
static JSValue js_weak_ref_new(JSContext *ctx, JSValueConst new_target, JSValueConst target)
{
    JSValue made = js_create_from_ctor(ctx, new_target, JS_CLASS_WEAK_REF);
    if (JS_IsException(made))
        return JS_EXCEPTION;
    JSWeakObjectRef *ref = (JSWeakObjectRef *)(void *)JSValue_asCell(made);
    ref->value = JSValue_asCell(target);
    Heap_writeBarrierOwner(JS_GetRuntime(ctx), &ref->object.cell);
    ensureStillAlive(ref->value);
    return made;
}
static inline JSValueConst js_weak_ref_target(JSContext *ctx, JSObject *p)
{
    JSCell *target = JSWeakObjectRef_deref(JS_GetRuntime(ctx), (JSWeakObjectRef *)(void *)p);
    return target ? JSValue_fromCell(target) : JS_UNDEFINED;
}
static JSValue js_finrec_new(JSContext *ctx, JSValueConst new_target, JSValueConst cb)
{
    JSValue made = js_create_from_ctor(ctx, new_target, JS_CLASS_FINALIZATION_REGISTRY);
    if (JS_IsException(made))
        return JS_EXCEPTION;
    JSFinalizationRegistry *r = (JSFinalizationRegistry *)(void *)JSValue_asCell(made);
    WriteBarrier_set(JS_GetRuntime(ctx), &r->callback, &r->object.cell, cb);
    return made;
}
static bool js_finrec_add(JSContext *ctx, JSObject *p, JSValueConst target, JSValueConst held_val, JSValueConst token)
{
    JSFinalizationRegistry_registerTarget(JS_GetRuntime(ctx), (JSFinalizationRegistry *)(void *)p, JSValue_asCell(target), held_val, token);
    return true;
}
static bool js_finrec_drop(JSContext *ctx, JSObject *p, JSValueConst token)
{
    (void)ctx;
    return JSFinalizationRegistry_unregister((JSFinalizationRegistry *)(void *)p, JSValue_asCell(token));
}
#endif
