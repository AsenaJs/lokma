/* Shape support */

static inline size_t get_shape_size(size_t hash_size, size_t prop_size)
{
    return hash_size * sizeof(uint32_t) + sizeof(JSShape) +
        prop_size * sizeof(JSShapeProperty);
}

static inline JSShape *get_shape_from_alloc(void *sh_alloc, size_t hash_size)
{
    (void)hash_size;
    return (JSShape *)sh_alloc; /* shape sits at the allocation start */
}

// buckets are prop_hash_end(sh)[-h - 1] for h in [0, prop_hash_mask]
static inline uint32_t *prop_hash_end(JSShape *sh)
{
    return sh->hash_table + sh->prop_hash_mask + 1;
}

/* the JSShapeProperty array */
static inline JSShapeProperty *get_shape_prop(JSShape *sh)
{
    return (JSShapeProperty *)(void *)(sh->hash_table + sh->prop_hash_mask + 1);
}

static inline void *get_alloc_from_shape(JSShape *sh)
{
    return sh; /* shape sits at the allocation start */
}

static int init_shape_hash(JSRuntime *rt)
{
    rt->shape_hash_bits = 6;   /* 64 shapes */
    rt->shape_hash_size = 1 << rt->shape_hash_bits;
    rt->shape_hash_count = 0;
    rt->shape_hash = js_mallocz_rt(rt, sizeof(rt->shape_hash[0]) *
                                   rt->shape_hash_size);
    if (!rt->shape_hash)
        return -1;
    return 0;
}

// Scripts choose the atoms: integers below 2**31 are atoms as they are.
// Without |seed|, the integers that share a bucket in a table of a given
// size can be computed ahead of time.
static uintptr_t hash_atom(JSAtom atom, uintptr_t mask, uint32_t seed)
{
    int shift = 1 + clz_uintptr(mask+1);
    return hash_uintptr(atom ^ seed) >> shift;
}

// The hash of a shape is the hash of its prototype followed by one step
// per property. Scripts choose the properties, so the step multiplies by
// numbers that they do not know: they cannot compute properties that end
// up in the same bucket, or a property that undoes what an earlier one
// did to the hash.
/// A name that nobody holds any more gives its number to the next new one. So its text is in the hash as well: a shape with a name of its own would else look
/// like the one before it. The number stays in it, because a shape whose names nobody holds in between is not worth keeping: its next object grows in place.
static uint32_t shape_hash(JSRuntime *rt, uint32_t h, JSAtom atom,
                           int prop_flags)
{
    uint64_t x;

#ifdef LOKMA_SHARES_NAMES
    if (!__JS_AtomIsTaggedInt(atom) && atom >= JS_ATOM_END)
#else
    if (!__JS_AtomIsTaggedInt(atom))
#endif
        atom ^= rt->atom_array[atom]->hash * 0x9e3779b1u;
    x = atom | (uint64_t)h << 32;
    x *= rt->shape_hash_mul[0];
    x ^= x >> 32;
    x += prop_flags;
    x *= rt->shape_hash_mul[1];
    return x >> 32;
}

/* truncate the shape hash to 'hash_bits' bits */
static uint32_t get_shape_hash(uint32_t h, int hash_bits)
{
    return h >> (32 - hash_bits);
}

static uint32_t shape_initial_hash(JSObject *proto)
{
    uint32_t h;
    h = hash32(1 + (uintptr_t)proto);
    if (sizeof(proto) > 4)
        h = hash32(h + ((uint64_t)(uintptr_t)proto >> 32));
    return h;
}

static int resize_shape_hash(JSRuntime *rt, int new_shape_hash_bits)
{
    int new_shape_hash_size, i;
    uint32_t h;
    JSShape **new_shape_hash, *sh, *sh_next;

    new_shape_hash_size = 1 << new_shape_hash_bits;
    new_shape_hash = js_mallocz_rt(rt, sizeof(rt->shape_hash[0]) *
                                   new_shape_hash_size);
    if (!new_shape_hash)
        return -1;
    for(i = 0; i < rt->shape_hash_size; i++) {
        for(sh = rt->shape_hash[i]; sh != NULL; sh = sh_next) {
            sh_next = sh->shape_hash_next;
            h = get_shape_hash(sh->hash, new_shape_hash_bits);
            sh->shape_hash_next = new_shape_hash[h];
            new_shape_hash[h] = sh;
        }
    }
    js_free_rt(rt, rt->shape_hash);
    rt->shape_hash_bits = new_shape_hash_bits;
    rt->shape_hash_size = new_shape_hash_size;
    rt->shape_hash = new_shape_hash;
    return 0;
}

static void js_shape_hash_link(JSRuntime *rt, JSShape *sh)
{
    uint32_t h;
    assert(!sh->is_watched);
    h = get_shape_hash(sh->hash, rt->shape_hash_bits);
    sh->shape_hash_next = rt->shape_hash[h];
    rt->shape_hash[h] = sh;
    rt->shape_hash_count++;
}

static void js_shape_hash_unlink(JSRuntime *rt, JSShape *sh)
{
    uint32_t h;
    JSShape **psh;

    h = get_shape_hash(sh->hash, rt->shape_hash_bits);
    psh = &rt->shape_hash[h];
    while (*psh != sh)
        psh = &(*psh)->shape_hash_next;
    *psh = sh->shape_hash_next;
    rt->shape_hash_count--;
}

/// `next_shape` is the shape that the last added property led to, `prev_shape` the way back. Neither holds a reference:
/// a shape that is freed, moved or changed leaves both links. An empty shape has no way back and counts its births there.
static void js_shape_leave_links(JSShape *sh)
{
    if (sh->next_shape) {
        sh->next_shape->prev_shape = NULL;
        sh->next_shape = NULL;
    }
    if (sh->prop_count != 0 && sh->prev_shape)
        sh->prev_shape->next_shape = NULL;
    sh->prev_shape = NULL;
}

static void js_shape_link(JSShape *sh, JSShape *next)
{
    if (sh->next_shape == next)
        return;
    if (sh->next_shape)
        sh->next_shape->prev_shape = NULL;
    if (next->prev_shape)
        next->prev_shape->next_shape = NULL;
    sh->next_shape = next;
    next->prev_shape = sh;
}

/// The pair of places where the hash of a shape stands since it was made.
static inline uint32_t *js_seen_places(JSShapeHistory *history, uint32_t hash)
{
    return &history->seen[hash % (JS_KEPT_SHAPES / 2) * 2];
}

/// NULL without memory.
static no_inline JSShapeHistory *js_new_shape_history(JSRuntime *rt)
{
    return rt->shape_history = js_mallocz_rt(rt, sizeof(JSShapeHistory));
}

/// Whether a shape with this hash was made not long ago. Writes nothing down.
static inline bool js_shape_was_seen(JSRuntime *rt, uint32_t hash)
{
    const uint32_t *seen;

    if (!rt->shape_history)
        return false;
    seen = js_seen_places(rt->shape_history, hash);
    return seen[0] == hash || seen[1] == hash;
}

/// Whether a shape with this hash was made before. One that a program makes only once is not worth keeping. The last hash takes the first place of its pair, and
/// the one that it pushes out takes the second by the throw of a coin. Without the coin a class whose steps share a pair could push out each of them at every
/// birth, and none would ever be kept. So each is still there at some birth, however many there are.
static bool js_shape_comes_again(JSRuntime *rt, uint32_t hash)
{
    uint32_t *seen;

    if (!rt->keeps_shapes || (!rt->shape_history && !js_new_shape_history(rt)))
        return false;
    if (js_shape_was_seen(rt, hash))
        return true;
    seen = js_seen_places(rt->shape_history, hash);
    rt->seen_coin = rt->seen_coin * 1664525 + 1013904223;
    if (rt->seen_coin >> 31)
        seen[1] = seen[0];
    seen[0] = hash;
    return false;
}

/// Holds a new shape for a while, so that the next object that is built the same way finds it. The collector drops them all.
static void js_keep_shape(JSRuntime *rt, JSShape *sh)
{
    JSShape **slot, *old;

    if (!rt->shape_history && !js_new_shape_history(rt))
        return;
    slot = &rt->shape_history->kept[rt->kept_shape_index++ % JS_KEPT_SHAPES];
    old = *slot;
    JS_REF_COUNT_INC(sh);
    *slot = sh;
    js_free_shape_null(rt, old);
}

static void js_drop_kept_shapes(JSRuntime *rt)
{
    t2_forget(rt, false);
    if (rt->json_memory)
        rt->forget_json(rt);
    if (!rt->shape_history)
        return;
    for (int i = 0; i < JS_KEPT_SHAPES; i++) {
        JSShape *sh = rt->shape_history->kept[i];
        rt->shape_history->kept[i] = NULL;
        js_free_shape_null(rt, sh);
    }
}

/* create a new empty shape with prototype 'proto'. It is not hashed */
static inline JSShape *js_new_shape_nohash(JSContext *ctx, JSObject *proto,
                                           int hash_size, int prop_size)
{
    JSRuntime *rt = ctx->rt;
    void *sh_alloc;
    JSShape *sh;

    sh_alloc = js_malloc(ctx, get_shape_size(hash_size, prop_size));
    if (!sh_alloc)
        return NULL;
    sh = get_shape_from_alloc(sh_alloc, hash_size);
    JS_REF_COUNT(sh) = 1;
    add_gc_object(rt, &sh->header, JS_GC_OBJ_TYPE_SHAPE);
    if (proto) {
        js_dup(JS_MKPTR(JS_TAG_OBJECT, proto));
        proto->is_prototype = true;
    }
    sh->proto = proto;
    // prop_hash_end() depends on prop_hash_mask
    sh->prop_hash_mask = hash_size - 1;
    memset(prop_hash_end(sh) - hash_size, 0, sizeof(prop_hash_end(sh)[0]) *
           hash_size);
    sh->prop_size = prop_size;
    sh->prop_count = 0;
    sh->deleted_prop_count = 0;
    sh->room = 0;
    sh->answers_names = 0;
    sh->is_watched = 0;
    sh->has_other_kinds = 0;
    sh->is_hashed = false;
    sh->prop_hash_seed = rt->prop_hash_seed;
    sh->next_shape = NULL;
    sh->prev_shape = NULL;
    return sh;
}

/* create a new empty shape with prototype 'proto' */
static no_inline JSShape *js_new_shape2(JSContext *ctx, JSObject *proto,
                                        int hash_size, int prop_size)
{
    JSRuntime *rt = ctx->rt;
    JSShape *sh;

    /* resize the shape hash table if necessary */
    if (2 * (rt->shape_hash_count + 1) > rt->shape_hash_size) {
        resize_shape_hash(rt, rt->shape_hash_bits + 1);
    }

    sh = js_new_shape_nohash(ctx, proto, hash_size, prop_size);
    if (!sh)
        return NULL;

    /* insert in the hash table */
    sh->hash = shape_initial_hash(proto);
    sh->is_hashed = true;
    js_shape_hash_link(ctx->rt, sh);
    return sh;
}

static JSShape *js_new_shape(JSContext *ctx, JSObject *proto)
{
    return js_new_shape2(ctx, proto, JS_PROP_INITIAL_HASH_SIZE,
                         JS_PROP_INITIAL_SIZE);
}

static JSObject *object_or_null(JSValueConst val)
{
    if (JS_TAG_OBJECT == JS_VALUE_GET_TAG(val))
        return JS_VALUE_GET_OBJ(val);
    return NULL;
}

static int add_shape_property(JSContext *ctx, JSShape **psh,
                              JSObject *p, JSAtom atom, int prop_flags);

static JSShape *js_new_shape_with2(JSContext *ctx, JSObject *proto,
                                   int prop_count, const JSShapeProperty props[]) {
    JSShape *sh;
    int i;

    sh = js_new_shape2(ctx, proto, JS_PROP_INITIAL_HASH_SIZE, prop_count);
    if (sh)
        for (i = 0; i < prop_count; i++)
            if (add_shape_property(ctx, &sh, NULL, props[i].atom, props[i].flags))
                goto fail;
    return sh;
fail:
    js_free_shape(ctx->rt, sh);
    return NULL;
}

static int js_new_shape_with(JSContext *ctx, JSShape **psh, JSValueConst proto,
                              int prop_count, const JSShapeProperty props[]) {
    *psh = js_new_shape_with2(ctx, object_or_null(proto), prop_count, props);
    if (*psh)
        return 0;
    return -1;
}

/// Up to so many properties that the shape of an object has room for at its birth stand in the block of the object, behind it.
/// They stay there until the object needs more. So `p->prop` is either that place or a block of its own, never the beginning of
/// a block that somebody else may free: js_resize_props() and free_object() are the only ones that give it back.
#define JS_PROPS_INSIDE_MAX 8

#ifdef NDEBUG
#define JS_PROPS_AT sizeof(JSObject)
#else
/// A header that no block has, so that js_free() and js_realloc() of such properties stop.
#define JS_PROPS_AT (sizeof(JSObject) + sizeof(JSMallocBlockHeader))
#endif

static inline JSProperty *js_props_inside(JSObject *p)
{
    JSProperty *props = (JSProperty *)((uint8_t *)p + JS_PROPS_AT);
#ifndef NDEBUG
    js_rc(props)->block_size_idx = JS_NOT_A_BLOCK;
#endif
    return props;
}

/// In a debug build the place asked for is also where the block behind that of the object can begin, in a start page, so the head in front
/// of it has to say that it is none.
static inline bool js_props_are_inside(const JSObject *p)
{
    bool here = (const uint8_t *)p->prop == (const uint8_t *)p + JS_PROPS_AT;
#ifndef NDEBUG
    return here && js_rc(p->prop)->block_size_idx == JS_NOT_A_BLOCK;
#else
    return here;
#endif
}

/* The shape is cloned. The new shape is not inserted in the shape
   hash table */
static JSShape *js_clone_shape(JSContext *ctx, JSShape *sh1)
{
    JSShape *sh;
    void *sh_alloc, *sh_alloc1;
    size_t size;
    JSShapeProperty *pr;
    uint32_t i, hash_size;

    hash_size = sh1->prop_hash_mask + 1;
    size = get_shape_size(hash_size, sh1->prop_size);
    sh_alloc = js_malloc(ctx, size);
    if (!sh_alloc)
        return NULL;
    sh_alloc1 = get_alloc_from_shape(sh1);
    memcpy(sh_alloc, sh_alloc1, size);
    sh = get_shape_from_alloc(sh_alloc, hash_size);
    JS_REF_COUNT(sh) = 1;
    add_gc_object(ctx->rt, &sh->header, JS_GC_OBJ_TYPE_SHAPE);
    sh->is_hashed = false;
    sh->next_shape = NULL;
    sh->prev_shape = NULL;
    if (sh->proto) {
        js_dup(JS_MKPTR(JS_TAG_OBJECT, sh->proto));
    }
    for(i = 0, pr = get_shape_prop(sh); i < sh->prop_count; i++, pr++) {
        JS_DupAtom(ctx, pr->atom);
    }
    return sh;
}

static JSShape *js_dup_shape(JSShape *sh)
{
    JS_REF_COUNT_INC(sh);
    return sh;
}

static struct JSCopiedShape *js_copied_shape(JSRuntime *rt, const JSShape *sh)
{
    return &rt->copied_shapes[(uint32_t)((uintptr_t)sh >> 4) * 0x9e3779b1u >> 26];
}

/// Takes out what is known of a shape that was a copy, before it goes or moves.
static struct JSCopiedShape js_take_copied_shape(JSRuntime *rt, const JSShape *sh)
{
    struct JSCopiedShape *c = js_copied_shape(rt, sh), known = *c;

    if (likely(known.shape != sh))
        return (struct JSCopiedShape){ 0 };
    c->shape = NULL;
    return known;
}

/// What dies with the prototype of a layout is not counted as forgotten, however deep that goes: a body can hang there that nobody makes again.
static void js_free_shape0(JSRuntime *rt, JSShape *sh)
{
    uint32_t i;
    JSShapeProperty *pr;
    bool forgets = rt->forgets;

    assert(JS_REF_COUNT(sh) == 0);
    if (sh->prop_count >= JS_SHAPE_PROPERTIES_FOR_EACH)
        js_take_copied_shape(rt, sh);
    js_shape_leave_links(sh);
    if (sh->is_hashed)
        js_shape_hash_unlink(rt, sh);
    if (unlikely(forgets))
        rt->forgotten += get_shape_size(sh->prop_hash_mask + 1, sh->prop_size);
    if (sh->proto != NULL) {
        rt->forgets = false;
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, sh->proto));
        rt->forgets = forgets;
    }
    pr = get_shape_prop(sh);
    for(i = 0; i < sh->prop_count; i++) {
        JS_FreeAtomRT(rt, pr->atom);
        pr++;
    }
    remove_gc_object(&sh->header);
    js_free_rt(rt, get_alloc_from_shape(sh));
}

static void js_free_shape(JSRuntime *rt, JSShape *sh)
{
    if (unlikely(JS_REF_COUNT_DEC(sh) <= 0)) {
        js_free_shape0(rt, sh);
    }
}

static void js_free_shape_null(JSRuntime *rt, JSShape *sh)
{
    if (sh)
        js_free_shape(rt, sh);
}

/// Room for the properties of `new_size`, those that `old_size` has room for are kept. NULL without memory, then nothing changes.
static JSProperty *js_resize_props(JSContext *ctx, JSObject *p, uint32_t old_size, uint32_t new_size)
{
    JSProperty *props;

    if (!js_props_are_inside(p))
        return js_realloc(ctx, p->prop, sizeof(JSProperty) * new_size);
    if (new_size <= old_size)
        return p->prop;
    props = js_malloc(ctx, sizeof(JSProperty) * new_size);
    if (likely(props))
        memcpy(props, p->prop, sizeof(JSProperty) * old_size);
    return props;
}

/* make space to hold at least 'count' properties */
static no_inline int resize_properties(JSContext *ctx, JSShape **psh,
                                       JSObject *p, uint32_t count)
{
    JSShape *sh;
    uint32_t new_size, new_hash_size, new_hash_mask, i;
    JSShapeProperty *pr;
    void *sh_alloc;
    intptr_t h;
    struct JSCopiedShape copied;

    sh = *psh;
    js_shape_leave_links(sh);
    copied = js_take_copied_shape(ctx->rt, sh);
    new_size = max_int(count, sh->prop_size * 3 / 2);
    /* Reallocate prop array first to avoid crash or size inconsistency
       in case of memory allocation failure */
    if (p) {
        JSProperty *new_prop;
        new_prop = js_resize_props(ctx, p, sh->prop_size, new_size);
        if (unlikely(!new_prop))
            return -1;
        p->prop = new_prop;
    }
    new_hash_size = sh->prop_hash_mask + 1;
    while (new_hash_size < new_size)
        new_hash_size = 2 * new_hash_size;
    if (new_hash_size != (sh->prop_hash_mask + 1)) {
        JSShape *old_sh;
        /* resize the hash table and the properties */
        old_sh = sh;
        sh_alloc = js_malloc(ctx, get_shape_size(new_hash_size, new_size));
        if (!sh_alloc)
            return -1;
        sh = get_shape_from_alloc(sh_alloc, new_hash_size);
        list_del(&old_sh->header.link);
        memcpy(sh, old_sh, sizeof(JSShape));
        JS_GC_AGE(sh) = 0;
        JS_GC_IN_SET(sh) = 0;
        list_add_tail(&sh->header.link, &ctx->rt->gc_obj_list);
        // memcpy() doesn't copy the block header
        JS_REF_COUNT(sh) = JS_REF_COUNT(old_sh);
        JS_GC_TYPE(sh) = JS_GC_TYPE(old_sh);
        JS_GC_MARK(sh) = JS_GC_MARK(old_sh);
        new_hash_mask = new_hash_size - 1;
        sh->prop_hash_mask = new_hash_mask;
        memcpy(get_shape_prop(sh), get_shape_prop(old_sh),
               sizeof(JSShapeProperty) * old_sh->prop_count);
        memset(prop_hash_end(sh) - new_hash_size, 0,
               sizeof(prop_hash_end(sh)[0]) * new_hash_size);
        for(i = 0, pr = get_shape_prop(sh); i < sh->prop_count; i++, pr++) {
            if (pr->atom != JS_ATOM_NULL) {
                h = hash_atom(pr->atom, new_hash_mask, sh->prop_hash_seed);
                pr->hash_next = prop_hash_end(sh)[-h - 1];
                prop_hash_end(sh)[-h - 1] = i + 1;
            }
        }
        js_free(ctx, get_alloc_from_shape(old_sh));
    } else {
        /* only resize the properties */
        list_del(&sh->header.link);
        sh_alloc = js_realloc(ctx, get_alloc_from_shape(sh),
                              get_shape_size(new_hash_size, new_size));
        if (unlikely(!sh_alloc)) {
            /* insert again in the GC list */
            JS_GC_AGE(sh) = 0;
            JS_GC_IN_SET(sh) = 0;
            list_add_tail(&sh->header.link, &ctx->rt->gc_obj_list);
            return -1;
        }
        sh = get_shape_from_alloc(sh_alloc, new_hash_size);
        JS_GC_AGE(sh) = 0;
        JS_GC_IN_SET(sh) = 0;
        list_add_tail(&sh->header.link, &ctx->rt->gc_obj_list);
    }
    if (unlikely(copied.shape)) {
        copied.shape = sh;
        *js_copied_shape(ctx->rt, sh) = copied;
    }
    *psh = sh;
    sh->prop_size = new_size;
    return 0;
}

/// Removes the deleted properties. Without memory they stay, which no script sees.
static void compact_properties(JSContext *ctx, JSObject *p)
{
    JSShape *sh, *old_sh;
    void *sh_alloc;
    intptr_t h;
    uint32_t new_hash_size, i, j, new_hash_mask, new_size;
    JSShapeProperty *old_pr, *pr;
    JSProperty *prop, *new_prop;

    sh = p->shape;
    assert(!sh->is_hashed);
    js_shape_leave_links(sh);
    js_take_copied_shape(ctx->rt, sh);

    new_size = max_int(JS_PROP_INITIAL_SIZE,
                       sh->prop_count - sh->deleted_prop_count);
    assert(new_size <= sh->prop_size);

    new_hash_size = sh->prop_hash_mask + 1;
    while ((new_hash_size / 2) >= new_size)
        new_hash_size = new_hash_size / 2;
    new_hash_mask = new_hash_size - 1;

    /* resize the hash table and the properties */
    old_sh = sh;
    sh_alloc = js_malloc_rt(ctx->rt, get_shape_size(new_hash_size, new_size));
    if (!sh_alloc)
        return;
    sh = get_shape_from_alloc(sh_alloc, new_hash_size);
    list_del(&old_sh->header.link);
    memcpy(sh, old_sh, sizeof(JSShape));
    JS_GC_AGE(sh) = 0;
    JS_GC_IN_SET(sh) = 0;
    list_add_tail(&sh->header.link, &ctx->rt->gc_obj_list);
    // memcpy() doesn't copy the block header
    JS_REF_COUNT(sh) = JS_REF_COUNT(old_sh);
    JS_GC_TYPE(sh) = JS_GC_TYPE(old_sh);
    JS_GC_MARK(sh) = JS_GC_MARK(old_sh);

    // prop_hash_end() and get_shape_prop() depend on prop_hash_mask
    sh->prop_hash_mask = new_hash_mask;
    memset(prop_hash_end(sh) - new_hash_size, 0,
           sizeof(prop_hash_end(sh)[0]) * new_hash_size);

    j = 0;
    old_pr = get_shape_prop(old_sh);
    pr = get_shape_prop(sh);
    prop = p->prop;
    for(i = 0; i < sh->prop_count; i++) {
        if (old_pr->atom != JS_ATOM_NULL) {
            pr->atom = old_pr->atom;
            pr->flags = old_pr->flags;
            h = hash_atom(old_pr->atom, new_hash_mask, sh->prop_hash_seed);
            pr->hash_next = prop_hash_end(sh)[-h - 1];
            prop_hash_end(sh)[-h - 1] = j + 1;
            prop[j] = prop[i];
            j++;
            pr++;
        }
        old_pr++;
    }
    assert(j == (sh->prop_count - sh->deleted_prop_count));
    sh->prop_hash_mask = new_hash_mask;
    sh->prop_size = new_size;
    sh->deleted_prop_count = 0;
    sh->prop_count = j;

    p->shape = sh;
    js_free(ctx, get_alloc_from_shape(old_sh));

    /* reduce the size of the object properties */
    new_prop = js_props_are_inside(p) ? NULL : js_realloc_rt(ctx->rt, p->prop, sizeof(JSProperty) * new_size);
    if (new_prop)
        p->prop = new_prop;
}

static int add_shape_property(JSContext *ctx, JSShape **psh,
                              JSObject *p, JSAtom atom, int prop_flags)
{
    JSRuntime *rt = ctx->rt;
    JSShape *sh = *psh;
    JSShapeProperty *pr, *prop;
    uint32_t hash_mask, new_shape_hash = 0;
    intptr_t h;

    if (unlikely(sh->prop_count >= JS_PROP_COUNT_MAX)) {
        JS_ThrowRangeError(ctx, "too many properties (only %d allowed)",
                           JS_PROP_COUNT_MAX);
        return -1;
    }
    js_shape_leave_links(sh);
    /* update the shape hash */
    if (sh->is_hashed) {
        js_shape_hash_unlink(rt, sh);
        new_shape_hash = shape_hash(rt, sh->hash, atom, prop_flags);
    }

    if (unlikely(sh->prop_count >= sh->prop_size)) {
        if (resize_properties(ctx, psh, p, sh->prop_count + 1)) {
            /* in case of error, reinsert in the hash table.
               sh is still valid if resize_properties() failed */
            if (sh->is_hashed)
                js_shape_hash_link(rt, sh);
            return -1;
        }
        sh = *psh;
    }
    if (sh->is_hashed) {
        sh->hash = new_shape_hash;
        js_shape_hash_link(rt, sh);
    }
    /* Initialize the new shape property.
       The object property at p->prop[sh->prop_count] is uninitialized */
    prop = get_shape_prop(sh);
    pr = &prop[sh->prop_count++];
    pr->atom = JS_DupAtom(ctx, atom);
    pr->flags = prop_flags;
    sh->has_other_kinds |= (prop_flags & JS_PROP_TMASK) != 0;
    /* add in hash table */
    hash_mask = sh->prop_hash_mask;
    h = hash_atom(atom, hash_mask, sh->prop_hash_seed);
    pr->hash_next = prop_hash_end(sh)[-h - 1];
    prop_hash_end(sh)[-h - 1] = sh->prop_count;
    return 0;
}

static bool js_class_answers_names(JSRuntime *rt, JSClassID class_id)
{
    return rt->class_array[class_id].exotic != NULL || is_typed_array(class_id);
}

/* find a hashed empty shape matching the prototype. Return NULL if
   not found */
static JSShape *find_hashed_shape_proto(JSRuntime *rt, JSObject *proto, bool answers_names)
{
    JSShape *sh1;
    uint32_t h, h1;

    h = shape_initial_hash(proto);
    h1 = get_shape_hash(h, rt->shape_hash_bits);
    for(sh1 = rt->shape_hash[h1]; sh1 != NULL; sh1 = sh1->shape_hash_next) {
        if (sh1->hash == h &&
            sh1->proto == proto &&
            sh1->answers_names == answers_names &&
            sh1->prop_count == 0) {
            return sh1;
        }
    }
    return NULL;
}

/* find a hashed shape matching sh + (prop, prop_flags). Return NULL if
   not found */
static JSShape *find_hashed_shape_prop(JSRuntime *rt, JSShape *sh,
                                       JSAtom atom, int prop_flags)
{
    JSShape *sh1;
    uint32_t h, h1, i, n;

    h = shape_hash(rt, sh->hash, atom, prop_flags);
    h1 = get_shape_hash(h, rt->shape_hash_bits);
    for(sh1 = rt->shape_hash[h1]; sh1 != NULL; sh1 = sh1->shape_hash_next) {
        /* we test the hash first so that the rest is done only if the
           shapes really match */
        if (sh1->hash == h &&
            sh1->proto == sh->proto &&
            sh1->answers_names == sh->answers_names &&
            sh1->room == sh->room &&
            sh1->prop_size >= sh->prop_size &&
            sh1->prop_count == ((n = sh->prop_count) + 1)) {
            for(i = 0; i < n; i++) {
                if (unlikely(get_shape_prop(sh1)[i].atom != get_shape_prop(sh)[i].atom) ||
                    unlikely(get_shape_prop(sh1)[i].flags != get_shape_prop(sh)[i].flags))
                    goto next;
            }
            if (unlikely(get_shape_prop(sh1)[n].atom != atom) ||
                unlikely(get_shape_prop(sh1)[n].flags != prop_flags))
                goto next;
            return sh1;
        }
    next: ;
    }
    return NULL;
}

static __maybe_unused void JS_DumpShape(JSRuntime *rt, int i, JSShape *sh)
{
    char atom_buf[ATOM_GET_STR_BUF_SIZE];
    int j;

    /* XXX: should output readable class prototype */
    printf("%5d %3d%c %14p %5d %5d", i,
           JS_REF_COUNT(sh), " *"[sh->is_hashed],
           (void *)sh->proto, sh->prop_size, sh->prop_count);
    for(j = 0; j < sh->prop_count; j++) {
        printf(" %s", JS_AtomGetStrRT(rt, atom_buf, sizeof(atom_buf),
                                      get_shape_prop(sh)[j].atom));
    }
    printf("\n");
}

static __maybe_unused void JS_DumpShapes(JSRuntime *rt)
{
    int i;
    JSShape *sh;
    struct list_head *el;
    JSObject *p;
    JSGCObjectHeader *gp;

    printf("JSShapes: {\n");
    printf("%5s %4s %14s %5s %5s %s\n", "SLOT", "REFS", "PROTO", "SIZE", "COUNT", "PROPS");
    for(i = 0; i < rt->shape_hash_size; i++) {
        for(sh = rt->shape_hash[i]; sh != NULL; sh = sh->shape_hash_next) {
            JS_DumpShape(rt, i, sh);
            assert(sh->is_hashed);
        }
    }
    /* dump non-hashed shapes */
    list_for_each(el, &rt->gc_obj_list) {
        gp = list_entry(el, JSGCObjectHeader, link);
        if (JS_GC_TYPE(gp) == JS_GC_OBJ_TYPE_JS_OBJECT) {
            p = (JSObject *)gp;
            if (!p->shape->is_hashed) {
                JS_DumpShape(rt, -1, p->shape);
            }
        }
    }
    printf("}\n");
}

_Static_assert(offsetof(JSObject, class_id) == sizeof(JSGCObjectHeader) + sizeof(uint16_t), "the flags and the class of an object fill one word");

