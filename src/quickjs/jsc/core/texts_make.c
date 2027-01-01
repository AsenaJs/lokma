/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The new core's part of engine/core/texts_make.c, compiled in its place: births of texts for the library of quickjs-ng, on jsc/runtime/JSString.c. What a function promises is what today's file
/// promises: who makes a text holds it once (a protection), and the letters of a new one may be written until somebody else sees it.
#include "JSString.h"

static void js_free_string(JSRuntime *rt, JSString *str) { Heap_unprotectCell(rt, &str->cell); }

/// Protected for the caller; NULL as `s` gives NULL.
static inline JSString *js_held_text(JSRuntime *rt, JSString *s)
{
    if (likely(s))
        Heap_protectCell(rt, &s->cell);
    return s;
}
static inline JSValue js_text_value(JSContext *ctx, JSString *s) { return likely(s) ? JSValue_fromCell(js_held_text(ctx->rt, s)) : JS_EXCEPTION; }

static JSString *js_alloc_string_rt(JSRuntime *rt, int max_len, int is_wide_char)
{
    void *letters;
    StringImpl *impl = StringImpl_tryCreateTerminated(max_len, !is_wide_char, &letters);
    return impl ? js_held_text(rt, JSString_create(rt, impl)) : NULL;
}

static no_inline __exception int js_count_work(JSContext *ctx, uint64_t work);

/// Counts `work` steps of a built-in function, each about as long as a turn of a loop in a script, and asks the host when it is time. A function that goes over memory which is there in one pass
/// says so before it, so that many such calls are stopped between two of them. Little work is not counted: the call itself is.
static inline __exception int js_poll_work(JSContext *ctx, uint64_t work) { return unlikely(work >= 16) ? js_count_work(ctx, work) : 0; }

static inline void js_count_quietly(JSContext *ctx, uint32_t work);

/// From this length on the making of a text counts as work of the script that asks for it (js_poll_work).
#define JS_LONG_TEXT 4096

static no_inline __attribute__((cold)) __exception int js_poll_long_text(JSContext *ctx, int max_len)
{
    return ctx->rt->fields.topCallFrame ? js_poll_work(ctx, max_len / 16) : 0;
}

static no_inline __attribute__((cold)) JSString *js_alloc_long_string(JSContext *ctx, int max_len, int is_wide_char)
{
    if (js_poll_long_text(ctx, max_len))
        return NULL;
    JSString *s = js_alloc_string_rt(ctx->rt, max_len, is_wide_char);
    if (!s)
        JS_ThrowOutOfMemory(ctx);
    return s;
}

static JSString *js_alloc_string(JSContext *ctx, int max_len, int is_wide_char)
{
    if (unlikely(max_len >= JS_LONG_TEXT))
        return js_alloc_long_string(ctx, max_len, is_wide_char);
    JSString *s = js_alloc_string_rt(ctx->rt, max_len, is_wide_char);
    if (unlikely(!s))
        JS_ThrowOutOfMemory(ctx);
    return s;
}

/// The letters of a cell that a value of the library names: of a text, which becomes plain if it is a rope, and of a symbol those of its description. They stay as long as the cell is held and
/// nobody makes a name of the text: whoever runs a script in between asks again.
static no_inline __attribute__((cold)) void js_resolve_text(JSString *s)
{
    if (!JSString_tryResolve(HeapCell_vm(s), s))
        crashBecauseMemoryIsExhausted("a text");
}
static inline StringView js_view_of_text(const JSString *s)
{
    if (unlikely(s->cell.type == SymbolType))
        return StringImpl_view(((const Symbol *)(const void *)s)->symbolImpl);
    if (unlikely(JSString_isRope(s))) {
        const JSRopeString *r = (const JSRopeString *)s;
        if (JSString_isSubstring(s))
            return StringView_substring(StringImpl_view(JSString_valueInternal(JSRopeString_substringBase(r))), JSRopeString_substringOffset(r), r->length);
        js_resolve_text((JSString *)(uintptr_t)s);
    }
    return StringImpl_view(JSString_valueInternal(s));
}
static inline void *strv(JSString *p) { return (void *)(uintptr_t)js_view_of_text(p).data; }
static inline uint8_t *str8(JSString *p) { return strv(p); }
static inline uint16_t *str16(JSString *p) { return strv(p); }
static inline int string_get(JSString *p, int idx)
{
    if (unlikely(p->cell.type == StringType && JSString_isNonSubstringRope(p))) {
        int32_t c = JSString_tryGetCharAt(p, (uint32_t)idx);
        if (c >= 0)
            return c;
    }
    return StringView_at(js_view_of_text(p), idx);
}

/// The doors for texts (borders/doors.h).
static inline uint32_t js_text_length(const JSString *s)
{
    return unlikely(s->cell.type == SymbolType) ? ((const Symbol *)(const void *)s)->symbolImpl->length : JSString_length(s);
}
/// Of a symbol without a description true, with a length of 0: so the library tells it from Symbol("").
static inline bool js_text_is_wide(const JSString *s)
{
    if (likely(s->cell.type != SymbolType))
        return JSString_isSubstring(s) ? !js_view_of_text(s).is8Bit : !JSString_is8Bit(s);
    const StringImpl *impl = ((const Symbol *)(const void *)s)->symbolImpl;
    return !impl->owner || (impl->length && !StringImpl_is8Bit(impl));
}
/// A text that is an index is a name for JavaScriptCore; here it is 0, because the library looks for such a name among the elements.
static inline int js_text_kind(const JSString *s)
{
    if (s->cell.type == SymbolType) {
        uint32_t flags = __atomic_load_n(&((const Symbol *)(const void *)s)->symbolImpl->hashAndFlags, __ATOMIC_RELAXED);
        if (flags & StringImpl_flagIsPrivate)
            return JS_ATOM_TYPE_PRIVATE;
        return flags & StringImpl_flagIsRegistered ? JS_ATOM_TYPE_GLOBAL_SYMBOL : JS_ATOM_TYPE_SYMBOL;
    }
    return JSString_isDefinitelyAtom(s) && !JSAtom_isInt(JSString_valueInternal(s)->atom) ? JS_ATOM_TYPE_STRING : 0;
}
static inline const void *js_text_letters(JSContext *ctx, JSString *s)
{
    if (s->cell.type == StringType && JSString_isNonSubstringRope(s) && !JSString_resolveRope(ctx, s))
        return NULL;
    return js_view_of_text(s).data;
}
static inline JSString *js_text_begin(JSContext *ctx, uint32_t capacity, bool isWide, void **letters)
{
    JSString *text = js_alloc_string(ctx, capacity, isWide);
    if (likely(text))
        *letters = strv(text);
    return text;
}
static inline JSString *js_text_finish(JSContext *ctx, JSString *text, uint32_t length)
{
    (void)ctx;
    if (length != JSString_length(text))
        text->fiber = (uintptr_t)StringImpl_shrink(JSString_valueInternal(text), length);
    return text;
}
static inline bool js_value_text_is_wide(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == StringType && js_text_is_wide((const JSString *)(const void *)JSValue_asCell(v)); }
