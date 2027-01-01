/// Doors of 4.G1.14: what `core.c`, `glue/` and `wasm/` ask of the core and the library does not, with the bodies of today's core. `doors.h` includes them.
#ifndef LOKMA_DOORS_HOST_TODAY_H
#define LOKMA_DOORS_HOST_TODAY_H

/// The counter of stops. Work that is done takes `work` from it; true: it has run out, and whoever can stop asks js_counter_is_out().
JS_DOOR bool js_count_down(JSContext *ctx, int work) { return (ctx->interrupt_counter -= work) <= 0; }
JS_DOOR bool js_count_has_run_out(const JSContext *ctx) { return ctx->interrupt_counter <= 0; }

/// Memory that the system gave and no block of the runtime holds, as the pages of a `WebAssembly.Memory`: counted as if it were one. False: it would go over the limit, and nothing is counted.
/// js_native_bytes_again() is for bytes that were given back and are still there after a failure; it does not ask.
JS_DOOR bool js_native_bytes_take(JSRuntime *rt, size_t more)
{
    JSMallocState *s = &rt->malloc_state;
    if (s->malloc_size + more > s->malloc_limit - 1)
        return false;
    s->malloc_size += more;
    return true;
}
JS_DOOR void js_native_bytes_give(JSRuntime *rt, size_t bytes) { rt->malloc_state.malloc_size -= bytes; }
JS_DOOR void js_native_bytes_again(JSRuntime *rt, size_t bytes) { rt->malloc_state.malloc_size += bytes; }

/// The frame of a native function that the host calls by itself. The room lies in the caller; js_native_frame() is its address as a frame.
typedef struct JSNativeFrame { JSStackFrame frame; } JSNativeFrame;
JS_DOOR const CallFrame *js_native_frame(const JSNativeFrame *room) { return &room->frame; }
JS_DOOR void js_native_frame_begin(JSContext *ctx, JSNativeFrame *room, JSValueConst callee, bool isConstruct)
{
    room->frame = (JSStackFrame){ .prev_frame = ctx->rt->current_stack_frame, .cur_func = unsafe_unconst(callee), .is_constructor = isConstruct };
}
JS_DOOR void js_native_frame_enter(JSContext *ctx, JSNativeFrame *room) { ctx->rt->current_stack_frame = &room->frame; }
JS_DOOR void js_native_frame_leave(JSContext *ctx, JSNativeFrame *room) { ctx->rt->current_stack_frame = room->frame.prev_frame; }

/// A value that native code holds, as an address without its kind: one more holder, and one less. True from the second one: that was the last, and the caller ends the value with
/// js_cell_end().
JS_DOOR void js_cell_hold(void *cell) { JS_REF_COUNT_INC(cell); }
JS_DOOR bool js_cell_let_go(void *cell) { return JS_REF_COUNT_DEC(cell) <= 0; }
JS_DOOR void js_cell_end(JSRuntime *rt, JSValue v) { js_free_value_rt(rt, v); }

/// An edge that is no WriteBarrier: a struct of C that belongs to `owner` leads to a value or a realm, and the mark function of `owner` goes there. js_edge_take() makes an edge of a value that
/// the caller owns, js_edge_drop() stands in finalizers and where the edge goes away.
JS_DOOR void js_edge_hold(JSRuntime *rt, const void *owner, JSValueConst to)
{
    js_dup(to);
    Heap_writeBarrierOwner(rt, owner);
}
JS_DOOR void js_edge_take(JSRuntime *rt, const void *owner, JSValue owned) { Heap_writeBarrierOwner(rt, owner); }
JS_DOOR void js_edge_drop(JSRuntime *rt, JSValue to) { JS_FreeValueRT(rt, to); }
JS_DOOR JSContext *js_realm_edge_hold(const void *owner, JSContext *to)
{
    Heap_writeBarrierOwner(to->rt, owner);
    return JS_DupContext(to);
}
JS_DOOR void js_realm_edge_drop(JSContext *to) { JS_FreeContext(to); }
JS_DOOR void js_realm_edge_mark(JSRuntime *rt, JSContext *to, JS_MarkFunc *mark) { mark(rt, &to->header); }

/// Is a finalizer running that a collection called? Then nothing of the frames may be kept.
JS_DOOR bool js_is_sweeping(const JSRuntime *rt) { return rt->gc_phase == JS_GC_PHASE_REMOVE_CYCLES; }
/// From here on the runtime ends: no job, no script.
JS_DOOR void js_runtime_begins_to_end(JSRuntime *rt) { rt->in_free = true; }
/// What still lives after the last collection, for tests of who forgot to let go.
JS_DOOR_FAR int64_t js_count_living(JSRuntime *rt)
{
    struct list_head *el;
    int64_t left = 0;
    list_for_each(el, &rt->gc_obj_list)
        left++;
    return left;
}

#ifdef LOKMA_WASM
/// Does the place hold a property that WebAssembly fills in at the first question?
JS_DOOR bool js_place_is_of_wasm(JSPlace place)
{
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(place.property) == JS_AUTOINIT_ID_WASM;
}
#endif

/// A text whose letters belong to somebody else until `release`. NULL after an exception. js_text_outside() gives what it was made of, false for any other text.
typedef void JSReleaseLetters(JSRuntime *rt, void *letters, void *opaque);
JS_DOOR_FAR JSString *js_text_from_outside(JSContext *ctx, void *letters, uint32_t length, bool isWide, JSReleaseLetters *release, void *opaque)
{
    JSString *text = js_alloc_string_rt(ctx->rt, sizeof(JSStringExternal) - 1, 0);
    if (!text) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    text->kind = JS_STRING_KIND_EXTERNAL;
    text->is_wide_char = isWide;
    text->len = length;
    *(JSStringExternal *)&text[1] = (JSStringExternal){ letters, release, opaque };
    return text;
}
JS_DOOR bool js_text_outside(const JSString *text, JSReleaseLetters **release, void **letters, void **opaque)
{
    if (likely(text->kind != JS_STRING_KIND_EXTERNAL))
        return false;
    const JSStringExternal *external = (const JSStringExternal *)&text[1];
    *release = external->release;
    *letters = external->characters;
    *opaque = external->opaque;
    return true;
}

/// A realm with the library and the prototypes of `host`, and with `scope` in the place of its scope of global variables if it is not undefined (`node:vm`). NULL without memory.
/// The engine notes per context whether `Array.prototype` and `Object.prototype` have no indexed properties, and only in
/// the context that adds one. With shared prototypes neither context can rely on that from here on.
JS_DOOR_FAR JSContext *js_realm_copy(JSContext *host, JSValueConst scope)
{
    JSRuntime *rt = host->rt;
    JSContext *ctx = js_mallocz_rt(rt, sizeof(*ctx));
    if (!ctx)
        return NULL;
    ctx->class_proto = js_malloc_rt(rt, sizeof(ctx->class_proto[0]) * rt->class_count);
    if (!ctx->class_proto) {
        js_free_rt(rt, ctx);
        return NULL;
    }
    JS_REF_COUNT(ctx) = 1;
    add_gc_object(rt, &ctx->header, JS_GC_OBJ_TYPE_JS_CONTEXT);
    ctx->rt = rt;
    list_add_tail(&ctx->link, &rt->context_list);
    init_list_head(&ctx->loaded_modules);
    init_list_head(&ctx->held_jobs);
    ctx->legacy_input = JS_UNDEFINED;
    ctx->legacy_bytecode = JS_UNDEFINED;
    ctx->legacy_assigned_input = JS_UNDEFINED;
    for (int i = 0; i < rt->class_count; i++)
        ctx->class_proto[i] = js_dup(host->class_proto[i]);
    for (int i = 0; i < JS_NATIVE_ERROR_COUNT; i++)
        ctx->native_error_proto[i] = js_dup(host->native_error_proto[i]);
    ctx->std_array_prototype = host->std_array_prototype;
    ctx->std_array_iterator = host->std_array_iterator;
    ctx->array_shape = host->array_shape ? js_dup_shape(host->array_shape) : NULL;
    ctx->arguments_shape = host->arguments_shape ? js_dup_shape(host->arguments_shape) : NULL;
    ctx->mapped_arguments_shape = host->mapped_arguments_shape ? js_dup_shape(host->mapped_arguments_shape) : NULL;
    ctx->regexp_shape = host->regexp_shape ? js_dup_shape(host->regexp_shape) : NULL;
    ctx->regexp_result_shape = host->regexp_result_shape ? js_dup_shape(host->regexp_result_shape) : NULL;
    ctx->object_shape = host->object_shape ? js_dup_shape(host->object_shape) : NULL;
    ctx->function_shape = host->function_shape ? js_dup_shape(host->function_shape) : NULL;
    ctx->function_proto = js_dup(host->function_proto);
    ctx->function_ctor = js_dup(host->function_ctor);
    ctx->array_ctor = js_dup(host->array_ctor);
    ctx->regexp_ctor = js_dup(host->regexp_ctor);
    ctx->promise_ctor = js_dup(host->promise_ctor);
    ctx->error_ctor = js_dup(host->error_ctor);
    ctx->error_back_trace = js_dup(host->error_back_trace);
    ctx->error_prepare_stack = js_dup(host->error_prepare_stack);
    ctx->error_stack_trace_limit = js_dup(host->error_stack_trace_limit);
    ctx->iterator_ctor = js_dup(host->iterator_ctor);
    ctx->iterator_ctor_getset = js_dup(host->iterator_ctor_getset);
    ctx->async_iterator_proto = js_dup(host->async_iterator_proto);
    ctx->array_proto_values = js_dup(host->array_proto_values);
    ctx->array_iterator_next = js_dup(host->array_iterator_next);
    ctx->throw_type_error = js_dup(host->throw_type_error);
    ctx->eval_obj = js_dup(host->eval_obj);
    ctx->global_obj = js_dup(host->global_obj);
    ctx->global_var_obj = js_dup(JS_IsUndefined(scope) ? host->global_var_obj : scope);
    ctx->monotonic_origin = host->monotonic_origin;
    ctx->random_state = host->random_state;
    ctx->interrupt_counter = host->interrupt_counter;
    ctx->compile_regexp = host->compile_regexp;
    ctx->eval_internal = host->eval_internal;
    return ctx;
}
#endif
