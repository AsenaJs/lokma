#if __has_feature(address_sanitizer)
#define string_free_global free
#else
void mi_free(void *pointer);
#define string_free_global mi_free
#endif

#include "ErrorCode.generated.h"

LkValue Bun__createErrorWithCode(JSContext *ctx, uint16_t code, const BunString *message);
JSValue json_parse(JSContext *ctx, JSValueConst value);

#define STRING_NEVER_ATOM (1u << 6)
#define STRING_SHARE_MINIMUM 256

static const LkStringImpl string_empty_impl = {
    .ref_count = LK_IMPL_STATIC,
    .length = 0,
    .characters = "",
    .hash_and_flags = (0x1c9dc5u << LK_IMPL_HASH_SHIFT) | LK_IMPL_8_BIT | LK_IMPL_ATOM,
};

static LkStringImpl *string_empty(void)
{
    return (LkStringImpl *)&string_empty_impl;
}

static uint32_t string_flags(const LkStringImpl *impl)
{
    return atomic_load_explicit(&((LkStringImpl *)impl)->hash_and_flags, memory_order_relaxed);
}

static bool string_is_static(const LkStringImpl *impl)
{
    return atomic_load_explicit(&((LkStringImpl *)impl)->ref_count, memory_order_relaxed) & LK_IMPL_STATIC;
}

static uint32_t string_ownership(const LkStringImpl *impl)
{
    return string_flags(impl) & LK_IMPL_OWNERSHIP;
}

static LkStringView string_view_of_impl(const LkStringImpl *impl)
{
    return (LkStringView){ .characters = impl->characters, .length = impl->length, .is_16_bit = !(string_flags(impl) & LK_IMPL_8_BIT) };
}

static LkStringView string_view_of_engine(JSString *string)
{
    return (LkStringView){ .characters = strv(string), .length = js_text_length(string), .is_16_bit = js_text_is_wide(string) };
}

static LkStringView string_view_of_latin1(const void *characters, size_t length)
{
    return (LkStringView){ .characters = characters, .length = length, .is_16_bit = false };
}

static LkStringView string_view_of_utf16(const void *characters, size_t length)
{
    return (LkStringView){ .characters = characters, .length = length, .is_16_bit = true };
}

static uint16_t string_unit(LkStringView view, size_t index)
{
    if (!view.is_16_bit)
        return ((const uint8_t *)view.characters)[index];
    return get_u16((const uint8_t *)view.characters + index * 2);
}

static bool string_views_equal(LkStringView left, LkStringView right)
{
    if (left.length != right.length)
        return false;
    if (left.is_16_bit == right.is_16_bit)
        return !left.length || !memcmp(left.characters, right.characters, left.length << left.is_16_bit);
    for (size_t i = 0; i < left.length; i++)
        if (string_unit(left, i) != string_unit(right, i))
            return false;
    return true;
}

static uint16_t string_bits_of(LkStringView view)
{
    uint16_t bits = 0;
    for (size_t i = 0; i < view.length; i++)
        bits |= string_unit(view, i);
    return bits;
}

static bool string_is_ascii(const void *bytes, size_t length)
{
    const uint8_t *characters = bytes;
    uint8_t bits = 0;
    for (size_t i = 0; i < length; i++)
        bits |= characters[i];
    return bits < 0x80;
}

static uint32_t string_hash_view(LkStringView view)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < view.length; i++)
        hash = (hash ^ string_unit(view, i)) * 16777619u;
    hash &= 0xffffffu;
    return hash ? hash : 0x800000u;
}

static uint32_t string_ensure_hash(LkStringImpl *impl)
{
    uint32_t hash = string_flags(impl) >> LK_IMPL_HASH_SHIFT;
    if (!hash) {
        hash = string_hash_view(string_view_of_impl(impl));
        atomic_fetch_or_explicit(&impl->hash_and_flags, hash << LK_IMPL_HASH_SHIFT, memory_order_relaxed);
    }
    return hash;
}

static LkStringImpl *string_copy_view(LkStringView view)
{
    if (!view.length)
        return string_empty();
    if (view.length > JS_STRING_LEN_MAX)
        return NULL;
    return lk_impl_create(view.characters, view.length, view.is_16_bit);
}

static StringImplOwner *string_new_owner(const void *characters, size_t length, bool is_16_bit, uint32_t ownership)
{
    StringImplOwner *owner = calloc(1, sizeof(*owner));
    if (!owner)
        return NULL;
    atomic_init(&owner->impl.ref_count, LK_IMPL_REF);
    owner->impl.length = length;
    owner->impl.characters = characters;
    atomic_init(&owner->impl.hash_and_flags, ownership | (is_16_bit ? 0 : LK_IMPL_8_BIT));
    return owner;
}

typedef struct StringAtoms {
    LkStringImpl **slots;
    size_t capacity;
    size_t count;
} StringAtoms;

static _Thread_local StringAtoms string_atoms;

static size_t string_atom_probe(LkStringView view, uint32_t hash)
{
    size_t mask = string_atoms.capacity - 1;
    size_t at = hash & mask;
    while (string_atoms.slots[at]) {
        LkStringImpl *found = string_atoms.slots[at];
        if (string_flags(found) >> LK_IMPL_HASH_SHIFT == hash && string_views_equal(string_view_of_impl(found), view))
            break;
        at = (at + 1) & mask;
    }
    return at;
}

static bool string_atom_grow(void)
{
    size_t capacity = string_atoms.capacity ? string_atoms.capacity * 2 : 64;
    LkStringImpl **slots = calloc(capacity, sizeof(*slots));
    if (!slots)
        return false;
    for (size_t i = 0; i < string_atoms.capacity; i++) {
        LkStringImpl *impl = string_atoms.slots[i];
        if (!impl)
            continue;
        size_t at = (string_flags(impl) >> LK_IMPL_HASH_SHIFT) & (capacity - 1);
        while (slots[at])
            at = (at + 1) & (capacity - 1);
        slots[at] = impl;
    }
    free(string_atoms.slots);
    string_atoms.slots = slots;
    string_atoms.capacity = capacity;
    return true;
}

static LkStringImpl *string_atomize(LkStringView view)
{
    if (!view.length)
        return string_empty();
    if (view.length > JS_STRING_LEN_MAX)
        return NULL;
    if ((string_atoms.count + 1) * 4 > string_atoms.capacity * 3 && !string_atom_grow())
        return NULL;
    uint32_t hash = string_hash_view(view);
    size_t at = string_atom_probe(view, hash);
    if (string_atoms.slots[at]) {
        lk_impl_ref(string_atoms.slots[at]);
        return string_atoms.slots[at];
    }
    bool wide = view.is_16_bit && string_bits_of(view) > 0xff;
    StringImplOwner *owner = malloc(sizeof(*owner) + (view.length << wide));
    if (!owner)
        return NULL;
    void *characters = owner + 1;
    if (wide == view.is_16_bit) {
        memcpy(characters, view.characters, view.length << wide);
    } else {
        for (size_t i = 0; i < view.length; i++)
            ((uint8_t *)characters)[i] = string_unit(view, i);
    }
    atomic_init(&owner->impl.ref_count, LK_IMPL_REF);
    owner->impl.length = view.length;
    owner->impl.characters = characters;
    atomic_init(&owner->impl.hash_and_flags, (hash << LK_IMPL_HASH_SHIFT) | LK_IMPL_ATOM | (wide ? 0 : LK_IMPL_8_BIT));
    owner->owner.pinned_at = SIZE_MAX;
    string_atoms.slots[at] = &owner->impl;
    string_atoms.count++;
    return &owner->impl;
}

static void string_atom_remove(LkStringImpl *impl)
{
    if (!string_atoms.capacity)
        return;
    size_t mask = string_atoms.capacity - 1;
    size_t hole = (string_flags(impl) >> LK_IMPL_HASH_SHIFT) & mask;
    while (string_atoms.slots[hole] != impl) {
        if (!string_atoms.slots[hole])
            return;
        hole = (hole + 1) & mask;
    }
    for (size_t at = (hole + 1) & mask; string_atoms.slots[at]; at = (at + 1) & mask) {
        size_t home = (string_flags(string_atoms.slots[at]) >> LK_IMPL_HASH_SHIFT) & mask;
        if (((at - home) & mask) >= ((at - hole) & mask)) {
            string_atoms.slots[hole] = string_atoms.slots[at];
            hole = at;
        }
    }
    string_atoms.slots[hole] = NULL;
    if (!--string_atoms.count) {
        free(string_atoms.slots);
        string_atoms = (StringAtoms){ 0 };
    }
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    uint32_t flags = string_flags(impl);
    if (flags & LK_IMPL_ATOM)
        string_atom_remove(impl);
    switch (flags & LK_IMPL_OWNERSHIP) {
    case LK_IMPL_OWNED:
        string_free_global((void *)impl->characters);
        break;
    case LK_IMPL_SUBSTRING:
        lk_impl_deref(((StringImplOwner *)impl)->owner.base);
        break;
    case LK_IMPL_EXTERNAL: {
        StringImplOwner *owner = (StringImplOwner *)impl;
        if (owner->owner.external.release)
            owner->owner.external.release(owner->owner.external.context, (void *)impl->characters, impl->length);
        break;
    }
    }
    free(impl);
}

static BunString string_bun_tag(uint8_t tag)
{
    return (BunString){ .tag = tag };
}

static BunString string_bun_impl(LkStringImpl *impl)
{
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

static BunString string_bun_new(const void *characters, size_t length, bool is_16_bit)
{
    if (!length)
        return string_bun_tag(LK_BUN_STRING_EMPTY);
    if (length > JS_STRING_LEN_MAX)
        return string_bun_tag(LK_BUN_STRING_DEAD);
    LkStringImpl *impl = lk_impl_create(characters, length, is_16_bit);
    return impl ? string_bun_impl(impl) : string_bun_tag(LK_BUN_STRING_OUT_OF_MEMORY);
}

static const void *string_slice_characters(EncodedSlice slice)
{
    return (const void *)((uintptr_t)slice.ptr & LK_SLICE_POINTER);
}

static bool string_slice_is_utf8(EncodedSlice slice)
{
    return !((uintptr_t)slice.ptr & LK_SLICE_UTF16) && ((uintptr_t)slice.ptr & LK_SLICE_UTF8)
        && !string_is_ascii(string_slice_characters(slice), slice.len);
}

static LkStringView string_view_of_slice(EncodedSlice slice)
{
    if ((uintptr_t)slice.ptr & LK_SLICE_UTF16)
        return string_view_of_utf16(string_slice_characters(slice), slice.len);
    return string_view_of_latin1(string_slice_characters(slice), slice.len);
}

static uint16_t *string_decode_slice(EncodedSlice slice, size_t *length)
{
    const uint8_t *bytes = string_slice_characters(slice);
    *length = lk_utf8_decode(bytes, slice.len, NULL, 0);
    uint16_t *units = malloc(*length * 2);
    if (units)
        lk_utf8_decode(bytes, slice.len, units, *length);
    return units;
}

static LkStringImpl *string_atomize_slice(EncodedSlice slice)
{
    if (!string_slice_is_utf8(slice))
        return string_atomize(string_view_of_slice(slice));
    size_t length;
    uint16_t *units = string_decode_slice(slice, &length);
    if (!units)
        return NULL;
    LkStringImpl *atom = string_atomize(string_view_of_utf16(units, length));
    free(units);
    return atom;
}

static JSValue string_throw_code(JSContext *ctx, uint16_t code, const char *text)
{
    BunString message = { .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)text, strlen(text) } };
    LkValue error = Bun__createErrorWithCode(ctx, code, &message);
    if (error == LK_EMPTY)
        return JS_EXCEPTION;
    return JS_Throw(ctx, lk_dup(error));
}

static JSValue string_throw_too_long(JSContext *ctx)
{
    return string_throw_code(ctx, LK_ERR_STRING_TOO_LONG, "Cannot create a string longer than 1073741823 characters");
}

static JSValue string_new_value(JSContext *ctx, LkStringView view)
{
    if (!view.length)
        return js_empty_string(ctx->rt);
    if (view.length > JS_STRING_LEN_MAX)
        return string_throw_too_long(ctx);
    if (view.is_16_bit)
        return lk_new_utf16(ctx, view.characters, view.length);
    return lk_new_latin1(ctx, view.characters, view.length);
}

static JSValue string_new_from_utf8(JSContext *ctx, const void *bytes, size_t length)
{
    if (string_is_ascii(bytes, length))
        return string_new_value(ctx, string_view_of_latin1(bytes, length));
    if (lk_utf8_decode(bytes, length, NULL, 0) > JS_STRING_LEN_MAX)
        return string_throw_too_long(ctx);
    return lk_new_utf8(ctx, bytes, length);
}

/// A part of the long text that native code asked for last shares its characters with that string, as in the stock Bun.
/// `JS_UNINITIALIZED` for every other one.
static JSValue string_part_of_kept_text(JSContext *ctx, const LkStringImpl *impl)
{
    LkRuntime *runtime = lk_runtime(ctx);
    const LkStringImpl *whole = runtime->text_impl;
    if (!whole || runtime->text->kind == JS_STRING_KIND_SLICE || string_ownership(impl) != LK_IMPL_SUBSTRING || ((const StringImplOwner *)impl)->owner.base != whole)
        return JS_UNINITIALIZED;
    bool is_wide = !(string_flags(whole) & LK_IMPL_8_BIT);
    if (is_wide != js_text_is_wide(runtime->text))
        return JS_UNINITIALIZED;
    size_t start = ((const uint8_t *)impl->characters - (const uint8_t *)whole->characters) >> is_wide;
    return js_sub_string(ctx, runtime->text, start, start + impl->length);
}

/// The same for a part of a string whose characters native code was lent: it comes back as a slice of them.
static JSValue string_part_of_lent_text(JSContext *ctx, LkStringView part)
{
    LkRuntime *runtime = lk_runtime(ctx);
    for (size_t index = 0; index < 2 && runtime->lent[index]; index++) {
        JSString *whole = runtime->lent[index];
        LkStringView all = string_view_of_engine(whole);
        if (part.is_16_bit != all.is_16_bit || !part.length || part.length > all.length)
            continue;
        uintptr_t start = (uintptr_t)part.characters - (uintptr_t)all.characters;
        if (start <= (uintptr_t)(all.length - part.length) << all.is_16_bit)
            return js_sub_string(ctx, whole, start >> all.is_16_bit, (start >> all.is_16_bit) + part.length);
    }
    return JS_UNINITIALIZED;
}

static JSValue string_new_from_bun(JSContext *ctx, const BunString *string)
{
    switch (string->tag) {
    case LK_BUN_STRING_DEAD:
        return string_throw_too_long(ctx);
    case LK_BUN_STRING_OUT_OF_MEMORY:
        return string_throw_code(ctx, LK_ERR_MEMORY_ALLOCATION_FAILED, "Failed to allocate memory");
    case LK_BUN_STRING_IMPL: {
        JSValue part = string_part_of_kept_text(ctx, string->impl.wtf);
        return JS_IsUninitialized(part) ? string_new_value(ctx, string_view_of_impl(string->impl.wtf)) : part;
    }
    case LK_BUN_STRING_SLICE:
    case LK_BUN_STRING_STATIC:
        if (string_slice_is_utf8(string->impl.encoded))
            return string_new_from_utf8(ctx, string_slice_characters(string->impl.encoded), string->impl.encoded.len);
        {
            LkStringView view = string_view_of_slice(string->impl.encoded);
            JSValue lent = string_part_of_lent_text(ctx, view);
            return JS_IsUninitialized(lent) ? string_new_value(ctx, view) : lent;
        }
    default:
        return js_empty_string(ctx->rt);
    }
}

typedef struct StringState {
    const LkClass *pin_class;
    JSValue cached;
} StringState;

static void string_state_release(JSRuntime *rt, void *opaque)
{
    StringState *state = opaque;
    JS_FreeValueRT(rt, state->cached);
    state->cached = JS_UNDEFINED;
}

static const LkStateOps string_state_ops = {
    .size = sizeof(StringState),
    .release = string_state_release,
};

static void string_pin_release(void *native)
{
    lk_impl_deref(native);
}

static StringState *string_state(JSRuntime *rt)
{
    StringState *state = lk_runtime_state(rt, LK_UNIT_STRING, &string_state_ops);
    if (!state->pin_class) {
        state->pin_class = lk_class_register(rt, "StringPin", 0, string_pin_release);
        state->cached = JS_UNDEFINED;
    }
    return state;
}

static JSContext *string_any_context(void)
{
    return list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
}

static void string_pin(LkStringImpl *impl)
{
    if (string_is_static(impl))
        return;
    JSContext *ctx = string_any_context();
    JSRuntime *rt = JS_GetRuntime(ctx);
    JSValue pin = lk_instance_create(ctx, string_state(rt)->pin_class, JS_NULL, impl);
    if (JS_IsException(pin))
        abort();
    lk_own(ctx, pin);
}

static void string_pin_atom(LkStringImpl *atom)
{
    if (string_is_static(atom))
        return;
    if (string_ownership(atom) == LK_IMPL_EXTERNAL) {
        string_pin(atom);
        return;
    }
    LkRuntime *runtime = lk_thread_runtime;
    StringImplOwner *owner = (StringImplOwner *)atom;
    size_t at = owner->owner.pinned_at;
    if (at < runtime->length) {
        LkInstance *pin = lk_instance_of(lk_decode(runtime->pool[at]), string_state(runtime->rt)->pin_class);
        if (pin && pin->native == atom) {
            lk_impl_deref(atom);
            return;
        }
    }
    owner->owner.pinned_at = runtime->length;
    string_pin(atom);
}

void lk_name_shared_text(JSContext *ctx, JSValueConst text)
{
    LkStringView view = string_view_of_engine(JS_VALUE_GET_STRING(text));
    if (!view.length || (view.is_16_bit && string_bits_of(view) <= 0xff))
        return;
    if ((string_atoms.count + 1) * 4 > string_atoms.capacity * 3 && !string_atom_grow())
        return;
    uint32_t hash = string_hash_view(view);
    size_t at = string_atom_probe(view, hash);
    if (string_atoms.slots[at])
        return;
    LkStringImpl *impl = lk_impl_of(text);
    if (!impl)
        return;
    if (!lk_impl_is_shared(impl)) {
        lk_impl_deref(impl);
        return;
    }
    atomic_fetch_or_explicit(&impl->hash_and_flags, hash << LK_IMPL_HASH_SHIFT | LK_IMPL_ATOM, memory_order_relaxed);
    string_atoms.slots[at] = impl;
    string_atoms.count++;
    string_pin(impl);
}

static JSString *string_flat(JSValueConst value)
{
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING)
        return JS_VALUE_GET_STRING(value);
    if (JS_VALUE_GET_TAG(value) != JS_TAG_STRING_ROPE)
        return NULL;
    JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
    if (JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || js_text_length(JS_VALUE_GET_STRING(rope->right))
        || JS_VALUE_GET_TAG(rope->left) != JS_TAG_STRING)
        return NULL;
    return JS_VALUE_GET_STRING(rope->left);
}

static JSString *string_resolve(JSContext *ctx, LkValue string)
{
    JSValue value = lk_decode(string);
    JSString *flat = string_flat(value);
    if (flat || JS_VALUE_GET_TAG(value) != JS_TAG_STRING_ROPE)
        return flat;
    JSValue resolved = js_linearize_string_rope(ctx, value);
    if (JS_IsException(resolved))
        return NULL;
    if (string_flat(value)) {
        JS_FreeValue(ctx, resolved);
    } else {
        JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
        JS_FreeValue(ctx, rope->left);
        JS_FreeValue(ctx, rope->right);
        rope->left = resolved;
        rope->right = js_empty_string(ctx->rt);
    }
    return string_flat(value);
}

static LkValue string_owned_handle(JSContext *ctx, JSString *string)
{
    return lk_own(ctx, js_dup(JS_MKPTR(JS_TAG_STRING, string)));
}

static BunString string_bun_borrowing(JSString *string)
{
    uintptr_t bits = (uintptr_t)strv(string) | (js_text_is_wide(string) ? LK_SLICE_UTF16 : 0);
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)bits, js_text_length(string) } };
}

static LkValue string_of_value(JSContext *ctx, LkValue value)
{
    JSValue decoded = lk_decode(value);
    if (JS_VALUE_GET_TAG(decoded) == JS_TAG_STRING || JS_VALUE_GET_TAG(decoded) == JS_TAG_STRING_ROPE)
        return lk_own(ctx, lk_dup(value));
    return lk_own(ctx, JS_ToString(ctx, decoded));
}

bool BunString__fromJS(JSContext *ctx, LkValue value, BunString *out)
{
    BunString result = lk_to_bun(ctx, lk_decode(value));
    if (result.tag == LK_BUN_STRING_OUT_OF_MEMORY) {
        JS_ThrowOutOfMemory(ctx);
        result = string_bun_tag(LK_BUN_STRING_DEAD);
    }
    *out = result;
    return result.tag != LK_BUN_STRING_DEAD;
}

BunString BunString__createAtom(const uint8_t *bytes, size_t length)
{
    if (length > JS_STRING_LEN_MAX)
        return string_bun_tag(LK_BUN_STRING_DEAD);
    LkStringImpl *atom = string_atomize(string_view_of_latin1(bytes, length));
    return atom ? string_bun_impl(atom) : string_bun_tag(LK_BUN_STRING_OUT_OF_MEMORY);
}

BunString BunString__tryCreateAtom(const uint8_t *bytes, size_t length)
{
    if (!string_is_ascii(bytes, length))
        return string_bun_tag(LK_BUN_STRING_DEAD);
    LkStringImpl *atom = string_atomize(string_view_of_latin1(bytes, length));
    return atom ? string_bun_impl(atom) : string_bun_tag(LK_BUN_STRING_DEAD);
}

LkValue BunString__createUTF8ForJS(JSContext *ctx, const uint8_t *bytes, size_t length)
{
    return lk_own(ctx, string_new_from_utf8(ctx, bytes, length));
}

LkValue BunString__transferToJS(BunString *string, JSContext *ctx)
{
    JSValue result = string_new_from_bun(ctx, string);
    if (string->tag == LK_BUN_STRING_IMPL || string->tag == LK_BUN_STRING_SLICE || string->tag == LK_BUN_STRING_STATIC) {
        LkStringImpl *owned = string->tag == LK_BUN_STRING_IMPL ? string->impl.wtf : NULL;
        *string = string_bun_tag(LK_BUN_STRING_DEAD);
        if (owned)
            lk_impl_deref(owned);
    }
    return lk_own(ctx, result);
}

LkValue BunString__toJS(JSContext *ctx, const BunString *string)
{
    return lk_own(ctx, string_new_from_bun(ctx, string));
}

LkValue BunString__toJSON(JSContext *ctx, const BunString *string)
{
    if (string->tag == LK_BUN_STRING_DEAD || string->tag == LK_BUN_STRING_OUT_OF_MEMORY) {
        JS_ThrowSyntaxError(ctx, "Failed to parse JSON");
        return LK_EMPTY;
    }
    JSValue text = string_new_from_bun(ctx, string);
    if (string->tag == LK_BUN_STRING_IMPL && string_view_of_impl(string->impl.wtf).is_16_bit && !JS_IsException(text))
        text = lk_widen(ctx, text);
    if (JS_IsException(text))
        return LK_EMPTY;
    JSValue result = json_parse(ctx, text);
    JS_FreeValue(ctx, text);
    return lk_own(ctx, result);
}

LkValue BunString__createArray(JSContext *ctx, const BunString *strings, size_t length)
{
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array))
        return LK_EMPTY;
    for (size_t i = 0; i < length; i++) {
        JSValue element = string_new_from_bun(ctx, &strings[i]);
        if (JS_IsException(element) || JS_DefinePropertyValueInt64(ctx, array, i, element, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            return LK_EMPTY;
        }
    }
    return lk_own(ctx, array);
}

BunString BunString__threadIsolatedCopy(const BunString *string);

static LkStringImpl *string_isolated_copy(LkStringImpl *impl)
{
    if (string_is_static(impl))
        return impl;
    LkStringImpl *copy = string_copy_view(string_view_of_impl(impl));
    if (!copy)
        abort();
    return copy;
}

static void string_freeze(LkStringImpl *impl)
{
    if (string_is_static(impl))
        return;
    string_ensure_hash(impl);
    if (!(string_flags(impl) & STRING_NEVER_ATOM))
        atomic_fetch_or_explicit(&impl->hash_and_flags, STRING_NEVER_ATOM, memory_order_relaxed);
}

static bool string_is_thread_isolated(const LkStringImpl *impl)
{
    uint32_t flags = string_flags(impl);
    return !(flags & (LK_IMPL_ATOM | LK_IMPL_SYMBOL)) && (flags & LK_IMPL_OWNERSHIP) != LK_IMPL_SUBSTRING
        && !lk_impl_is_shared(impl);
}

static LkStringImpl *string_make_thread_shareable(LkStringImpl *impl)
{
    LkStringImpl *shared = impl;
    if (string_is_thread_isolated(impl))
        lk_impl_ref(impl);
    else
        shared = string_isolated_copy(impl);
    string_freeze(shared);
    return shared;
}

BunString BunString__threadIsolatedCopy(const BunString *string)
{
    if (string->tag != LK_BUN_STRING_IMPL)
        return *string;
    return string_bun_impl(string_isolated_copy(string->impl.wtf));
}

void BunString__makeThreadShareable(BunString *string)
{
    if (string->tag != LK_BUN_STRING_IMPL)
        return;
    LkStringImpl *previous = string->impl.wtf;
    string->impl.wtf = string_make_thread_shareable(previous);
    lk_impl_deref(previous);
}

bool WTFStringImpl__isThreadIsolated(const LkStringImpl *impl)
{
    return string_is_thread_isolated(impl);
}

bool WTFStringImpl__isThreadShareable(const LkStringImpl *impl)
{
    uint32_t flags = string_flags(impl);
    return string_is_thread_isolated(impl)
        && (string_is_static(impl) || (flags >> LK_IMPL_HASH_SHIFT && flags & STRING_NEVER_ATOM));
}

void Bun__WTFStringImpl__ensureHash(LkStringImpl *impl)
{
    string_ensure_hash(impl);
}

uint32_t WTFStringImpl__hash(const LkStringImpl *impl)
{
    return string_ensure_hash((LkStringImpl *)impl);
}

uint32_t Bun__WTFStringHashLatin1(const uint8_t *characters, size_t length)
{
    return string_hash_view(string_view_of_latin1(characters, length));
}

uint32_t Bun__WTFStringHashUTF16(const uint16_t *characters, size_t length)
{
    return string_hash_view(string_view_of_utf16(characters, length));
}

LkStringImpl *WTFStringImpl__empty(void)
{
    return string_empty();
}

LkStringImpl *WTFStringImpl__tryCreateUninitialized8(size_t length)
{
    if (!length || length > JS_STRING_LEN_MAX)
        return length ? NULL : string_empty();
    return lk_impl_create(NULL, length, false);
}

LkStringImpl *WTFStringImpl__tryCreateUninitialized16(size_t length)
{
    if (!length || length > JS_STRING_LEN_MAX)
        return length ? NULL : string_empty();
    return lk_impl_create(NULL, length, true);
}

static size_t string_cost(const LkStringImpl *impl)
{
    if (string_is_static(impl))
        return 0;
    size_t references = atomic_load_explicit(&((LkStringImpl *)impl)->ref_count, memory_order_relaxed) / LK_IMPL_REF;
    size_t cost;
    if (string_ownership(impl) == LK_IMPL_SUBSTRING)
        cost = string_cost(((const StringImplOwner *)impl)->owner.base);
    else
        cost = (size_t)impl->length << !(string_flags(impl) & LK_IMPL_8_BIT);
    return references ? (cost + references - 1) / references : cost;
}

size_t WTFStringImpl__costDuringGC(const LkStringImpl *impl)
{
    return string_cost(impl);
}

static bool string_is_well_formed(LkStringView view)
{
    if (!view.is_16_bit)
        return true;
    for (size_t i = 0; i < view.length; i++) {
        uint16_t unit = string_unit(view, i);
        if (!is_surrogate(unit))
            continue;
        if (!is_hi_surrogate(unit) || i + 1 == view.length || !is_lo_surrogate(string_unit(view, i + 1)))
            return false;
        i++;
    }
    return true;
}

static void string_replace_lone_surrogates(uint16_t *units, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (!is_surrogate(units[i]))
            continue;
        if (is_hi_surrogate(units[i]) && i + 1 < length && is_lo_surrogate(units[i + 1]))
            i++;
        else
            units[i] = 0xfffd;
    }
}

LkStringImpl *WTFStringImpl__toWellFormed(LkStringImpl *impl)
{
    if (string_is_well_formed(string_view_of_impl(impl)))
        return impl;
    LkStringImpl *copy = string_copy_view(string_view_of_impl(impl));
    if (!copy)
        abort();
    string_replace_lone_surrogates((uint16_t *)copy->characters, copy->length);
    lk_impl_deref(impl);
    return copy;
}

bool WTFStringImpl__borrowsCharacters(const LkStringImpl *impl)
{
    uint32_t ownership = string_ownership(impl);
    return ownership == LK_IMPL_EXTERNAL || ownership == LK_IMPL_OWNED;
}

LkStringImpl *WTFStringImpl__shareInPlace(LkStringImpl *impl, JSContext *ctx)
{
    LkStringView view = string_view_of_impl(impl);
    if (view.length << view.is_16_bit < STRING_SHARE_MINIMUM || !string_is_thread_isolated(impl))
        return NULL;
    if (string_ownership(impl) == LK_IMPL_EXTERNAL && !string_is_static(impl))
        return NULL;
    return string_make_thread_shareable(impl);
}

LkStringImpl *WTFStringImpl__tryCopyToShare(const LkStringImpl *impl)
{
    LkStringImpl *copy = string_copy_view(string_view_of_impl(impl));
    if (copy)
        string_freeze(copy);
    return copy;
}

BunString BunString__fromLatin1Unitialized(size_t length)
{
    return string_bun_new(NULL, length, false);
}

BunString BunString__fromUTF16Unitialized(size_t length)
{
    return string_bun_new(NULL, length, true);
}

BunString BunString__fromLatin1(const uint8_t *characters, size_t length)
{
    return string_bun_new(characters, length, false);
}

BunString BunString__fromUTF16(const uint16_t *characters, size_t length)
{
    return string_bun_new(characters, length, true);
}

BunString BunString__fromUTF16ToLatin1(const uint16_t *characters, size_t length)
{
    BunString result = string_bun_new(NULL, length, false);
    if (result.tag == LK_BUN_STRING_IMPL) {
        uint8_t *to = (uint8_t *)result.impl.wtf->characters;
        for (size_t i = 0; i < length; i++)
            to[i] = characters[i];
    }
    return result;
}

BunString BunString__fromBytes(const uint8_t *bytes, size_t length)
{
    if (string_is_ascii(bytes, length))
        return string_bun_new(bytes, length, false);
    BunString result = string_bun_new(NULL, lk_utf8_decode(bytes, length, NULL, 0), true);
    if (result.tag == LK_BUN_STRING_IMPL)
        lk_utf8_decode(bytes, length, (uint16_t *)result.impl.wtf->characters, result.impl.wtf->length);
    return result;
}

BunString BunString__createSubstringSharingImpl(const BunString *string, size_t offset, size_t length)
{
    if (string->tag != LK_BUN_STRING_IMPL)
        abort();
    LkStringImpl *base = string->impl.wtf;
    if (!length || offset > base->length || length > base->length - offset)
        abort();
    bool wide = !(string_flags(base) & LK_IMPL_8_BIT);
    const uint8_t *characters = (const uint8_t *)base->characters + (offset << wide);
    if (string_ownership(base) == LK_IMPL_SUBSTRING)
        base = ((StringImplOwner *)base)->owner.base;
    StringImplOwner *owner = string_new_owner(characters, length, wide, LK_IMPL_SUBSTRING);
    if (!owner)
        return string_bun_tag(LK_BUN_STRING_OUT_OF_MEMORY);
    lk_impl_ref(base);
    owner->owner.base = base;
    return string_bun_impl(&owner->impl);
}

static StringImplOwner *string_new_external(const void *characters, size_t length, bool is_latin1,
    void *context, StringReleaseExternal *release)
{
    StringImplOwner *owner = string_new_owner(characters, length, !is_latin1, LK_IMPL_EXTERNAL);
    if (!owner)
        abort();
    owner->owner.external.context = context;
    owner->owner.external.release = release;
    return owner;
}

BunString BunString__createExternal(const uint8_t *bytes, size_t length, bool is_latin1, void *context,
    StringReleaseExternal *release)
{
    return string_bun_impl(&string_new_external(bytes, length, is_latin1, context, release)->impl);
}

BunString BunString__createStaticExternal(const uint8_t *bytes, size_t length, bool is_latin1)
{
    StringImplOwner *owner = string_new_external(bytes, length, is_latin1, NULL, NULL);
    atomic_store_explicit(&owner->impl.ref_count, LK_IMPL_STATIC, memory_order_relaxed);
    return string_bun_impl(&owner->impl);
}

static BunString string_static_with_hash(const void *characters, size_t length, bool is_latin1, uint32_t hash)
{
    BunString result = BunString__createStaticExternal(characters, length, is_latin1);
    atomic_fetch_or_explicit(&result.impl.wtf->hash_and_flags, (hash << LK_IMPL_HASH_SHIFT) | STRING_NEVER_ATOM,
        memory_order_relaxed);
    return result;
}

BunString BunString__createStaticExternalLatin1WithHash(const uint8_t *bytes, size_t length, uint32_t hash)
{
    return string_static_with_hash(bytes, length, true, hash);
}

BunString BunString__createStaticExternalUTF16WithHash(const uint16_t *units, size_t length, uint32_t hash)
{
    return string_static_with_hash(units, length, false, hash);
}

static BunString string_adopt_buffer(void *characters, size_t length, bool wide)
{
    StringImplOwner *owner = string_new_owner(characters, length, wide, LK_IMPL_OWNED);
    if (!owner)
        abort();
    return string_bun_impl(&owner->impl);
}

BunString BunString__createExternalGloballyAllocatedLatin1(uint8_t *bytes, size_t length)
{
    return string_adopt_buffer(bytes, length, false);
}

BunString BunString__createExternalGloballyAllocatedUTF16(uint16_t *units, size_t length)
{
    return string_adopt_buffer(units, length, true);
}

LkStringImpl *JSC__Identifier__create(JSContext *ctx, const EncodedSlice *name)
{
    LkStringImpl *atom = string_atomize_slice(*name);
    if (!atom)
        abort();
    return atom;
}

static bool string_is_index(LkStringView view)
{
    if (!view.length || view.length > 10)
        return false;
    uint64_t value = 0;
    for (size_t i = 0; i < view.length; i++) {
        uint16_t unit = string_unit(view, i);
        if (unit < '0' || unit > '9' || (i == 1 && !value))
            return false;
        value = value * 10 + unit - '0';
    }
    return value < UINT32_MAX;
}

LkStringImpl *JSC__Identifier__createUnlessIndex(JSContext *ctx, const EncodedSlice *name)
{
    LkStringImpl *atom = JSC__Identifier__create(ctx, name);
    if (!string_is_index(string_view_of_impl(atom)))
        return atom;
    lk_impl_deref(atom);
    return NULL;
}

LkStringImpl *JSC__Identifier__fromStringImpl(JSContext *ctx, LkStringImpl *name)
{
    if (string_flags(name) & LK_IMPL_ATOM) {
        lk_impl_ref(name);
        return name;
    }
    LkStringImpl *atom = string_atomize(string_view_of_impl(name));
    if (!atom)
        abort();
    return atom;
}

bool JSC__Identifier__isIndex(LkStringImpl *const *name)
{
    return !(string_flags(*name) & LK_IMPL_SYMBOL) && string_is_index(string_view_of_impl(*name));
}

LkStringImpl *JSC__Identifier__latin1AtomFor(JSContext *ctx, LkStringImpl *string)
{
    if (string_flags(string) & (LK_IMPL_8_BIT | LK_IMPL_ATOM))
        return NULL;
    LkStringView view = string_view_of_impl(string);
    if (string_bits_of(view) > 0xff)
        return NULL;
    return string_atomize(view);
}

LkStringImpl *JSC__JSString__tryGetValueImpl(LkValue string)
{
    JSString *flat = string_flat(lk_decode(string));
    if (!flat)
        return NULL;
    LkStringImpl *impl = js_text_length(flat) ? lk_impl_of(JS_MKPTR(JS_TAG_STRING, flat)) : string_empty();
    if (impl)
        string_pin(impl);
    return impl;
}

LkStringImpl *JSC__JSString__resolve(LkValue string, JSContext *ctx)
{
    if (!string_resolve(ctx, string))
        return NULL;
    LkStringImpl *impl = JSC__JSString__tryGetValueImpl(string);
    if (!impl && !JS_HasException(ctx))
        JS_ThrowOutOfMemory(ctx);
    return impl;
}

uintptr_t JSC__JSString__addressOfAtom(LkValue string)
{
    JSString *flat = string_resolve(string_any_context(), string);
    LkStringImpl *atom = flat ? string_atomize(string_view_of_engine(flat)) : NULL;
    if (!atom)
        abort();
    string_pin_atom(atom);
    return (uintptr_t)atom;
}

static size_t string_length_of(LkValue string)
{
    JSValue value = lk_decode(string);
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE)
        return JS_VALUE_GET_STRING_ROPE(value)->len;
    return js_text_length(JS_VALUE_GET_STRING(value));
}

size_t JSC__JSString__length(LkValue string)
{
    return string_length_of(string);
}

bool JSC__JSString__isEmpty(LkValue string)
{
    return !string_length_of(string);
}

uint32_t JSC__JSString__lengthIfLatin1Rope(LkValue string)
{
    JSValue value = lk_decode(string);
    if (JS_VALUE_GET_TAG(value) != JS_TAG_STRING_ROPE || string_flat(value))
        return 0;
    JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
    return rope->is_wide_char ? 0 : rope->len;
}

typedef struct StringIterator StringIterator;

struct StringIterator {
    void *data;
    bool stop;
    void (*append8)(StringIterator *iterator, const void *characters, uint32_t length);
    void (*append16)(StringIterator *iterator, const void *characters, uint32_t length);
    void (*write8)(StringIterator *iterator, const void *characters, uint32_t length, uint32_t offset);
    void (*write16)(StringIterator *iterator, const void *characters, uint32_t length, uint32_t offset);
};

void JSC__JSString__iterate(LkValue string, StringIterator *iterator)
{
    JSValue value = lk_decode(string);
    JSString *flat = string_flat(value);
    if (flat) {
        (js_text_is_wide(flat) ? iterator->append16 : iterator->append8)(iterator, strv(flat), js_text_length(flat));
        return;
    }
    JSStringRopeIter leaves;
    string_rope_iter_init(&leaves, value);
    uint32_t offset = 0;
    JSString *leaf;
    while (!iterator->stop && (leaf = string_rope_iter_next(&leaves))) {
        (js_text_is_wide(leaf) ? iterator->write16 : iterator->write8)(iterator, strv(leaf), js_text_length(leaf), offset);
        offset += js_text_length(leaf);
    }
}

uint32_t JSC__JSString__leavesOfRope(LkValue string, BunString *out, uint32_t capacity)
{
    JSValue value = lk_decode(string);
    if (JS_VALUE_GET_TAG(value) != JS_TAG_STRING_ROPE || string_flat(value))
        return 0;
    JSStringRopeIter leaves;
    string_rope_iter_init(&leaves, value);
    uint32_t count = 0;
    bool split = false;
    JSString *leaf;
    while ((leaf = string_rope_iter_next(&leaves))) {
        if (!js_text_length(leaf))
            continue;
        if (split || count == capacity)
            return 0;
        split = is_hi_surrogate(string_unit(string_view_of_engine(leaf), js_text_length(leaf) - 1));
        out[count++] = string_bun_borrowing(leaf);
    }
    return count;
}

uint32_t JSC__JSString__firstCharacters(LkValue string, uint16_t *out, uint32_t capacity)
{
    JSStringRopeIter leaves;
    string_rope_iter_init(&leaves, lk_decode(string));
    uint32_t count = 0;
    JSString *leaf;
    while (count < capacity && (leaf = string_rope_iter_next(&leaves)))
        for (uint32_t i = 0; i < js_text_length(leaf) && count < capacity; i++)
            out[count++] = string_unit(string_view_of_engine(leaf), i);
    return count;
}

uint32_t JSC__JSString__addressVersion(LkValue string)
{
    JSValue value = lk_decode(string);
    uint64_t version = string_length_of(string);
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE) {
        JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(value);
        version = version * 1099511628211ull ^ (uintptr_t)JS_VALUE_GET_PTR(rope->left);
        version = version * 1099511628211ull ^ (uintptr_t)JS_VALUE_GET_PTR(rope->right);
    }
    return version ^ version >> 32;
}

BunString JSC__JSString__view(LkValue string, JSContext *ctx, LkValue *owner)
{
    JSString *flat = string_resolve(ctx, string);
    if (!flat)
        return string_bun_tag(LK_BUN_STRING_EMPTY);
    *owner = string_owned_handle(ctx, flat);
    return string_bun_borrowing(flat);
}

bool JSC__JSString__ownsItsCharacters(LkValue string)
{
    JSString *flat = string_flat(lk_decode(string));
    return flat && flat->kind != JS_STRING_KIND_SLICE && flat->kind != JS_STRING_KIND_EXTERNAL;
}

LkValue JSC__JSString__createByCopying(JSContext *ctx, const uint8_t *characters, size_t byte_length, bool is_8_bit)
{
    if (is_8_bit || !byte_length)
        return lk_own(ctx, string_new_value(ctx, string_view_of_latin1(characters, byte_length)));
    size_t length = byte_length / 2;
    if (length > JS_STRING_LEN_MAX)
        return lk_own(ctx, string_throw_too_long(ctx));
    LkStringView view = string_view_of_utf16(characters, length);
    bool wide = string_bits_of(view) > 0xff;
    JSString *string = js_alloc_string(ctx, length, wide);
    if (!string)
        return LK_EMPTY;
    if (wide) {
        memcpy(str16(string), characters, length * 2);
    } else {
        for (size_t i = 0; i < length; i++)
            str8(string)[i] = string_unit(view, i);
        str8(string)[length] = 0;
    }
    return lk_own(ctx, JS_MKPTR(JS_TAG_STRING, string));
}

static LkValue string_handle_of_impl(JSContext *ctx, const LkStringImpl *impl)
{
    return lk_own(ctx, string_new_value(ctx, string_view_of_impl(impl)));
}

LkValue JSC__JSString__adopt(JSContext *ctx, LkStringImpl *string)
{
    LkValue result = string_handle_of_impl(ctx, string);
    lk_impl_deref(string);
    return result;
}

LkValue JSC__JSString__adoptShared(JSContext *ctx, LkStringImpl *string)
{
    return JSC__JSString__adopt(ctx, string);
}

LkValue JSC__JSString__createSharing(JSContext *ctx, const LkStringImpl *string)
{
    return string_handle_of_impl(ctx, string);
}

LkValue JSC__JSString__createFromCodeUnit(JSContext *ctx, uint16_t unit)
{
    return lk_own(ctx, js_new_string_char(ctx, unit));
}

LkValue JSC__JSString__singleLatin1Character(JSContext *ctx, uint8_t character)
{
    return lk_own(ctx, js_new_string_char(ctx, character));
}

LkValue JSC__JSString__cachedFor(JSContext *ctx, const LkStringImpl *string)
{
    StringState *state = string_state(JS_GetRuntime(ctx));
    JSString *cached = string_flat(state->cached);
    if (!cached || !string_views_equal(string_view_of_engine(cached), string_view_of_impl(string)))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(state->cached));
}

void JSC__JSString__cache(JSContext *ctx, LkValue string)
{
    StringState *state = string_state(JS_GetRuntime(ctx));
    JSValue previous = state->cached;
    state->cached = lk_dup(string);
    JS_FreeValue(ctx, previous);
}

LkValue JSC__JSString__createAtom(JSContext *ctx, const EncodedSlice *text)
{
    LkStringImpl *atom = JSC__Identifier__create(ctx, text);
    LkValue result = string_handle_of_impl(ctx, atom);
    if (result == LK_EMPTY)
        lk_impl_deref(atom);
    else
        string_pin_atom(atom);
    return result;
}

LkValue JSC__JSString__concat(JSContext *ctx, LkValue first, LkValue second, LkValue third)
{
    JSValue joined = JS_ConcatString(ctx, lk_dup(first), lk_dup(second));
    if (JS_IsException(joined))
        return LK_EMPTY;
    return lk_own(ctx, JS_ConcatString(ctx, joined, lk_dup(third)));
}

int32_t JSC__JSString__toInt32(LkValue string, JSContext *ctx)
{
    int32_t result = 0;
    if (JS_ToInt32(ctx, &result, lk_decode(string)) < 0)
        return 0;
    return result;
}

LkValue JSC__JSString__substringOfResolved(LkValue string, JSContext *ctx, uint32_t offset, uint32_t length)
{
    JSString *flat = string_resolve(ctx, string);
    if (!flat)
        return LK_EMPTY;
    return lk_own(ctx, js_sub_string(ctx, flat, offset, offset + length));
}

void JSC__JSString__substringsOfResolved(LkValue string, JSContext *ctx, const uint32_t (*ranges)[2], size_t count,
    LkValue *substrings)
{
    for (size_t i = 0; i < count; i++) {
        substrings[i] = JSC__JSString__substringOfResolved(string, ctx, ranges[i][0], ranges[i][1]);
        if (substrings[i] == LK_EMPTY)
            return;
    }
}

LkValue JSC__JSString__tryCreateUninitializedLatin1(JSContext *ctx, uint32_t length, uint8_t **characters)
{
    if (length > JS_STRING_LEN_MAX)
        return LK_EMPTY;
    JSString *string = js_alloc_string_rt(ctx->rt, length, 0);
    if (!string)
        return LK_EMPTY;
    str8(string)[length] = 0;
    *characters = str8(string);
    return lk_own(ctx, JS_MKPTR(JS_TAG_STRING, string));
}

LkValue JSC__JSValue__jsEmptyString(JSContext *ctx)
{
    return lk_own(ctx, js_empty_string(ctx->rt));
}

LkValue JSC__JSValue__toStringOrNull(LkValue value, JSContext *ctx)
{
    return string_of_value(ctx, value);
}

LkValue JSC__JSValue__toResolvedString(LkValue value, JSContext *ctx)
{
    LkValue string = string_of_value(ctx, value);
    if (string == LK_EMPTY || !string_resolve(ctx, string))
        return LK_EMPTY;
    return string;
}

LkValue JSC__JSValue__toAtomString(LkValue value, JSContext *ctx)
{
    LkValue string = JSC__JSValue__toResolvedString(value, ctx);
    if (string == LK_EMPTY)
        return LK_EMPTY;
    LkStringImpl *atom = string_atomize(string_view_of_engine(string_flat(lk_decode(string))));
    if (!atom) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    string_pin_atom(atom);
    return string;
}

LkValue JSC__JSValue__toUSVString(LkValue value, JSContext *ctx)
{
    LkValue string = JSC__JSValue__toResolvedString(value, ctx);
    if (string == LK_EMPTY)
        return LK_EMPTY;
    JSString *flat = string_flat(lk_decode(string));
    if (string_is_well_formed(string_view_of_engine(flat)))
        return string;
    JSString *copy = js_alloc_string(ctx, js_text_length(flat), 1);
    if (!copy)
        return LK_EMPTY;
    memcpy(str16(copy), str16(flat), (size_t)js_text_length(flat) * 2);
    string_replace_lone_surrogates(str16(copy), js_text_length(copy));
    return lk_own(ctx, JS_MKPTR(JS_TAG_STRING, copy));
}

LkStringImpl *JSC__JSValue__toStringImpl(LkValue value, JSContext *ctx)
{
    BunString result = lk_to_bun(ctx, lk_decode(value));
    switch (result.tag) {
    case LK_BUN_STRING_IMPL:
        return result.impl.wtf;
    case LK_BUN_STRING_EMPTY:
        return string_empty();
    case LK_BUN_STRING_OUT_OF_MEMORY:
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    default:
        return NULL;
    }
}

LkValue JSC__JSValue__toJSStringView(LkValue value, JSContext *ctx, BunString *view, LkValue *owner)
{
    LkValue string = string_of_value(ctx, value);
    JSString *flat = string == LK_EMPTY ? NULL : string_resolve(ctx, string);
    if (!flat)
        return LK_EMPTY;
    *view = string_bun_borrowing(flat);
    *owner = string_owned_handle(ctx, flat);
    return string;
}

bool JSC__JSValue__stringIncludes(LkValue value, JSContext *ctx, LkValue other)
{
    JSValue text = JS_ToString(ctx, lk_decode(value));
    if (JS_IsException(text))
        return false;
    JSValue search = JS_ToString(ctx, lk_decode(other));
    bool found = !JS_IsException(search) && string_indexof(JS_VALUE_GET_STRING(text), JS_VALUE_GET_STRING(search), 0) >= 0;
    JS_FreeValue(ctx, search);
    JS_FreeValue(ctx, text);
    return found;
}

static JSAtom string_property_key(JSContext *ctx, const BunString *key)
{
    JSValue text = string_new_from_bun(ctx, key);
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    return atom;
}

void JSC__JSValue__putBunString(LkValue target, JSContext *ctx, const BunString *key, LkValue value)
{
    JSAtom atom = string_property_key(ctx, key);
    if (atom == JS_ATOM_NULL)
        return;
    JS_DefinePropertyValue(ctx, lk_decode(target), atom, lk_dup(value), JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
}

static int string_upsert(JSContext *ctx, JSValueConst target, JSAtom key, LkValue value)
{
    JSPropertyDescriptor own;
    int exists = JS_GetOwnProperty(ctx, &own, target, key);
    if (exists < 0)
        return -1;
    if (!exists)
        return JS_DefinePropertyValue(ctx, target, key, lk_dup(value), JS_PROP_C_W_E);
    JSValue existing;
    if (!(own.flags & JS_PROP_GETSET))
        existing = js_dup(own.value);
    else if (JS_IsUndefined(own.getter))
        existing = JS_UNDEFINED;
    else
        existing = JS_Call(ctx, own.getter, target, 0, NULL);
    JS_FreeValue(ctx, own.value);
    JS_FreeValue(ctx, own.getter);
    JS_FreeValue(ctx, own.setter);
    if (JS_IsException(existing))
        return -1;
    if (JS_IsArray(existing)) {
        int64_t length;
        int status = JS_GetLength(ctx, existing, &length);
        if (status >= 0)
            status = JS_DefinePropertyValueInt64(ctx, existing, length, lk_dup(value), JS_PROP_C_W_E);
        JS_FreeValue(ctx, existing);
        return status;
    }
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array)) {
        JS_FreeValue(ctx, existing);
        return -1;
    }
    if (JS_DefinePropertyValueUint32(ctx, array, 0, existing, JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueUint32(ctx, array, 1, lk_dup(value), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, array);
        return -1;
    }
    return JS_DefinePropertyValue(ctx, target, key, array, JS_PROP_C_W_E);
}

LkValue JSC__JSValue__upsertBunStringArray(LkValue target, JSContext *ctx, const BunString *key, LkValue value)
{
    JSValue object = lk_decode(target);
    if (!JS_IsObject(object)) {
        JS_ThrowTypeError(ctx, "Target must be an object");
        return LK_EMPTY;
    }
    JSAtom atom = string_property_key(ctx, key);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    int status = string_upsert(ctx, object, atom, value);
    JS_FreeAtom(ctx, atom);
    return status < 0 ? LK_EMPTY : LK_UNDEFINED;
}

typedef struct StringBuilder {
    void *characters;
    uint32_t length;
    uint32_t capacity;
    bool is_16_bit;
    bool overflowed;
} StringBuilder;

_Static_assert(sizeof(StringBuilder) == 24 && _Alignof(StringBuilder) == 8, "the layout in src/jsc/StringBuilder.rs");

static bool string_builder_reserve(StringBuilder *builder, size_t additional, bool wide)
{
    if (builder->overflowed)
        return false;
    if (additional > JS_STRING_LEN_MAX - builder->length) {
        builder->overflowed = true;
        return false;
    }
    size_t needed = builder->length + additional;
    bool widen = wide && !builder->is_16_bit;
    if (needed <= builder->capacity && !widen)
        return true;
    size_t capacity = builder->capacity ? builder->capacity : 16;
    while (capacity < needed)
        capacity *= 2;
    void *characters = realloc(builder->characters, capacity << (builder->is_16_bit || wide));
    if (!characters) {
        builder->overflowed = true;
        return false;
    }
    if (widen)
        for (size_t i = builder->length; i-- > 0;)
            ((uint16_t *)characters)[i] = ((uint8_t *)characters)[i];
    builder->characters = characters;
    builder->capacity = capacity;
    builder->is_16_bit |= wide;
    return true;
}

static void string_builder_append(StringBuilder *builder, LkStringView view)
{
    if (!view.length || !string_builder_reserve(builder, view.length, view.is_16_bit))
        return;
    if (builder->is_16_bit == view.is_16_bit) {
        memcpy((uint8_t *)builder->characters + ((size_t)builder->length << view.is_16_bit), view.characters,
            view.length << view.is_16_bit);
    } else {
        for (size_t i = 0; i < view.length; i++)
            ((uint16_t *)builder->characters)[builder->length + i] = string_unit(view, i);
    }
    builder->length += view.length;
}

void StringBuilder__init(StringBuilder *builder)
{
    *builder = (StringBuilder){ 0 };
}

void StringBuilder__deinit(StringBuilder *builder)
{
    free(builder->characters);
    *builder = (StringBuilder){ 0 };
}

void StringBuilder__appendLatin1(StringBuilder *builder, const uint8_t *characters, size_t length)
{
    string_builder_append(builder, string_view_of_latin1(characters, length));
}

void StringBuilder__appendDouble(StringBuilder *builder, double number)
{
    char text[128];
    JSDTOATempMem memory;
    int length = js_dtoa(text, number, 10, 0, JS_DTOA_FORMAT_FREE, &memory);
    string_builder_append(builder, string_view_of_latin1(text, length));
}

void StringBuilder__appendInt(StringBuilder *builder, int32_t number)
{
    char text[32];
    string_builder_append(builder, string_view_of_latin1(text, i32toa(text, number)));
}

void StringBuilder__appendUsize(StringBuilder *builder, size_t number)
{
    char text[32];
    string_builder_append(builder, string_view_of_latin1(text, u64toa(text, number)));
}

void StringBuilder__appendString(StringBuilder *builder, const BunString *string)
{
    if (builder->overflowed)
        return;
    if (string->tag == LK_BUN_STRING_IMPL) {
        string_builder_append(builder, string_view_of_impl(string->impl.wtf));
    } else if (string->tag == LK_BUN_STRING_SLICE || string->tag == LK_BUN_STRING_STATIC) {
        if (!string_slice_is_utf8(string->impl.encoded)) {
            string_builder_append(builder, string_view_of_slice(string->impl.encoded));
            return;
        }
        size_t length;
        uint16_t *units = string_decode_slice(string->impl.encoded, &length);
        if (!units) {
            builder->overflowed = true;
            return;
        }
        string_builder_append(builder, string_view_of_utf16(units, length));
        free(units);
    }
}

void StringBuilder__appendLChar(StringBuilder *builder, uint8_t character)
{
    string_builder_append(builder, string_view_of_latin1(&character, 1));
}

void StringBuilder__appendUChar(StringBuilder *builder, uint16_t unit)
{
    uint8_t narrow = unit;
    if (unit <= 0xff)
        string_builder_append(builder, string_view_of_latin1(&narrow, 1));
    else
        string_builder_append(builder, string_view_of_utf16(&unit, 1));
}

void StringBuilder__ensureUnusedCapacity(StringBuilder *builder, size_t additional)
{
    string_builder_reserve(builder, additional, false);
}

LkValue StringBuilder__toString(StringBuilder *builder, JSContext *ctx)
{
    if (builder->overflowed) {
        JS_ThrowStringTooLong(ctx);
        return LK_EMPTY;
    }
    LkStringView view = { .characters = builder->characters, .length = builder->length, .is_16_bit = builder->is_16_bit };
    return lk_own(ctx, string_new_value(ctx, view));
}
