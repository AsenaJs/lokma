#include "../builtins.h"
#include "../module.h"

LkStringImpl *JSC__Identifier__create(JSContext *ctx, const EncodedSlice *name);

#define PROPERTY_ABSENT 0x4ull
#define PROPERTY_CACHE_START 4096
#define PROPERTY_PROTOTYPE_LIMIT 40000
#define PROPERTY_HEADER_SHAPES 4
#define PROPERTY_STRUCTURE_LIMIT 4096
#define PROPERTY_IMPL_CACHE 256
#define PROPERTY_LONG_NAME 4096
#define PROPERTY_IMPL_SWEEP 8

typedef enum PropertyBuiltin {
    PROPERTY_METHOD,
    PROPERTY_HEADERS,
    PROPERTY_STATUS,
    PROPERTY_STATUS_TEXT,
    PROPERTY_URL,
    PROPERTY_BODY,
    PROPERTY_DATA,
    PROPERTY_TO_STRING,
    PROPERTY_REDIRECT,
    PROPERTY_INSPECT_CUSTOM,
    PROPERTY_ASYNC_ITERATOR,
    PROPERTY_NAME,
    PROPERTY_MESSAGE,
    PROPERTY_ERROR,
    PROPERTY_DEFAULT,
    PROPERTY_ENCODING,
    PROPERTY_FATAL,
    PROPERTY_IGNORE_BOM,
    PROPERTY_TYPE,
    PROPERTY_SIGNAL,
    PROPERTY_CMD,
    PROPERTY_ERRORS,
    PROPERTY_MAX_HEADER_PAIRS,
    PROPERTY_LINE,
    PROPERTY_COLUMN,
    PROPERTY_SOURCE_URL,
    PROPERTY_STACK,
    PROPERTY_CAUSE,
    PROPERTY_HANDLE_EVENT,
    PROPERTY_THEN,
    PROPERTY_TARGET,
    PROPERTY_CODE,
    PROPERTY_NEXT,
    PROPERTY_ITERATOR,
    PROPERTY_INTERNAL,
    PROPERTY_SHARED_FD,
    PROPERTY_DEFAULT_TIMEOUT,
    PROPERTY_FD_IS_WRITE_ONLY,
    PROPERTY_DETAIL,
    PROPERTY_DECODE,
    PROPERTY_BUILTIN_COUNT,
} PropertyBuiltin;

static const char *const property_builtin_names[PROPERTY_INTERNAL] = {
    "method", "headers", "status", "statusText", "url", "body", "data", "toString", "redirect",
    "nodejs.util.inspect.custom", "asyncIterator", "name", "message", "error", "default", "encoding",
    "fatal", "ignoreBOM", "type", "signal", "cmd", "errors", "maxHeaderPairs", "line", "column",
    "sourceURL", "stack", "cause", "handleEvent", "then", "target", "code", "next", "iterator",
};

static const LkPrivateName property_private_names[PROPERTY_BUILTIN_COUNT - PROPERTY_INTERNAL] = {
    LK_PRIVATE_internal, LK_PRIVATE_sharedFd, LK_PRIVATE_defaultTimeout, LK_PRIVATE_fdIsWriteOnly, LK_PRIVATE_detail,
    LK_PRIVATE_decode,
};

enum {
    PROPERTY_HAS_DELETED = 1 << 0,
    PROPERTY_HAS_ACCESSOR = 1 << 1,
    PROPERTY_HAS_LAZY = 1 << 2,
    PROPERTY_HAS_HIDDEN = 1 << 3,
    PROPERTY_HAS_RESTRICTED = 1 << 4,
    PROPERTY_HAS_SYMBOL = 1 << 5,
    PROPERTY_HAS_INDEX = 1 << 6,
    PROPERTY_NOT_PLAIN = 1 << 7,
};

enum {
    PROPERTY_LISTING_NONE,
    PROPERTY_LISTING_OF_STRUCTURE,
    PROPERTY_LISTING_OF_OBJECT,
};

typedef struct PropertyName {
    JSAtom atom;
    LkStringImpl *impl;
} PropertyName;

typedef struct PropertyStructure {
    const JSShape *shape;
    uint32_t id;
} PropertyStructure;

typedef struct PropertyCache {
    PropertyStructure *structures;
    uint32_t structure_count;
    uint32_t last_structure;
    PropertyName *slots;
    uint32_t capacity;
    uint32_t count;
    uint32_t limit;
    JSAtom builtins[PROPERTY_BUILTIN_COUNT];
    /// The atoms of names that Rust keeps, for example those of columns. Each entry holds both until a sweep finds the name with no
    /// other owner. A sweep looks at the next PROPERTY_IMPL_SWEEP entries.
    PropertyName impl_atoms[PROPERTY_IMPL_CACHE];
    uint32_t impl_cursor;
} PropertyCache;

typedef struct PropertyHeaderShape {
    uint8_t *names;
    size_t length;
    JSValue shape;
    bool used;
} PropertyHeaderShape;

typedef struct PropertyRealm {
    PropertyHeaderShape headers[PROPERTY_HEADER_SHAPES];
    uint32_t next_header;
    JSAtom *prototype_names;
    uint32_t prototype_count;
} PropertyRealm;

typedef struct PropertyList {
    JSAtom *atoms;
    uint32_t length;
    uint32_t capacity;
    JSAtom *seen;
    uint32_t seen_capacity;
} PropertyList;

typedef struct PropertyIterator {
    JSRuntime *rt;
    uint32_t length;
    PropertyName entries[];
} PropertyIterator;

typedef struct PropertyNames {
    size_t length;
    LkStringImpl *names[];
} PropertyNames;

typedef struct PropertySlice {
    const void *ptr;
    size_t len;
} PropertySlice;

typedef struct PropertyOwn {
    LkStringImpl *name;
    int32_t slot;
} PropertyOwn;

static void *property_alloc(size_t size)
{
    void *memory = calloc(1, size ? size : 1);
    if (!memory)
        abort();
    return memory;
}

static uint32_t property_hash(JSAtom atom, uint32_t capacity)
{
    return ((uint32_t)atom * 0x9E3779B1u >> 7) & (capacity - 1);
}

static void property_cache_clear(JSRuntime *rt, void *opaque)
{
    PropertyCache *cache = opaque;
    for (uint32_t i = 0; i < cache->capacity; i++) {
        if (!cache->slots[i].atom)
            continue;
        JS_FreeAtomRT(rt, cache->slots[i].atom);
        lk_impl_deref(cache->slots[i].impl);
    }
    free(cache->slots);
    cache->slots = NULL;
    cache->capacity = 0;
    cache->count = 0;
    free(cache->structures);
    cache->structures = NULL;
    cache->structure_count = 0;
    for (int i = 0; i < PROPERTY_BUILTIN_COUNT; i++) {
        if (cache->builtins[i])
            JS_FreeAtomRT(rt, cache->builtins[i]);
        cache->builtins[i] = JS_ATOM_NULL;
    }
    for (int i = 0; i < PROPERTY_IMPL_CACHE; i++) {
        if (!cache->impl_atoms[i].atom)
            continue;
        JS_FreeAtomRT(rt, cache->impl_atoms[i].atom);
        lk_impl_deref(cache->impl_atoms[i].impl);
        cache->impl_atoms[i] = (PropertyName){ 0 };
    }
}

static const LkStateOps property_cache_ops = {
    .size = sizeof(PropertyCache),
    .release = property_cache_clear,
    .destroy = property_cache_clear,
};

static PropertyCache *property_cache(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_PROPERTY, &property_cache_ops);
}

static void property_cache_place(PropertyName *slots, uint32_t capacity, PropertyName entry)
{
    uint32_t i = property_hash(entry.atom, capacity);
    while (slots[i].atom)
        i = (i + 1) & (capacity - 1);
    slots[i] = entry;
}

static void property_cache_rebuild(JSRuntime *rt, PropertyCache *cache, uint32_t capacity, bool sweeps)
{
    PropertyName *slots = property_alloc(sizeof(*slots) * capacity);
    uint32_t count = 0;
    for (uint32_t i = 0; i < cache->capacity; i++) {
        PropertyName entry = cache->slots[i];
        if (!entry.atom)
            continue;
        if (sweeps && atomic_load_explicit(&entry.impl->ref_count, memory_order_relaxed) == LK_IMPL_REF) {
            JS_FreeAtomRT(rt, entry.atom);
            lk_impl_deref(entry.impl);
            continue;
        }
        property_cache_place(slots, capacity, entry);
        count++;
    }
    free(cache->slots);
    cache->slots = slots;
    cache->capacity = capacity;
    cache->count = count;
}

static void property_sweep(JSRuntime *rt)
{
    PropertyCache *cache = property_cache(rt);
    for (int i = 0; i < PROPERTY_IMPL_SWEEP; i++) {
        PropertyName *entry = &cache->impl_atoms[cache->impl_cursor++ % PROPERTY_IMPL_CACHE];
        if (entry->atom && atomic_load_explicit(&entry->impl->ref_count, memory_order_relaxed) == LK_IMPL_REF) {
            JS_FreeAtomRT(rt, entry->atom);
            lk_impl_deref(entry->impl);
            *entry = (PropertyName){ 0 };
        }
    }
    if (!cache->limit)
        cache->limit = PROPERTY_CACHE_START;
    if (cache->count < cache->limit)
        return;
    property_cache_rebuild(rt, cache, cache->capacity, true);
    cache->limit = cache->count * 2 > PROPERTY_CACHE_START ? cache->count * 2 : PROPERTY_CACHE_START;
}

static LkStringImpl *property_impl(JSContext *ctx, JSAtom atom)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    PropertyCache *cache = property_cache(rt);
    if (cache->capacity) {
        for (uint32_t i = property_hash(atom, cache->capacity); cache->slots[i].atom; i = (i + 1) & (cache->capacity - 1))
            if (cache->slots[i].atom == atom)
                return cache->slots[i].impl;
    }
    bool is_symbol = JS_AtomGetKind(ctx, atom) != JS_ATOM_KIND_STRING;
    JSValue text = JS_AtomToString(ctx, atom);
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, text, &view))
        abort();
    LkStringImpl *impl;
    if (is_symbol) {
        impl = lk_impl_create(view.characters, view.length, view.is_16_bit);
        if (impl)
            atomic_fetch_or_explicit(&impl->hash_and_flags, LK_IMPL_ATOM | LK_IMPL_SYMBOL, memory_order_relaxed);
    } else {
        EncodedSlice slice = {
            .ptr = (const unsigned char *)((uintptr_t)view.characters | (view.is_16_bit ? LK_SLICE_UTF16 : 0)),
            .len = view.length,
        };
        impl = JSC__Identifier__create(ctx, &slice);
    }
    JS_FreeValue(ctx, text);
    if (!impl)
        abort();
    if (2 * (cache->count + 1) > cache->capacity)
        property_cache_rebuild(rt, cache, cache->capacity ? cache->capacity * 2 : 64, false);
    property_cache_place(cache->slots, cache->capacity, (PropertyName){ JS_DupAtom(ctx, atom), impl });
    cache->count++;
    return impl;
}

static JSAtom property_atom_of_characters(JSContext *ctx, const void *characters, size_t length, bool is_16_bit)
{
    JSValue text;
    if (!is_16_bit) {
        const uint8_t *bytes = characters;
        uint8_t bits = 0;
        for (size_t i = 0; i < length; i++)
            bits |= bytes[i];
        if (bits < 0x80)
            return JS_NewAtomLen(ctx, length ? (const char *)characters : "", length);
        text = lk_new_latin1(ctx, characters, length);
    } else {
        text = lk_new_utf16(ctx, characters, length);
    }
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    return atom;
}

static JSAtom property_atom_of_slice(JSContext *ctx, const EncodedSlice *slice)
{
    uintptr_t bits = (uintptr_t)slice->ptr;
    const void *characters = (const void *)(bits & LK_SLICE_POINTER);
    if (bits & LK_SLICE_UTF16)
        return property_atom_of_characters(ctx, characters, slice->len, true);
    if (bits & LK_SLICE_UTF8) {
        JSValue text = lk_new_utf8(ctx, characters, slice->len);
        if (JS_IsException(text))
            return JS_ATOM_NULL;
        JSAtom atom = JS_ValueToAtom(ctx, text);
        JS_FreeValue(ctx, text);
        return atom;
    }
    return property_atom_of_characters(ctx, characters, slice->len, false);
}

/// The atom of a string that names a property. It is kept beside the string, so that its characters are read once.
static JSAtom property_atom_of_kept_impl(JSContext *ctx, LkStringImpl *impl, uint32_t flags)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    PropertyCache *cache = property_cache(rt);
    uint32_t slot = (uint32_t)(((uintptr_t)impl >> 4) ^ ((uintptr_t)impl >> 12)) & (PROPERTY_IMPL_CACHE - 1);
    PropertyName *entry = &cache->impl_atoms[slot];
    if (likely(entry->atom && entry->impl == impl))
        return JS_DupAtom(ctx, entry->atom);
    JSAtom atom = property_atom_of_characters(ctx, impl->characters, impl->length, !(flags & LK_IMPL_8_BIT));
    if (unlikely(atom == JS_ATOM_NULL))
        return JS_ATOM_NULL;
    if (entry->atom) {
        JS_FreeAtomRT(rt, entry->atom);
        lk_impl_deref(entry->impl);
    }
    lk_impl_ref(impl);
    entry->impl = impl;
    entry->atom = JS_DupAtom(ctx, atom);
    return atom;
}

static JSAtom property_atom_of_impl(JSContext *ctx, const LkStringImpl *impl)
{
    uint32_t flags = atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed);
    if (flags & LK_IMPL_SYMBOL) {
        PropertyCache *cache = property_cache(JS_GetRuntime(ctx));
        for (uint32_t i = 0; i < cache->capacity; i++)
            if (cache->slots[i].atom && cache->slots[i].impl == impl)
                return JS_DupAtom(ctx, cache->slots[i].atom);
        abort();
    }
    if ((flags & LK_IMPL_ATOM) && impl->length >= PROPERTY_LONG_NAME)
        return property_atom_of_kept_impl(ctx, (LkStringImpl *)impl, flags);
    return property_atom_of_characters(ctx, impl->characters, impl->length, !(flags & LK_IMPL_8_BIT));
}

static JSAtom property_atom_of_bun(JSContext *ctx, const BunString *string)
{
    switch (string->tag) {
    case LK_BUN_STRING_IMPL: {
        LkStringImpl *impl = string->impl.wtf;
        uint32_t flags = atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed);
        if (unlikely(flags & LK_IMPL_SYMBOL))
            return property_atom_of_impl(ctx, impl);
        if (!(flags & LK_IMPL_ATOM))
            return property_atom_of_characters(ctx, impl->characters, impl->length, !(flags & LK_IMPL_8_BIT));
        return property_atom_of_kept_impl(ctx, impl, flags);
    }
    case LK_BUN_STRING_SLICE:
    case LK_BUN_STRING_STATIC:
        return property_atom_of_slice(ctx, &string->impl.encoded);
    default:
        return JS_ATOM_empty_string;
    }
}

static bool property_atom_is_index(JSContext *ctx, JSAtom atom)
{
    uint32_t index;
    return JS_AtomIsArrayIndex(ctx, &index, atom);
}

static JSAtom property_builtin_atom(JSContext *ctx, uint8_t name)
{
    if (name >= PROPERTY_BUILTIN_COUNT)
        abort();
    if (name == PROPERTY_ITERATOR)
        return JS_ATOM_Symbol_iterator;
    if (name == PROPERTY_ASYNC_ITERATOR)
        return JS_ATOM_Symbol_asyncIterator;
    PropertyCache *cache = property_cache(JS_GetRuntime(ctx));
    if (cache->builtins[name])
        return cache->builtins[name];
    if (name >= PROPERTY_INTERNAL) {
        LkValue symbol = lk_private_symbol(JS_GetRuntime(ctx), property_private_names[name - PROPERTY_INTERNAL]);
        cache->builtins[name] = JS_ValueToAtom(ctx, lk_decode(symbol));
    } else if (name == PROPERTY_INSPECT_CUSTOM) {
        JSValue symbol = JS_NewSymbol(ctx, property_builtin_names[name], true);
        if (JS_IsException(symbol))
            abort();
        cache->builtins[name] = JS_ValueToAtom(ctx, symbol);
        JS_FreeValue(ctx, symbol);
    } else {
        cache->builtins[name] = JS_NewAtom(ctx, property_builtin_names[name]);
    }
    if (!cache->builtins[name])
        abort();
    return cache->builtins[name];
}

/// As property_builtin_atom(), for names that have been asked before.
static inline JSAtom property_known_atom(JSContext *ctx, uint8_t name)
{
    const PropertyCache *cache = lk_runtime(ctx)->states[LK_UNIT_PROPERTY].state;
    if (likely(cache && name < PROPERTY_BUILTIN_COUNT) && likely(cache->builtins[name]))
        return cache->builtins[name];
    return property_builtin_atom(ctx, name);
}

static JSContext *property_context(void)
{
    return list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
}

static JSObject *property_object(LkValue value)
{
    return JS_VALUE_GET_OBJ(lk_decode(value));
}

static bool property_is_object(LkValue value)
{
    return lk_is_heap(value) && (value & LK_KIND_MASK) == LK_KIND_OBJECT;
}

static bool property_is_plain(const JSObject *p)
{
    return js_class_of(p) == JS_CLASS_OBJECT && !js_is_exotic(p);
}

static uint32_t property_features(JSContext *ctx, const JSObject *p)
{
    if (!property_is_plain(p))
        return PROPERTY_NOT_PLAIN;
    JSShape *sh = p->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    uint32_t features = 0;
    for (uint32_t i = 0; i < sh->prop_count; i++, prs++) {
        if (prs->atom == JS_ATOM_NULL) {
            features |= PROPERTY_HAS_DELETED;
            continue;
        }
        if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
            features |= PROPERTY_HAS_ACCESSOR;
        else if (prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH))
            features |= PROPERTY_HAS_LAZY;
        if (!(prs->flags & JS_PROP_ENUMERABLE))
            features |= PROPERTY_HAS_HIDDEN;
        if ((prs->flags & JS_PROP_C_W_E) != JS_PROP_C_W_E)
            features |= PROPERTY_HAS_RESTRICTED;
        if (JS_AtomGetKind(ctx, prs->atom) != JS_ATOM_KIND_STRING)
            features |= PROPERTY_HAS_SYMBOL;
        else if (property_atom_is_index(ctx, prs->atom))
            features |= PROPERTY_HAS_INDEX;
    }
    return features;
}

static bool property_is_clonable(JSContext *ctx, const JSObject *p)
{
    return !property_features(ctx, p);
}

/// The shape of an object for others to share, which stands in the table then. One without deleted names goes there under the hash of its names, and the
/// object takes an equal one that is there already: many objects that were changed alike share one again and do not fill one place of the table.
static JSShape *property_pin(JSContext *ctx, JSObject *p)
{
    JSShape *sh = js_shape_to_share(JS_GetRuntime(ctx), p);

    if (!sh->is_hashed && !sh->deleted_prop_count) {
        js_shape_comes_back(JS_GetRuntime(ctx), p);
        return p->shape;
    }
    if (!sh->is_hashed) {
        sh->is_hashed = true;
        js_shape_hash_link(JS_GetRuntime(ctx), sh);
    }
    return sh;
}

static JSValue property_from_shape(JSContext *ctx, JSShape *sh, const JSObject *source)
{
    uint32_t count = sh->prop_count;
    JSProperty small[32];
    JSProperty *props = count <= 32 ? small : js_malloc(ctx, sizeof(*props) * count);
    if (!props)
        return JS_EXCEPTION;
    JSShapeProperty *prs = get_shape_prop(sh);
    for (uint32_t i = 0; i < count; i++) {
        if ((prs[i].flags & JS_PROP_TMASK) == JS_PROP_GETSET)
            props[i].u.getset.getter = props[i].u.getset.setter = NULL;
        else
            props[i].u.value = source ? js_dup(source->prop[i].u.value) : JS_UNDEFINED;
    }
    JSValue object = JS_NewObjectFromShape(ctx, js_dup_shape(sh), JS_CLASS_OBJECT, props);
    if (props != small)
        js_free(ctx, props);
    return object;
}

static LkValue property_template(JSContext *ctx, JSShape *sh)
{
    return lk_own(ctx, property_from_shape(ctx, sh, NULL));
}

/// `putDirect`: an own data property, whatever was there, also on an object that is not extensible.
/// The length of an array is out of its reach, as in the C++: nothing changes and no code runs. Not for `name` and `length` of a function of a script:
/// properties may wait for it to be bound with those that it has (js_make_all_bound).
static int property_put_direct(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, int flags)
{
    if (JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT) {
        JS_ThrowTypeErrorNotAnObject(ctx);
        return -1;
    }
    JSObject *p = JS_VALUE_GET_OBJ(object);
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, atom);
    if (prs && (prs->flags & JS_PROP_LENGTH))
        return 0;
    if (prs) {
        int kind = prs->flags & JS_PROP_TMASK;
        if (!kind || kind == JS_PROP_GETSET) {
            if (js_update_property_flags(ctx, p, &prs, flags))
                return -1;
            js_tell_change(ctx->rt, p);
            JSProperty old = *pr;
            pr->u.value = js_dup(value);
            free_property(ctx->rt, &old, kind);
            return 0;
        }
    }
    if (!prs && !js_is_exotic(p) && js_class_of(p) == JS_CLASS_OBJECT) {
        JSProperty *added = add_property(ctx, p, atom, flags & JS_PROP_C_W_E);
        if (!added)
            return -1;
        added->u.value = js_dup(value);
        return 0;
    }
    bool extensible = js_is_extensible(p);
    bool creates = !prs && !is_typed_array(js_class_of(p)) && js_class_of(p) != JS_CLASS_PROXY;
    if (creates)
        p->extensible = true;
    int defined = JS_DefineProperty(ctx, object, atom, value, JS_UNDEFINED, JS_UNDEFINED,
        flags | JS_PROP_HAS_VALUE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE);
    if (creates)
        p->extensible = extensible;
    return defined < 0 ? -1 : 0;
}

static bool property_put_and_free(JSContext *ctx, LkValue object, JSAtom atom, LkValue value, int flags)
{
    if (atom == JS_ATOM_NULL)
        return false;
    int result = property_put_direct(ctx, lk_decode(object), atom, lk_decode(value), flags);
    JS_FreeAtom(ctx, atom);
    return result == 0;
}

static void property_list_free(JSContext *ctx, PropertyList *list)
{
    for (uint32_t i = 0; i < list->length; i++)
        JS_FreeAtom(ctx, list->atoms[i]);
    free(list->atoms);
    free(list->seen);
}

static bool property_list_has_seen(PropertyList *list, JSAtom atom)
{
    if (2 * (list->length + 1) > list->seen_capacity) {
        uint32_t capacity = list->seen_capacity ? list->seen_capacity * 2 : 64;
        while (2 * (list->length + 1) > capacity)
            capacity *= 2;
        JSAtom *seen = property_alloc(sizeof(*seen) * capacity);
        for (uint32_t i = 0; i < list->length; i++) {
            uint32_t at = property_hash(list->atoms[i], capacity);
            while (seen[at])
                at = (at + 1) & (capacity - 1);
            seen[at] = list->atoms[i];
        }
        free(list->seen);
        list->seen = seen;
        list->seen_capacity = capacity;
    }
    uint32_t at = property_hash(atom, list->seen_capacity);
    for (; list->seen[at]; at = (at + 1) & (list->seen_capacity - 1))
        if (list->seen[at] == atom)
            return true;
    list->seen[at] = atom;
    return false;
}

static void property_list_add(JSContext *ctx, PropertyList *list, JSAtom atom)
{
    if (list->length == list->capacity) {
        list->capacity = list->capacity ? list->capacity * 2 : 16;
        list->atoms = realloc(list->atoms, sizeof(*list->atoms) * list->capacity);
        if (!list->atoms)
            abort();
    }
    list->atoms[list->length++] = JS_DupAtom(ctx, atom);
}

/// What `JS_GetOwnPropertyNames` finds that is no index, without an entry for every element of an
/// array: strings before symbols, each in the order they were added.
static void property_collect_named(JSContext *ctx, PropertyList *list, const JSObject *p, int flags, bool unique)
{
    for (int kind = JS_ATOM_KIND_STRING; kind <= JS_ATOM_KIND_SYMBOL; kind++) {
        if (!((flags >> kind) & 1))
            continue;
        JSShapeProperty *prs = get_shape_prop(p->shape);
        for (uint32_t i = 0; i < p->shape->prop_count; i++, prs++) {
            if (prs->atom == JS_ATOM_NULL || JS_AtomGetKind(ctx, prs->atom) != kind || property_atom_is_index(ctx, prs->atom))
                continue;
            if ((flags & JS_GPN_ENUM_ONLY) && !(prs->flags & JS_PROP_ENUMERABLE))
                continue;
            if (unique && property_list_has_seen(list, prs->atom))
                continue;
            property_list_add(ctx, list, prs->atom);
        }
    }
}

static int property_collect_own(JSContext *ctx, PropertyList *list, JSValueConst object, int flags, bool skips_indices, bool unique)
{
    if (skips_indices && js_has_fast_elements(JS_VALUE_GET_OBJ(object))) {
        property_collect_named(ctx, list, JS_VALUE_GET_OBJ(object), flags, unique);
        return 0;
    }
    JSPropertyEnum *found;
    uint32_t length;
    if (JS_GetOwnPropertyNames(ctx, &found, &length, object, flags) < 0)
        return -1;
    for (uint32_t i = 0; i < length; i++) {
        JSAtom atom = found[i].atom;
        if (skips_indices && property_atom_is_index(ctx, atom))
            continue;
        if (unique && property_list_has_seen(list, atom))
            continue;
        property_list_add(ctx, list, atom);
    }
    JS_FreePropertyEnum(ctx, found, length);
    return 0;
}

static int property_collect(JSContext *ctx, PropertyList *list, JSValueConst object, int flags, bool inherited, bool skips_indices)
{
    if (!inherited)
        return property_collect_own(ctx, list, object, flags, skips_indices, false);
    JSValue current = js_dup(object);
    for (uint32_t depth = 0;; depth++) {
        if (property_collect_own(ctx, list, current, flags, skips_indices, true) < 0)
            break;
        JSValue prototype = JS_GetPrototype(ctx, current);
        JS_FreeValue(ctx, current);
        if (JS_IsException(prototype))
            return -1;
        if (!JS_IsObject(prototype))
            return 0;
        current = prototype;
        if (depth == PROPERTY_PROTOTYPE_LIMIT) {
            JS_ThrowStackOverflow(ctx);
            break;
        }
    }
    JS_FreeValue(ctx, current);
    return -1;
}

static int property_holder(JSContext *ctx, JSValueConst object, JSAtom atom, bool stops_at_object_prototype, JSValue *holder)
{
    JSObject *object_prototype = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]);
    JSValue current = js_dup(object);
    for (;;) {
        JSObject *p = JS_VALUE_GET_OBJ(current);
        bool is_read_through = js_class_of(p) == JS_CLASS_PROXY
            || (unlikely(js_is_exotic(p)) && lk_module_is_require_cache(ctx->rt, js_class_of(p)));
        int found = is_read_through ? 1 : JS_GetOwnPropertyInternal(ctx, NULL, p, atom);
        if (found > 0) {
            *holder = current;
            return 1;
        }
        JSObject *next = p->shape->proto;
        if (found < 0 || !next || (stops_at_object_prototype && next == object_prototype)) {
            JS_FreeValue(ctx, current);
            return found;
        }
        JSValue prototype = js_dup(JS_MKPTR(JS_TAG_OBJECT, next));
        JS_FreeValue(ctx, current);
        current = prototype;
    }
}

static LkValue property_get_unless_polluted(JSContext *ctx, LkValue object, JSAtom atom, LkValue absent)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue target = lk_decode(object);
    JSValue value;
    LkLook look = lk_look(ctx, target, atom, &value);
    if (likely(look != LK_LOOK_ASK))
        return look == LK_LOOK_FOUND ? lk_own(ctx, value) : absent;
    JSValue holder;
    int found = property_holder(ctx, target, atom, true, &holder);
    LkValue result = found < 0 ? LK_EMPTY : absent;
    if (found > 0) {
        result = lk_own(ctx, JS_GetPropertyInternal(ctx, holder, atom, target, false));
        JS_FreeValue(ctx, holder);
    }
    return result;
}

static LkValue property_get_unless_polluted_and_free(JSContext *ctx, LkValue object, JSAtom atom, LkValue absent)
{
    LkValue result = property_get_unless_polluted(ctx, object, atom, absent);
    JS_FreeAtom(ctx, atom);
    return result;
}

static LkValue property_get_and_free(JSContext *ctx, LkValue object, JSAtom atom)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value = JS_GetProperty(ctx, lk_decode(object), atom);
    JS_FreeAtom(ctx, atom);
    return lk_own(ctx, value);
}

static LkValue property_get_if_exists_and_free(JSContext *ctx, LkValue object, JSAtom atom)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue result = LK_EMPTY;
    if (JS_HasProperty(ctx, lk_decode(object), atom) > 0)
        result = lk_own(ctx, JS_GetProperty(ctx, lk_decode(object), atom));
    JS_FreeAtom(ctx, atom);
    return result;
}

static LkValue property_own_get_and_free(JSContext *ctx, LkValue object, JSAtom atom)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSObject *p = property_object(object);
    LkValue result = LK_EMPTY;
    int found = js_class_of(p) == JS_CLASS_PROXY ? 1 : JS_GetOwnPropertyInternal(ctx, NULL, p, atom);
    if (found > 0)
        result = lk_own(ctx, JS_GetProperty(ctx, lk_decode(object), atom));
    JS_FreeAtom(ctx, atom);
    return result;
}

static LkValue property_own_descriptor_value(JSContext *ctx, JSValueConst holder, JSAtom atom, JSValueConst this_value)
{
    JSPropertyDescriptor descriptor;
    if (JS_GetOwnProperty(ctx, &descriptor, holder, atom) <= 0)
        return LK_EMPTY;
    JSValue value;
    if (!(descriptor.flags & JS_PROP_GETSET))
        value = js_dup(descriptor.value);
    else if (JS_IsUndefined(descriptor.getter))
        value = JS_UNDEFINED;
    else
        value = JS_Call(ctx, descriptor.getter, this_value, 0, NULL);
    js_free_desc(ctx, &descriptor);
    return lk_own(ctx, value);
}

static int property_direct(JSContext *ctx, JSObject *p, JSAtom atom, JSValue *value, bool *is_accessor)
{
    if (property_atom_is_index(ctx, atom))
        return 0;
    for (;;) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        if (!prs || (prs->flags & JS_PROP_LENGTH))
            return 0;
        *is_accessor = false;
        switch (prs->flags & JS_PROP_TMASK) {
        case JS_PROP_GETSET:
            *is_accessor = true;
            *value = JS_UNDEFINED;
            return 1;
        case JS_PROP_VARREF:
            *value = *pr->u.var_ref->pvalue;
            return !JS_IsUninitialized(*value);
        case JS_PROP_AUTOINIT:
            if (JS_AutoInitProperty(ctx, p, atom, pr, prs))
                return -1;
            continue;
        default:
            *value = pr->u.value;
            return 1;
        }
    }
}

PropertyIterator *Bun__JSPropertyIterator__create(JSContext *ctx, LkValue encoded, size_t *count,
    bool own_properties_only, bool only_non_index_properties, bool include_symbols)
{
    *count = 0;
    property_sweep(JS_GetRuntime(ctx));
    int flags = JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY | (include_symbols ? JS_GPN_SYMBOL_MASK : 0);
    PropertyList list = { 0 };
    if (property_collect(ctx, &list, lk_decode(encoded), flags, !own_properties_only,
            own_properties_only && only_non_index_properties)
            < 0
        || !list.length) {
        property_list_free(ctx, &list);
        return NULL;
    }
    PropertyIterator *iterator = property_alloc(sizeof(*iterator) + sizeof(PropertyName) * list.length);
    iterator->rt = JS_GetRuntime(ctx);
    iterator->length = list.length;
    for (uint32_t i = 0; i < list.length; i++) {
        LkStringImpl *impl = property_impl(ctx, list.atoms[i]);
        lk_impl_ref(impl);
        iterator->entries[i] = (PropertyName){ JS_DupAtom(ctx, list.atoms[i]), impl };
    }
    *count = list.length;
    property_list_free(ctx, &list);
    return iterator;
}

size_t Bun__JSPropertyIterator__getLongestPropertyName(PropertyIterator *iterator, JSContext *ctx, LkValue object)
{
    size_t longest = 0;
    for (uint32_t i = 0; i < iterator->length; i++)
        if (iterator->entries[i].impl->length > longest)
            longest = iterator->entries[i].impl->length;
    return longest;
}

void Bun__JSPropertyIterator__getName(PropertyIterator *iterator, BunString *name, size_t i)
{
    *name = (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = iterator->entries[i].impl };
}

LkValue Bun__JSPropertyIterator__getNameAndValue(PropertyIterator *iterator, JSContext *ctx, LkValue object, BunString *name, size_t i)
{
    JSAtom atom = iterator->entries[i].atom;
    JSValue target = lk_decode(object);
    JSValue holder;
    if (property_holder(ctx, target, atom, false, &holder) <= 0)
        return LK_EMPTY;
    LkValue result = lk_own(ctx, JS_GetPropertyInternal(ctx, holder, atom, target, false));
    JS_FreeValue(ctx, holder);
    if (result != LK_EMPTY)
        Bun__JSPropertyIterator__getName(iterator, name, i);
    return result;
}

LkValue Bun__JSPropertyIterator__getNameAndValueNonObservable(PropertyIterator *iterator, JSContext *ctx, LkValue object, BunString *name, size_t i)
{
    JSAtom atom = iterator->entries[i].atom;
    for (JSObject *p = property_object(object); p && js_class_of(p) != JS_CLASS_PROXY; p = p->shape->proto) {
        JSValue value;
        bool is_accessor;
        int found = property_direct(ctx, p, atom, &value, &is_accessor);
        if (!found)
            continue;
        if (found < 0 || is_accessor)
            return LK_EMPTY;
        Bun__JSPropertyIterator__getName(iterator, name, i);
        return lk_own(ctx, js_dup(value));
    }
    return LK_EMPTY;
}

void Bun__JSPropertyIterator__deinit(PropertyIterator *iterator)
{
    for (uint32_t i = 0; i < iterator->length; i++) {
        JS_FreeAtomRT(iterator->rt, iterator->entries[i].atom);
        lk_impl_deref(iterator->entries[i].impl);
    }
    free(iterator);
}

static PropertyNames *property_names(JSContext *ctx, LkValue object, int flags, bool skips_indices)
{
    property_sweep(JS_GetRuntime(ctx));
    PropertyList list = { 0 };
    if (property_collect(ctx, &list, lk_decode(object), flags, false, skips_indices) < 0) {
        property_list_free(ctx, &list);
        return NULL;
    }
    PropertyNames *names = property_alloc(sizeof(*names) + sizeof(LkStringImpl *) * list.length);
    names->length = list.length;
    for (uint32_t i = 0; i < list.length; i++) {
        names->names[i] = property_impl(ctx, list.atoms[i]);
        lk_impl_ref(names->names[i]);
    }
    property_list_free(ctx, &list);
    return names;
}

PropertyNames *JSC__JSObject__ownKeys(LkValue object, JSContext *ctx)
{
    return property_names(ctx, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK, false);
}

PropertyNames *JSC__JSObject__ownEnumerableNames(LkValue object, JSContext *ctx, bool skips_elements_of_array)
{
    bool skips_indices = skips_elements_of_array && property_object(object)->class_id == JS_CLASS_ARRAY;
    return property_names(ctx, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY, skips_indices);
}

PropertyNames *JSC__JSObject__ownEnumerableKeys(LkValue object, JSContext *ctx, bool only_non_index)
{
    return property_names(ctx, object, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY, only_non_index);
}

PropertySlice JSC__PropertyNameArray__names(const PropertyNames *names)
{
    return (PropertySlice){ names->names, names->length };
}

PropertySlice JSC__PropertyNameArray__identifiers(const PropertyNames *names)
{
    return JSC__PropertyNameArray__names(names);
}

void JSC__PropertyNameArray__deref(PropertyNames *names)
{
    for (size_t i = 0; i < names->length; i++)
        lk_impl_deref(names->names[i]);
    free(names);
}

LkValue JSC__JSGlobalObject__objectPrototype(JSContext *ctx)
{
    return lk_own(ctx, js_dup(ctx->class_proto[JS_CLASS_OBJECT]));
}

LkValue JSC__JSObject__getByBuiltinName(LkValue object, JSContext *ctx, uint8_t name)
{
    return property_get_and_free(ctx, object, JS_DupAtom(ctx, property_builtin_atom(ctx, name)));
}

/// A proxy answers for no private name, and its handler does not hear of one.
static LkValue property_get_private_if_exists(JSContext *ctx, LkValue object, JSAtom atom)
{
    for (JSObject *p = property_object(object); p && js_class_of(p) != JS_CLASS_PROXY; p = p->shape->proto) {
        JSProperty *property;
        JSShapeProperty *found = find_own_property(&property, p, atom);
        if (!found)
            continue;
        if (found->flags & JS_PROP_TMASK)
            return lk_own(ctx, JS_GetPropertyInternal(ctx, JS_MKPTR(JS_TAG_OBJECT, p), atom, lk_decode(object), false));
        return lk_own(ctx, js_dup(property->u.value));
    }
    return LK_EMPTY;
}

LkValue JSC__JSObject__getIfExistsByBuiltinName(LkValue object, JSContext *ctx, uint8_t name)
{
    if (name >= PROPERTY_INTERNAL)
        return property_get_private_if_exists(ctx, object, property_builtin_atom(ctx, name));
    return property_get_if_exists_and_free(ctx, object, JS_DupAtom(ctx, property_builtin_atom(ctx, name)));
}

/// `[[DefineOwnProperty]]`, and an object that refuses throws. A proxy ignores a private name.
void JSC__JSObject__defineOwnByBuiltinName(LkValue object, JSContext *ctx, uint8_t name, LkValue value, bool is_enumerable)
{
    if (name >= PROPERTY_INTERNAL && property_object(object)->class_id == JS_CLASS_PROXY)
        return;
    int flags = JS_PROP_THROW | JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | (is_enumerable ? JS_PROP_ENUMERABLE : 0);
    JS_DefinePropertyValue(ctx, lk_decode(object), property_builtin_atom(ctx, name), lk_dup(value), flags);
}

void JSC__JSObject__putDirectByBuiltinName(LkValue object, JSContext *ctx, uint8_t name, LkValue value, bool is_enumerable)
{
    int flags = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | (is_enumerable ? JS_PROP_ENUMERABLE : 0);
    property_put_and_free(ctx, object, JS_DupAtom(ctx, property_builtin_atom(ctx, name)), value, flags);
}

LkValue JSC__JSObject__getOwnDataByBuiltinName(LkValue object, JSContext *ctx, uint8_t name)
{
    JSPropertyDescriptor descriptor;
    if (JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), property_builtin_atom(ctx, name)) <= 0)
        return LK_EMPTY;
    LkValue result = descriptor.flags & JS_PROP_GETSET ? LK_EMPTY : lk_own(ctx, js_dup(descriptor.value));
    js_free_desc(ctx, &descriptor);
    return result;
}

LkValue JSC__JSObject__getByIdentifier(LkValue object, JSContext *ctx, LkStringImpl *const *name)
{
    JSAtom atom = property_atom_of_impl(ctx, *name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    return property_get_and_free(ctx, object, atom);
}

LkValue JSC__JSObject__getDirectByIdentifier(LkValue object, JSContext *ctx, LkStringImpl *const *name)
{
    JSAtom atom = property_atom_of_impl(ctx, *name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value;
    bool is_accessor;
    LkValue result = LK_EMPTY;
    if (property_direct(ctx, property_object(object), atom, &value, &is_accessor) > 0)
        result = lk_own(ctx, js_dup(value));
    JS_FreeAtom(ctx, atom);
    return result;
}

static LkValue property_direct_data_and_free(JSContext *ctx, LkValue object, JSAtom atom)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value;
    bool is_accessor;
    LkValue result = LK_EMPTY;
    if (property_direct(ctx, property_object(object), atom, &value, &is_accessor) > 0 && !is_accessor)
        result = lk_own(ctx, js_dup(value));
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__JSObject__getFromFresh(LkValue object, JSContext *ctx, LkStringImpl *const *name)
{
    JSAtom atom = property_atom_of_impl(ctx, *name);
    if (atom == JS_ATOM_NULL || !property_atom_is_index(ctx, atom))
        return property_direct_data_and_free(ctx, object, atom);
    JSPropertyDescriptor descriptor;
    LkValue result = LK_EMPTY;
    if (JS_GetOwnProperty(ctx, &descriptor, lk_decode(object), atom) > 0) {
        if (!(descriptor.flags & JS_PROP_GETSET))
            result = lk_own(ctx, js_dup(descriptor.value));
        js_free_desc(ctx, &descriptor);
    }
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__JSObject__getDirectData(LkValue object, JSContext *ctx, LkValue name)
{
    return property_direct_data_and_free(ctx, object, JS_ValueToAtom(ctx, lk_decode(name)));
}

static bool property_is_own_enumerable(JSContext *ctx, LkValue object, JSAtom atom)
{
    int flags = 0;
    return JS_GetOwnPropertyFlagsInternal(ctx, &flags, property_object(object), atom) > 0 && (flags & JS_PROP_ENUMERABLE);
}

bool JSC__JSObject__isOwnEnumerable(LkValue object, JSContext *ctx, LkStringImpl *const *name)
{
    JSAtom atom = property_atom_of_impl(ctx, *name);
    if (atom == JS_ATOM_NULL)
        return false;
    bool result = property_is_own_enumerable(ctx, object, atom);
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__JSObject__getIfOwnEnumerable(LkValue object, JSContext *ctx, LkStringImpl *const *name)
{
    JSAtom atom = property_atom_of_impl(ctx, *name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue result = LK_EMPTY;
    if (property_is_own_enumerable(ctx, object, atom))
        result = lk_own(ctx, JS_GetProperty(ctx, lk_decode(object), atom));
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__JSObject__ownConstructor(LkValue object, JSContext *ctx)
{
    return property_own_descriptor_value(ctx, lk_decode(object), JS_ATOM_constructor, lk_decode(object));
}

LkValue JSC__JSObject__prototype(LkValue object, JSContext *ctx)
{
    return lk_own(ctx, JS_GetPrototype(ctx, lk_decode(object)));
}

LkValue JSC__JSObject__iteratorMethod(LkValue object, JSContext *ctx)
{
    JSValue method = JS_GetProperty(ctx, lk_decode(object), JS_ATOM_Symbol_iterator);
    if (JS_IsException(method) || JS_IsUndefined(method) || JS_IsNull(method))
        return LK_EMPTY;
    if (!JS_IsFunction(ctx, method)) {
        JS_FreeValue(ctx, method);
        JS_ThrowTypeError(ctx, "Symbol.iterator property should be callable");
        return LK_EMPTY;
    }
    return lk_own(ctx, method);
}

void JSC__JSObject__putToStringTag(LkValue object, JSContext *ctx, LkValue tag, bool is_writable)
{
    int flags = JS_PROP_CONFIGURABLE | (is_writable ? JS_PROP_WRITABLE : 0);
    property_put_and_free(ctx, object, JS_DupAtom(ctx, JS_ATOM_Symbol_toStringTag), tag, flags);
}

static JSValue property_function(JSContext *ctx, const EncodedSlice *name, const char *prefix, LkHostFunction *call)
{
    JSValue start = JS_NewString(ctx, prefix);
    if (JS_IsException(start))
        return start;
    JSValue end = lk_from_slice(ctx, *name);
    if (JS_IsException(end)) {
        JS_FreeValue(ctx, start);
        return end;
    }
    JSValue text = JS_ConcatString(ctx, start, end);
    if (JS_IsException(text))
        return text;
    JSValue function = lk_new_host_function(ctx, "", 0, call, false);
    if (JS_IsException(function)) {
        JS_FreeValue(ctx, text);
        return function;
    }
    if (JS_DefinePropertyValue(ctx, function, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, function);
        return JS_EXCEPTION;
    }
    return function;
}

void JSC__JSObject__putConstructor(LkValue prototype, JSContext *ctx, const EncodedSlice *name, LkHostFunction *call)
{
    JSValue constructor = property_function(ctx, name, "", call);
    if (JS_IsException(constructor))
        return;
    if (property_put_direct(ctx, constructor, JS_ATOM_prototype, lk_decode(prototype), 0) == 0)
        property_put_direct(ctx, lk_decode(prototype), JS_ATOM_constructor, constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_FreeValue(ctx, constructor);
}

void JSC__JSObject__putHiddenGetter(LkValue object, JSContext *ctx, const EncodedSlice *name, LkHostFunction *getter)
{
    JSAtom atom = property_atom_of_slice(ctx, name);
    if (atom == JS_ATOM_NULL)
        return;
    JSValue function = property_function(ctx, name, "get ", getter);
    if (!JS_IsException(function)) {
        JS_DefineProperty(ctx, lk_decode(object), atom, JS_UNDEFINED, function, JS_UNDEFINED,
            JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE);
        JS_FreeValue(ctx, function);
    }
    JS_FreeAtom(ctx, atom);
}

LkValue JSC__JSObject__getOwnProperty(LkValue object, JSContext *ctx, const EncodedSlice *name)
{
    return property_own_get_and_free(ctx, object, property_atom_of_slice(ctx, name));
}

LkValue JSC__JSObject__getOwnPropertyByImpl(LkValue object, JSContext *ctx, const LkStringImpl *name)
{
    return property_own_get_and_free(ctx, object, property_atom_of_impl(ctx, name));
}

LkValue JSC__JSObject__getProperty(LkValue object, JSContext *ctx, const EncodedSlice *name)
{
    return property_get_and_free(ctx, object, property_atom_of_slice(ctx, name));
}

LkValue JSC__JSObject__getPropertyByImpl(LkValue object, JSContext *ctx, const LkStringImpl *name)
{
    return property_get_and_free(ctx, object, property_atom_of_impl(ctx, name));
}

LkValue JSC__JSObject__getPropertyIfExists(LkValue object, JSContext *ctx, const EncodedSlice *name)
{
    return property_get_if_exists_and_free(ctx, object, property_atom_of_slice(ctx, name));
}

LkValue JSC__JSObject__getIfExistsNamedBy(LkValue object, JSContext *ctx, LkValue name)
{
    return property_get_if_exists_and_free(ctx, object, JS_ValueToAtom(ctx, lk_decode(name)));
}

LkValue JSC__JSObject__getOption(LkValue object, JSContext *ctx, const EncodedSlice *name)
{
    return property_get_unless_polluted_and_free(ctx, object, property_atom_of_slice(ctx, name), LK_EMPTY);
}

bool JSC__JSObject__setProperty(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    JSAtom atom = property_atom_of_slice(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    int result = JS_SetPropertyInternal(ctx, lk_decode(object), atom, lk_dup(value), 0);
    JS_FreeAtom(ctx, atom);
    return result >= 0;
}

LkValue JSC__JSObject__copyEnumerableProperties(LkValue object, JSContext *ctx, bool includes_inherited)
{
    PropertyList list = { 0 };
    JSValue source = lk_decode(object);
    int flags = JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_ENUM_ONLY;
    if (property_collect(ctx, &list, source, flags, includes_inherited, false) < 0) {
        property_list_free(ctx, &list);
        return LK_EMPTY;
    }
    JSValue copy = JS_NewObject(ctx);
    for (uint32_t i = 0; i < list.length && !JS_IsException(copy); i++) {
        JSValue value = JS_GetProperty(ctx, source, list.atoms[i]);
        if (JS_IsException(value) || property_put_direct(ctx, copy, list.atoms[i], value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, copy);
            copy = JS_EXCEPTION;
        }
        JS_FreeValue(ctx, value);
    }
    property_list_free(ctx, &list);
    return lk_own(ctx, copy);
}

bool JSC__JSObject__putDirectMayBeIndex(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    return property_put_and_free(ctx, object, property_atom_of_slice(ctx, name), value, JS_PROP_C_W_E);
}

bool JSC__JSObject__putDirectByIdentifier(LkValue object, JSContext *ctx, LkStringImpl *const *name, LkValue value)
{
    return property_put_and_free(ctx, object, property_atom_of_impl(ctx, *name), value, JS_PROP_C_W_E);
}

bool JSC__JSObject__putDirectUnderAtom(LkValue object, JSContext *ctx, LkValue atom, LkValue value)
{
    return property_put_and_free(ctx, object, JS_ValueToAtom(ctx, lk_decode(atom)), value, JS_PROP_C_W_E);
}

bool JSC__JSObject__putDirectNamedBy(LkValue object, JSContext *ctx, LkValue name, LkValue value)
{
    return property_put_and_free(ctx, object, JS_ValueToAtom(ctx, lk_decode(name)), value, JS_PROP_C_W_E);
}

void JSC__JSValue__put(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    property_put_and_free(ctx, object, property_atom_of_slice(ctx, name), value, JS_PROP_C_W_E);
}

void JSC__JSValue__putNonEnumerable(LkValue object, JSContext *ctx, const EncodedSlice *name, LkValue value)
{
    property_put_and_free(ctx, object, property_atom_of_slice(ctx, name), value, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

void JSC__JSValue__putToPropertyKey(LkValue object, JSContext *ctx, LkValue key, LkValue value)
{
    property_put_and_free(ctx, object, JS_ValueToAtom(ctx, lk_decode(key)), value, JS_PROP_C_W_E);
}

void JSC__JSValue__putMayBeIndex(LkValue object, JSContext *ctx, const BunString *key, LkValue value)
{
    property_put_and_free(ctx, object, property_atom_of_bun(ctx, key), value, JS_PROP_C_W_E);
}

bool JSC__JSValue__deleteProperty(LkValue target, JSContext *ctx, const EncodedSlice *name)
{
    if (!property_is_object(target))
        return false;
    JSAtom atom = property_atom_of_slice(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    int result = JS_DeleteProperty(ctx, lk_decode(target), atom, 0);
    JS_FreeAtom(ctx, atom);
    return result > 0;
}

LkValue JSC__JSValue__fastGet(LkValue value, JSContext *ctx, uint8_t name)
{
    if (!property_is_object(value))
        return PROPERTY_ABSENT;
    return property_get_unless_polluted(ctx, value, property_known_atom(ctx, name), PROPERTY_ABSENT);
}

LkValue JSC__JSValue__getIfPropertyExistsImpl(LkValue value, JSContext *ctx, const unsigned char *name, size_t length)
{
    if (!property_is_object(value))
        return PROPERTY_ABSENT;
    return property_get_unless_polluted_and_free(ctx, value, property_atom_of_characters(ctx, name, length, false), PROPERTY_ABSENT);
}

LkValue JSC__JSValue__getOwn(LkValue value, JSContext *ctx, const BunString *name)
{
    JSAtom atom = property_atom_of_bun(ctx, name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue target = lk_decode(value);
    LkValue result = LK_EMPTY;
    if (JS_IsObject(target)) {
        result = property_own_descriptor_value(ctx, target, atom, target);
    } else if (JS_IsString(target)) {
        uint32_t index;
        int64_t length = 0;
        if (atom == JS_ATOM_length) {
            if (js_get_length64(ctx, &length, target) == 0)
                result = lk_own(ctx, js_int64(length));
        } else if (JS_AtomIsArrayIndex(ctx, &index, atom) && js_get_length64(ctx, &length, target) == 0 && index < length) {
            result = lk_own(ctx, JS_GetProperty(ctx, target, atom));
        }
    } else if (JS_IsUndefined(target) || JS_IsNull(target)) {
        JS_ThrowTypeError(ctx, "%s is not an object", JS_IsNull(target) ? "null" : "undefined");
    } else {
        JSValue prototype = js_dup(JS_GetPrototypePrimitive(ctx, target));
        if (JS_IsObject(prototype))
            result = property_own_descriptor_value(ctx, prototype, atom, target);
        JS_FreeValue(ctx, prototype);
    }
    JS_FreeAtom(ctx, atom);
    return result;
}

bool JSC__JSValue__hasOwnPropertyValue(LkValue value, JSContext *ctx, LkValue key)
{
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(key));
    if (atom == JS_ATOM_NULL)
        return false;
    int found = JS_GetOwnPropertyInternal(ctx, NULL, property_object(value), atom);
    JS_FreeAtom(ctx, atom);
    return found > 0;
}

LkValue JSC__JSValue__keys(JSContext *ctx, LkValue value)
{
    return lk_own(ctx, JS_GetOwnPropertyNames2(ctx, lk_decode(value), JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY, JS_ITERATOR_KIND_KEY));
}

LkValue JSC__JSValue__values(JSContext *ctx, LkValue value)
{
    return lk_own(ctx, JS_GetOwnPropertyNames2(ctx, lk_decode(value), JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY, JS_ITERATOR_KIND_VALUE));
}

static bool property_follow_path(JSContext *ctx, JSValue *current, JSAtom atom)
{
    JSValue next = JS_UNINITIALIZED;
    bool failed = atom == JS_ATOM_NULL;
    if (!failed && !JS_IsUndefined(*current) && !JS_IsNull(*current)) {
        JSValue object = JS_ToObject(ctx, *current);
        int found = JS_IsException(object) ? -1 : JS_HasProperty(ctx, object, atom);
        if (found > 0) {
            next = JS_GetProperty(ctx, object, atom);
            failed = JS_IsException(next);
        } else {
            failed = found < 0;
        }
        JS_FreeValue(ctx, object);
    }
    JS_FreeAtom(ctx, atom);
    JS_FreeValue(ctx, *current);
    *current = failed ? JS_UNINITIALIZED : next;
    return !failed && !JS_IsUninitialized(next);
}

static bool property_is_separator(uint32_t c)
{
    return c == '[' || c == ']' || c == '.';
}

static uint32_t property_unit(const LkStringView *view, size_t i)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
}

static void property_walk_string_path(JSContext *ctx, JSValue *current, const LkStringView *path)
{
    size_t length = path->length;
    size_t i = 0;
    size_t j = 0;
    if (!length || property_unit(path, 0) == '.') {
        if (!property_follow_path(ctx, current, JS_DupAtom(ctx, JS_ATOM_empty_string)) || !length)
            return;
    }
    while (i < length) {
        uint32_t c = property_unit(path, i);
        while (property_is_separator(c)) {
            i++;
            if (i == length) {
                if (c == '.') {
                    property_follow_path(ctx, current, JS_DupAtom(ctx, JS_ATOM_empty_string));
                } else if (!j) {
                    JS_FreeValue(ctx, *current);
                    *current = JS_UNINITIALIZED;
                }
                return;
            }
            uint32_t previous = c;
            c = property_unit(path, i);
            if (previous == '.' && c == '.' && !property_follow_path(ctx, current, JS_DupAtom(ctx, JS_ATOM_empty_string)))
                return;
        }
        j = i;
        while (j < length && !property_is_separator(property_unit(path, j)))
            j++;
        const uint8_t *start = (const uint8_t *)path->characters + i * (path->is_16_bit ? 2 : 1);
        if (!property_follow_path(ctx, current, property_atom_of_characters(ctx, start, j - i, path->is_16_bit)))
            return;
        i = j;
    }
}

static void property_walk_array_path(JSContext *ctx, JSValue *current, JSValueConst path)
{
    int64_t length;
    bool failed = js_get_length64(ctx, &length, path) < 0;
    for (int64_t i = 0; !failed && i < length; i++) {
        JSValue item = JS_GetPropertyInt64(ctx, path, i);
        if (!JS_IsString(item) && !JS_IsNumber(item)) {
            failed = true;
            JS_FreeValue(ctx, item);
            break;
        }
        JSAtom atom = JS_ValueToAtom(ctx, item);
        JS_FreeValue(ctx, item);
        if (!property_follow_path(ctx, current, atom))
            return;
    }
    if (failed) {
        JS_FreeValue(ctx, *current);
        *current = JS_UNINITIALIZED;
    }
}

LkValue JSC__JSValue__getIfPropertyExistsFromPath(LkValue value, JSContext *ctx, LkValue path)
{
    JSValue current = lk_dup(value);
    JSValue route = lk_decode(path);
    LkStringView view;
    if (lk_view(ctx, route, &view)) {
        size_t size = view.length * (view.is_16_bit ? 2 : 1);
        void *characters = property_alloc(size);
        memcpy(characters, view.characters, size);
        view.characters = characters;
        property_walk_string_path(ctx, &current, &view);
        free(characters);
    } else {
        int is_array = js_is_array(ctx, route);
        if (is_array > 0) {
            property_walk_array_path(ctx, &current, route);
        } else {
            JS_FreeValue(ctx, current);
            current = JS_UNINITIALIZED;
        }
    }
    if (JS_IsUninitialized(current))
        return LK_EMPTY;
    return lk_own(ctx, current);
}

/// `Headers` and `Blob` instances are not told apart from other objects: only the unit that registers
/// those classes knows them. They answer with their `length` property, like any object.
double JSC__JSValue__getLengthIfPropertyExistsInternal(LkValue value, JSContext *ctx)
{
    if (!lk_is_heap(value))
        return 0;
    JSValue target = lk_decode(value);
    if (JS_IsString(target)) {
        int64_t length;
        return js_get_length64(ctx, &length, target) < 0 ? 0 : length;
    }
    if (!JS_IsObject(target))
        return INFINITY;
    JSObject *p = JS_VALUE_GET_OBJ(target);
    if (js_class_of(p) == JS_CLASS_ARRAY) {
        int64_t length;
        return js_get_length64(ctx, &length, target) < 0 ? 0 : length;
    }
    if (is_typed_array(js_class_of(p)))
        return js_elements_length(p);
    if (js_class_of(p) == JS_CLASS_MAP || js_class_of(p) == JS_CLASS_SET || js_class_of(p) == JS_CLASS_WEAKMAP)
        return js_fields(p, map_state)->record_count;
    if (js_class_of(p) == JS_CLASS_ARRAY_BUFFER || js_class_of(p) == JS_CLASS_SHARED_ARRAY_BUFFER)
        return js_fields(p, array_buffer)->byte_length;
    if (JS_HasProperty(ctx, target, JS_ATOM_length) > 0) {
        JSValue length = JS_GetProperty(ctx, target, JS_ATOM_length);
        double result = 0;
        if (JS_IsException(length) || JS_ToFloat64(ctx, &result, length) < 0)
            result = 0;
        JS_FreeValue(ctx, length);
        return result;
    }
    return JS_HasException(ctx) ? 0 : INFINITY;
}

/// A `Structure*` is a plain object that nobody else can reach. Its own properties, in order and all
/// `undefined`, are the slots, and its prototype is the prototype of the objects made from it. It shares
/// its shape with them, so the engine copies the shape before it changes an object that has it.
LkValue JSC__JSFinalObject__structure(LkValue object)
{
    JSContext *ctx = property_context();
    return property_template(ctx, property_pin(ctx, property_object(object)));
}

static uint32_t property_structure_place(const PropertyStructure *structures, uint32_t capacity, const JSShape *sh)
{
    uint32_t i = property_hash((uint32_t)((uintptr_t)sh >> 3), capacity);
    while (structures[i].shape && structures[i].shape != sh)
        i = (i + 1) & (capacity - 1);
    return i;
}

/// A number per address of a shape, so that two shapes that are alive never share one. No number is
/// given out twice. The table is emptied when it is full: a shape that lives on then gets a new number,
/// which costs Rust a look-up. The multiplier is odd: it loses nothing and spreads the bits that Rust
/// picks a cache line by.
uint32_t JSC__JSFinalObject__structureID(LkValue object)
{
    const JSShape *sh = property_object(object)->shape;
    PropertyCache *cache = property_cache(lk_thread_runtime->rt);
    uint32_t capacity = 2 * PROPERTY_STRUCTURE_LIMIT;
    if (!cache->structures)
        cache->structures = property_alloc(sizeof(*cache->structures) * capacity);
    if (cache->structure_count == PROPERTY_STRUCTURE_LIMIT) {
        memset(cache->structures, 0, sizeof(*cache->structures) * capacity);
        cache->structure_count = 0;
    }
    uint32_t i = property_hash((uint32_t)((uintptr_t)sh >> 3), capacity);
    while (cache->structures[i].shape && cache->structures[i].shape != sh)
        i = (i + 1) & (capacity - 1);
    if (!cache->structures[i].shape) {
        cache->structures[i] = (PropertyStructure){ sh, ++cache->last_structure * 0x9E3779B1u };
        cache->structure_count++;
    }
    return cache->structures[i].id;
}

size_t JSC__JSFinalObject__slotCount(LkValue object)
{
    return property_object(object)->shape->prop_count;
}

uint32_t JSC__JSFinalObject__inlineSize(LkValue object)
{
    return property_object(object)->shape->prop_count;
}

uint32_t JSC__JSFinalObject__outOfLineSize(LkValue object)
{
    return 0;
}

size_t JSC__Structure__slotCount(LkValue structure)
{
    return property_object(structure)->shape->prop_count;
}

size_t JSC__Structure__inlineCapacity(LkValue structure)
{
    return property_object(structure)->shape->prop_count;
}

uint8_t JSC__JSFinalObject__listing(LkValue object)
{
    JSObject *p = property_object(object);
    if (property_features(property_context(), p) & (PROPERTY_NOT_PLAIN | PROPERTY_HAS_LAZY | PROPERTY_HAS_INDEX))
        return PROPERTY_LISTING_NONE;
    return p->shape->is_hashed ? PROPERTY_LISTING_OF_STRUCTURE : PROPERTY_LISTING_OF_OBJECT;
}

bool JSC__JSFinalObject__hasOnlyEnumerableSlots(LkValue object)
{
    uint32_t others = PROPERTY_NOT_PLAIN | PROPERTY_HAS_LAZY | PROPERTY_HAS_INDEX | PROPERTY_HAS_ACCESSOR | PROPERTY_HAS_HIDDEN | PROPERTY_HAS_SYMBOL;
    return !(property_features(property_context(), property_object(object)) & others);
}

size_t JSC__JSFinalObject__copyEnumerableSlots(LkValue object, JSContext *ctx, PropertyOwn *properties)
{
    property_sweep(JS_GetRuntime(ctx));
    JSShape *sh = property_object(object)->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    size_t count = 0;
    for (uint32_t i = 0; i < sh->prop_count; i++, prs++) {
        if (prs->atom == JS_ATOM_NULL || !(prs->flags & JS_PROP_ENUMERABLE))
            continue;
        if (JS_AtomGetKind(ctx, prs->atom) != JS_ATOM_KIND_STRING || property_atom_is_index(ctx, prs->atom))
            continue;
        properties[count++] = (PropertyOwn){ property_impl(ctx, prs->atom), (int32_t)i };
    }
    return count;
}

static JSProperty *property_slot(LkValue object, uint32_t index)
{
    JSObject *p = property_object(object);
    if (index >= p->shape->prop_count)
        return NULL;
    JSShapeProperty *prs = get_shape_prop(p->shape) + index;
    if (prs->atom == JS_ATOM_NULL || (prs->flags & (JS_PROP_TMASK | JS_PROP_LENGTH)))
        return NULL;
    return &p->prop[index];
}

LkValue JSC__JSFinalObject__slot(LkValue object, int32_t slot)
{
    JSProperty *pr = property_slot(object, slot);
    return pr ? lk_own_runtime(lk_thread_runtime, js_dup(pr->u.value)) : LK_EMPTY;
}

LkValue JSC__JSFinalObject__inlineSlot(LkValue object, uint32_t index)
{
    return JSC__JSFinalObject__slot(object, index);
}

void JSC__JSFinalObject__setSlot(LkValue object, JSContext *ctx, int32_t slot, LkValue value)
{
    JSProperty *pr = property_slot(object, slot);
    if (!pr)
        abort();
    js_write_value(ctx, JS_VALUE_GET_OBJ(lk_decode(object)), pr, lk_dup(value));
}

void JSC__JSFinalObject__setInlineSlot(LkValue object, JSContext *ctx, uint32_t index, LkValue value)
{
    JSC__JSFinalObject__setSlot(object, ctx, index, value);
}

LkValue JSC__JSFinalObject__createBlank(JSContext *ctx, LkValue shape)
{
    return lk_own(ctx, property_from_shape(ctx, property_object(shape)->shape, NULL));
}

LkValue JSC__JSFinalObject__createWithRoomFor(JSContext *ctx, size_t property_count)
{
    return lk_own(ctx, JS_NewObject(ctx));
}

/// Removes a property without compacting the others, so that the slots keep their numbers.
static void property_delete_keeping_slots(JSContext *ctx, JSObject *p, JSAtom atom)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, atom);
    if (!prs || !(prs->flags & JS_PROP_CONFIGURABLE))
        return;
    uint32_t index = prs - get_shape_prop(p->shape);
    if (js_shape_prepare_update(ctx, p, &prs))
        return;
    JSShape *sh = p->shape;
    intptr_t bucket = hash_atom(atom, sh->prop_hash_mask, sh->prop_hash_seed);
    JSShapeProperty *previous = NULL;
    for (uint32_t h = prop_hash_end(sh)[-bucket - 1]; h && h != index + 1; h = previous->hash_next)
        previous = &get_shape_prop(sh)[h - 1];
    if (previous)
        previous->hash_next = prs->hash_next;
    else
        prop_hash_end(sh)[-bucket - 1] = prs->hash_next;
    sh->deleted_prop_count++;
    free_property(ctx->rt, pr, prs->flags);
    JS_FreeAtom(ctx, prs->atom);
    prs->flags = 0;
    prs->atom = JS_ATOM_NULL;
    pr->u.value = JS_UNDEFINED;
}

bool JSC__JSFinalObject__deleteProperty(LkValue object, JSContext *ctx, const EncodedSlice *name)
{
    JSAtom atom = property_atom_of_slice(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    bool deleted = true;
    if (property_is_plain(property_object(object)))
        property_delete_keeping_slots(ctx, property_object(object), atom);
    else
        deleted = JS_DeleteProperty(ctx, lk_decode(object), atom, 0) >= 0;
    JS_FreeAtom(ctx, atom);
    return deleted && !JS_HasException(ctx);
}

LkValue JSC__JSFinalObject__shape(LkValue object)
{
    JSContext *ctx = property_context();
    JSObject *p = property_object(object);
    return property_is_clonable(ctx, p) ? property_template(ctx, property_pin(ctx, p)) : LK_EMPTY;
}

/// quickjs has no dictionary mode: every number of properties can share a shape.
bool JSC__Structure__makesDictionary(size_t property_count)
{
    return false;
}

LkValue JSC__Structure__emptyWithRoomFor(JSContext *ctx, size_t property_count)
{
    return lk_own(ctx, JS_NewObject(ctx));
}

static JSValue property_object_of_names(JSContext *ctx, JSValueConst prototype, LkStringImpl *const *names,
    size_t length, const LkValue *values, int flags)
{
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_OBJECT);
    for (size_t i = 0; i < length && !JS_IsException(object); i++) {
        JSAtom atom = property_atom_of_impl(ctx, names[i]);
        JSValue value = values ? lk_decode(values[i]) : JS_UNDEFINED;
        if (atom == JS_ATOM_NULL || property_put_direct(ctx, object, atom, value, flags) < 0) {
            JS_FreeValue(ctx, object);
            object = JS_EXCEPTION;
        }
        JS_FreeAtom(ctx, atom);
    }
    return object;
}

typedef struct PropertyImpls {
    LkStringImpl *const *ptr;
    size_t len;
} PropertyImpls;

typedef struct PropertyValues {
    const LkValue *ptr;
    size_t len;
} PropertyValues;

typedef struct PropertyBytes {
    const uint8_t *ptr;
    size_t len;
} PropertyBytes;

typedef struct PropertyUnits {
    const uint16_t *ptr;
    size_t len;
} PropertyUnits;

LkValue JSC__Structure__createWithPermanentProperties(JSContext *ctx, LkValue prototype, const PropertyImpls *names)
{
    JSValue object = property_object_of_names(ctx, lk_decode(prototype), names->ptr, names->len, NULL,
        JS_PROP_WRITABLE | JS_PROP_ENUMERABLE);
    if (!JS_IsException(object))
        property_pin(ctx, JS_VALUE_GET_OBJ(object));
    return lk_own(ctx, object);
}

LkValue JSC__Structure__createDictionary(JSContext *ctx, const PropertyImpls *names)
{
    JSValue object = property_object_of_names(ctx, ctx->class_proto[JS_CLASS_OBJECT], names->ptr, names->len, NULL, JS_PROP_C_W_E);
    if (!JS_IsException(object))
        property_pin(ctx, JS_VALUE_GET_OBJ(object));
    return lk_own(ctx, object);
}

LkValue JSC__JSFinalObject__createDictionary(JSContext *ctx, const PropertyImpls *names, const PropertyValues *values)
{
    if (names->len != values->len)
        abort();
    return lk_own(ctx, property_object_of_names(ctx, ctx->class_proto[JS_CLASS_OBJECT], names->ptr, names->len, values->ptr, JS_PROP_C_W_E));
}

static LkValue property_existing_transition(JSContext *ctx, LkValue shape, JSAtom atom)
{
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue result = LK_EMPTY;
    if (!property_atom_is_index(ctx, atom)) {
        JSShape *next = find_hashed_shape_prop(ctx->rt, property_object(shape)->shape, atom, JS_PROP_C_W_E);
        if (next)
            result = property_template(ctx, next);
    }
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__Structure__existingTransitionLatin1(LkValue shape, JSContext *ctx, const PropertyBytes *name)
{
    return property_existing_transition(ctx, shape, property_atom_of_characters(ctx, name->ptr, name->len, false));
}

LkValue JSC__Structure__existingTransitionUTF16(LkValue shape, JSContext *ctx, const PropertyUnits *name)
{
    return property_existing_transition(ctx, shape, property_atom_of_characters(ctx, name->ptr, name->len, true));
}

static void property_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    PropertyRealm *realm = opaque;
    for (int i = 0; i < PROPERTY_HEADER_SHAPES; i++)
        if (realm->headers[i].used)
            JS_MarkValue(rt, realm->headers[i].shape, mark);
}

static void property_realm_forget(JSRuntime *rt, PropertyRealm *realm)
{
    for (int i = 0; i < PROPERTY_HEADER_SHAPES; i++) {
        PropertyHeaderShape *entry = &realm->headers[i];
        if (!entry->used)
            continue;
        entry->used = false;
        JS_FreeValueRT(rt, entry->shape);
        free(entry->names);
        entry->names = NULL;
    }
    for (uint32_t i = 0; i < realm->prototype_count; i++)
        JS_FreeAtomRT(rt, realm->prototype_names[i]);
    free(realm->prototype_names);
    realm->prototype_names = NULL;
    realm->prototype_count = 0;
}

static void property_realm_release(JSRuntime *rt, void *opaque)
{
    property_realm_forget(rt, opaque);
}

static const LkStateOps property_realm_ops = {
    .size = sizeof(PropertyRealm),
    .mark = property_realm_mark,
    .release = property_realm_release,
};

static PropertyRealm *property_realm(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_PROPERTY, &property_realm_ops);
}

static bool property_prototype_is_unchanged(JSContext *ctx, const PropertyRealm *realm)
{
    JSShape *sh = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT])->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    uint32_t count = 0;
    for (uint32_t i = 0; i < sh->prop_count; i++, prs++) {
        if (prs->atom == JS_ATOM_NULL)
            continue;
        if (count == realm->prototype_count || realm->prototype_names[count] != prs->atom)
            return false;
        count++;
    }
    return count == realm->prototype_count;
}

static void property_prototype_remember(JSContext *ctx, PropertyRealm *realm)
{
    JSShape *sh = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT])->shape;
    JSShapeProperty *prs = get_shape_prop(sh);
    realm->prototype_names = property_alloc(sizeof(*realm->prototype_names) * sh->prop_count);
    for (uint32_t i = 0; i < sh->prop_count; i++, prs++)
        if (prs->atom != JS_ATOM_NULL)
            realm->prototype_names[realm->prototype_count++] = JS_DupAtom(ctx, prs->atom);
}

LkValue JSC__Structure__forRequestHeaders(JSContext *ctx, const PropertyBytes *names)
{
    PropertyRealm *realm = property_realm(ctx);
    if (!property_prototype_is_unchanged(ctx, realm))
        return LK_EMPTY;
    for (int i = 0; i < PROPERTY_HEADER_SHAPES; i++) {
        PropertyHeaderShape *entry = &realm->headers[i];
        if (entry->used && entry->length == names->len && !memcmp(entry->names, names->ptr, names->len))
            return lk_own(ctx, js_dup(entry->shape));
    }
    return LK_EMPTY;
}

void JSC__Structure__rememberForRequestHeaders(JSContext *ctx, const PropertyBytes *names, LkValue object)
{
    JSObject *p = property_object(object);
    if (!p->shape->is_hashed || !property_is_clonable(ctx, p))
        return;
    PropertyRealm *realm = property_realm(ctx);
    if (!property_prototype_is_unchanged(ctx, realm)) {
        property_realm_forget(ctx->rt, realm);
        property_prototype_remember(ctx, realm);
    }
    JSValue shape = property_from_shape(ctx, p->shape, NULL);
    if (JS_IsException(shape))
        return;
    PropertyHeaderShape *entry = &realm->headers[realm->next_header++ % PROPERTY_HEADER_SHAPES];
    if (entry->used) {
        JS_FreeValue(ctx, entry->shape);
        free(entry->names);
    }
    entry->names = property_alloc(names->len);
    memcpy(entry->names, names->ptr, names->len);
    entry->length = names->len;
    entry->shape = shape;
    entry->used = true;
}

LkValue JSC__JSFinalObject__shapeForCopy(LkValue source, JSContext *ctx)
{
    JSObject *p = property_object(source);
    if (!property_is_clonable(ctx, p) || p->shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]))
        return LK_EMPTY;
    return property_template(ctx, property_pin(ctx, p));
}

LkValue JSC__JSFinalObject__tryCopy(LkValue source, JSContext *ctx, LkValue shape)
{
    JSObject *p = property_object(source);
    if (!property_is_plain(p) || p->shape != property_object(shape)->shape)
        return LK_EMPTY;
    if (property_features(ctx, p) & (PROPERTY_HAS_ACCESSOR | PROPERTY_HAS_LAZY))
        return LK_EMPTY;
    return lk_own(ctx, property_from_shape(ctx, p->shape, p));
}

LkValue JSC__JSFinalObject__tryCopySlots(LkValue source, JSContext *ctx, LkValue shape)
{
    JSObject *p = property_object(source);
    JSShape *to = property_object(shape)->shape;
    JSShape *from = p->shape;
    uint32_t others = PROPERTY_NOT_PLAIN | PROPERTY_HAS_LAZY | PROPERTY_HAS_INDEX | PROPERTY_HAS_ACCESSOR | PROPERTY_HAS_HIDDEN | PROPERTY_HAS_SYMBOL | PROPERTY_HAS_DELETED;
    if (!from->is_hashed || (property_features(ctx, p) & others) || from->prop_count != to->prop_count)
        return LK_EMPTY;
    for (uint32_t i = 0; i < from->prop_count; i++)
        if (get_shape_prop(from)[i].atom != get_shape_prop(to)[i].atom)
            return LK_EMPTY;
    return lk_own(ctx, property_from_shape(ctx, to, p));
}

LkValue JSC__JSObject__tryCopyEnumerableProperties(LkValue source, JSContext *ctx)
{
    JSObject *p = property_object(source);
    if (property_features(ctx, p) & (PROPERTY_NOT_PLAIN | PROPERTY_HAS_LAZY | PROPERTY_HAS_INDEX | PROPERTY_HAS_ACCESSOR))
        return LK_EMPTY;
    JSValue copy = JS_NewObject(ctx);
    JSShape *sh = p->shape;
    for (uint32_t i = 0; i < sh->prop_count && !JS_IsException(copy); i++) {
        JSShapeProperty *prs = get_shape_prop(sh) + i;
        if (prs->atom == JS_ATOM_NULL || !(prs->flags & JS_PROP_ENUMERABLE) || JS_AtomGetKind(ctx, prs->atom) != JS_ATOM_KIND_STRING)
            continue;
        if (property_put_direct(ctx, copy, prs->atom, p->prop[i].u.value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, copy);
            copy = JS_EXCEPTION;
        }
    }
    return lk_own(ctx, copy);
}

/// There is no code that is compiled ahead of time, so there is no object of that kind: these four
/// answer as the C++ does in a build without it.
ssize_t JSC__CompiledObject__copyEnumerableFields(LkValue object, JSContext *ctx, PropertyOwn *properties,
    size_t capacity, void *values, bool refuses_others)
{
    return -1;
}

ssize_t JSC__CompiledObject__stringFields(LkValue object, void *fields, size_t capacity)
{
    return -1;
}

LkValue JSC__CompiledObject__tryCopy(LkValue source, JSContext *ctx, bool only_if_flat)
{
    return LK_EMPTY;
}

void JSC__CompiledObject__rememberStructureOfCopy(LkValue source, JSContext *ctx, LkValue copy)
{
}

/// `getOwnNonIndexProperties` of Node, with its `PropertyFilter`: the own keys of an object that are no index.
LkValue jsFunctionGetOwnNonIndexProperties(JSContext *ctx, LkCallFrame *frame)
{
    enum { ONLY_ENUMERABLE = 1 << 1, SKIP_STRINGS = 1 << 3, SKIP_SYMBOLS = 1 << 4 };
    LkValue object = lk_own(ctx, JS_ToObject(ctx, frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED));
    int32_t filter;
    if (object == LK_EMPTY || JS_ToInt32(ctx, &filter, frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED) < 0)
        return LK_EMPTY;
    int flags = (filter & SKIP_STRINGS ? 0 : JS_GPN_STRING_MASK) | (filter & SKIP_SYMBOLS ? 0 : JS_GPN_SYMBOL_MASK)
        | (filter & ONLY_ENUMERABLE ? JS_GPN_ENUM_ONLY : 0);
    JSValue keys = JS_NewArray(ctx);
    if (JS_IsException(keys) || !(flags & (JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK)))
        return lk_own(ctx, keys);
    PropertyList list = { 0 };
    bool succeeded = property_collect_own(ctx, &list, lk_decode(object), flags, true, false) == 0;
    for (uint32_t i = 0; i < list.length && succeeded; i++)
        succeeded = JS_DefinePropertyValueUint32(ctx, keys, i, JS_AtomToValue(ctx, list.atoms[i]), JS_PROP_C_W_E) >= 0;
    property_list_free(ctx, &list);
    if (succeeded)
        return lk_own(ctx, keys);
    JS_FreeValue(ctx, keys);
    return LK_EMPTY;
}
