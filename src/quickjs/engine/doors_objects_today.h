/// Doors of 4.G1.2 that only the library's objects, functions and the birth of the realm use, with the bodies of today's core. `library/lists.c` includes them.
#ifndef LOKMA_DOORS_OBJECTS_TODAY_H
#define LOKMA_DOORS_OBJECTS_TODAY_H

/// The structures that the realm keeps ready, each made once at its birth.
typedef enum JSReadyStructure { Ready_object, Ready_array, Ready_function, Ready_arguments, Ready_mappedArguments } JSReadyStructure;
JS_DOOR Structure **js_ready_slot(JSContext *ctx, JSReadyStructure which)
{
    switch (which) {
    case Ready_object: return &ctx->object_shape;
    case Ready_array: return &ctx->array_shape;
    case Ready_function: return &ctx->function_shape;
    case Ready_arguments: return &ctx->arguments_shape;
    case Ready_mappedArguments: return &ctx->mapped_arguments_shape;
    }
    abort();
}
/// Borrowed, NULL before it is made.
JS_DOOR Structure *js_ready_structure(JSContext *ctx, JSReadyStructure which) { return *js_ready_slot(ctx, which); }
/// -1 after an exception.
JS_DOOR_FAR int js_ready_make(JSContext *ctx, JSReadyStructure which, JSValueConst prototype, const JSAtom *names, const uint32_t *attributes, uint32_t count)
{
    Structure *made = js_new_shape2(ctx, object_or_null(prototype), JS_PROP_INITIAL_HASH_SIZE, count);
    if (!made)
        return -1;
    for (uint32_t i = 0; i < count; i++) {
        if (add_shape_property(ctx, &made, NULL, names[i], attributes[i])) {
            js_free_shape(ctx->rt, made);
            return -1;
        }
    }
    if (which == Ready_arguments || which == Ready_mappedArguments)
        made->answers_names = 1;
    *js_ready_slot(ctx, which) = made;
    return 0;
}
/// The structure of an empty object literal, taken from the first of them.
JS_DOOR_FAR void js_ready_object_from(JSContext *ctx, const JSObject *sample)
{
    ctx->object_shape = js_dup_shape(sample->shape);
    if (!ctx->object_shape->is_hashed)
        js_keep_shape(ctx->rt, ctx->object_shape);
}
JS_DOOR JSValue js_new_bound_function(JSContext *ctx)
{
    JSProperty props[2] = { { .u.value = js_int32(0) }, { .u.value = JS_UNDEFINED } };
    return JS_NewObjectFromShape(ctx, js_dup_shape(js_ready_structure(ctx, Ready_function)), JS_CLASS_BOUND_FUNCTION, props);
}
/// Of an object from js_new_bound_function() that nobody has seen since its birth: the value for the name at `index` of its structure, where a number or undefined was put meanwhile.
JS_DOOR void js_new_with_late(JSContext *ctx, JSObject *p, uint32_t index, JSValue owned) { *(JSValue *)&p->prop[index].u.value = owned; }

/// From now on js_is_untouched() may say yes: that part of the library is complete as it was built in.
JS_DOOR void js_begin_untouched(JSContext *ctx, JSUntouched what)
{
    switch (what) {
    case Untouched_arrayIteratorProtocol: ctx->std_array_iterator = true; return;
    case Untouched_arrayPrototype: ctx->std_array_prototype = true; return;
    case Untouched_promiseThen: case Untouched_promiseSpecies: case Untouched_promiseResolve: case Untouched_arraySpecies: case Untouched_regExpPrimordialProperties:
    case Untouched_regExpReplace: case Untouched_regExpSplit: case Untouched_regExpMatch: case numberOfUntouched: break;
    }
    abort();
}

/// Has each name of the object an ordinary value? False also if one was something else before.
JS_DOOR bool js_has_only_values(const JSObject *p) { return !p->shape->has_other_kinds; }
/// js_next_own() for a long walk: what stays the same on the way is asked once. The object must not change until the end.
/// It goes from 0 to before js_own_walk_end(); a name that was deleted is JS_ATOM_NULL. Everything is asked by number, so nobody pays for what they do not look at.
typedef struct JSOwnWalk { const JSObject *object; const JSShape *shape; JSShapeProperty *names; } JSOwnWalk;
JS_DOOR JSOwnWalk js_own_walk(const JSObject *p) { return (JSOwnWalk){ p, p->shape, get_shape_prop(p->shape) }; }
JS_DOOR int js_own_walk_end(const JSOwnWalk *walk) { return walk->shape->prop_count; }
JS_DOOR JSAtom js_own_walk_name(const JSOwnWalk *walk, int at) { return walk->names[at].atom; }
JS_DOOR uint32_t js_own_walk_attributes(const JSOwnWalk *walk, int at) { return walk->names[at].flags; }
/// Of a property that holds a value. Borrowed.
JS_DOOR JSValue js_own_walk_value(const JSOwnWalk *walk, int at) { return walk->object->prop[at].u.value; }
/// Is the property one that the host fills in at the first question?
JS_DOOR bool js_place_is_of_host(JSPlace place)
{
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(place.property) == JS_AUTOINIT_ID_HOST;
}
/// Fills in a property of the kind JS_PROP_AUTOINIT. The place is good no more. -1 after an exception.
JS_DOOR int js_place_fill_in(JSContext *ctx, JSObject *p, JSAtom name, JSPlace place) { return JS_AutoInitProperty(ctx, p, name, place.property, place.name); }
/// The text of a name that is no number, also of a symbol. Only for reading: runtimes that share the built-in names have it in pages that nobody can write.
JS_DOOR const JSString *js_name_text(JSContext *ctx, JSAtom name)
{
    return ctx->rt->atom_array[name];
}
/// The letters of a name that is no number and no symbol. NULL if it is a symbol.
JS_DOOR JSString *js_name_letters(JSContext *ctx, JSAtom name)
{
    if (js_text_kind(ctx->rt->atom_array[name]) != JS_ATOM_TYPE_STRING)
        return NULL;
    return js_atom_string(ctx->rt, name);
}

/// For quickjs-ng's own tests, which look at how this core stores things.
JS_DOOR int js_text_storage(const JSString *s) { return s->kind; }
JS_DOOR int js_count_shared_structures(const JSRuntime *rt) { return rt->shape_hash_count; }
#endif
