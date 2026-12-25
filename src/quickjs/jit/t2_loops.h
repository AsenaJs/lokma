/// The loops of the engine's own functions as steps of a listing, with their callback in place of its call (docs: layer 4). What a loop knows lies on
/// the stack of the frame, so an exception, a collection or whoever takes over finds ordinary values:
///
///     list, method, answer so far, position, length, and in each turn an empty place for the function and the arguments that the callback names
///
/// The part of the loop has no code, its function is the method on the stack. `function_at` says where that lies. Everything happens in the order of
/// js_array_map() and js_array_reduce(): the length is read once, each element is looked for when its turn comes, and a hole is left out.
enum { T2_LOOP_NONE, T2_LOOP_MAP, T2_LOOP_REDUCE };
/// A longer list goes the way of the function, which makes no room for all of them at once.
enum { T2_LOOP_MOST = 1048576 };

static JSValue js_array_map(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue js_array_reduce(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int special);
static JSValue JS_ArraySpeciesCreate(JSContext *ctx, JSValueConst obj, JSValueConst len_val);

/// Nothing has happened yet when this says no: the callback is not made before it is asked.
static bool t2k_is_loop(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValueConst list = stack[part->function_at - 1], method = stack[part->function_at];
    *jumps = true;
    if (T2_TAG(list) != JS_TAG_OBJECT || T2_TAG(method) != JS_TAG_OBJECT)
        return true;
    const JSObject *p = JS_VALUE_GET_OBJ(list), *f = JS_VALUE_GET_OBJ(method);
    if (p->class_id != JS_CLASS_ARRAY || !p->fast_array || JS_VALUE_GET_TAG(p->prop[0].u.value) != JS_TAG_INT || f->class_id != JS_CLASS_C_FUNCTION || f->u.cfunc.realm != ctx || p->u.array.count > T2_LOOP_MOST
        || (uint32_t)JS_VALUE_GET_INT(p->prop[0].u.value) > T2_LOOP_MOST)
        return true;
    *jumps = part->loop == T2_LOOP_MAP ? f->u.cfunc.c_function.generic != js_array_map
                                       : f->u.cfunc.c_function.generic_magic != js_array_reduce || f->u.cfunc.magic != special_reduce;
    return true;
}

/// Puts down answer, position and length, all of them or none. `reduce` finds its first value on the stack already. A getter for the species may run a script here, as in a call.
static bool t2k_begin(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValueConst list = stack[part->function_at - 1];
    const JSObject *p = JS_VALUE_GET_OBJ(list);
    const int32_t length = JS_VALUE_GET_INT(p->prop[0].u.value);

    if (part->loop == T2_LOOP_MAP) {
        JSValue answer = JS_ArraySpeciesCreate(ctx, list, js_int32(length));
        if (JS_IsException(answer))
            return false;
        JSObject *r = JS_VALUE_GET_OBJ(answer);
        if (r->class_id == JS_CLASS_ARRAY && r->fast_array && !r->u.array.count && p->fast_array && p->u.array.count == (uint32_t)length
            && r->u.array.u1.size < (uint32_t)length && expand_fast_array(ctx, r, length)) {
            JS_FreeValue(ctx, answer);
            return false;
        }
        *(*sp)++ = answer;
    }
    *(*sp)++ = js_int32(0);
    *(*sp)++ = js_int32(length);
    return true;
}

/// The arguments of the next turn, or the jump to the end. `part` is the callback, the loop is its parent. An element that is no longer in the list is
/// looked for as the function of the engine does it. What `reduce` has so far goes over to the callback, so that nobody else holds it.
static bool t2k_next(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValue *state = &stack[part->function_at - 3], *list = state - 2, value;
    const bool reduces = part->loop == T2_LOOP_REDUCE;
    int32_t k = JS_VALUE_GET_INT(state[1]);
    const int32_t length = JS_VALUE_GET_INT(state[2]);

    for (;; k++) {
        if (k >= length) {
            state[1] = js_int32(k);
            *jumps = true;
            return true;
        }
        const JSObject *p = JS_VALUE_GET_OBJ(*list);
        if (likely(p->fast_array && (uint32_t)k < p->u.array.count)) {
            value = js_dup(p->u.array.u.values[k]);
            break;
        }
        int is_there = js_poll_interrupts(ctx) ? -1 : JS_TryGetPropertyInt64(ctx, *list, k, &value);
        if (is_there < 0)
            return false;
        if (is_there)
            break;
    }
    state[1] = js_int32(k + 1);
    int left = part->argc;
    *(*sp)++ = JS_UNDEFINED;
    if (reduces && left-- > 0) {
        *(*sp)++ = state[0];
        state[0] = JS_UNDEFINED;
    }
    if (left-- > 0)
        *(*sp)++ = value;
    else
        JS_FreeValue(ctx, value);
    if (left-- > 0)
        *(*sp)++ = js_int32(k);
    if (left > 0)
        *(*sp)++ = js_dup(*list);
    return true;
}

/// The callback has left its answer on top.
static bool t2k_put(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValue *state = &stack[part->function_at + 1], value = *--*sp;
    const uint32_t k = JS_VALUE_GET_INT(state[1]) - 1;

    if (part->loop == T2_LOOP_REDUCE) {
        JSValue before = state[0];
        state[0] = value;
        JS_FreeValue(ctx, before);
        return true;
    }
    JSObject *r = JS_VALUE_GET_OBJ(state[0]);
    if (likely(r->class_id == JS_CLASS_ARRAY && r->fast_array && r->extensible && r->u.array.count == k && k < r->u.array.u1.size)
        && likely(JS_VALUE_GET_TAG(r->prop[0].u.value) == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(r->prop[0].u.value) > k)) {
        r->u.array.u.values[k] = value;
        r->u.array.count = k + 1;
        return true;
    }
    return JS_DefinePropertyValueInt64(ctx, state[0], k, value, JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
}

/// The answer takes the place of the list.
static bool t2k_end(JSContext *ctx, JSValue *stack, JSValue **sp, const JSPart *part, const uint8_t *kind, bool *jumps)
{
    JSValue *list = &stack[part->function_at - 1], answer = list[2], old = list[0], method = list[1];
    list[0] = answer;
    *sp = list + 1;
    JS_FreeValue(ctx, method);
    JS_FreeValue(ctx, old);
    return true;
}
