/// The operations of texts for compiled code, after dfg/DFGOperations.cpp and ftl/FTLOperations.cpp of JavaScriptCore (two-clause BSD). The texts themselves are the texts's (JSString.h), what a method does with them is the
/// library's: an operation looks into a rope without joining it where JavaScriptCore does, and calls the method for everything else.
#include "DFGOperationsCommon.h"
#include "OperatorsForCode.h"
#include "dfg_codegen.h"

#define LIBRARY(name) JSValue name(JSGlobalObject *ctx, JSValue thisValue, int argc, JSValue *argv)
#define LIBRARY_MAGIC(name) JSValue name(JSGlobalObject *ctx, JSValue thisValue, int argc, JSValue *argv, int magic)
LIBRARY(js_string_fromCodePoint);
LIBRARY(js_string_localeCompare);
LIBRARY(js_string_split);
LIBRARY(js_string_toString);
LIBRARY(js_function_toString);
LIBRARY_MAGIC(js_string_indexOf);
LIBRARY_MAGIC(js_string_includes);
LIBRARY_MAGIC(js_string_trim);
LIBRARY_MAGIC(js_string_toLowerCase);
LIBRARY_MAGIC(js_string_replace);
JSValue js_string_replace_usual(JSGlobalObject *ctx, JSValue thisValue, int argc, JSValue *argv, int isReplaceAll);

/// JSString::minLengthForRopeWalk: from this length on one letter is looked for in the pieces of a rope.
enum { minLengthForRopeWalk = 0x128 };
enum { TextStartsWith = 1, TextEndsWith = 2, TrimStart = 1, TrimEnd = 2 };

static inline JSValue textValue(const JSString *s) { return JSValue_fromCell((JSCell *)(uintptr_t)s); }
static inline bool isText(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == StringType; }
static inline JSString *emptyText(VM *vm) { return VM_texts(vm)->smallStrings.emptyString; }
/// JSValue::toString: a rope stays a rope. NULL after an exception.
static inline JSString *toText(JSGlobalObject *ctx, JSValue v)
{
    if (isText(v))
        return asString(v);
    const JSValue text = JSValue_toString(ctx, v);
    return text == ValueException ? NULL : asString(text);
}
static inline uint32_t placeIn(int32_t place, uint32_t length) { return place < 0 ? 0 : (uint32_t)place < length ? (uint32_t)place : length; }
static inline uint32_t placeFromEnd(int32_t place, uint32_t length) { return place >= 0 ? placeIn(place, length) : placeIn((int32_t)length + place, length); }

VM_OPERATION(NewStringObject, JSString *text, Structure *structure)
{
    JIT_OPERATION_PROLOGUE(vm);
    RETURN_POINTER(JSWrapperObject_create(vm, structure, JSValue_fromCell(text)));
}
VM_OPERATION(SingleCharacterString, int32_t character)
{
    JIT_OPERATION_PROLOGUE(vm);
    RETURN_POINTER(jsSingleCharacterString(vm, (uint16_t)character));
}

REALM_OPERATION(ResolveRopeString, JSRopeString *rope)
{
    PROLOGUE();
    JSString_value(ctx, &rope->string);
    RETURN_POINTER(rope);
}
REALM_OPERATION(MakeRope2, JSString *left, JSString *right)
{
    PROLOGUE();
    RETURN_POINTER(jsString2(ctx, left, right));
}
REALM_OPERATION(MakeRope3, JSString *a, JSString *b, JSString *c)
{
    PROLOGUE();
    RETURN_POINTER(jsString3(ctx, a, b, c));
}
REALM_OPERATION(StrCat2, EncodedJSValue a, EncodedJSValue b)
{
    PROLOGUE();
    JSString *first = toText(ctx, a);
    RETURN_IF_EXCEPTION();
    JSString *second = toText(ctx, b);
    RETURN_IF_EXCEPTION();
    RETURN_POINTER(jsString2(ctx, first, second));
}
REALM_OPERATION(StrCat3, EncodedJSValue a, EncodedJSValue b, EncodedJSValue c)
{
    PROLOGUE();
    JSString *first = toText(ctx, a);
    RETURN_IF_EXCEPTION();
    JSString *second = toText(ctx, b);
    RETURN_IF_EXCEPTION();
    JSString *third = toText(ctx, c);
    RETURN_IF_EXCEPTION();
    RETURN_POINTER(jsString3(ctx, first, second, third));
}
REALM_OPERATION(MakeAtomString1, JSString *a)
{
    PROLOGUE();
    RETURN_POINTER(jsAtomString(ctx, a));
}
REALM_OPERATION(MakeAtomString2, JSString *a, JSString *b)
{
    PROLOGUE();
    RETURN_POINTER(jsAtomString2(ctx, a, b));
}
REALM_OPERATION(MakeAtomString3, JSString *a, JSString *b, JSString *c)
{
    PROLOGUE();
    RETURN_POINTER(jsAtomString3(ctx, a, b, c));
}
REALM_OPERATION(MakeAtomString2WithCache, JSString *a, JSString *b, ConcatKeyAtomStringCache *cache)
{
    PROLOGUE();
    RETURN_POINTER(ConcatKeyAtomStringCache_getOrInsert(ctx, cache, a, b, NULL));
}
REALM_OPERATION(MakeAtomString3WithCache, JSString *a, JSString *b, JSString *c, ConcatKeyAtomStringCache *cache)
{
    PROLOGUE();
    RETURN_POINTER(ConcatKeyAtomStringCache_getOrInsert(ctx, cache, a, b, c));
}

REALM_OPERATION(ToString, EncodedJSValue value)
{
    PROLOGUE();
    RETURN_POINTER(toText(ctx, value));
}
REALM_OPERATION(ToStringOnCell, JSCell *cell)
{
    PROLOGUE();
    RETURN_POINTER(toText(ctx, JSValue_fromCell(cell)));
}
/// String(value): a symbol gives its description.
static JSString *stringConstructor(JSGlobalObject *ctx, JSValue value)
{
    if (JSValue_isCell(value) && JSValue_asCell(value)->type == SymbolType)
        return Symbol_descriptiveString(ctx, (Symbol *)(void *)JSValue_asCell(value));
    return toText(ctx, value);
}
REALM_OPERATION(CallStringConstructor, EncodedJSValue value)
{
    PROLOGUE();
    RETURN_POINTER(stringConstructor(ctx, value));
}
REALM_OPERATION(CallStringConstructorOnCell, JSCell *cell)
{
    PROLOGUE();
    RETURN_POINTER(stringConstructor(ctx, JSValue_fromCell(cell)));
}
REALM_OPERATION(StringValueOf, EncodedJSValue value)
{
    PROLOGUE();
    if (isText(value))
        RETURN_POINTER(asString(value));
    RETURN_OWNED(js_string_toString(ctx, value, 0, NULL));
}
REALM_OPERATION(SymbolToString, Symbol *symbol)
{
    PROLOGUE();
    RETURN_POINTER(Symbol_descriptiveString(ctx, symbol));
}
REALM_OPERATION(FunctionToString, JSFunction *function)
{
    PROLOGUE();
    RETURN_OWNED(js_function_toString(ctx, JSValue_fromCell((JSCell *)(void *)function), 0, NULL));
}

static JSString *textOfCodePoint(JSGlobalObject *ctx, JSValue number)
{
    return (JSString *)(void *)releasedCell(JS_GetRuntime(ctx), js_string_fromCodePoint(ctx, ValueUndefined, 1, &number));
}
REALM_OPERATION(StringFromCharCode, int32_t letter)
{
    PROLOGUE();
    RETURN_POINTER(jsSingleCharacterString(vm, (uint16_t)letter));
}
REALM_OPERATION(StringFromCharCodeUntyped, EncodedJSValue value)
{
    PROLOGUE();
    uint32_t letter = 0;
    if (JS_ToUint32(ctx, &letter, value))
        OPERATION_RETURN(vm, 0);
    RETURN_VALUE(textValue(jsSingleCharacterString(vm, (uint16_t)letter)));
}
REALM_OPERATION(StringFromCodePoint, int32_t point)
{
    PROLOGUE();
    RETURN_POINTER(textOfCodePoint(ctx, JSValue_fromInt32(point)));
}
REALM_OPERATION(StringFromCodePointUntyped, EncodedJSValue value)
{
    PROLOGUE();
    RETURN_VALUE(textValue(textOfCodePoint(ctx, value)));
}

REALM_OPERATION(StringSubstr, JSCell *text, int32_t from, int32_t span)
{
    PROLOGUE();
    RETURN_POINTER(jsSubstring(ctx, (JSString *)(void *)text, (uint32_t)from, (uint32_t)span));
}
REALM_OPERATION(StringSubstrGeneric, JSCell *cell, int32_t start, int32_t count)
{
    PROLOGUE();
    JSString *text = (JSString *)(void *)cell;
    const uint32_t length = JSString_length(text), from = placeFromEnd(start, length);
    RETURN_POINTER(jsSubstring(ctx, text, from, placeIn(count, length - from)));
}
static JSString *slice(JSGlobalObject *ctx, JSString *text, int32_t start, int32_t end)
{
    const uint32_t length = JSString_length(text), from = placeFromEnd(start, length), to = placeFromEnd(end, length);
    return jsSubstring(ctx, text, from, from < to ? to - from : 0);
}
static JSString *substring(JSGlobalObject *ctx, JSString *text, int32_t start, int32_t end)
{
    const uint32_t length = JSString_length(text), a = placeIn(start, length), b = placeIn(end, length);
    return jsSubstring(ctx, text, a < b ? a : b, a < b ? b - a : a - b);
}
REALM_OPERATION(StringSlice, JSString *text, int32_t start)
{
    PROLOGUE();
    RETURN_POINTER(slice(ctx, text, start, INT32_MAX));
}
REALM_OPERATION(StringSliceWithEnd, JSString *text, int32_t start, int32_t end)
{
    PROLOGUE();
    RETURN_POINTER(slice(ctx, text, start, end));
}
REALM_OPERATION(StringSubstring, JSString *text, int32_t start)
{
    PROLOGUE();
    RETURN_POINTER(substring(ctx, text, start, INT32_MAX));
}
REALM_OPERATION(StringSubstringWithEnd, JSString *text, int32_t start, int32_t end)
{
    PROLOGUE();
    RETURN_POINTER(substring(ctx, text, start, end));
}
#define ONE_TEXT(name, function, magic) \
    REALM_OPERATION(name, JSString *text) \
    { \
        PROLOGUE(); \
        RETURN_OWNED(function(ctx, textValue(text), 0, NULL, magic)); \
    }
ONE_TEXT(StringTrim, js_string_trim, TrimStart | TrimEnd)
ONE_TEXT(StringTrimStart, js_string_trim, TrimStart)
ONE_TEXT(StringTrimEnd, js_string_trim, TrimEnd)
/// `failingIndex` says how many letters compiled code has seen already; the method finds that out itself.
#define CASE_OF_TEXT(name, toLower) \
    REALM_OPERATION(name, JSString *text, uint32_t failingIndex) \
    { \
        PROLOGUE(); \
        RETURN_OWNED(js_string_toLowerCase(ctx, textValue(text), 0, NULL, toLower)); \
    }
CASE_OF_TEXT(ToUpperCase, 0)
CASE_OF_TEXT(ToLowerCase, 1)
REALM_OPERATION(StringLocaleCompare, JSString *base, JSString *argument)
{
    PROLOGUE();
    JSValue other = textValue(argument);
    RETURN_WORD((uint32_t)js_string_localeCompare(ctx, textValue(base), 1, &other));
}

/// The place of a letter from `start` on, -1 if there is none or behind an exception.
static int32_t indexOfLetter(JSGlobalObject *ctx, JSString *base, uint16_t letter, uint32_t start)
{
    if (JSString_isRope(base) && JSString_length(base) >= minLengthForRopeWalk) {
        const int64_t found = JSString_tryFindOneChar(base, letter, &start);
        if (found != JSString_tooComplex)
            return (int32_t)found;
    }
    StringView view;
    if (!JSString_view(ctx, base, &view))
        return -1;
    const size_t found = StringView_find(view, letter, start);
    return found == WTF_notFound ? -1 : (int32_t)found;
}
static int32_t lastIndexOfLetter(JSGlobalObject *ctx, JSString *base, uint16_t letter, uint32_t start)
{
    if (JSString_isRope(base) && JSString_length(base) >= minLengthForRopeWalk) {
        const int64_t found = JSString_tryFindLastOneChar(base, letter, &start);
        if (found != JSString_tooComplex)
            return (int32_t)found;
    }
    StringView view;
    if (!JSString_view(ctx, base, &view))
        return -1;
    const size_t found = StringView_reverseFind(view, letter, start);
    return found == WTF_notFound ? -1 : (int32_t)found;
}
static int32_t indexOfText(JSGlobalObject *ctx, JSString *base, JSString *argument, int32_t position)
{
    const uint32_t length = JSString_length(base), sought = JSString_length(argument), start = placeIn(position, length);
    if (length < (uint64_t)sought + start)
        return -1;
    if (sought == 1) {
        StringView letter;
        return JSString_view(ctx, argument, &letter) ? indexOfLetter(ctx, base, StringView_at(letter, 0), start) : -1;
    }
    JSValue arguments[] = { textValue(argument), JSValue_fromInt32((int32_t)start) };
    return (int32_t)js_string_indexOf(ctx, textValue(base), 2, arguments, 0);
}
static int32_t lastIndexOfText(JSGlobalObject *ctx, JSString *base, JSString *argument, int32_t position)
{
    const uint32_t length = JSString_length(base), sought = JSString_length(argument);
    if (length < sought)
        return -1;
    const uint32_t start = placeIn(position, length - sought);
    if (sought == 1) {
        StringView letter;
        return JSString_view(ctx, argument, &letter) ? lastIndexOfLetter(ctx, base, StringView_at(letter, 0), start) : -1;
    }
    JSValue arguments[] = { textValue(argument), JSValue_fromInt32((int32_t)start) };
    return (int32_t)js_string_indexOf(ctx, textValue(base), 2, arguments, 1);
}
REALM_OPERATION(StringIndexOf, JSString *base, JSString *argument)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)indexOfText(ctx, base, argument, 0));
}
REALM_OPERATION(StringIndexOfWithIndex, JSString *base, JSString *argument, int32_t position)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)indexOfText(ctx, base, argument, position));
}
REALM_OPERATION(StringIndexOfWithOneChar, JSString *base, int32_t letter)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)indexOfLetter(ctx, base, (uint16_t)letter, 0));
}
REALM_OPERATION(StringIndexOfWithIndexWithOneChar, JSString *base, int32_t position, int32_t letter)
{
    PROLOGUE();
    const uint32_t length = JSString_length(base), start = placeIn(position, length);
    RETURN_WORD((uint32_t)(start < length ? indexOfLetter(ctx, base, (uint16_t)letter, start) : -1));
}
REALM_OPERATION(StringLastIndexOf, JSString *base, JSString *argument)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)lastIndexOfText(ctx, base, argument, INT32_MAX));
}
REALM_OPERATION(StringLastIndexOfWithIndex, JSString *base, JSString *argument, int32_t position)
{
    PROLOGUE();
    RETURN_WORD((uint32_t)lastIndexOfText(ctx, base, argument, position));
}
REALM_OPERATION(StringLastIndexOfWithOneChar, JSString *base, int32_t letter)
{
    PROLOGUE();
    const uint32_t length = JSString_length(base);
    RETURN_WORD((uint32_t)(length ? lastIndexOfLetter(ctx, base, (uint16_t)letter, length - 1) : -1));
}
REALM_OPERATION(StringLastIndexOfWithIndexWithOneChar, JSString *base, int32_t position, int32_t letter)
{
    PROLOGUE();
    const uint32_t length = JSString_length(base);
    RETURN_WORD((uint32_t)(length ? lastIndexOfLetter(ctx, base, (uint16_t)letter, placeIn(position, length - 1)) : -1));
}
/// Do the letters of `part` stand at `start` in `base`? `start` and the length of `part` are inside of it.
static bool hasInfix(JSGlobalObject *ctx, JSString *base, JSString *part, uint32_t start, int which)
{
    if (JSString_length(part) == 1 && JSString_isRope(base) && JSString_length(base) >= minLengthForRopeWalk) {
        StringView letter;
        if (!JSString_view(ctx, part, &letter))
            return false;
        const int32_t there = JSString_tryGetCharAt(base, start);
        if (there >= 0)
            return there == StringView_at(letter, 0);
    }
    JSValue arguments[] = { textValue(part), JSValue_fromInt32((int32_t)(which == TextEndsWith ? start + JSString_length(part) : start)) };
    return js_string_includes(ctx, textValue(base), 2, arguments, which) == ValueTrue;
}
static bool startsWith(JSGlobalObject *ctx, JSString *base, JSString *prefix, int32_t position)
{
    const uint32_t length = JSString_length(base), start = placeIn(position, length);
    return length - start >= JSString_length(prefix) && hasInfix(ctx, base, prefix, start, TextStartsWith);
}
static bool endsWith(JSGlobalObject *ctx, JSString *base, JSString *suffix, int32_t position)
{
    const uint32_t end = placeIn(position, JSString_length(base)), length = JSString_length(suffix);
    return end >= length && hasInfix(ctx, base, suffix, end - length, TextEndsWith);
}
REALM_OPERATION(StringStartsWith, JSString *base, JSString *prefix)
{
    PROLOGUE();
    RETURN_WORD(startsWith(ctx, base, prefix, 0));
}
REALM_OPERATION(StringStartsWithWithIndex, JSString *base, JSString *prefix, int32_t position)
{
    PROLOGUE();
    RETURN_WORD(startsWith(ctx, base, prefix, position));
}
REALM_OPERATION(StringEndsWith, JSString *base, JSString *suffix)
{
    PROLOGUE();
    RETURN_WORD(endsWith(ctx, base, suffix, INT32_MAX));
}
REALM_OPERATION(StringEndsWithWithEndPosition, JSString *base, JSString *suffix, int32_t endPosition)
{
    PROLOGUE();
    RETURN_WORD(endsWith(ctx, base, suffix, endPosition));
}

REALM_OPERATION(StringSplit, JSString *text, JSString *separator, EncodedJSValue limit)
{
    PROLOGUE();
    JSValue arguments[] = { textValue(separator), limit };
    RETURN_OWNED(js_string_split(ctx, textValue(text), 2, arguments));
}

/// tryReplaceOneCharUsingString: one letter in a rope, without joining it. NULL if there is nothing of it, or behind an exception. A replacement with a dollar needs the method.
static JSString *tryReplaceOneCharUsingString(JSGlobalObject *ctx, JSString *text, JSString *search, JSString *replacement, bool checksDollar)
{
    if (!JSString_isNonSubstringRope(text) || JSString_length(text) < minLengthForRopeWalk || JSString_length(search) != 1)
        return NULL;
    StringView letter, by;
    if (!JSString_view(ctx, search, &letter))
        return NULL;
    if (checksDollar && (!JSString_view(ctx, replacement, &by) || StringView_find(by, '$', 0) != WTF_notFound))
        return NULL;
    return JSString_tryReplaceOneChar(ctx, text, StringView_at(letter, 0), replacement);
}
static JSString *replaceText(JSGlobalObject *ctx, JSString *text, JSString *search, JSValue replacement, bool checksDollar)
{
    if (isText(replacement)) {
        JSString *result = tryReplaceOneCharUsingString(ctx, text, search, asString(replacement), checksDollar);
        if (result || VM_fields(JS_GetRuntime(ctx))->exception)
            return result;
    }
    JSValue arguments[] = { textValue(search), replacement };
    return (JSString *)(void *)releasedCell(JS_GetRuntime(ctx), js_string_replace_usual(ctx, textValue(text), 2, arguments, 0));
}
static JSString *removeText(JSGlobalObject *ctx, JSString *text, JSString *search)
{
    VM *vm = JS_GetRuntime(ctx);
    JSString *result = tryReplaceOneCharUsingString(ctx, text, search, emptyText(vm), false);
    if (result || HAS_EXCEPTION())
        return result;
    const int32_t start = indexOfText(ctx, text, search, 0);
    if (HAS_EXCEPTION() || start < 0)
        return text;
    const uint32_t end = (uint32_t)start + JSString_length(search), rest = JSString_length(text) - end;
    if (!start)
        return jsSubstring(ctx, text, end, rest);
    JSString *left = jsSubstring(ctx, text, 0, (uint32_t)start);
    if (!rest || !left)
        return left;
    JSString *right = jsSubstring(ctx, text, end, rest);
    return right ? jsString2(ctx, left, right) : NULL;
}
REALM_OPERATION(StringReplaceStringString, JSString *text, JSString *search, JSString *replacement)
{
    PROLOGUE();
    RETURN_POINTER(replaceText(ctx, text, search, textValue(replacement), true));
}
REALM_OPERATION(StringReplaceStringStringWithoutSubstitution, JSString *text, JSString *search, JSString *replacement)
{
    PROLOGUE();
    RETURN_POINTER(replaceText(ctx, text, search, textValue(replacement), false));
}
REALM_OPERATION(StringReplaceStringGeneric, JSString *text, JSString *search, EncodedJSValue replacement)
{
    PROLOGUE();
    RETURN_POINTER(replaceText(ctx, text, search, replacement, true));
}
REALM_OPERATION(StringReplaceStringEmptyString, JSString *text, JSString *search)
{
    PROLOGUE();
    RETURN_POINTER(removeText(ctx, text, search));
}
/// The three with a table of BoyerMooreHorspool: the table says how far a search may jump, never what it finds. The method searches without it.
REALM_OPERATION(StringReplaceStringStringWithTable8, JSString *text, JSString *search, JSString *replacement, const uint8_t *table)
{
    PROLOGUE();
    RETURN_POINTER(replaceText(ctx, text, search, textValue(replacement), true));
}
REALM_OPERATION(StringReplaceStringStringWithoutSubstitutionWithTable8, JSString *text, JSString *search, JSString *replacement, const uint8_t *table)
{
    PROLOGUE();
    RETURN_POINTER(replaceText(ctx, text, search, textValue(replacement), false));
}
REALM_OPERATION(StringReplaceStringEmptyStringWithTable8, JSString *text, JSString *search, const uint8_t *table)
{
    PROLOGUE();
    RETURN_POINTER(removeText(ctx, text, search));
}
#define REPLACE_GENERIC(name, isReplaceAll) \
    REALM_OPERATION(name, EncodedJSValue text, EncodedJSValue search, EncodedJSValue replacement) \
    { \
        PROLOGUE(); \
        JSValue arguments[] = { search, replacement }; \
        RETURN_OWNED(js_string_replace(ctx, text, 2, arguments, isReplaceAll)); \
    }
REPLACE_GENERIC(StringProtoFuncReplaceGeneric, 0)
REPLACE_GENERIC(StringProtoFuncReplaceAllGeneric, 1)

/// JSStringIterator::advance: the text at `position` and the next one; the empty text and -1 at the end.
JIT_OPERATION_ATTRIBUTES UGPRPair operationStringIteratorNext(JSGlobalObject *ctx, JSString *text, int32_t position)
{
    PROLOGUE();
    if (position < 0 || (uint32_t)position >= JSString_length(text))
        return (UGPRPair){ (uintptr_t)emptyText(vm), (uint32_t)-1 };
    StringView view;
    if (!JSString_view(ctx, text, &view))
        return (UGPRPair){ 0, 0 };
    const uint16_t first = StringView_at(view, (uint32_t)position);
    if ((first & 0xfc00) != 0xd800 || (uint32_t)position + 1 >= view.length || (StringView_at(view, (uint32_t)position + 1) & 0xfc00) != 0xdc00)
        return (UGPRPair){ (uintptr_t)jsSingleCharacterString(vm, first), (uint32_t)position + 1 };
    return (UGPRPair){ (uintptr_t)jsSubstring(ctx, text, (uint32_t)position, 2), (uint32_t)position + 2 };
}

/// UnlinkedStringJumpTable::indexForValue. UINT32_MAX: no case has these letters.
static uint32_t indexForValue(const UnlinkedStringJumpTable *table, const StringImpl *text)
{
    for (uint32_t i = 0; i < table->size; i++)
        if (StringImpl_equal(table->offsetTable[i].key, text))
            return table->offsetTable[i].indexInTable;
    return UINT32_MAX;
}
REALM_OPERATION(SwitchString, size_t tableIndex, const UnlinkedStringJumpTable *table, JSString *text)
{
    PROLOGUE();
    const StringImpl *letters = JSString_value(ctx, text);
    RETURN_IF_EXCEPTION();
    const CodeBlock *codeBlock = ((const CallFrame *)__builtin_frame_address(1))->codeBlock;
    const struct StringJumpTable *linked = &((const DFGJITCode *)(const void *)codeBlock->jitCode)->stringSwitchJumpTables[tableIndex];
    const uint32_t index = indexForValue(table, letters);
    RETURN_POINTER(index == UINT32_MAX ? linked->ctiDefault : linked->ctiOffsets[index]);
}
JIT_OPERATION_ATTRIBUTES uint64_t operationSwitchStringAndGetIndex(JSGlobalObject *ctx, const UnlinkedStringJumpTable *table, JSString *text)
{
    PROLOGUE();
    const uint32_t length = JSString_length(text);
    if (length < table->minLength || length > table->maxLength)
        return UINT32_MAX;
    const StringImpl *letters = JSString_value(ctx, text);
    return HAS_EXCEPTION() ? 0 : indexForValue(table, letters);
}
/// Without an exception when there is no memory: NULL sends the code to the slow path.
JIT_OPERATION_ATTRIBUTES void *operationSwitchStringResolveRopeAndGetCharacters8(JSGlobalObject *ctx, JSString *text)
{
    PROLOGUE();
    const StringImpl *letters = JSString_tryResolve(vm, text);
    return letters && StringImpl_is8Bit(letters) ? (void *)(uintptr_t)letters->data : NULL;
}
