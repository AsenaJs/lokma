/// `RegExp.$1` and its like: a match notes four words, and the groups are looked for again when somebody asks. After RegExpCachedResult.cpp and RegExpGlobalDataInlines.h of JavaScriptCore (two-clause BSD).
#include "RegExpInternals.h"

JSGlobalObjectFields *JSGlobalObject_fields(JSGlobalObject *ctx) { return &ctx->regExpFields; }
RegExpCachedResult *JSGlobalObject_regExpCachedResult(JSGlobalObject *ctx) { return &ctx->regExpFields.regExpGlobalData.cachedResult; }

void RegExpCachedResult_visit(RegExpCachedResult *c, SlotVisitor *v)
{
    SlotVisitor_appendCell(v, c->lastInput);
    SlotVisitor_appendCell(v, c->lastRegExp);
    SlotVisitor_appendCell(v, c->reifiedInput);
    SlotVisitor_appendCell(v, c->reifiedResult);
    SlotVisitor_appendCell(v, c->reifiedLeftContext);
    SlotVisitor_appendCell(v, c->reifiedRightContext);
}
void RegExpCachedResult_record(JSGlobalObject *ctx, RegExp *r, JSString *input, MatchResult result, bool oneCharacterMatch)
{
    RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    c->lastRegExp = r;
    c->lastInput = input;
    c->result = result;
    c->reified = false;
    c->oneCharacterMatch = oneCharacterMatch;
    Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
}
static bool hasMatch(const RegExpCachedResult *c) { return c->lastRegExp && c->result.start != JSRegExpNoMatch; }

static void makeResultPrecise(RegExpCachedResult *c)
{
    const StringImpl *text = JSString_valueInternal(c->lastInput), *word = JSString_valueInternal(c->lastRegExp->atom);
    const uint32_t wanted = StringImpl_is8Bit(word) ? *(const uint8_t *)word->data : *(const uint16_t *)word->data;
    for (uint32_t i = text->length; i--;)
        if ((StringImpl_is8Bit(text) ? ((const uint8_t *)text->data)[i] : ((const uint16_t *)text->data)[i]) == wanted) {
            c->result = (MatchResult){ i, i + 1 };
            break;
        }
    c->oneCharacterMatch = false;
}

static JSObject *lastResult(JSGlobalObject *ctx, RegExpCachedResult *c)
{
    if (c->reified)
        return c->reifiedResult;
    if (!c->lastInput)
        c->lastInput = jsEmptyString(ctx->rt);
    JSString *input = c->lastInput;
    JSObject *made;
    if (hasMatch(c)) {
        if (c->oneCharacterMatch)
            makeResultPrecise(c);
        RegExp *r = c->lastRegExp;
        MatchResult again = RegExp_matchWithGroups(ctx, r, input, (uint32_t)c->result.start, r->ovector);
        if (JS_HasException(ctx))
            return NULL;
        made = again.start == JSRegExpNoMatch ? createEmptyRegExpMatchesArray(ctx, input, r) : createRegExpMatchesArray(ctx, input, r, again, r->ovector);
    } else {
        if (!c->lastRegExp && !(c->lastRegExp = RegExpCache_ensureEmptyRegExp(ctx)))
            return NULL;
        c->result = (MatchResult){ 0, 0 };
        made = createEmptyRegExpMatchesArray(ctx, input, c->lastRegExp);
    }
    if (!made)
        return NULL;
    c->reifiedInput = input;
    c->reifiedResult = made;
    c->reifiedLeftContext = c->reifiedRightContext = NULL;
    c->reified = true;
    Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
    return made;
}

JSValue RegExpCachedResult_group(JSGlobalObject *ctx, uint32_t number)
{
    RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    if (!number && !c->reified && hasMatch(c)) {
        if (c->oneCharacterMatch)
            makeResultPrecise(c);
        return JSValue_fromCell(jsSubstring(ctx, c->lastInput, (uint32_t)c->result.start, (uint32_t)(c->result.end - c->result.start)));
    }
    JSObject *list = lastResult(ctx, c);
    if (!list)
        return ValueException;
    const uint32_t length = JSArray_length(list);
    if (number == UINT32_MAX && length > 1)
        number = length - 1;
    if (number >= length)
        return JSValue_fromCell(jsEmptyString(ctx->rt));
    JSValue v = JS_GetPropertyUint32(ctx, JSValue_fromCell(list), number);
    JS_FreeValue(ctx, v);
    return JS_IsUndefined(v) ? JSValue_fromCell(jsEmptyString(ctx->rt)) : v;
}
static JSValue context(JSGlobalObject *ctx, bool isLeft)
{
    RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    if (!hasMatch(c) && !c->reified)
        return JSValue_fromCell(jsEmptyString(ctx->rt));
    if (c->oneCharacterMatch)
        makeResultPrecise(c);
    if (!c->reified)
        return JSValue_fromCell(isLeft ? jsSubstring(ctx, c->lastInput, 0, (uint32_t)c->result.start) : jsSubstring(ctx, c->lastInput, (uint32_t)c->result.end, JSString_length(c->lastInput) - (uint32_t)c->result.end));
    JSString **kept = isLeft ? &c->reifiedLeftContext : &c->reifiedRightContext;
    if (!*kept) {
        *kept = isLeft ? jsSubstring(ctx, c->reifiedInput, 0, (uint32_t)c->result.start) : jsSubstring(ctx, c->reifiedInput, (uint32_t)c->result.end, JSString_length(c->reifiedInput) - (uint32_t)c->result.end);
        Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
    }
    return JSValue_fromCell(*kept);
}
JSValue RegExpCachedResult_leftContext(JSGlobalObject *ctx) { return context(ctx, true); }
JSValue RegExpCachedResult_rightContext(JSGlobalObject *ctx) { return context(ctx, false); }
JSValue RegExpCachedResult_input(JSGlobalObject *ctx)
{
    const RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    JSString *text = c->reified ? c->reifiedInput : c->lastInput;
    return JSValue_fromCell(text ? text : jsEmptyString(ctx->rt));
}
bool RegExpCachedResult_setInput(JSGlobalObject *ctx, JSString *input)
{
    RegExpCachedResult *c = JSGlobalObject_regExpCachedResult(ctx);
    if (!lastResult(ctx, c) || context(ctx, true) == ValueException || context(ctx, false) == ValueException)
        return false;
    c->reifiedInput = input;
    Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
    return true;
}
