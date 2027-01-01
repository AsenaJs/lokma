
/// What happens on this core when the target of a weak reference dies, and the search for objects that only their own functions hold, which only a core that counts needs.
/// Doors of 4.G1.9; they stand behind `library/weak.c`, whose records they take apart.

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
        for (int k = 0; k < js_code_captured_count(js_object_code(f)); k++) {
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
            WriteBarrier_destroy(rt, &mr->value);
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
            assert(!mr->empty);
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

    JSWeakRefRecord *dead = NULL, **last = &dead;
    for(wr = *first_weak_ref; wr != NULL; wr = wr_next) {
        wr_next = wr->next_weak_ref;
        switch(wr->kind) {
        case JS_WEAK_REF_KIND_MAP:
            break;
        case JS_WEAK_REF_KIND_FINALIZATION_REGISTRY_ENTRY: {
            fre = wr->u.fin_rec_entry;
            bool enqueue = !rt->in_free && !JS_GC_MARK(fre->ctx);
            JSValueConst held_val = WriteBarrier_get(&fre->held_val), cb = WriteBarrier_get(&fre->cb);
            if (enqueue && JS_IsObject(held_val)) {
                JSObject *p = JS_VALUE_GET_OBJ(held_val);
                if (p->free_mark || JS_GC_MARK(p))
                    enqueue = false;
            }
            if (enqueue && JS_IsSymbol(held_val) && js_is_dying_symbol(held_val))
                enqueue = false;
            if (enqueue && JS_IsObject(cb)) {
                JSObject *p = JS_VALUE_GET_OBJ(cb);
                if (p->free_mark || JS_GC_MARK(p))
                    enqueue = false;
            }
            if (enqueue) {
                JSValueConst args[2];
                args[0] = cb;
                args[1] = held_val;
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

    *first_weak_ref = NULL;
}

static void insert_weakref_record(JSValueConst target,
                                  struct JSWeakRefRecord *wr)
{
    js_put_weak_ref(get_first_weak_ref(target), wr);
}
