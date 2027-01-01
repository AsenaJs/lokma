/* JSAtom support */

#define JS_ATOM_TAG_INT (1U << 31)
#define JS_ATOM_MAX_INT (JS_ATOM_TAG_INT - 1)
#define JS_ATOM_MAX     ((1U << 30) - 1)

/* return the max count from the hash size */
#define JS_ATOM_COUNT_RESIZE(n) ((n) * 2)

#ifdef LOKMA_SHARES_NAMES
static inline uint32_t js_shared_hash_step(uint32_t h, uint32_t c)
{
    return (h ^ c) * 0x01000193u;
}

/// Where a text stands in `shapes`: from its length, its first two and its last letter.
static inline uint32_t js_shared_shape(uint32_t len, uint32_t first, uint32_t second, uint32_t last)
{
    return (len * 0x2f1u + first * 0x3b5u + second * 0x1c9fu + last * 0x65u) & (32 * 1024 - 1);
}

#define JS_SHARED_HASH_SEED 0x811c9dc5u

/// Whether a text with this length and these letters can be a built-in name. Nearly every other text is not.
static inline bool js_may_be_shared_name(const JSSharedNames *names, size_t len, uint32_t first, uint32_t second, uint32_t last)
{
    uint32_t shape = js_shared_shape(len, first, second, last);

    return len <= names->longest && names->shapes[shape / 32] >> shape % 32 & 1;
}

/// The built-in name with the text of `str`, or JS_ATOM_NULL. A name that is found while source is compiled or a script runs gets its
/// copy, so that the next lookup finds it in the table of the runtime; the names that only make a context stay shared.
static no_inline JSAtom js_find_shared_name(const JSSharedNames *names, const JSString *str)
{
    size_t len = str->len;
    uint32_t h = JS_SHARED_HASH_SEED;
    JSAtom i;

    for (size_t k = 0; k < len; k++)
        h = js_shared_hash_step(h, string_get(str, k));
    for (i = names->bucket[h % JS_SHARED_BUCKETS]; i; i = names->next[i]) {
        const JSString *p = names->str[i];
        size_t k = 0;
        if (p->len != len)
            continue;
        while (k < len && str8(p)[k] == string_get(str, k))
            k++;
        if (k == len)
            return i;
    }
    return JS_ATOM_NULL;
}
#endif

static inline bool __JS_AtomIsConst(JSAtom v)
{
    return (int32_t)v < JS_ATOM_END;
}

static inline bool __JS_AtomIsTaggedInt(JSAtom v)
{
    return (v & JS_ATOM_TAG_INT) != 0;
}

static inline JSAtom __JS_AtomFromUInt32(uint32_t v)
{
    return v | JS_ATOM_TAG_INT;
}

static inline uint32_t __JS_AtomToUInt32(JSAtom atom)
{
    return atom & ~JS_ATOM_TAG_INT;
}

static inline int is_num(int c)
{
    return c >= '0' && c <= '9';
}

/* return true if the string is a number n with 0 <= n <= 2^32-1 */
static inline bool is_num_string(uint32_t *pval, JSString *p)
{
    uint32_t n;
    uint64_t n64;
    int c, i, len;

    len = p->len;
    if (len == 0 || len > 10)
        return false;
    c = string_get(p, 0);
    if (is_num(c)) {
        if (c == '0') {
            if (len != 1)
                return false;
            n = 0;
        } else {
            n = c - '0';
            for(i = 1; i < len; i++) {
                c = string_get(p, i);
                if (!is_num(c))
                    return false;
                n64 = (uint64_t)n * 10 + (c - '0');
                if ((n64 >> 32) != 0)
                    return false;
                n = n64;
            }
        }
        *pval = n;
        return true;
    } else {
        return false;
    }
}

// in the seed of the hash of a string that has a character above 255
#define JS_HASH_SEED_WIDE 0x100

// The string hash is keyed, so that a script cannot compute strings that
// end up in the same bucket of a hash table. |h| keeps apart the hashes of
// equal strings of different kinds.
static inline uint32_t hash_string8(JSRuntime *rt, const uint8_t *str,
                                    size_t len, uint32_t h)
{
    return wyhash(rt->hash_key, h, str, len);
}

// hashes |len| characters that all fit in 8 bits as hash_string8() would
static void hash_string16_narrow(WyHash *s, const uint16_t *str, size_t len)
{
    uint8_t buf[64];
    size_t i, n;

    while (len > 0) {
        n = len < sizeof(buf) ? len : sizeof(buf);
        for (i = 0; i < n; i++)
            buf[i] = str[i];
        wyhash_update(s, buf, n);
        str += n;
        len -= n;
    }
}

// equal strings must have equal hashes, whether they are stored with 8 or
// with 16 bits per character
static inline uint32_t hash_string16(JSRuntime *rt, const uint16_t *str,
                                     size_t len, uint32_t h)
{
    uint32_t c;
    WyHash s;
    size_t i;

    c = 0;
    for (i = 0; i < len; i++)
        c |= str[i];
    if (c > 0xFF) {
        // no 8-bit string is equal to this one
        return wyhash(rt->hash_key, h | JS_HASH_SEED_WIDE,
                      str, len * sizeof(*str));
    }
    wyhash_init(&s, rt->hash_key, h, len);
    hash_string16_narrow(&s, str, len);
    return wyhash_fini(&s);
}

static uint32_t hash_string(JSRuntime *rt, JSString *str, uint32_t h)
{
    js_count_steps(rt, js_steps_of_bytes(str->len));
    if (str->is_wide_char)
        h = hash_string16(rt, str16(str), str->len, h);
    else
        h = hash_string8(rt, str8(str), str->len, h);
    return h;
}

static no_inline uint32_t js_string_hash_slow(JSRuntime *rt, JSString *p)
{
    uint32_t h;

    if (p->atom_type == JS_ATOM_TYPE_STRING)
        return p->hash; // an atom whose hash is zero
    h = hash_string(rt, p, JS_ATOM_TYPE_STRING) & JS_ATOM_HASH_MASK;
    // the string of a symbol has no room for the hash in its header
    if (p->atom_type == 0)
        p->hash = h;
    return h;
}

// The hash that a string has in the atom table, also if it is not in it.
// A string that is not an atom keeps the hash in its header, where zero
// means that it is not known yet; an atom has it there anyway. The string
// must not change afterwards, see JS_ConcatString2().
static inline uint32_t js_string_hash(JSRuntime *rt, JSString *p)
{
    if (likely(p->atom_type <= JS_ATOM_TYPE_STRING && p->hash != 0))
        return p->hash;
    return js_string_hash_slow(rt, p);
}

// true if a character of |val| does not fit in 8 bits
static bool string_rope_is_wide(JSValueConst val)
{
    JSStringRope *r;
    JSString *p;
    uint32_t i;

    if (JS_VALUE_GET_TAG(val) == JS_TAG_STRING) {
        p = JS_VALUE_GET_STRING(val);
        if (p->is_wide_char) {
            for (i = 0; i < p->len; i++) {
                if (str16(p)[i] > 0xFF)
                    return true;
            }
        }
        return false;
    }
    r = JS_VALUE_GET_STRING_ROPE(val);
    if (!r->is_wide_char)
        return false;
    return string_rope_is_wide(r->left) || string_rope_is_wide(r->right);
}

typedef struct {
    WyHash s;
    bool is_wide;
} JSRopeHash;

static void hash_rope_update(JSRopeHash *t, JSValueConst val)
{
    uint16_t buf[32];
    JSStringRope *r;
    JSString *p;
    uint32_t i, j, n;

    if (JS_VALUE_GET_TAG(val) != JS_TAG_STRING) {
        r = JS_VALUE_GET_STRING_ROPE(val);
        hash_rope_update(t, r->left);
        hash_rope_update(t, r->right);
        return;
    }
    p = JS_VALUE_GET_STRING(val);
    if (p->is_wide_char == t->is_wide) {
        // as the characters are in memory, like hash_string() has them
        wyhash_update(&t->s, strv(p), (size_t)p->len << p->is_wide_char);
    } else if (p->is_wide_char) {
        hash_string16_narrow(&t->s, str16(p), p->len);
    } else {
        for (i = 0; i < p->len; i += n) {
            n = min_uint32(p->len - i, countof(buf));
            for (j = 0; j < n; j++)
                buf[j] = str8(p)[i + j];
            wyhash_update(&t->s, buf, n * sizeof(buf[0]));
        }
    }
}

// same as hash_string() of the string that the rope stands for
static uint32_t hash_string_rope(JSRuntime *rt, JSValueConst val, uint32_t h)
{
    JSRopeHash t;
    size_t len;

    if (JS_VALUE_GET_TAG(val) == JS_TAG_STRING)
        len = JS_VALUE_GET_STRING(val)->len;
    else
        len = JS_VALUE_GET_STRING_ROPE(val)->len;
    js_count_steps(rt, js_steps_of_letters(len));
    t.is_wide = string_rope_is_wide(val);
    if (t.is_wide)
        h |= JS_HASH_SEED_WIDE;
    wyhash_init(&t.s, rt->hash_key, h, len << t.is_wide);
    hash_rope_update(&t, val);
    return wyhash_fini(&t.s);
}

static __maybe_unused void JS_DumpString(JSRuntime *rt, JSString *p)
{
    int i, c, sep;

    if (p == NULL) {
        printf("<null>");
        return;
    }
    if (JS_REF_COUNT(p) != 1)
        printf("%d", JS_REF_COUNT(p));
    if (p->is_wide_char)
        putchar('L');
    sep = '\"';
    putchar(sep);
    for(i = 0; i < p->len; i++) {
        c = string_get(p, i);
        if (c == sep || c == '\\') {
            putchar('\\');
            putchar(c);
        } else if (c >= ' ' && c <= 126) {
            putchar(c);
        } else if (c == '\n') {
            putchar('\\');
            putchar('n');
        } else {
            printf("\\u%04x", c);
        }
    }
    putchar(sep);
}

static __maybe_unused void JS_DumpAtoms(JSRuntime *rt)
{
    JSAtomStruct *p;
    int h, i;
    /* This only dumps hashed atoms, not JS_ATOM_TYPE_SYMBOL atoms */
    printf("JSAtom count=%d size=%d hash_size=%d:\n",
           rt->atom_count, rt->atom_size, rt->atom_hash_size);
    printf("JSAtom hash table: {\n");
    for(i = 0; i < rt->atom_hash_size; i++) {
        h = rt->atom_hash[i];
        if (h) {
            printf("  %d:", i);
            while (h) {
                p = rt->atom_array[h];
                printf(" ");
                JS_DumpString(rt, p);
                h = p->hash_next;
            }
            printf("\n");
        }
    }
    printf("}\n");
    printf("JSAtom table: {\n");
    for(i = 0; i < rt->atom_size; i++) {
        p = rt->atom_array[i];
        if (!atom_is_free(p)) {
            printf("  %d: { %d %08x ", i, p->atom_type, p->hash);
            if (!(p->len == 0 && p->is_wide_char != 0))
                JS_DumpString(rt, p);
            printf(" %d }\n", p->hash_next);
        }
    }
    printf("}\n");
}

static int JS_ResizeAtomHash(JSRuntime *rt, int new_hash_size)
{
    JSAtomStruct *p;
    uint32_t new_hash_mask, h, i, hash_next1, j, *new_hash;

    assert((new_hash_size & (new_hash_size - 1)) == 0); /* power of two */
    new_hash_mask = new_hash_size - 1;
    new_hash = js_mallocz_rt(rt, sizeof(rt->atom_hash[0]) * new_hash_size);
    if (!new_hash)
        return -1;
    for(i = 0; i < rt->atom_hash_size; i++) {
        h = rt->atom_hash[i];
        while (h != 0) {
            p = rt->atom_array[h];
            hash_next1 = p->hash_next;
            /* add in new hash table */
            j = p->hash & new_hash_mask;
            p->hash_next = new_hash[j];
            new_hash[j] = h;
            h = hash_next1;
        }
    }
    js_free_rt(rt, rt->atom_hash);
    rt->atom_hash = new_hash;
    rt->atom_hash_size = new_hash_size;
    rt->atom_count_resize = JS_ATOM_COUNT_RESIZE(new_hash_size);
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names)
        rt->atom_count_resize += JS_ATOM_END;
#endif
    //    JS_DumpAtoms(rt);
    return 0;
}

#ifdef LOKMA_SHARES_NAMES
static inline size_t js_own_name_size(size_t len)
{
    return sizeof(JSMallocBlockHeader) + sizeof(JSString) + len + 1;
}

/// What one own copy takes off the limit: the chunk of the C library that it asks for.
static inline size_t js_own_name_charge(size_t len)
{
    size_t chunk = (js_own_name_size(len) + 8 + 15) & ~(size_t)15;
    return chunk > 32 ? chunk : 32;
}

/// What a chunk that the C library has made larger takes beyond its charge.
static inline size_t js_own_name_excess(void *block, size_t len)
{
    size_t taken = js__malloc_usable_size(block) + 8, charged = js_own_name_charge(len);
    return taken > charged ? taken - charged : 0;
}

static JSString *js_new_shared_text(uint8_t **at, const char *text, int len, int atom_type, int atom)
{
    JSMallocBlockHeader *b = (JSMallocBlockHeader *)*at;
    JSString *p = (JSString *)b->user_data;

    b->u.block_idx = JS_ARENA_FREE_NIL;
    b->block_size_idx = 0xff;
    b->ref_count = 1;
    JS_CELL_KIND(p, atom_type == JS_ATOM_TYPE_STRING ? JS_TAG_STRING : JS_TAG_SYMBOL);
    p->len = len;
    p->kind = JS_STRING_KIND_NORMAL;
    p->atom_type = atom_type;
    p->hash_next = atom;
    if (atom_type == JS_ATOM_TYPE_STRING) {
        uint32_t h = JS_SHARED_HASH_SEED;
        for (int k = 0; k < len; k++)
            h = js_shared_hash_step(h, (uint8_t)text[k]);
        p->hash = h & JS_ATOM_HASH_MASK;
    } else {
        p->hash = atom_type == JS_ATOM_TYPE_PRIVATE ? JS_ATOM_HASH_PRIVATE : JS_ATOM_HASH_SYMBOL;
        if (atom_type == JS_ATOM_TYPE_PRIVATE)
            p->atom_type = JS_ATOM_TYPE_SYMBOL;
    }
    memcpy(str8(p), text, len + 1);
    *at += (js_own_name_size(len) + 7) & ~(size_t)7;
    return p;
}

static inline int js_builtin_atom_type(int atom)
{
    if (atom == JS_ATOM_Private_brand)
        return JS_ATOM_TYPE_PRIVATE;
    return atom >= JS_ATOM_Symbol_toPrimitive ? JS_ATOM_TYPE_SYMBOL : JS_ATOM_TYPE_STRING;
}

/// Leaves js_shared_names NULL when the system gives no memory or does not protect it, then every runtime makes its own.
static void js_make_shared_names(void)
{
    size_t size = sizeof(JSSharedNames), held_back = 0;
    const char *p = js_atom_init;
    JSSharedNames *names;
    uint8_t *at;

    for (int i = 1; i < JS_ATOM_END; i++) {
        size_t len = strlen(p);
        size += (js_own_name_size(len) + 7) & ~(size_t)7;
        held_back += js_own_name_charge(len);
        p += len + 1;
    }
    names = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (names == MAP_FAILED)
        return;
    names->held_back = held_back;
    at = (uint8_t *)(names + 1);
    p = js_atom_init;
    for (int i = 1; i < JS_ATOM_END; i++) {
        int len = strlen(p), type = js_builtin_atom_type(i);
        JSString *str = js_new_shared_text(&at, p, len, type, i);

        names->str[i] = str;
        if (type == JS_ATOM_TYPE_STRING) {
            uint32_t shape = js_shared_shape(len, (uint8_t)p[0], len ? (uint8_t)p[len > 1] : 0, len ? (uint8_t)p[len - 1] : 0);
            names->next[i] = names->bucket[str->hash % JS_SHARED_BUCKETS];
            names->bucket[str->hash % JS_SHARED_BUCKETS] = i;
            names->shapes[shape / 32] |= 1u << shape % 32;
            if ((size_t)len > names->longest)
                names->longest = len;
        }
        p += len + 1;
    }
    if (mprotect(names, size, PROT_READ)) {
        munmap(names, size);
        return;
    }
    js_shared_names = names;
}

/// The names that are asked for as values by places that do not go through js_atom_string(): the empty string and what `typeof` hands
/// out.
static const JSAtom js_names_made_at_birth[] = {
    JS_ATOM_empty_string, JS_ATOM_undefined, JS_ATOM_number, JS_ATOM_boolean, JS_ATOM_string, JS_ATOM_object, JS_ATOM_symbol,
    JS_ATOM_bigint, JS_ATOM_function,
};

static int js_init_shared_atoms(JSRuntime *rt)
{
    const uint32_t size = 711;
    JSAtomStruct **array, *none;

    if (JS_ResizeAtomHash(rt, JS_SHARED_HASH_START))
        return -1;
    array = js_malloc_rt(rt, sizeof(*array) * size);
    if (!array)
        return -1;
    none = js_mallocz_rt(rt, sizeof(JSAtomStruct));
    if (!none) {
        js_free_rt(rt, array);
        return -1;
    }
    JS_REF_COUNT(none) = 1;
    JS_CELL_KIND(none, JS_TAG_SYMBOL);
    none->atom_type = JS_ATOM_TYPE_SYMBOL;
#ifdef ENABLE_DUMPS
    list_add_tail(&none->link, &rt->string_list);
#endif
    array[0] = none;
    for (uint32_t i = 1; i < JS_ATOM_END; i++)
        array[i] = rt->shared_names->str[i];
    for (uint32_t i = JS_ATOM_END; i < size; i++)
        array[i] = atom_set_free(i == size - 1 ? 0 : i + 1);
    rt->atom_array = array;
    rt->atom_size = size;
    rt->atom_count = JS_ATOM_END;
    rt->atom_free_index = JS_ATOM_END;
    rt->malloc_state.malloc_size += rt->shared_names->held_back;
    for (size_t i = 0; i < countof(js_names_made_at_birth); i++)
        js_own_atom_string(rt, js_names_made_at_birth[i]);
    return 0;
}

static no_inline JSString *js_own_atom_string(JSRuntime *rt, JSAtom atom)
{
    const JSString *shared = rt->atom_array[atom];
    JSMallocBlockHeader *b = (malloc)(js_own_name_size(shared->len));
    JSString *p;

    if (!b) {
        fputs("quickjs: out of memory for a built-in name\n", stderr);
        abort();
    }
    rt->malloc_state.malloc_size += js_own_name_excess(b, shared->len);
    b->u.block_idx = JS_ARENA_FREE_NIL;
    b->block_size_idx = 0xff;
    b->ref_count = 1;
    p = (JSString *)b->user_data;
    p->len = shared->len;
    p->is_wide_char = 0;
    p->kind = JS_STRING_KIND_NORMAL;
#ifdef ENABLE_DUMPS
    list_add_tail(&p->link, &rt->string_list);
#endif
    memcpy(str8(p), str8(shared), shared->len + 1);
    p->atom_type = shared->atom_type;
    JS_CELL_KIND(p, p->atom_type == JS_ATOM_TYPE_STRING ? JS_TAG_STRING : JS_TAG_SYMBOL);
    p->first_weak_ref = NULL;
    rt->atom_array[atom] = p;
    if (p->atom_type == JS_ATOM_TYPE_STRING) {
        uint32_t h = hash_string(rt, p, JS_ATOM_TYPE_STRING) & JS_ATOM_HASH_MASK, h1 = h & (rt->atom_hash_size - 1);
        p->hash = h;
        p->hash_next = rt->atom_hash[h1];
        rt->atom_hash[h1] = atom;
    } else {
        p->hash = shared->hash;
        p->hash_next = atom;
    }
    return p;
}
#endif

static int JS_InitAtoms(JSRuntime *rt)
{
    int i, len, atom_type;
    const char *p;

    rt->atom_hash_size = 0;
    rt->atom_hash = NULL;
    rt->atom_count = 0;
    rt->atom_size = 0;
    rt->atom_free_index = 0;
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names)
        return js_init_shared_atoms(rt);
#endif
    if (JS_ResizeAtomHash(rt, 1024)) // there are at least 587 predefined atoms
        return -1;

    p = js_atom_init;
    for(i = 1; i < JS_ATOM_END; i++) {
        if (i == JS_ATOM_Private_brand)
            atom_type = JS_ATOM_TYPE_PRIVATE;
        else if (i >= JS_ATOM_Symbol_toPrimitive)
            atom_type = JS_ATOM_TYPE_SYMBOL;
        else
            atom_type = JS_ATOM_TYPE_STRING;
        len = strlen(p);
        if (__JS_NewAtomInit(rt, p, len, atom_type) == JS_ATOM_NULL)
            return -1;
        p = p + len + 1;
    }
    return 0;
}

JSAtom JS_DupAtomRT(JSRuntime *rt, JSAtom v)
{
    JSAtomStruct *p;

    if (!__JS_AtomIsConst(v)) {
        p = rt->atom_array[v];
        JS_REF_COUNT_INC(p);
    }
    return v;
}

JSAtom JS_DupAtom(JSContext *ctx, JSAtom v)
{
    JSRuntime *rt;
    JSAtomStruct *p;

    if (!__JS_AtomIsConst(v)) {
        rt = ctx->rt;
        p = rt->atom_array[v];
        JS_REF_COUNT_INC(p);
    }
    return v;
}

static JSAtomKindEnum JS_AtomGetKind(JSContext *ctx, JSAtom v)
{
    JSRuntime *rt;
    JSAtomStruct *p;

    rt = ctx->rt;
    if (__JS_AtomIsTaggedInt(v))
        return JS_ATOM_KIND_STRING;
    p = rt->atom_array[v];
    switch(p->atom_type) {
    case JS_ATOM_TYPE_STRING:
        return JS_ATOM_KIND_STRING;
    case JS_ATOM_TYPE_GLOBAL_SYMBOL:
        return JS_ATOM_KIND_SYMBOL;
    case JS_ATOM_TYPE_SYMBOL:
        switch(p->hash) {
        case JS_ATOM_HASH_SYMBOL:
            return JS_ATOM_KIND_SYMBOL;
        case JS_ATOM_HASH_PRIVATE:
            return JS_ATOM_KIND_PRIVATE;
        default:
            abort();
        }
    default:
        abort();
    }
    return (JSAtomKindEnum){-1}; // pacify compiler
}

/// The number of a name from its string. A text of a built-in name that runtimes share stands in no table of a runtime and says its number
/// itself: the machine code asks with such an address, taken while the name had no copy.
static JSAtom js_get_atom_index(JSRuntime *rt, JSAtomStruct *p)
{
    uint32_t i = p->hash_next;  /* atom_index */

#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names && i - 1 < JS_ATOM_END - 1 && rt->shared_names->str[i] == p)
        return i;
#endif
    if (p->atom_type != JS_ATOM_TYPE_SYMBOL) {
        JSAtomStruct *p1;

        i = rt->atom_hash[p->hash & (rt->atom_hash_size - 1)];
        p1 = rt->atom_array[i];
        while (p1 != p) {
            assert(i != 0);
            i = p1->hash_next;
            p1 = rt->atom_array[i];
        }
    }
    return i;
}

/* string case (internal). Return JS_ATOM_NULL if error. 'str' is
   freed. */
static JSAtom __JS_NewAtom(JSRuntime *rt, JSString *str, int atom_type)
{
    uint32_t h, h1, i;
    JSAtomStruct *p;
    int len;

    if (atom_type < JS_ATOM_TYPE_SYMBOL) {
        /* str is not NULL */
        if (str->atom_type == atom_type) {
            /* str is the atom, return its index */
            i = js_get_atom_index(rt, str);
            /* reduce string refcount and increase atom's unless constant */
            if (__JS_AtomIsConst(i))
                JS_REF_COUNT_DEC(str);
            return i;
        }
        /* try and locate an already registered atom */
        len = str->len;
        if (atom_type == JS_ATOM_TYPE_STRING) {
            h = js_string_hash(rt, str);
        } else {
            h = hash_string(rt, str, atom_type);
            h &= JS_ATOM_HASH_MASK;
        }
        h1 = h & (rt->atom_hash_size - 1);
        i = rt->atom_hash[h1];
        while (i != 0) {
            p = rt->atom_array[i];
            if (p->hash == h &&
                p->atom_type == atom_type &&
                p->len == len &&
                js_string_memcmp(p, str, len) == 0) {
                if (!__JS_AtomIsConst(i))
                    JS_REF_COUNT_INC(p);
                goto done;
            }
            i = p->hash_next;
        }
#ifdef LOKMA_SHARES_NAMES
        if (rt->shared_names && atom_type == JS_ATOM_TYPE_STRING &&
            js_may_be_shared_name(rt->shared_names, len, len ? string_get(str, 0) : 0, len ? string_get(str, len > 1) : 0,
                                  len ? string_get(str, len - 1) : 0)) {
            i = js_find_shared_name(rt->shared_names, str);
            if (i) {
                if (rt->current_stack_frame || rt->compiles)
                    js_atom_string(rt, i);
                goto done;
            }
        }
#endif
    } else {
        h1 = 0; /* avoid warning */
        if (atom_type == JS_ATOM_TYPE_SYMBOL) {
            h = JS_ATOM_HASH_SYMBOL;
        } else {
            h = JS_ATOM_HASH_PRIVATE;
            atom_type = JS_ATOM_TYPE_SYMBOL;
        }
    }

    if (rt->atom_free_index == 0) {
        /* allow new atom entries */
        uint32_t new_size, start;
        JSAtomStruct **new_array;

        /* alloc new with size progression 3/2:
           4 6 9 13 19 28 42 63 94 141 211 316 474 711 1066 1599 2398 3597 5395 8092
           preallocating space for predefined atoms (at least 504).
         */
        new_size = max_int(711, rt->atom_size * 3 / 2);
        if (new_size > JS_ATOM_MAX)
            goto fail;
        new_array = js_realloc_rt(rt, rt->atom_array, sizeof(*new_array) * new_size);
        if (!new_array)
            goto fail;
        /* Note: the atom 0 is not used */
        start = rt->atom_size;
        if (start == 0) {
            /* JS_ATOM_NULL entry */
            p = js_mallocz_rt(rt, sizeof(JSAtomStruct));
            if (!p) {
                js_free_rt(rt, new_array);
                goto fail;
            }
            JS_REF_COUNT(p) = 1;  /* not refcounted */
            JS_CELL_KIND(p, JS_TAG_SYMBOL);
            p->atom_type = JS_ATOM_TYPE_SYMBOL;
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
            list_add_tail(&p->link, &rt->string_list);
#endif
            new_array[0] = p;
            rt->atom_count++;
            start = 1;
        }
        rt->atom_size = new_size;
        rt->atom_array = new_array;
        rt->atom_free_index = start;
        for(i = start; i < new_size; i++) {
            uint32_t next;
            if (i == (new_size - 1))
                next = 0;
            else
                next = i + 1;
            rt->atom_array[i] = atom_set_free(next);
        }
    }

    if (str) {
#ifdef LOKMA_JSVALUE64
        bool can_share = atom_type == JS_ATOM_TYPE_STRING;
#else
        bool can_share = atom_type != JS_ATOM_TYPE_SYMBOL;
#endif
        if (str->atom_type == 0 && str->kind == JS_STRING_KIND_NORMAL && (can_share || JS_REF_COUNT(str) == 1)) {
            p = str;
            p->atom_type = atom_type;
        } else {
            // 'str' is already an atom of another type, or it is a slice
            // of another string. Make a flat copy: an atom owns its
            // characters, and JS_FreeAtomStruct() would not release the
            // parent of a slice.
            size_t size = (size_t)str->len << str->is_wide_char;
            p = js_malloc_rt(rt, sizeof(JSString) + size +
                             1 - str->is_wide_char);
            if (unlikely(!p))
                goto fail;
            JS_REF_COUNT(p) = 1;
            p->is_wide_char = str->is_wide_char;
            p->len = str->len;
            p->kind = JS_STRING_KIND_NORMAL;
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
            list_add_tail(&p->link, &rt->string_list);
#endif
            memcpy(str8(p), str8(str), size);
            // the characters of a slice are not followed by a null byte
            if (!str->is_wide_char)
                str8(p)[size] = '\0';
            js_free_string(rt, str);
        }
    } else {
        p = js_malloc_rt(rt, sizeof(JSAtomStruct)); /* empty wide string */
        if (!p)
            return JS_ATOM_NULL;
        JS_REF_COUNT(p) = 1;
        p->is_wide_char = 1;    /* Hack to represent NULL as a JSString */
        p->len = 0;
        p->kind = JS_STRING_KIND_NORMAL;
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
        list_add_tail(&p->link, &rt->string_list);
#endif
    }

    /* use an already free entry */
    i = rt->atom_free_index;
    rt->atom_free_index = atom_get_free(rt->atom_array[i]);
    rt->atom_array[i] = p;

    p->hash = h;
    p->hash_next = i;   /* atom_index */
    p->atom_type = atom_type;
    JS_CELL_KIND(p, atom_type == JS_ATOM_TYPE_STRING ? JS_TAG_STRING : JS_TAG_SYMBOL);
    p->first_weak_ref = NULL;

    rt->atom_count++;

    if (atom_type != JS_ATOM_TYPE_SYMBOL) {
        p->hash_next = rt->atom_hash[h1];
        rt->atom_hash[h1] = i;
        if (unlikely(rt->atom_count >= rt->atom_count_resize))
            JS_ResizeAtomHash(rt, rt->atom_hash_size * 2);
    }

    //    JS_DumpAtoms(rt);
    return i;

 fail:
    i = JS_ATOM_NULL;
 done:
    if (str)
        js_free_string(rt, str);
    return i;
}

// XXX: `str` must be pure ASCII. No UTF-8 encoded strings
// XXX: `str` must not be the string representation of a small integer
static JSAtom __JS_NewAtomInit(JSRuntime *rt, const char *str, int len,
                               int atom_type)
{
    JSString *p;
    p = js_alloc_string_rt(rt, len, 0);
    if (!p)
        return JS_ATOM_NULL;
    memcpy(str8(p), str, len);
    str8(p)[len] = '\0';
    return __JS_NewAtom(rt, p, atom_type);
}

// XXX: `str` must be raw 8-bit contents. No UTF-8 encoded strings
static JSAtom __JS_FindAtom(JSRuntime *rt, const char *str, size_t len,
                            int atom_type)
{
    uint32_t h, h1, i;
    JSAtomStruct *p;

    h = hash_string8(rt, (const uint8_t *)str, len, JS_ATOM_TYPE_STRING);
    h &= JS_ATOM_HASH_MASK;
    h1 = h & (rt->atom_hash_size - 1);
    i = rt->atom_hash[h1];
    while (i != 0) {
        p = rt->atom_array[i];
        if (p->hash == h &&
            p->atom_type == JS_ATOM_TYPE_STRING &&
            p->len == len &&
            p->is_wide_char == 0 &&
            memcmp(str8(p), str, len) == 0) {
            if (!__JS_AtomIsConst(i))
                JS_REF_COUNT_INC(p);
            return i;
        }
        i = p->hash_next;
    }
#ifdef LOKMA_SHARES_NAMES
    if (rt->shared_names &&
        js_may_be_shared_name(rt->shared_names, len, len ? (uint8_t)str[0] : 0, len ? (uint8_t)str[len > 1] : 0,
                              len ? (uint8_t)str[len - 1] : 0)) {
        union {
            JSString head;
            uint8_t room[sizeof(JSString) + 64];
        } wanted;
        if (len < 64) {
            wanted.head.len = len;
            wanted.head.is_wide_char = 0;
            wanted.head.kind = JS_STRING_KIND_NORMAL;
            memcpy(str8(&wanted.head), str, len);
            i = js_find_shared_name(rt->shared_names, &wanted.head);
            if (i && (rt->current_stack_frame || rt->compiles))
                js_atom_string(rt, i);
            return i;
        }
    }
#endif
    return JS_ATOM_NULL;
}

static void JS_FreeAtomStruct(JSRuntime *rt, JSAtomStruct *p)
{
    uint32_t i = p->hash_next;  /* atom_index */
    if (p->atom_type != JS_ATOM_TYPE_SYMBOL) {
        JSAtomStruct *p0, *p1;
        uint32_t h0;

        h0 = p->hash & (rt->atom_hash_size - 1);
        i = rt->atom_hash[h0];
        p1 = rt->atom_array[i];
        if (p1 == p) {
            rt->atom_hash[h0] = p1->hash_next;
        } else {
            for(;;) {
                assert(i != 0);
                p0 = p1;
                i = p1->hash_next;
                p1 = rt->atom_array[i];
                if (p1 == p) {
                    p0->hash_next = p1->hash_next;
                    break;
                }
            }
        }
    }
    /* insert in free atom list */
    rt->atom_array[i] = atom_set_free(rt->atom_free_index);
    rt->atom_free_index = i;
#ifdef LOKMA_JSVALUE64
    if (p->atom_type == JS_ATOM_TYPE_GLOBAL_SYMBOL) {
        if (p->registry_key)
            js_free_string(rt, p->registry_key);
    } else
#endif
    if (unlikely(p->first_weak_ref)) {
        JSKeySymbol *key = js_key_symbol_of(p);
        if (key)
            js_free_key_symbol(rt, key);
        reset_weak_ref(rt, &p->first_weak_ref);
    }
    /* free the string structure */
#ifdef ENABLE_DUMPS // JS_DUMP_LEAKS
    list_del(&p->link);
#endif
    js_free_rt(rt, p);
    rt->atom_count--;
    assert(rt->atom_count >= 0);
}

static void __JS_FreeAtom(JSRuntime *rt, uint32_t i)
{
    JSAtomStruct *p;

    p = rt->atom_array[i];
    if (JS_REF_COUNT_DEC(p) > 0)
        return;
    JS_FreeAtomStruct(rt, p);
}

/// __JS_NewAtom() for those who may throw. It frees `p`.
static JSAtom js_new_atom_of(JSContext *ctx, JSString *p, int atom_type)
{
    JSAtom atom = __JS_NewAtom(ctx->rt, p, atom_type);
    if (atom == JS_ATOM_NULL && !JS_HasException(ctx))
        JS_ThrowOutOfMemory(ctx);
    return atom;
}

/* Warning: 'p' is freed */
static JSAtom JS_NewAtomStr(JSContext *ctx, JSString *p)
{
    JSRuntime *rt = ctx->rt;
    uint32_t n;
    if (is_num_string(&n, p)) {
        if (n <= JS_ATOM_MAX_INT) {
            js_free_string(rt, p);
            return __JS_AtomFromUInt32(n);
        }
    }
    return js_new_atom_of(ctx, p, JS_ATOM_TYPE_STRING);
}

/* `str` may be pure ASCII or UTF-8 encoded */
JSAtom JS_NewAtomLen(JSContext *ctx, const char *str, size_t len)
{
    JSValue val;

    if (len == 0 || !is_digit(*str)) {
        // TODO(chqrlie): this does not work if `str` has UTF-8 encoded contents
        // bug example: `({ "\u00c3\u00a9": 1 }).\u00e9` evaluates to `1`.
        JSAtom atom = __JS_FindAtom(ctx->rt, str, len, JS_ATOM_TYPE_STRING);
        if (atom)
            return atom;
    }
    val = JS_NewStringLen(ctx, str, len);
    if (JS_IsException(val))
        return JS_ATOM_NULL;
    return JS_NewAtomStr(ctx, JS_VALUE_GET_STRING(val));
}

/* `str` may be pure ASCII or UTF-8 encoded */
JSAtom JS_NewAtom(JSContext *ctx, const char *str)
{
    return JS_NewAtomLen(ctx, str, strlen(str));
}

JSAtom JS_NewAtomUInt32(JSContext *ctx, uint32_t n)
{
    if (n <= JS_ATOM_MAX_INT) {
        return __JS_AtomFromUInt32(n);
    } else {
        char buf[16];
        size_t len = u32toa(buf, n);
        JSValue val = js_new_string8_len(ctx, buf, len);
        if (JS_IsException(val))
            return JS_ATOM_NULL;
        return js_new_atom_of(ctx, JS_VALUE_GET_STRING(val), JS_ATOM_TYPE_STRING);
    }
}

static JSAtom JS_NewAtomInt64(JSContext *ctx, int64_t n)
{
    if ((uint64_t)n <= JS_ATOM_MAX_INT) {
        return __JS_AtomFromUInt32((uint32_t)n);
    } else {
        char buf[24];
        size_t len = i64toa(buf, n);
        JSValue val = js_new_string8_len(ctx, buf, len);
        if (JS_IsException(val))
            return JS_ATOM_NULL;
        return js_new_atom_of(ctx, JS_VALUE_GET_STRING(val), JS_ATOM_TYPE_STRING);
    }
}

/* 'p' is freed */
static JSValue JS_NewSymbolInternal(JSContext *ctx, JSString *p, int atom_type)
{
    JSRuntime *rt = ctx->rt;
    JSAtom atom;
    atom = __JS_NewAtom(rt, p, atom_type);
    if (atom == JS_ATOM_NULL)
        return JS_ThrowOutOfMemory(ctx);
    return JS_MKPTR(JS_TAG_SYMBOL, rt->atom_array[atom]);
}

/* descr must be a non-numeric string atom */
static JSValue JS_NewSymbolFromAtom(JSContext *ctx, JSAtom descr,
                                    int atom_type)
{
    JSRuntime *rt = ctx->rt;
    JSString *p;

    assert(!__JS_AtomIsTaggedInt(descr));
    assert(descr < rt->atom_size);
    p = js_atom_string(rt, descr);
#ifdef LOKMA_JSVALUE64
    JS_REF_COUNT_INC(p);
#else
    js_dup(JS_MKPTR(JS_TAG_STRING, p));
#endif
    return JS_NewSymbolInternal(ctx, p, atom_type);
}

/* `description` may be pure ASCII or UTF-8 encoded */
static JSValue js_new_symbol(JSContext *ctx, const char *description,
                             int atom_type)
{
    if (description == NULL) {
        if (atom_type != JS_ATOM_TYPE_GLOBAL_SYMBOL) {
            /* Local symbol without description: Symbol() */
            return JS_NewSymbolInternal(ctx, NULL, atom_type);
        }
        /* Global symbol without description: Symbol.for() 
           Per ES spec, ToString(undefined) becomes "undefined" */
        description = "undefined";    
    }
    JSAtom atom = JS_NewAtom(ctx, description);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue symbol = JS_NewSymbolFromAtom(ctx, atom, atom_type);
    JS_FreeAtom(ctx, atom);
    return symbol;
}

JSValue JS_NewSymbol(JSContext *ctx, const char *description, bool is_global)
{
    int atom_type;

    atom_type = JS_ATOM_TYPE_SYMBOL;
    if (is_global)
        atom_type = JS_ATOM_TYPE_GLOBAL_SYMBOL;
    return js_new_symbol(ctx, description, atom_type);
}

JSValue JS_NewPrivateSymbol(JSContext *ctx, const char *description)
{
    return js_new_symbol(ctx, description, JS_ATOM_TYPE_PRIVATE);
}

#define ATOM_GET_STR_BUF_SIZE 64

static const char *JS_AtomGetStrRT(JSRuntime *rt, char *buf, int buf_size,
                                   JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom)) {
        snprintf(buf, buf_size, "%u", __JS_AtomToUInt32(atom));
    } else if (atom == JS_ATOM_NULL) {
        snprintf(buf, buf_size, "<null>");
    } else if (atom >= rt->atom_size) {
        assert(atom < rt->atom_size);
        snprintf(buf, buf_size, "<invalid %x>", atom);
    } else {
        JSAtomStruct *p = rt->atom_array[atom];
        *buf = '\0';
        if (atom_is_free(p)) {
            snprintf(buf, buf_size, "<free %x>", atom);
        } else if (p != NULL) {
            JSString *str = p;
            if (str->is_wide_char) {
                /* encode surrogates correctly */
                utf8_encode_buf16(buf, buf_size, str16(str), str->len);
            } else {
                utf8_encode_buf8(buf, buf_size, str8(str), str->len);
            }
        }
    }
    return buf;
}

static const char *JS_AtomGetStr(JSContext *ctx, char *buf, int buf_size, JSAtom atom)
{
    return JS_AtomGetStrRT(ctx->rt, buf, buf_size, atom);
}

/// The description of a symbol as a text of its own. The collector is told who holds a symbol, and of nobody who holds its memory as a text
/// (js_mark_symbol), so a script never gets that.
static no_inline JSValue js_copy_symbol_text(JSContext *ctx, JSString *symbol)
{
    JSString *copy = js_alloc_string_rt(ctx->rt, symbol->len, symbol->is_wide_char);

    if (!copy)
        return JS_ThrowOutOfMemory(ctx);
    memcpy(str8(copy), str8(symbol), ((size_t)symbol->len << symbol->is_wide_char) + !symbol->is_wide_char);
    return JS_MKPTR(JS_TAG_STRING, copy);
}

#ifdef LOKMA_JSVALUE64
static JSValue js_symbol_text(JSContext *ctx, JSString *symbol)
{
    JSString **slot;
    if (symbol->atom_type == JS_ATOM_TYPE_GLOBAL_SYMBOL) {
        slot = &symbol->registry_key;
    } else {
        uint32_t index = symbol->hash_next - JS_ATOM_Symbol_toPrimitive;
        if (index >= JS_ATOM_END - JS_ATOM_Symbol_toPrimitive)
            return js_copy_symbol_text(ctx, symbol);
        JSRuntime *rt = ctx->rt;
        if (!rt->symbol_descriptions) {
            rt->symbol_descriptions = js_mallocz(ctx, (JS_ATOM_END - JS_ATOM_Symbol_toPrimitive) * sizeof(*slot));
            if (!rt->symbol_descriptions)
                return JS_EXCEPTION;
        }
        slot = &rt->symbol_descriptions[index];
    }
    if (!*slot) {
        JSValue key = js_copy_symbol_text(ctx, symbol);
        if (JS_IsException(key))
            return key;
        *slot = JS_VALUE_GET_STRING(key);
    }
    return js_dup(JS_MKPTR(JS_TAG_STRING, *slot));
}
#endif

static JSValue __JS_AtomToValue(JSContext *ctx, JSAtom atom, bool force_string)
{
    char buf[ATOM_GET_STR_BUF_SIZE];

    if (__JS_AtomIsTaggedInt(atom)) {
        size_t len = u32toa(buf, __JS_AtomToUInt32(atom));
        return js_new_string8_len(ctx, buf, len);
    } else {
        JSRuntime *rt = ctx->rt;
        JSAtomStruct *p;
        assert(atom < rt->atom_size);
        p = js_atom_string(rt, atom);
        if (p->atom_type == JS_ATOM_TYPE_STRING) {
            goto ret_string;
        } else if (force_string) {
            if (p->len == 0 && p->is_wide_char != 0) {
                /* no description string */
                p = rt->atom_array[JS_ATOM_empty_string];
#ifdef LOKMA_JSVALUE64
            } else {
                return js_symbol_text(ctx, p);
#else
            } else if (p->atom_type == JS_ATOM_TYPE_SYMBOL && !__JS_AtomIsConst(atom)) {
                return js_copy_symbol_text(ctx, p);
#endif
            }
        ret_string:
            return js_dup(JS_MKPTR(JS_TAG_STRING, p));
        } else {
            return js_dup(JS_MKPTR(JS_TAG_SYMBOL, p));
        }
    }
}

JSValue JS_AtomToValue(JSContext *ctx, JSAtom atom)
{
    return __JS_AtomToValue(ctx, atom, false);
}

JSValue JS_AtomToString(JSContext *ctx, JSAtom atom)
{
    return __JS_AtomToValue(ctx, atom, true);
}

/* return true if the atom is an array index (i.e. 0 <= index <=
   2^32-2 and return its value */
static bool JS_AtomIsArrayIndex(JSContext *ctx, uint32_t *pval, JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom)) {
        *pval = __JS_AtomToUInt32(atom);
        return true;
    } else {
        JSRuntime *rt = ctx->rt;
        JSAtomStruct *p;
        uint32_t val;

        assert(atom < rt->atom_size);
        p = rt->atom_array[atom];
        if (p->atom_type == JS_ATOM_TYPE_STRING &&
            is_num_string(&val, p) && val != -1) {
            *pval = val;
            return true;
        } else {
            *pval = 0;
            return false;
        }
    }
}

/* This test must be fast if atom is not a numeric index (e.g. a
   method name). Return JS_UNDEFINED if not a numeric
   index. JS_EXCEPTION can also be returned. */
static JSValue JS_AtomIsNumericIndex1(JSContext *ctx, JSAtom atom)
{
    JSRuntime *rt = ctx->rt;
    JSAtomStruct *p1;
    JSString *p;
    int c, len, ret;
    JSValue num, str;

    if (__JS_AtomIsTaggedInt(atom))
        return js_int32(__JS_AtomToUInt32(atom));
    assert(atom < rt->atom_size);
    p1 = rt->atom_array[atom];
    if (p1->atom_type != JS_ATOM_TYPE_STRING)
        return JS_UNDEFINED;
    p = p1;
    len = p->len;
    if (p->is_wide_char) {
        const uint16_t *r = str16(p), *r_end = str16(p) + len;
        if (r >= r_end)
            return JS_UNDEFINED;
        c = *r;
        if (c == '-') {
            if (r >= r_end)
                return JS_UNDEFINED;
            r++;
            c = *r;
            /* -0 case is specific */
            if (c == '0' && len == 2)
                goto minus_zero;
        }
        if (!is_num(c)) {
            /* XXX: String should be normalized, therefore 8-bit only */
            const uint16_t nfinity16[7] = { 'n', 'f', 'i', 'n', 'i', 't', 'y' };
            const uint16_t nan16[3] = { 'N', 'a', 'N' };
            if (!(c =='I' && (r_end - r) == 8 &&
                  !memcmp(r + 1, nfinity16, sizeof(nfinity16))) &&
                !((r_end - r) == 3 && !memcmp(r, nan16, sizeof(nan16))))
                return JS_UNDEFINED;
        }
    } else {
        const uint8_t *r = str8(p), *r_end = str8(p) + len;
        if (r >= r_end)
            return JS_UNDEFINED;
        c = *r;
        if (c == '-') {
            if (r >= r_end)
                return JS_UNDEFINED;
            r++;
            c = *r;
            /* -0 case is specific */
            if (c == '0' && len == 2) {
            minus_zero:
                return js_float64(-0.0);
            }
        }
        if (!is_num(c)) {
            if (!(c =='I' && (r_end - r) == 8 &&
                  !memcmp(r + 1, "nfinity", 7)) &&
                !((r_end - r) == 3 && !memcmp(r, "NaN", 3)))
                return JS_UNDEFINED;
        }
    }
    p = js_atom_string(ctx->rt, atom);
    /* this is ECMA CanonicalNumericIndexString primitive */
    num = JS_ToNumber(ctx, JS_MKPTR(JS_TAG_STRING, p));
    if (JS_IsException(num))
        return num;
    str = JS_ToString(ctx, num);
    if (JS_IsException(str)) {
        JS_FreeValue(ctx, num);
        return str;
    }
    ret = js_string_eq(p, JS_VALUE_GET_STRING(str));
    JS_FreeValue(ctx, str);
    if (ret) {
        return num;
    } else {
        JS_FreeValue(ctx, num);
        return JS_UNDEFINED;
    }
}

/* return -1 if exception or true/false */
static int JS_AtomIsNumericIndex(JSContext *ctx, JSAtom atom)
{
    JSValue num;
    num = JS_AtomIsNumericIndex1(ctx, atom);
    if (likely(JS_IsUndefined(num)))
        return false;
    if (JS_IsException(num))
        return -1;
    JS_FreeValue(ctx, num);
    return true;
}

void JS_FreeAtom(JSContext *ctx, JSAtom v)
{
    if (!__JS_AtomIsConst(v))
        __JS_FreeAtom(ctx->rt, v);
}

void JS_FreeAtomRT(JSRuntime *rt, JSAtom v)
{
    if (!__JS_AtomIsConst(v))
        __JS_FreeAtom(rt, v);
}

/* return true if 'v' is a symbol with a string description */
static bool JS_AtomSymbolHasDescription(JSContext *ctx, JSAtom v)
{
    JSRuntime *rt;
    JSAtomStruct *p;

    rt = ctx->rt;
    if (__JS_AtomIsTaggedInt(v))
        return false;
    p = rt->atom_array[v];
    return (((p->atom_type == JS_ATOM_TYPE_SYMBOL &&
              p->hash == JS_ATOM_HASH_SYMBOL) ||
             p->atom_type == JS_ATOM_TYPE_GLOBAL_SYMBOL) &&
            !(p->len == 0 && p->is_wide_char != 0));
}

static __maybe_unused void print_atom(JSContext *ctx, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    const char *p;
    int i;

    /* XXX: should handle embedded null characters */
    /* XXX: should move encoding code to JS_AtomGetStr */
    p = JS_AtomGetStr(ctx, buf, sizeof(buf), atom);
    for (i = 0; p[i]; i++) {
        int c = (unsigned char)p[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c == '_' || c == '$') || (c >= '0' && c <= '9' && i > 0)))
            break;
    }
    if (i > 0 && p[i] == '\0') {
        printf("%s", p);
    } else {
        putchar('"');
        printf("%.*s", i, p);
        for (; p[i]; i++) {
            int c = (unsigned char)p[i];
            if (c == '\"' || c == '\\') {
                putchar('\\');
                putchar(c);
            } else if (c >= ' ' && c <= 126) {
                putchar(c);
            } else if (c == '\n') {
                putchar('\\');
                putchar('n');
            } else {
                printf("\\u%04x", c);
            }
        }
        putchar('\"');
    }
}

/* free with JS_FreeCString() */
const char *JS_AtomToCStringLen(JSContext *ctx, size_t *plen, JSAtom atom)
{
    JSValue str;
    const char *cstr;

    str = JS_AtomToString(ctx, atom);
    if (JS_IsException(str)) {
        if (plen)
            *plen = 0;
        return NULL;
    }
    cstr = JS_ToCStringLen(ctx, plen, str);
    JS_FreeValue(ctx, str);
    return cstr;
}

#ifndef QJS_DISABLE_PARSER

/* return a string atom containing name concatenated with str1 */
/* `str1` may be pure ASCII or UTF-8 encoded */
// TODO(chqrlie): use string concatenation instead of UTF-8 conversion
static JSAtom js_atom_concat_str(JSContext *ctx, JSAtom name, const char *str1)
{
    JSValue str;
    JSAtom atom;
    const char *cstr;
    char *cstr2;
    size_t len, len1;

    str = JS_AtomToString(ctx, name);
    if (JS_IsException(str))
        return JS_ATOM_NULL;
    cstr = JS_ToCStringLen(ctx, &len, str);
    if (!cstr)
        goto fail;
    len1 = strlen(str1);
    cstr2 = js_malloc(ctx, len + len1 + 1);
    if (!cstr2)
        goto fail;
    memcpy(cstr2, cstr, len);
    memcpy(cstr2 + len, str1, len1);
    cstr2[len + len1] = '\0';
    atom = JS_NewAtomLen(ctx, cstr2, len + len1);
    js_free(ctx, cstr2);
    JS_FreeCString(ctx, cstr);
    JS_FreeValue(ctx, str);
    return atom;
 fail:
    JS_FreeCString(ctx, cstr);
    JS_FreeValue(ctx, str);
    return JS_ATOM_NULL;
}

static JSAtom js_atom_concat_num(JSContext *ctx, JSAtom name, uint32_t n)
{
    char buf[16];
    size_t len;

    len = u32toa(buf, n);
    buf[len] = '\0';
    return js_atom_concat_str(ctx, name, buf);
}

#endif // QJS_DISABLE_PARSER

static inline bool JS_IsEmptyString(JSValueConst v)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_STRING && JS_VALUE_GET_STRING(v)->len == 0;
}

