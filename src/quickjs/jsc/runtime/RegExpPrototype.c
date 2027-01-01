/// The short ways of search, match and split: one match after the other, without `exec`. The caller has asked js_is_untouched(), so no script can see it. RegExpPrototype.cpp of JavaScriptCore (LGPL licence) was
/// not read: written from our own description. The short way of replace is in jsc/doors/regexp.c, beside the buffers of the library.
#include "RegExpInternals.h"

int64_t RegExpObject_search(JSGlobalObject *ctx, RegExpObject *o, JSString *text)
{
    if (!JSString_value(ctx, text))
        return -2;
    RegExp *r = RegExpObject_regExp(o);
    MatchResult result = RegExp_match(ctx, r, text, 0);
    if (JS_HasException(ctx))
        return -2;
    if (result.start == JSRegExpNoMatch)
        return -1;
    RegExpCachedResult_record(ctx, r, text, result, false);
    return (int64_t)result.start;
}

enum { piecesOnStack = 64, maximumOfMatchesBeforeCounting = 100000 };
/// Values for a list, first on the stack: there the collector sees them, and most lists are short.
typedef struct Pieces { JSValue first[piecesOnStack]; uint32_t count; JSObject *list; } Pieces;
static JSObject *listOf(JSGlobalObject *ctx, const JSValue *values, uint32_t count)
{
    JSObject *list = JSArray_tryCreateWithValues(ctx, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | ContiguousShape), values, 1, count);
    if (!list)
        JS_ThrowOutOfMemory(ctx);
    return list;
}
static bool add(JSGlobalObject *ctx, Pieces *p, JSValue v)
{
    if (!p->list && p->count < piecesOnStack) {
        p->first[p->count++] = v;
        return true;
    }
    if (!p->list && !(p->list = listOf(ctx, p->first, p->count)))
        return false;
    if (JSObject_putDirectIndex(ctx, p->list, p->count, v, 0) != PropertyRefusal_None) {
        if (!JS_HasException(ctx))
            JS_ThrowOutOfMemory(ctx);
        return false;
    }
    p->count++;
    return true;
}
static bool addPiece(JSGlobalObject *ctx, Pieces *p, JSString *text, uint32_t start, uint32_t end) { return add(ctx, p, JSValue_fromCell(jsSubstringOfResolved(ctx->rt, text, start, end - start))); }
static JSValue endOf(JSGlobalObject *ctx, Pieces *p)
{
    JSObject *list = p->list ? p->list : listOf(ctx, p->first, p->count);
    return list ? JSValue_fromCell(list) : ValueException;
}

/// Counts what is still to come, so that a list that would be too long fails before it is made.
static bool countTheRest(JSGlobalObject *ctx, RegExp *r, JSString *text, uint32_t from, uint32_t count)
{
    const StringImpl *letters = JSString_valueInternal(text);
    while (from <= letters->length) {
        MatchResult m = RegExp_match(ctx, r, text, from);
        if (JS_HasException(ctx) || RegExp_pollInLoop(ctx, (uint32_t)(m.end - from)))
            return false;
        if (m.start == JSRegExpNoMatch)
            break;
        if (++count > INT32_MAX / 8) {
            JS_ThrowOutOfMemory(ctx);
            return false;
        }
        from = m.end > m.start ? (uint32_t)m.end : RegExp_advance(r, letters, (uint32_t)m.end);
    }
    return true;
}

JSValue RegExp_collectMatches(JSGlobalObject *ctx, RegExp *r, JSString *text)
{
    const StringImpl *letters = JSString_value(ctx, text);
    if (!letters)
        return ValueException;
    Pieces pieces = { .count = 0 };
    MatchResult last = { JSRegExpNoMatch, 0 };
    for (uint32_t from = 0; from <= letters->length;) {
        MatchResult m = RegExp_match(ctx, r, text, from);
        if (JS_HasException(ctx))
            return ValueException;
        if (m.start == JSRegExpNoMatch)
            break;
        last = m;
        RegExpCachedResult_record(ctx, r, text, m, false);
        if (RegExp_pollInLoop(ctx, (uint32_t)m.end - from) || !addPiece(ctx, &pieces, text, (uint32_t)m.start, (uint32_t)m.end))
            return ValueException;
        if (pieces.count == maximumOfMatchesBeforeCounting && !countTheRest(ctx, r, text, (uint32_t)m.end, pieces.count))
            return ValueException;
        from = m.end > m.start ? (uint32_t)m.end : RegExp_advance(r, letters, (uint32_t)m.end);
    }
    return last.start == JSRegExpNoMatch ? ValueNull : endOf(ctx, &pieces);
}
JSValue RegExpObject_matchGlobal(JSGlobalObject *ctx, RegExpObject *o, JSString *text)
{
    if (!JSString_value(ctx, text) || !RegExpObject_setLastIndex(ctx, o, 0))
        return ValueException;
    return RegExp_collectMatches(ctx, RegExpObject_regExp(o), text);
}

JSValue RegExpObject_splitFast(JSGlobalObject *ctx, RegExpObject *o, JSString *text, uint32_t limit)
{
    const StringImpl *letters = JSString_value(ctx, text);
    if (!letters)
        return ValueException;
    RegExp *r = RegExpObject_regExp(o);
    const uint32_t length = letters->length, groups = r->numSubpatterns;
    Pieces pieces = { .count = 0 };
    if (!limit)
        return endOf(ctx, &pieces);
    if (!length) {
        MatchResult m = RegExp_match(ctx, r, text, 0);
        if (JS_HasException(ctx))
            return ValueException;
        if (m.start != JSRegExpNoMatch)
            RegExpCachedResult_record(ctx, r, text, m, false);
        else if (!addPiece(ctx, &pieces, text, 0, 0))
            return ValueException;
        return endOf(ctx, &pieces);
    }
    uint32_t copied = 0, from = 0;
    int32_t small[64], *places = 2 * ((size_t)groups + 1) <= 64 ? small : NULL;
    while (from < length) {
        MatchResult m = groups ? RegExp_matchWithGroups(ctx, r, text, from, r->ovector) : RegExp_match(ctx, r, text, from);
        if (JS_HasException(ctx))
            return ValueException;
        if (m.start == JSRegExpNoMatch)
            break;
        if (places && groups)
            memcpy(places, r->ovector, 2 * ((size_t)groups + 1) * sizeof *places);
        const int32_t *ovector = places ? places : r->ovector;
        RegExpCachedResult_record(ctx, r, text, m, false);
        if (RegExp_pollInLoop(ctx, (uint32_t)m.end - from))
            return ValueException;
        if (m.start >= length)
            break;
        if (m.end == copied) {
            from = RegExp_advance(r, letters, (uint32_t)m.start);
            continue;
        }
        if (!addPiece(ctx, &pieces, text, copied, (uint32_t)m.start))
            return ValueException;
        if (pieces.count == limit)
            return endOf(ctx, &pieces);
        for (uint32_t i = 1; i <= groups; i++) {
            const int32_t start = ovector[2 * i], end = ovector[2 * i + 1];
            if (!(start >= 0 && end >= start ? addPiece(ctx, &pieces, text, (uint32_t)start, (uint32_t)end) : add(ctx, &pieces, ValueUndefined)))
                return ValueException;
            if (pieces.count == limit)
                return endOf(ctx, &pieces);
        }
        from = copied = (uint32_t)m.end;
    }
    return addPiece(ctx, &pieces, text, copied, length) ? endOf(ctx, &pieces) : ValueException;
}
