/// What `node:diagnostics_channel` and the tracing of `fetch` need from inside the engine. The rest of the unit is Rust.

LkValue Bun__AsyncContext__enter(JSContext *ctx, LkValue snapshot);
void Bun__AsyncContext__leave(JSContext *ctx, LkValue previous);

/// The realm whose `Promise.prototype` is nearest on the chain of `promise`, `ctx` when none is.
static JSContext *net_realm_of_promise(JSContext *ctx, JSObject *promise)
{
    for (JSObject *prototype = promise->shape->proto; prototype; prototype = prototype->shape->proto) {
        struct list_head *el;
        list_for_each(el, &ctx->rt->context_list) {
            JSContext *realm = list_entry(el, JSContext, link);
            if (prototype == JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_PROMISE]))
                return realm;
        }
    }
    return ctx;
}

/// Whether `then` is what `Promise.prototype` of `realm` holds now, without running a getter.
static bool net_is_then_of(JSContext *ctx, JSContext *realm, LkValue then)
{
    JSPropertyDescriptor descriptor;
    if (JS_GetOwnProperty(ctx, &descriptor, realm->class_proto[JS_CLASS_PROMISE], JS_ATOM_then) <= 0)
        return false;
    bool same = !(descriptor.flags & JS_PROP_GETSET) && lk_peek(descriptor.value) == then;
    JS_FreeValue(ctx, descriptor.value);
    JS_FreeValue(ctx, descriptor.getter);
    JS_FreeValue(ctx, descriptor.setter);
    return same;
}

/// `observePromise(value, value.then, onFulfilled, onRejected)`: reacts to a promise and leaves it
/// as handled or unhandled as it was. False if `value` is none, or its class overrides `then`, which
/// may be what starts the work.
LkValue jsObservePromise(JSContext *ctx, LkCallFrame *frame)
{
    LkValue arguments[4];
    for (uint32_t i = 0; i < 4; i++)
        arguments[i] = i < frame->argc ? frame->argv[i] : LK_UNDEFINED;
    JSValue promise = lk_dup(arguments[0]);
    if (!JS_IsPromise(promise)) {
        JS_FreeValue(ctx, promise);
        return LK_FALSE;
    }
    JSObject *object = JS_VALUE_GET_OBJ(promise);
    if (object->shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_PROMISE])
        && !net_is_then_of(ctx, net_realm_of_promise(ctx, object), arguments[1])) {
        JS_FreeValue(ctx, promise);
        return LK_FALSE;
    }

    JSPromiseData *data = JS_GetOpaque(promise, JS_CLASS_PROMISE);
    bool was_handled = data->is_handled;
    data->is_handled = true;
    JSValue reactions[2] = { lk_dup(arguments[2]), lk_dup(arguments[3]) };
    JSValueConst none[2] = { JS_UNDEFINED, JS_UNDEFINED };
    int failed = perform_promise_then(ctx, promise, vc(reactions), none);
    data->is_handled = was_handled;
    JS_FreeValue(ctx, reactions[0]);
    JS_FreeValue(ctx, reactions[1]);
    JS_FreeValue(ctx, promise);
    return failed ? LK_EMPTY : LK_TRUE;
}

/// Sets `key` in `maybe_map`, or in a new `WeakMap` when that is none, and returns the map.
LkValue Bun__addToWeakMap(JSContext *ctx, LkValue maybe_map, LkValue key, LkValue value)
{
    JSValue map = lk_dup(maybe_map);
    if (JS_GetClassID(map) != JS_CLASS_WEAKMAP) {
        JS_FreeValue(ctx, map);
        map = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_WEAK);
        if (JS_IsException(map))
            return LK_EMPTY;
    }
    JSValue entry[2] = { lk_dup(key), lk_dup(value) };
    JSValue result = js_map_set(ctx, map, 2, vc(entry), MAGIC_WEAK);
    JS_FreeValue(ctx, entry[0]);
    JS_FreeValue(ctx, entry[1]);
    if (JS_IsException(result)) {
        JS_FreeValue(ctx, map);
        return LK_EMPTY;
    }
    JS_FreeValue(ctx, result);
    return lk_own(ctx, map);
}

/// Calls `function` in the async context `stores`, or in the current one when that is undefined or null.
LkValue Bun__callInAsyncLocalStores(JSContext *ctx, LkValue function, LkValue stores, const LkValue *arguments, size_t count)
{
    bool enters = stores != LK_EMPTY && stores != LK_UNDEFINED && stores != LK_NULL;
    LkValue previous = enters ? Bun__AsyncContext__enter(ctx, stores) : LK_UNDEFINED;
    LkValue result = lk_call(ctx, function, LK_UNDEFINED, (uint32_t)count, arguments);
    if (enters)
        Bun__AsyncContext__leave(ctx, previous);
    return result;
}

/// quickjs-ng has no ahead-of-time compiler.
bool Bun__VM__hasCompiledCode(JSContext *ctx)
{
    return false;
}
