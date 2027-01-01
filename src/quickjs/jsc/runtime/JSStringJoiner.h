/// Many texts with a separator between them become one. After runtime/JSStringJoiner.h and JSStringJoiner.cpp (two-clause BSD), in our own text.
#ifndef LOKMA_JS_STRING_JOINER_H
#define LOKMA_JS_STRING_JOINER_H
#include "JSString.h"

/// Letters with a count on whoever has them, or a rooted rope, and how often the same text follows once more.
typedef struct JSStringJoiner_Entry {
    StringView view;
    union { StringImpl *owner; JSString *rope; };
    uint16_t additional;
    bool isRope;
} JSStringJoiner_Entry;
/// Lies on the stack of whoever joins: the collector finds `lastString` there. `separator` is held by the caller.
typedef struct JSStringJoiner {
    VM *vm;
    StringView separator;
    JSStringJoiner_Entry *strings;
    size_t size, capacity;
    uint64_t accumulatedStringsLength, stringsCount;
    JSString *lastString;
    bool hasOverflowed, isAll8Bit;
    JSStringJoiner_Entry inlineStrings[16];
} JSStringJoiner;

void JSStringJoiner_begin(JSStringJoiner *j, VM *vm, StringView separator), JSStringJoiner_end(JSStringJoiner *j);
/// False: no memory, thrown.
bool JSStringJoiner_reserveCapacity(JSGlobalObject *ctx, JSStringJoiner *j, size_t count);
/// False: a script may have run, or it threw; ask for the exception.
bool JSStringJoiner_append(JSGlobalObject *ctx, JSStringJoiner *j, JSValue value);
void JSStringJoiner_appendInt32(JSStringJoiner *j, int32_t value), JSStringJoiner_appendDouble(JSStringJoiner *j, double value), JSStringJoiner_appendEmptyString(JSStringJoiner *j);
/// NULL: it threw.
JSString *JSStringJoiner_join(JSGlobalObject *ctx, JSStringJoiner *j);

/// Writes the letters of `s` directly into `buffer` in the requested width. False: no memory, thrown.
bool JSString_resolveToBuffer(JSGlobalObject *ctx, const JSString *s, void *buffer, bool is8Bit);
/// JSExactLengthJoiner: places of kind Int32 or Contiguous whose texts have a length that is known without making them. NULL without an exception: there is a hole or another value, nothing was done.
JSString *JSExactLengthJoiner_tryJoin(JSGlobalObject *ctx, StringView separator, const JSValue *data, uint32_t length);
#endif
