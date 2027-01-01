/// See JSStringJoiner.h (after runtime/JSStringJoiner.{h,cpp}, two-clause BSD). Unresolved ropes stay rooted until joining writes their letters straight into the result (JSString_resolveToBuffer).
#include "JSStringJoiner.h"
#include "HeapInternals.h"
#include "frame.h"
#include "quickjs.h"

static bool threw(VM *vm) { return VM_fields(vm)->exception; }

void JSStringJoiner_begin(JSStringJoiner *j, VM *vm, StringView separator)
{
    j->vm = vm, j->separator = separator, j->strings = j->inlineStrings, j->size = 0, j->capacity = sizeof j->inlineStrings / sizeof *j->inlineStrings;
    j->accumulatedStringsLength = j->stringsCount = 0, j->lastString = NULL, j->hasOverflowed = false, j->isAll8Bit = separator.is8Bit;
}
void JSStringJoiner_end(JSStringJoiner *j)
{
    for (size_t i = 0; i < j->size; i++) {
        if (j->strings[i].isRope)
            Heap_unprotectCell(j->vm, &j->strings[i].rope->cell);
        else if (j->strings[i].owner)
            StringImpl_deref(j->vm, j->strings[i].owner);
    }
    if (j->strings != j->inlineStrings)
        free(j->strings);
}
static bool tryReserve(JSStringJoiner *j, size_t count)
{
    if (count <= j->capacity)
        return true;
    const bool isInline = j->strings == j->inlineStrings;
    if (count > SIZE_MAX / 2 / sizeof *j->strings)
        return false;
    JSStringJoiner_Entry *strings = realloc(isInline ? NULL : j->strings, count * sizeof *strings);
    if (!strings)
        return false;
    if (isInline)
        memcpy(strings, j->inlineStrings, j->size * sizeof *strings);
    j->strings = strings, j->capacity = count;
    return true;
}
bool JSStringJoiner_reserveCapacity(JSGlobalObject *ctx, JSStringJoiner *j, size_t count)
{
    return tryReserve(j, count) || (JS_ThrowOutOfMemory(ctx), false);
}
static void add(JSStringJoiner *j, JSStringJoiner_Entry entry)
{
    j->stringsCount++;
    j->accumulatedStringsLength += entry.view.length;
    if (j->hasOverflowed || (j->size == j->capacity && !tryReserve(j, j->capacity * 2))) {
        j->hasOverflowed = true;
        return;
    }
    if (entry.isRope)
        Heap_protectCell(j->vm, &entry.rope->cell);
    else if (entry.owner)
        StringImpl_ref(entry.owner);
    j->isAll8Bit &= entry.view.is8Bit;
    j->strings[j->size++] = entry;
}
static void append8Bit(JSStringJoiner *j, StringImpl *string)
{
    if (string)
        add(j, (JSStringJoiner_Entry){ .view = StringImpl_view(string), .owner = string });
    else
        j->hasOverflowed = true;
    j->lastString = NULL;
}
void JSStringJoiner_appendEmptyString(JSStringJoiner *j)
{
    if (!j->hasOverflowed && j->size && !j->strings[j->size - 1].view.length && j->strings[j->size - 1].additional < UINT16_MAX) {
        j->strings[j->size - 1].additional++;
        j->stringsCount++;
    } else {
        add(j, (JSStringJoiner_Entry){ .view.is8Bit = true });
    }
    j->lastString = NULL;
}
void JSStringJoiner_appendInt32(JSStringJoiner *j, int32_t value) { append8Bit(j, NumericStrings_addInt(j->vm, &VM_texts(j->vm)->numericStrings, value)); }
void JSStringJoiner_appendDouble(JSStringJoiner *j, double value)
{
    if (value >= INT32_MIN && value <= INT32_MAX && value == (int32_t)value)
        JSStringJoiner_appendInt32(j, (int32_t)value);
    else
        append8Bit(j, NumericStrings_addDouble(j->vm, &VM_texts(j->vm)->numericStrings, value));
}
static bool appendString(JSGlobalObject *ctx, JSStringJoiner *j, JSString *string)
{
    if (j->lastString == string && j->size && j->strings[j->size - 1].additional < UINT16_MAX) {
        JSStringJoiner_Entry *entry = &j->strings[j->size - 1];
        entry->additional++, j->stringsCount++;
        j->accumulatedStringsLength += entry->view.length;
        return true;
    }
    if (JSString_isNonSubstringRope(string)) {
        add(j, (JSStringJoiner_Entry){ .view = { NULL, JSString_length(string), JSString_is8Bit(string) }, .rope = string, .isRope = true });
        j->lastString = string;
        return true;
    }
    StringView view;
    if (!JSString_view(ctx, string, &view))
        return false;
    add(j, (JSStringJoiner_Entry){ .view = view, .owner = JSString_tryGetValueImpl(JSString_isSubstring(string) ? JSRopeString_substringBase((const JSRopeString *)string) : string) });
    j->lastString = string;
    return true;
}
static JSString *asString(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == StringType ? (JSString *)JSValue_asCell(v) : NULL; }
bool JSStringJoiner_append(JSGlobalObject *ctx, JSStringJoiner *j, JSValue value)
{
    const SmallStrings *small = &VM_texts(j->vm)->smallStrings;
    if (asString(value))
        return appendString(ctx, j, asString(value));
    if (JSValue_isInt32(value))
        JSStringJoiner_appendInt32(j, JSValue_asInt32(value));
    else if (JSValue_isDouble(value))
        JSStringJoiner_appendDouble(j, JSValue_asDouble(value));
    else if (value == ValueTrue || value == ValueFalse)
        append8Bit(j, JSString_valueInternal(value == ValueTrue ? small->trueString : small->falseString));
    else if (value == ValueUndefined || value == ValueNull)
        JSStringJoiner_appendEmptyString(j);
    else {
        JSValue text = JS_ToString(ctx, value);
        if (text != ValueException && !threw(j->vm))
            appendString(ctx, j, (JSString *)JSValue_asCell(text));
        if (text != ValueException)
            Heap_unprotect(j->vm, text);
        return false;
    }
    return true;
}

/// Where the letters of the result go on.
typedef struct Output { char *at; bool is8Bit; } Output;
static inline void put(Output *out, StringView v)
{
    if (out->is8Bit)
        StringView_getCharacters8(v, (Latin1Character *)out->at);
    else
        StringView_getCharacters16(v, (uint16_t *)(void *)out->at);
    out->at += (size_t)v.length << !out->is8Bit;
}
static inline void putSeparator(Output *out, StringView separator)
{
    if (separator.length != 1) {
        if (separator.length)
            put(out, separator);
    } else if (out->is8Bit)
        *out->at++ = *(const char *)separator.data;
    else {
        *(uint16_t *)(void *)out->at = StringView_at(separator, 0);
        out->at += 2;
    }
}
/// The length of all, or -1 and the exception.
static int64_t joinedLength(JSGlobalObject *ctx, StringView separator, uint64_t count, uint64_t accumulated)
{
    if (!count)
        return 0;
    if (accumulated <= JSString_MaxLength && (count - 1 <= JSString_MaxLength || !separator.length)) {
        const uint64_t length = separator.length * (count - 1) + accumulated;
        if (length <= JSString_MaxLength)
            return (int64_t)length;
    }
    JSString_throwTooLong(ctx);
    return -1;
}
static StringImpl *newResult(JSGlobalObject *ctx, int64_t length, bool is8Bit, Output *out)
{
    void *letters;
    StringImpl *result = StringImpl_tryCreateUninitialized((uint32_t)length, is8Bit, &letters);
    if (!result)
        return JS_ThrowOutOfMemory(ctx), NULL;
    *out = (Output){ letters, is8Bit };
    return result;
}
JSString *JSStringJoiner_join(JSGlobalObject *ctx, JSStringJoiner *j)
{
    if (j->hasOverflowed)
        return JS_ThrowOutOfMemory(ctx), NULL;
    if (j->stringsCount == 1 && j->lastString)
        return j->lastString;
    const int64_t length = joinedLength(ctx, j->separator, j->stringsCount, j->accumulatedStringsLength);
    if (length <= 0)
        return length ? NULL : VM_texts(j->vm)->smallStrings.emptyString;
    if (j->stringsCount == 1)
        return jsStringOrThrow(ctx, StringImpl_ref(j->strings[0].owner));
    Output out;
    StringImpl *result = newResult(ctx, length, j->isAll8Bit, &out);
    if (!result)
        return NULL;
    for (size_t i = 0; i < j->size; i++) {
        const JSStringJoiner_Entry *entry = &j->strings[i];
        if (!entry->view.length && !j->separator.length)
            continue;
        char *first = NULL;
        for (uint32_t n = 0; n <= entry->additional; n++) {
            if (i || n)
                putSeparator(&out, j->separator);
            if (!entry->view.length)
                continue;
            if (!entry->isRope) {
                put(&out, entry->view);
                continue;
            }
            size_t bytes = (size_t)entry->view.length << !out.is8Bit;
            if (first) {
                memcpy(out.at, first, bytes);
            } else {
                first = out.at;
                if (!JSString_resolveToBuffer(ctx, entry->rope, out.at, out.is8Bit))
                    return StringImpl_deref(j->vm, result), NULL;
            }
            out.at += bytes;
        }
    }
    return jsStringOrThrow(ctx, result);
}

static uint32_t lengthOfInteger(int32_t v)
{
    uint32_t n = 1 + (v < 0);
    for (uint32_t rest = v < 0 ? -(uint32_t)v : (uint32_t)v; rest >= 10; rest /= 10)
        n++;
    return n;
}
static void putInteger(Output *out, int32_t v)
{
    Latin1Character digits[11];
    uint32_t at = sizeof digits, rest = v < 0 ? -(uint32_t)v : (uint32_t)v;
    do
        digits[--at] = (Latin1Character)('0' + rest % 10);
    while (rest /= 10);
    if (v < 0)
        digits[--at] = '-';
    put(out, (StringView){ digits + at, (uint32_t)(sizeof digits - at), true });
}
JSString *JSExactLengthJoiner_tryJoin(JSGlobalObject *ctx, StringView separator, const JSValue *data, uint32_t length)
{
    VM *vm = JS_GetRuntime(ctx);
    const SmallStrings *small = &VM_texts(vm)->smallStrings;
    bool isAll8Bit = separator.is8Bit;
    uint64_t accumulated = 0;
    if (length == 1 && asString(data[0]))
        return asString(data[0]);
    if (length == 1 && (data[0] == ValueTrue || data[0] == ValueFalse))
        return data[0] == ValueTrue ? small->trueString : small->falseString;
    for (uint32_t i = 0; i < length; i++) {
        const JSValue v = data[i];
        const JSString *string = v == ValueEmpty ? NULL : asString(v);
        if (JSValue_isInt32(v))
            accumulated += lengthOfInteger(JSValue_asInt32(v));
        else if (string) {
            accumulated += JSString_length(string);
            isAll8Bit &= JSString_is8Bit(string);
        } else if (v == ValueTrue || v == ValueFalse)
            accumulated += v == ValueTrue ? 4 : 5;
        else if (v != ValueUndefined && v != ValueNull)
            return NULL;
    }
    const int64_t whole = joinedLength(ctx, separator, length, accumulated);
    if (whole <= 0)
        return whole ? NULL : small->emptyString;
    Output out;
    StringImpl *result = newResult(ctx, whole, isAll8Bit, &out);
    if (!result)
        return NULL;
    for (uint32_t i = 0; i < length; i++) {
        const JSValue v = data[i];
        if (i)
            putSeparator(&out, separator);
        if (JSValue_isInt32(v))
            putInteger(&out, JSValue_asInt32(v));
        else if (v != ValueUndefined && v != ValueNull) {
            JSString *string = asString(v) ? asString(v) : v == ValueTrue ? small->trueString : small->falseString;
            uint32_t stringLength = JSString_length(string);
            if (!JSString_resolveToBuffer(ctx, string, out.at, out.is8Bit))
                return StringImpl_deref(vm, result), NULL;
            out.at += (size_t)stringLength << !out.is8Bit;
            ensureStillAlive(string);
        }
    }
    return jsStringOrThrow(ctx, result);
}
