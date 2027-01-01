/* Equality comparisons and sameness */
int JS_IsEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    JSValue sp[2] = { js_dup(op1), js_dup(op2) };
    if (js_eq_slow(ctx, endof(sp), 0))
        return -1;
    return JS_VALUE_GET_BOOL(sp[0]);
}

bool JS_IsStrictEqual(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_strict_eq2(ctx, op1, op2, JS_EQ_STRICT);
}

bool JS_IsSameValue(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_same_value(ctx, op1, op2);
}

bool JS_IsSameValueZero(JSContext *ctx, JSValueConst op1, JSValueConst op2)
{
    return js_same_value_zero(ctx, op1, op2);
}

/* WeakRef */

#ifndef LOKMA_CORE
typedef struct JSWeakRefData {
    JSValueConst target;
    JSValue obj;
    JSWeakRefRecord weak;
} JSWeakRefData;

static JSWeakRefData js_weakref_sentinel;

/// Makes `obj` a `WeakRef` to `target`.
static void js_weak_ref_begin(JSWeakRefData *wrd, JSValueConst target, JSValue obj)
{
    wrd->target = target;
    wrd->obj = obj;
    wrd->weak.kind = JS_WEAK_REF_KIND_WEAK_REF;
    wrd->weak.u.weak_ref_data = wrd;
    insert_weakref_record(target, &wrd->weak);
    JS_SetOpaqueInternal(obj, wrd);
}

static void js_weakref_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSWeakRefData *wrd = JS_GetOpaque(val, JS_CLASS_WEAK_REF);
    if (!wrd || wrd == &js_weakref_sentinel)
        return;

    js_take_weak_ref(&wrd->weak);
    js_free_rt(rt, wrd);
}
#else
#include <doors/weak.h>
#endif

static JSValue js_weakref_constructor(JSContext *ctx, JSValueConst new_target,
                                      int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return js_throw_without_new(ctx);
    JSValueConst arg = argv[0];
    if (!is_valid_weakref_target(arg))
        return JS_ThrowTypeError(ctx, "First argument to WeakRef should be an object or a non-registered symbol");
#ifndef LOKMA_CORE
    // TODO(saghul): short-circuit if the refcount is 1?
    JSValue obj = js_create_from_ctor(ctx, new_target, JS_CLASS_WEAK_REF);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    JSWeakRefData *wrd = js_malloc(ctx, sizeof(*wrd));
    if (!wrd) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    js_weak_ref_begin(wrd, arg, obj);
    return obj;
#else
    return js_weak_ref_new(ctx, new_target, arg);
#endif
}

static JSValue js_weakref_deref(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
#ifndef LOKMA_CORE
    JSWeakRefData *wrd = JS_GetOpaque2(ctx, this_val, JS_CLASS_WEAK_REF);
    if (!wrd)
        return JS_EXCEPTION;
    if (wrd == &js_weakref_sentinel)
        return JS_UNDEFINED;
    return js_dup(wrd->target);
#else
    JSObject *p = js_weak_this(ctx, this_val, JS_CLASS_WEAK_REF);
    if (!p)
        return JS_EXCEPTION;
    return js_dup(js_weak_ref_target(ctx, p));
#endif
}

static const JSCFunctionListEntry js_weakref_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_deref], 0, js_weakref_deref ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "WeakRef", JS_PROP_CONFIGURABLE ),
};

#ifndef LOKMA_CORE
static const JSClassShortDef js_weakref_class_def[] = {
    { JS_ATOM_WeakRef, js_weakref_finalizer, NULL }, /* JS_CLASS_WEAK_REF */
};

typedef struct JSFinRecEntry {
    struct list_head link;
    JSWeakRefRecord weak;
    JSValueConst target;
    WriteBarrier held_val;
    /// By which it can be unregistered, NULL without a token or when the token is dead. `token_link` is in its list then.
    struct JSFinRecToken *token;
    struct list_head token_link;
    WriteBarrier cb;
    JSContext *ctx;
} JSFinRecEntry;

/// The entries of a registry that have the same unregister token, in the order in which they came. It stands in the list of weak references of
/// the token and nobody holds the token for it. So it is found by way of the token and goes when the token dies or the last entry does.
typedef struct JSFinRecToken {
    JSWeakRefRecord weak;
    struct JSFinalizationRegistryData *registry;
    JSValueConst value;
    struct list_head entries;
} JSFinRecToken;

typedef struct JSFinalizationRegistryData {
    struct list_head entries;
    JSContext *ctx;
    WriteBarrier cb;
} JSFinalizationRegistryData;

/// Where the entries of `frd` with this token hang in the list of its weak references, or NULL.
static JSWeakRefRecord **js_finrec_find_token(const JSFinalizationRegistryData *frd, JSValueConst token)
{
    JSWeakRefRecord **pwr = get_first_weak_ref(token);
    size_t passed = 0;

    while (*pwr && ((*pwr)->kind != JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_TOKEN || (*pwr)->u.fin_rec_token->registry != frd)) {
        pwr = &(*pwr)->next_weak_ref;
        passed++;
    }
    js_count_steps(frd->ctx->rt, passed / 8);
    return *pwr ? pwr : NULL;
}

/// Gives the entry its token. The record goes to the front of the list, so that the next one with this token finds it at once. False without memory.
static bool js_finrec_set_token(JSContext *ctx, JSFinalizationRegistryData *frd, JSFinRecEntry *fre, JSValueConst token)
{
    JSWeakRefRecord **pwr = js_finrec_find_token(frd, token);
    JSFinRecToken *shared;

    if (pwr) {
        shared = (*pwr)->u.fin_rec_token;
        js_take_weak_ref(&shared->weak);
    } else {
        shared = js_malloc(ctx, sizeof(*shared));
        if (!shared)
            return false;
        shared->weak.kind = JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_TOKEN;
        shared->weak.u.fin_rec_token = shared;
        shared->registry = frd;
        shared->value = token;
        init_list_head(&shared->entries);
    }
    insert_weakref_record(token, &shared->weak);
    fre->token = shared;
    list_add_tail(&fre->token_link, &shared->entries);
    return true;
}

static void js_finrec_drop_token(JSRuntime *rt, JSFinRecEntry *fre)
{
    JSFinRecToken *shared = fre->token;

    if (!shared)
        return;
    fre->token = NULL;
    list_del(&fre->token_link);
    if (!list_empty(&shared->entries))
        return;
    js_take_weak_ref(&shared->weak);
    js_free_rt(rt, shared);
}

/// The token is dead: nobody can ask for its entries any more.
static void js_finrec_forget_token(JSRuntime *rt, JSFinRecToken *shared)
{
    struct list_head *el;

    list_for_each(el, &shared->entries)
        list_entry(el, JSFinRecEntry, token_link)->token = NULL;
    js_free_rt(rt, shared);
}

static void js_finrec_free(JSRuntime *rt, JSFinRecEntry *fre)
{
    assert(!fre->token);
    WriteBarrier_destroy(rt, &fre->held_val);
    WriteBarrier_destroy(rt, &fre->cb);
    JS_FreeContext(fre->ctx);
    js_free_rt(rt, fre);
}

static void js_finrec_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSFinalizationRegistryData *frd = JS_GetOpaque(val, JS_CLASS_FINALIZATION_REGISTRY);
    if (frd) {
        struct list_head *el, *el1;
        /* first pass to remove the weak ref entries and avoid having them modified
           by freeing a held value. */
        list_for_each_safe(el, el1, &frd->entries) {
            JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, link);
            js_take_weak_ref(&fre->weak);
            js_finrec_drop_token(rt, fre);
        }
        /* second pass to actually free all objects. */
        list_for_each_safe(el, el1, &frd->entries) {
            JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, link);
            list_del(&fre->link);
            js_finrec_free(rt, fre);
        }
        WriteBarrier_destroy(rt, &frd->cb);
        JS_FreeContext(frd->ctx);
        js_free_rt(rt, frd);
    }
}

static void js_finrec_mark(JSRuntime *rt, JSValueConst val,
                           JS_MarkFunc *mark_func)
{
    JSFinalizationRegistryData *frd = JS_GetOpaque(val, JS_CLASS_FINALIZATION_REGISTRY);
    if (frd) {
        WriteBarrier_mark(rt, &frd->cb, mark_func);
        mark_func(rt, &frd->ctx->header);
        struct list_head *el;
        list_for_each(el, &frd->entries) {
            JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, link);
            WriteBarrier_mark(rt, &fre->held_val, mark_func);
            WriteBarrier_mark(rt, &fre->cb, mark_func);
            mark_func(rt, &fre->ctx->header);
        }
    }
}
#endif

static JSValue js_finrec_constructor(JSContext *ctx, JSValueConst new_target,
                                     int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return js_throw_without_new(ctx);
    JSValueConst cb = argv[0];
    if (!JS_IsFunction(ctx, cb))
        return JS_ThrowTypeError(ctx, "First argument to FinalizationRegistry should be a function");
#ifndef LOKMA_CORE
    JSValue obj = js_create_from_ctor(ctx, new_target, JS_CLASS_FINALIZATION_REGISTRY);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    JSFinalizationRegistryData *frd = js_malloc(ctx, sizeof(*frd));
    if (!frd) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    init_list_head(&frd->entries);
    frd->ctx = JS_DupContext(ctx);
    WriteBarrier_initialize(&frd->cb, cb);
    JS_SetOpaqueInternal(obj, frd);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_OBJ(obj));
    return obj;
#else
    return js_finrec_new(ctx, new_target, cb);
#endif
}

static JSValue js_finrec_register(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
#ifndef LOKMA_CORE
    JSFinalizationRegistryData *frd = JS_GetOpaque2(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!frd)
#else
    JSObject *p = js_weak_this(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!p)
#endif
        return JS_EXCEPTION;

    JSValueConst target = argv[0];
    JSValueConst held_val = argv[1];
    // The function length needs to return 2, so the 3rd argument won't be initialized.
    JSValueConst token = argc > 2 ? argv[2] : JS_UNDEFINED;

    if (!is_valid_weakref_target(target))
        return JS_ThrowTypeError(ctx, "register requires an object or a non-registered symbol as the target");
    if (js_same_value(ctx, target, this_val))
        return JS_UNDEFINED;
    if (!JS_IsUndefined(held_val) && js_same_value(ctx, target, held_val))
        return JS_ThrowTypeError(ctx, "held value cannot be the target");
    if (!JS_IsUndefined(token) && !is_valid_weakref_target(token))
        return JS_ThrowTypeError(ctx, "register requires an object or a non-registered symbol as the unregistration token");

#ifndef LOKMA_CORE
    JSFinRecEntry *fre = js_malloc(ctx, sizeof(*fre));
    if (!fre)
        return JS_EXCEPTION;
    fre->token = NULL;
    if (!JS_IsUndefined(token) && !js_finrec_set_token(ctx, frd, fre, token)) {
        js_free(ctx, fre);
        return JS_EXCEPTION;
    }
    WriteBarrier_initialize(&fre->cb, WriteBarrier_get(&frd->cb));
    fre->ctx = JS_DupContext(frd->ctx);
    fre->target = target;
    WriteBarrier_initialize(&fre->held_val, held_val);
    list_add_tail(&fre->link, &frd->entries);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_OBJ(this_val));
    fre->weak.kind = JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY;
    fre->weak.u.fin_rec_entry = fre;
    insert_weakref_record(target, &fre->weak);

    return JS_UNDEFINED;
#else
    return js_finrec_add(ctx, p, target, held_val, token) ? JS_UNDEFINED : JS_EXCEPTION;
#endif
}

static JSValue js_finrec_unregister(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
#ifndef LOKMA_CORE
    JSFinalizationRegistryData *frd = JS_GetOpaque2(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!frd)
#else
    JSObject *p = js_weak_this(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!p)
#endif
        return JS_EXCEPTION;

    JSValueConst token = argv[0];
    if (!is_valid_weakref_target(token))
        return JS_ThrowTypeError(ctx, "unregister requires an object or a non-registered symbol as the unregistration token");

#ifndef LOKMA_CORE
    struct list_head *el, *el1;
    struct list_head removed;
    size_t count = 0;
    JSWeakRefRecord **pwr = js_finrec_find_token(frd, token);
    JSFinRecToken *shared;

    if (!pwr)
        return JS_FALSE;
    shared = (*pwr)->u.fin_rec_token;
    js_take_weak_ref(&shared->weak);

    // First pass: unlink the matching entries and drop their weak
    // references. Freeing a held value can free the target of another
    // entry of this registry, which would otherwise unlink and free that
    // entry while we iterate.
    init_list_head(&removed);
    list_for_each(el, &shared->entries) {
        JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, token_link);
        fre->token = NULL;
        list_del(&fre->link);
        js_take_weak_ref(&fre->weak);
        list_add_tail(&fre->link, &removed);
        count++;
    }
    js_free_rt(ctx->rt, shared);
    js_count_steps(ctx->rt, count);
    // Second pass: free them. Nothing else can reach 'removed'.
    list_for_each_safe(el, el1, &removed) {
        JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, link);
        list_del(&fre->link);
        js_finrec_free(ctx->rt, fre);
    }

    return JS_TRUE;
#else
    return js_bool(js_finrec_drop(ctx, p, token));
#endif
}

static const JSCFunctionListEntry js_finrec_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_register], 2, js_finrec_register ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_unregister], 1, js_finrec_unregister ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "FinalizationRegistry", JS_PROP_CONFIGURABLE ),
};

#ifndef LOKMA_CORE
static const JSClassShortDef js_finrec_class_def[] = {
    { JS_ATOM_FinalizationRegistry, js_finrec_finalizer, js_finrec_mark }, /* JS_CLASS_FINALIZATION_REGISTRY */
};

static JSValue js_finrec_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 1, &argv[1]);
}

int JS_AddIntrinsicWeakRef(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    JSValue obj;

    /* WeakRef */
    if (!JS_IsRegisteredClass(rt, JS_CLASS_WEAK_REF)) {
        if (init_class_range(rt, js_weakref_class_def, JS_CLASS_WEAK_REF,
                             countof(js_weakref_class_def)))
            return -1;
    }
#else
int JS_AddIntrinsicWeakRef(JSContext *ctx)
{
    JSValue obj;

    if (js_weak_classes_begin(ctx->rt))
        return -1;
#endif
    obj = JS_NewCConstructor(ctx, JS_CLASS_WEAK_REF, "WeakRef",
                             js_weakref_constructor, 1, JS_CFUNC_constructor_or_func, 0,
                             JS_UNDEFINED,
                             NULL, 0,
                             js_weakref_proto_funcs, countof(js_weakref_proto_funcs),
                             0);
    if (JS_IsException(obj))
        return -1;
    JS_FreeValue(ctx, obj);

    /* FinalizationRegistry */
#ifndef LOKMA_CORE
    if (!JS_IsRegisteredClass(rt, JS_CLASS_FINALIZATION_REGISTRY)) {
        if (init_class_range(rt, js_finrec_class_def, JS_CLASS_FINALIZATION_REGISTRY,
                             countof(js_finrec_class_def)))
            return -1;
    }
#endif
    obj = JS_NewCConstructor(ctx, JS_CLASS_FINALIZATION_REGISTRY, "FinalizationRegistry",
                             js_finrec_constructor, 1, JS_CFUNC_constructor_or_func, 0,
                             JS_UNDEFINED,
                             NULL, 0,
                             js_finrec_proto_funcs, countof(js_finrec_proto_funcs),
                             0);
    if (JS_IsException(obj))
        return -1;
    JS_FreeValue(ctx, obj);
    return 0;
}

#ifndef LOKMA_CORE
static bool is_valid_weakref_target(JSValueConst val)
{
    switch (JS_VALUE_GET_TAG(val)) {
    case JS_TAG_OBJECT:
        break;
    case JS_TAG_SYMBOL: {
        // Per spec: prohibit symbols registered with Symbol.for()
        JSAtomStruct *p = JS_VALUE_GET_PTR(val);
        if (js_text_kind(p) != JS_ATOM_TYPE_GLOBAL_SYMBOL)
            break;
        // fallthru
    }
    default:
        return false;
    }

    return true;
}
#endif

