/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The new core's part of engine/core/texts.c, compiled in its place: texts for the library and the host on jsc/runtime/JSString.c. Every text has the tag JS_TAG_STRING, a rope too: it becomes
/// plain in its own cell when somebody asks for letters (texts_make.c, js_view_of_text). A text put together is a rope of JavaScriptCore; nothing grows in place.

/// JavaScriptCore's words are the same as for lack of memory.
JSValue JSString_throwTooLong(JSContext *ctx) { return JS_ThrowStringTooLong(ctx); }

static inline JSValue js_empty_string(JSRuntime *rt) { return JSValue_fromCell(js_held_text(rt, rt->texts.smallStrings.emptyString)); }

/// `buf` holds letters of 8 bits, no UTF-8.
static JSValue js_new_string8_len(JSContext *ctx, const char *buf, int len)
{
    if (len <= 1)
        return js_text_value(ctx, len ? jsSingleCharacterString(ctx->rt, (uint8_t)*buf) : ctx->rt->texts.smallStrings.emptyString);
    JSString *text = js_alloc_string(ctx, len, 0);
    if (!text)
        return JS_EXCEPTION;
    memcpy(str8(text), buf, len);
    return JSValue_fromCell(text);
}
static inline JSValue js_new_string8(JSContext *ctx, const char *str) { return js_new_string8_len(ctx, str, strlen(str)); }

/// Always 16 bits wide and always a new one: callers write into it.
static JSValue js_new_string16_len(JSContext *ctx, const uint16_t *buf, int len)
{
    JSString *text = js_alloc_string(ctx, len, 1);
    if (!text)
        return JS_EXCEPTION;
    memcpy(str16(text), buf, (size_t)len * 2);
    return JSValue_fromCell(text);
}

static JSValue js_new_string_char(JSContext *ctx, uint16_t c)
{
    JSString *text = jsSingleCharacterString(ctx->rt, c);
    return text ? js_text_value(ctx, text) : JS_ThrowOutOfMemory(ctx);
}

static JSValue js_sub_string(JSContext *ctx, JSString *p, int start, int end)
{
    if (end <= start)
        return js_empty_string(ctx->rt);
    return js_text_value(ctx, jsSubstring(ctx, p, start, end - start));
}

/// All functions of a buffer may be called after one of them has failed; string_buffer_end() then gives JS_EXCEPTION. The letters lie in a block of their own, which becomes that of the text.
typedef struct StringBuffer {
    JSContext *ctx;
    void *letters;
    int len;
    int size;
    int is_wide_char;
    int error_status;
} StringBuffer;
/// So few bytes are copied into the block of the StringImpl.
enum { StringBuffer_mostBytesCopied = 256 };

static void string_buffer_free(StringBuffer *s)
{
    StringLetters_free(s->letters);
    s->letters = NULL;
}
static int string_buffer_set_error(StringBuffer *s)
{
    string_buffer_free(s);
    s->size = 0;
    s->len = 0;
    return s->error_status = -1;
}

static int string_buffer_init2(JSContext *ctx, StringBuffer *s, int size, int is_wide)
{
    *s = (StringBuffer){ .ctx = ctx, .size = size, .is_wide_char = is_wide };
    if (!size)
        return 0;
    if (unlikely(size >= JS_LONG_TEXT) && js_poll_long_text(ctx, size))
        return string_buffer_set_error(s);
    s->letters = StringLetters_reallocate(NULL, size, !is_wide);
    if (likely(s->letters))
        return 0;
    JS_ThrowOutOfMemory(ctx);
    return string_buffer_set_error(s);
}
static inline int string_buffer_init(JSContext *ctx, StringBuffer *s, int size) { return string_buffer_init2(ctx, s, size, 0); }

/// Room for `size` letters of the width that `c` asks for.
static no_inline int string_buffer_realloc(StringBuffer *s, int64_t new_len, int c)
{
    if (s->error_status)
        return -1;
    if (new_len > JS_STRING_LEN_MAX) {
        JS_ThrowStringTooLong(s->ctx);
        return string_buffer_set_error(s);
    }
    int size = new_len <= s->size ? s->size : (int)min_int64(max_int64(new_len, (int64_t)s->size * 3 / 2), JS_STRING_LEN_MAX);
    bool widens = !s->is_wide_char && c >= 0x100;
    void *letters = StringLetters_reallocate(s->letters, size, !(s->is_wide_char || widens));
    if (!letters) {
        JS_ThrowOutOfMemory(s->ctx);
        return string_buffer_set_error(s);
    }
    if (widens) {
        const uint8_t *narrow = letters;
        uint16_t *wide = letters;
        for (int i = s->len; i-- > 0;)
            wide[i] = narrow[i];
        s->is_wide_char = 1;
    }
    s->letters = letters;
    s->size = size;
    return 0;
}

static no_inline int string_buffer_putc16_slow(StringBuffer *s, uint32_t c)
{
    if (string_buffer_realloc(s, (int64_t)s->len + 1, c))
        return -1;
    if (s->is_wide_char)
        ((uint16_t *)s->letters)[s->len++] = c;
    else
        ((uint8_t *)s->letters)[s->len++] = c;
    return 0;
}
/// 0 <= c <= 0xffff
static inline int string_buffer_putc16(StringBuffer *s, uint32_t c)
{
    if (likely(s->len < s->size)) {
        if (s->is_wide_char) {
            ((uint16_t *)s->letters)[s->len++] = c;
            return 0;
        }
        if (likely(c < 0x100)) {
            ((uint8_t *)s->letters)[s->len++] = c;
            return 0;
        }
    }
    return string_buffer_putc16_slow(s, c);
}
static inline int string_buffer_putc8(StringBuffer *s, uint32_t c) { return string_buffer_putc16(s, c); }
/// 0 <= c <= 0x10ffff
static int string_buffer_putc(StringBuffer *s, uint32_t c)
{
    if (likely(c < 0x10000))
        return string_buffer_putc16(s, c);
    return string_buffer_putc16(s, get_hi_surrogate(c)) || string_buffer_putc16(s, get_lo_surrogate(c)) ? -1 : 0;
}

static inline uint16_t js_text_char_at(const JSString *p, uint32_t idx)
{
    if (unlikely(p->cell.type == StringType && JSString_isNonSubstringRope(p))) {
        int32_t c = JSString_tryGetCharAt(p, idx);
        if (c >= 0)
            return (uint16_t)c;
        if (JSString_tryResolve(HeapCell_vm(p), (JSString *)(uintptr_t)p))
            return StringView_at(StringImpl_view(JSString_valueInternal(p)), idx);
        return StringView_at(js_rope_leaf_at(p, idx), 0);
    }
    return StringView_at(js_view_of_text(p), idx);
}

static int string_getc(JSString *p, int *pidx)
{
    int i = *pidx, c = js_text_char_at(p, (uint32_t)i++);
    if (unlikely(is_hi_surrogate(c)) && i < (int)js_text_length(p)) {
        int c2 = js_text_char_at(p, (uint32_t)i);
        if (is_lo_surrogate(c2)) {
            c = from_surrogate(c, c2);
            i++;
        }
    }
    *pidx = i;
    return c;
}

static int string_buffer_write8(StringBuffer *s, const uint8_t *p, int len)
{
    if (len <= 0)
        return s->error_status;
    if ((int64_t)s->len + len > s->size && string_buffer_realloc(s, (int64_t)s->len + len, 0))
        return -1;
    if (s->is_wide_char) {
        uint16_t *to = (uint16_t *)s->letters + s->len;
        for (int i = 0; i < len; i++)
            to[i] = p[i];
    } else {
        memcpy((uint8_t *)s->letters + s->len, p, len);
    }
    s->len += len;
    return 0;
}

static int string_buffer_write16(StringBuffer *s, const uint16_t *p, int len)
{
    if (len <= 0)
        return s->error_status;
    int c = 0;
    if (!s->is_wide_char)
        for (int i = 0; i < len; i++)
            c |= p[i];
    if (((int64_t)s->len + len > s->size || (!s->is_wide_char && c >= 0x100)) && string_buffer_realloc(s, (int64_t)s->len + len, c))
        return -1;
    if (s->is_wide_char) {
        memcpy((uint16_t *)s->letters + s->len, p, (size_t)len * 2);
    } else {
        uint8_t *to = (uint8_t *)s->letters + s->len;
        for (int i = 0; i < len; i++)
            to[i] = p[i];
    }
    s->len += len;
    return 0;
}
static int string_buffer_puts8(StringBuffer *s, const char *str) { return string_buffer_write8(s, (const uint8_t *)str, strlen(str)); }

extern bool JSString_resolveToBuffer(JSGlobalObject *ctx, const JSString *s, void *buffer, bool is8Bit);

static int string_buffer_concat(StringBuffer *s, JSString *p, uint32_t from, uint32_t to)
{
    if (s->error_status)
        return -1;
    if (to <= from)
        return 0;
    if (p->cell.type == StringType && JSString_isNonSubstringRope(p) && !from && to == JSString_length(p)) {
        uint32_t len = to;
        bool wide = !JSString_is8Bit(p);
        if (((int64_t)s->len + len > s->size || (!s->is_wide_char && wide)) && string_buffer_realloc(s, (int64_t)s->len + len, wide ? 0x100 : 0))
            return -1;
        void *dst = s->is_wide_char ? (void *)((uint16_t *)s->letters + s->len) : (void *)((uint8_t *)s->letters + s->len);
        if (!JSString_resolveToBuffer(s->ctx, p, dst, !s->is_wide_char))
            return string_buffer_set_error(s);
        s->len += (int)len;
        ensureStillAlive(p);
        return 0;
    }
    if (!js_text_letters(s->ctx, p))
        return string_buffer_set_error(s);
    StringView v = StringView_substring(js_view_of_text(p), from, to - from);
    int result = v.is8Bit ? string_buffer_write8(s, v.data, v.length) : string_buffer_write16(s, v.data, v.length);
    ensureStillAlive(p);
    return result;
}

static int string_buffer_concat_value(StringBuffer *s, JSValueConst v)
{
    if (s->error_status)
        return -1;
    if (JS_VALUE_GET_TAG(v) == JS_TAG_STRING) {
        JSString *p = JS_VALUE_GET_STRING(v);
        return string_buffer_concat(s, p, 0, JSString_length(p));
    }
    JSValue str = JS_ToString(s->ctx, v);
    if (JS_IsException(str))
        return string_buffer_set_error(s);
    JSString *p = JS_VALUE_GET_STRING(str);
    int result = string_buffer_concat(s, p, 0, JSString_length(p));
    JS_FreeValue(s->ctx, str);
    return result;
}

static int string_buffer_concat_value_free(StringBuffer *s, JSValue v)
{
    if (s->error_status) {
        JS_FreeValue(s->ctx, v);
        return -1;
    }
    if (JS_VALUE_GET_TAG(v) != JS_TAG_STRING) {
        v = JS_ToStringFree(s->ctx, v);
        if (JS_IsException(v))
            return string_buffer_set_error(s);
    }
    JSString *p = JS_VALUE_GET_STRING(v);
    int result = string_buffer_concat(s, p, 0, JSString_length(p));
    JS_FreeValue(s->ctx, v);
    return result;
}

static int string_buffer_fill(StringBuffer *s, int c, int count)
{
    if (count <= 0)
        return 0;
    if (((int64_t)s->len + count > s->size || (!s->is_wide_char && c >= 0x100)) && string_buffer_realloc(s, (int64_t)s->len + count, c))
        return -1;
    if (s->is_wide_char) {
        uint16_t *to = (uint16_t *)s->letters + s->len;
        for (int i = 0; i < count; i++)
            to[i] = c;
    } else {
        memset((uint8_t *)s->letters + s->len, c, count);
    }
    s->len += count;
    return 0;
}

static JSValue string_buffer_end(StringBuffer *s)
{
    JSContext *ctx = s->ctx;
    StringImpl *impl;
    if (s->error_status)
        return JS_EXCEPTION;
    if (!s->len) {
        string_buffer_free(s);
        return js_empty_string(ctx->rt);
    }
    if (((size_t)s->len << s->is_wide_char) <= StringBuffer_mostBytesCopied) {
        impl = s->is_wide_char ? StringImpl_create16(s->letters, s->len) : StringImpl_create8(s->letters, s->len);
        string_buffer_free(s);
    } else {
        void *letters = s->len < s->size ? StringLetters_reallocate(s->letters, s->len, !s->is_wide_char) : NULL;
        impl = StringImpl_adopt(letters ? letters : s->letters, s->len, !s->is_wide_char);
        s->letters = NULL;
    }
    return js_text_value(ctx, jsStringOrThrow(ctx, impl));
}

static JSValue js_new_string_scanned(JSContext *ctx, const char *buf, size_t buf_len, int kind, size_t len)
{
    if (unlikely(len > JS_STRING_LEN_MAX))
        return JS_ThrowStringTooLong(ctx);
    if (kind == UTF8_PLAIN_ASCII)
        return js_new_string8_len(ctx, buf, len);
    JSString *text = js_alloc_string(ctx, len, kind != UTF8_NON_ASCII);
    if (unlikely(!text))
        return JS_EXCEPTION;
    if (kind == UTF8_NON_ASCII)
        utf8_decode_buf8(str8(text), len + 1, buf, buf_len);
    else
        utf8_decode_buf16(str16(text), len, buf, buf_len);
    return JSValue_fromCell(text);
}

/// From UTF-8.
JSValue JS_NewStringLen(JSContext *ctx, const char *buf, size_t buf_len)
{
    size_t len;
    if (unlikely(!buf_len))
        return js_empty_string(ctx->rt);
    int kind = utf8_scan(buf, buf_len, &len);
    return js_new_string_scanned(ctx, buf, buf_len, kind, len);
}

JSValue JS_NewStringUTF16(JSContext *ctx, const uint16_t *buf, size_t len)
{
    if (unlikely(!len))
        return js_empty_string(ctx->rt);
    if (unlikely(len > JS_STRING_LEN_MAX))
        return JS_ThrowStringTooLong(ctx);
    return js_new_string16_len(ctx, buf, len);
}

static JSValue js_wrap_text(JSContext *ctx, const char *str1, JSString *p, const char *str3)
{
    StringBuffer b;
    size_t len1 = strlen(str1), len3 = strlen(str3);
    uint32_t len2 = js_text_length(p);
    if (len1 > JS_STRING_LEN_MAX || len3 > JS_STRING_LEN_MAX || (uint64_t)len1 + len2 + len3 > JS_STRING_LEN_MAX)
        return JS_ThrowStringTooLong(ctx);
    if (string_buffer_init2(ctx, &b, (int)(len1 + len2 + len3), len2 && js_text_is_wide(p)))
        return JS_EXCEPTION;
    string_buffer_write8(&b, (const uint8_t *)str1, (int)len1);
    string_buffer_concat(&b, p, 0, len2);
    string_buffer_write8(&b, (const uint8_t *)str3, (int)len3);
    return string_buffer_end(&b);
}

static JSValue JS_ConcatString3(JSContext *ctx, const char *str1, JSValue str2, const char *str3)
{
    if (unlikely(JS_VALUE_GET_TAG(str2) != JS_TAG_STRING)) {
        str2 = JS_ToStringFree(ctx, str2);
        if (JS_IsException(str2))
            return JS_EXCEPTION;
    }
    JSValue result = js_wrap_text(ctx, str1, JS_VALUE_GET_STRING(str2), str3);
    JS_FreeValue(ctx, str2);
    return result;
}

/// `str` may be ASCII or UTF-8.
JSValue JS_NewAtomString(JSContext *ctx, const char *str)
{
    JSAtom atom = JS_NewAtom(ctx, str);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue text = JS_AtomToString(ctx, atom);
    JS_FreeAtom(ctx, atom);
    return text;
}

/// An error whose text cannot be made, because another exception waits, gives its message.
static JSValue js_force_tostring(JSContext *ctx, JSValueConst val1)
{
    if (JS_VALUE_GET_TAG(val1) == JS_TAG_STRING)
        return js_dup(val1);
    JSValue val = JS_ToString(ctx, val1);
    if (!JS_IsException(val))
        return val;
    if (JS_VALUE_GET_TAG(val1) != JS_TAG_OBJECT || JS_GetClassID(val1) != JS_CLASS_ERROR)
        return JS_EXCEPTION;
    val = JS_GetProperty(ctx, val1, JS_ATOM_message);
    if (JS_VALUE_GET_TAG(val) == JS_TAG_STRING)
        return val;
    JS_FreeValue(ctx, val);
    return JS_EXCEPTION;
}

enum { StringImpl_flagIsTerminated = 1 << 6 };

/// The letters lie in a StringImpl of their own, which the pointer finds again: StringImpl_ofInternalLetters().
/// `cesu8`: a letter above U+FFFF as its two surrogates.
const char *JS_ToCStringLen2(JSContext *ctx, size_t *plen, JSValueConst val1, bool cesu8)
{
    if (plen)
        *plen = 0;
    JSValue val = js_force_tostring(ctx, val1);
    if (JS_IsException(val))
        return NULL;
    JSString *text = JS_VALUE_GET_STRING(val);
    if (!js_text_letters(ctx, text)) {
        JS_FreeValue(ctx, val);
        return NULL;
    }
    StringView v = js_view_of_text(text);
    js_count_steps(ctx->rt, js_steps_of_letters(v.length));
    uint64_t bytes = v.length;
    const uint8_t *narrow = v.data;
    const uint16_t *wide = v.data;
    if (v.is8Bit) {
        for (uint32_t i = 0; i < v.length; i++)
            bytes += narrow[i] >> 7;
        StringImpl *own = JSString_tryGetValueImpl(text);
        if (bytes == v.length && own && StringImpl_hasInternalLetters(own) &&
            (__atomic_load_n(&own->hashAndFlags, __ATOMIC_RELAXED) & (StringImpl_flagIsSymbol | StringImpl_flagIsTerminated)) == StringImpl_flagIsTerminated) {
            StringImpl_ref(own);
            JS_FreeValue(ctx, val);
            if (plen)
                *plen = v.length;
            return own->data;
        }
    } else if ((uint64_t)v.length * 3 <= JS_STRING_LEN_MAX) {
        bytes *= 3;
    } else {
        bytes = 0;
        for (uint32_t i = 0; i < v.length;) {
            uint32_t c = wide[i++];
            if (!cesu8 && is_hi_surrogate(c) && i < v.length && is_lo_surrogate(wide[i])) {
                i++;
                bytes += 4;
            } else {
                bytes += 1 + (c >= 0x80) + (c >= 0x800);
            }
        }
    }
    void *room = NULL;
    StringImpl *impl = bytes <= JS_STRING_LEN_MAX ? StringImpl_tryCreateTerminated((uint32_t)bytes, true, &room) : NULL;
    if (!impl) {
        JS_FreeValue(ctx, val);
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    uint8_t *to = room;
    if (v.is8Bit && bytes == v.length) {
        memcpy(to, narrow, bytes);
        to += bytes;
    } else if (v.is8Bit) {
        for (uint32_t i = 0; i < v.length; i++) {
            if (narrow[i] >> 7)
                *to++ = narrow[i] >> 6 | 0xc0;
            *to++ = narrow[i] >> 7 ? (narrow[i] & 0x3f) | 0x80 : narrow[i];
        }
    } else {
        for (uint32_t i = 0; i < v.length;) {
            uint32_t c = wide[i++];
            if (!cesu8 && is_hi_surrogate(c) && i < v.length && is_lo_surrogate(wide[i]))
                c = from_surrogate(c, wide[i++]);
            to += utf8_encode(to, c);
        }
    }
    uint32_t length = (uint32_t)(to - (uint8_t *)room);
    if (length != bytes)
        impl = StringImpl_shrink(impl, length);
    JS_FreeValue(ctx, val);
    if (plen)
        *plen = length;
    return impl->data;
}

static void copy_str16(uint16_t *dst, JSString *p, int offset, int len) { StringView_getCharacters16(StringView_substring(js_view_of_text(p), offset, len), dst); }

/// The letters of a wide text are its own, held by a count.
const uint16_t *JS_ToCStringLenUTF16(JSContext *ctx, size_t *plen, JSValueConst val1)
{
    if (plen)
        *plen = 0;
    JSValue val = js_force_tostring(ctx, val1);
    if (JS_IsException(val))
        return NULL;
    JSString *text = JS_VALUE_GET_STRING(val);
    StringImpl *impl = NULL;
    if (JSString_isSubstring(text) || (JSString_isNonSubstringRope(text) && JSString_is8Bit(text))) {
        void *room;
        impl = StringImpl_tryCreateTerminated(JSString_length(text), false, &room);
        if (!impl)
            JS_ThrowOutOfMemory(ctx);
        else if (!JSString_resolveToBuffer(ctx, text, room, false)) {
            StringImpl_deref(ctx->rt, impl);
            impl = NULL;
        }
    } else {
        impl = JSString_value(ctx, text);
        if (impl && !StringImpl_is8Bit(impl) && StringImpl_hasInternalLetters(impl)) {
            StringImpl_ref(impl);
        } else if (impl) {
            void *room;
            StringImpl *copy = StringImpl_tryCreateTerminated(impl->length, false, &room);
            if (copy)
                copy_str16(room, text, 0, impl->length);
            else
                JS_ThrowOutOfMemory(ctx);
            impl = copy;
        }
    }
    JS_FreeValue(ctx, val);
    if (!impl)
        return NULL;
    if (plen)
        *plen = impl->length;
    return impl->data;
}

static void js_free_cstring(JSRuntime *rt, const void *ptr)
{
    if (ptr)
        StringImpl_deref(rt, StringImpl_ofInternalLetters(ptr));
}
void JS_FreeCString(JSContext *ctx, const char *ptr) { js_free_cstring(ctx->rt, ptr); }
void JS_FreeCStringRT(JSRuntime *rt, const char *ptr) { js_free_cstring(rt, ptr); }
void JS_FreeCStringUTF16(JSContext *ctx, const uint16_t *ptr) { js_free_cstring(ctx->rt, ptr); }
void JS_FreeCStringRT_UTF16(JSRuntime *rt, const uint16_t *ptr) { js_free_cstring(rt, ptr); }

static int js_compare_rope_segments(const JSString *p1, const JSString *p2, uint32_t limit)
{
    uint32_t pos = 0;
    while (pos < limit) {
        StringView v1 = p1->cell.type == StringType && JSString_isNonSubstringRope(p1) ? js_rope_leaf_at(p1, pos) : StringView_substring(js_view_of_text(p1), pos, js_text_length(p1) - pos);
        StringView v2 = p2->cell.type == StringType && JSString_isNonSubstringRope(p2) ? js_rope_leaf_at(p2, pos) : StringView_substring(js_view_of_text(p2), pos, js_text_length(p2) - pos);
        uint32_t chunk = limit - pos;
        if (v1.length < chunk)
            chunk = v1.length;
        if (v2.length < chunk)
            chunk = v2.length;
        int diff = StringView_compare(StringView_substring(v1, 0, chunk), StringView_substring(v2, 0, chunk));
        if (diff)
            return diff;
        pos += chunk;
    }
    return 0;
}

static int js_string_memcmp(JSString *p1, JSString *p2, int len)
{
    if (p1 == p2 || len <= 0)
        return 0;
    uint32_t n = (uint32_t)len;
    if (p1->cell.type == StringType && p2->cell.type == StringType && n == JSString_length(p1) && n == JSString_length(p2) &&
        JSString_isDefinitelyAtom(p1) && JSString_isDefinitelyAtom(p2) && JSString_valueInternal(p1) == JSString_valueInternal(p2))
        return 0;
    VM *vm = HeapCell_vm(&p1->cell);
    int result;
    if ((p1->cell.type == StringType && JSString_isNonSubstringRope(p1) && !JSString_tryResolve(vm, p1)) ||
        (p2->cell.type == StringType && JSString_isNonSubstringRope(p2) && !JSString_tryResolve(vm, p2)))
        result = js_compare_rope_segments(p1, p2, n);
    else
        result = StringView_compare(StringView_substring(js_view_of_text(p1), 0, n), StringView_substring(js_view_of_text(p2), 0, n));
    ensureStillAlive(p1);
    ensureStillAlive(p2);
    return result;
}
static bool js_string_eq(JSString *p1, JSString *p2) { return JSCell_sameText(&p1->cell, &p2->cell); }
static int js_string_compare(JSString *p1, JSString *p2)
{
    if (p1 == p2)
        return 0;
    uint32_t len1 = js_text_length(p1), len2 = js_text_length(p2);
    uint32_t minLen = len1 < len2 ? len1 : len2;
    int diff = js_string_memcmp(p1, p2, (int)minLen);
    if (diff)
        return diff;
    return len1 < len2 ? -1 : len1 > len2 ? 1 : 0;
}

static inline bool tag_is_string(int tag) { return tag == JS_TAG_STRING; }
static uint32_t string_rope_get_len(JSValueConst val) { return JSString_length(JS_VALUE_GET_STRING(val)); }
static __maybe_unused int string_rope_get(JSValueConst val, uint32_t idx) { return string_get(JS_VALUE_GET_STRING(val), idx); }

/// The pieces of a text, one after the other: here always one.
typedef struct JSStringRopeIter { JSString *next; } JSStringRopeIter;
static __maybe_unused void string_rope_iter_init(JSStringRopeIter *s, JSValueConst val) { s->next = JS_VALUE_GET_STRING(val); }
static __maybe_unused JSString *string_rope_iter_next(JSStringRopeIter *s)
{
    JSString *next = s->next;
    s->next = NULL;
    return next;
}

static int js_string_rope_compare(JSValueConst op1, JSValueConst op2, bool eq_only)
{
    JSString *p1 = JS_VALUE_GET_STRING(op1), *p2 = JS_VALUE_GET_STRING(op2);
    return eq_only ? !js_string_eq(p1, p2) : js_string_compare(p1, p2);
}

/// The same text, plain.
static __maybe_unused JSValue js_linearize_string_rope(JSContext *ctx, JSValueConst rope) { return JSString_value(ctx, JS_VALUE_GET_STRING(rope)) ? js_dup(rope) : JS_EXCEPTION; }

/// Both operands become texts and are let go of. JS_EXCEPTION as an operand gives JS_EXCEPTION.
static JSValue JS_ConcatString(JSContext *ctx, JSValue op1, JSValue op2)
{
    if (unlikely(!tag_is_string(JS_VALUE_GET_TAG(op1))))
        op1 = JS_IsException(op1) ? op1 : JS_ToStringFree(ctx, op1);
    if (JS_IsException(op1)) {
        JS_FreeValue(ctx, op2);
        return JS_EXCEPTION;
    }
    if (unlikely(!tag_is_string(JS_VALUE_GET_TAG(op2))))
        op2 = JS_IsException(op2) ? op2 : JS_ToStringFree(ctx, op2);
    if (JS_IsException(op2)) {
        JS_FreeValue(ctx, op1);
        return JS_EXCEPTION;
    }
    JSValue result = js_text_value(ctx, jsString2(ctx, JS_VALUE_GET_STRING(op1), JS_VALUE_GET_STRING(op2)));
    JS_FreeValue(ctx, op1);
    JS_FreeValue(ctx, op2);
    return result;
}
