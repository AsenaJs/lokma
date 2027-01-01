/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The new core's part of engine/core/names.c, compiled in its place: names by number and symbols for the parser, the library and the host, on jsc/runtime/AtomStringTable.c and Symbol.c.
/// A name that is an index up to 2^31 - 1 is its number with JS_ATOM_TAG_INT and is not counted. Every other number is held by a count.
#define JS_ATOM_TAG_INT (1U << 31)
#define JS_ATOM_MAX_INT (JS_ATOM_TAG_INT - 1)
#define JS_ATOM_MAX     ((1U << 30) - 1)

static JSValue JS_ConcatString(JSContext *ctx, JSValue op1, JSValue op2);
static JSValue js_new_string_scanned(JSContext *ctx, const char *buf, size_t buf_len, int kind, size_t len);

static inline bool __JS_AtomIsConst(JSAtom v) { return (int32_t)v < JS_ATOM_END; }
static inline bool __JS_AtomIsTaggedInt(JSAtom v) { return (v & JS_ATOM_TAG_INT) != 0; }
static inline JSAtom __JS_AtomFromUInt32(uint32_t v) { return v | JS_ATOM_TAG_INT; }
static inline uint32_t __JS_AtomToUInt32(JSAtom atom) { return atom & ~JS_ATOM_TAG_INT; }
static inline int is_num(int c) { return c >= '0' && c <= '9'; }

static bool js_view_is_num(StringView v, uint32_t *number)
{
    uint64_t n = 0;
    if (!v.length || v.length > 10 || (v.length > 1 && StringView_at(v, 0) == '0'))
        return false;
    for (uint32_t i = 0; i < v.length; i++) {
        int c = StringView_at(v, i);
        if (!is_num(c))
            return false;
        n = n * 10 + (c - '0');
    }
    *number = (uint32_t)n;
    return n <= UINT32_MAX;
}

/// Is the text a number n with 0 <= n <= 2^32 - 1, written as a script writes it?
static inline bool is_num_string(uint32_t *pval, JSString *p)
{
    uint32_t length = js_text_length(p);
    return length && length <= 10 && js_view_is_num(js_view_of_text(p), pval);
}

/// The hash is keyed, so that a script cannot compute texts that end up in the same bucket. `h` keeps apart the hashes of things of different kinds.
const uint64_t *StringView_hashKey(void);
static inline uint32_t hash_string8(JSRuntime *rt, const uint8_t *str, size_t len, uint32_t h) { return wyhash(rt->hash_key, h, str, len); }

static inline StringView js_view_of_resolved(const JSString *s)
{
    if (!JSString_isRope(s))
        return StringImpl_view(JSString_valueInternal(s));
    const JSRopeString *r = (const JSRopeString *)s;
    return StringView_substring(StringImpl_view(JSString_valueInternal(JSRopeString_substringBase(r))), JSRopeString_substringOffset(r), r->length);
}

static StringView js_rope_leaf_at(const JSString *s, uint32_t offset)
{
    while (JSString_isNonSubstringRope(s)) {
        const JSRopeString *r = (const JSRopeString *)s;
        JSString *f0 = JSRopeString_fiber0(r);
        uint32_t len0 = JSString_length(f0);
        if (offset < len0) {
            s = f0;
            continue;
        }
        offset -= len0;
        JSString *f1 = JSRopeString_fiber1(r);
        uint32_t len1 = JSString_length(f1);
        if (offset < len1) {
            s = f1;
            continue;
        }
        offset -= len1;
        s = JSRopeString_fiber2(r);
    }
    StringView v = js_view_of_resolved(s);
    return StringView_substring(v, offset, v.length - offset);
}

static bool js_rope_has_wide_from(const JSString *root, uint32_t pos)
{
    uint32_t length = JSString_length(root);
    while (pos < length) {
        StringView v = js_rope_leaf_at(root, pos);
        if (!v.is8Bit) {
            const uint16_t *letters = v.data;
            for (uint32_t i = 0; i < v.length; i++)
                if (letters[i] > 0xff)
                    return true;
        }
        pos += v.length;
    }
    return false;
}

static bool js_rope_has_wide_slow(const JSString *root)
{
    const JSString *inlineStack[64], **stack = inlineStack;
    size_t size = 0, capacity = 64;
    uint32_t done = 0;
    stack[size++] = root;
    bool wide = false;
    while (size) {
        const JSString *s = stack[--size];
        if (JSString_is8Bit(s)) {
            done += JSString_length(s);
            continue;
        }
        if (!JSString_isNonSubstringRope(s)) {
            StringView v = js_view_of_resolved(s);
            if (!v.is8Bit) {
                const uint16_t *letters = v.data;
                for (uint32_t i = 0; i < v.length; i++) {
                    if (letters[i] > 0xff) {
                        wide = true;
                        break;
                    }
                }
                if (wide)
                    break;
            }
            done += v.length;
            continue;
        }
        if (size + s_maxInternalRopeLength > capacity) {
            const JSString **bigger = malloc(capacity * 2 * sizeof *bigger);
            if (!bigger) {
                if (stack != inlineStack)
                    free(stack);
                return js_rope_has_wide_from(root, done);
            }
            memcpy(bigger, stack, size * sizeof *bigger);
            if (stack != inlineStack)
                free(stack);
            stack = bigger;
            capacity *= 2;
        }
        const JSRopeString *r = (const JSRopeString *)s;
        if (JSRopeString_fiber1(r) && JSRopeString_fiber2(r))
            stack[size++] = JSRopeString_fiber2(r);
        if (JSRopeString_fiber1(r))
            stack[size++] = JSRopeString_fiber1(r);
        stack[size++] = JSRopeString_fiber0(r);
    }
    if (stack != inlineStack)
        free(stack);
    return wide;
}

static bool js_rope_has_wide(const JSString *s, uint8_t *limit)
{
    if (JSString_is8Bit(s))
        return false;
    if ((uint8_t *)__builtin_frame_address(0) < limit)
        return js_rope_has_wide_slow(s);
    if (!JSString_isNonSubstringRope(s)) {
        StringView v = js_view_of_resolved(s);
        if (!v.is8Bit) {
            const uint16_t *letters = v.data;
            for (uint32_t i = 0; i < v.length; i++)
                if (letters[i] > 0xff)
                    return true;
        }
        return false;
    }
    const JSRopeString *r = (const JSRopeString *)s;
    if (js_rope_has_wide(JSRopeString_fiber0(r), limit))
        return true;
    JSString *f1 = JSRopeString_fiber1(r);
    if (f1 && js_rope_has_wide(f1, limit))
        return true;
    JSString *f2 = f1 ? JSRopeString_fiber2(r) : NULL;
    return f2 && js_rope_has_wide(f2, limit);
}

static void js_hash_view_update(WyHash *w, StringView v, bool wide)
{
    if (!v.length)
        return;
    if (!v.is8Bit == wide) {
        wyhash_update(w, v.data, (size_t)v.length << wide);
    } else if (wide) {
        const Latin1Character *from = v.data;
        uint16_t piece[64];
        for (uint32_t i = 0; i < v.length;) {
            uint32_t n = v.length - i < 64 ? v.length - i : 64;
            for (uint32_t j = 0; j < n; j++)
                piece[j] = from[i + j];
            wyhash_update(w, piece, (size_t)n * 2);
            i += n;
        }
    } else {
        const uint16_t *from = v.data;
        uint8_t piece[64];
        for (uint32_t i = 0; i < v.length;) {
            uint32_t n = v.length - i < 64 ? v.length - i : 64;
            for (uint32_t j = 0; j < n; j++)
                piece[j] = (uint8_t)from[i + j];
            wyhash_update(w, piece, n);
            i += n;
        }
    }
}

static void js_rope_hash_update_slow(WyHash *w, const JSString *root, bool wide)
{
    const JSString *inlineStack[64], **stack = inlineStack;
    size_t size = 0, capacity = 64;
    uint32_t done = 0;
    stack[size++] = root;
    while (size) {
        const JSString *s = stack[--size];
        if (!JSString_isNonSubstringRope(s)) {
            StringView v = js_view_of_resolved(s);
            js_hash_view_update(w, v, wide);
            done += v.length;
            continue;
        }
        if (size + s_maxInternalRopeLength > capacity) {
            const JSString **bigger = malloc(capacity * 2 * sizeof *bigger);
            if (!bigger) {
                if (stack != inlineStack)
                    free(stack);
                uint32_t length = JSString_length(root);
                while (done < length) {
                    StringView v = js_rope_leaf_at(root, done);
                    js_hash_view_update(w, v, wide);
                    done += v.length;
                }
                return;
            }
            memcpy(bigger, stack, size * sizeof *bigger);
            if (stack != inlineStack)
                free(stack);
            stack = bigger;
            capacity *= 2;
        }
        const JSRopeString *r = (const JSRopeString *)s;
        if (JSRopeString_fiber1(r) && JSRopeString_fiber2(r))
            stack[size++] = JSRopeString_fiber2(r);
        if (JSRopeString_fiber1(r))
            stack[size++] = JSRopeString_fiber1(r);
        stack[size++] = JSRopeString_fiber0(r);
    }
    if (stack != inlineStack)
        free(stack);
}

static void js_rope_hash_update(WyHash *w, const JSString *s, bool wide, uint8_t *limit)
{
    if ((uint8_t *)__builtin_frame_address(0) < limit) {
        js_rope_hash_update_slow(w, s, wide);
        return;
    }
    if (!JSString_isNonSubstringRope(s)) {
        js_hash_view_update(w, js_view_of_resolved(s), wide);
        return;
    }
    const JSRopeString *r = (const JSRopeString *)s;
    js_rope_hash_update(w, JSRopeString_fiber0(r), wide, limit);
    JSString *f1 = JSRopeString_fiber1(r);
    if (f1)
        js_rope_hash_update(w, f1, wide, limit);
    JSString *f2 = f1 ? JSRopeString_fiber2(r) : NULL;
    if (f2)
        js_rope_hash_update(w, f2, wide, limit);
}

static uint32_t js_rope_hash_stream(JSRuntime *rt, const JSString *p)
{
    uint32_t length = JSString_length(p);
    js_count_steps(rt, js_steps_of_letters(length));
    if (JSString_isSubstring(p))
        return StringView_hash(js_view_of_resolved(p));
    uint8_t *limit = VM_fields(rt)->softStackLimit;
    bool wide = !JSString_is8Bit(p) && js_rope_has_wide(p, limit);
    WyHash w;
    wyhash_init(&w, StringView_hashKey(), wide ? 1 : 0, (size_t)length << wide);
    js_rope_hash_update(&w, p, wide, limit);
    uint32_t h = wyhash_fini(&w) & StringImpl_hashMask;
    return h ? h : 1;
}

static uint32_t js_string_hash(JSRuntime *rt, JSString *p)
{
    StringImpl *impl = JSString_isRope(p) ? JSString_tryResolve(rt, p) : JSString_valueInternal(p);
    if (unlikely(!impl))
        return js_rope_hash_stream(rt, p);
    uint32_t h = __atomic_load_n(&impl->hashAndFlags, __ATOMIC_RELAXED) >> StringImpl_flagCount;
    if (h)
        return h;
    js_count_steps(rt, js_steps_of_letters(impl->length));
    h = StringImpl_hash(impl);
    ensureStillAlive(p);
    return h;
}
static uint32_t hash_string_rope(JSRuntime *rt, JSValueConst val, uint32_t h)
{
    (void)h;
    return js_string_hash(rt, JS_VALUE_GET_STRING(val));
}

/// The names themselves, and the texts and caches that every runtime has. Behind the structures, before the first name.
static int JS_InitAtoms(JSRuntime *rt)
{
    VM_ENTRY_SCOPE(rt);
    if (rt->texts.names.table)
        return 0;
    Structure *string = Structure_create(rt, NULL, ValueNull, JSString_typeInfo, &JSString_info, 0, 0);
    Heap_protectCell(rt, &string->cell);
    Structure *symbol = Structure_create(rt, NULL, ValueNull, Symbol_typeInfo, &Symbol_info, 0, 0);
    Heap_protectCell(rt, &symbol->cell);
    bool done = VMTexts_initialize(rt, &rt->texts, string, symbol);
    Heap_unprotectCell(rt, &symbol->cell);
    Heap_unprotectCell(rt, &string->cell);
    return done ? 0 : -1;
}

JSAtom JS_DupAtom(JSContext *ctx, JSAtom v) { return JS_DupAtomRT(ctx->rt, v); }
void JS_FreeAtom(JSContext *ctx, JSAtom v) { JS_FreeAtomRT(ctx->rt, v); }
static void __JS_FreeAtom(JSRuntime *rt, uint32_t i) { JS_FreeAtomRT(rt, i); }

static JSAtomKindEnum JS_AtomGetKind(JSContext *ctx, JSAtom v)
{
    const StringImpl *impl = JSAtom_impl(ctx->rt, v);
    if (!impl || !StringImpl_isSymbol(impl))
        return JS_ATOM_KIND_STRING;
    return (__atomic_load_n(&impl->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsPrivate) ? JS_ATOM_KIND_PRIVATE : JS_ATOM_KIND_SYMBOL;
}

/// The number of a name from its cell, a symbol or a text that is a name. Borrowed.
static JSAtom js_get_atom_index(JSRuntime *rt, const JSAtomStruct *p)
{
    (void)rt;
    return p->cell.type == SymbolType ? ((const Symbol *)(const void *)p)->symbolImpl->atom : JSString_valueInternal(p)->atom;
}
static inline JSAtom js_text_atom(JSContext *ctx, const JSString *s) { return js_get_atom_index(ctx->rt, s); }

static JSAtom js_try_parse_int_atom(const JSString *str)
{
    uint32_t length = JSString_length(str);
    if (!length || length > 10)
        return JS_ATOM_NULL;
    uint64_t n = 0;
    uint32_t pos = 0;
    while (pos < length) {
        StringView v = JSString_isNonSubstringRope(str) ? js_rope_leaf_at(str, pos) : js_view_of_resolved(str);
        for (uint32_t i = 0; i < v.length; i++) {
            uint32_t digit = (uint32_t)StringView_at(v, i) - '0';
            if (digit > 9 || (!pos && !i && !digit && length > 1))
                return JS_ATOM_NULL;
            n = n * 10 + digit;
        }
        pos += v.length;
    }
    return n < JSAtom_tagInt ? (JSAtom)n | JSAtom_tagInt : JS_ATOM_NULL;
}

/// JS_ATOM_NULL without memory. `str` is let go of. NULL for a symbol without a description.
static JSAtom __JS_NewAtom(JSRuntime *rt, JSString *str, int atom_type)
{
    if (str && atom_type == JS_ATOM_TYPE_STRING) {
        JSAtom atom = JSString_isDefinitelyAtom(str) ? JS_DupAtomRT(rt, JSString_valueInternal(str)->atom) : js_try_parse_int_atom(str);
        if (atom != JS_ATOM_NULL) {
            js_free_string(rt, str);
            return atom;
        }
    }
    StringImpl *impl = str ? atom_type == JS_ATOM_TYPE_STRING ? JSString_tryResolveToAtom(rt, str) : JSString_tryResolve(rt, str) : NULL;
    JSAtom atom = JS_ATOM_NULL;
    if (impl || !str) {
        AtomStringTable *names = VM_atomStringTable(rt);
        StringImpl *symbol = NULL;
        switch (atom_type) {
        case JS_ATOM_TYPE_STRING:
            atom = JS_DupAtomRT(rt, impl->atom);
            break;
        case JS_ATOM_TYPE_GLOBAL_SYMBOL:
            symbol = SymbolRegistry_symbolForKey(rt, names, impl);
            break;
        case JS_ATOM_TYPE_SYMBOL:
        case JS_ATOM_TYPE_PRIVATE:
            symbol = SymbolImpl_create(rt, names, impl, atom_type == JS_ATOM_TYPE_PRIVATE);
            break;
        }
        if (symbol)
            atom = symbol->atom;
    }
    if (str)
        js_free_string(rt, str);
    return atom;
}

/// `str` holds letters of 8 bits, no UTF-8.
static JSAtom __JS_NewAtomInit(JSRuntime *rt, const char *str, int len, int atom_type)
{
    StringView letters = { str, (uint32_t)len, true };
    if (atom_type == JS_ATOM_TYPE_STRING)
        return StringView_toAtom(rt, letters);
    StringImpl *impl = StringImpl_create8((const uint8_t *)str, len);
    JSString *text = impl ? js_held_text(rt, JSString_create(rt, impl)) : NULL;
    return text ? __JS_NewAtom(rt, text, atom_type) : JS_ATOM_NULL;
}

static JSAtom __JS_FindAtom(JSRuntime *rt, const char *str, size_t len, int atom_type)
{
    (void)atom_type;
    if (len > JSString_MaxLength)
        return JS_ATOM_NULL;
    StringImpl *known = AtomStringImpl_lookUp(VM_atomStringTable(rt), (StringView){ str, (uint32_t)len, true });
    return known ? JS_DupAtomRT(rt, known->atom) : JS_ATOM_NULL;
}

static JSAtom js_new_atom_of(JSContext *ctx, JSString *p, int atom_type)
{
    JSAtom atom = __JS_NewAtom(ctx->rt, p, atom_type);
    if (atom == JS_ATOM_NULL && !JS_HasException(ctx))
        JS_ThrowOutOfMemory(ctx);
    return atom;
}

/// `p` is let go of.
static JSAtom JS_NewAtomStr(JSContext *ctx, JSString *p) { return js_new_atom_of(ctx, p, JS_ATOM_TYPE_STRING); }

/// `str` may be ASCII or UTF-8.
JSAtom JS_NewAtomLen(JSContext *ctx, const char *str, size_t len)
{
    size_t length;
    if (!len) {
        JSAtom atom = StringView_toAtom(ctx->rt, (StringView){ str, 0, true });
        if (atom == JS_ATOM_NULL)
            JS_ThrowOutOfMemory(ctx);
        return atom;
    }
    int kind = utf8_scan(str, len, &length);
    if (len <= JSString_MaxLength && kind == UTF8_PLAIN_ASCII) {
        JSAtom atom = StringView_toAtom(ctx->rt, (StringView){ str, (uint32_t)len, true });
        if (atom == JS_ATOM_NULL)
            JS_ThrowOutOfMemory(ctx);
        return atom;
    }
    JSValue text = js_new_string_scanned(ctx, str, len, kind, length);
    return JS_IsException(text) ? JS_ATOM_NULL : JS_NewAtomStr(ctx, JS_VALUE_GET_STRING(text));
}
JSAtom JS_NewAtom(JSContext *ctx, const char *str) { return JS_NewAtomLen(ctx, str, strlen(str)); }

static JSAtom JS_NewAtomInt64(JSContext *ctx, int64_t n)
{
    char digits[24];
    if ((uint64_t)n <= JS_ATOM_MAX_INT)
        return __JS_AtomFromUInt32((uint32_t)n);
    JSAtom atom = StringView_toAtom(ctx->rt, (StringView){ digits, (uint32_t)i64toa(digits, n), true });
    if (atom == JS_ATOM_NULL)
        JS_ThrowOutOfMemory(ctx);
    return atom;
}
JSAtom JS_NewAtomUInt32(JSContext *ctx, uint32_t n) { return JS_NewAtomInt64(ctx, n); }

/// `&builtin[JS_ATOM_x]` is the number itself, `[Symbol.x]` a symbol of the engine. Counted.
JSAtom VM_atomForStaticName(VM *vm, const char *name)
{
    if (is_builtin_name(name))
        return (JSAtom)(name - builtin);
    StringView letters = { name, (uint32_t)strlen(name), true };
    if (*name == '[') {
        letters = StringView_substring(letters, 1, letters.length - 2);
        for (JSAtom atom = JS_ATOM_Symbol_toPrimitive; atom < JS_ATOM_END; atom++)
            if (StringView_equal(StringImpl_view(JSAtom_impl(vm, atom)), letters))
                return atom;
        abort();
    }
    JSAtom atom = StringView_toAtom(vm, letters);
    if (atom == JS_ATOM_NULL)
        crashBecauseMemoryIsExhausted("a name of the library");
    return atom;
}

static JSValue js_symbol_value(JSContext *ctx, JSAtom atom)
{
    Symbol *symbol = Symbol_createFromImpl(ctx->rt, JSAtom_impl(ctx->rt, atom));
    if (!symbol)
        return JS_ThrowOutOfMemory(ctx);
    return js_dup(JSValue_fromCell(symbol));
}

/// `p` is let go of.
static JSValue JS_NewSymbolInternal(JSContext *ctx, JSString *p, int atom_type)
{
    JSAtom atom = js_new_atom_of(ctx, p, atom_type);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue symbol = js_symbol_value(ctx, atom);
    JS_FreeAtom(ctx, atom);
    return symbol;
}

static JSValue JS_NewSymbolFromAtom(JSContext *ctx, JSAtom descr, int atom_type)
{
    JSString *text = JSAtom_toJSString(ctx, descr);
    if (!text)
        return JS_HasException(ctx) ? JS_EXCEPTION : JS_NewSymbolInternal(ctx, NULL, atom_type);
    return JS_NewSymbolInternal(ctx, js_held_text(ctx->rt, text), atom_type);
}

/// `description` may be ASCII or UTF-8. Without one Symbol() has none, and Symbol.for() takes "undefined" as ToString(undefined) does.
static JSValue js_new_symbol(JSContext *ctx, const char *description, int atom_type)
{
    if (!description) {
        if (atom_type != JS_ATOM_TYPE_GLOBAL_SYMBOL)
            return JS_NewSymbolInternal(ctx, NULL, atom_type);
        description = "undefined";
    }
    JSValue text = JS_NewStringLen(ctx, description, strlen(description));
    return JS_IsException(text) ? JS_EXCEPTION : JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(text), atom_type);
}
JSValue JS_NewSymbol(JSContext *ctx, const char *description, bool is_global) { return js_new_symbol(ctx, description, is_global ? JS_ATOM_TYPE_GLOBAL_SYMBOL : JS_ATOM_TYPE_SYMBOL); }
JSValue JS_NewPrivateSymbol(JSContext *ctx, const char *description) { return js_new_symbol(ctx, description, JS_ATOM_TYPE_PRIVATE); }

#define ATOM_GET_STR_BUF_SIZE 64

static const char *JS_AtomGetStrRT(JSRuntime *rt, char *buf, int buf_size, JSAtom atom)
{
    const StringImpl *impl = JSAtom_impl(rt, atom);
    if (__JS_AtomIsTaggedInt(atom))
        snprintf(buf, buf_size, "%u", __JS_AtomToUInt32(atom));
    else if (atom == JS_ATOM_NULL)
        snprintf(buf, buf_size, "<null>");
    else if ((uintptr_t)impl & 1)
        snprintf(buf, buf_size, "<free %x>", atom);
    else if (StringImpl_is8Bit(impl))
        utf8_encode_buf8(buf, buf_size, impl->data, impl->length);
    else
        utf8_encode_buf16(buf, buf_size, impl->data, impl->length);
    return buf;
}
static const char *JS_AtomGetStr(JSContext *ctx, char *buf, int buf_size, JSAtom atom) { return JS_AtomGetStrRT(ctx->rt, buf, buf_size, atom); }

/// The description of a symbol as a text, which is never the symbol's own letters.
static JSValue js_copy_symbol_text(JSContext *ctx, JSString *symbol)
{
    JSString *text = Symbol_description(ctx, (Symbol *)(void *)symbol);
    return text ? js_text_value(ctx, text) : JS_HasException(ctx) ? JS_EXCEPTION : js_text_value(ctx, ctx->rt->texts.smallStrings.emptyString);
}
static JSValue js_symbol_text(JSContext *ctx, JSString *symbol) { return js_copy_symbol_text(ctx, symbol); }

static JSValue __JS_AtomToValue(JSContext *ctx, JSAtom atom, bool force_string)
{
    if (!force_string && JSAtom_isSymbol(ctx->rt, atom))
        return js_symbol_value(ctx, atom);
    JSString *text = JSAtom_toJSString(ctx, atom);
    if (!text && !JS_HasException(ctx))
        text = ctx->rt->texts.smallStrings.emptyString;
    return js_text_value(ctx, text);
}
JSValue JS_AtomToValue(JSContext *ctx, JSAtom atom) { return __JS_AtomToValue(ctx, atom, false); }
JSValue JS_AtomToString(JSContext *ctx, JSAtom atom) { return __JS_AtomToValue(ctx, atom, true); }

static JSString *js_atom_cell(JSRuntime *rt, StringImpl *impl)
{
    VMTexts *t = VM_texts(rt);
    if (!impl->length)
        return t->smallStrings.emptyString;
    if (impl->length == 1 && StringView_at(StringImpl_view(impl), 0) <= maxSingleCharacterString)
        return t->smallStrings.singleCharacterStrings[StringView_at(StringImpl_view(impl), 0)];
    JSString **slot = &t->keyAtomStringCache[StringImpl_hash(impl) % KeyAtomStringCache_capacity];
    if (*slot && JSString_valueInternal(*slot) == impl)
        return *slot;
    return jsStringFromImpl(rt, StringImpl_ref(impl));
}

/// The cell of a name that is no number: a text, or the symbol itself. Borrowed: the stack holds it, or whoever takes it.
static JSString *js_name_cell(JSRuntime *rt, JSAtom name)
{
    StringImpl *impl = JSAtom_impl(rt, name);
    if (!StringImpl_isSymbol(impl))
        return js_atom_cell(rt, impl);
    Symbol *symbol = Symbol_createFromImpl(rt, impl);
    if (!symbol)
        crashBecauseMemoryIsExhausted("a symbol");
    return (JSString *)(void *)symbol;
}
#undef js_atom_string
#define js_atom_string(rt, atom) js_name_cell(rt, atom)
static inline const JSString *js_name_text(JSContext *ctx, JSAtom name) { return js_name_cell(ctx->rt, name); }
static inline JSString *js_name_letters(JSContext *ctx, JSAtom name)
{
    StringImpl *impl = JSAtom_impl(ctx->rt, name);
    return !impl || StringImpl_isSymbol(impl) ? NULL : js_atom_cell(ctx->rt, impl);
}

/// 0 <= index <= 2^32 - 2.
static bool JS_AtomIsArrayIndex(JSContext *ctx, uint32_t *pval, JSAtom atom)
{
    const StringImpl *impl = JSAtom_impl(ctx->rt, atom);
    *pval = 0;
    if (__JS_AtomIsTaggedInt(atom)) {
        *pval = __JS_AtomToUInt32(atom);
        return true;
    }
    uint32_t number;
    if (!impl || StringImpl_isSymbol(impl) || !js_view_is_num(StringImpl_view(impl), &number) || number == UINT32_MAX)
        return false;
    *pval = number;
    return true;
}

/// CanonicalNumericIndexString: undefined if the name is none.
static JSValue JS_AtomIsNumericIndex1(JSContext *ctx, JSAtom atom)
{
    double number;
    const StringImpl *impl = JSAtom_impl(ctx->rt, atom);
    if (__JS_AtomIsTaggedInt(atom))
        return js_int32(__JS_AtomToUInt32(atom));
    if (!impl || StringImpl_isSymbol(impl) || !StringView_toCanonicalNumber(StringImpl_view(impl), &number))
        return JS_UNDEFINED;
    return js_number(number);
}
static int JS_AtomIsNumericIndex(JSContext *ctx, JSAtom atom) { return !JS_IsUndefined(JS_AtomIsNumericIndex1(ctx, atom)); }

static bool JS_AtomSymbolHasDescription(JSContext *ctx, JSAtom v)
{
    const StringImpl *impl = JSAtom_impl(ctx->rt, v);
    return impl && StringImpl_isSymbol(impl) && !(__atomic_load_n(&impl->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsPrivate) && impl->owner;
}

/// For dumps: quoted unless it is an identifier of ASCII.
static __maybe_unused void print_atom(JSContext *ctx, JSAtom atom)
{
    char buf[ATOM_GET_STR_BUF_SIZE];
    const char *p = JS_AtomGetStr(ctx, buf, sizeof buf, atom);
    size_t plain = strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_$0123456789");
    if (*p && !p[plain] && !is_num(*p)) {
        printf("%s", p);
        return;
    }
    putchar('"');
    for (; *p; p++) {
        int c = (unsigned char)*p;
        if (c == '"' || c == '\\')
            printf("\\%c", c);
        else if (c == '\n')
            printf("\\n");
        else if (c >= ' ' && c <= 126)
            putchar(c);
        else
            printf("\\u%04x", c);
    }
    putchar('"');
}

const char *JS_AtomToCStringLen(JSContext *ctx, size_t *plen, JSAtom atom)
{
    JSValue text = JS_AtomToString(ctx, atom);
    if (JS_IsException(text)) {
        if (plen)
            *plen = 0;
        return NULL;
    }
    const char *letters = JS_ToCStringLen(ctx, plen, text);
    JS_FreeValue(ctx, text);
    return letters;
}

/// The name `name` with `str1` behind it, which may be ASCII or UTF-8.
static __maybe_unused JSAtom js_atom_concat_str(JSContext *ctx, JSAtom name, const char *str1)
{
    JSValue whole = JS_ConcatString(ctx, JS_AtomToString(ctx, name), JS_NewStringLen(ctx, str1, strlen(str1)));
    return JS_IsException(whole) ? JS_ATOM_NULL : JS_NewAtomStr(ctx, JS_VALUE_GET_STRING(whole));
}
static __maybe_unused JSAtom js_atom_concat_num(JSContext *ctx, JSAtom name, uint32_t n)
{
    char digits[16];
    digits[u32toa(digits, n)] = '\0';
    return js_atom_concat_str(ctx, name, digits);
}

static inline bool JS_IsEmptyString(JSValueConst v) { return JS_VALUE_GET_TAG(v) == JS_TAG_STRING && !JSString_length(JS_VALUE_GET_STRING(v)); }
