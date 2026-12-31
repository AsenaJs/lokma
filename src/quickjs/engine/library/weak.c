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

static JSValue js_weakref_constructor(JSContext *ctx, JSValueConst new_target,
                                      int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return js_throw_without_new(ctx);
    JSValueConst arg = argv[0];
    if (!is_valid_weakref_target(arg))
        return JS_ThrowTypeError(ctx, "First argument to WeakRef should be an object or a non-registered symbol");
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
}

static JSValue js_weakref_deref(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSWeakRefData *wrd = JS_GetOpaque2(ctx, this_val, JS_CLASS_WEAK_REF);
    if (!wrd)
        return JS_EXCEPTION;
    if (wrd == &js_weakref_sentinel)
        return JS_UNDEFINED;
    return js_dup(wrd->target);
}

static const JSCFunctionListEntry js_weakref_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_deref], 0, js_weakref_deref ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "WeakRef", JS_PROP_CONFIGURABLE ),
};

static const JSClassShortDef js_weakref_class_def[] = {
    { JS_ATOM_WeakRef, js_weakref_finalizer, NULL }, /* JS_CLASS_WEAK_REF */
};

typedef struct JSFinRecEntry {
    struct list_head link;
    JSWeakRefRecord weak;
    JSValueConst target;
    JSValue held_val;
    /// By which it can be unregistered, NULL without a token or when the token is dead. `token_link` is in its list then.
    struct JSFinRecToken *token;
    struct list_head token_link;
    JSValue cb;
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
    JSValue cb;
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
    JS_FreeValueRT(rt, fre->held_val);
    JS_FreeValueRT(rt, fre->cb);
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
        JS_FreeValueRT(rt, frd->cb);
        JS_FreeContext(frd->ctx);
        js_free_rt(rt, frd);
    }
}

static void js_finrec_mark(JSRuntime *rt, JSValueConst val,
                           JS_MarkFunc *mark_func)
{
    JSFinalizationRegistryData *frd = JS_GetOpaque(val, JS_CLASS_FINALIZATION_REGISTRY);
    if (frd) {
        JS_MarkValue(rt, frd->cb, mark_func);
        mark_func(rt, &frd->ctx->header);
        struct list_head *el;
        list_for_each(el, &frd->entries) {
            JSFinRecEntry *fre = list_entry(el, JSFinRecEntry, link);
            JS_MarkValue(rt, fre->held_val, mark_func);
            JS_MarkValue(rt, fre->cb, mark_func);
            mark_func(rt, &fre->ctx->header);
        }
    }
}

static JSValue js_finrec_constructor(JSContext *ctx, JSValueConst new_target,
                                     int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(new_target))
        return js_throw_without_new(ctx);
    JSValueConst cb = argv[0];
    if (!JS_IsFunction(ctx, cb))
        return JS_ThrowTypeError(ctx, "First argument to FinalizationRegistry should be a function");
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
    frd->cb = js_dup(cb);
    JS_SetOpaqueInternal(obj, frd);
    return obj;
}

static JSValue js_finrec_register(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSFinalizationRegistryData *frd = JS_GetOpaque2(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!frd)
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

    JSFinRecEntry *fre = js_malloc(ctx, sizeof(*fre));
    if (!fre)
        return JS_EXCEPTION;
    fre->token = NULL;
    if (!JS_IsUndefined(token) && !js_finrec_set_token(ctx, frd, fre, token)) {
        js_free(ctx, fre);
        return JS_EXCEPTION;
    }
    fre->cb = js_dup(frd->cb);
    fre->ctx = JS_DupContext(frd->ctx);
    fre->target = target;
    fre->held_val = js_dup(held_val);
    list_add_tail(&fre->link, &frd->entries);
    fre->weak.kind = JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY;
    fre->weak.u.fin_rec_entry = fre;
    insert_weakref_record(target, &fre->weak);

    return JS_UNDEFINED;
}

static JSValue js_finrec_unregister(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    JSFinalizationRegistryData *frd = JS_GetOpaque2(ctx, this_val, JS_CLASS_FINALIZATION_REGISTRY);
    if (!frd)
        return JS_EXCEPTION;

    JSValueConst token = argv[0];
    if (!is_valid_weakref_target(token))
        return JS_ThrowTypeError(ctx, "unregister requires an object or a non-registered symbol as the unregistration token");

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
}

static const JSCFunctionListEntry js_finrec_proto_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_register], 2, js_finrec_register ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_unregister], 1, js_finrec_unregister ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "FinalizationRegistry", JS_PROP_CONFIGURABLE ),
};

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
    if (!JS_IsRegisteredClass(rt, JS_CLASS_FINALIZATION_REGISTRY)) {
        if (init_class_range(rt, js_finrec_class_def, JS_CLASS_FINALIZATION_REGISTRY,
                             countof(js_finrec_class_def)))
            return -1;
    }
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

static inline void js_watch_target(JSValueConst target, JSWeakRefRecord *wr, bool *is_watching)
{
    wr->kind = JS_WEAK_REF_KIND_HOST;
    wr->u.is_watching = is_watching;
    *is_watching = true;
    insert_weakref_record(target, wr);
}

static inline void js_unwatch_target(JSWeakRefRecord *wr)
{
    js_take_weak_ref(wr);
    *wr->u.is_watching = false;
}

/// An object some of whose own functions hold it. `own` is how many of its references are theirs.
typedef struct JSSelfHeld {
    struct list_head link;
    JSWeakRefRecord weak;
    JSObject *object;
    /// Only to compare: the layout when `own` was counted, and how many properties it had. One that nobody shares grows in place.
    const JSShape *shape;
    int prop_count;
    uint16_t own;
    uint8_t rounds;
    bool is_watching;
} JSSelfHeld;

typedef struct JSSelfHolder {
    JSVarRef *variable;
    int found;
} JSSelfHolder;

/// The captured variables that contain `p` and that functions hold which are the value of an own property of `p`, and of nothing else.
/// Returns how many there are, or -1 if there are more than `most`.
static int js_find_self_holders(JSObject *p, JSSelfHolder *holders, int most)
{
    JSShape *sh = p->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    int count = 0;

    for (int i = 0; i < sh->prop_count; i++) {
        if ((prs[i].flags & JS_PROP_TMASK) || !JS_IsObject(p->prop[i].u.value))
            continue;
        JSObject *f = JS_VALUE_GET_OBJ(p->prop[i].u.value);
        if (!js_class_has_bytecode(js_class_of(f)) || JS_REF_COUNT(f) != 1 || !f->u.func.var_refs)
            continue;
        for (int k = 0; k < f->u.func.function_bytecode->closure_var_count; k++) {
            JSVarRef *variable = f->u.func.var_refs[k];
            if (!variable || !JS_IsObject(*variable->pvalue) || JS_VALUE_GET_OBJ(*variable->pvalue) != p)
                continue;
            int at = count;
            while (at > 0 && holders[at - 1].variable != variable)
                at--;
            if (at > 0) {
                holders[at - 1].found++;
            } else {
                if (count == most)
                    return -1;
                holders[count++] = (JSSelfHolder){ variable, 1 };
            }
        }
    }
    return count;
}

enum { JS_SELF_HOLDERS = 64 };

static void js_drop_self_held(JSRuntime *rt, JSSelfHeld *entry)
{
    if (entry->is_watching)
        js_unwatch_target(&entry->weak);
    list_del(&entry->link);
    rt->self_held_count--;
    js_free_rt(rt, entry);
}

/// The fields of an object have been set by its class. If functions among them hold the object it is asked later whether anybody else does.
static no_inline void js_watch_self_held(JSContext *ctx, JSValueConst value)
{
    JSRuntime *rt = ctx->rt;
    JSSelfHolder holders[JS_SELF_HOLDERS];
    JSObject *p = JS_VALUE_GET_OBJ(value);
    int own;

    if (JS_VALUE_GET_TAG(value) != JS_TAG_OBJECT || js_class_of(p) != JS_CLASS_OBJECT || js_is_exotic(p))
        return;
    own = js_find_self_holders(p, holders, JS_SELF_HOLDERS);
    if (own <= 0)
        return;
    if (!list_empty(&rt->self_held)) {
        JSSelfHeld *last = list_entry(rt->self_held.prev, JSSelfHeld, link);
        if (last->is_watching && last->object == p) {
            last->own = own;
            last->shape = p->shape;
            last->prop_count = p->shape->prop_count;
            return;
        }
    }
    if (rt->self_held_count >= JS_SELF_HELD_MOST)
        js_drop_self_held(rt, list_entry(rt->self_held.next, JSSelfHeld, link));
    JSSelfHeld *entry = js_malloc_rt(rt, sizeof(*entry));
    if (!entry)
        return;
    entry->object = p;
    entry->shape = p->shape;
    entry->prop_count = p->shape->prop_count;
    entry->own = own;
    entry->rounds = 0;
    js_watch_target(value, &entry->weak, &entry->is_watching);
    list_add_tail(&entry->link, &rt->self_held);
    rt->self_held_count++;
    rt->self_held_new++;
}

/// Whether every reference to `p` is a closed variable that only own functions of `p` hold. Then nothing outside reaches any of them, and
/// with `lets_go` the variables are emptied, so that the last count of `p` is the one of the caller.
static bool js_is_self_held(JSObject *p, bool lets_go)
{
    JSSelfHolder holders[JS_SELF_HOLDERS];
    int count = js_find_self_holders(p, holders, JS_SELF_HOLDERS);

    if (lets_go) {
        for (int i = 0; i < count; i++) {
            holders[i].variable->value = JS_UNDEFINED;
            JS_REF_COUNT_DEC(p);
        }
        return true;
    }
    if (count <= 0 || count != JS_REF_COUNT(p))
        return false;
    for (int i = 0; i < count; i++)
        if (!holders[i].variable->is_detached || holders[i].found != JS_REF_COUNT(holders[i].variable))
            return false;
    return true;
}

/// Frees the objects that only their own functions hold. Machine code reads captured variables without a count of its own, so no script may
/// run meanwhile. An object is asked in the first eight rounds after its birth, in the 16th and in the 32nd. Then the collector has it.
/// Those that look dead wait until the list has been read, and each is asked right before its death: the finalizer of another one may have
/// taken it.
static no_inline void js_ask_self_held(JSRuntime *rt)
{
    struct list_head *el, *el1, waiting;

    rt->self_held_new = 0;
    if (rt->current_stack_frame || rt->gc_phase != JS_GC_PHASE_NONE || rt->asks_self_held)
        return;
    rt->asks_self_held = true;
    init_list_head(&waiting);
    list_for_each_safe(el, el1, &rt->self_held) {
        JSSelfHeld *entry = list_entry(el, JSSelfHeld, link);
        int rounds = ++entry->rounds;
        if (!entry->is_watching) {
            js_drop_self_held(rt, entry);
            continue;
        }
        if (rounds > 8 && rounds != 16 && rounds != 32)
            continue;
        if (rounds == 1 && (entry->shape != entry->object->shape || entry->prop_count != entry->object->shape->prop_count)) {
            JSSelfHolder holders[JS_SELF_HOLDERS];
            entry->own = max_int(0, js_find_self_holders(entry->object, holders, JS_SELF_HOLDERS));
        }
        if (JS_REF_COUNT(entry->object) > entry->own) {
            if (rounds == 32)
                js_drop_self_held(rt, entry);
            continue;
        }
        list_del(&entry->link);
        list_add_tail(&entry->link, &waiting);
    }
    while (!list_empty(&waiting)) {
        JSSelfHeld *entry = list_entry(waiting.next, JSSelfHeld, link);
        JSObject *p = entry->object;
        bool is_dead = entry->is_watching && js_is_self_held(p, false);
        js_drop_self_held(rt, entry);
        if (!is_dead)
            continue;
        JS_REF_COUNT_INC(p);
        js_is_self_held(p, true);
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, p));
    }
    rt->asks_self_held = false;
}

static void js_forget_self_held(JSRuntime *rt)
{
    while (!list_empty(&rt->self_held))
        js_drop_self_held(rt, list_entry(rt->self_held.next, JSSelfHeld, link));
}

/// A value that dies with a weak key can be a key itself, so only the outermost reset frees values.
static void js_free_dead_weak_values(JSRuntime *rt)
{
    JSWeakRefRecord *wr;

    rt->frees_dead_weak_values = true;
    while ((wr = rt->dead_weak_values) != NULL) {
        rt->dead_weak_values = wr->next_weak_ref;
        if (wr->kind == JS_WEAK_REF_KIND_MAP) {
            JSMapRecord *mr = wr->u.map_record;
            JS_FreeValueRT(rt, mr->value);
            js_free_rt(rt, mr);
        } else {
            js_finrec_free(rt, wr->u.fin_rec_entry);
        }
    }
    rt->frees_dead_weak_values = false;
}

static void reset_weak_ref(JSRuntime *rt, JSWeakRefRecord **first_weak_ref)
{
    JSWeakRefRecord *wr, *wr_next, **pwr;
    JSWeakRefData *wrd;
    JSMapRecord *mr;
    JSMapState *s;
    JSFinRecEntry *fre;

    /* first pass to remove the records from the WeakMap/WeakSet
       lists */
    pwr = first_weak_ref;
    while ((wr = *pwr) != NULL) {
        if (wr->kind == JS_WEAK_REF_KIND_HOST) {
            *wr->u.is_watching = false;
            js_take_weak_ref(wr);
            continue;
        }
        if (wr->kind == JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_TOKEN) {
            js_take_weak_ref(wr);
            js_finrec_forget_token(rt, wr->u.fin_rec_token);
            continue;
        }
        if (wr->kind == JS_WEAK_REF_KIND_WEAK_REF) {
            js_take_weak_ref(wr);
            wrd = wr->u.weak_ref_data;
            JS_SetOpaqueInternal(wrd->obj, &js_weakref_sentinel);
            js_free_rt(rt, wrd);
            continue;
        }
        pwr = &wr->next_weak_ref;
        switch(wr->kind) {
        case JS_WEAK_REF_KIND_MAP:
            mr = wr->u.map_record;
            s = mr->map;
            assert(s->is_weak);
            assert(!mr->empty); /* no iterator on WeakMap/WeakSet */
            map_unlink_record(s, mr);
            list_del(&mr->link);
            s->record_count--;
            break;
        case JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY:
            fre = wr->u.fin_rec_entry;
            list_del(&fre->link);
            js_finrec_drop_token(rt, fre);
            break;
        default:
            abort();
        }
    }

    /* second pass to free the values to avoid modifying the weak
       reference list while traversing it. */
    JSWeakRefRecord *dead = NULL, **last = &dead;
    for(wr = *first_weak_ref; wr != NULL; wr = wr_next) {
        wr_next = wr->next_weak_ref;
        switch(wr->kind) {
        case JS_WEAK_REF_KIND_MAP:
            break;
        case JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY: {
            fre = wr->u.fin_rec_entry;
            /**
             * During the GC sweep phase the held object might be
             * collected first (free_mark set). Also skip if the
             * callback, held value or context are part of a cycle
             * being collected (header.mark is set for objects on
             * tmp_obj_list during gc_free_cycles).
             */
            bool enqueue = !rt->in_free && !JS_GC_MARK(fre->ctx);
            if (enqueue && JS_IsObject(fre->held_val)) {
                JSObject *p = JS_VALUE_GET_OBJ(fre->held_val);
                if (p->free_mark || JS_GC_MARK(p))
                    enqueue = false;
            }
            if (enqueue && JS_IsSymbol(fre->held_val) && js_is_dying_symbol(fre->held_val))
                enqueue = false;
            if (enqueue && JS_IsObject(fre->cb)) {
                JSObject *p = JS_VALUE_GET_OBJ(fre->cb);
                if (p->free_mark || JS_GC_MARK(p))
                    enqueue = false;
            }
            if (enqueue) {
                JSValueConst args[2];
                args[0] = fre->cb;
                args[1] = fre->held_val;
                js_try_enqueue_job(fre->ctx, js_finrec_job, 2, args, JS_UNDEFINED);
            }
            break;
        }
        default:
            abort();
        }
        *last = wr;
        last = &wr->next_weak_ref;
    }
    *last = rt->dead_weak_values;
    rt->dead_weak_values = dead;
    if (!rt->frees_dead_weak_values)
        js_free_dead_weak_values(rt);

    *first_weak_ref = NULL; /* fail safe */
}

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

static void insert_weakref_record(JSValueConst target,
                                  struct JSWeakRefRecord *wr)
{
    js_put_weak_ref(get_first_weak_ref(target), wr);
}

