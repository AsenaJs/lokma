#define JSON_KEYS 128
#define JSON_SITES 64
#define JSON_TEXTS 64
#define JSON_SHORT_TEXT 16
#define JSON_NARROWED_TEXT 16
#define JSON_NUMBER_TEXT 128
#define JSON_TEMPLATES 128
#define JSON_KEPT_NAMES 48
#define JSON_TEMPLATE_LIMIT 96
#define JSON_TEMPLATE_NAMES 48
#define JSON_TEMPLATE_SIZE 1024
#define JSON_SEEN 32
#define JSON_SEEN_WAYS 4
#define JSON_MANY_KEYS 1024
#define JSON_LINES_BATCH ((size_t)16 * 1024)
#define JSON_LINES_GROWTH 8

#define JSON_BYTES(b) (0x0101010101010101ull * (b))
#define JSON_UNITS(u) (0x0001000100010001ull * (u))

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the scanners find the first character in the low bits");

static inline uint64_t json_load64(const void *p)
{
    uint64_t word;
    memcpy(&word, p, sizeof(word));
    return word;
}

static inline uint32_t json_load32(const void *p)
{
    uint32_t word;
    memcpy(&word, p, sizeof(word));
    return word;
}

/// The high bit of every byte that ends a run of plain characters: a quote, a backslash or a control character.
/// Bits above the lowest one that is set can be wrong.
static inline uint64_t json_special_bytes(uint64_t word)
{
    uint64_t quote = word ^ JSON_BYTES('"');
    uint64_t backslash = word ^ JSON_BYTES('\\');
    uint64_t found = ((quote - JSON_BYTES(1)) & ~quote) | ((backslash - JSON_BYTES(1)) & ~backslash) | ((word - JSON_BYTES(0x20)) & ~word);
    return found & JSON_BYTES(0x80);
}

/// The same for characters of 16 bits. With `surrogates` those end a run too.
static inline uint64_t json_special_units(uint64_t word, bool surrogates)
{
    uint64_t quote = word ^ JSON_UNITS('"');
    uint64_t backslash = word ^ JSON_UNITS('\\');
    uint64_t found = ((quote - JSON_UNITS(1)) & ~quote) | ((backslash - JSON_UNITS(1)) & ~backslash) | ((word - JSON_UNITS(0x20)) & ~word);
    if (surrogates) {
        uint64_t surrogate = word ^ JSON_UNITS(0xd800);
        found |= (surrogate - JSON_UNITS(0x800)) & ~surrogate;
    }
    return found & JSON_UNITS(0x8000);
}

static inline bool json_is_special(uint32_t c)
{
    return c == '"' || c == '\\' || c < 0x20;
}

static inline const uint8_t *json_scan8(const uint8_t *p, const uint8_t *end)
{
    while (end - p >= 8) {
        uint64_t found = json_special_bytes(json_load64(p));
        if (found)
            return p + (ctz64(found) >> 3);
        p += 8;
    }
    while (p < end && !json_is_special(*p))
        p++;
    return p;
}

static inline const uint16_t *json_scan16(const uint16_t *p, const uint16_t *end, bool surrogates)
{
    while (end - p >= 4) {
        uint64_t found = json_special_units(json_load64(p), surrogates);
        if (found)
            return p + (ctz64(found) >> 4);
        p += 4;
    }
    while (p < end && !json_is_special(*p) && !(surrogates && is_surrogate(*p)))
        p++;
    return p;
}

static inline bool json_equal8(const uint8_t *a, const uint8_t *b, size_t length)
{
    if (length >= 8) {
        for (size_t i = 0; i + 8 < length; i += 8)
            if (json_load64(a + i) != json_load64(b + i))
                return false;
        return json_load64(a + length - 8) == json_load64(b + length - 8);
    }
    if (length >= 4)
        return json_load32(a) == json_load32(b) && json_load32(a + length - 4) == json_load32(b + length - 4);
    for (size_t i = 0; i < length; i++)
        if (a[i] != b[i])
            return false;
    return true;
}

static inline uint32_t json_hash8(const uint8_t *p, size_t length)
{
    uint64_t h = length;
    if (length >= 8) {
        h ^= json_load64(p) ^ (json_load64(p + length - 8) * 0x9e3779b97f4a7c15ull);
    } else if (length >= 4) {
        h ^= json_load32(p) | (uint64_t)json_load32(p + length - 4) << 32;
    } else if (length > 0) {
        h ^= (uint64_t)p[0] << 8 | (uint64_t)p[length >> 1] << 16 | (uint64_t)p[length - 1] << 24;
    }
    return (h * 0xd6e8feb86659fd93ull) >> 32;
}

static const double json_powers_of_ten[] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22,
};

static const uint64_t json_integer_powers_of_ten[] = {
    1ull, 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull, 10000000ull, 100000000ull, 1000000000ull,
    10000000000ull, 100000000000ull, 1000000000000ull, 10000000000000ull, 100000000000000ull,
    1000000000000000ull, 10000000000000000ull, 100000000000000000ull, 1000000000000000000ull, 10000000000000000000ull,
};

/// Divides `high * 2^64 + low` by `divisor`, whose top bit is set and which is larger than `high`.
static uint64_t json_divide(uint64_t high, uint64_t low, uint64_t divisor, uint64_t *remainder)
{
    uint64_t upper = divisor >> 32, lower = (uint32_t)divisor;
    uint64_t quotient = 0;
    for (int shift = 32; shift >= 0; shift -= 32) {
        uint64_t next = (uint32_t)(low >> shift);
        uint64_t digit = high / upper;
        uint64_t rest = high % upper;
        while (digit >> 32 || digit * lower > (rest << 32 | next)) {
            digit--;
            rest += upper;
            if (rest >> 32)
                break;
        }
        high = (high << 32 | next) - digit * divisor;
        quotient = quotient << 32 | digit;
    }
    *remainder = high;
    return quotient;
}

/// `digits / 10^power`, rounded once, to the nearest double and to the even one in the middle.
/// `digits` is not zero and `power` is 1 to 19, so that the quotient is far from the limits of a double.
static double json_scale_down(uint64_t digits, int power)
{
    uint64_t divisor = json_integer_powers_of_ten[power];
    int digits_shift = clz64(digits), divisor_shift = clz64(divisor);
    int exponent = divisor_shift - digits_shift - 64;
    uint64_t high = digits << digits_shift, low = 0;
    divisor <<= divisor_shift;
    if (high >= divisor) {
        low = high << 63;
        high >>= 1;
        exponent++;
    }
    uint64_t remainder;
    uint64_t quotient = json_divide(high, low, divisor, &remainder);
    uint64_t mantissa = quotient >> 11;
    uint64_t dropped = quotient & 0x7ff;
    if (dropped > 0x400 || (dropped == 0x400 && (remainder || (mantissa & 1))))
        mantissa++;
    JSFloat64Union scale = { .u64 = (uint64_t)(exponent + 11 + 1023) << 52 };
    return (double)mantissa * scale.d;
}

/// The names of a layout as `JSON.stringify` writes them, each with the comma in front and the colon behind. A layout that
/// somebody holds never changes, and a template holds its own. It counts who uses it: a `toJSON` can run a full
/// collection, which forgets all templates, while one of them is being written from.
typedef struct JsonTemplate {
    JSShape *shape;
    /// The layout of the prototype while neither it nor the object has a `toJSON`, otherwise NULL.
    JSShape *proto_shape;
    uint32_t ref_count;
    int count;
    struct {
        uint32_t at;
        uint32_t length;
    } names[];
} JsonTemplate;

/// What JSON keeps from one document to the next. It hangs on the runtime until the next full collection. No template pushes
/// another one out: where two layouts share a place, the second one takes the next free place, and a quarter stays free.
typedef struct JsonMemory {
    JsonTemplate *templates[JSON_TEMPLATES];
    uint32_t seen[JSON_SEEN][JSON_SEEN_WAYS];
    uint32_t templates_made;
    /// The layout that the last object behind a name had. Only a guess: each name of a text is compared with it.
    JSShape *sites[JSON_SITES];
} JsonMemory;

static void json_template_free(JSRuntime *rt, JsonTemplate *t)
{
    if (t && --t->ref_count == 0) {
        js_free_shape(rt, t->shape);
        js_free_shape_null(rt, t->proto_shape);
        js_free_rt(rt, t);
    }
}

static void json_forget(JSRuntime *rt)
{
    JsonMemory *memory = rt->json_memory;
    rt->json_memory = NULL;
    for (int i = 0; i < JSON_TEMPLATES; i++)
        json_template_free(rt, memory->templates[i]);
    for (int i = 0; i < JSON_SITES; i++)
        js_free_shape_null(rt, memory->sites[i]);
    js_free_rt(rt, memory);
}

/// NULL if there is no room for it. Everything works without it.
static inline JsonMemory *json_memory(JSRuntime *rt)
{
    if (unlikely(!rt->json_memory)) {
        rt->json_memory = js_mallocz_rt(rt, sizeof(JsonMemory));
        rt->forget_json = json_forget;
    }
    return rt->json_memory;
}

/// The place of the template of a layout, or the free one where it belongs.
static inline JsonTemplate **json_template_place(JsonMemory *memory, JSShape *shape)
{
    uint32_t place = (uint32_t)(shape->hash * 0x9e3779b1u) >> 25;
    while (memory->templates[place] && memory->templates[place]->shape != shape)
        place = (place + 1) % JSON_TEMPLATES;
    return &memory->templates[place];
}

static inline JsonTemplate *json_template_of(JSRuntime *rt, JSShape *shape)
{
    return rt->json_memory ? *json_template_place(rt->json_memory, shape) : NULL;
}

/// Whether a layout with this hash was here not long ago. One that comes only once needs no template.
static bool json_comes_again(JsonMemory *memory, uint32_t hash)
{
    uint32_t *seen = memory->seen[(uint32_t)(hash * 0x9e3779b1u) >> 27];
    for (int i = 0; i < JSON_SEEN_WAYS; i++)
        if (seen[i] == hash)
            return true;
    memmove(seen + 1, seen, sizeof(seen[0]) * (JSON_SEEN_WAYS - 1));
    seen[0] = hash;
    return false;
}

/// Makes the template of a layout that comes for the second time. NULL if it has to be written name by name.
static no_inline JsonTemplate *json_template_make(JSRuntime *rt, JSObject *p)
{
    JsonMemory *memory = json_memory(rt);
    JSShape *shape = p->shape;
    JSShapeProperty *properties = get_shape_prop(shape);
    size_t size = 0;
    int count = shape->prop_count;
    if (!memory || count > JSON_TEMPLATE_NAMES || memory->templates_made >= JSON_TEMPLATE_LIMIT || !json_comes_again(memory, shape->hash))
        return NULL;
    for (int i = 0; i < count; i++) {
        JSAtom atom = properties[i].atom;
        if (atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom) || (properties[i].flags & (JS_PROP_TMASK | JS_PROP_ENUMERABLE)) != JS_PROP_ENUMERABLE)
            return NULL;
        JSString *name = rt->atom_array[atom];
        if (js_text_kind(name) != JS_ATOM_TYPE_STRING || js_text_is_wide(name) || json_scan8(str8(name), str8(name) + js_text_length(name)) != str8(name) + js_text_length(name))
            return NULL;
        size += js_text_length(name) + 4;
    }
    if (size > JSON_TEMPLATE_SIZE)
        return NULL;
    JsonTemplate *t = js_malloc_rt(rt, sizeof(*t) + sizeof(t->names[0]) * count + size + 16);
    if (!t)
        return NULL;
    *t = (JsonTemplate){ .shape = js_dup_shape(shape), .ref_count = 1, .count = count };
    uint8_t *to = (uint8_t *)&t->names[count];
    for (int i = 0; i < count; i++) {
        JSString *name = rt->atom_array[properties[i].atom];
        t->names[i].at = to - (uint8_t *)t;
        t->names[i].length = js_text_length(name) + 4;
        *to++ = ',';
        *to++ = '"';
        memcpy(to, str8(name), js_text_length(name));
        to += js_text_length(name);
        *to++ = '"';
        *to++ = ':';
    }
    memset(to, 0, 16);
    JSObject *proto = shape->proto;
    if (proto && !js_is_exotic(proto) && !proto->shape->proto && !find_own_property1(proto, JS_ATOM_toJSON) && !find_own_property1(p, JS_ATOM_toJSON))
        t->proto_shape = js_dup_shape(proto->shape);
    *json_template_place(memory, shape) = t;
    memory->templates_made++;
    return t;
}

typedef enum JsonStatus {
    JSON_OK,
    JSON_SYNTAX,
    JSON_THROWN,
} JsonStatus;

typedef struct JsonFrame {
    size_t base;
    size_t atom_base;
    size_t key_limit;
    JSShape *expected;
    JSAtom site;
    bool is_array;
    bool escaped;
} JsonFrame;

typedef struct JsonParser {
    JSContext *ctx;
    JSRuntime *rt;
    JSValue *values;
    size_t value_count;
    size_t value_capacity;
    JSAtom *atoms;
    size_t atom_count;
    size_t atom_capacity;
    JsonFrame *frames;
    size_t frame_count;
    size_t frame_capacity;
    uint16_t *scratch;
    size_t scratch_capacity;
    /// Which places of the two tables below are in use, and behind which names a layout stands that is too long to be kept.
    uint64_t used_keys[JSON_KEYS / 64];
    uint64_t used_texts;
    uint64_t long_sites;
    JSAtom keys[JSON_KEYS];
    JSString *texts[JSON_TEXTS];
    JSValue inline_values[32];
    JSAtom inline_atoms[32];
    JsonFrame inline_frames[16];
    const uint8_t *rest;
} JsonParser;

static no_inline bool json_grow(JSContext *ctx, void **list, void *inline_list, size_t *capacity, size_t item)
{
    size_t grown = *capacity * 2;
    void *moved = *list == inline_list ? js_malloc(ctx, grown * item) : js_realloc(ctx, *list, grown * item);
    if (!moved)
        return false;
    if (*list == inline_list)
        memcpy(moved, inline_list, *capacity * item);
    *list = moved;
    *capacity = grown;
    return true;
}

static inline bool json_push_value(JsonParser *s, JSValue v)
{
    if (unlikely(s->value_count == s->value_capacity) && !json_grow(s->ctx, (void **)&s->values, s->inline_values, &s->value_capacity, sizeof(JSValue))) {
        JS_FreeValue(s->ctx, v);
        return false;
    }
    s->values[s->value_count++] = v;
    return true;
}

static inline bool json_push_atom(JsonParser *s, JSAtom atom)
{
    if (unlikely(s->atom_count == s->atom_capacity) && !json_grow(s->ctx, (void **)&s->atoms, s->inline_atoms, &s->atom_capacity, sizeof(JSAtom))) {
        JS_FreeAtom(s->ctx, atom);
        return false;
    }
    s->atoms[s->atom_count++] = atom;
    return true;
}

static inline uint32_t json_site(JSAtom site)
{
    return (uint32_t)(site * 0x9e3779b1u) >> 26;
}

/// The layout to expect behind a name. The one of another realm has another prototype.
static inline JSShape *json_expected(JsonParser *s, JSAtom site)
{
    JsonMemory *memory = s->rt->json_memory;
    JSShape *shape = memory ? memory->sites[json_site(site)] : NULL;
    return shape && shape->proto == JS_VALUE_GET_OBJ(s->ctx->class_proto[JS_CLASS_OBJECT]) ? js_dup_shape(shape) : NULL;
}

static inline void json_expect(JsonParser *s, JSAtom site, JSShape *shape)
{
    JsonMemory *memory = json_memory(s->rt);
    uint32_t place = json_site(site);
    if (!memory)
        return;
    js_free_shape_null(s->rt, memory->sites[place]);
    memory->sites[place] = js_dup_shape(shape);
    if (unlikely(shape->prop_count > JSON_KEPT_NAMES))
        s->long_sites |= 1ull << place;
}

static inline bool json_push_frame(JsonParser *s, JSAtom site, bool is_array)
{
    if (unlikely(s->frame_count == s->frame_capacity) && !json_grow(s->ctx, (void **)&s->frames, s->inline_frames, &s->frame_capacity, sizeof(JsonFrame)))
        return false;
    s->frames[s->frame_count++] = (JsonFrame){
        .base = s->value_count,
        .atom_base = s->atom_count,
        .key_limit = JSON_MANY_KEYS,
        .expected = is_array ? NULL : json_expected(s, site),
        .site = site,
        .is_array = is_array,
    };
    return true;
}

static void json_parser_init(JsonParser *s, JSContext *ctx)
{
    s->ctx = ctx;
    s->rt = ctx->rt;
    s->values = s->inline_values;
    s->value_count = 0;
    s->value_capacity = countof(s->inline_values);
    s->atoms = s->inline_atoms;
    s->atom_count = 0;
    s->atom_capacity = countof(s->inline_atoms);
    s->frames = s->inline_frames;
    s->frame_count = 0;
    s->frame_capacity = countof(s->inline_frames);
    s->scratch = NULL;
    s->scratch_capacity = 0;
    s->rest = NULL;
    memset(s->used_keys, 0, sizeof(s->used_keys));
    s->used_texts = 0;
    s->long_sites = 0;
}

/// Gives back what a document that was not finished left on the stacks, and keeps the first `count` values.
static void json_parser_unwind(JsonParser *s, size_t count)
{
    while (s->value_count > count)
        JS_FreeValue(s->ctx, s->values[--s->value_count]);
    while (s->atom_count)
        JS_FreeAtom(s->ctx, s->atoms[--s->atom_count]);
    while (s->frame_count)
        js_free_shape_null(s->rt, s->frames[--s->frame_count].expected);
}

static void json_parser_free(JsonParser *s)
{
    json_parser_unwind(s, 0);
    JsonMemory *memory = s->rt->json_memory;
    for (uint64_t left = memory ? s->long_sites : 0; left; left &= left - 1) {
        js_free_shape_null(s->rt, memory->sites[ctz64(left)]);
        memory->sites[ctz64(left)] = NULL;
    }
    for (int i = 0; i < countof(s->used_keys); i++)
        for (uint64_t left = s->used_keys[i]; left; left &= left - 1)
            JS_FreeAtom(s->ctx, s->keys[i * 64 + ctz64(left)]);
    for (uint64_t left = s->used_texts; left; left &= left - 1)
        js_free_string(s->rt, s->texts[ctz64(left)]);
    if (s->values != s->inline_values)
        js_free(s->ctx, s->values);
    if (s->atoms != s->inline_atoms)
        js_free(s->ctx, s->atoms);
    if (s->frames != s->inline_frames)
        js_free(s->ctx, s->frames);
    js_free(s->ctx, s->scratch);
}

static bool json_reserve_scratch(JsonParser *s, size_t units)
{
    if (units <= s->scratch_capacity)
        return true;
    size_t capacity = max_int64(units, s->scratch_capacity * 2);
    uint16_t *scratch = js_realloc(s->ctx, s->scratch, capacity * sizeof(uint16_t));
    if (!scratch)
        return false;
    s->scratch = scratch;
    s->scratch_capacity = capacity;
    return true;
}

static JSValue json_text8(JsonParser *s, const uint8_t *p, size_t length)
{
    if (length == 0)
        return js_empty_string(s->rt);
    if (length > JSON_SHORT_TEXT)
        return js_new_string8_len(s->ctx, (const char *)p, length);
    uint32_t place = json_hash8(p, length) % JSON_TEXTS;
    JSString **slot = &s->texts[place];
    JSString *known = s->used_texts >> place & 1 ? *slot : NULL;
    if (known && js_text_length(known) == length && json_equal8((const uint8_t *)(known + 1), p, length))
        return js_dup(JS_MKPTR(JS_TAG_STRING, known));
    JSValue text = js_new_string8_len(s->ctx, (const char *)p, length);
    if (JS_IsException(text))
        return text;
    if (known)
        js_free_string(s->rt, known);
    *slot = JS_VALUE_GET_STRING(js_dup(text));
    s->used_texts |= 1ull << place;
    return text;
}

static JSValue json_text16(JsonParser *s, const uint16_t *p, size_t length)
{
    if (length == 0)
        return js_empty_string(s->rt);
    uint16_t bits = 0;
    for (size_t i = 0; i < length; i++)
        bits |= p[i];
    if (bits > 0xff)
        return js_new_string16_len(s->ctx, p, length);
    JSString *string = js_alloc_string(s->ctx, length, 0);
    if (!string)
        return JS_EXCEPTION;
    uint8_t *to = (uint8_t *)(string + 1);
    for (size_t i = 0; i < length; i++)
        to[i] = p[i];
    to[length] = 0;
    return JS_MKPTR(JS_TAG_STRING, string);
}

/// A string that is a value of a text in 16-bit units. Past `JSON_NARROWED_TEXT` units it keeps the width of the text,
/// as in Bun. A key never does: an atom of ASCII is stored in bytes.
static JSValue json_value16(JsonParser *s, const uint16_t *p, size_t length)
{
    if (length > JSON_NARROWED_TEXT)
        return js_new_string16_len(s->ctx, p, length);
    return json_text16(s, p, length);
}

/// Finds the object layout with these properties in this order, or makes it. A key that occurs twice keeps its
/// first place and its last value: `count` then becomes smaller. The caller owns the result.
static JSShape *json_shape_for(JsonParser *s, JSAtom *atoms, JSValue *values, size_t *count)
{
    JSRuntime *rt = s->rt;
    JSObject *proto = JS_VALUE_GET_OBJ(s->ctx->class_proto[JS_CLASS_OBJECT]);
    size_t n = *count;
    for (;;) {
        uint32_t hash = shape_initial_hash(proto);
        for (size_t i = 0; i < n; i++)
            hash = shape_hash(rt, hash, atoms[i], JS_PROP_C_W_E);
        for (JSShape *known = rt->shape_hash[get_shape_hash(hash, rt->shape_hash_bits)]; known; known = known->shape_hash_next) {
            if (known->hash != hash || known->proto != proto || known->prop_count != n)
                continue;
            JSShapeProperty *properties = get_shape_prop(known);
            size_t same = 0;
            while (same < n && properties[same].atom == atoms[same] && properties[same].flags == JS_PROP_C_W_E)
                same++;
            if (same == n)
                return js_dup_shape(known);
        }
        int hash_size = JS_PROP_INITIAL_HASH_SIZE;
        while (hash_size < n)
            hash_size *= 2;
        JSShape *shape = js_new_shape2(s->ctx, proto, hash_size, max_int(n, JS_PROP_INITIAL_SIZE));
        if (!shape)
            return NULL;
        size_t kept = 0;
        for (size_t i = 0; i < n; i++) {
            JSAtom atom = atoms[i];
            JSShapeProperty *properties = get_shape_prop(shape);
            uint32_t place = prop_hash_end(shape)[-(intptr_t)hash_atom(atom, shape->prop_hash_mask, shape->prop_hash_seed) - 1];
            while (place && properties[place - 1].atom != atom)
                place = properties[place - 1].hash_next;
            if (!place && add_shape_property(s->ctx, &shape, NULL, atom, JS_PROP_C_W_E)) {
                js_free_shape(rt, shape);
                return NULL;
            }
            JSValue value = values[i];
            values[i] = JS_UNDEFINED;
            atoms[i] = JS_ATOM_NULL;
            if (place) {
                JS_FreeAtom(s->ctx, atom);
                JS_FreeValue(s->ctx, values[place - 1]);
                values[place - 1] = value;
            } else {
                atoms[kept] = atom;
                values[kept++] = value;
            }
        }
        if (kept == n)
            return shape;
        js_free_shape(rt, shape);
        n = *count = kept;
    }
}

/// The keys so far are those of the expected layout: puts them on the stack, because the next one is another.
static no_inline bool json_leave_expected(JsonParser *s, JsonFrame *frame)
{
    JSShape *expected = frame->expected;
    size_t matched = s->value_count - frame->base;
    frame->expected = NULL;
    bool pushed = true;
    for (size_t i = 0; i < matched && pushed; i++)
        pushed = json_push_atom(s, JS_DupAtom(s->ctx, get_shape_prop(expected)[i].atom));
    js_free_shape(s->rt, expected);
    return pushed;
}

/// Lets go of the values that a later one with the same key replaced, so that a long object does not keep them all
/// until it ends. The next time is when the object has twice as many keys.
static no_inline bool json_drop_replaced(JsonParser *s, JsonFrame *frame)
{
    size_t count = s->value_count - frame->base;
    JSShape *shape = json_shape_for(s, s->atoms + frame->atom_base, s->values + frame->base, &count);
    if (!shape)
        return false;
    js_free_shape(s->rt, shape);
    s->value_count = frame->base + count;
    s->atom_count = frame->atom_base + count;
    frame->key_limit = max_int64(JSON_MANY_KEYS, count * 2);
    return true;
}

static JSValue json_close_object(JsonParser *s)
{
    JsonFrame *frame = &s->frames[s->frame_count - 1];
    size_t count = s->value_count - frame->base;
    JSShape *shape = frame->expected;
    if (count == 0) {
        s->frame_count--;
        js_free_shape_null(s->rt, shape);
        return JS_NewObject(s->ctx);
    }
    if (shape && shape->prop_count == count) {
        s->frame_count--;
    } else {
        if (shape && !json_leave_expected(s, frame))
            return JS_EXCEPTION;
        JSAtom *atoms = s->atoms + frame->atom_base;
        shape = json_shape_for(s, atoms, s->values + frame->base, &count);
        if (!shape)
            return JS_EXCEPTION;
        while (s->atom_count > frame->atom_base)
            JS_FreeAtom(s->ctx, s->atoms[--s->atom_count]);
        if (!frame->escaped)
            json_expect(s, frame->site, shape);
        s->frame_count--;
    }
    s->value_count = frame->base;
#ifdef LOKMA_JSVALUE64
    JSValue *values = s->values + frame->base;
    JSValue object = JS_NewObjectFromShape(s->ctx, shape, JS_CLASS_OBJECT, NULL);
    if (unlikely(JS_IsException(object))) {
        for (size_t i = 0; i < count; i++)
            JS_FreeValue(s->ctx, values[i]);
        return object;
    }
    JSProperty *props = JS_VALUE_GET_OBJ(object)->prop;
    for (size_t i = 0; i < count; i++)
        props[i].u.value = values[i];
    return object;
#else
    _Static_assert(sizeof(JSProperty) == sizeof(JSValue), "values of a new object are copied in one block");
    return JS_NewObjectFromShape(s->ctx, shape, JS_CLASS_OBJECT, (JSProperty *)(s->values + frame->base));
#endif
}

/// The values of the stack from `base` on, as an array.
static JSValue json_array_from(JsonParser *s, size_t base)
{
    size_t count = s->value_count - base;
    JSValue array = JS_NewArray(s->ctx);
    if (JS_IsException(array) || count == 0)
        return array;
    JSValue *values = js_malloc(s->ctx, count * sizeof(JSValue));
    if (!values) {
        JS_FreeValue(s->ctx, array);
        return JS_EXCEPTION;
    }
    memcpy(values, s->values + base, count * sizeof(JSValue));
    s->value_count = base;
    JSObject *object = JS_VALUE_GET_OBJ(array);
    object->u.array.u.values = values;
    object->u.array.u1.size = count;
    object->u.array.count = count;
    object->prop[0].u.value = js_int32(count);
    return array;
}

static JSValue json_close_array(JsonParser *s)
{
    return json_array_from(s, s->frames[--s->frame_count].base);
}

#define JSON_TEMPLATE static inline __attribute__((always_inline))

JSON_TEMPLATE uint32_t json_unit(const uint8_t *p, bool wide)
{
    return wide ? *(const uint16_t *)p : *p;
}

JSON_TEMPLATE const uint8_t *json_scan(const uint8_t *p, const uint8_t *end, bool wide)
{
    return wide ? (const uint8_t *)json_scan16((const uint16_t *)p, (const uint16_t *)end, false) : json_scan8(p, end);
}

JSON_TEMPLATE JSValue json_text(JsonParser *s, const uint8_t *p, size_t length, bool wide)
{
    return wide ? json_text16(s, (const uint16_t *)p, length) : json_text8(s, p, length);
}

JSON_TEMPLATE const uint8_t *json_skip_space(const uint8_t *p, const uint8_t *end, bool wide)
{
    while (p < end) {
        uint32_t c = json_unit(p, wide);
        if (c > ' ' || (c != ' ' && c != '\n' && c != '\r' && c != '\t'))
            break;
        p += 1 + wide;
    }
    return p;
}

/// Reads the rest of a string that has escapes. `start` is its first character, `p` the first backslash.
static no_inline JsonStatus json_unescape(JsonParser *s, const uint8_t *start, const uint8_t **pp, const uint8_t *end, JSValue *result, bool wide, bool is_value)
{
    const size_t unit = 1 + wide;
    const uint8_t *p = *pp;
    while (p < end && json_unit(p, wide) == '\\') {
        if (end - p <= unit)
            return JSON_SYNTAX;
        p = json_scan(p + 2 * unit, end, wide);
    }
    if (p == end || json_unit(p, wide) != '"')
        return JSON_SYNTAX;
    const uint8_t *close = p;
    if (!json_reserve_scratch(s, (close - start) / unit))
        return JSON_THROWN;
    uint16_t *to = s->scratch;
    p = start;
    for (;;) {
        const uint8_t *run = json_scan(p, close, wide);
        for (; p < run; p += unit)
            *to++ = json_unit(p, wide);
        if (p == close)
            break;
        uint32_t c = json_unit(p + unit, wide);
        p += 2 * unit;
        switch (c) {
        case '"':
        case '\\':
        case '/':
            break;
        case 'b':
            c = '\b';
            break;
        case 'f':
            c = '\f';
            break;
        case 'n':
            c = '\n';
            break;
        case 'r':
            c = '\r';
            break;
        case 't':
            c = '\t';
            break;
        case 'u':
            if (close - p < 4 * unit)
                return JSON_SYNTAX;
            c = 0;
            for (int i = 0; i < 4; i++, p += unit) {
                uint32_t digit = json_unit(p, wide);
                int hex = digit < 0x80 ? from_hex(digit) : -1;
                if (hex < 0)
                    return JSON_SYNTAX;
                c = c << 4 | hex;
            }
            break;
        default:
            return JSON_SYNTAX;
        }
        *to++ = c;
    }
    *pp = close + unit;
    *result = wide && is_value ? json_value16(s, s->scratch, to - s->scratch) : json_text16(s, s->scratch, to - s->scratch);
    return JS_IsException(*result) ? JSON_THROWN : JSON_OK;
}

JSON_TEMPLATE bool json_is_key(const JSString *key, const uint8_t *p, size_t length, bool wide)
{
    if (js_text_length(key) != length)
        return false;
    if (js_text_is_wide(key))
        return wide && !memcmp(key + 1, p, length * 2);
    if (!wide)
        return json_equal8((const uint8_t *)(key + 1), p, length);
    for (size_t i = 0; i < length; i++)
        if (((const uint8_t *)(key + 1))[i] != ((const uint16_t *)p)[i])
            return false;
    return true;
}

static JSAtom json_atom_of(JsonParser *s, JSValue text)
{
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_NewAtomStr(s->ctx, JS_VALUE_GET_STRING(text));
    if (atom == JS_ATOM_NULL)
        JS_ThrowOutOfMemory(s->ctx);
    return atom;
}

/// The atom of a key that starts with a digit: often an index, which is an atom without text.
static no_inline JSAtom json_digit_key(JsonParser *s, const uint8_t *p, size_t length, bool wide)
{
    uint32_t index = 0;
    size_t i = 0;
    if (length <= 9 && (length == 1 || json_unit(p, wide) != '0'))
        for (; i < length && is_digit(json_unit(p + i * (1 + wide), wide)); i++)
            index = index * 10 + (json_unit(p + i * (1 + wide), wide) - '0');
    return i == length ? __JS_AtomFromUInt32(index) : json_atom_of(s, json_text(s, p, length, wide));
}

/// The atom of a key without escapes. The caller owns it.
JSON_TEMPLATE JSAtom json_key(JsonParser *s, const uint8_t *p, size_t length, bool wide)
{
    if (length && is_digit(json_unit(p, wide)))
        return json_digit_key(s, p, length, wide);
    uint32_t hash = length;
    if (wide) {
        for (size_t i = 0; i < length && i < 16; i++)
            hash = (hash ^ ((const uint16_t *)p)[i]) * 0x01000193;
        hash ^= hash >> 15;
    } else {
        hash = json_hash8(p, length);
    }
    hash %= JSON_KEYS;
    JSAtom *slot = &s->keys[hash];
    uint64_t *used = &s->used_keys[hash / 64], bit = 1ull << hash % 64;
    if ((*used & bit) && json_is_key(s->rt->atom_array[*slot], p, length, wide))
        return JS_DupAtom(s->ctx, *slot);
    JSAtom atom = wide ? JS_ATOM_NULL : __JS_FindAtom(s->rt, (const char *)p, length, JS_ATOM_TYPE_STRING);
    if (atom == JS_ATOM_NULL)
        atom = json_atom_of(s, wide ? json_text16(s, (const uint16_t *)p, length) : js_new_string8_len(s->ctx, (const char *)p, length));
    if (atom == JS_ATOM_NULL)
        return atom;
    if (*used & bit)
        JS_FreeAtom(s->ctx, *slot);
    *slot = JS_DupAtom(s->ctx, atom);
    *used |= bit;
    return atom;
}

/// Reads a number that is too long or too extreme for the exact arithmetic of `json_number`.
static no_inline JsonStatus json_long_number(JsonParser *s, const uint8_t *p, size_t length, JSValue *result, bool wide)
{
    char inline_text[JSON_NUMBER_TEXT];
    char *text = inline_text;
    if (length >= sizeof(inline_text)) {
        if (!json_reserve_scratch(s, length / 2 + 1))
            return JSON_THROWN;
        text = (char *)s->scratch;
    }
    for (size_t i = 0; i < length; i++)
        text[i] = json_unit(p + i * (1 + wide), wide);
    text[length] = 0;
    *result = js_number(strtod(text, NULL));
    return JSON_OK;
}

JSON_TEMPLATE JsonStatus json_number(JsonParser *s, const uint8_t **pp, const uint8_t *end, JSValue *result, bool wide)
{
    const size_t unit = 1 + wide;
    const uint8_t *start = *pp, *p = start;
    bool negative = json_unit(p, wide) == '-';
    if (negative)
        p += unit;
    uint64_t digits = 0;
    const uint8_t *first = p;
    while (p < end && is_digit(json_unit(p, wide))) {
        digits = digits * 10 + (json_unit(p, wide) - '0');
        p += unit;
    }
    size_t count = (p - first) / unit;
    if (count == 0)
        return JSON_SYNTAX;
    if (count > 1 && json_unit(first, wide) == '0') {
        *pp = first + unit;
        *result = negative ? js_number(-0.0) : js_int32(0);
        return JSON_OK;
    }
    int64_t exponent = 0;
    if (p < end && json_unit(p, wide) == '.') {
        const uint8_t *fraction = p += unit;
        while (p < end && is_digit(json_unit(p, wide))) {
            digits = digits * 10 + (json_unit(p, wide) - '0');
            p += unit;
        }
        if (p == fraction)
            return JSON_SYNTAX;
        exponent = -(int64_t)((p - fraction) / unit);
        count -= exponent;
    }
    if (p < end && (json_unit(p, wide) | 0x20) == 'e') {
        const uint8_t *mark = p;
        p += unit;
        bool down = p < end && json_unit(p, wide) == '-';
        if (down || (p < end && json_unit(p, wide) == '+'))
            p += unit;
        const uint8_t *power_start = p;
        int64_t power = 0;
        while (p < end && is_digit(json_unit(p, wide))) {
            if (power < 1000000)
                power = power * 10 + (json_unit(p, wide) - '0');
            p += unit;
        }
        if (p == power_start)
            p = mark;
        else
            exponent += down ? -power : power;
    }
    *pp = p;
    double number;
    if (count <= 19) {
        if (exponent == 0 && digits <= INT32_MAX && (digits || !negative)) {
            *result = js_int32(negative ? -(int32_t)digits : (int32_t)digits);
            return JSON_OK;
        }
        if (digits == 0 || exponent == 0)
            number = digits;
        else if (digits <= 1ull << 53 && exponent < 0 && exponent >= -22)
            number = (double)digits / json_powers_of_ten[-exponent];
        else if (digits <= 1ull << 53 && exponent > 0 && exponent <= 22)
            number = (double)digits * json_powers_of_ten[exponent];
        else if (exponent < 0 && exponent >= -19)
            number = json_scale_down(digits, -exponent);
        else
            return json_long_number(s, start, (p - start) / unit, result, wide);
        *result = js_number(negative ? -number : number);
        return JSON_OK;
    }
    return json_long_number(s, start, (p - start) / unit, result, wide);
}

JSON_TEMPLATE bool json_word(const uint8_t **pp, const uint8_t *end, const char *word, size_t length, bool wide)
{
    const size_t unit = 1 + wide;
    if ((size_t)(end - *pp) < length * unit)
        return false;
    for (size_t i = 0; i < length; i++)
        if (json_unit(*pp + i * unit, wide) != (uint8_t)word[i])
            return false;
    *pp += length * unit;
    return true;
}

/// Reads a key and the colon behind it. While the keys of an object are those of the layout that the last object
/// in this place had, they are only compared.
JSON_TEMPLATE JsonStatus json_member(JsonParser *s, const uint8_t **pp, const uint8_t *end, JSAtom *site, bool wide)
{
    const size_t unit = 1 + wide;
    const uint8_t *p = *pp;
    if (p == end || json_unit(p, wide) != '"')
        return JSON_SYNTAX;
    p += unit;
    JsonFrame *frame = &s->frames[s->frame_count - 1];
    JSShape *expected = frame->expected;
    if (expected) {
        size_t index = s->value_count - frame->base;
        if (index < expected->prop_count) {
            JSAtom atom = get_shape_prop(expected)[index].atom;
            if (!__JS_AtomIsTaggedInt(atom)) {
                const JSString *key = s->rt->atom_array[atom];
                size_t bytes = (size_t)js_text_length(key) * unit;
                if ((size_t)(end - p) > bytes && json_unit(p + bytes, wide) == '"' && json_is_key(key, p, js_text_length(key), wide)) {
                    *site = atom;
                    p += bytes + unit;
                    goto colon;
                }
            }
        }
        if (!json_leave_expected(s, frame))
            return JSON_THROWN;
    }
    if (s->value_count - frame->base >= frame->key_limit && !json_drop_replaced(s, frame))
        return JSON_THROWN;
    const uint8_t *start = p;
    p = json_scan(p, end, wide);
    if (p == end)
        return JSON_SYNTAX;
    JSAtom atom;
    if (json_unit(p, wide) == '"') {
        atom = json_key(s, start, (p - start) / unit, wide);
        p += unit;
    } else {
        JSValue text;
        JsonStatus status = json_unescape(s, start, &p, end, &text, wide, false);
        if (status != JSON_OK)
            return status;
        frame->escaped = true;
        atom = json_atom_of(s, text);
    }
    if (atom == JS_ATOM_NULL || !json_push_atom(s, atom))
        return JSON_THROWN;
    *site = atom;
colon:
    p = json_skip_space(p, end, wide);
    if (p == end || json_unit(p, wide) != ':')
        return JSON_SYNTAX;
    *pp = p + unit;
    return JSON_OK;
}

/// Reads one document into `s->values[0]`. Containers that are not finished wait in `s->frames`, not on the stack.
JSON_TEMPLATE JsonStatus json_document(JsonParser *s, const uint8_t *p, const uint8_t *end, bool wide)
{
    const size_t unit = 1 + wide;
    JSAtom site = JS_ATOM_NULL;
    JsonStatus status;
    JSValue v;
value:
    p = json_skip_space(p, end, wide);
    if (p == end)
        return JSON_SYNTAX;
    switch (json_unit(p, wide)) {
    case '{':
        if (!json_push_frame(s, site, false))
            return JSON_THROWN;
        p = json_skip_space(p + unit, end, wide);
        if (p < end && json_unit(p, wide) == '}')
            goto close;
        goto member;
    case '[':
        if (!json_push_frame(s, site, true))
            return JSON_THROWN;
        p = json_skip_space(p + unit, end, wide);
        if (p < end && json_unit(p, wide) == ']')
            goto close;
        goto value;
    case '"': {
        const uint8_t *start = p + unit;
        p = json_scan(start, end, wide);
        if (p == end)
            return JSON_SYNTAX;
        if (json_unit(p, wide) == '"') {
            v = wide ? json_value16(s, (const uint16_t *)start, (p - start) / unit) : json_text8(s, start, (p - start) / unit);
            p += unit;
            break;
        }
        status = json_unescape(s, start, &p, end, &v, wide, true);
        if (status != JSON_OK)
            return status;
        break;
    }
    case 't':
        if (!json_word(&p, end, "true", 4, wide))
            return JSON_SYNTAX;
        v = JS_TRUE;
        break;
    case 'f':
        if (!json_word(&p, end, "false", 5, wide))
            return JSON_SYNTAX;
        v = JS_FALSE;
        break;
    case 'n':
        if (!json_word(&p, end, "null", 4, wide))
            return JSON_SYNTAX;
        v = JS_NULL;
        break;
    default:
        status = json_number(s, &p, end, &v, wide);
        if (status != JSON_OK)
            return status;
        break;
    }
finished:
    if (JS_IsException(v) || !json_push_value(s, v))
        return JSON_THROWN;
    p = json_skip_space(p, end, wide);
    if (s->frame_count == 0) {
        s->rest = p;
        return p == end ? JSON_OK : JSON_SYNTAX;
    }
    if (p == end)
        return JSON_SYNTAX;
    JsonFrame *frame = &s->frames[s->frame_count - 1];
    uint32_t c = json_unit(p, wide);
    if (c == ',') {
        p += unit;
        if (frame->is_array) {
            site = frame->site;
            goto value;
        }
        p = json_skip_space(p, end, wide);
        goto member;
    }
    if (c != (frame->is_array ? ']' : '}'))
        return JSON_SYNTAX;
close:
    p += unit;
    v = s->frames[s->frame_count - 1].is_array ? json_close_array(s) : json_close_object(s);
    goto finished;
member:
    status = json_member(s, &p, end, &site, wide);
    if (status != JSON_OK)
        return status;
    goto value;
}

static no_inline JsonStatus json_document8(JsonParser *s, const uint8_t *text, size_t length)
{
    return json_document(s, text, text + length, false);
}

static no_inline JsonStatus json_document16(JsonParser *s, const uint8_t *text, size_t length)
{
    return json_document(s, text, text + length * 2, true);
}

/// Reads a document that is in memory. Nothing is garbage while it is read, so the collector waits until the end.
static JsonStatus json_read(JSContext *ctx, const void *characters, size_t length, bool is_16_bit, JSValue *result)
{
    JsonParser parser;
    json_parser_init(&parser, ctx);
    size_t threshold = ctx->rt->malloc_gc_threshold;
    ctx->rt->malloc_gc_threshold = SIZE_MAX;
    JsonStatus status = is_16_bit ? json_document16(&parser, characters, length) : json_document8(&parser, characters, length);
    ctx->rt->malloc_gc_threshold = threshold;
    if (status == JSON_OK)
        *result = parser.values[--parser.value_count];
    json_parser_free(&parser);
    return status;
}

typedef enum JsonToken {
    JSON_TOKEN_END,
    JSON_TOKEN_ERROR,
    JSON_TOKEN_STRING,
    JSON_TOKEN_VALUE,
    JSON_TOKEN_NAME,
    JSON_TOKEN_MARK,
} JsonToken;

/// Reads a text that has a mistake once more, only to find the words for it.
typedef struct JsonMistake {
    const void *characters;
    size_t length;
    size_t position;
    bool is_16_bit;
    JsonToken token;
    size_t token_start;
    size_t token_end;
    const char *words;
    size_t quoted_start;
    size_t quoted_end;
    const char *after;
    bool cut_off;
    const char *trailing;
} JsonMistake;

static uint32_t json_mistake_at(const JsonMistake *m, size_t i)
{
    return i >= m->length ? UINT32_MAX : m->is_16_bit ? ((const uint16_t *)m->characters)[i] : ((const uint8_t *)m->characters)[i];
}

/// The words, then the characters from `start` to `end`, then `after`.
static void json_mistake_say(JsonMistake *m, const char *words, size_t start, size_t end, const char *after)
{
    m->words = words;
    m->quoted_start = start;
    m->quoted_end = end;
    m->after = after;
}

static JsonToken json_mistake_in_token(JsonMistake *m, const char *words)
{
    json_mistake_say(m, words, 0, 0, "");
    return JSON_TOKEN_ERROR;
}

static bool json_is_digit(uint32_t c)
{
    return c >= '0' && c <= '9';
}

static JsonToken json_mistake_string(JsonMistake *m)
{
    size_t i = m->position + 1;
    for (;; i++) {
        uint32_t c = json_mistake_at(m, i);
        if (c == '"')
            break;
        if (c == UINT32_MAX || c < ' ') {
            m->cut_off = c == UINT32_MAX;
            return json_mistake_in_token(m, "Unterminated string");
        }
        if (c != '\\')
            continue;
        c = json_mistake_at(m, ++i);
        if (c == UINT32_MAX) {
            m->cut_off = true;
            return json_mistake_in_token(m, "Unterminated string");
        }
        if (c == 'u') {
            if (m->length - i <= 4)
                return json_mistake_in_token(m, "\\u must be followed by 4 hex digits");
            for (size_t k = 1; k <= 4; k++) {
                uint32_t digit = json_mistake_at(m, i + k);
                if (digit > 0x7f || from_hex(digit) < 0) {
                    json_mistake_say(m, "\"\\u", i + 1, i + 5, "\" is not a valid unicode escape");
                    return JSON_TOKEN_ERROR;
                }
            }
            i += 4;
        } else if (c > 0x7f || !c || !strchr("\"\\/bfnrt", c)) {
            json_mistake_say(m, "Invalid escape character ", i, i + 1, "");
            return JSON_TOKEN_ERROR;
        }
    }
    m->position = i + 1;
    return JSON_TOKEN_STRING;
}

static JsonToken json_mistake_number(JsonMistake *m)
{
    size_t i = m->position;
    if (json_mistake_at(m, i) == '-')
        i++;
    if (!json_is_digit(json_mistake_at(m, i))) {
        m->cut_off = i >= m->length;
        return json_mistake_in_token(m, "Invalid number");
    }
    if (json_mistake_at(m, i++) != '0')
        while (json_is_digit(json_mistake_at(m, i)))
            i++;
    if (json_mistake_at(m, i) == '.') {
        if (!json_is_digit(json_mistake_at(m, ++i))) {
            m->cut_off = i >= m->length;
            return json_mistake_in_token(m, "Invalid digits after decimal point");
        }
        while (json_is_digit(json_mistake_at(m, i)))
            i++;
    }
    if ((json_mistake_at(m, i) | 0x20) == 'e') {
        size_t exponent = i + 1;
        uint32_t sign = json_mistake_at(m, exponent);
        if (sign == '+' || sign == '-')
            exponent++;
        for (; json_is_digit(json_mistake_at(m, exponent)); exponent++)
            i = exponent + 1;
    }
    m->position = i;
    return JSON_TOKEN_VALUE;
}

static bool json_mistake_is_name(uint32_t c)
{
    return c <= 0x7f && lre_is_id_continue_byte(c);
}

static JsonToken json_mistake_read(JsonMistake *m)
{
    static const char *const words[] = { "true", "false", "null" };
    uint32_t c = json_mistake_at(m, m->position);
    while (c == ' ' || c == '\t' || c == '\n' || c == '\r')
        c = json_mistake_at(m, ++m->position);
    m->token_start = m->position;
    if (c == UINT32_MAX)
        return JSON_TOKEN_END;
    if (c == '"')
        return json_mistake_string(m);
    if (c == '-' || json_is_digit(c))
        return json_mistake_number(m);
    if (c <= 0x7f && c && strchr("[]{}(),:;.=", c)) {
        m->position++;
        return JSON_TOKEN_MARK;
    }
    if (c == '\'')
        return json_mistake_in_token(m, "Single quotes (') are not allowed in JSON");
    if (!json_mistake_is_name(c)) {
        json_mistake_say(m, "Unrecognized token '", m->position, m->position + 1, "'");
        return JSON_TOKEN_ERROR;
    }
    for (size_t w = 0; w < countof(words); w++) {
        size_t length = strlen(words[w]), i = 0;
        while (i < length && json_mistake_at(m, m->position + i) == (uint8_t)words[w][i])
            i++;
        if (i == length) {
            m->position += length;
            return JSON_TOKEN_VALUE;
        }
    }
    while (json_mistake_is_name(json_mistake_at(m, m->position)))
        m->position++;
    return JSON_TOKEN_NAME;
}

/// False if the next token itself is the mistake.
static bool json_mistake_next(JsonMistake *m)
{
    m->token = json_mistake_read(m);
    m->token_end = m->position;
    return m->token != JSON_TOKEN_ERROR;
}

static bool json_mistake_is(const JsonMistake *m, char mark)
{
    return m->token == JSON_TOKEN_MARK && json_mistake_at(m, m->token_start) == (uint8_t)mark;
}

/// Goes through the text as the parser of JavaScriptCore does and stops where that one does.
static void json_mistake_find(JSContext *ctx, JsonMistake *m)
{
    DynBuf open;
    js_dbuf_init(ctx, &open);
    json_mistake_say(m, m->trailing ? m->trailing : "Unable to parse JSON string", 0, 0, "");
    if (!json_mistake_next(m))
        goto done;
    for (;;) {
        bool is_array = json_mistake_is(m, '['), is_object = json_mistake_is(m, '{');
        if (is_array || is_object) {
            if (dbuf_putc(&open, is_array ? ']' : '}') || !json_mistake_next(m))
                goto done;
            if (is_array && !json_mistake_is(m, ']'))
                continue;
        } else if (m->token == JSON_TOKEN_STRING || m->token == JSON_TOKEN_VALUE) {
            if (!json_mistake_next(m))
                goto done;
        } else {
            if (m->token == JSON_TOKEN_END)
                json_mistake_say(m, "Unexpected EOF", 0, 0, "");
            else if (m->token == JSON_TOKEN_NAME)
                json_mistake_say(m, "Unexpected identifier \"", m->token_start, m->token_end, "\"");
            else
                json_mistake_say(m, "Unexpected token '", m->token_start, m->token_end, "'");
            goto done;
        }
        bool is_first = is_object;
        for (;;) {
            if (!open.size)
                goto done;
            char close = open.buf[open.size - 1];
            if (json_mistake_is(m, close)) {
                open.size--;
                is_first = false;
                if (!json_mistake_next(m))
                    goto done;
                continue;
            }
            if (!is_first) {
                if (!json_mistake_is(m, ',')) {
                    json_mistake_say(m, close == ']' ? "Expected ']'" : "Expected '}'", 0, 0, "");
                    goto done;
                }
                if (!json_mistake_next(m))
                    goto done;
                if (close == ']') {
                    if (!json_mistake_is(m, ']'))
                        break;
                    json_mistake_say(m, "Unexpected comma at the end of array expression", 0, 0, "");
                    goto done;
                }
            }
            if (m->token != JSON_TOKEN_STRING) {
                json_mistake_say(m, is_first ? "Expected '}'" : "Property name must be a string literal", 0, 0, "");
                goto done;
            }
            if (!json_mistake_next(m))
                goto done;
            if (!json_mistake_is(m, ':')) {
                json_mistake_say(m, "Expected ':' before value in object property definition", 0, 0, "");
                goto done;
            }
            if (!json_mistake_next(m))
                goto done;
            break;
        }
    }
done:
    dbuf_free(&open);
}

/// Throws what JavaScriptCore throws for a text that is no JSON, in its words. Programs show them to their users.
static JSValue json_throw_mistake_or(JSContext *ctx, const void *characters, size_t length, bool is_16_bit, const char *trailing)
{
    JsonMistake mistake = { .characters = characters, .length = length, .is_16_bit = is_16_bit, .trailing = trailing };
    json_mistake_find(ctx, &mistake);
    if (JS_HasException(ctx))
        return JS_EXCEPTION;
    size_t quoted = mistake.quoted_end - mistake.quoted_start;
    StringBuffer text;
    if (string_buffer_init2(ctx, &text, 64, is_16_bit))
        return JS_EXCEPTION;
    string_buffer_puts8(&text, "JSON Parse error: ");
    string_buffer_puts8(&text, mistake.words);
    for (size_t i = 0; i < quoted; i++)
        string_buffer_putc16(&text, json_mistake_at(&mistake, mistake.quoted_start + i));
    string_buffer_puts8(&text, mistake.after);
    JSValue message = string_buffer_end(&text);
    if (JS_IsException(message))
        return message;
    JSValue error = JS_MakeError2(ctx, JS_SYNTAX_ERROR, true, "");
    if (JS_IsException(error)) {
        JS_FreeValue(ctx, message);
        return error;
    }
    if (JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

static JSValue json_throw_mistake(JSContext *ctx, const void *characters, size_t length, bool is_16_bit)
{
    return json_throw_mistake_or(ctx, characters, length, is_16_bit, NULL);
}

/// `JSON.parse(text)` for a string of the engine.
static JSValue json_parse_text(JSContext *ctx, JSValueConst text)
{
    JSString *string = JS_VALUE_GET_STRING(text);
    JSValue result;
    switch (json_read(ctx, strv(string), js_text_length(string), js_text_is_wide(string), &result)) {
    case JSON_OK:
        return result;
    case JSON_THROWN:
        return JS_EXCEPTION;
    default:
        return json_throw_mistake(ctx, strv(string), js_text_length(string), js_text_is_wide(string));
    }
}

JSValue json_parse(JSContext *ctx, JSValueConst value)
{
    JSValue text = JS_ToString(ctx, value);
    if (JS_IsException(text))
        return text;
    JSValue result = json_parse_text(ctx, text);
    JS_FreeValue(ctx, text);
    return result;
}

/// `JSON.parse` of characters outside the engine: 8 bits are Latin-1, 16 bits UTF-16.
JSValue json_parse_characters(JSContext *ctx, const void *characters, size_t length, bool is_16_bit)
{
    JSValue result;
    if (length <= JS_STRING_LEN_MAX) {
        JsonStatus status = json_read(ctx, characters, length, is_16_bit, &result);
        if (status != JSON_SYNTAX)
            return status == JSON_OK ? result : JS_EXCEPTION;
        return json_throw_mistake(ctx, characters, length, is_16_bit);
    }
    JSValue text = is_16_bit ? lk_new_utf16(ctx, characters, length) : lk_new_latin1(ctx, characters, length);
    if (JS_IsException(text))
        return text;
    result = js_json_parse(ctx, JS_UNDEFINED, 1, vc(&text));
    JS_FreeValue(ctx, text);
    return result;
}

/// `JSON.parse` of a slice of Rust. UTF-8 that is all ASCII is read where it is.
JSValue json_parse_slice(JSContext *ctx, EncodedSlice slice)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const uint8_t *characters = (const uint8_t *)(bits & LK_SLICE_POINTER);
    if (bits & LK_SLICE_UTF16)
        return json_parse_characters(ctx, characters, slice.len, true);
    if (bits & LK_SLICE_UTF8) {
        size_t i = 0;
        while (slice.len - i >= 8 && !(json_load64(characters + i) & JSON_BYTES(0x80)))
            i += 8;
        while (i < slice.len && characters[i] < 0x80)
            i++;
        if (i < slice.len) {
            JSValue text = lk_new_utf8(ctx, (const char *)characters, slice.len);
            if (JS_IsException(text))
                return text;
            JSValue result = json_parse_text(ctx, text);
            JS_FreeValue(ctx, text);
            return result;
        }
    }
    return json_parse_characters(ctx, characters, slice.len, false);
}

/// What `Bun.JSONL` read of a text: whether it came to its end or to a mistake, where its last value ends, and where what
/// it did not read starts.
typedef struct JsonLines {
    size_t read;
    size_t next;
    bool done;
    bool failed;
} JsonLines;

/// Whether a text that is no value ends where more of it could still make one of it, as JavaScriptCore tells it: it stops
/// at its end, or at its last token. -1 with an exception.
static int json_is_cut_off(JSContext *ctx, const void *characters, size_t length, bool is_16_bit)
{
    JsonMistake mistake = { .characters = characters, .length = length, .is_16_bit = is_16_bit };
    json_mistake_find(ctx, &mistake);
    if (JS_HasException(ctx))
        return -1;
    if (mistake.token == JSON_TOKEN_ERROR)
        return mistake.cut_off;
    return mistake.token == JSON_TOKEN_END || mistake.token_end == length;
}

static bool json_has_newline(const uint8_t *p, const uint8_t *end, bool wide)
{
    while (p < end && json_unit(p, wide) != '\n')
        p += 1 + wide;
    return p < end;
}

/// Reads values, each on a line of its own, onto the stack of the parser, behind those that are on it. False with an
/// exception.
static bool json_read_lines(JsonParser *s, const uint8_t *text, size_t length, bool wide, JsonLines *lines)
{
    const size_t unit = 1 + wide;
    const uint8_t *end = text + length * unit, *read = text;
    const size_t first = s->value_count;
    size_t count = first;
    *lines = (JsonLines){ 0 };
    for (;;) {
        const uint8_t *next = json_skip_space(read, end, wide);
        lines->next = (next - text) / unit;
        if (next == end) {
            lines->done = true;
            break;
        }
        if (count > first && !json_has_newline(read, next, wide)) {
            lines->failed = true;
            break;
        }
        size_t left = (end - next) / unit;
        s->rest = NULL;
        JsonStatus status = wide ? json_document16(s, next, left) : json_document8(s, next, left);
        if (status == JSON_THROWN)
            return false;
        if (status == JSON_SYNTAX && !s->rest) {
            int cut_off = json_is_cut_off(s->ctx, next, left, wide);
            if (cut_off < 0)
                return false;
            lines->failed = !cut_off;
            break;
        }
        count++;
        for (read = s->rest; json_skip_space(read - unit, read, wide) == read;)
            read -= unit;
    }
    json_parser_unwind(s, count);
    lines->read = (read - text) / unit;
    return true;
}

/// Makes the parser for the lines of one input. Nothing is garbage while they are read, so the collector waits until the
/// end. Returns what `json_lines_end` needs to let it go on.
static size_t json_lines_begin(JsonParser *s, JSContext *ctx)
{
    json_parser_init(s, ctx);
    size_t threshold = ctx->rt->malloc_gc_threshold;
    ctx->rt->malloc_gc_threshold = SIZE_MAX;
    return threshold;
}

/// The values that were read, as an array, or the exception if reading them failed.
static JSValue json_lines_end(JsonParser *s, size_t threshold, bool ok)
{
    JSValue values = ok ? json_array_from(s, 0) : JS_EXCEPTION;
    s->rt->malloc_gc_threshold = threshold;
    json_parser_free(s);
    return values;
}

/// The ASCII bytes at the start of `bytes`.
static size_t json_ascii_prefix(const uint8_t *bytes, size_t length)
{
    size_t i = 0;
    while (length - i >= 8 && !(json_load64(bytes + i) & JSON_BYTES(0x80)))
        i += 8;
    while (i < length && bytes[i] < 0x80)
        i++;
    return i;
}

/// The bytes of UTF-8 that `count` units were decoded from, counting three for U+FFFD. The first `ascii` units are one
/// byte each.
static size_t json_utf8_length(const uint16_t *units, size_t count, size_t ascii)
{
    size_t length = count < ascii ? count : ascii;
    for (size_t i = length; i < count; i++)
        length += units[i] < 0x80 ? 1 : units[i] < 0x800 || is_surrogate(units[i]) ? 2 : 3;
    return length;
}

/// Where the unit `at` of a decoded batch lies in its bytes. Between it and the newline before it, or the start of the
/// batch if there is none, is only ASCII whitespace. A newline is the same byte and unit, also next to wrong bytes.
static size_t json_lines_place(const uint8_t *bytes, size_t length, const uint16_t *units, size_t at)
{
    size_t line = at;
    while (line && units[line - 1] != '\n')
        line--;
    size_t place = 0;
    for (size_t i = 0; i < line; i++)
        if (units[i] == '\n')
            place = (const uint8_t *)memchr(bytes + place, '\n', length - place) + 1 - bytes;
    return place + (at - line);
}

/// Reads lines of UTF-8 in batches, each of which is copied and decoded for itself and ends behind a newline or with the
/// source. The file or the thread behind the source can change it while it is read. A value that a batch cuts off is read
/// again with the next one, which is several times as long, so the work stays linear. `read` counts bytes of the UTF-8 that
/// the values were read from, which is not the place in the source: U+FFFD for a wrong byte counts three. False with an
/// exception.
static bool json_read_byte_lines(JsonParser *s, const uint8_t *source, size_t size, JsonLines *lines)
{
    size_t offset = 0, left = 0, counted = 0, read = 0;
    bool more;
    do {
        size_t length = size - offset;
        size_t shortest = left * JSON_LINES_GROWTH > JSON_LINES_BATCH ? left * JSON_LINES_GROWTH : JSON_LINES_BATCH;
        if (shortest < length) {
            const uint8_t *newline = memchr(source + offset + shortest, '\n', length - shortest);
            if (newline)
                length = newline + 1 - (source + offset);
        }
        uint8_t *bytes = js_malloc(s->ctx, length + 1);
        if (!bytes)
            return false;
        memcpy(bytes, source + offset, length);
        size_t ascii = json_ascii_prefix(bytes, length);
        uint16_t *units = NULL;
        const uint8_t *text = bytes;
        size_t count = length;
        if (ascii < length) {
            count = ascii + lk_utf8_decode(bytes + ascii, length - ascii, NULL, 0);
            units = js_malloc(s->ctx, count * sizeof(*units));
            if (units) {
                for (size_t i = 0; i < ascii; i++)
                    units[i] = bytes[i];
                lk_utf8_decode(bytes + ascii, length - ascii, units + ascii, count - ascii);
            }
            text = (const uint8_t *)units;
        }
        bool ok = text && json_read_lines(s, text, count, units != NULL, lines);
        more = ok && !lines->failed && length < size - offset;
        if (ok && lines->read)
            read = counted + (units ? json_utf8_length(units, lines->read, ascii) : lines->read);
        if (more) {
            size_t consumed = units ? json_lines_place(bytes, length, units, lines->next) : lines->next;
            counted += units ? json_utf8_length(units, lines->next, ascii) : lines->next;
            offset += consumed;
            left = length - consumed;
        }
        js_free(s->ctx, units);
        js_free(s->ctx, bytes);
        if (!ok)
            return false;
    } while (more);
    lines->read = read;
    return true;
}

/// The argument `index` of `parseChunk` as a place in a text of `length`. Only a number that is not negative counts.
static size_t json_lines_offset(int argc, JSValueConst *argv, int index, size_t length, size_t otherwise)
{
    if (index >= argc || !JS_IsNumber(argv[index]))
        return otherwise;
    double number = JS_VALUE_GET_TAG(argv[index]) == JS_TAG_INT ? JS_VALUE_GET_INT(argv[index]) : JS_VALUE_GET_FLOAT64(argv[index]);
    if (!(number >= 0))
        return otherwise;
    return number < length ? (size_t)number : length;
}

/// The bytes of a typed array, UTF-8.
static JSValue json_lines_of_bytes(JSContext *ctx, JSObject *object, int argc, JSValueConst *argv, bool is_chunk, JsonLines *lines)
{
    JSTypedArray *view = js_fields(object, typed_array);
    JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
    if (buffer->detached)
        return JS_ThrowTypeError(ctx, "ArrayBuffer is detached");
    size_t length = typed_array_is_oob(object) ? 0 : (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
    size_t end = is_chunk ? json_lines_offset(argc, argv, 2, length, length) : length;
    size_t start = is_chunk ? json_lines_offset(argc, argv, 1, length, 0) : 0;
    if (start > end)
        start = end;
    size_t size = end - start;
    const uint8_t *source = size ? buffer->data + view->offset + start : (const uint8_t *)"";
    size_t mark = !start && size >= 3 && !memcmp(source, "\xEF\xBB\xBF", 3) ? 3 : 0;
    JsonParser parser;
    size_t threshold = json_lines_begin(&parser, ctx);
    JSValue values = json_lines_end(&parser, threshold, json_read_byte_lines(&parser, source + mark, size - mark, lines));
    lines->read += start + mark;
    return values;
}

static JSValue json_lines_of_text(JSContext *ctx, JSValueConst value, int argc, JSValueConst *argv, bool is_chunk, JsonLines *lines)
{
    JSValue text = JS_ToString(ctx, value);
    LkStringView view;
    if (JS_IsException(text) || !lk_view(ctx, text, &view)) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    size_t end = is_chunk ? json_lines_offset(argc, argv, 2, view.length, view.length) : view.length;
    size_t start = is_chunk ? json_lines_offset(argc, argv, 1, view.length, 0) : 0;
    if (start > end)
        start = end;
    const uint8_t *characters = (const uint8_t *)view.characters + (start << view.is_16_bit);
    JsonParser parser;
    size_t threshold = json_lines_begin(&parser, ctx);
    JSValue values = json_lines_end(&parser, threshold, json_read_lines(&parser, characters, end - start, view.is_16_bit, lines));
    lines->read += start;
    JS_FreeValue(ctx, text);
    return values;
}

/// The error that `parseChunk` gives back without throwing it.
static JSValue json_lines_error(JSContext *ctx)
{
    JS_ThrowSyntaxError(ctx, "Failed to parse JSONL");
    return JS_GetException(ctx);
}

/// `Bun.JSONL.parse` and `Bun.JSONL.parseChunk`.
static JSValue json_lines_call(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_chunk)
{
    if (JS_IsUndefined(argv[0]) || JS_IsNull(argv[0]))
        return JS_ThrowTypeError(ctx, "%s requires a string argument", is_chunk ? "JSONL.parseChunk" : "JSONL.parse");
    JsonLines lines = { 0 };
    JSValue values = JS_IsObject(argv[0]) && is_typed_array(js_class_of(JS_VALUE_GET_OBJ(argv[0])))
        ? json_lines_of_bytes(ctx, JS_VALUE_GET_OBJ(argv[0]), argc, argv, is_chunk, &lines)
        : json_lines_of_text(ctx, argv[0], argc, argv, is_chunk, &lines);
    if (JS_IsException(values))
        return values;
    if (!is_chunk) {
        if (!lines.failed || js_elements_length(JS_VALUE_GET_OBJ(values)))
            return values;
        JS_FreeValue(ctx, values);
        return JS_ThrowSyntaxError(ctx, "Failed to parse JSONL");
    }
    JSValue error = lines.failed ? json_lines_error(ctx) : JS_NULL;
    JSValue result = JS_NewObject(ctx);
    if (JS_IsException(result)) {
        JS_FreeValue(ctx, values);
        JS_FreeValue(ctx, error);
        return result;
    }
    if (JS_DefinePropertyValueStr(ctx, result, "values", values, JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, result, "read", js_int64(lines.read), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, result, "done", js_bool(lines.done), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValueStr(ctx, result, "error", error, JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

/// The object `Bun.JSONL`.
LkValue lk_jsonl_object(JSContext *ctx)
{
    static const char *const names[] = { "parse", "parseChunk" };
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    for (int i = 0; i < 2; i++) {
        JSValue method = JS_NewCFunctionMagic(ctx, json_lines_call, names[i], 1, JS_CFUNC_generic_magic, i);
        if (JS_IsException(method)
            || JS_DefinePropertyValueStr(ctx, object, names[i], method, JS_PROP_WRITABLE | JS_PROP_ENUMERABLE) < 0) {
            JS_FreeValue(ctx, object);
            return LK_EMPTY;
        }
    }
    JSValue tag = JS_NewString(ctx, "JSONL");
    if (JS_IsException(tag) || JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, tag, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}

typedef struct JsonParent {
    const struct JsonParent *parent;
    JSObject *object;
} JsonParent;

typedef struct JsonWriter {
    JSContext *ctx;
    StringBuffer buffer;
    JSValueConst replacer;
    JSAtom *list;
    size_t list_count;
    bool has_list;
    JSValue gap;
    uint32_t depth;
    uintptr_t stack_start;
    JSShape *plain_shapes[16];
} JsonWriter;

/// The key of a value. It becomes a string only when a function asks for it.
typedef struct JsonKey {
    JSAtom atom;
    int64_t index;
} JsonKey;

static JSValue json_key_text(JSContext *ctx, JsonKey key)
{
    return key.atom == JS_ATOM_NULL ? JS_ToStringFree(ctx, js_int64(key.index)) : JS_AtomToString(ctx, key.atom);
}

static inline bool json_reserve(JsonWriter *w, size_t count)
{
    StringBuffer *b = &w->buffer;
    size_t needed = b->len + count;
    if (likely(needed <= b->size))
        return true;
    return string_buffer_realloc(b, needed > JS_STRING_LEN_MAX ? JS_STRING_LEN_MAX + 1 : needed, 0) == 0;
}

static inline uint8_t *json_end8(JsonWriter *w)
{
    return (uint8_t *)(w->buffer.str + 1) + w->buffer.len;
}

static inline bool json_put(JsonWriter *w, char c)
{
    if (likely(w->buffer.len < w->buffer.size && !w->buffer.is_wide_char)) {
        *json_end8(w) = c;
        w->buffer.len++;
        return true;
    }
    return string_buffer_putc8(&w->buffer, c) == 0;
}

static inline bool json_put_text(JsonWriter *w, const char *text, size_t length)
{
    return string_buffer_write8(&w->buffer, (const uint8_t *)text, length) == 0;
}

static bool json_put_escape(JsonWriter *w, uint32_t c)
{
    static const char json_digits[] = "0123456789abcdef";
    static const char json_letters[] = "btn\0fr";
    if (c == '"' || c == '\\')
        return json_put_text(w, (char[]){ '\\', c }, 2);
    if (c >= '\b' && c <= '\r' && json_letters[c - '\b'])
        return json_put_text(w, (char[]){ '\\', json_letters[c - '\b'] }, 2);
    return json_put_text(w, (char[]){ '\\', 'u', json_digits[c >> 12], json_digits[c >> 8 & 15], json_digits[c >> 4 & 15], json_digits[c & 15] }, 6);
}

/// The usual string: 8 bits into a buffer of 8 bits. Characters are stored first and checked afterwards, there is
/// always room for as many as the string still has.
static bool json_put_quoted8(JsonWriter *w, const uint8_t *p, size_t length)
{
    const uint8_t *end = p + length;
    if (!json_reserve(w, length + 2))
        return false;
    uint8_t *to = json_end8(w);
    *to++ = '"';
    for (;;) {
        while (end - p >= 8) {
            uint64_t word = json_load64(p);
            memcpy(to, &word, 8);
            uint64_t found = json_special_bytes(word);
            size_t plain = found ? ctz64(found) >> 3 : 8;
            p += plain;
            to += plain;
            if (found)
                goto escape;
        }
        size_t left = end - p;
        if (left >= 4) {
            uint32_t first = json_load32(p), last = json_load32(end - 4);
            if (!json_special_bytes(first | (uint64_t)last << 32)) {
                memcpy(to, &first, 4);
                memcpy(to + left - 4, &last, 4);
                to += left;
                break;
            }
        }
        while (p < end && !json_is_special(*p))
            *to++ = *p++;
        if (p == end)
            break;
    escape:
        w->buffer.len = to - (uint8_t *)(w->buffer.str + 1);
        if (!json_put_escape(w, *p++) || !json_reserve(w, end - p + 1))
            return false;
        to = json_end8(w);
    }
    *to++ = '"';
    w->buffer.len = to - (uint8_t *)(w->buffer.str + 1);
    return true;
}

static bool json_put_quoted16(JsonWriter *w, const uint16_t *p, size_t length)
{
    const uint16_t *end = p + length;
    if (!json_put(w, '"'))
        return false;
    while (p < end) {
        const uint16_t *run = p;
        for (;;) {
            p = json_scan16(p, end, true);
            if (end - p < 2 || !is_hi_surrogate(p[0]) || !is_lo_surrogate(p[1]))
                break;
            p += 2;
        }
        if (p > run && string_buffer_write16(&w->buffer, run, p - run))
            return false;
        if (p < end && !json_put_escape(w, *p++))
            return false;
    }
    return json_put(w, '"');
}

static bool json_put_quoted(JsonWriter *w, JSString *string)
{
    if (js_text_is_wide(string))
        return json_put_quoted16(w, str16(string), js_text_length(string));
    const uint8_t *p = str8(string), *end = p + js_text_length(string);
    if (!w->buffer.is_wide_char)
        return json_put_quoted8(w, p, js_text_length(string));
    if (!json_put(w, '"'))
        return false;
    while (p < end) {
        const uint8_t *run = p;
        p = json_scan8(p, end);
        if (p > run && string_buffer_write8(&w->buffer, run, p - run))
            return false;
        if (p < end && !json_put_escape(w, *p++))
            return false;
    }
    return json_put(w, '"');
}

static bool json_put_key(JsonWriter *w, JSAtom atom)
{
    if (__JS_AtomIsTaggedInt(atom)) {
        char text[16];
        text[0] = '"';
        size_t length = 1 + u32toa(text + 1, __JS_AtomToUInt32(atom));
        text[length++] = '"';
        return json_put_text(w, text, length);
    }
    return json_put_quoted(w, w->ctx->rt->atom_array[atom]);
}

/// Writes a number with up to six decimals, such as a price or a coordinate. At most 15 digits are tried: no two of
/// those are the same double, so the first that gives `d` back is the shortest text for it. Returns 0 for others.
static size_t json_short_decimal(char *text, double d)
{
    double size = fabs(d);
    if (size >= 1e9 || size == 0)
        return 0;
    for (int places = 1; places <= 6; places++) {
        uint64_t digits = (uint64_t)(size * json_powers_of_ten[places] + 0.5);
        if ((double)digits / json_powers_of_ten[places] != size)
            continue;
        uint64_t scale = json_integer_powers_of_ten[places];
        size_t length = 0;
        if (d < 0)
            text[length++] = '-';
        length += u32toa(text + length, digits / scale);
        text[length] = '.';
        uint32_t fraction = digits % scale;
        for (int i = places; i > 0; i--, fraction /= 10)
            text[length + i] = '0' + fraction % 10;
        return length + 1 + places;
    }
    return 0;
}

static bool json_put_number(JsonWriter *w, double d)
{
    char text[JSON_NUMBER_TEXT];
    JSDTOATempMem memory;
    if (!isfinite(d))
        return json_put_text(w, "null", 4);
    if (double_is_int32(d))
        return json_put_text(w, text, i32toa(text, (int32_t)d));
    if (fabs(d) < 1e15 && d == (double)(int64_t)d && d != 0)
        return json_put_text(w, text, i64toa(text, (int64_t)d));
    size_t length = json_short_decimal(text, d);
    if (length)
        return json_put_text(w, text, length);
    return json_put_text(w, text, js_dtoa(text, d, 10, 0, JS_DTOA_FORMAT_FREE, &memory));
}

static bool json_put_line(JsonWriter *w)
{
    JSString *gap = JS_VALUE_GET_STRING(w->gap);
    if (js_text_length(gap) == 0)
        return true;
    if (!json_put(w, '\n'))
        return false;
    for (uint32_t i = 0; i < w->depth; i++)
        if (string_buffer_concat(&w->buffer, gap, 0, js_text_length(gap)))
            return false;
    return true;
}

/// Whether reading `toJSON` finds nothing and runs nothing.
static inline bool json_has_no_method(JSRuntime *rt, JSObject *p)
{
    JsonTemplate *t = json_template_of(rt, p->shape);
    if (t && t->proto_shape && !js_is_exotic(p) && !js_is_exotic(p->shape->proto) && p->shape->proto->shape == t->proto_shape)
        return true;
    for (; p; p = p->shape->proto) {
        if ((js_is_exotic(p) && js_class_of(p) != JS_CLASS_ARRAY) || find_own_property1(p, JS_ATOM_toJSON))
            return false;
    }
    return true;
}

/// What is written for a value: the result of its `toJSON` and of the replacer. Takes over `v`. The result is
/// `undefined` for everything that JSON leaves out.
static JSValue json_replace(JsonWriter *w, JSValueConst holder, JSValue v, JsonKey key)
{
    JSContext *ctx = w->ctx;
    JSValue text = JS_UNDEFINED;
    if ((JS_IsObject(v) && !json_has_no_method(ctx->rt, JS_VALUE_GET_OBJ(v))) || JS_IsBigInt(v)) {
        JSValue method = JS_GetProperty(ctx, v, JS_ATOM_toJSON);
        if (JS_IsException(method))
            goto fail;
        if (JS_IsFunction(ctx, method)) {
            text = json_key_text(ctx, key);
            if (JS_IsException(text)) {
                JS_FreeValue(ctx, method);
                goto fail;
            }
            JSValue result = JS_CallFree(ctx, method, v, 1, vc(&text));
            JS_FreeValue(ctx, v);
            v = result;
            if (JS_IsException(v))
                goto fail;
        } else {
            JS_FreeValue(ctx, method);
        }
    }
    if (!JS_IsUndefined(w->replacer)) {
        if (JS_IsUndefined(text))
            text = json_key_text(ctx, key);
        if (JS_IsException(text))
            goto fail;
        JSValueConst arguments[] = { text, v };
        JSValue result = JS_Call(ctx, w->replacer, holder, 2, arguments);
        JS_FreeValue(ctx, v);
        v = result;
        if (JS_IsException(v))
            goto fail;
    }
    JS_FreeValue(ctx, text);
    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_OBJECT:
        if (!JS_IsFunction(ctx, v))
            return v;
        break;
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
    case JS_TAG_INT:
    case JS_TAG_FLOAT64:
    case JS_TAG_BOOL:
    case JS_TAG_NULL:
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        return v;
    default:
        break;
    }
    JS_FreeValue(ctx, v);
    return JS_UNDEFINED;
fail:
    JS_FreeValue(ctx, text);
    JS_FreeValue(ctx, v);
    return JS_EXCEPTION;
}

static bool json_put_object(JsonWriter *w, JSValueConst v, const JsonParent *parent);

static bool json_put_primitive(JsonWriter *w, JSValueConst v)
{
    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_STRING:
        return json_put_quoted(w, JS_VALUE_GET_STRING(v));
    case JS_TAG_STRING_ROPE: {
        JSValue flat = js_linearize_string_rope(w->ctx, v);
        if (JS_IsException(flat))
            return false;
        bool written = json_put_quoted(w, JS_VALUE_GET_STRING(flat));
        JS_FreeValue(w->ctx, flat);
        return written;
    }
    case JS_TAG_INT: {
        char text[16];
        return json_put_text(w, text, i32toa(text, JS_VALUE_GET_INT(v)));
    }
    case JS_TAG_FLOAT64:
        return json_put_number(w, JS_VALUE_GET_FLOAT64(v));
    case JS_TAG_BOOL:
        return JS_VALUE_GET_BOOL(v) ? json_put_text(w, "true", 4) : json_put_text(w, "false", 5);
    case JS_TAG_NULL:
        return json_put_text(w, "null", 4);
    case JS_TAG_SHORT_BIG_INT:
    case JS_TAG_BIG_INT:
        JS_ThrowTypeError(w->ctx, "JSON.stringify cannot serialize BigInt.");
        return false;
    default:
        return true;
    }
}

/// Writes a value that `json_replace` returned.
static bool json_put_value(JsonWriter *w, JSValueConst v, const JsonParent *parent)
{
    return JS_IsObject(v) ? json_put_object(w, v, parent) : json_put_primitive(w, v);
}

/// Whether the value is written as it is, with no function to ask first.
static inline bool json_is_simple(JsonWriter *w, JSValueConst v)
{
    if (!JS_IsUndefined(w->replacer))
        return false;
    switch (JS_VALUE_GET_NORM_TAG(v)) {
    case JS_TAG_STRING:
    case JS_TAG_STRING_ROPE:
    case JS_TAG_INT:
    case JS_TAG_FLOAT64:
    case JS_TAG_BOOL:
    case JS_TAG_NULL:
        return true;
    default:
        return false;
    }
}

static bool json_put_array(JsonWriter *w, JSValueConst v, const JsonParent *self)
{
    JSContext *ctx = w->ctx;
    JSObject *p = JS_VALUE_GET_OBJ(v);
    int64_t length;
    if (js_get_length64(ctx, &length, v) || !json_put(w, '['))
        return false;
    w->depth++;
    for (int64_t i = 0; i < length; i++) {
        if (js_poll_round(ctx, i) || (i > 0 && !json_put(w, ',')) || !json_put_line(w))
            return false;
        bool in_place = js_class_of(p) == JS_CLASS_ARRAY && js_has_fast_elements(p) && i < js_elements_length(p);
        if (in_place && json_is_simple(w, js_elements_as_values(p)[i])) {
            if (!json_put_primitive(w, js_elements_as_values(p)[i]))
                return false;
            continue;
        }
        JSValue item = in_place ? js_dup(js_elements_as_values(p)[i]) : JS_GetPropertyInt64(ctx, v, i);
        if (JS_IsException(item))
            return false;
        item = json_replace(w, v, item, (JsonKey){ .index = i });
        if (JS_IsException(item))
            return false;
        bool written = JS_IsUndefined(item) ? json_put_text(w, "null", 4) : json_put_value(w, item, self);
        JS_FreeValue(ctx, item);
        if (!written)
            return false;
    }
    w->depth--;
    return (length == 0 || json_put_line(w)) && json_put(w, ']');
}

static bool json_put_member_start(JsonWriter *w, JSAtom atom, bool *has_content)
{
    if ((*has_content && !json_put(w, ',')) || !json_put_line(w) || !json_put_key(w, atom) || !json_put(w, ':'))
        return false;
    *has_content = true;
    return js_text_length(JS_VALUE_GET_STRING(w->gap)) == 0 || json_put(w, ' ');
}

/// Writes one property. Takes over `member`.
static bool json_put_member(JsonWriter *w, JSValueConst holder, JSValue member, JSAtom atom, const JsonParent *self, bool *has_content)
{
    if (JS_IsException(member))
        return false;
    member = json_replace(w, holder, member, (JsonKey){ .atom = atom });
    if (JS_IsException(member))
        return false;
    bool written = JS_IsUndefined(member) || (json_put_member_start(w, atom, has_content) && json_put_value(w, member, self));
    JS_FreeValue(w->ctx, member);
    return written;
}

/// Whether the keys to write are the properties of the layout in their order. Then the layout is the list of keys:
/// it cannot change while somebody holds it.
static bool json_is_plain_shape(JsonWriter *w, JSShape *shape)
{
    if (!shape->is_hashed)
        return false;
    if (json_template_of(w->ctx->rt, shape))
        return true;
    JSShape **slot = &w->plain_shapes[((uintptr_t)shape >> 5) % countof(w->plain_shapes)];
    if (*slot == shape)
        return true;
    JSShapeProperty *properties = get_shape_prop(shape);
    for (int i = 0; i < shape->prop_count; i++) {
        JSAtom atom = properties[i].atom;
        if (atom == JS_ATOM_NULL)
            continue;
        if (__JS_AtomIsTaggedInt(atom) || (properties[i].flags & JS_PROP_TMASK) == JS_PROP_VARREF)
            return false;
        JSString *key = w->ctx->rt->atom_array[atom];
        if (js_text_kind(key) == JS_ATOM_TYPE_STRING && js_text_length(key) && is_digit(string_get(key, 0)))
            return false;
    }
    js_free_shape_null(w->ctx->rt, *slot);
    *slot = js_dup_shape(shape);
    return true;
}

/// Writes properties with the names of a template. Returns the first one that is left, because a script gave the object
/// another layout or the text became 16 bits wide, or -1 with an exception.
static int json_put_known(JsonWriter *w, JSValueConst v, JsonTemplate *t, const JsonParent *self, bool *has_content)
{
    JSObject *p = JS_VALUE_GET_OBJ(v);
    int i = 0;
    for (; i < t->count && p->shape == t->shape && !w->buffer.is_wide_char; i++) {
        JSValue member = p->prop[i].u.value;
        bool simple = json_is_simple(w, member);
        if (!simple) {
            if (JS_IsUndefined(member))
                continue;
            member = json_replace(w, v, js_dup(member), (JsonKey){ .atom = get_shape_prop(t->shape)[i].atom });
            if (JS_IsException(member))
                return -1;
            if (JS_IsUndefined(member))
                continue;
        }
        size_t skipped = !*has_content, length = t->names[i].length - skipped;
        bool written = json_reserve(w, length + 32);
        if (written) {
            const uint8_t *from = (const uint8_t *)t + t->names[i].at + skipped;
            uint8_t *to = json_end8(w);
            memcpy(to, from, 16);
            if (unlikely(length > 16))
                memcpy(to + 16, from + 16, length - 16);
            w->buffer.len += length;
            *has_content = true;
            if (JS_VALUE_GET_TAG(member) == JS_TAG_INT)
                w->buffer.len += i32toa((char *)to + length, JS_VALUE_GET_INT(member));
            else
                written = json_put_value(w, member, self);
        }
        if (!simple)
            JS_FreeValue(w->ctx, member);
        if (!written)
            return -1;
    }
    return i;
}

static bool json_put_shape(JsonWriter *w, JSValueConst v, const JsonParent *self, bool *has_content)
{
    JSContext *ctx = w->ctx;
    JSObject *p = JS_VALUE_GET_OBJ(v);
    JSShape *shape = js_dup_shape(p->shape);
    int i = 0;
    if (JS_IsUndefined(w->replacer) && js_text_length(JS_VALUE_GET_STRING(w->gap)) == 0) {
        JsonTemplate *t = json_template_of(ctx->rt, shape);
        if (!t)
            t = json_template_make(ctx->rt, p);
        if (t) {
            t->ref_count++;
            i = json_put_known(w, v, t, self, has_content);
            json_template_free(ctx->rt, t);
        }
    }
    bool written = i >= 0;
    for (; written && i < shape->prop_count; i++) {
        if (js_poll_round(ctx, i)) {
            written = false;
            break;
        }
        JSShapeProperty property = get_shape_prop(shape)[i];
        if (property.atom == JS_ATOM_NULL || !(property.flags & JS_PROP_ENUMERABLE))
            continue;
        if (ctx->rt->atom_array[property.atom]->atom_type != JS_ATOM_TYPE_STRING)
            continue;
        if (p->shape == shape && !(property.flags & JS_PROP_TMASK)) {
            JSValueConst member = p->prop[i].u.value;
            if (json_is_simple(w, member))
                written = json_put_member_start(w, property.atom, has_content) && json_put_primitive(w, member);
            else
                written = json_put_member(w, v, js_dup(member), property.atom, self, has_content);
        } else {
            written = json_put_member(w, v, JS_GetProperty(ctx, v, property.atom), property.atom, self, has_content);
        }
    }
    js_free_shape(ctx->rt, shape);
    return written;
}

static bool json_put_listed(JsonWriter *w, JSValueConst v, const JSAtom *atoms, size_t count, const JsonParent *self, bool *has_content)
{
    for (size_t i = 0; i < count; i++)
        if (js_poll_round(w->ctx, i) || !json_put_member(w, v, JS_GetProperty(w->ctx, v, atoms[i]), atoms[i], self, has_content))
            return false;
    return true;
}

/// Lists the keys as `Object.keys` does, before the first value is read.
static bool json_put_own_keys(JsonWriter *w, JSValueConst v, const JsonParent *self, bool *has_content)
{
    JSContext *ctx = w->ctx;
    JSObject *p = JS_VALUE_GET_OBJ(v);
    JSPropertyEnum *own;
    uint32_t count;
    if (JS_GetOwnPropertyNamesInternal(ctx, &own, &count, p, JS_GPN_STRING_MASK))
        return false;
    bool written = false;
    size_t kept = 0;
    JSAtom *atoms = js_malloc(ctx, sizeof(JSAtom) * max_int(count, 1));
    if (!atoms)
        goto done;
    for (uint32_t i = 0; i < count; i++) {
        int flags;
        if (js_poll_round(ctx, i))
            goto done;
        int found = JS_GetOwnPropertyFlagsInternal(ctx, &flags, p, own[i].atom);
        if (found < 0)
            goto done;
        if (found && (flags & JS_PROP_ENUMERABLE))
            atoms[kept++] = own[i].atom;
    }
    written = json_put_listed(w, v, atoms, kept, self, has_content);
done:
    js_free(ctx, atoms);
    js_free_prop_enum(ctx, own, count);
    return written;
}

/// Writes what a wrapper object holds. Takes over `v`.
static bool json_put_unwrapped(JsonWriter *w, JSValue v)
{
    if (JS_IsException(v))
        return false;
    bool written = json_put_primitive(w, v);
    JS_FreeValue(w->ctx, v);
    return written;
}

/// Each object and each list counts as one step. Few that hold each other many times can make a long text, and no loop here would ever ask.
static bool json_put_object(JsonWriter *w, JSValueConst v, const JsonParent *parent)
{
    JSContext *ctx = w->ctx;
    JSObject *p = JS_VALUE_GET_OBJ(v);
    if (js_poll_interrupts(ctx))
        return false;
    if (lk_quadratic_work_is_too_deep(ctx->rt, &w->stack_start)) {
        JS_ThrowStackOverflow(ctx);
        return false;
    }
    switch (js_class_of(p)) {
    case JS_CLASS_STRING:
        return json_put_unwrapped(w, JS_ToString(ctx, v));
    case JS_CLASS_NUMBER:
        return json_put_unwrapped(w, JS_ToNumber(ctx, v));
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_BIG_INT:
        return json_put_unwrapped(w, js_dup(WriteBarrier_get(&js_fields(p, object_data))));
    case JS_CLASS_RAWJSON: {
        JSValue text = JS_GetProperty(ctx, v, JS_ATOM_rawJSON);
        return !JS_IsException(text) && string_buffer_concat_value_free(&w->buffer, text) == 0;
    }
    }
    for (const JsonParent *up = parent; up; up = up->parent) {
        if (up->object == p) {
            JS_ThrowTypeError(ctx, "JSON.stringify cannot serialize cyclic structures.");
            return false;
        }
    }
    JsonParent self = { .parent = parent, .object = p };
    int is_array = js_is_array(ctx, v);
    if (is_array < 0)
        return false;
    if (is_array)
        return json_put_array(w, v, &self);
    bool has_content = false;
    if (!json_put(w, '{'))
        return false;
    w->depth++;
    bool written = w->has_list                                            ? json_put_listed(w, v, w->list, w->list_count, &self, &has_content)
                   : !js_is_exotic(p) && json_is_plain_shape(w, p->shape) ? json_put_shape(w, v, &self, &has_content)
                                                                          : json_put_own_keys(w, v, &self, &has_content);
    w->depth--;
    return written && (!has_content || json_put_line(w)) && json_put(w, '}');
}

/// Reads the list of keys that is given in place of a replacer.
static bool json_read_list(JsonWriter *w, JSValueConst replacer)
{
    JSContext *ctx = w->ctx;
    int64_t length;
    int capacity = 0;
    w->has_list = true;
    if (js_get_length64(ctx, &length, replacer))
        return false;
    for (int64_t i = 0; i < length; i++) {
        JSValue item = JS_GetPropertyInt64(ctx, replacer, i);
        if (JS_IsException(item))
            return false;
        JSClassID class_id = JS_IsObject(item) ? js_class_of(JS_VALUE_GET_OBJ(item)) : 0;
        if (!JS_IsString(item) && !JS_IsNumber(item) && class_id != JS_CLASS_STRING && class_id != JS_CLASS_NUMBER) {
            JS_FreeValue(ctx, item);
            continue;
        }
        item = JS_ToStringFree(ctx, item);
        if (JS_IsException(item))
            return false;
        JSAtom atom = JS_ValueToAtom(ctx, item);
        JS_FreeValue(ctx, item);
        if (atom == JS_ATOM_NULL)
            return false;
        size_t known = 0;
        while (known < w->list_count && w->list[known] != atom)
            known++;
        if (known < w->list_count) {
            JS_FreeAtom(ctx, atom);
            continue;
        }
        if (js_resize_array(ctx, (void **)&w->list, sizeof(JSAtom), &capacity, w->list_count + 1)) {
            JS_FreeAtom(ctx, atom);
            return false;
        }
        w->list[w->list_count++] = atom;
    }
    return true;
}

static JSValue json_read_gap(JSContext *ctx, JSValueConst space)
{
    JSValue v = js_dup(space);
    if (JS_IsObject(v)) {
        JSClassID class_id = js_class_of(JS_VALUE_GET_OBJ(v));
        if (class_id == JS_CLASS_NUMBER)
            v = JS_ToNumberFree(ctx, v);
        else if (class_id == JS_CLASS_STRING)
            v = JS_ToStringFree(ctx, v);
        if (JS_IsException(v))
            return v;
    }
    if (JS_IsNumber(v)) {
        int count;
        if (JS_ToInt32Clamp(ctx, &count, v, 0, 10, 0))
            return JS_EXCEPTION;
        return JS_NewStringLen(ctx, "          ", count);
    }
    if (JS_IsString(v)) {
        v = JS_ToStringFree(ctx, v);
        if (JS_IsException(v))
            return v;
        JSString *text = JS_VALUE_GET_STRING(v);
        JSValue gap = js_sub_string(ctx, text, 0, min_int(js_text_length(text), 10));
        JS_FreeValue(ctx, v);
        return gap;
    }
    JS_FreeValue(ctx, v);
    return js_empty_string(ctx->rt);
}

/// `JSON.stringify(value, replacer, space)`. The caller owns the result: a string, or `undefined`.
JSValue json_stringify(JSContext *ctx, JSValueConst value, JSValueConst replacer, JSValueConst space)
{
    JsonWriter writer = { .ctx = ctx, .replacer = JS_UNDEFINED, .gap = JS_UNDEFINED };
    JsonWriter *w = &writer;
    JSValue result = JS_EXCEPTION, holder = JS_UNDEFINED, root = JS_UNDEFINED;
    if (string_buffer_init(ctx, &w->buffer, 200))
        return JS_EXCEPTION;
    if (JS_IsFunction(ctx, replacer)) {
        w->replacer = replacer;
        holder = JS_NewObject(ctx);
        if (JS_IsException(holder) || JS_DefinePropertyValue(ctx, holder, JS_ATOM_empty_string, js_dup(value), JS_PROP_C_W_E) < 0)
            goto done;
    } else {
        int is_array = js_is_array(ctx, replacer);
        if (is_array < 0 || (is_array && !json_read_list(w, replacer)))
            goto done;
    }
    w->gap = json_read_gap(ctx, space);
    if (JS_IsException(w->gap))
        goto done;
    root = json_replace(w, holder, js_dup(value), (JsonKey){ .atom = JS_ATOM_empty_string });
    if (JS_IsUndefined(root))
        result = JS_UNDEFINED;
    else if (!JS_IsException(root) && json_put_value(w, root, NULL))
        result = string_buffer_end(&w->buffer);
done:
    string_buffer_free(&w->buffer);
    JS_FreeValue(ctx, root);
    JS_FreeValue(ctx, holder);
    JS_FreeValue(ctx, w->gap);
    for (size_t i = 0; i < w->list_count; i++)
        JS_FreeAtom(ctx, w->list[i]);
    js_free(ctx, w->list);
    for (size_t i = 0; i < countof(w->plain_shapes); i++)
        js_free_shape_null(ctx->rt, w->plain_shapes[i]);
    return result;
}

/// With a reviver the engine does the work: it keeps the source text of every value for the third argument. If it throws
/// and the text has a mistake, the reviver has not run.
static JSValue json_parse_function(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (argc < 2 || !JS_IsFunction(ctx, argv[1]))
        return json_parse(ctx, argv[0]);
    JSValue text = JS_ToString(ctx, argv[0]);
    if (JS_IsException(text))
        return text;
    JSValueConst arguments[] = { text, argv[1] };
    JSValue result = js_json_parse(ctx, this_value, countof(arguments), arguments);
    LkStringView view;
    if (JS_IsException(result) && lk_view(ctx, text, &view)) {
        JSValue thrown = JS_GetException(ctx);
        JSValue read = JS_UNDEFINED;
        JsonStatus status = json_read(ctx, view.characters, view.length, view.is_16_bit, &read);
        if (status == JSON_OK)
            JS_FreeValue(ctx, read);
        if (status == JSON_SYNTAX) {
            JS_FreeValue(ctx, thrown);
            json_throw_mistake(ctx, view.characters, view.length, view.is_16_bit);
        } else {
            JS_Throw(ctx, thrown);
        }
    }
    JS_FreeValue(ctx, text);
    return result;
}

static bool json_is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/// Throws what the stock Bun says about a text that `JSON.rawJSON` refuses, in place of the engine's one sentence.
static void json_refuse_raw(JSContext *ctx, JSValueConst text)
{
    JSString *string = JS_VALUE_GET_STRING(text);
    JSValue thrown = JS_GetException(ctx);
    int first = js_text_length(string) ? string_get(string, 0) : 0;
    int last = js_text_length(string) ? string_get(string, js_text_length(string) - 1) : 0;
    if (!js_text_length(string)) {
        JS_ThrowSyntaxError(ctx, "JSON.rawJSON cannot accept empty string");
    } else if (json_is_space(first)) {
        JS_ThrowSyntaxError(ctx, "JSON.rawJSON cannot accept string starting with '%c'", first);
    } else if (json_is_space(last)) {
        JS_ThrowSyntaxError(ctx, "JSON.rawJSON cannot accept string ending with '%c'", last);
    } else if (first == '{' || first == '[') {
        JS_ThrowSyntaxError(ctx, "JSON Parse error: Could not parse value expression");
    } else {
        JSValue read = JS_UNDEFINED;
        JsonStatus status = json_read(ctx, strv(string), js_text_length(string), js_text_is_wide(string), &read);
        if (status == JSON_OK)
            JS_FreeValue(ctx, read);
        if (status != JSON_SYNTAX) {
            JS_Throw(ctx, thrown);
            return;
        }
        json_throw_mistake_or(ctx, strv(string), js_text_length(string), js_text_is_wide(string), "Unexpected content at end of JSON literal");
    }
    JS_FreeValue(ctx, thrown);
}

static JSValue json_raw_function(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue text = JS_ToString(ctx, argv[0]);
    if (JS_IsException(text))
        return text;
    JSValueConst arguments[] = { text };
    JSValue result = js_json_rawJSON(ctx, this_value, countof(arguments), arguments);
    if (JS_IsException(result))
        json_refuse_raw(ctx, text);
    JS_FreeValue(ctx, text);
    return result;
}

static JSValue json_stringify_function(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return json_stringify(ctx, argv[0], argv[1], argv[2]);
}

static const JSCFunctionListEntry json_functions[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_isRawJSON], 1, js_json_isRawJSON),
    JS_CFUNC_DEF(&builtin[JS_ATOM_parse], 2, json_parse_function),
    JS_CFUNC_DEF(&builtin[JS_ATOM_rawJSON], 1, json_raw_function),
    JS_CFUNC_DEF(&builtin[JS_ATOM_stringify], 3, json_stringify_function),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "JSON", JS_PROP_CONFIGURABLE),
};

static const JSCFunctionListEntry json_object[] = {
    JS_OBJECT_DEF(&builtin[JS_ATOM_JSON], json_functions, countof(json_functions), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE),
};

/// Puts these functions behind `JSON` of a new realm. The object is still made at its first use. Returns false when
/// a script has used `JSON` before.
bool json_install(JSContext *ctx)
{
    JSProperty *slot;
    JSShapeProperty *property = find_own_property(&slot, JS_VALUE_GET_OBJ(ctx->global_obj), JS_ATOM_JSON);
    if (!property || (property->flags & JS_PROP_TMASK) != JS_PROP_AUTOINIT || slot->u.init.opaque != js_json_obj)
        return false;
    slot->u.init.opaque = (void *)json_object;
    return true;
}
