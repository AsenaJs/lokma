/// RegExp of the library on the new core (the library), in the unit of the engine: these stand in the place of the functions with the same names in library/regexp.c. Behind them are RegExp.c, RegExpObject.c,
/// RegExpMatchesArray.c, RegExpPrototype.c and RegExpCachedResult.c of jsc/runtime. Order of the questions and texts of errors are those of the library.
///
/// What the shared half calls a JSRegExp is a RegExp here, and what it calls the compiled pattern is the same cell as a value.
#include "RegExpInternals.h"
#include "JSInternalFieldObject.h"

static RegExpObject *js_regexp_object(JSValueConst v) { return js_is_object(v) && JSValue_asCell(v)->type == RegExpObjectType ? (RegExpObject *)(void *)JSValue_asCell(v) : NULL; }
static JSValue js_regexp_owned(JSValue v) { return js_dup(v); }
static JSString *js_regexp_flat(JSValueConst text) { return (JSString *)(void *)JSValue_asCell(text); }

bool RegExp_askHost(JSGlobalObject *ctx) { return js_counter_is_out(ctx) != 0; }
bool RegExp_pollInLoop(JSGlobalObject *ctx, uint32_t letters)
{
    if (letters >= 512)
        js_count_steps(ctx->rt, js_steps_of_letters(letters));
    return js_poll_interrupts(ctx);
}

static JSRegExp *js_get_regexp(JSContext *ctx, JSValueConst obj, bool throw_error)
{
    const RegExpObject *o = js_regexp_object(obj);
    if (o)
        return (JSRegExp *)(void *)RegExpObject_regExp(o);
    if (throw_error)
        JS_ThrowTypeError(ctx, "Builtin RegExp exec can only be called on a RegExp object");
    return NULL;
}
static JSValueConst js_regexp_pattern_of(const JSRegExp *re) { return JSValue_fromCell(((const RegExp *)(const void *)re)->pattern); }
static JSValueConst js_regexp_compiled_of(const JSRegExp *re) { return JSValue_fromCell(re); }
static int js_regexp_flags_of(const JSRegExp *re)
{
    static const struct { uint8_t yarr; int flag; } all[] = {
        { YarrFlag_HasIndices, LRE_FLAG_INDICES }, { YarrFlag_Global, LRE_FLAG_GLOBAL }, { YarrFlag_IgnoreCase, LRE_FLAG_IGNORECASE }, { YarrFlag_Multiline, LRE_FLAG_MULTILINE },
        { YarrFlag_DotAll, LRE_FLAG_DOTALL }, { YarrFlag_Unicode, LRE_FLAG_UNICODE }, { YarrFlag_UnicodeSets, LRE_FLAG_UNICODE_SETS }, { YarrFlag_Sticky, LRE_FLAG_STICKY },
    };
    const uint8_t flags = ((const RegExp *)(const void *)re)->flags;
    int out = 0;
    for (size_t i = 0; i < countof(all); i++)
        out |= flags & all[i].yarr ? all[i].flag : 0;
    return out;
}
/// For the host (`glue/`), which matches letters of its own: `compiled` is js_regexp_compiled_of(). js_regexp_run: 1, 0, or -1 with an exception; `capture` has js_regexp_registers_of() words.
static int js_regexp_groups_of(JSValueConst compiled) { return (int)((const RegExp *)(const void *)JSValue_asCell(compiled))->numSubpatterns + 1; }
static int js_regexp_registers_of(JSValueConst compiled) { return (int)((const RegExp *)(const void *)JSValue_asCell(compiled))->offsetVectorSize; }
void lre_capturesOf(uint8_t **capture, uint32_t count, const uint8_t *letters, int shift);
static int js_regexp_run(JSContext *ctx, uint8_t **capture, JSValueConst compiled, const void *letters, int start, int length, int shift)
{
    MatchResult m = RegExp_matchLetters(ctx, (RegExp *)(void *)JSValue_asCell(compiled), letters, shift ? Char16 : Char8, (uint32_t)length, (uint32_t)start, (int32_t *)(void *)capture);
    if (JS_HasException(ctx))
        return -1;
    if (m.start == JSRegExpNoMatch)
        return 0;
    if (capture)
        lre_capturesOf(capture, (uint32_t)js_regexp_groups_of(compiled), letters, shift);
    return 1;
}

/// Yarr::parseFlags. -1: a letter that is none, one twice, or `u` with `v`.
int RegExp_parseFlags(const StringImpl *text)
{
    static const struct { char letter; uint8_t flag; } all[] = {
        { 'd', YarrFlag_HasIndices }, { 'g', YarrFlag_Global }, { 'i', YarrFlag_IgnoreCase }, { 'm', YarrFlag_Multiline }, { 's', YarrFlag_DotAll }, { 'u', YarrFlag_Unicode },
        { 'v', YarrFlag_UnicodeSets }, { 'y', YarrFlag_Sticky },
    };
    int flags = 0;
    for (uint32_t i = 0; i < text->length; i++) {
        const uint32_t c = StringImpl_is8Bit(text) ? ((const uint8_t *)text->data)[i] : ((const uint16_t *)text->data)[i];
        int flag = 0;
        for (size_t k = 0; k < countof(all); k++)
            flag |= (uint32_t)all[k].letter == c ? all[k].flag : 0;
        if (!flag || flags & flag)
            return -1;
        flags |= flag;
    }
    return (flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets)) == (YarrFlag_Unicode | YarrFlag_UnicodeSets) ? -1 : flags;
}
static JSValue js_regexp_compile_as(JSContext *ctx, JSValueConst pattern, JSValueConst flags, bool isLiteral)
{
    int bits = 0;
    if (!JS_IsUndefined(flags)) {
        JSValue text = JS_ToString(ctx, flags);
        const StringImpl *letters = JS_IsException(text) ? NULL : JSString_value(ctx, js_regexp_flat(text));
        if (!letters)
            return JS_EXCEPTION;
        bits = RegExp_parseFlags(letters);
        JS_FreeValue(ctx, text);
        if (bits < 0)
            return JS_ThrowSyntaxError(ctx, "invalid regular expression flags");
    }
    RegExp *r = RegExp_create(ctx, js_regexp_flat(pattern), (uint8_t)bits, isLiteral);
    return r ? js_regexp_owned(JSValue_fromCell(r)) : JS_EXCEPTION;
}
static JSValue js_compile_regexp(JSContext *ctx, JSValueConst pattern, JSValueConst flags) { return js_regexp_compile_as(ctx, pattern, flags, false); }
static JSValue js_compile_regexp_literal(JSContext *ctx, JSValueConst pattern, JSValueConst flags) { return js_regexp_compile_as(ctx, pattern, flags, true); }
void JS_AddIntrinsicRegExpCompiler(JSContext *ctx) { ctx->compile_regexp = js_compile_regexp_literal; }

static JSValue js_regexp_constructor_internal(JSContext *ctx, JSValueConst ctor, JSValue pattern, JSValue bc)
{
    JSValue made;
    const bool plain = JS_IsUndefined(ctor) || js_same_value(ctx, ctor, ctx->regexp_ctor);
    if (plain)
        made = js_regexp_owned(JSValue_fromCell(RegExpObject_create(ctx->rt, JSGlobalObject_regExpStructure(ctx), (RegExp *)(void *)JSValue_asCell(bc), true)));
    else if (!JS_IsException(made = js_create_from_ctor(ctx, ctor, JS_CLASS_REGEXP))) {
        RegExpObject *o = js_regexp_object(made);
        o->lastIndex = (EncodedJSValue)js_int32(0);
        o->regExpAndFlags = (uintptr_t)JSValue_asCell(bc) | RegExpObject_legacyFeaturesDisabledFlag;
        Heap_writeBarrierOwner(ctx->rt, &o->object.cell);
    }
    JS_FreeValue(ctx, pattern);
    JS_FreeValue(ctx, bc);
    return made;
}

static JSValue js_regexp_compile(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    RegExpObject *o = js_regexp_object(this_val);
    if (!o)
        return JS_ThrowTypeError(ctx, "Type error");
    if (!RegExpObject_areLegacyFeaturesEnabled(o))
        return JS_ThrowTypeError(ctx, "|this| RegExp object's legacy features are not enabled");
    JSRegExp *from = js_get_regexp(ctx, argv[0], false);
    JSValue compiled;
    if (from) {
        if (!JS_IsUndefined(argv[1]))
            return JS_ThrowTypeError(ctx, "flags must be undefined");
        compiled = js_dup(js_regexp_compiled_of(from));
    } else {
        JSValue pattern = JS_IsUndefined(argv[0]) ? js_empty_string(ctx->rt) : JS_ToString(ctx, argv[0]);
        if (JS_IsException(pattern))
            return pattern;
        compiled = js_compile_regexp(ctx, pattern, argv[1]);
        JS_FreeValue(ctx, pattern);
        if (JS_IsException(compiled))
            return compiled;
    }
    WatchpointSet_fireAll(ctx->rt, &JSGlobalObject_watchpoints(JSCell_structure(&o->object.cell)->realm)->regExpRecompiledWatchpointSet, &(FireDetail){ "RegExp.prototype.compile" });
    o->regExpAndFlags = (uintptr_t)JSValue_asCell(compiled) | (o->regExpAndFlags & RegExpObject_flagsMask);
    Heap_writeBarrierOwner(ctx->rt, &o->object.cell);
    JS_FreeValue(ctx, compiled);
    return RegExpObject_setLastIndex(ctx, o, 0) ? js_dup(this_val) : JS_EXCEPTION;
}

static JSValue js_regexp_exec(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!js_get_regexp(ctx, this_val, true))
        return JS_EXCEPTION;
    JSValue text = JS_ToString(ctx, argv[0]);
    if (JS_IsException(text))
        return text;
    JSValue result = RegExpObject_exec(ctx, js_regexp_object(this_val), js_regexp_flat(text));
    if (!JS_IsException(result))
        result = js_regexp_owned(result);
    JS_FreeValue(ctx, text);
    return result;
}

static bool js_regexp_is_primordial(JSContext *ctx, JSValueConst rx, JSUntouched what) { return js_regexp_object(rx) && js_is_untouched(ctx, (const JSObject *)(const void *)JSValue_asCell(rx), what); }
static bool js_regexp_has_own_matches(JSContext *ctx, JSValueConst rx) { return js_regexp_is_primordial(ctx, rx, Untouched_regExpPrimordialProperties); }
static bool js_regexp_has_number(JSValueConst rx) { return JSValue_isInt32((JSValue)js_regexp_object(rx)->lastIndex) && RegExpObject_lastIndexIsWritable(js_regexp_object(rx)); }
static void js_regexp_rewind(JSContext *ctx, JSValueConst rx)
{
    if (!JS_HasException(ctx) || !JS_IsUncatchableError(js_exception_get(ctx->rt)) || !js_regexp_has_own_matches(ctx, rx) || !RegExpObject_lastIndexIsWritable(js_regexp_object(rx)))
        return;
    js_regexp_object(rx)->lastIndex = (EncodedJSValue)js_int32(0);
}
/// Asked about an expression that js_regexp_replace_plain() asks about again: Symbol.match is one of the watched names.
static bool js_regexp_has_plain_match(JSObject *p) { return p->cell.type == RegExpObjectType; }

static JSValue js_regexp_match_plain(JSContext *ctx, JSValueConst rx, JSValueConst text)
{
    if (!js_regexp_is_primordial(ctx, rx, Untouched_regExpMatch) || !js_regexp_has_number(rx) || !(RegExpObject_regExp(js_regexp_object(rx))->flags & YarrFlag_Global))
        return JS_UNINITIALIZED;
    JSValue list = RegExpObject_matchGlobal(ctx, js_regexp_object(rx), js_regexp_flat(text));
    return JS_IsException(list) ? list : js_regexp_owned(list);
}
static JSValue js_regexp_split_plain(JSContext *ctx, JSValueConst rx, JSValueConst text, JSValueConst limit)
{
    uint32_t most = UINT32_MAX;
    if (!js_regexp_is_primordial(ctx, rx, Untouched_regExpSplit) || !(JS_IsUndefined(limit) || JS_IsNumber(limit)) || RegExpObject_regExp(js_regexp_object(rx))->flags & YarrFlag_Sticky)
        return JS_UNINITIALIZED;
    if (!JS_IsUndefined(limit) && JS_ToUint32(ctx, &most, limit) < 0)
        return JS_EXCEPTION;
    JSValue list = RegExpObject_splitFast(ctx, js_regexp_object(rx), js_regexp_flat(text), most);
    return JS_IsException(list) ? list : js_regexp_owned(list);
}
static int js_regexp_place(JSContext *ctx, JSValueConst rx, JSValueConst text, bool from_start)
{
    if (!js_regexp_has_own_matches(ctx, rx) || !JS_IsString(text) || (from_start && !js_regexp_has_number(rx)))
        return REGEXP_ASK;
    if (from_start) {
        int64_t place = RegExpObject_search(ctx, js_regexp_object(rx), js_regexp_flat(text));
        return place == -2 ? REGEXP_THROWN : place < 0 ? REGEXP_NOWHERE : (int)place;
    }
    MatchResult result;
    if (!RegExpObject_match(ctx, js_regexp_object(rx), js_regexp_flat(text), NULL, &result))
        return REGEXP_THROWN;
    return result.start == JSRegExpNoMatch ? REGEXP_NOWHERE : (int)result.start;
}

/// The value that a function gives for one match, with the groups, the place, the text and the names. The groups are few: they lie on the stack.
enum { groupsForAFunction = 24 };
static JSValue js_regexp_ask_function(JSContext *ctx, JSValueConst by, RegExp *r, JSString *string, MatchResult m, const int32_t *ovector)
{
    JSValueConst values[groupsForAFunction + 4];
    int count = (int)r->numSubpatterns + 1;
    for (int i = 0; i < count; i++) {
        const int32_t start = i ? ovector[2 * i] : (int32_t)m.start, end = i ? ovector[2 * i + 1] : (int32_t)m.end;
        values[i] = start >= 0 && end >= start ? JSValue_fromCell(jsSubstringOfResolved(ctx->rt, string, (uint32_t)start, (uint32_t)(end - start))) : JS_UNDEFINED;
    }
    JSObject *groups = r->rareData ? RegExp_createGroups(ctx, r, values, ovector) : NULL;
    if (r->rareData && !groups)
        return JS_EXCEPTION;
    values[count++] = js_int32((int32_t)m.start);
    values[count++] = JSValue_fromCell(string);
    if (groups)
        values[count++] = JSValue_fromCell(groups);
    return JS_ToStringFree(ctx, JS_Call(ctx, by, JS_UNDEFINED, count, values));
}
/// Every match from the beginning on, replaced by `with` or by what the function `by` gives.
static JSValue js_regexp_replace_all(JSContext *ctx, JSValueConst text, RegExpObject *o, JSString *with, JSValueConst by)
{
    RegExp *r = RegExpObject_regExp(o);
    JSString *string = js_regexp_flat(text);
    const StringImpl *letters = JSString_value(ctx, string);
    if (!letters || (with && !JSString_value(ctx, with)) || !RegExpObject_setLastIndex(ctx, o, 0))
        return JS_EXCEPTION;
    StringBuffer b_s, *b = &b_s;
    uint32_t copied = 0;
    bool found = false;
    int32_t ovector[2 * groupsForAFunction];
    for (uint32_t from = 0; from <= letters->length;) {
        MatchResult m = with ? RegExp_match(ctx, r, string, from) : RegExp_matchWithGroups(ctx, r, string, from, r->ovector);
        if (JS_HasException(ctx))
            goto fail;
        if (m.start == JSRegExpNoMatch)
            break;
        if (!found)
            string_buffer_init(ctx, b, max_int((int)m.start, min_int((int)letters->length, 1024)));
        found = true;
        RegExpCachedResult_record(ctx, r, string, m, false);
        if (RegExp_pollInLoop(ctx, (uint32_t)m.end - from))
            goto fail;
        string_buffer_concat(b, string, copied, (uint32_t)m.start);
        if (with)
            string_buffer_concat(b, with, 0, js_text_length(with));
        else {
            memcpy(ovector, r->ovector, 2 * ((size_t)r->numSubpatterns + 1) * sizeof *ovector);
            JSValue piece = js_regexp_ask_function(ctx, by, r, string, m, ovector);
            if (JS_IsException(piece) || string_buffer_concat_value_free(b, piece))
                goto fail;
        }
        copied = (uint32_t)m.end;
        from = m.end > m.start ? (uint32_t)m.end : RegExp_advance(r, letters, (uint32_t)m.end);
    }
    if (!found)
        return js_dup(text);
    string_buffer_concat(b, string, copied, letters->length);
    return string_buffer_end(b);
fail:
    if (found)
        string_buffer_free(b);
    return JS_EXCEPTION;
}
/// `text.replace(rx, by)` with `g`, for a text without `$` or a function, when no script can see how the matches are found.
static bool js_regexp_replaces_plainly(JSContext *ctx, JSValueConst rx)
{
    return js_regexp_is_primordial(ctx, rx, Untouched_regExpReplace) && js_regexp_has_number(rx) && (RegExpObject_regExp(js_regexp_object(rx))->flags & (YarrFlag_Global | YarrFlag_Sticky)) == YarrFlag_Global;
}
static JSValue js_regexp_replace_plain(JSContext *ctx, JSValueConst text, JSValueConst rx, JSValueConst by)
{
    if (!js_regexp_replaces_plainly(ctx, rx) || string_indexof_char(js_regexp_flat(by), '$', 0) >= 0)
        return JS_UNINITIALIZED;
    return js_regexp_replace_all(ctx, text, js_regexp_object(rx), js_regexp_flat(by), JS_UNDEFINED);
}
static JSValue js_regexp_replace_by_function(JSContext *ctx, JSValueConst text, JSValueConst rx, JSValueConst by)
{
    if (!js_regexp_replaces_plainly(ctx, rx) || RegExpObject_regExp(js_regexp_object(rx))->numSubpatterns >= groupsForAFunction)
        return JS_UNINITIALIZED;
    return js_regexp_replace_all(ctx, text, js_regexp_object(rx), NULL, by);
}
/// `replace` of all matches by nothing, by the engine's own `exec`.
static JSValue JS_RegExpDelete(JSContext *ctx, JSValueConst this_val, JSValue arg)
{
    if (!js_get_regexp(ctx, this_val, true))
        return JS_EXCEPTION;
    JSValue text = JS_ToString(ctx, arg);
    JSValue made = JS_IsException(text) ? text : js_regexp_replace_all(ctx, text, js_regexp_object(this_val), jsEmptyString(ctx->rt), JS_UNDEFINED);
    JS_FreeValue(ctx, text);
    return made;
}
static JSValue js_regexp_Symbol_matchAll(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)argc;
    if (!JS_IsObject(this_val))
        return JS_ThrowTypeError(ctx, "RegExp.prototype.@@matchAll requires that |this| be an Object");
    JSValue C = JS_UNDEFINED, flags = JS_UNDEFINED, matcher = JS_UNDEFINED, made = JS_EXCEPTION, S = JS_ToString(ctx, argv[0]);
    int64_t last_index;
    if (JS_IsException(S) || JS_IsException(C = JS_SpeciesConstructor(ctx, this_val, ctx->regexp_ctor)))
        goto done;
    if (JS_IsException(flags = JS_ToStringFree(ctx, JS_GetProperty(ctx, this_val, JS_ATOM_flags))))
        goto done;
    if (JS_IsException(matcher = JS_CallConstructor(ctx, C, 2, (JSValueConst[]){ this_val, flags })) || JS_ToLengthFree(ctx, &last_index, JS_GetProperty(ctx, this_val, JS_ATOM_lastIndex))
        || JS_SetProperty(ctx, matcher, JS_ATOM_lastIndex, js_int64(last_index)) < 0)
        goto done;
    JSString *letters = JS_VALUE_GET_STRING(flags);
    bool global = string_indexof_char(letters, 'g', 0) >= 0, unicode = string_indexof_char(letters, 'u', 0) >= 0 || string_indexof_char(letters, 'v', 0) >= 0;
    const ClassTableEntry *entry = ClassTable_entry(&ctx->rt->classes, JS_CLASS_REGEXP_STRING_ITERATOR);
    Structure *structure = StructureCache_structureFor(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(ctx->class_proto[JS_CLASS_REGEXP_STRING_ITERATOR]), entry->typeInfo, entry->info, 0, 0, NULL);
    made = js_dup(JSValue_fromCell(JSRegExpStringIterator_create(ctx->rt, structure, (JSObject *)(void *)JSValue_asCell(matcher), JS_VALUE_GET_STRING(S), global, unicode)));
done:
    JS_FreeValue(ctx, matcher);
    JS_FreeValue(ctx, flags);
    JS_FreeValue(ctx, C);
    JS_FreeValue(ctx, S);
    return made;
}

static JSValue js_regexp_string_iterator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int *pdone, int magic)
{
    (void)argc, (void)argv, (void)magic;
    *pdone = false;
    if (!js_is_object(this_val) || JSValue_asCell(this_val)->type != JSRegExpStringIteratorType)
        return JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_REGEXP_STRING_ITERATOR);
    JSInternalFieldObject *it = (JSInternalFieldObject *)(void *)JSValue_asCell(this_val);
    JSValueConst R = JSInternalFieldObject_get(it, JSRegExpStringIterator_RegExp), S = JSInternalFieldObject_get(it, JSRegExpStringIterator_String);
    int32_t flags = JSValue_asInt32(JSInternalFieldObject_get(it, JSRegExpStringIterator_Flags));
    JSValue *place = &it->internalFields[JSRegExpStringIterator_Flags];
    if (flags & JSRegExpStringIterator_Done) {
        *pdone = true;
        return JS_UNDEFINED;
    }
    JSValue match = JS_RegExpExec(ctx, R, S);
    if (JS_IsException(match))
        return match;
    *pdone = JS_IsNull(match);
    if (*pdone || !(flags & JSRegExpStringIterator_Global))
        *place = JSValue_fromInt32(flags | JSRegExpStringIterator_Done);
    if (*pdone)
        return JS_UNDEFINED;
    if (!(flags & JSRegExpStringIterator_Global))
        return match;
    JSValue text = JS_ToStringFree(ctx, JS_GetPropertyInt64(ctx, match, 0));
    bool good = !JS_IsException(text);
    if (good && JS_IsEmptyString(text)) {
        int64_t index;
        good = JS_ToLengthFree(ctx, &index, JS_GetProperty(ctx, R, JS_ATOM_lastIndex)) >= 0
            && JS_SetProperty(ctx, R, JS_ATOM_lastIndex, js_int64(string_advance_index(JS_VALUE_GET_STRING(S), index, flags & JSRegExpStringIterator_FullUnicode))) >= 0;
    }
    JS_FreeValue(ctx, text);
    if (good)
        return match;
    JS_FreeValue(ctx, match);
    return JS_EXCEPTION;
}

static void js_regexp_note_match(JSContext *ctx, JSValueConst input, JSValueConst compiled, int start)
{
    RegExp *r = (RegExp *)(void *)JSValue_asCell(compiled);
    MatchResult m = RegExp_match(ctx, r, js_regexp_flat(input), (uint32_t)start);
    if (!JS_HasException(ctx) && m.start != JSRegExpNoMatch)
        RegExpCachedResult_record(ctx, r, js_regexp_flat(input), m, false);
}
/// Whether the last match was one of this expression on this text.
static bool js_regexp_was_last(JSContext *ctx, JSValueConst rx, JSValueConst text)
{
    const RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    return js_regexp_object(rx) && c->lastRegExp == RegExpObject_regExp(js_regexp_object(rx)) && !c->reified && c->lastInput == js_regexp_flat(text);
}
static JSValue js_regexp_get_legacy(JSContext *ctx, JSValueConst this_val, int magic)
{
    if (!js_same_value(ctx, this_val, ctx->regexp_ctor)) {
        static const char *const names[] = {
            "input getter requires", "multiline getter require", "lastMatch getter require", "lastParen getter require", "leftContext getter require", "rightContext getter require",
        };
        return JS_ThrowTypeError(ctx, "RegExp.%s RegExp constructor as |this|", magic < JS_LEGACY_INPUT ? "$N getters require" : names[magic - JS_LEGACY_INPUT]);
    }
    if (magic == JS_LEGACY_MULTILINE)
        return js_bool(ctx->legacy_multiline);
    JSValue v = magic == JS_LEGACY_INPUT ? RegExpCachedResult_input(ctx) : magic == JS_LEGACY_LEFT_CONTEXT ? RegExpCachedResult_leftContext(ctx) : magic == JS_LEGACY_RIGHT_CONTEXT ? RegExpCachedResult_rightContext(ctx)
        : RegExpCachedResult_group(ctx, magic == JS_LEGACY_LAST_MATCH ? 0 : magic == JS_LEGACY_LAST_PAREN ? UINT32_MAX : (uint32_t)magic);
    return JS_IsException(v) ? v : js_regexp_owned(v);
}
static JSValue js_regexp_set_legacy(JSContext *ctx, JSValueConst this_val, JSValueConst value, int magic)
{
    if (!js_same_value(ctx, this_val, ctx->regexp_ctor))
        return JS_ThrowTypeError(ctx, "RegExp.%s setters require RegExp constructor as |this|", magic == JS_LEGACY_INPUT ? "input" : "multiline");
    if (magic == JS_LEGACY_MULTILINE) {
        ctx->legacy_multiline = JS_ToBool(ctx, value);
        return JS_UNDEFINED;
    }
    JSValue text = JS_ToString(ctx, value);
    bool good = !JS_IsException(text) && RegExpCachedResult_setInput(ctx, js_regexp_flat(text));
    JS_FreeValue(ctx, text);
    return good ? JS_UNDEFINED : JS_EXCEPTION;
}
JSValue RegExpStringIterator_next(JSGlobalObject *ctx, JSValue iterator, int *isDone) { return js_regexp_string_iterator_next(ctx, iterator, 0, NULL, isDone, 0); }
