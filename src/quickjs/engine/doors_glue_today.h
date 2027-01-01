/// Doors of 4.G1.12 and 4.G1.13: what `glue/error.c`, `glue/test_runner.c`, `glue/node_vm.c` and the modules of `glue/` ask of the core and nobody else does, with the bodies of today's
/// core. `bindings_today.h` includes them at its end. The contract is in `docs/lokma-jit/borders/doors.h`, "Errors, tests and modules of the host".
#ifndef LOKMA_DOORS_GLUE_TODAY_H
#define LOKMA_DOORS_GLUE_TODAY_H

/// The value of a data property that `p` has itself, undefined for any other property and without one. Borrowed, runs nothing.
JS_DOOR JSValue js_own_data(JSObject *p, JSAtom name)
{
    JSProperty *property;
    JSShapeProperty *found = find_own_property(&property, p, name);
    return found && (found->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? property->u.value : JS_UNDEFINED;
}
JS_DOOR bool js_has_own(JSObject *p, JSAtom name) { return find_own_property1(p, name) != NULL; }
/// The value of the property is not made yet, and the engine or its host will make it. One that waits for a function to be bound belongs to a script.
JS_DOOR bool js_place_is_unmade(JSPlace place) { return js_is_made_by_host(place.property, place.attributes); }
/// The property is the namespace of another module, which is made at the first question.
JS_DOOR bool js_place_is_of_namespace(JSPlace place)
{
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(place.property) == JS_AUTOINIT_ID_MODULE_NS;
}
/// Have both the same structure? Then their names and attributes are the same. False says nothing.
JS_DOOR bool js_same_structure(const JSObject *a, const JSObject *b) { return a->shape == b->shape; }
/// Has somebody a weak reference to it, or is somebody told when it dies?
JS_DOOR bool js_is_watched(const JSObject *p) { return p->first_weak_ref != NULL; }
/// Do only so many holders have it, all of them known to the caller? Always false on the new core, as js_is_only_mine().
JS_DOOR bool js_has_only_holders(const void *cell, int count) { return JS_REF_COUNT(cell) == count; }

/// The fields of a walk (js_walk_begin). It is over when the last frame is behind it; js_walk_stop() ends it before.
JS_DOOR bool js_walk_is_over(const JSWalk *walk) { return !walk->frame; }
JS_DOOR void js_walk_stop(JSWalk *walk) { js_walk_to(walk, NULL); }
/// The frame that the function runs in. NULL for a function that waits, on the new core.
JS_DOOR CallFrame *js_walk_frame(const JSWalk *walk) { return walk->frame; }
/// Undefined for a program, a module or an `eval`.
JS_DOOR JSValue js_walk_function(const JSWalk *walk) { return walk->function; }
/// NULL for a function in C.
JS_DOOR JSCode *js_walk_code(const JSWalk *walk) { return walk->code; }
JS_DOOR bool js_walk_is_constructor(const JSWalk *walk) { return walk->is_constructor; }
/// Somebody has said where the function is, so js_walk_position() answers.
JS_DOOR bool js_walk_is_placed(const JSWalk *walk) { return walk->pc != NULL; }

/// The async function that runs in the frame, NULL for any other.
JS_DOOR JSWaiting *js_frame_waiting(CallFrame *frame)
{
    return JS_IsObject(frame->cur_func) && js_is_async_function_frame(frame) ? container_of(frame->cur_gc_obj, JSAsyncFunctionData, header) : NULL;
}
/// What settles the promise of the async function: that promise, or a resolving function of it. Borrowed.
JS_DOOR JSValue js_waiting_resolver(const JSWaiting *waiting) { return waiting->resolving_funcs[0]; }
/// The walk goes to a function that waits and is on no stack. js_walk_next() does not lead on from there.
JS_DOOR void js_walk_to_waiting(JSWalk *walk, JSWaiting *waiting) { js_walk_to(walk, &waiting->func_state.frame); }
/// Where a function that waits goes on, for js_code_position(). False if it has ended or nobody has said where it is.
JS_DOOR bool js_waiting_position(const JSWaiting *waiting, const JSCode *code, uint32_t *position)
{
    if (!waiting->is_active || !waiting->func_state.frame.cur_pc)
        return false;
    *position = js_frame_position(&waiting->func_state.frame, code);
    return true;
}

/// The next place that asks for stops asks the host. For any thread: what was counted meanwhile may be lost, the stop is not.
JS_DOOR void js_count_runs_out(JSContext *ctx) { ctx->interrupt_counter = JS_INTERRUPT_NOW; }
/// How much memory the runtime may take, 0 without a limit.
JS_DOOR size_t js_memory_limit(const JSRuntime *rt) { return rt->malloc_state.malloc_limit; }

/// The variable of the local export with this number (js_resolve_binding). None if it is not made yet or the export is not a local one.
JS_DOOR JSBinding js_export_binding_at(const JSModuleDef *m, int index)
{
    const JSExportEntry *entry = &m->export_entries[index];
    return (JSBinding){ entry->export_type == JS_EXPORT_TYPE_LOCAL ? entry->u.local.var_ref : NULL, 0 };
}
/// The export with this number, which came from another module, is a local one from now on and reads `binding`. Its request is overwritten.
JS_DOOR void js_export_bind(JSModuleDef *m, int index, JSBinding binding)
{
    JSExportEntry *entry = &m->export_entries[index];
    JS_REF_COUNT_INC(binding.environment);
    entry->export_type = JS_EXPORT_TYPE_LOCAL;
    entry->u.local.var_idx = 0;
    entry->u.local.var_ref = binding.environment;
}

/// The variable of an export that js_find_own() does not show on a module namespace object. Here it shows all of them, with JS_PROP_VARREF, and js_property_binding() gives the variable. On the
/// new core the object has no such properties, and this door is js_property_binding() for its class.
JS_DOOR bool js_hidden_export(JSObject *namespace, JSAtom name, JSBinding *binding) { return false; }

/// Two changes of a property of a module namespace object that holds a value. The first one makes it read the variable, the second one makes it ask `reader` at the next question. -1 without
/// memory, or if there is no such property. js_property_bind() is for a property whose value is undefined.
JS_DOOR_FAR int js_property_bind(JSContext *ctx, JSObject *namespace, JSAtom name, JSBinding binding)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, namespace, name);
    if (!shape || js_shape_prepare_update(ctx, namespace, &shape) < 0)
        return -1;
    shape->flags |= JS_PROP_VARREF;
    namespace->shape->has_other_kinds = 1;
    property->u.var_ref = binding.environment;
    JS_REF_COUNT_INC(property->u.var_ref);
    return 0;
}
JS_DOOR_FAR int js_property_ask(JSContext *ctx, JSObject *namespace, JSAtom name, JSHostAutoInitFunc *reader)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, namespace, name);
    if (!shape || js_shape_prepare_update(ctx, namespace, &shape) < 0)
        return -1;
    JS_FreeValue(ctx, property->u.value);
    shape->flags |= JS_PROP_AUTOINIT;
    namespace->shape->has_other_kinds = 1;
    property->u.init.realm_and_id = (uintptr_t)JS_DupContext(ctx) | JS_AUTOINIT_ID_HOST;
    property->u.init.opaque = (void *)reader;
    return 0;
}

/// The variable that a property of a module namespace object reads: `(attributes & JS_PROP_TMASK) == JS_PROP_VARREF`.
JS_DOOR JSBinding js_place_binding(JSPlace place) { return (JSBinding){ place.property->u.var_ref, 0 }; }
#endif
