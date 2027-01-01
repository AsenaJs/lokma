/// The doors for variables of modules, with the bodies of today's core. On the new core their bodies are in `jsc/doors/modules.h`. Who calls what, and instead of what, is in the doc
/// comment of each.
#include "bindings.h"

/// The local export of `m` itself, not one that it takes from another module. False if it has none by that name, or none whose variable is made already.
static bool js_export_binding(JSContext *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding)
{
    JSExportEntry *me = find_export_entry(ctx, m, export_name);
    *binding = (JSBinding){ 0 };
    if (me && me->export_type == JS_EXPORT_TYPE_LOCAL)
        binding->environment = me->u.local.var_ref;
    return !js_binding_is_none(*binding);
}

/// The variable behind an export, also behind one that is exported again, with the module that declares it and the number of its export entry there. False without an
/// exception if the module has no such export or it is a namespace; with an exception if the search failed. `holder` and `export_index` are written whenever the name was found.
static bool js_resolve_binding(JSContext *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding, JSModuleDef **holder, int *export_index)
{
    JSExportEntry *me;
    *binding = (JSBinding){ 0 };
    if (js_resolve_export(ctx, holder, &me, m, export_name) != JS_RESOLVE_RES_FOUND)
        return false;
    *export_index = (int)(me - (*holder)->export_entries);
    if (me->export_type == JS_EXPORT_TYPE_LOCAL && !js_exported_namespace(*holder, me))
        binding->environment = me->u.local.var_ref;
    return !js_binding_is_none(*binding);
}

/// The variable that a property of a module namespace object reads. False if `object` has no property by that name or it is not a variable of a module.
static bool js_property_binding(JSObject *object, JSAtom name, JSBinding *binding)
{
    JSProperty *pr;
    *binding = (JSBinding){ 0 };
    if (js_class_of(object) != JS_CLASS_MODULE_NS)
        return false;
    JSShapeProperty *prs = find_own_property(&pr, object, name);
    if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF)
        binding->environment = pr->u.var_ref;
    return !js_binding_is_none(*binding);
}

/// Not owned. Uninitialized before the declaration has run, and for a binding that is live.
static inline JSValue js_binding_get(JSBinding binding) { return *((JSVarRef *)binding.environment)->pvalue; }

/// A live binding holds a function that is called for each read, and nothing is written into it.
static inline bool js_binding_is_live(JSBinding binding) { return js_is_live_binding(binding.environment); }

/// The value goes over. Uninitialized takes the binding back to the state before its declaration. Never for a live binding.
static inline void js_binding_set(JSContext *ctx, JSBinding binding, JSValue owned)
{
    assert(!js_binding_is_live(binding));
    set_value(ctx, ((JSVarRef *)binding.environment)->pvalue, owned);
}

/// Gives `m` a local export that no source declares: a variable of its own, undefined. With a function as `reader` the binding is live and reads are calls of it. `reader` goes over,
/// also when this fails. The caller has asked js_export_binding() before: the name must be free.
static bool js_binding_make_export(JSContext *ctx, JSModuleDef *m, JSAtom local_name, JSAtom export_name, JSValue reader, JSBinding *binding)
{
    *binding = (JSBinding){ 0 };
    JSVarRef *var_ref = js_create_module_var(ctx, false);
    if (!var_ref) {
        JS_FreeValue(ctx, reader);
        return false;
    }
    if (!JS_IsUndefined(reader)) {
        var_ref->value = reader;
        var_ref->pvalue = (JSValue *)&js_live_binding;
    }
    JSExportEntry *me = add_export_entry2(ctx, NULL, m, local_name, export_name, JS_EXPORT_TYPE_LOCAL);
    if (!me) {
        free_var_ref(ctx->rt, var_ref);
        return false;
    }
    me->u.local.var_idx = -1;
    me->u.local.var_ref = var_ref;
    binding->environment = var_ref;
    return true;
}

/// A closure for the code of an `eval`. With `caller`, the frame of a direct `eval`, it sees the variables of that function; on the new core it gets the JSScope of that frame.
static JSValue js_closure_in_caller(JSContext *ctx, JSValue bytecode, CallFrame *caller)
{
    JSVarRef **var_refs = caller ? JS_VALUE_GET_OBJ(caller->cur_func)->u.func.var_refs : NULL;
    return js_closure(ctx, bytecode, var_refs, caller);
}

#include "doors_glue_today.h"
