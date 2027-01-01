#ifndef LOKMA_MODULE_LIVE_H
#define LOKMA_MODULE_LIVE_H

#include "lokma.h"

/// What other units use of `glue/module_live.c`: the exports of a mocked module, which are read from the object that the
/// factory has returned each time somebody asks for one.

/// Whether a value is the namespace object of a mocked module. It is the only object of its class.
static inline bool lk_module_live_is(JSValueConst value)
{
    JSClassID id = lk_thread_runtime ? lk_thread_runtime->live_namespace_class : 0;
    return id && JS_GetClassID(value) == id;
}

/// A namespace object that reads from `mock`. The caller owns the value.
JSValue lk_module_live_namespace(JSContext *ctx, JSValueConst mock);

/// The mock that a namespace object reads from. The caller owns the value.
JSValue lk_module_live_mock(JSContext *ctx, JSValueConst namespace);

/// From now on the namespace object, and every variable that was made from it, read from `mock`.
void lk_module_live_set_mock(JSContext *ctx, JSValueConst namespace, JSValueConst mock);

/// The function of a live binding (js_binding_make_export) that reads the export `name` for an importer. With `is_direct` it imports the mocked module itself: reading a
/// name that the factory left out can throw then, and is `undefined` otherwise. The caller owns it.
JSValue lk_module_live_reader(JSContext *ctx, JSValueConst namespace, JSAtom name, bool is_direct);

/// The object that a factory has returned and that `object`, a namespace object, reads its export `name` from: what a spy is
/// put on. `object` itself if it is no such thing. The caller owns the value.
JSValue lk_module_live_holder(JSContext *ctx, JSValueConst object, JSAtom name);

#endif
