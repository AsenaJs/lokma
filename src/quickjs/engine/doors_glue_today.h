/// Doors of 4.G1.12 and 4.G1.13: what `glue/error.c`, `glue/test_runner.c`, `glue/node_vm.c` and the modules of `glue/` ask of the core and nobody else does, with the bodies of today's
/// core. `parser/bindings_today.h` includes them at its end. The contract is in `docs/lokma-jit/borders/doors.h`, "Errors, tests and modules of the host".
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

/// Doors of 4.G1.15: what the rest of `glue/` asks. The contract is in `docs/lokma-jit/borders/doors.h`, "The rest of the host".

/// Can an object of this class be called although it is no function of a script?
JS_DOOR bool js_class_is_callable(const JSRuntime *rt, int classID) { return rt->class_array[classID].call != NULL; }
JS_DOOR const JSClassExoticMethods *js_class_exotic(const JSRuntime *rt, int classID) { return rt->class_array[classID].exotic; }
JS_DOOR bool js_class_ends_with(const JSRuntime *rt, int classID, JSClassFinalizer *finalizer) { return rt->class_array[classID].finalizer == finalizer; }

/// The structure of `sample`, for more objects like it. The caller keeps it, goes to it with js_structure_edge_mark() and gives it back with js_structure_free().
JS_DOOR_FAR Structure *js_structure_of(JSContext *ctx, const JSObject *sample)
{
    Structure *structure = js_dup_shape(sample->shape);
    if (!structure->is_hashed)
        js_keep_shape(ctx->rt, structure);
    return structure;
}
JS_DOOR void js_structure_edge_mark(JSRuntime *rt, Structure *structure, JS_MarkFunc *mark) { mark(rt, &structure->header); }
/// An object of a structure without names. JS_EXCEPTION after an exception.
JS_DOOR JSValue js_new_bare(JSContext *ctx, Structure *structure, int classID) { return JS_NewObjectFromShape(ctx, js_dup_shape(structure), classID, NULL); }

/// How much memory the runtime takes now, in bytes and in blocks, and how much it may (js_memory_limit).
JS_DOOR size_t js_memory_used(const JSRuntime *rt) { return rt->malloc_state.malloc_size; }
JS_DOOR size_t js_memory_blocks(const JSRuntime *rt) { return rt->malloc_state.malloc_count; }
JS_DOOR void js_set_memory_limit(JSRuntime *rt, size_t limit) { rt->malloc_state.malloc_limit = limit; }

/// Do its letters belong to the host (js_text_from_outside), or to a longer text that it keeps alive?
JS_DOOR bool js_text_is_outside(const JSString *text) { return text->kind == JS_STRING_KIND_EXTERNAL; }
JS_DOOR bool js_text_is_part(const JSString *text) { return text->kind == JS_STRING_KIND_SLICE; }

/// A property of the library that nobody has read yet: the row of the table that it will be made from, NULL for any other property. The second one puts another row in its place.
JS_DOOR const JSCFunctionListEntry *js_place_library_entry(JSPlace place)
{
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(place.property) == JS_AUTOINIT_ID_PROP ? place.property->u.init.opaque : NULL;
}
JS_DOOR void js_place_set_library_entry(JSPlace place, const JSCFunctionListEntry *entry) { place.property->u.init.opaque = (void *)entry; }
/// The variable that a property of a module namespace object reads: `(attributes & JS_PROP_TMASK) == JS_PROP_VARREF`.
JS_DOOR JSBinding js_place_binding(JSPlace place) { return (JSBinding){ place.property->u.var_ref, 0 }; }

/// The function of C that runs is on no stack until js_top_frame_show(): a stack trace does not show it.
JS_DOOR CallFrame *js_top_frame_hide(JSRuntime *rt)
{
    CallFrame *frame = rt->current_stack_frame;
    rt->current_stack_frame = frame->prev_frame;
    return frame;
}
JS_DOOR void js_top_frame_show(JSRuntime *rt, CallFrame *frame) { rt->current_stack_frame = frame; }
JS_DOOR bool js_frame_is_constructor(const CallFrame *frame) { return frame->is_constructor; }
/// Where the function of the frame is, only to be compared with another place of the same function.
JS_DOOR const void *js_frame_place(const CallFrame *frame) { return frame->cur_pc; }

/// js_name_text() where no realm is at hand.
JS_DOOR const JSString *js_name_text_in(const JSRuntime *rt, JSAtom name) { return rt->atom_array[name]; }

/// For how many elements a list with fast elements has room.
JS_DOOR uint32_t js_elements_capacity(const JSObject *p) { return p->u.array.u1.size; }
/// js_array_note_length() up to UINT32_MAX, also for a list whose end has no elements.
JS_DOOR void js_array_note_long_length(JSObject *p, uint32_t length) { *(JSValue *)&p->prop[0].u.value = js_uint32(length); }
/// Element `index` of a list with fast elements, at most the one behind the last. `length` stays. False without memory: no exception, and `owned` stays with the caller.
JS_DOOR bool js_element_store(JSRuntime *rt, JSObject *p, uint32_t index, JSValue owned)
{
    if (index < p->u.array.count) {
        JSValue previous = p->u.array.u.values[index];
        p->u.array.u.values[index] = owned;
        JS_FreeValueRT(rt, previous);
        return true;
    }
    if (index >= p->u.array.u1.size) {
        uint32_t size = max_uint32(index + 1, p->u.array.u1.size + p->u.array.u1.size / 2);
        JSValue *values = js_realloc_rt(rt, p->u.array.u.values, sizeof(JSValue) * (size_t)size);
        if (!values)
            return false;
        p->u.array.u.values = values;
        p->u.array.u1.size = size;
    }
    p->u.array.u.values[index] = owned;
    p->u.array.count = index + 1;
    return true;
}

/// The longest text, in bytes, that js_text_begin() has room for.
JS_DOOR size_t js_text_longest_bytes(void) { return INT32_MAX - sizeof(JSString) - 1; }
/// A text that is put together from two halves when somebody reads it (JS_TAG_STRING_ROPE). js_rope_whole() is what it became, undefined if nobody has read it yet; borrowed.
JS_DOOR uint32_t js_rope_length(const JSStringRope *rope) { return rope->len; }
JS_DOOR bool js_rope_is_wide(const JSStringRope *rope) { return rope->is_wide_char; }
JS_DOOR void js_rope_halves(const JSStringRope *rope, const void **left, const void **right)
{
    *left = JS_VALUE_GET_PTR(rope->left);
    *right = JS_VALUE_GET_PTR(rope->right);
}
JS_DOOR JSValue js_rope_whole(const JSStringRope *rope)
{
    return JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || js_text_length(JS_VALUE_GET_STRING(rope->right)) ? JS_UNDEFINED : rope->left;
}
JS_DOOR void js_rope_set_whole(JSContext *ctx, JSStringRope *rope, JSValue owned)
{
    JS_FreeValue(ctx, rope->left);
    JS_FreeValue(ctx, rope->right);
    rope->left = owned;
    rope->right = js_empty_string(ctx->rt);
}

/// How many bytes the core holds for a text, a rope, and an object with its properties, without what they lead to. For whoever reports memory.
JS_DOOR_FAR size_t js_text_size(const JSString *text)
{
    size_t letters = ((size_t)text->len << text->is_wide_char) + !text->is_wide_char;
    if (text->kind == JS_STRING_KIND_SLICE)
        return sizeof(JSString) + sizeof(JSStringSlice);
    if (text->kind == JS_STRING_KIND_INDIRECT)
        return sizeof(JSString) + sizeof(void *) + letters;
    if (text->kind == JS_STRING_KIND_EXTERNAL)
        return sizeof(JSString) + sizeof(JSStringExternal) + letters;
    return sizeof(JSString) + letters;
}
JS_DOOR size_t js_rope_size(void) { return sizeof(JSStringRope); }
JS_DOOR size_t js_object_size(const JSObject *p) { return sizeof(*p) + (size_t)p->shape->prop_size * sizeof(JSProperty); }

/// Every cell of the heap that can hold others, in no order. `visit` makes and frees nothing; false from it ends the walk. js_cell_is_held(): it is not about to be freed.
typedef enum JSCellSort { JSCellSort_object, JSCellSort_structure, JSCellSort_other } JSCellSort;
typedef bool JSVisitCell(void *opaque, const void *cell, JSCellSort sort);
JS_DOOR_FAR void js_visit_cells(JSRuntime *rt, JSVisitCell *visit, void *opaque)
{
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        const JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        JSCellSort sort = JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_JS_OBJECT ? JSCellSort_object : JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_SHAPE ? JSCellSort_structure : JSCellSort_other;
        if (!visit(opaque, header, sort))
            return;
    }
}
JS_DOOR bool js_cell_is_held(const void *cell) { return JS_REF_COUNT(cell) > 0; }

/// A number for the structure of an object: the same for objects that have the same one. Only for showing.
JS_DOOR uintptr_t js_structure_number(const JSObject *p) { return (uintptr_t)p->shape; }
/// How many places the names of the object take, those of deleted ones too.
JS_DOOR int js_own_name_places(const JSObject *p) { return p->shape->prop_count; }
/// An argument that a variable of the function shares, of an object of JS_CLASS_MAPPED_ARGUMENTS with fast elements.
JS_DOOR JSValue js_mapped_argument_get(const JSObject *p, uint32_t index) { return *p->u.array.u.var_refs[index]->pvalue; }
/// Who of the host fills in the property at the first question, NULL for any other property.
JS_DOOR JSHostAutoInitFunc *js_place_host_reader(JSPlace place)
{
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(place.property) == JS_AUTOINIT_ID_HOST ? (JSHostAutoInitFunc *)place.property->u.init.opaque : NULL;
}
/// The function that is called for each read of a live binding. Borrowed.
JS_DOOR JSValue js_binding_reader(JSBinding binding) { return ((JSVarRef *)binding.environment)->value; }

/// Another prototype, without a question whether the object is extensible and without a look for a cycle. Nothing happens without memory.
JS_DOOR_FAR void js_set_prototype_unasked(JSContext *ctx, JSObject *object, JSObject *proto)
{
    if (object->shape->proto == proto || js_shape_prepare_update(ctx, object, NULL))
        return;
    JSShape *shape = object->shape;
    if (proto) {
        js_dup(JS_MKPTR(JS_TAG_OBJECT, proto));
        proto->is_prototype = true;
    }
    if (shape->proto)
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, shape->proto));
    shape->proto = proto;
    if (object->is_prototype) {
        js_check_std_array_iterator(ctx, object, JS_ATOM_NULL);
        if (js_class_of(object) == JS_CLASS_ARRAY)
            js_lose_std_array_prototype(ctx->rt, object);
    }
}
/// From here on the object, the only one of its class, answers through `methods`. -1 without memory.
JS_DOOR_FAR int js_make_exotic(JSContext *ctx, JSObject *object, const JSClassExoticMethods *methods)
{
    if (js_shape_prepare_update(ctx, object, NULL))
        return -1;
    object->shape->answers_names = 1;
    js_class_set_exotic(ctx->rt, js_class_of(object), methods);
    object->is_exotic = true;
    return 0;
}
#endif
