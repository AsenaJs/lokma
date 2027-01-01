/* RegExp */

static void js_regexp_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSRegExp *re = &js_fields(p, regexp);
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, re->bytecode));
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, re->pattern));
}

static const char *js_regexp_error_text(const char *msg)
{
    static const struct { const char *msg, *text; } texts[] = {
        { "expecting ')'", "missing )" },
        { "unexpected end", "missing terminating ] for character class" },
        { "invalid repetition count", "numbers out of order in {} quantifier" },
        { "invalid class range", "range out of order in character class" },
        { "extraneous characters at the end", "unmatched parentheses" },
        { "unknown unicode", "invalid property expression" },
        { "expecting '{' after \\p", "invalid property expression" },
        { "expecting '}'", "invalid property expression" },
        { "invalid group name", "invalid group specifier name" },
        { "expecting group name", "invalid \\k<> named backreference" },
        { "group name not defined", "invalid \\k<> named backreference" },
        { "duplicate group name", "duplicate group specifier name" },
        { "invalid group", "unrecognized character after (?" },
        { "invalid modifiers", "invalid regular expression modifier" },
        { "duplicate modifier", "invalid regular expression modifier" },
        { "expecting ':'", "invalid regular expression modifier" },
        { "back reference out of range", "invalid backreference for Unicode pattern" },
        { "invalid decimal escape", "invalid octal escape for Unicode pattern" },
        { "invalid escape sequence", "invalid escaped character for Unicode pattern" },
        { "invalid class set operation", "invalid operation in class set" },
        { "invalid operation", "invalid operation in class set" },
        { "invalid character in class", "invalid class set character" },
        { "negated character class", "negated class set may contain strings" },
        { "stack overflow", "too many nested disjunctions" },
        { "too many", "regular expression too large" },
    };
    size_t i;

    for (i = 0; i < countof(texts); i++) {
        if (!strncmp(msg, texts[i].msg, strlen(texts[i].msg)))
            return texts[i].text;
    }
    return msg;
}

/* create a string containing the RegExp bytecode */
static JSValue js_compile_regexp(JSContext *ctx, JSValueConst pattern,
                                 JSValueConst flags)
{
    const char *str;
    int re_flags, mask;
    uint8_t *re_bytecode_buf;
    size_t i, len;
    int re_bytecode_len;
    JSValue ret;
    char error_msg[64];

    re_flags = 0;
    if (!JS_IsUndefined(flags)) {
        str = JS_ToCStringLen(ctx, &len, flags);
        if (!str)
            return JS_EXCEPTION;
        /* XXX: re_flags = LRE_FLAG_OCTAL unless strict mode? */
        for (i = 0; i < len; i++) {
            switch(str[i]) {
            case 'd':
                mask = LRE_FLAG_INDICES;
                break;
            case 'g':
                mask = LRE_FLAG_GLOBAL;
                break;
            case 'i':
                mask = LRE_FLAG_IGNORECASE;
                break;
            case 'm':
                mask = LRE_FLAG_MULTILINE;
                break;
            case 's':
                mask = LRE_FLAG_DOTALL;
                break;
            case 'u':
                mask = LRE_FLAG_UNICODE;
                break;
            case 'v':
                mask = LRE_FLAG_UNICODE_SETS;
                break;
            case 'y':
                mask = LRE_FLAG_STICKY;
                break;
            default:
                goto bad_flags;
            }
            if ((re_flags & mask) != 0) {
            bad_flags:
                JS_FreeCString(ctx, str);
                return JS_ThrowSyntaxError(ctx, "invalid regular expression flags");
            }
            re_flags |= mask;
        }
        JS_FreeCString(ctx, str);
    }

    if (re_flags & LRE_FLAG_UNICODE)
        if (re_flags & LRE_FLAG_UNICODE_SETS)
            return JS_ThrowSyntaxError(ctx, "invalid regular expression flags");

    // the v flag implies u; the pattern must be UTF-8, not CESU-8
    str = JS_ToCStringLen2(ctx, &len, pattern,
                           !(re_flags & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS)));
    if (!str)
        return JS_EXCEPTION;
    re_bytecode_buf = lre_compile(&re_bytecode_len, error_msg,
                                  sizeof(error_msg), str, len, re_flags, ctx);
    JS_FreeCString(ctx, str);
    if (!re_bytecode_buf) {
        if (!strcmp(error_msg, "out of memory"))
            return JS_ThrowOutOfMemory(ctx);
        if (!strcmp(error_msg, "interrupted")) {
            JS_ThrowInterrupted(ctx);
            return JS_EXCEPTION;
        }
        JS_ThrowSyntaxError(ctx, "Invalid regular expression: %s", js_regexp_error_text(error_msg));
        return JS_EXCEPTION;
    }

    ret = js_new_string8_len(ctx, (void *)&re_bytecode_buf,
                             sizeof(re_bytecode_buf));
    if (JS_IsException(ret)) {
        js_free(ctx, re_bytecode_buf);
    } else {
        JSString *p = JS_VALUE_GET_STRING(ret);
        p->kind = JS_STRING_KIND_INDIRECT;
        p->len = re_bytecode_len;
    }
    return ret;
}

/* create a RegExp object from a string containing the RegExp bytecode
   and the source pattern */
static JSValue js_regexp_constructor_internal(JSContext *ctx, JSValueConst ctor,
                                              JSValue pattern, JSValue bc)
{
    JSValue obj;
    JSObject *p;
    JSRegExp *re;
    JSProperty prop;

    /* sanity check */
    if (JS_VALUE_GET_TAG(bc) != JS_TAG_STRING ||
        JS_VALUE_GET_TAG(pattern) != JS_TAG_STRING) {
        JS_ThrowTypeError(ctx, "string expected");
        goto fail;
    }
    prop.u.value = js_int32(0); // lastIndex
    if (ctx->regexp_shape && (JS_IsUndefined(ctor) || (JS_IsObject(ctor) && JS_VALUE_GET_PTR(ctor) == JS_VALUE_GET_PTR(ctx->regexp_ctor)))) {
        obj = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->regexp_shape),
                                    JS_CLASS_REGEXP, &prop);
        if (JS_IsException(obj))
            goto fail;
    } else {
        obj = js_create_from_ctor(ctx, ctor, JS_CLASS_REGEXP);
        if (JS_IsException(obj))
            goto fail;
        if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_lastIndex, prop.u.value,
                                   JS_PROP_WRITABLE) < 0) {
            JS_FreeValue(ctx, obj);
            goto fail;
        }
    }
    p = JS_VALUE_GET_OBJ(obj);
    re = &js_fields(p, regexp);
    re->pattern = JS_VALUE_GET_STRING(pattern);
    re->bytecode = JS_VALUE_GET_STRING(bc);
    return obj;
fail:
    JS_FreeValue(ctx, bc);
    JS_FreeValue(ctx, pattern);
    return JS_EXCEPTION;
}

static JSRegExp *js_get_regexp(JSContext *ctx, JSValueConst obj,
                               bool throw_error)
{
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
        JSObject *p = JS_VALUE_GET_OBJ(obj);
        if (js_class_of(p) == JS_CLASS_REGEXP)
            return &js_fields(p, regexp);
    }
    if (throw_error) {
        JS_ThrowTypeError(ctx, "Builtin RegExp exec can only be called on a RegExp object");
    }
    return NULL;
}

/* return < 0 if exception or true/false */
#ifdef LOKMA_CORE
/// What the pattern, the flags and the compiled pattern of an expression are, and whether `RegExp` remembers a match of this expression on this text.
static JSValueConst js_regexp_pattern_of(const JSRegExp *re) { return JS_MKPTR(JS_TAG_STRING, re->pattern); }
static JSValueConst js_regexp_compiled_of(const JSRegExp *re) { return JS_MKPTR(JS_TAG_STRING, re->bytecode); }
static int js_regexp_flags_of(const JSRegExp *re) { return lre_get_flags(str8(re->bytecode)); }
static bool js_regexp_was_last(JSContext *ctx, JSValueConst rx, JSValueConst text)
{
    const JSRegExp *re = js_get_regexp(ctx, rx, false);
    return re && JS_VALUE_GET_TAG(ctx->legacy_bytecode) == JS_TAG_STRING && JS_VALUE_GET_STRING(ctx->legacy_bytecode) == re->bytecode
        && JS_VALUE_GET_STRING(ctx->legacy_input) == JS_VALUE_GET_STRING(text);
}

#endif
static int js_is_regexp(JSContext *ctx, JSValueConst obj)
{
    JSValue m;

    if (!JS_IsObject(obj))
        return false;
    m = JS_GetProperty(ctx, obj, JS_ATOM_Symbol_match);
    if (JS_IsException(m))
        return -1;
    if (!JS_IsUndefined(m))
        return JS_ToBoolFree(ctx, m);
#ifndef LOKMA_CORE
    return js_get_regexp(ctx, obj, false) != NULL;
#else
    return js_class_of(JS_VALUE_GET_OBJ(obj)) == JS_CLASS_REGEXP;
#endif
}

static JSValue js_regexp_constructor(JSContext *ctx, JSValueConst new_target,
                                     int argc, JSValueConst *argv)
{
    JSValue pattern, flags, bc, val;
    JSValueConst pat, flags1;
    JSRegExp *re;
    int pat_is_regexp;

    pat = argv[0];
    flags1 = argv[1];
    pat_is_regexp = js_is_regexp(ctx, pat);
    if (pat_is_regexp < 0)
        return JS_EXCEPTION;
    if (JS_IsUndefined(new_target)) {
        /* called as a function */
        new_target = JS_GetActiveFunction(ctx);
        if (pat_is_regexp && JS_IsUndefined(flags1)) {
            JSValue ctor;
            bool res;
            ctor = JS_GetProperty(ctx, pat, JS_ATOM_constructor);
            if (JS_IsException(ctor))
                return ctor;
            res = js_same_value(ctx, ctor, new_target);
            JS_FreeValue(ctx, ctor);
            if (res)
                return js_dup(pat);
        }
    }
    re = js_get_regexp(ctx, pat, false);
    if (re) {
#ifndef LOKMA_CORE
        pattern = js_dup(JS_MKPTR(JS_TAG_STRING, re->pattern));
        if (JS_IsUndefined(flags1)) {
            bc = js_dup(JS_MKPTR(JS_TAG_STRING, re->bytecode));
#else
        pattern = js_dup(js_regexp_pattern_of(re));
        if (JS_IsUndefined(flags1)) {
            bc = js_dup(js_regexp_compiled_of(re));
#endif
            goto no_compilation;
        } else {
            flags = JS_ToString(ctx, flags1);
            if (JS_IsException(flags))
                goto fail;
        }
    } else {
        flags = JS_UNDEFINED;
        if (pat_is_regexp) {
            pattern = JS_GetProperty(ctx, pat, JS_ATOM_source);
            if (JS_IsException(pattern))
                goto fail;
            if (JS_IsUndefined(flags1)) {
                flags = JS_GetProperty(ctx, pat, JS_ATOM_flags);
                if (JS_IsException(flags))
                    goto fail;
            } else {
                flags = js_dup(flags1);
            }
        } else {
            pattern = js_dup(pat);
            flags = js_dup(flags1);
        }
        if (JS_IsUndefined(pattern)) {
            pattern = js_empty_string(ctx->rt);
        } else {
            val = pattern;
            pattern = JS_ToString(ctx, val);
            JS_FreeValue(ctx, val);
            if (JS_IsException(pattern))
                goto fail;
        }
    }
    bc = js_compile_regexp(ctx, pattern, flags);
    if (JS_IsException(bc))
        goto fail;
    JS_FreeValue(ctx, flags);
 no_compilation:
    return js_regexp_constructor_internal(ctx, new_target, pattern, bc);
 fail:
    JS_FreeValue(ctx, pattern);
    JS_FreeValue(ctx, flags);
    return JS_EXCEPTION;
}

static JSValue js_regexp_compile(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    JSRegExp *re1, *re;
    JSValueConst pattern1, flags1;
    JSValue bc, pattern;

    re = js_get_regexp(ctx, this_val, false);
    if (!re)
        return JS_ThrowTypeError(ctx, "Type error");
    pattern1 = argv[0];
    flags1 = argv[1];
    re1 = js_get_regexp(ctx, pattern1, false);
    if (re1) {
        if (!JS_IsUndefined(flags1))
            return JS_ThrowTypeError(ctx, "flags must be undefined");
        pattern = js_dup(JS_MKPTR(JS_TAG_STRING, re1->pattern));
        bc = js_dup(JS_MKPTR(JS_TAG_STRING, re1->bytecode));
    } else {
        bc = JS_UNDEFINED;
        if (JS_IsUndefined(pattern1))
            pattern = js_empty_string(ctx->rt);
        else
            pattern = JS_ToString(ctx, pattern1);
        if (JS_IsException(pattern))
            goto fail;
        bc = js_compile_regexp(ctx, pattern, flags1);
        if (JS_IsException(bc))
            goto fail;
    }
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_STRING, re->pattern));
    JS_FreeValue(ctx, JS_MKPTR(JS_TAG_STRING, re->bytecode));
    re->pattern = JS_VALUE_GET_STRING(pattern);
    re->bytecode = JS_VALUE_GET_STRING(bc);
    if (JS_SetProperty(ctx, this_val, JS_ATOM_lastIndex,
                       js_int32(0)) < 0)
        return JS_EXCEPTION;
    return js_dup(this_val);
 fail:
    JS_FreeValue(ctx, pattern);
    JS_FreeValue(ctx, bc);
    return JS_EXCEPTION;
}

static JSValue js_regexp_get_source(JSContext *ctx, JSValueConst this_val)
{
    JSRegExp *re;
    JSString *p;
    StringBuffer b_s, *b = &b_s;
    int i, n, c, c2, bra;

    if (JS_VALUE_GET_TAG(this_val) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "The RegExp.prototype.source getter can only be called on a RegExp object");

    if (js_same_value(ctx, this_val, ctx->class_proto[JS_CLASS_REGEXP]))
        goto empty_regex;

    re = js_get_regexp(ctx, this_val, false);
    if (!re)
        return JS_ThrowTypeError(ctx, "The RegExp.prototype.source getter can only be called on a RegExp object");

#ifndef LOKMA_CORE
    p = re->pattern;
#else
    p = JS_VALUE_GET_STRING(js_regexp_pattern_of(re));
#endif

    if (js_text_length(p) == 0) {
    empty_regex:
        return js_new_string8(ctx, "(?:)");
    }
    string_buffer_init2(ctx, b, js_text_length(p), js_text_is_wide(p));

    /* Escape '/' and newline sequences as needed */
    bra = 0;
    for (i = 0, n = js_text_length(p); i < n;) {
        c2 = -1;
        switch (c = string_get(p, i++)) {
        case '\\':
            if (i < n) {
                c2 = string_get(p, i);
                if (c2 == '\n' || c2 == '\r' || c2 == 0x2028 || c2 == 0x2029)
                    continue;
                i++;
            }
            break;
        case ']':
            bra = 0;
            break;
        case '[':
            if (!bra) {
                if (i < n && string_get(p, i) == ']')
                    c2 = string_get(p, i++);
                bra = 1;
            }
            break;
        case '\n':
            c = '\\';
            c2 = 'n';
            break;
        case '\r':
            c = '\\';
            c2 = 'r';
            break;
        case 0x2028:
        case 0x2029:
            string_buffer_puts8(b, c == 0x2028 ? "\\u2028" : "\\u2029");
            continue;
        case '/':
            if (!bra) {
                c = '\\';
                c2 = '/';
            }
            break;
        }
        string_buffer_putc16(b, c);
        if (c2 >= 0)
            string_buffer_putc16(b, c2);
    }
    return string_buffer_end(b);
}

static JSValue js_regexp_get_flag(JSContext *ctx, JSValueConst this_val, int mask)
{
    JSRegExp *re;
    int flags;

    re = js_get_regexp(ctx, this_val, false);
    if (!re) {
        if (js_same_value(ctx, this_val, ctx->class_proto[JS_CLASS_REGEXP]))
            return JS_UNDEFINED;
        else
        {
            char name[64];
            js_get_builtin_name(ctx, name, sizeof(name));
            return JS_ThrowTypeError(ctx, "The RegExp.prototype.%s getter can only be called on a RegExp object", name);
        }
    }

#ifndef LOKMA_CORE
    flags = lre_get_flags(str8(re->bytecode));
#else
    flags = js_regexp_flags_of(re);
#endif
    return js_bool(flags & mask);
}

static JSValue js_regexp_get_flags(JSContext *ctx, JSValueConst this_val)
{
    char str[8], *p = str;
    int res;

    if (JS_VALUE_GET_TAG(this_val) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "The RegExp.prototype.flags getter can only be called on an object");

    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "hasIndices"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'd';
    res = JS_ToBoolFree(ctx, JS_GetProperty(ctx, this_val, JS_ATOM_global));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'g';
    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "ignoreCase"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'i';
    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "multiline"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'm';
    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "dotAll"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 's';
    res = JS_ToBoolFree(ctx, JS_GetProperty(ctx, this_val, JS_ATOM_unicode));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'u';
    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "unicodeSets"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'v';
    res = JS_ToBoolFree(ctx, JS_GetPropertyStr(ctx, this_val, "sticky"));
    if (res < 0)
        goto exception;
    if (res)
        *p++ = 'y';
    if (p == str)
        return js_empty_string(ctx->rt);
    return js_new_string8_len(ctx, str, p - str);

exception:
    return JS_EXCEPTION;
}

static JSValue js_regexp_toString(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    JSValue pattern, flags;
    StringBuffer b_s, *b = &b_s;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "Type error");

    string_buffer_init(ctx, b, 0);
    string_buffer_putc8(b, '/');
    pattern = JS_GetProperty(ctx, this_val, JS_ATOM_source);
    if (string_buffer_concat_value_free(b, pattern))
        goto fail;
    string_buffer_putc8(b, '/');
    flags = JS_GetProperty(ctx, this_val, JS_ATOM_flags);
    if (string_buffer_concat_value_free(b, flags))
        goto fail;
    return string_buffer_end(b);

fail:
    string_buffer_free(b);
    return JS_EXCEPTION;
}

bool lre_check_stack_overflow(void *opaque, size_t alloca_size)
{
    JSContext *ctx = opaque;
    return js_check_stack_overflow(ctx->rt, alloca_size);
}

/// lre_exec() for a script. It asks by itself after every 10000 letters or steps, and here the ones since then count.
static inline int js_lre_exec(JSContext *ctx, uint8_t **capture, const uint8_t *code, const uint8_t *letters, int from, int length, int shift)
{
    int result = lre_exec(capture, code, letters, from, length, shift, ctx);

    if (unlikely(length - from >= 512)) {
        int end = result == 1 ? (int)((capture[1] - letters) >> shift) : length;
        js_count_steps(ctx->rt, js_steps_of_letters(max_int(end - from, 0)));
    }
    return result;
}

int lre_check_timeout(void *opaque)
{
    JSContext *ctx = opaque;
    JSRuntime *rt = ctx->rt;
    return rt->interrupt_handler && js_ask_host(ctx);
}

void *lre_realloc(void *opaque, void *ptr, size_t size)
{
    JSContext *ctx = opaque;
    /* No JS exception is raised here */
    return js_realloc_rt(ctx->rt, ptr, size);
}

const uint64_t *lre_hash_key(void *opaque)
{
    JSContext *ctx = opaque;
    return ctx->rt->hash_key;
}

static JSValue js_regexp_escape(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    StringBuffer b_s, *b = &b_s;
    JSValue str, ret;
    JSString *p;
    uint32_t c, i;
    char s[16];

    if (!JS_IsString(argv[0]))
        return JS_ThrowTypeError(ctx, "RegExp.escape requires a string");
    if (JS_VALUE_GET_TAG(argv[0]) == JS_TAG_STRING_ROPE) {
        str = js_linearize_string_rope(ctx, argv[0]);
        if (JS_IsException(str))
            return JS_EXCEPTION;
    } else {
        str = js_dup(argv[0]);
    }
    p = JS_VALUE_GET_STRING(str);
    string_buffer_init2(ctx, b, 0, js_text_is_wide(p));
    for (i = 0; i < js_text_length(p); i++) {
        if (js_poll_round(ctx, i)) {
            string_buffer_free(b);
            JS_FreeValue(ctx, str);
            return JS_EXCEPTION;
        }
        c = js_text_is_wide(p) ? (uint32_t)str16(p)[i] : (uint32_t)str8(p)[i];
        if (c >= 9 && c <= 13) {
            string_buffer_putc8(b, '\\');
            string_buffer_putc8(b, "tnvfr"[c - 9]);
        } else if (c == ' ' || c == 0xA0 ||
                   (c && c < 128 && strchr(",-=<>#&!%:;@~'`\"", c)) ||
                   (i == 0 && ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))) {
            snprintf(s, sizeof(s), "\\x%02x", c);
            string_buffer_puts8(b, s);
        } else if (c && c < 128 && strchr("^$\\.*+?()[]{}|/", c)) {
            string_buffer_putc8(b, '\\');
            string_buffer_putc8(b, c);
        } else if (is_hi_surrogate(c) && i + 1 < js_text_length(p) && is_lo_surrogate(str16(p)[i + 1])) {
            string_buffer_putc16(b, c);
            string_buffer_putc16(b, str16(p)[++i]);
        } else if (is_surrogate(c) || (c >= 256 && lre_is_white_space(c)) || c == 0xFEFF) {
            snprintf(s, sizeof(s), "\\u%04x", c);
            string_buffer_puts8(b, s);
        } else {
            string_buffer_putc16(b, c);
        }
    }
    ret = string_buffer_end(b);
    JS_FreeValue(ctx, str);
    return ret;
}

static void js_regexp_keep(JSContext *ctx, JSValue *slot, JSValueConst value)
{
    JSValue old = *slot;
    if (JS_VALUE_GET_TAG(old) == JS_TAG_STRING && JS_VALUE_GET_PTR(old) == JS_VALUE_GET_PTR(value))
        return;
    *slot = js_dup(value);
    JS_FreeValue(ctx, old);
}

/// Notes a successful match for the legacy static properties of `RegExp`. Only the subject, the pattern and the start of
/// the match are kept: the captures are found again when a property is read.
static void js_regexp_note_match(JSContext *ctx, JSValueConst input, JSValueConst bytecode, int start)
{
    js_regexp_keep(ctx, &ctx->legacy_input, input);
    js_regexp_keep(ctx, &ctx->legacy_bytecode, bytecode);
    ctx->legacy_start = start;
    if (unlikely(!JS_IsUndefined(ctx->legacy_assigned_input))) {
        JS_FreeValue(ctx, ctx->legacy_assigned_input);
        ctx->legacy_assigned_input = JS_UNDEFINED;
    }
}

static JSValue js_regexp_exec(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    int rc, capture_count, alloc_count, shift, index, i, re_flags, prop_flags;
    JSRegExp *re = js_get_regexp(ctx, this_val, true);
    JSString *str;
    JSValue t, ret, str_val, obj, val, groups;
    JSValue indices, indices_groups;
    uint8_t *re_bytecode;
    uint8_t **capture, *str_buf;
    int64_t last_index;
    const char *group_name_ptr;
    JSAtom group_name;
    JSProperty props[4]; // length, index, input, groups, in that order

    if (!re)
        return JS_EXCEPTION;

    str_val = JS_ToString(ctx, argv[0]);
    if (JS_IsException(str_val))
        return JS_EXCEPTION;

    ret = JS_EXCEPTION;
    obj = JS_NULL;
    groups = JS_UNDEFINED;
    indices = JS_UNDEFINED;
    indices_groups = JS_UNDEFINED;
    group_name = JS_ATOM_NULL;
    capture = NULL;

    val = JS_GetProperty(ctx, this_val, JS_ATOM_lastIndex);
    if (JS_IsException(val) || JS_ToLengthFree(ctx, &last_index, val))
        goto fail;

    re_bytecode = str8(re->bytecode);
    re_flags = lre_get_flags(re_bytecode);
    if ((re_flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)) == 0) {
        last_index = 0;
    }
    str = JS_VALUE_GET_STRING(str_val);
    capture_count = lre_get_capture_count(re_bytecode);
    // capture[] also holds the registers
    alloc_count = lre_get_alloc_count(re_bytecode);
    if (alloc_count > 0) {
        capture = js_malloc(ctx, sizeof(capture[0]) * alloc_count);
        if (!capture)
            goto fail;
    }
    shift = js_text_is_wide(str);
    str_buf = str8(str);
    if (last_index > js_text_length(str)) {
        rc = 2;
    } else {
        rc = js_lre_exec(ctx, capture, re_bytecode,
                         str_buf, last_index, js_text_length(str),
                         shift);
    }
    if (rc != 1) {
        if (rc >= 0) {
            if (rc == 2 || (re_flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))) {
                if (JS_SetProperty(ctx, this_val, JS_ATOM_lastIndex,
                                   js_int32(0)) < 0)
                    goto fail;
            }
        } else {
            switch(rc) {
            case LRE_RET_TIMEOUT:
                JS_ThrowInterrupted(ctx);
                break;
            case LRE_RET_MEMORY_ERROR:
                JS_ThrowOutOfMemory(ctx);
                break;
            case LRE_RET_BYTECODE_ERROR:
                JS_ThrowInternalError(ctx, "corrupted bytecode in regexp execution");
                break;
            default:
                abort();
            }
            goto fail;
        }
    } else {
        if (re_flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)) {
            if (JS_SetProperty(ctx, this_val, JS_ATOM_lastIndex,
                               js_int32((capture[1] - str_buf) >> shift)) < 0)
                goto fail;
        }
        js_regexp_note_match(ctx, str_val, JS_MKPTR(JS_TAG_STRING, re->bytecode),
                             (capture[0] - str_buf) >> shift);
        group_name_ptr = lre_get_groupnames(re_bytecode);
        if (group_name_ptr) {
            groups = JS_NewObjectProto(ctx, JS_NULL);
            if (JS_IsException(groups))
                goto fail;
        }
        if (re_flags & LRE_FLAG_INDICES) {
            indices = JS_NewArray(ctx);
            if (JS_IsException(indices))
                goto fail;
            if (group_name_ptr) {
                indices_groups = JS_NewObjectProto(ctx, JS_NULL);
                if (JS_IsException(indices_groups))
                    goto fail;
            }
        }
        index = (capture[0] - str_buf) >> shift;
        props[0].u.value = js_int32(capture_count); // length
        props[1].u.value = js_int32(index);         // index
        props[2].u.value = str_val;                 // input
        props[3].u.value = js_dup(groups);          // groups
        str_val = JS_UNDEFINED;
        obj = JS_NewObjectFromShape(ctx, js_dup_shape(ctx->regexp_result_shape),
                                    JS_CLASS_ARRAY, props);
        if (JS_IsException(obj))
            goto fail;
        prop_flags = JS_PROP_C_W_E | JS_PROP_THROW;
        for(i = 0; i < capture_count; i++) {
            uint8_t **match = &capture[2 * i];
            int start = -1;
            int end = -1;

            if (group_name_ptr && i > 0) {
                if (*group_name_ptr) {
                    /* XXX: slow, should create a shape when the regexp is
                       compiled */
                    group_name = JS_NewAtom(ctx, group_name_ptr);
                    if (group_name == JS_ATOM_NULL)
                        goto fail;
                }
                group_name_ptr += strlen(group_name_ptr) + LRE_GROUP_NAME_TRAILER_LEN;
            }

            if (match[0] && match[1]) {
                start = (match[0] - str_buf) >> shift;
                end = (match[1] - str_buf) >> shift;
            }

            if (!JS_IsUndefined(indices)) {
                JSValue val = JS_UNDEFINED;
                if (start != -1) {
                    val = JS_NewArray(ctx);
                    if (JS_IsException(val))
                        goto fail;
                    if (JS_DefinePropertyValueUint32(ctx, val, 0,
                                                     js_int32(start),
                                                     prop_flags) < 0) {
                        JS_FreeValue(ctx, val);
                        goto fail;
                    }
                    if (JS_DefinePropertyValueUint32(ctx, val, 1,
                                                     js_int32(end),
                                                     prop_flags) < 0) {
                        JS_FreeValue(ctx, val);
                        goto fail;
                    }
                }
                if (group_name != JS_ATOM_NULL &&
                    !JS_IsUndefined(indices_groups)) {
                    // keep the alternative of a duplicate group that matched
                    if (!JS_IsUndefined(val) ||
                        !JS_HasProperty(ctx, indices_groups, group_name)) {
                        if (JS_DefinePropertyValue(ctx, indices_groups,
                                                   group_name, js_dup(val),
                                                   prop_flags) < 0) {
                            JS_FreeValue(ctx, val);
                            goto fail;
                        }
                    }
                }
                if (JS_DefinePropertyValueUint32(ctx, indices, i, val,
                                                 prop_flags) < 0) {
                    goto fail;
                }
            }

            JSValue val = JS_UNDEFINED;
            if (start != -1) {
                val = js_sub_string(ctx, str, start, end);
                if (JS_IsException(val))
                    goto fail;
            }

            if (group_name != JS_ATOM_NULL) {
                /* duplicate named groups: matched alternative wins (see above) */
                if (!JS_IsUndefined(val) ||
                    !JS_HasProperty(ctx, groups, group_name)) {
                    if (JS_DefinePropertyValue(ctx, groups, group_name,
                                               js_dup(val), prop_flags) < 0) {
                        JS_FreeValue(ctx, val);
                        goto fail;
                    }
                }
                JS_FreeAtom(ctx, group_name);
                group_name = JS_ATOM_NULL;
            }

            if (JS_DefinePropertyValueUint32(ctx, obj, i, val, prop_flags) < 0)
                goto fail;
        }

        if (!JS_IsUndefined(indices)) {
            t = indices_groups, indices_groups = JS_UNDEFINED;
            if (JS_DefinePropertyValue(ctx, indices, JS_ATOM_groups,
                                       t, prop_flags) < 0) {
                goto fail;
            }
            t = indices, indices = JS_UNDEFINED;
            if (JS_DefinePropertyValue(ctx, obj, JS_ATOM_indices,
                                       t, prop_flags) < 0) {
                goto fail;
            }
        }
    }
    ret = obj;
    obj = JS_UNDEFINED;
fail:
    JS_FreeAtom(ctx, group_name);
    JS_FreeValue(ctx, indices_groups);
    JS_FreeValue(ctx, indices);
    JS_FreeValue(ctx, str_val);
    JS_FreeValue(ctx, groups);
    JS_FreeValue(ctx, obj);
    js_free(ctx, capture);
    return ret;
}

/* delete portions of a string that match a given regex */
static JSValue JS_RegExpDelete(JSContext *ctx, JSValueConst this_val, JSValue arg)
{
    JSRegExp *re = js_get_regexp(ctx, this_val, true);
    JSString *str;
    JSValue str_val, val;
    uint8_t *re_bytecode;
    int ret;
    uint8_t **capture, *str_buf;
    int alloc_count, shift, re_flags;
    int next_src_pos, start, end;
    int64_t last_index;
    StringBuffer b_s, *b = &b_s;

    if (!re)
        return JS_EXCEPTION;

    string_buffer_init(ctx, b, 0);

    capture = NULL;
    str_val = JS_ToString(ctx, arg);
    if (JS_IsException(str_val))
        goto fail;
    str = JS_VALUE_GET_STRING(str_val);
    val = JS_GetProperty(ctx, this_val, JS_ATOM_lastIndex);
    if (JS_IsException(val) || JS_ToLengthFree(ctx, &last_index, val))
        goto fail;
    re_bytecode = str8(re->bytecode);
    re_flags = lre_get_flags(re_bytecode);
    if ((re_flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)) == 0) {
        last_index = 0;
    }
    // capture[] also holds the registers
    alloc_count = lre_get_alloc_count(re_bytecode);
    if (alloc_count > 0) {
        capture = js_malloc(ctx, sizeof(capture[0]) * alloc_count);
        if (!capture)
            goto fail;
    }
    shift = js_text_is_wide(str);
    str_buf = str8(str);
    next_src_pos = 0;
    for (;;) {
        if (last_index > js_text_length(str))
            break;

        ret = js_lre_exec(ctx, capture, re_bytecode,
                       str_buf, last_index, js_text_length(str), shift);
        if (ret != 1) {
            if (ret >= 0) {
                if (ret == 2 || (re_flags & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY))) {
                    if (JS_SetProperty(ctx, this_val, JS_ATOM_lastIndex,
                                       js_int32(0)) < 0)
                        goto fail;
                }
            } else {
                switch(ret) {
                case LRE_RET_TIMEOUT:
                    JS_ThrowInterrupted(ctx);
                    break;
                case LRE_RET_MEMORY_ERROR:
                    JS_ThrowOutOfMemory(ctx);
                    break;
                case LRE_RET_BYTECODE_ERROR:
                    JS_ThrowInternalError(ctx, "corrupted bytecode in regexp execution");
                    break;
                default:
                    abort();
                }
                goto fail;
            }
            break;
        }
        start = (capture[0] - str_buf) >> shift;
        end = (capture[1] - str_buf) >> shift;
        js_regexp_note_match(ctx, str_val, JS_MKPTR(JS_TAG_STRING, re->bytecode), start);
        last_index = end;
        if (next_src_pos < start) {
            if (string_buffer_concat(b, str, next_src_pos, start))
                goto fail;
        }
        next_src_pos = end;
        if (!(re_flags & LRE_FLAG_GLOBAL)) {
            if (JS_SetProperty(ctx, this_val, JS_ATOM_lastIndex,
                               js_int32(end)) < 0)
                goto fail;
            break;
        }
        if (end == start) {
            if (!(re_flags & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS)) || (unsigned)end >= js_text_length(str) || !js_text_is_wide(str)) {
                end++;
            } else {
                string_getc(str, &end);
            }
        }
        last_index = end;
    }
    if (string_buffer_concat(b, str, next_src_pos, js_text_length(str)))
        goto fail;
    JS_FreeValue(ctx, str_val);
    js_free(ctx, capture);
    return string_buffer_end(b);
fail:
    JS_FreeValue(ctx, str_val);
    js_free(ctx, capture);
    string_buffer_free(b);
    return JS_EXCEPTION;
}

static JSValue JS_RegExpExec(JSContext *ctx, JSValueConst r, JSValueConst s)
{
    JSValue method, ret;

    method = JS_GetProperty(ctx, r, JS_ATOM_exec);
    if (JS_IsException(method))
        return method;
    if (JS_IsFunction(ctx, method)) {
        ret = JS_CallFree(ctx, method, r, 1, &s);
        if (JS_IsException(ret))
            return ret;
        if (!JS_IsObject(ret) && !JS_IsNull(ret)) {
            JS_FreeValue(ctx, ret);
            return JS_ThrowTypeError(ctx, "RegExp exec method must return an object or null");
        }
        return ret;
    }
    JS_FreeValue(ctx, method);
    return js_regexp_exec(ctx, r, 1, &s);
}

enum { REGEXP_NOWHERE = -1, REGEXP_THROWN = -2, REGEXP_ASK = -3 };
static int js_regexp_place(JSContext *ctx, JSValueConst rx, JSValueConst text, bool from_start);
static JSValue js_regexp_match_plain(JSContext *ctx, JSValueConst rx, JSValueConst text);

static JSValue js_regexp_test(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    JSValue val;
    bool ret;
    int place;

    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.test requires that |this| be an Object");
    place = js_regexp_place(ctx, this_val, argv[0], false);
    if (place != REGEXP_ASK)
        return place == REGEXP_THROWN ? JS_EXCEPTION : js_bool(place >= 0);
    val = JS_RegExpExec(ctx, this_val, argv[0]);
    if (JS_IsException(val))
        return JS_EXCEPTION;
    ret = !JS_IsNull(val);
    JS_FreeValue(ctx, val);
    return js_bool(ret);
}

static bool js_regexp_has_own_matches(JSContext *ctx, JSValueConst rx);

/// After a timeout or a termination while a global `match` or `replace` looks for matches, `lastIndex` is 0: JavaScriptCore
/// writes it before the first match and not at each one. What an `exec` of the script has written stays.
static void js_regexp_rewind(JSContext *ctx, JSValueConst rx)
{
    if (!JS_IsUncatchableError(ctx->rt->current_exception) || !js_get_regexp(ctx, rx, false) ||
        !js_regexp_has_own_matches(ctx, rx))
        return;
    JSValue error = JS_GetException(ctx);
    if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int32(0)) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_Throw(ctx, error);
}

static JSValue js_regexp_Symbol_match(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    // [Symbol.match](str)
    JSValueConst rx = this_val;
    JSValue A, S, flags, result, matchStr;
    int global, n, fullUnicode, isEmpty;
    JSString *p;

    if (!JS_IsObject(rx))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@match requires that |this| be an Object");

    A = JS_UNDEFINED;
    flags = JS_UNDEFINED;
    result = JS_UNDEFINED;
    matchStr = JS_UNDEFINED;
    S = JS_ToString(ctx, argv[0]);
    if (JS_IsException(S))
        goto exception;

    A = js_regexp_match_plain(ctx, rx, S);
    if (!JS_IsUninitialized(A)) {
        JS_FreeValue(ctx, S);
        return A;
    }
    A = JS_UNDEFINED;
    flags = JS_GetProperty(ctx, rx, JS_ATOM_flags);
    if (JS_IsException(flags))
        goto exception;
    flags = JS_ToStringFree(ctx, flags);
    if (JS_IsException(flags))
        goto exception;
    p = JS_VALUE_GET_STRING(flags);

    global = (-1 != string_indexof_char(p, 'g', 0));
    if (!global) {
        A = JS_RegExpExec(ctx, rx, S);
    } else {
        // 'v' flag implies full Unicode, like 'u'
        fullUnicode = (string_indexof_char(p, 'u', 0) >= 0 ||
                       string_indexof_char(p, 'v', 0) >= 0);

        if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int32(0)) < 0)
            goto exception;
        A = JS_NewArray(ctx);
        if (JS_IsException(A))
            goto exception;
        n = 0;
        for(;;) {
            JS_FreeValue(ctx, result);
            result = JS_RegExpExec(ctx, rx, S);
            if (JS_IsException(result)) {
                js_regexp_rewind(ctx, rx);
                goto exception;
            }
            if (JS_IsNull(result))
                break;
            matchStr = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, result, 0));
            if (JS_IsException(matchStr))
                goto exception;
            isEmpty = JS_IsEmptyString(matchStr);
            if (JS_CreateDataPropertyUint32(ctx, A, n++, matchStr, JS_PROP_THROW) < 0)
                goto exception;
            if (isEmpty) {
                int64_t thisIndex, nextIndex;
                if (JS_ToLengthFree(ctx, &thisIndex,
                                    JS_GetProperty(ctx, rx, JS_ATOM_lastIndex)) < 0)
                    goto exception;
                p = JS_VALUE_GET_STRING(S);
                nextIndex = string_advance_index(p, thisIndex, fullUnicode);
                if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int64(nextIndex)) < 0)
                    goto exception;
            }
        }
        if (n == 0) {
            JS_FreeValue(ctx, A);
            A = JS_NULL;
        }
    }
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, S);
    return A;

exception:
    JS_FreeValue(ctx, A);
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, S);
    return JS_EXCEPTION;
}

typedef struct JSRegExpStringIteratorData {
    JSValue iterating_regexp;
    JSValue iterated_string;
    bool global;
    bool unicode;
    int done;
} JSRegExpStringIteratorData;

static void js_regexp_string_iterator_finalizer(JSRuntime *rt,
                                                JSValueConst val)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSRegExpStringIteratorData *it = js_fields(p, regexp_string_iterator_data);
    if (it) {
        JS_FreeValueRT(rt, it->iterating_regexp);
        JS_FreeValueRT(rt, it->iterated_string);
        js_free_rt(rt, it);
    }
}

static void js_regexp_string_iterator_mark(JSRuntime *rt, JSValueConst val,
                                           JS_MarkFunc *mark_func)
{
    JSObject *p = JS_VALUE_GET_OBJ(val);
    JSRegExpStringIteratorData *it = js_fields(p, regexp_string_iterator_data);
    if (it) {
        JS_MarkValue(rt, it->iterating_regexp, mark_func);
        JS_MarkValue(rt, it->iterated_string, mark_func);
    }
}

static JSValue js_regexp_string_iterator_next(JSContext *ctx,
                                              JSValueConst this_val,
                                              int argc, JSValueConst *argv,
                                              int *pdone, int magic)
{
    JSRegExpStringIteratorData *it;
    JSValue R, S;
    JSValue matchStr = JS_UNDEFINED, match = JS_UNDEFINED;
    JSString *sp;

    it = JS_GetOpaque2(ctx, this_val, JS_CLASS_REGEXP_STRING_ITERATOR);
    if (!it)
        goto exception;
    if (it->done) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    R = it->iterating_regexp;
    S = it->iterated_string;
    match = JS_RegExpExec(ctx, R, S);
    if (JS_IsException(match))
        goto exception;
    if (JS_IsNull(match)) {
        it->done = true;
        *pdone = true;
        return JS_UNDEFINED;
    } else if (it->global) {
        matchStr = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, match, 0));
        if (JS_IsException(matchStr))
            goto exception;
        if (JS_IsEmptyString(matchStr)) {
            int64_t thisIndex, nextIndex;
            if (JS_ToLengthFree(ctx, &thisIndex,
                                JS_GetProperty(ctx, R, JS_ATOM_lastIndex)) < 0)
                goto exception;
            sp = JS_VALUE_GET_STRING(S);
            nextIndex = string_advance_index(sp, thisIndex, it->unicode);
            if (JS_SetProperty(ctx, R, JS_ATOM_lastIndex, js_int64(nextIndex)) < 0)
                goto exception;
        }
        JS_FreeValue(ctx, matchStr);
    } else {
        it->done = true;
    }
    *pdone = false;
    return match;
 exception:
    JS_FreeValue(ctx, match);
    JS_FreeValue(ctx, matchStr);
    *pdone = false;
    return JS_EXCEPTION;
}

static JSValue js_regexp_Symbol_matchAll(JSContext *ctx, JSValueConst this_val,
                                         int argc, JSValueConst *argv)
{
    // [Symbol.matchAll](str)
    JSValueConst R = this_val;
    JSValue S, C, flags, matcher, iter;
    JSValueConst args[2];
    JSString *strp;
    int64_t lastIndex;
    JSRegExpStringIteratorData *it;

    if (!JS_IsObject(R))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@matchAll requires that |this| be an Object");

    C = JS_UNDEFINED;
    flags = JS_UNDEFINED;
    matcher = JS_UNDEFINED;
    iter = JS_UNDEFINED;

    S = JS_ToString(ctx, argv[0]);
    if (JS_IsException(S))
        goto exception;
    C = JS_SpeciesConstructor(ctx, R, ctx->regexp_ctor);
    if (JS_IsException(C))
        goto exception;
    flags = JS_ToStringFree(ctx, JS_GetProperty(ctx, R, JS_ATOM_flags));
    if (JS_IsException(flags))
        goto exception;
    args[0] = R;
    args[1] = flags;
    matcher = JS_CallConstructor(ctx, C, 2, args);
    if (JS_IsException(matcher))
        goto exception;
    if (JS_ToLengthFree(ctx, &lastIndex,
                        JS_GetProperty(ctx, R, JS_ATOM_lastIndex)))
        goto exception;
    if (JS_SetProperty(ctx, matcher, JS_ATOM_lastIndex, js_int64(lastIndex)) < 0)
        goto exception;

    iter = JS_NewObjectClass(ctx, JS_CLASS_REGEXP_STRING_ITERATOR);
    if (JS_IsException(iter))
        goto exception;
    it = js_malloc(ctx, sizeof(*it));
    if (!it)
        goto exception;
    it->iterating_regexp = matcher;
    it->iterated_string = S;
    strp = JS_VALUE_GET_STRING(flags);
    it->global = string_indexof_char(strp, 'g', 0) >= 0;
    it->unicode = string_indexof_char(strp, 'u', 0) >= 0 ||
                  string_indexof_char(strp, 'v', 0) >= 0;
    it->done = false;
    JS_SetOpaqueInternal(iter, it);

    JS_FreeValue(ctx, C);
    JS_FreeValue(ctx, flags);
    return iter;
 exception:
    JS_FreeValue(ctx, S);
    JS_FreeValue(ctx, C);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, matcher);
    JS_FreeValue(ctx, iter);
    return JS_EXCEPTION;
}

typedef struct ValueBuffer {
    JSContext *ctx;
    JSValue *arr;
    JSValue def[4];
    int len;
    int size;
    int error_status;
} ValueBuffer;

static int value_buffer_init(JSContext *ctx, ValueBuffer *b)
{
    b->ctx = ctx;
    b->len = 0;
    b->size = 4;
    b->error_status = 0;
    b->arr = b->def;
    return 0;
}

static void value_buffer_free(ValueBuffer *b)
{
    while (b->len > 0)
        JS_FreeValue(b->ctx, b->arr[--b->len]);
    if (b->arr != b->def)
        js_free(b->ctx, b->arr);
    b->arr = b->def;
    b->size = 4;
}

static int value_buffer_append(ValueBuffer *b, JSValue val)
{
    if (b->error_status)
        return -1;

    if (b->len >= b->size) {
        int new_size = (b->len + (b->len >> 1) + 31) & ~16;
        JSValue *new_arr;

        if (b->arr == b->def) {
            new_arr = js_realloc(b->ctx, NULL, sizeof(*b->arr) * new_size);
            if (new_arr)
                memcpy(new_arr, b->def, sizeof b->def);
        } else {
            new_arr = js_realloc(b->ctx, b->arr, sizeof(*b->arr) * new_size);
        }
        if (!new_arr) {
            value_buffer_free(b);
            JS_FreeValue(b->ctx, val);
            b->error_status = -1;
            return -1;
        }
        b->arr = new_arr;
        b->size = new_size;
    }
    b->arr[b->len++] = val;
    return 0;
}

static int js_is_standard_regexp(JSContext *ctx, JSValueConst rx)
{
    JSValue val;
    int res;

    val = JS_GetProperty(ctx, rx, JS_ATOM_constructor);
    if (JS_IsException(val))
        return -1;
    // rx.constructor === RegExp
    res = js_same_value(ctx, val, ctx->regexp_ctor);
    JS_FreeValue(ctx, val);
    if (res) {
        val = JS_GetProperty(ctx, rx, JS_ATOM_exec);
        if (JS_IsException(val))
            return -1;
        // rx.exec === RE_exec
        res = JS_IsCFunction(ctx, val, js_regexp_exec, 0);
        JS_FreeValue(ctx, val);
    }
    return res;
}

/// Whether `exec` of this object is the one of the engine, seen without running a getter or a trap. Only then are the
/// results of a replacement real matches.
static bool js_regexp_has_own_matches(JSContext *ctx, JSValueConst rx)
{
    JSObject *p = JS_VALUE_GET_OBJ(rx);
    JSObject *proto = p->shape->proto;
    JSProperty *pr;
    JSShapeProperty *prs;

    if (!proto || !js_same_value(ctx, JS_MKPTR(JS_TAG_OBJECT, proto), ctx->class_proto[JS_CLASS_REGEXP]))
        return false;
    if (find_own_property1(p, JS_ATOM_exec))
        return false;
    prs = find_own_property(&pr, proto, JS_ATOM_exec);
    return prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_NORMAL &&
        JS_IsCFunction(ctx, pr->u.value, js_regexp_exec, 0);
}

static JSValue js_regexp_Symbol_replace(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv);

/// What a method that reads `flags` and matches reads of `RegExp.prototype`: `exec`, the getter of `flags` and the eight getters which that one
/// asks. The last one is only for `replace`, which answers before it has been looked up, and may be missing: it is made when somebody first asks for it.
static const struct { JSAtom name; int flag; } js_regexp_asked[] = {
    { JS_ATOM_exec, 0 }, { JS_ATOM_flags, 0 },
    { JS_ATOM_hasIndices, LRE_FLAG_INDICES }, { JS_ATOM_global, LRE_FLAG_GLOBAL }, { JS_ATOM_ignoreCase, LRE_FLAG_IGNORECASE },
    { JS_ATOM_multiline, LRE_FLAG_MULTILINE }, { JS_ATOM_dotAll, LRE_FLAG_DOTALL }, { JS_ATOM_unicode, LRE_FLAG_UNICODE },
    { JS_ATOM_unicodeSets, LRE_FLAG_UNICODE_SETS }, { JS_ATOM_sticky, LRE_FLAG_STICKY }, { JS_ATOM_Symbol_replace, 0 },
};
enum { REGEXP_EXEC, REGEXP_FLAGS, REGEXP_REPLACE = countof(js_regexp_asked) - 1, REGEXP_MISSING = UINT8_MAX };

/// Finds the places of these properties. A method that is not made yet is left to the usual way, which makes it. That changes the layout.
static no_inline bool js_regexp_find_places(JSContext *ctx, JSObject *proto)
{
    if (ctx->regexp_looks >= 16 || js_is_exotic(proto))
        return false;
    ctx->regexp_looks++;
    js_free_shape_null(ctx->rt, ctx->regexp_proto_shape);
    ctx->regexp_proto_shape = NULL;
    for (int i = 0; i < countof(js_regexp_asked); i++) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, proto, js_regexp_asked[i].name);
        bool found = prs && (prs->flags & JS_PROP_TMASK) == (i == REGEXP_EXEC || i == REGEXP_REPLACE ? JS_PROP_NORMAL : JS_PROP_GETSET) && pr - proto->prop < REGEXP_MISSING;
        if (!found && i != REGEXP_REPLACE)
            return false;
        ctx->regexp_places[i] = found ? pr - proto->prop : REGEXP_MISSING;
    }
    ctx->regexp_proto_shape = js_dup_shape(proto->shape);
    return true;
}

/// A function of the engine and of this realm: the one of another realm notes its matches and throws its errors there.
static inline bool js_is_own_builtin(JSContext *ctx, const JSObject *p)
{
    return p && js_class_of(p) == JS_CLASS_C_FUNCTION && js_fields(p, cfunc).realm == ctx;
}

static inline bool js_is_own_method(JSContext *ctx, JSValueConst v, JSCFunction *function)
{
    return JS_VALUE_GET_TAG(v) == JS_TAG_OBJECT && js_is_own_builtin(ctx, JS_VALUE_GET_OBJ(v))
        && js_fields(JS_VALUE_GET_OBJ(v), cfunc).c_function.generic == function;
}

/// Whether nobody hears that `replaceAll` reads `Symbol.match` of this expression. What it reads does not matter: an expression with `g` passes
/// as an expression and as anything else.
static bool js_regexp_has_plain_match(JSObject *p)
{
    JSProperty *pr;
    JSShapeProperty *prs = js_class_of(p) == JS_CLASS_REGEXP && p->shape->proto ? find_own_property(&pr, p->shape->proto, JS_ATOM_Symbol_match) : NULL;
    return prs && (prs->flags & JS_PROP_TMASK) != JS_PROP_GETSET;
}

/// Throws what `lre_exec` could not end.
static no_inline void js_regexp_throw(JSContext *ctx, int rc)
{
    if (rc == LRE_RET_TIMEOUT)
        JS_ThrowInterrupted(ctx);
    else if (rc == LRE_RET_MEMORY_ERROR)
        JS_ThrowOutOfMemory(ctx);
    else
        JS_ThrowInternalError(ctx, "corrupted bytecode in regexp execution");
}

#ifdef LOKMA_CORE
/// For the host (`glue/`), which matches letters of its own: `compiled` is js_regexp_compiled_of(). js_regexp_run: 1, 0, or -1 with an exception; `capture` has js_regexp_registers_of() words.
static int js_regexp_groups_of(JSValueConst compiled) { return lre_get_capture_count(str8(JS_VALUE_GET_STRING(compiled))); }
static int js_regexp_registers_of(JSValueConst compiled) { return lre_get_alloc_count(str8(JS_VALUE_GET_STRING(compiled))); }
static int js_regexp_run(JSContext *ctx, uint8_t **capture, JSValueConst compiled, const void *letters, int start, int length, int shift)
{
    int result = lre_exec(capture, str8(JS_VALUE_GET_STRING(compiled)), letters, start, length, shift, ctx);
    if (result < 0)
        js_regexp_throw(ctx, result);
    return result < 0 ? -1 : result;
}

#endif
/// Whether reading `flags` of this expression and matching with it run nothing but the engine. The layouts say that every property is where
/// it was and of the same kind, but nothing about values: those are compared at each call.
static bool js_regexp_matches_plainly(JSContext *ctx, JSObject *p)
{
    if (js_class_of(p) != JS_CLASS_REGEXP || p->shape != ctx->regexp_shape)
        return false;
    JSObject *proto = p->shape->proto;
    if (unlikely(proto->shape != ctx->regexp_proto_shape) && !js_regexp_find_places(ctx, proto))
        return false;
    const JSProperty *at = proto->prop;
    const uint8_t *places = ctx->regexp_places;
    if (!js_is_own_method(ctx, at[places[REGEXP_EXEC]].u.value, js_regexp_exec))
        return false;
    for (int i = REGEXP_FLAGS; i < REGEXP_REPLACE; i++) {
        JSObject *getter = at[places[i]].u.getset.getter;
        if (!js_is_own_builtin(ctx, getter))
            return false;
        if (i == REGEXP_FLAGS ? js_fields(getter, cfunc).c_function.getter != js_regexp_get_flags
                              : js_fields(getter, cfunc).c_function.getter_magic != js_regexp_get_flag || js_fields(getter, cfunc).magic != js_regexp_asked[i].flag)
            return false;
    }
    return true;
}

/// The same for `replace`, whose method nobody has looked up yet.
static bool js_regexp_is_untouched(JSContext *ctx, JSObject *p)
{
    if (!js_regexp_matches_plainly(ctx, p))
        return false;
    int place = ctx->regexp_places[REGEXP_REPLACE];
    return place != REGEXP_MISSING && js_is_own_method(ctx, p->shape->proto->prop[place].u.value, js_regexp_Symbol_replace);
}

/// Whether there is a `$` in a replacement. Most are a few letters long.
static bool js_has_dollar(JSString *by)
{
    if (js_text_is_wide(by) || js_text_length(by) > 8)
        return string_indexof_char(by, '$', 0) >= 0;
    for (uint32_t i = 0; i < js_text_length(by); i++)
        if (str8(by)[i] == '$')
            return true;
    return false;
}

/// The rest of `js_regexp_replace_plain`, from the first match on. `lre_exec` begins to count anew each time, so the loop has to ask for itself
/// whether to stop. When the result fails, the matching goes on without it: `RegExp` remembers the last match, as in the usual way. The buffer
/// grows with the result, which can be far shorter than the text.
static no_inline JSValue js_regexp_replace_found(JSContext *ctx, JSValueConst text, JSObject *p, JSString *with, uint8_t **capture)
{
    const uint8_t *code = str8(js_fields(p, regexp).bytecode);
    JSString *string = JS_VALUE_GET_STRING(text);
    StringBuffer b_s, *b = &b_s;
    bool by_code_points = lre_get_flags(code) & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS);
    uint8_t *characters = str8(string);
    int shift = js_text_is_wide(string), copied = 0, rc;
    string_buffer_init(ctx, b, max_int((capture[0] - characters) >> shift, min_int(js_text_length(string), 1024)));
    do {
        int start = (capture[0] - characters) >> shift, end = (capture[1] - characters) >> shift;
        js_regexp_note_match(ctx, text, JS_MKPTR(JS_TAG_STRING, js_fields(p, regexp).bytecode), start);
        if (start >= copied) {
            string_buffer_concat(b, string, copied, start);
            string_buffer_concat(b, with, 0, js_text_length(with));
            copied = end;
        }
        int64_t from = end > start ? end : string_advance_index(string, end, by_code_points);
        p->prop[0].u.value = js_int32(from);
        if (js_poll_interrupts(ctx)) {
            p->prop[0].u.value = js_int32(0);
            string_buffer_free(b);
            return JS_EXCEPTION;
        }
        rc = from > js_text_length(string) ? 0 : js_lre_exec(ctx, capture, code, characters, from, js_text_length(string), shift);
    } while (rc == 1);
    if (rc < 0) {
        string_buffer_free(b);
        if (rc == LRE_RET_TIMEOUT)
            p->prop[0].u.value = js_int32(0);
        js_regexp_throw(ctx, rc);
        return JS_EXCEPTION;
    }
    p->prop[0].u.value = js_int32(0);
    string_buffer_concat(b, string, copied, js_text_length(string));
    return string_buffer_end(b);
}

/// `text.replace(rx, by)` for a global expression and a replacement without `$`, when no script can see how it is done.
/// Otherwise `JS_UNINITIALIZED`, and nothing has happened. Each match is looked for only once.
static JSValue js_regexp_replace_plain(JSContext *ctx, JSValueConst text, JSValueConst rx, JSValueConst by)
{
    JSObject *p = JS_VALUE_GET_OBJ(rx);
    uint8_t *capture[16];
    if (!js_regexp_is_untouched(ctx, p))
        return JS_UNINITIALIZED;
    const uint8_t *code = str8(js_fields(p, regexp).bytecode);
    JSString *string = JS_VALUE_GET_STRING(text), *with = JS_VALUE_GET_STRING(by);
    if ((lre_get_flags(code) & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY)) != LRE_FLAG_GLOBAL || lre_get_alloc_count(code) > countof(capture)
        || JS_VALUE_GET_TAG(p->prop[0].u.value) != JS_TAG_INT || js_has_dollar(with))
        return JS_UNINITIALIZED;
    p->prop[0].u.value = js_int32(0);
    int rc = js_lre_exec(ctx, capture, code, str8(string), 0, js_text_length(string), js_text_is_wide(string));
    if (rc == 1)
        return js_regexp_replace_found(ctx, text, p, with, capture);
    if (unlikely(rc < 0)) {
        js_regexp_throw(ctx, rc);
        return JS_EXCEPTION;
    }
    return js_dup(text);
}

/// Where an expression matches, for those who throw the list of the match away. Only for an expression as it was born, whose `exec` is the
/// one of the engine and of this realm, with a whole number in `lastIndex` and a flat text: then no script can see that `exec` was not called.
/// Otherwise `REGEXP_ASK`, and nothing has happened. `from_start` is `search`, which puts `lastIndex` back unless it is stopped.
static int js_regexp_place(JSContext *ctx, JSValueConst rx, JSValueConst text, bool from_start)
{
    JSObject *p = JS_VALUE_GET_OBJ(rx);
    uint8_t *capture[16];
    JSProperty *exec;
    if (js_class_of(p) != JS_CLASS_REGEXP || p->shape != ctx->regexp_shape || JS_VALUE_GET_TAG(text) != JS_TAG_STRING
        || JS_VALUE_GET_TAG(p->prop[0].u.value) != JS_TAG_INT)
        return REGEXP_ASK;
    const JSShapeProperty *prs = find_own_property(&exec, p->shape->proto, JS_ATOM_exec);
    if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || !js_is_own_method(ctx, exec->u.value, js_regexp_exec))
        return REGEXP_ASK;
    const uint8_t *code = str8(js_fields(p, regexp).bytecode);
    if (lre_get_alloc_count(code) > countof(capture))
        return REGEXP_ASK;
    JSString *string = JS_VALUE_GET_STRING(text);
    uint8_t *characters = str8(string);
    int shift = js_text_is_wide(string), from = 0, rc;
    bool moves = !from_start && (lre_get_flags(code) & (LRE_FLAG_GLOBAL | LRE_FLAG_STICKY));
    if (moves)
        from = max_int(JS_VALUE_GET_INT(p->prop[0].u.value), 0);
    rc = from > js_text_length(string) ? 0 : js_lre_exec(ctx, capture, code, characters, from, js_text_length(string), shift);
    if (unlikely(rc < 0)) {
        if (from_start)
            p->prop[0].u.value = js_int32(0);
        js_regexp_throw(ctx, rc);
        return REGEXP_THROWN;
    }
    if (moves)
        p->prop[0].u.value = js_int32(rc == 1 ? (capture[1] - characters) >> shift : 0);
    if (rc != 1)
        return REGEXP_NOWHERE;
    int start = (capture[0] - characters) >> shift;
    js_regexp_note_match(ctx, text, JS_MKPTR(JS_TAG_STRING, js_fields(p, regexp).bytecode), start);
    return start;
}

#ifdef LOKMA_CORE
/// `replace` with a function, when no script can see how the matches are found. Otherwise `JS_UNINITIALIZED`: here always.
static JSValue js_regexp_replace_by_function(JSContext *ctx, JSValueConst text, JSValueConst rx, JSValueConst by) { return JS_UNINITIALIZED; }

#endif
static JSValue js_regexp_Symbol_replace(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    // [Symbol.replace](str, rep)
    JSValueConst rx = this_val, rep = argv[1];
    JSValueConst args[6];
    JSValue flags, str, rep_val, matched, tab, rep_str, namedCaptures, res, pattern;
    JSString *p, *sp, *rp;
    StringBuffer b_s, *b = &b_s;
    ValueBuffer v_b, *results = &v_b;
    int nextSourcePosition, n, j, functionalReplace, is_global, fullUnicode;
    uint32_t nCaptures;
    int64_t position;

    if (!JS_IsObject(rx))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@replace requires that |this| be an Object");

    string_buffer_init(ctx, b, 0);
    value_buffer_init(ctx, results);

    rep_val = JS_UNDEFINED;
    matched = JS_UNDEFINED;
    tab = JS_UNDEFINED;
    flags = JS_UNDEFINED;
    rep_str = JS_UNDEFINED;
    namedCaptures = JS_UNDEFINED;
    pattern = JS_UNDEFINED;

    str = JS_ToString(ctx, argv[0]);
    if (JS_IsException(str))
        goto exception;

    sp = JS_VALUE_GET_STRING(str);
    rp = NULL;
    functionalReplace = JS_IsFunction(ctx, rep);
    if (!functionalReplace) {
        rep_val = JS_ToString(ctx, rep);
        if (JS_IsException(rep_val))
            goto exception;
        rp = JS_VALUE_GET_STRING(rep_val);
#ifdef LOKMA_CORE
    } else {
        res = js_regexp_replace_by_function(ctx, str, rx, rep);
        if (!JS_IsUninitialized(res))
            goto done;
#endif
    }

    flags = JS_GetProperty(ctx, rx, JS_ATOM_flags);
    if (JS_IsException(flags))
        goto exception;
    flags = JS_ToStringFree(ctx, flags);
    if (JS_IsException(flags))
        goto exception;
    p = JS_VALUE_GET_STRING(flags);

    fullUnicode = 0;
    is_global = (-1 != string_indexof_char(p, 'g', 0));
    if (is_global) {
        // 'v' flag implies full Unicode, like 'u'
        fullUnicode = (string_indexof_char(p, 'u', 0) >= 0 ||
                       string_indexof_char(p, 'v', 0) >= 0);
        if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int32(0)) < 0)
            goto exception;
    }

    if (rp && js_text_length(rp) == 0 && is_global && js_is_standard_regexp(ctx, rx)) {
        /* use faster version for simple cases */
        res = JS_RegExpDelete(ctx, rx, str);
        goto done;
    }
    for(;;) {
        JSValue result;
        result = JS_RegExpExec(ctx, rx, str);
        if (JS_IsException(result)) {
            if (is_global)
                js_regexp_rewind(ctx, rx);
            goto exception;
        }
        if (JS_IsNull(result))
            break;
        if (value_buffer_append(results, result) < 0)
            goto exception;
        if (!is_global)
            break;
        JS_FreeValue(ctx, matched);
        matched = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, result, 0));
        if (JS_IsException(matched))
            goto exception;
        if (JS_IsEmptyString(matched)) {
            /* always advance of at least one char */
            int64_t thisIndex, nextIndex;
            if (JS_ToLengthFree(ctx, &thisIndex, JS_GetProperty(ctx, rx, JS_ATOM_lastIndex)) < 0)
                goto exception;
            nextIndex = string_advance_index(sp, thisIndex, fullUnicode);
            if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int64(nextIndex)) < 0)
                goto exception;
        }
    }
    if (functionalReplace && is_global) {
        JSRegExp *re = js_get_regexp(ctx, rx, false);
#ifndef LOKMA_CORE
        if (re && js_regexp_has_own_matches(ctx, rx) &&
            JS_VALUE_GET_TAG(ctx->legacy_bytecode) == JS_TAG_STRING &&
            JS_VALUE_GET_STRING(ctx->legacy_bytecode) == re->bytecode &&
            JS_VALUE_GET_STRING(ctx->legacy_input) == sp) {
            pattern = js_dup(ctx->legacy_bytecode);
        }
#else
        if (re && js_regexp_has_own_matches(ctx, rx) && js_regexp_was_last(ctx, rx, str))
            pattern = js_dup(js_regexp_compiled_of(re));
#endif
    }
    nextSourcePosition = 0;
    for(j = 0; j < results->len; j++) {
        JSValue result;
        result = results->arr[j];
        if (js_poll_round(ctx, j))
            goto exception;
        if (js_get_length32(ctx, &nCaptures, result) < 0)
            goto exception;
        JS_FreeValue(ctx, matched);
        matched = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, result, 0));
        if (JS_IsException(matched))
            goto exception;
        if (JS_ToLengthFree(ctx, &position, JS_GetProperty(ctx, result, JS_ATOM_index)))
            goto exception;
        if (nCaptures > 1 << 28) {
            JS_ThrowRangeError(ctx, "Out of memory");
            goto exception;
        }
        if (position > js_text_length(sp))
            position = js_text_length(sp);
        else if (position < 0)
            position = 0;
        /* ignore substition if going backward (can happen
           with custom regexp object) */
        JS_FreeValue(ctx, tab);
        tab = JS_NewArray(ctx);
        if (JS_IsException(tab))
            goto exception;
        if (JS_DefinePropertyValueInt64Const(ctx, tab, 0, matched,
                                             JS_PROP_C_W_E | JS_PROP_THROW) < 0)
            goto exception;
        for(n = 1; n < nCaptures; n++) {
            JSValue capN;
            capN = JS_GetPropertyInt64(ctx, result, n);
            if (JS_IsException(capN))
                goto exception;
            if (!JS_IsUndefined(capN)) {
                capN = JS_ToStringFree(ctx, capN);
                if (JS_IsException(capN))
                    goto exception;
            }
            if (JS_DefinePropertyValueInt64(ctx, tab, n, capN,
                                            JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                goto exception;
        }
        JS_FreeValue(ctx, namedCaptures);
        namedCaptures = JS_GetProperty(ctx, result, JS_ATOM_groups);
        if (JS_IsException(namedCaptures))
            goto exception;
        if (functionalReplace) {
            if (JS_DefinePropertyValueInt64(ctx, tab, n++, js_int32(position), JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                goto exception;
            if (JS_DefinePropertyValueInt64Const(ctx, tab, n++, str, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                goto exception;
            if (!JS_IsUndefined(namedCaptures)) {
                if (JS_DefinePropertyValueInt64Const(ctx, tab, n++, namedCaptures, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                    goto exception;
            }
            args[0] = JS_UNDEFINED;
            args[1] = tab;
            if (!JS_IsUndefined(pattern))
                js_regexp_note_match(ctx, str, pattern, position);
            JS_FreeValue(ctx, rep_str);
            rep_str = JS_ToStringFree(ctx, js_function_apply(ctx, rep, 2, args, 0));
        } else {
            JSValue namedCaptures1;
            if (!JS_IsUndefined(namedCaptures)) {
                namedCaptures1 = JS_ToObject(ctx, namedCaptures);
                if (JS_IsException(namedCaptures1))
                    goto exception;
            } else {
                namedCaptures1 = JS_UNDEFINED;
            }
            args[0] = matched;
            args[1] = str;
            args[2] = js_int32(position);
            args[3] = tab;
            args[4] = namedCaptures1;
            args[5] = rep_val;
            JS_FreeValue(ctx, rep_str);
            rep_str = js_string___GetSubstitution(ctx, JS_UNDEFINED, 6, args);
            JS_FreeValue(ctx, namedCaptures1);
        }
        if (JS_IsException(rep_str))
            goto exception;
        if (position >= nextSourcePosition) {
            string_buffer_concat(b, sp, nextSourcePosition, position);
            string_buffer_concat_value(b, rep_str);
            nextSourcePosition = position + js_text_length(JS_VALUE_GET_STRING(matched));
        }
    }
    string_buffer_concat(b, sp, nextSourcePosition, js_text_length(sp));
    res = string_buffer_end(b);
    goto done1;

exception:
    res = JS_EXCEPTION;
done:
    string_buffer_free(b);
done1:
    value_buffer_free(results);
    JS_FreeValue(ctx, rep_val);
    JS_FreeValue(ctx, matched);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, tab);
    JS_FreeValue(ctx, rep_str);
    JS_FreeValue(ctx, namedCaptures);
    JS_FreeValue(ctx, pattern);
    JS_FreeValue(ctx, str);
    return res;
}

static JSValue js_regexp_Symbol_search(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    JSValueConst rx = this_val;
    JSValue str, previousLastIndex, currentLastIndex, result, index;

    if (!JS_IsObject(rx))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@search requires that |this| be an Object");
    int place = js_regexp_place(ctx, rx, argv[0], true);
    if (place != REGEXP_ASK)
        return place == REGEXP_THROWN ? JS_EXCEPTION : js_int32(place);

    result = JS_UNDEFINED;
    currentLastIndex = JS_UNDEFINED;
    previousLastIndex = JS_UNDEFINED;
    str = JS_ToString(ctx, argv[0]);
    if (JS_IsException(str))
        goto exception;

    previousLastIndex = JS_GetProperty(ctx, rx, JS_ATOM_lastIndex);
    if (JS_IsException(previousLastIndex))
        goto exception;

    if (!js_same_value(ctx, previousLastIndex, js_int32(0))) {
        if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, js_int32(0)) < 0) {
            goto exception;
        }
    }
    result = JS_RegExpExec(ctx, rx, str);
    if (JS_IsException(result))
        goto exception;
    currentLastIndex = JS_GetProperty(ctx, rx, JS_ATOM_lastIndex);
    if (JS_IsException(currentLastIndex))
        goto exception;
    if (js_same_value(ctx, currentLastIndex, previousLastIndex)) {
        JS_FreeValue(ctx, previousLastIndex);
    } else {
        if (JS_SetProperty(ctx, rx, JS_ATOM_lastIndex, previousLastIndex) < 0) {
            previousLastIndex = JS_UNDEFINED;
            goto exception;
        }
    }
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, currentLastIndex);

    if (JS_IsNull(result)) {
        return js_int32(-1);
    } else {
        index = JS_GetProperty(ctx, result, JS_ATOM_index);
        JS_FreeValue(ctx, result);
        return index;
    }

exception:
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, currentLastIndex);
    JS_FreeValue(ctx, previousLastIndex);
    return JS_EXCEPTION;
}

/// Puts a piece of the text at the end of a new list that nobody else has.
static int js_regexp_add_piece(JSContext *ctx, JSValue list, JSString *string, int start, int end)
{
    JSValue piece = js_sub_string(ctx, string, start, end);
    return JS_IsException(piece) ? -1 : add_fast_array_element(ctx, JS_VALUE_GET_OBJ(list), piece, JS_PROP_THROW);
}

/// All matches of an expression with `g`, when no script can see how they are found. Otherwise `JS_UNINITIALIZED`, and nothing has happened.
/// `lastIndex` and what `RegExp` remembers go the way of `exec`, also when it is stopped or there is no memory.
static JSValue js_regexp_match_plain(JSContext *ctx, JSValueConst rx, JSValueConst text)
{
    JSObject *p = JS_VALUE_GET_OBJ(rx);
    uint8_t *capture[16];
    if (js_class_of(p) != JS_CLASS_REGEXP)
        return JS_UNINITIALIZED;
    const uint8_t *code = str8(js_fields(p, regexp).bytecode);
    int flags = lre_get_flags(code);
    if (!(flags & LRE_FLAG_GLOBAL) || lre_get_alloc_count(code) > countof(capture) || !js_regexp_matches_plainly(ctx, p)
        || JS_VALUE_GET_TAG(text) != JS_TAG_STRING || JS_VALUE_GET_TAG(p->prop[0].u.value) != JS_TAG_INT)
        return JS_UNINITIALIZED;
    bool by_code_points = flags & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS), found = false;
    JSString *string = JS_VALUE_GET_STRING(text);
    uint8_t *characters = str8(string);
    int shift = js_text_is_wide(string), rc;
    int64_t from = 0;
    p->prop[0].u.value = js_int32(0);
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list))
        return list;
    for (;;) {
        rc = from > js_text_length(string) ? 0 : js_lre_exec(ctx, capture, code, characters, from, js_text_length(string), shift);
        if (rc != 1)
            break;
        found = true;
        int start = (capture[0] - characters) >> shift, end = (capture[1] - characters) >> shift;
        js_regexp_note_match(ctx, text, JS_MKPTR(JS_TAG_STRING, js_fields(p, regexp).bytecode), start);
        p->prop[0].u.value = js_int32(end);
        if (js_poll_interrupts(ctx) || js_regexp_add_piece(ctx, list, string, start, end) < 0)
            goto fail;
        from = end > start ? end : string_advance_index(string, end, by_code_points);
        p->prop[0].u.value = js_int32(from);
    }
    if (unlikely(rc < 0)) {
        js_regexp_throw(ctx, rc);
        goto fail;
    }
    p->prop[0].u.value = js_int32(0);
    if (found)
        return list;
    JS_FreeValue(ctx, list);
    return JS_NULL;
fail:
    js_regexp_rewind(ctx, rx);
    JS_FreeValue(ctx, list);
    return JS_EXCEPTION;
}

/// Whether `split` may work with the expression itself in place of a second one with `y`: nobody hears that the second one is made.
static bool js_regexp_splits_plainly(JSContext *ctx, JSObject *p)
{
    JSProperty *pr;
    if (!js_regexp_matches_plainly(ctx, p) || !js_regexp_has_plain_match(p))
        return false;
    JSShapeProperty *prs = find_own_property(&pr, p->shape->proto, JS_ATOM_constructor);
    if (!prs || (prs->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_VALUE_GET_TAG(pr->u.value) != JS_TAG_OBJECT
        || JS_VALUE_GET_PTR(pr->u.value) != JS_VALUE_GET_PTR(ctx->regexp_ctor))
        return false;
    prs = find_own_property(&pr, JS_VALUE_GET_OBJ(ctx->regexp_ctor), JS_ATOM_Symbol_species);
    return prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET && js_is_own_builtin(ctx, pr->u.getset.getter)
        && js_fields(pr->u.getset.getter, cfunc).cproto == JS_CFUNC_getter && js_fields(pr->u.getset.getter, cfunc).c_function.getter == js_get_this;
}

/// `split` with one search for each piece in place of one try at each letter, when no script can see it. Otherwise `JS_UNINITIALIZED`, and
/// nothing has happened. An empty match at the end of the last piece or of the text is passed over. `RegExp` remembers it: Bun does that too, while
/// the way by letters never tries at the end of the text. Only an empty text is tried there.
static JSValue js_regexp_split_plain(JSContext *ctx, JSValueConst rx, JSValueConst text, JSValueConst limit)
{
    JSObject *p = JS_VALUE_GET_OBJ(rx);
    uint8_t *capture[16];
    if (!js_regexp_splits_plainly(ctx, p) || JS_VALUE_GET_TAG(text) != JS_TAG_STRING || !(JS_IsUndefined(limit) || JS_IsNumber(limit)))
        return JS_UNINITIALIZED;
    const uint8_t *code = str8(js_fields(p, regexp).bytecode);
    int flags = lre_get_flags(code), groups = lre_get_capture_count(code);
    if ((flags & LRE_FLAG_STICKY) || lre_get_alloc_count(code) > countof(capture))
        return JS_UNINITIALIZED;
    bool by_code_points = flags & (LRE_FLAG_UNICODE | LRE_FLAG_UNICODE_SETS);
    uint32_t most = UINT32_MAX, count = 0;
    JSString *string = JS_VALUE_GET_STRING(text);
    uint8_t *characters = str8(string);
    int shift = js_text_is_wide(string), length = js_text_length(string), copied = 0, rc;
    int64_t from = 0;
    if (!JS_IsUndefined(limit) && JS_ToUint32(ctx, &most, limit) < 0)
        return JS_EXCEPTION;
    JSValue list = JS_NewArray(ctx);
    if (JS_IsException(list) || most == 0)
        return list;
    while (from < length || length == 0) {
        rc = js_lre_exec(ctx, capture, code, characters, from, length, shift);
        if (unlikely(rc < 0)) {
            js_regexp_throw(ctx, rc);
            goto fail;
        }
        if (rc == 0)
            break;
        int start = (capture[0] - characters) >> shift, end = (capture[1] - characters) >> shift;
        js_regexp_note_match(ctx, text, JS_MKPTR(JS_TAG_STRING, js_fields(p, regexp).bytecode), start);
        if (js_poll_interrupts(ctx))
            goto fail;
        if (length == 0)
            return list;
        if (start == length)
            break;
        if (end == copied) {
            from = string_advance_index(string, start, by_code_points);
            continue;
        }
        if (js_regexp_add_piece(ctx, list, string, copied, start) < 0)
            goto fail;
        if (++count == most)
            return list;
        for (int i = 1; i < groups; i++) {
            uint8_t **group = capture + 2 * i;
            if ((group[0] && group[1] ? js_regexp_add_piece(ctx, list, string, (group[0] - characters) >> shift, (group[1] - characters) >> shift)
                                      : add_fast_array_element(ctx, JS_VALUE_GET_OBJ(list), JS_UNDEFINED, JS_PROP_THROW)) < 0)
                goto fail;
            if (++count == most)
                return list;
        }
        from = copied = end;
    }
    if (js_regexp_add_piece(ctx, list, string, copied, length) < 0)
        goto fail;
    return list;
fail:
    JS_FreeValue(ctx, list);
    return JS_EXCEPTION;
}

static JSValue js_regexp_Symbol_split(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    // [Symbol.split](str, limit)
    JSValueConst rx = this_val;
    JSValueConst args[2];
    JSValue str, ctor, splitter, A, flags, z, sub;
    JSString *strp;
    uint32_t lim, size, p, q;
    int unicodeMatching;
    int64_t lengthA, e, numberOfCaptures, i;

    if (!JS_IsObject(rx))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@split requires that |this| be an Object");

    ctor = JS_UNDEFINED;
    splitter = JS_UNDEFINED;
    A = JS_UNDEFINED;
    flags = JS_UNDEFINED;
    z = JS_UNDEFINED;
    str = JS_ToString(ctx, argv[0]);
    if (JS_IsException(str))
        goto exception;
    A = js_regexp_split_plain(ctx, rx, str, argv[1]);
    if (!JS_IsUninitialized(A)) {
        JS_FreeValue(ctx, str);
        return A;
    }
    A = JS_UNDEFINED;
    ctor = JS_SpeciesConstructor(ctx, rx, ctx->regexp_ctor);
    if (JS_IsException(ctor))
        goto exception;
    flags = JS_ToStringFree(ctx, JS_GetProperty(ctx, rx, JS_ATOM_flags));
    if (JS_IsException(flags))
        goto exception;
    strp = JS_VALUE_GET_STRING(flags);
    unicodeMatching = string_indexof_char(strp, 'u', 0) >= 0 ||
                      string_indexof_char(strp, 'v', 0) >= 0;
    if (string_indexof_char(strp, 'y', 0) < 0) {
        flags = JS_ConcatString3(ctx, "", flags, "y");
        if (JS_IsException(flags))
            goto exception;
    }
    args[0] = rx;
    args[1] = flags;
    splitter = JS_CallConstructor(ctx, ctor, 2, args);
    if (JS_IsException(splitter))
        goto exception;
    A = JS_NewArray(ctx);
    if (JS_IsException(A))
        goto exception;
    lengthA = 0;
    if (JS_IsUndefined(argv[1])) {
        lim = 0xffffffff;
    } else {
        if (JS_ToUint32(ctx, &lim, argv[1]) < 0)
            goto exception;
        if (lim == 0)
            goto done;
    }
    strp = JS_VALUE_GET_STRING(str);
    p = q = 0;
    size = js_text_length(strp);
    if (size == 0) {
        z = JS_RegExpExec(ctx, splitter, str);
        if (JS_IsException(z))
            goto exception;
        if (JS_IsNull(z))
            goto add_tail;
        goto done;
    }
    while (q < size) {
        if (JS_SetProperty(ctx, splitter, JS_ATOM_lastIndex, js_int32(q)) < 0)
            goto exception;
        JS_FreeValue(ctx, z);
        z = JS_RegExpExec(ctx, splitter, str);
        if (JS_IsException(z))
            goto exception;
        if (JS_IsNull(z)) {
            q = string_advance_index(strp, q, unicodeMatching);
        } else {
            if (JS_ToLengthFree(ctx, &e, JS_GetProperty(ctx, splitter, JS_ATOM_lastIndex)))
                goto exception;
            if (e > size)
                e = size;
            if (e == p) {
                q = string_advance_index(strp, q, unicodeMatching);
            } else {
                sub = js_sub_string(ctx, strp, p, q);
                if (JS_IsException(sub))
                    goto exception;
                if (JS_DefinePropertyValueInt64(ctx, A, lengthA++, sub,
                                                JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                    goto exception;
                if (lengthA == lim)
                    goto done;
                p = e;
                if (js_get_length64(ctx, &numberOfCaptures, z))
                    goto exception;
                for(i = 1; i < numberOfCaptures; i++) {
                    sub = JS_GetPropertyInt64(ctx, z, i);
                    if (JS_IsException(sub))
                        goto exception;
                    if (!JS_IsUndefined(sub)) {
                        sub = JS_ToStringFree(ctx, sub);
                        if (JS_IsException(sub))
                            goto exception;
                    }
                    if (JS_DefinePropertyValueInt64(ctx, A, lengthA++, sub, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
                        goto exception;
                    if (lengthA == lim)
                        goto done;
                }
                q = p;
            }
        }
    }
add_tail:
    if (p > size)
        p = size;
    sub = js_sub_string(ctx, strp, p, size);
    if (JS_IsException(sub))
        goto exception;
    if (JS_DefinePropertyValueInt64(ctx, A, lengthA++, sub, JS_PROP_C_W_E | JS_PROP_THROW) < 0)
        goto exception;
    goto done;
exception:
    JS_FreeValue(ctx, A);
    A = JS_EXCEPTION;
done:
    JS_FreeValue(ctx, str);
    JS_FreeValue(ctx, ctor);
    JS_FreeValue(ctx, splitter);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, z);
    return A;
}

/// The legacy static properties: 1 to 9 are `$1` to `$9`.
enum {
    JS_LEGACY_INPUT = 10,
    JS_LEGACY_MULTILINE,
    JS_LEGACY_LAST_MATCH,
    JS_LEGACY_LAST_PAREN,
    JS_LEGACY_LEFT_CONTEXT,
    JS_LEGACY_RIGHT_CONTEXT,
};

static JSValue js_regexp_legacy_part(JSContext *ctx, int which)
{
    if (JS_VALUE_GET_TAG(ctx->legacy_input) != JS_TAG_STRING)
        return js_empty_string(ctx->rt);
    JSString *str = JS_VALUE_GET_STRING(ctx->legacy_input);
    uint8_t *bytecode = str8(JS_VALUE_GET_STRING(ctx->legacy_bytecode));
    uint8_t *str_buf = str8(str);
    int shift = js_text_is_wide(str);
    int alloc_count = lre_get_alloc_count(bytecode);
    uint8_t **capture = js_malloc(ctx, sizeof(capture[0]) * max_int(alloc_count, 1));
    if (!capture)
        return JS_EXCEPTION;
    int rc = js_lre_exec(ctx, capture, bytecode, str_buf, ctx->legacy_start, js_text_length(str), shift);
    if (rc != 1) {
        js_free(ctx, capture);
        if (rc == LRE_RET_TIMEOUT) {
            JS_ThrowInterrupted(ctx);
            return JS_EXCEPTION;
        }
        if (rc == LRE_RET_MEMORY_ERROR)
            return JS_ThrowOutOfMemory(ctx);
        return js_empty_string(ctx->rt);
    }
    int count = lre_get_capture_count(bytecode);
    int group = which == JS_LEGACY_LAST_MATCH ? 0 : which == JS_LEGACY_LAST_PAREN ? count - 1 : which;
    int start = 0, end = 0;
    if (which == JS_LEGACY_LEFT_CONTEXT) {
        end = (capture[0] - str_buf) >> shift;
    } else if (which == JS_LEGACY_RIGHT_CONTEXT) {
        start = (capture[1] - str_buf) >> shift;
        end = js_text_length(str);
    } else if (group < count && (group > 0 || which == JS_LEGACY_LAST_MATCH) &&
               capture[2 * group] && capture[2 * group + 1]) {
        start = (capture[2 * group] - str_buf) >> shift;
        end = (capture[2 * group + 1] - str_buf) >> shift;
    }
    js_free(ctx, capture);
    return js_sub_string(ctx, str, start, end);
}

static JSValue js_regexp_get_legacy(JSContext *ctx, JSValueConst this_val, int magic)
{
    if (!js_same_value(ctx, this_val, ctx->regexp_ctor)) {
        static const char *const names[] = {
            "input getter requires", "multiline getter require", "lastMatch getter require",
            "lastParen getter require", "leftContext getter require", "rightContext getter require",
        };
        return JS_ThrowTypeError(ctx, "RegExp.%s RegExp constructor as |this|",
                                 magic < JS_LEGACY_INPUT ? "$N getters require" : names[magic - JS_LEGACY_INPUT]);
    }
    if (magic == JS_LEGACY_MULTILINE)
        return js_bool(ctx->legacy_multiline);
    if (magic != JS_LEGACY_INPUT)
        return js_regexp_legacy_part(ctx, magic);
    if (!JS_IsUndefined(ctx->legacy_assigned_input))
        return js_dup(ctx->legacy_assigned_input);
    return JS_IsUndefined(ctx->legacy_input) ? js_empty_string(ctx->rt) : js_dup(ctx->legacy_input);
}

static JSValue js_regexp_set_legacy(JSContext *ctx, JSValueConst this_val, JSValueConst value, int magic)
{
    if (!js_same_value(ctx, this_val, ctx->regexp_ctor)) {
        return JS_ThrowTypeError(ctx, "RegExp.%s setters require RegExp constructor as |this|",
                                 magic == JS_LEGACY_INPUT ? "input" : "multiline");
    }
    if (magic == JS_LEGACY_MULTILINE) {
        ctx->legacy_multiline = JS_ToBool(ctx, value);
    } else {
        JSValue text = JS_ToString(ctx, value);
        if (JS_IsException(text))
            return text;
        JS_FreeValue(ctx, ctx->legacy_assigned_input);
        ctx->legacy_assigned_input = text;
    }
    return JS_UNDEFINED;
}

#define JS_LEGACY_READ_ONLY(name, which) JS_CGETSET_MAGIC_DEF(name, js_regexp_get_legacy, NULL, which)
#define JS_LEGACY_ASSIGNABLE(name, which) JS_CGETSET_MAGIC_DEF(name, js_regexp_get_legacy, js_regexp_set_legacy, which)

static const JSCFunctionListEntry js_regexp_funcs[] = {
    JS_CFUNC_DEF(&builtin[JS_ATOM_escape], 1, js_regexp_escape ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_Symbol_species], js_get_this, NULL ),
    JS_LEGACY_ASSIGNABLE("input", JS_LEGACY_INPUT),
    JS_LEGACY_ASSIGNABLE("$_", JS_LEGACY_INPUT),
    JS_LEGACY_ASSIGNABLE("multiline", JS_LEGACY_MULTILINE),
    JS_LEGACY_ASSIGNABLE("$*", JS_LEGACY_MULTILINE),
    JS_LEGACY_READ_ONLY("lastMatch", JS_LEGACY_LAST_MATCH),
    JS_LEGACY_READ_ONLY("$&", JS_LEGACY_LAST_MATCH),
    JS_LEGACY_READ_ONLY("lastParen", JS_LEGACY_LAST_PAREN),
    JS_LEGACY_READ_ONLY("$+", JS_LEGACY_LAST_PAREN),
    JS_LEGACY_READ_ONLY("leftContext", JS_LEGACY_LEFT_CONTEXT),
    JS_LEGACY_READ_ONLY("$`", JS_LEGACY_LEFT_CONTEXT),
    JS_LEGACY_READ_ONLY("rightContext", JS_LEGACY_RIGHT_CONTEXT),
    JS_LEGACY_READ_ONLY("$'", JS_LEGACY_RIGHT_CONTEXT),
    JS_LEGACY_READ_ONLY("$1", 1),
    JS_LEGACY_READ_ONLY("$2", 2),
    JS_LEGACY_READ_ONLY("$3", 3),
    JS_LEGACY_READ_ONLY("$4", 4),
    JS_LEGACY_READ_ONLY("$5", 5),
    JS_LEGACY_READ_ONLY("$6", 6),
    JS_LEGACY_READ_ONLY("$7", 7),
    JS_LEGACY_READ_ONLY("$8", 8),
    JS_LEGACY_READ_ONLY("$9", 9),
};

static const JSCFunctionListEntry js_regexp_proto_funcs[] = {
    JS_CGETSET_DEF(&builtin[JS_ATOM_flags], js_regexp_get_flags, NULL ),
    JS_CGETSET_DEF(&builtin[JS_ATOM_source], js_regexp_get_source, NULL ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_global], js_regexp_get_flag, NULL, LRE_FLAG_GLOBAL ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_ignoreCase], js_regexp_get_flag, NULL, LRE_FLAG_IGNORECASE ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_multiline], js_regexp_get_flag, NULL, LRE_FLAG_MULTILINE ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_dotAll], js_regexp_get_flag, NULL, LRE_FLAG_DOTALL ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_unicode], js_regexp_get_flag, NULL, LRE_FLAG_UNICODE ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_unicodeSets], js_regexp_get_flag, NULL, LRE_FLAG_UNICODE_SETS ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_sticky], js_regexp_get_flag, NULL, LRE_FLAG_STICKY ),
    JS_CGETSET_MAGIC_DEF(&builtin[JS_ATOM_hasIndices], js_regexp_get_flag, NULL, LRE_FLAG_INDICES ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_exec], 1, js_regexp_exec ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_compile], 2, js_regexp_compile ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_test], 1, js_regexp_test ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_toString], 0, js_regexp_toString ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_replace], 2, js_regexp_Symbol_replace ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_match], 1, js_regexp_Symbol_match ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_matchAll], 1, js_regexp_Symbol_matchAll ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_search], 1, js_regexp_Symbol_search ),
    JS_CFUNC_DEF(&builtin[JS_ATOM_Symbol_split], 2, js_regexp_Symbol_split ),
};

static const JSCFunctionListEntry js_regexp_string_iterator_proto_funcs[] = {
    JS_ITERATOR_NEXT_DEF(&builtin[JS_ATOM_next], 0, js_regexp_string_iterator_next, 0 ),
    JS_PROP_STRING_DEF(&builtin[JS_ATOM_Symbol_toStringTag], "RegExp String Iterator", JS_PROP_CONFIGURABLE ),
};

void JS_AddIntrinsicRegExpCompiler(JSContext *ctx)
{
    ctx->compile_regexp = js_compile_regexp;
}

int JS_AddIntrinsicRegExp(JSContext *ctx)
{
    JSValue proto, obj;

    proto = ctx->class_proto[JS_CLASS_REGEXP] = JS_NewObject(ctx);
    if (JS_IsException(proto))
        return -1;
    if (JS_SetPropertyFunctionList(ctx, proto, js_regexp_proto_funcs,
                                   countof(js_regexp_proto_funcs))) {
        return -1;
    }
    obj = JS_NewGlobalCConstructor(ctx, "RegExp", js_regexp_constructor, 2,
                                   proto);
    if (JS_IsException(obj))
        return -1;
    ctx->regexp_ctor = js_dup(obj);
    if (JS_SetPropertyFunctionList(ctx, obj, js_regexp_funcs,
                                   countof(js_regexp_funcs))) {
        return -1;
    }
#ifndef LOKMA_CORE
    static const JSShapeProperty regexp_props[] = {
        {.atom=JS_ATOM_lastIndex, .flags=JS_PROP_WRITABLE},
    };
    static const JSShapeProperty regexp_result_props[] = {
        {.atom=JS_ATOM_length, .flags=JS_PROP_WRITABLE|JS_PROP_LENGTH},
        {.atom=JS_ATOM_index,  .flags=JS_PROP_C_W_E},
        {.atom=JS_ATOM_input,  .flags=JS_PROP_C_W_E},
        {.atom=JS_ATOM_groups, .flags=JS_PROP_C_W_E},
    };
    if (js_new_shape_with(ctx, &ctx->regexp_shape, proto,
                          countof(regexp_props), regexp_props)) {
        return -1;
    }
    if (js_new_shape_with(ctx, &ctx->regexp_result_shape,
                          ctx->class_proto[JS_CLASS_ARRAY],
                          countof(regexp_result_props), regexp_result_props)) {
        return -1;
    }
#endif
    proto = ctx->class_proto[JS_CLASS_REGEXP_STRING_ITERATOR] =
        JS_NewObjectProto(ctx, ctx->class_proto[JS_CLASS_ITERATOR]);
    if (JS_IsException(proto))
        return -1;
    if (JS_SetPropertyFunctionList(ctx, ctx->class_proto[JS_CLASS_REGEXP_STRING_ITERATOR],
                                   js_regexp_string_iterator_proto_funcs,
                                   countof(js_regexp_string_iterator_proto_funcs))) {
        return -1;
    }
    JS_AddIntrinsicRegExpCompiler(ctx);
    return 0;
}

