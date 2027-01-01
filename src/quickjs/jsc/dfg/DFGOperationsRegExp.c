/// The operations of regular expressions for compiled code, after dfg/DFGOperations.cpp of JavaScriptCore (two-clause BSD). The expressions are the regular expressions's (RegExpInternals.h); what may be seen by a script goes through the methods
/// of the library, which ask themselves whether anybody can see it.
#include "DFGOperationsCommon.h"
#include "JSBigInt.h"
#include "OperatorsForCode.h"
#include "RegExpInternals.h"

#define LIBRARY(name, ...) JSValue name(JSGlobalObject *ctx, JSValue thisValue, int argc, JSValue *argv __VA_OPT__(,) __VA_ARGS__)
LIBRARY(js_string_match, int atom);
LIBRARY(js_string_split);
LIBRARY(js_string_replace, int isReplaceAll);
LIBRARY(js_regexp_constructor);
LIBRARY(js_regexp_Symbol_split);

static inline JSValue valueOf(const void *cell) { return JSValue_fromCell((JSCell *)(uintptr_t)cell); }
/// JSValue::toStringOrNull. NULL after an exception.
static JSString *toText(JSGlobalObject *ctx, JSValue v)
{
    if (JSValue_isCell(v) && JSValue_asCell(v)->type == StringType)
        return asString(v);
    const JSValue text = JSValue_toString(ctx, v);
    return text == ValueException ? NULL : asString(text);
}
static RegExpObject *regExpObjectOrThrow(JSGlobalObject *ctx, JSValue base, const char *sentence)
{
    if (isObject(base) && JSValue_asCell(base)->type == RegExpObjectType)
        return (RegExpObject *)(void *)JSValue_asCell(base);
    JS_ThrowTypeError(ctx, "%s", sentence);
    return NULL;
}

/// --- births
static ExceptionOperationResult newRegExp(JSGlobalObject *ctx, VM *vm, const Structure *structure, JSValue content, JSValue flags)
{
    JSGlobalObject *realm = structure->realm ? structure->realm : ctx;
    JSValue arguments[] = { content, flags };
    RETURN_OWNED(js_regexp_constructor(realm, realm->regexp_ctor, 2, arguments));
}
REALM_OPERATION(NewRegExpUntyped, Structure *structure, EncodedJSValue content, EncodedJSValue flags)
{
    PROLOGUE();
    return newRegExp(ctx, vm, structure, content, flags);
}
REALM_OPERATION(NewRegExpString, Structure *structure, JSString *content, JSString *flags)
{
    PROLOGUE();
    return newRegExp(ctx, vm, structure, valueOf(content), valueOf(flags));
}
REALM_OPERATION(NewRegExpWithLastIndex, JSCell *regExp, EncodedJSValue lastIndex)
{
    PROLOGUE();
    RegExpObject *result = (RegExpObject *)(void *)RegExpObject_create(vm, JSGlobalObject_regExpStructure(ctx), (RegExp *)(void *)regExp, true);
    result->lastIndex = lastIndex;
    Heap_writeBarrierOwner(vm, &result->object.cell);
    RETURN_POINTER(result);
}
VM_OPERATION(NewRegExpStringIterator, Structure *structure)
{
    JIT_OPERATION_PROLOGUE(vm);
    const JSValue fields[] = { ValueNull, ValueNull, JSValue_fromInt32(0) };
    RETURN_POINTER(JSInternalFieldObject_create(vm, structure, JSRegExpStringIterator_numberOfInternalFields, fields));
}

/// --- exec
REALM_OPERATION(RegExpExecString, RegExpObject *object, JSString *text)
{
    PROLOGUE();
    RETURN_VALUE(RegExpObject_exec(ctx, object, text));
}
REALM_OPERATION(RegExpExec, RegExpObject *object, EncodedJSValue argument)
{
    PROLOGUE();
    JSString *text = toText(ctx, argument);
    RETURN_IF_EXCEPTION();
    RETURN_VALUE(RegExpObject_exec(ctx, object, text));
}
REALM_OPERATION(RegExpExecGeneric, EncodedJSValue base, EncodedJSValue argument)
{
    PROLOGUE();
    RegExpObject *object = regExpObjectOrThrow(ctx, base, "Builtin RegExp exec can only be called on a RegExp object");
    RETURN_IF_EXCEPTION();
    JSString *text = toText(ctx, argument);
    RETURN_IF_EXCEPTION();
    RETURN_VALUE(RegExpObject_exec(ctx, object, text));
}
/// Without an object: nobody asks for its `lastIndex`, and the search begins at the first letter.
REALM_OPERATION(RegExpExecNonGlobalOrSticky, RegExp *regExp, JSString *text)
{
    PROLOGUE();
    JSString_value(ctx, text);
    RETURN_IF_EXCEPTION();
    int32_t *ovector = regExp->ovector;
    const MatchResult match = RegExp_matchWithGroups(ctx, regExp, text, 0, ovector);
    RETURN_IF_EXCEPTION();
    if (match.start == JSRegExpNoMatch)
        RETURN_VALUE(ValueNull);
    RegExpCachedResult_record(ctx, regExp, text, match, false);
    RETURN_VALUE(valueOf(createRegExpMatchesArray(ctx, text, regExp, match, ovector)));
}
REALM_OPERATION(RegExpExecStickyKnownRegExp, RegExp *regExp, RegExpObject *object, JSString *text)
{
    PROLOGUE();
    RETURN_VALUE(RegExpObject_exec(ctx, object, text));
}

/// --- test and search
static ExceptionOperationResult test(JSGlobalObject *ctx, VM *vm, RegExpObject *object, JSString *text)
{
    MatchResult match;
    const bool isAsked = RegExpObject_match(ctx, object, text, NULL, &match);
    RETURN_WORD(isAsked && match.start != JSRegExpNoMatch);
}
REALM_OPERATION(RegExpTestString, RegExpObject *object, JSString *text)
{
    PROLOGUE();
    return test(ctx, vm, object, text);
}
REALM_OPERATION(RegExpTest, RegExpObject *object, EncodedJSValue argument)
{
    PROLOGUE();
    JSString *text = toText(ctx, argument);
    RETURN_IF_EXCEPTION();
    return test(ctx, vm, object, text);
}
REALM_OPERATION(RegExpTestGeneric, EncodedJSValue base, EncodedJSValue argument)
{
    PROLOGUE();
    RegExpObject *object = regExpObjectOrThrow(ctx, base, "Builtin RegExp test can only be called on a RegExp object");
    RETURN_IF_EXCEPTION();
    JSString *text = toText(ctx, argument);
    RETURN_IF_EXCEPTION();
    return test(ctx, vm, object, text);
}
REALM_OPERATION(RegExpSearchString, RegExpObject *object, JSString *text)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)RegExpObject_search(ctx, object, text));
}
REALM_OPERATION(RegExpSearch, RegExpObject *object, EncodedJSValue argument)
{
    PROLOGUE();
    JSString *text = toText(ctx, argument);
    RETURN_IF_EXCEPTION();
    RETURN_WORD((uint32_t)RegExpObject_search(ctx, object, text));
}

/// --- match and split
REALM_OPERATION(RegExpMatchFastString, RegExpObject *object, JSString *text)
{
    PROLOGUE();
    RETURN_VALUE(RegExpObject_regExp(object)->flags & YarrFlag_Global ? RegExpObject_matchGlobal(ctx, object, text) : RegExpObject_exec(ctx, object, text));
}
/// The compiler has set `lastIndex` to 0.
REALM_OPERATION(RegExpMatchFastGlobalString, RegExp *regExp, JSString *text)
{
    PROLOGUE();
    RETURN_VALUE(RegExp_collectMatches(ctx, regExp, text));
}
/// A limit that is no number can run a script, and an expression with `y` moves its `lastIndex`: the method does both.
REALM_OPERATION(RegExpSplitFast, RegExpObject *object, JSString *text, EncodedJSValue limit)
{
    PROLOGUE();
    uint32_t most = UINT32_MAX;
    if ((limit != ValueUndefined && !JSValue_isInt32(limit) && !JSValue_isDouble(limit)) || RegExpObject_regExp(object)->flags & YarrFlag_Sticky) {
        JSValue arguments[] = { valueOf(text), limit };
        RETURN_OWNED(js_regexp_Symbol_split(ctx, valueOf(object), 2, arguments));
    }
    if (limit != ValueUndefined)
        JS_ToUint32(ctx, &most, limit);
    RETURN_VALUE(RegExpObject_splitFast(ctx, object, text, most));
}
REALM_OPERATION(StringSplitRegExp, JSString *text, RegExpObject *separator, EncodedJSValue limit)
{
    PROLOGUE();
    JSValue arguments[] = { valueOf(separator), limit };
    RETURN_OWNED(js_string_split(ctx, valueOf(text), 2, arguments));
}
#define MATCH_OPERATION(name, type, atom) \
    REALM_OPERATION(name, JSString *text, type *regExp) \
    { \
        PROLOGUE(); \
        JSValue argument = valueOf(regExp); \
        RETURN_OWNED(js_string_match(ctx, valueOf(text), 1, &argument, atom)); \
    }
MATCH_OPERATION(StringMatch, JSString, JS_ATOM_Symbol_match)
MATCH_OPERATION(StringMatchRegExp, RegExpObject, JS_ATOM_Symbol_match)
MATCH_OPERATION(StringSearch, JSString, JS_ATOM_Symbol_search)
MATCH_OPERATION(StringSearchRegExp, RegExpObject, JS_ATOM_Symbol_search)
/// The next match, `null` when the iterator is done.
REALM_OPERATION(RegExpStringIteratorNext, JSCell *iterator)
{
    PROLOGUE();
    int isDone = false;
    const JSValue result = RegExpStringIterator_next(ctx, valueOf(iterator), &isDone);
    RETURN_IF_EXCEPTION();
    if (isDone)
        RETURN_VALUE(ValueNull);
    RETURN_OWNED(result);
}

/// --- replace
static ExceptionOperationResult replace(JSGlobalObject *ctx, VM *vm, JSString *text, RegExpObject *search, JSString *replacement, bool isReplaceAll)
{
    JSValue arguments[] = { valueOf(search), valueOf(replacement ? replacement : jsEmptyString(vm)) };
    RETURN_OWNED(js_string_replace(ctx, valueOf(text), 2, arguments, isReplaceAll));
}
REALM_OPERATION(StringProtoFuncReplaceRegExpEmptyStr, JSString *text, RegExpObject *search)
{
    PROLOGUE();
    return replace(ctx, vm, text, search, NULL, false);
}
REALM_OPERATION(StringProtoFuncReplaceAllRegExpEmptyStr, JSString *text, RegExpObject *search)
{
    PROLOGUE();
    return replace(ctx, vm, text, search, NULL, true);
}
REALM_OPERATION(StringProtoFuncReplaceRegExpString, JSString *text, RegExpObject *search, JSString *replacement)
{
    PROLOGUE();
    return replace(ctx, vm, text, search, replacement, false);
}
REALM_OPERATION(StringProtoFuncReplaceAllRegExpString, JSString *text, RegExpObject *search, JSString *replacement)
{
    PROLOGUE();
    return replace(ctx, vm, text, search, replacement, true);
}

/// --- for the code of Yarr
BARE_OPERATION(uint64_t, AreUCS2CanonicallyEquivalent, uint32_t a, uint32_t b) { return Yarr_areUCS2CanonicallyEquivalent((uint16_t)a, (uint16_t)b); }
BARE_OPERATION(uint64_t, AreUnicodeCanonicallyEquivalent, uint32_t a, uint32_t b) { return Yarr_areUnicodeCanonicallyEquivalent(a, b); }
