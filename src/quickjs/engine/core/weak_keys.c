/// The keys of weak maps and sets on this core: the list of weak references of an object or a symbol, and what stands for a symbol that is a key. Doors of 4.G1.9 for `library/map.c`,
/// `library/weak.c` and the host. The new core has WeakMapImpl and weak handles in their place.

static inline void js_take_weak_ref(JSWeakRefRecord *wr)
{
    *wr->weak_link = wr->next_weak_ref;
    if (wr->next_weak_ref)
        wr->next_weak_ref->weak_link = wr->weak_link;
}

static inline void js_put_weak_ref(JSWeakRefRecord **first, JSWeakRefRecord *wr)
{
    wr->next_weak_ref = *first;
    if (*first)
        (*first)->weak_link = &wr->next_weak_ref;
    wr->weak_link = first;
    *first = wr;
}

static JSWeakRefRecord **get_first_weak_ref(JSValueConst key)
{
        switch (JS_VALUE_GET_TAG(key)) {
        case JS_TAG_OBJECT:
            {
                JSObject *p = JS_VALUE_GET_OBJ(key);
                return &p->first_weak_ref;
            }
            break;
        case JS_TAG_SYMBOL:
            {
                JSAtomStruct *p = JS_VALUE_GET_PTR(key);
                JSKeySymbol *of_symbol = js_key_symbol_of(p);
                return of_symbol ? &of_symbol->weak.next_weak_ref : &p->first_weak_ref;
            }
            break;
        default:
            abort();
        }
        return NULL;
}

static inline JSKeySymbol *js_key_symbol_of(const JSString *symbol)
{
#ifdef LOKMA_JSVALUE64
    if (symbol->atom_type == JS_ATOM_TYPE_GLOBAL_SYMBOL)
        return NULL;
#endif
    JSWeakRefRecord *wr = symbol->first_weak_ref;

    return wr && wr->kind == JS_WEAK_REF_KIND_KEY_SYMBOL ? container_of(wr, JSKeySymbol, weak) : NULL;
}

static void js_free_key_symbol(JSRuntime *rt, JSKeySymbol *key)
{
    js_take_weak_ref(&key->weak);
    remove_gc_object(&key->header);
    js_free_rt(rt, key);
    rt->key_symbol_count--;
}

/// The collector has found that only garbage holds this symbol, itself included. Lets go of the values that maps have for it. What stands for the
/// symbol keeps its mark and goes with it, before the collection ends.
static void js_end_key_symbol(JSRuntime *rt, JSKeySymbol *key)
{
    JSValue symbol = js_dup(JS_MKPTR(JS_TAG_SYMBOL, key->symbol));

    list_del(&key->header.link);
    list_add_tail(&key->header.link, &rt->gc_zero_ref_count_list);
    key->entries = 0;
    reset_weak_ref(rt, &key->weak.next_weak_ref);
    JS_FreeValueRT(rt, symbol);
}

/// Whether the collection that runs has found that only garbage holds this symbol.
static inline bool js_is_dying_symbol(JSValueConst symbol)
{
    JSKeySymbol *key = js_key_symbol_of(JS_VALUE_GET_STRING(symbol));

    return key && JS_GC_MARK(key);
}

/// Whether the key is a symbol that lives as long as the runtime, like `Symbol.iterator`. What a map has for it lives as long as the map, so the map
/// marks it. The class of the maps learns to do so with the first such key.
static inline bool js_is_lasting_key(JSValueConst key)
{
    return JS_VALUE_GET_TAG(key) == JS_TAG_SYMBOL && __JS_AtomIsConst(JS_VALUE_GET_STRING(key)->hash_next);
}

/// Counts one more record of a weak map with this symbol as its key. Returns where the list for it begins, NULL without memory.
static no_inline JSWeakRefRecord **js_enter_key_symbol(JSRuntime *rt, JSValueConst value)
{
    JSString *symbol = JS_VALUE_GET_STRING(value);
    JSKeySymbol *key = js_key_symbol_of(symbol);

    if (js_is_lasting_key(value)) {
        rt->class_array[JS_CLASS_WEAKMAP].gc_mark = js_map_mark;
        return &symbol->first_weak_ref;
    }
    if (!key) {
        key = js_malloc_rt(rt, sizeof(*key));
        if (!key)
            return NULL;
        JS_REF_COUNT(key) = 1;
        add_gc_object(rt, &key->header, JS_GC_OBJ_TYPE_KEY_SYMBOL);
        key->symbol = symbol;
        key->entries = 0;
        key->counted_in = 0;
        key->weak.kind = JS_WEAK_REF_KIND_KEY_SYMBOL;
        js_put_weak_ref(&symbol->first_weak_ref, &key->weak);
        rt->key_symbol_count++;
    }
    key->entries++;
    return &key->weak.next_weak_ref;
}

static no_inline void js_leave_key_symbol(JSRuntime *rt, JSValueConst symbol)
{
    if (js_is_lasting_key(symbol))
        return;
    JSKeySymbol *key = js_key_symbol_of(JS_VALUE_GET_STRING(symbol));
    if (--key->entries == 0)
        js_free_key_symbol(rt, key);
}

/// Puts the record of a weak map, which has its key already, into the list of that key. False without memory.
static inline bool js_enter_key(JSRuntime *rt, JSMapRecord *mr)
{
    JSWeakRefRecord *wr = js_weak_ref_of(mr), **first;

    if (likely(JS_VALUE_GET_TAG(WriteBarrier_get(&mr->key)) == JS_TAG_OBJECT))
        first = &JS_VALUE_GET_OBJ(WriteBarrier_get(&mr->key))->first_weak_ref;
    else if (!(first = js_enter_key_symbol(rt, WriteBarrier_get(&mr->key))))
        return false;
    wr->kind = JS_WEAK_REF_KIND_MAP;
    wr->u.map_record = mr;
    js_put_weak_ref(first, wr);
    return true;
}

/// Takes the record of a weak map out of the list of its key.
static inline void js_leave_key(JSRuntime *rt, JSMapRecord *mr)
{
    js_take_weak_ref(js_weak_ref_of(mr));
    if (unlikely(JS_VALUE_GET_TAG(WriteBarrier_get(&mr->key)) == JS_TAG_SYMBOL))
        js_leave_key_symbol(rt, WriteBarrier_get(&mr->key));
}

/// A field of a record that names a key: nobody protects the key for it, and the key takes the record out of the map when it goes. So it counts nothing and has no barrier, as
/// WriteBarrier::setWithoutWriteBarrier() in WeakMapImpl.
JS_DOOR void js_weak_key_set(JSMapRecord *mr, JSValueConst key) { mr->key.value = unsafe_unconst(key); }

/// For the host: waits for the death of `target` with a record that is in no map. `*record` is NULL from then on, and `owned`, which the record holds, goes. Stops the program without memory.
/// `map` is the host's memory and stays where it is.
JS_DOOR_FAR void js_weak_record_begin(JSRuntime *rt, JSMapState *map, JSMapRecord **record, JSValueConst target, JSValue owned)
{
    JSMapRecord *mr = js_mallocz_rt(rt, sizeof(JSWeakMapRecord));
    if (!mr)
        abort();
    map->is_weak = true;
    map->hash_table = record;
    map->hash_size = 1;
    map->record_count = 1;
    init_list_head(&map->records);
    mr->ref_count = 1;
    mr->map = map;
    js_weak_key_set(mr, target);
    mr->value.value = owned;
    list_add_tail(&mr->link, &map->records);
    *record = mr;
    if (!js_enter_key(rt, mr))
        abort();
}
/// What the record of js_weak_record_begin() holds from now on, where it held undefined.
JS_DOOR void js_weak_record_hold(JSMapRecord *record, JSValue owned) { record->value.value = owned; }

