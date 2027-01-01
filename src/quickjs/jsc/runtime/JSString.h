/// Texts as cells. JSString.h and JSString.cpp are LGPL and were not opened: written from our own description, and layout.h. After JSStringInlines.h, SmallStrings.h, NumericStrings.h,
/// KeyAtomStringCache.h, ConcatKeyAtomStringCache.h and Symbol.h (BSD) for what stands in them.
///
/// JSRopeString: a rope has one to three pieces in fiber0, fiber1, fiber2; the first that is missing ends it. A slice (isSubstringInPointer beside isRopeInPointer) has no fiber0: fiber1 is its base,
/// which never is a rope, and fiber2 the number of the first letter. `length` stays right when the text becomes plain, so that a compiler thread may read either form.
///
/// Whoever holds a StringView over a cell's letters keeps the cell alive: ensureStillAlive(cell) behind the last use.
#ifndef LOKMA_JSSTRING_H
#define LOKMA_JSSTRING_H
#include "MarkedSpace.h"
#include "StringImpl.h"
#include "frame.h"

enum { KeyAtomStringCache_maxStringLengthForCache = 64, KeyAtomStringCache_capacity = 512, maxSingleCharacterString = 0xff, singleCharacterStringCount = 256 };
#define JSC_COMMON_STRINGS_EACH_NAME(macro) \
    macro(default, "default") macro(boolean, "boolean") macro(false, "false") macro(function, "function") macro(number, "number") macro(null, "null") macro(object, "object") \
    macro(undefined, "undefined") macro(string, "string") macro(symbol, "symbol") macro(bigint, "bigint") macro(true, "true") \
    macro(objectStringStart, "[object ") macro(objectNull, "[object Null]") macro(objectUndefined, "[object Undefined]") macro(objectObject, "[object Object]") \
    macro(objectArray, "[object Array]") macro(objectFunction, "[object Function]") macro(objectArguments, "[object Arguments]") macro(objectDate, "[object Date]") \
    macro(objectRegExp, "[object RegExp]") macro(objectError, "[object Error]") macro(objectBoolean, "[object Boolean]") macro(objectNumber, "[object Number]") \
    macro(objectString, "[object String]") macro(boundPrefix, "bound ") macro(notEqual, "not-equal") macro(timedOut, "timed-out") macro(ok, "ok") macro(sentinel, "$") \
    macro(fulfilled, "fulfilled") macro(rejected, "rejected")
typedef struct SmallStrings {
    JSString *emptyString;
#define X(name, text) JSString *name##String;
    JSC_COMMON_STRINGS_EACH_NAME(X)
#undef X
    JSString *singleCharacterStrings[singleCharacterStringCount];
    bool needsToBeVisited;
} SmallStrings;

/// What a runtime has for its texts. The heap comes first, then VMTexts_initialize(); after Heap_destroy() VMTexts_end().
typedef struct VMTexts {
    AtomStringTable names;
    HeapCellType stringType, symbolType;
    IsoSubspace stringSpace, ropeStringSpace, symbolSpace;
    /// The heads of new cells: those that the structures of JSString and Symbol give (JSCell_initialize).
    JSCell stringHead, symbolHead;
    /// Those structures, kept alive from here. NULL in tests.
    const Structure *stringStructure, *symbolStructure;
    SmallStrings smallStrings;
    NumericStrings numericStrings;
    JSString *keyAtomStringCache[KeyAtomStringCache_capacity];
    /// Heap::m_possiblyAccessedStringsFromConcurrentThreads: letters that a cell has exchanged for a name. A compiler thread may still read them; they go at the end of the next collection.
    StringImpl **retained;
    uint32_t retainedCount, retainedCapacity;
    /// symbolImplToSymbolMap: a symbol has one cell as long as somebody has it. By number of the name.
    Symbol **symbolCells;
    uint32_t symbolCellCapacity;
    WeakGCHashTable symbolTable;
} VMTexts;
VMTexts *VM_texts(VM *vm);
/// The two structures are those of the class table; NULL gives heads without one, for tests.
bool VMTexts_initialize(VM *vm, VMTexts *texts, const Structure *stringStructure, const Structure *symbolStructure);
void VMTexts_end(VM *vm, VMTexts *texts);

static inline uintptr_t JSString_fiberConcurrently(const JSString *s) { return __atomic_load_n(&s->fiber, __ATOMIC_ACQUIRE); }
static inline bool JSString_isRope(const JSString *s) { return s->fiber & isRopeInPointer; }
static inline bool JSString_isSubstring(const JSString *s) { return s->fiber & isSubstringInPointer; }
static inline bool JSString_isNonSubstringRope(const JSString *s) { return (s->fiber & (isRopeInPointer | isSubstringInPointer)) == isRopeInPointer; }
/// Of a plain text only.
static inline StringImpl *JSString_valueInternal(const JSString *s) { return (StringImpl *)s->fiber; }
/// tryGetValueImpl: NULL for a rope. Any thread.
static inline StringImpl *JSString_tryGetValueImpl(const JSString *s)
{
    uintptr_t fiber = JSString_fiberConcurrently(s);
    return fiber & isRopeInPointer ? NULL : (StringImpl *)fiber;
}
static inline uint32_t JSString_length(const JSString *s)
{
    uintptr_t fiber = JSString_fiberConcurrently(s);
    return fiber & isRopeInPointer ? ((const JSRopeString *)s)->length : ((const StringImpl *)fiber)->length;
}
static inline bool JSString_is8Bit(const JSString *s)
{
    uintptr_t fiber = JSString_fiberConcurrently(s);
    return fiber & isRopeInPointer ? fiber & is8BitInPointer : StringImpl_is8Bit((const StringImpl *)fiber);
}
static inline bool JSString_isDefinitelyAtom(const JSString *s) { return __atomic_load_n(&s->cell.flags, __ATOMIC_ACQUIRE) & TypeInfoPerCellBit; }
enum { ropeFlagsMask = isRopeInPointer | isSubstringInPointer | is8BitInPointer };
static inline JSString *JSRopeString_fiber0(const JSRopeString *r) { return (JSString *)(r->string.fiber & ~(uintptr_t)ropeFlagsMask); }
static inline uintptr_t JSRopeString_fiber1Bits(const JSRopeString *r) { return r->fiber1Lower | (uintptr_t)r->fiber1Upper << 32; }
static inline uintptr_t JSRopeString_fiber2Bits(const JSRopeString *r) { return r->fiber2Lower | (uintptr_t)r->fiber2Upper << 16; }
static inline JSString *JSRopeString_fiber1(const JSRopeString *r) { return (JSString *)JSRopeString_fiber1Bits(r); }
static inline JSString *JSRopeString_fiber2(const JSRopeString *r) { return (JSString *)JSRopeString_fiber2Bits(r); }
static inline JSString *JSRopeString_substringBase(const JSRopeString *r) { return JSRopeString_fiber1(r); }
static inline uint32_t JSRopeString_substringOffset(const JSRopeString *r) { return (uint32_t)JSRopeString_fiber2Bits(r); }

/// Births that take over one count of `impl` and cannot fail; NULL as `impl` gives NULL, for whoever hands on what may have failed. jsString() knows the texts that exist once.
JSString *JSString_create(VM *vm, StringImpl *impl), *jsStringFromImpl(VM *vm, StringImpl *impl);
/// The same, and without memory the exception is thrown.
JSString *jsStringOrThrow(JSGlobalObject *ctx, StringImpl *impl);
JSString *jsSingleCharacterString(VM *vm, uint16_t c);
/// Texts put together without a copy. NULL: too long, or no memory, and an exception.
JSString *jsString2(JSGlobalObject *ctx, JSString *s1, JSString *s2), *jsString3(JSGlobalObject *ctx, JSString *s1, JSString *s2, JSString *s3);
/// The allocator of the space for ropes, for compiled code that makes one by itself (MakeRope). Any thread: the space is there as long as the runtime.
LocalAllocator *JSRopeString_allocator(VM *vm);
/// SmallStrings.emptyString. Lives as long as the runtime.
JSString *jsEmptyString(VM *vm);
/// SmallStrings.undefinedString and nullString, for ToString in compiled code. They live as long as the runtime.
JSString *jsUndefinedString(VM *vm), *jsNullString(VM *vm);
/// JSRopeString::RopeBuilder for any number of pieces.
JSString *jsStringFromPieces(JSGlobalObject *ctx, JSString *const *pieces, uint32_t count);
JSString *jsSubstring(JSGlobalObject *ctx, JSString *s, uint32_t offset, uint32_t length), *jsSubstringOfResolved(VM *vm, JSString *s, uint32_t offset, uint32_t length);
JSString *repeatCharacter(JSGlobalObject *ctx, uint16_t c, uint32_t count);

/// The letters as they are; a slice is not resolved for it. false after an exception.
bool JSString_view(JSGlobalObject *ctx, JSString *s, StringView *view);
/// The plain letters, held by the cell. NULL after an exception.
StringImpl *JSString_value(JSGlobalObject *ctx, JSString *s);
/// Both without an exception: NULL is lack of memory. The second makes the letters of `s` a name; no count for the caller.
StringImpl *JSString_tryResolve(VM *vm, JSString *s), *JSString_tryResolveToAtom(VM *vm, JSString *s);
/// A name with a count for the caller, 0 after an exception. The text itself has the letters of the name from then on.
JSAtom JSString_toIdentifier(JSGlobalObject *ctx, JSString *s);
/// The name if there is one already, without a count. false after an exception.
bool JSString_toExistingAtom(JSGlobalObject *ctx, JSString *s, StringImpl **atom);
/// A text whose letters are a name: one, or two or three put together.
JSString *jsAtomString(JSGlobalObject *ctx, JSString *s), *jsAtomString2(JSGlobalObject *ctx, JSString *s1, JSString *s2), *jsAtomString3(JSGlobalObject *ctx, JSString *s1, JSString *s2, JSString *s3);
/// The text of a name of any kind: a symbol gives its description, a copy; undefined's place is NULL without an exception.
JSString *JSAtom_toJSString(JSGlobalObject *ctx, JSAtom name);
/// Both: false after an exception, too; ask for it.
JSValue JSString_getIndex(JSGlobalObject *ctx, JSString *s, uint32_t index);
/// Of two cells of any kind: are they texts with the same letters?
bool JSCell_sameText(const JSCell *a, const JSCell *b);
bool JSString_equal(JSGlobalObject *ctx, JSString *a, JSString *b);
int JSString_compare(JSGlobalObject *ctx, JSString *a, JSString *b);
/// Questions to a rope without resolving it. -1: it is too deep, resolve it. tryFind... leave in `start` from where on it has to be asked.
int32_t JSString_tryGetCharAt(const JSString *s, uint32_t index);
enum { JSString_tooComplex = -2, JSString_notFound = -1 };
int64_t JSString_tryFindOneChar(const JSString *s, uint16_t c, uint32_t *start), JSString_tryFindLastOneChar(const JSString *s, uint16_t c, uint32_t *start);
/// NULL: not found, too deep or an exception.
JSString *JSString_tryReplaceOneChar(JSGlobalObject *ctx, JSString *s, uint16_t search, JSString *replacement);

void JSString_visitChildren(JSCell *cell, SlotVisitor *v), JSString_destroy(VM *vm, JSCell *cell);
size_t JSString_estimatedSize(JSCell *cell);

/// Symbol.c. The one cell of a symbol; the count of `impl` stays with the caller.
Symbol *Symbol_createFromImpl(VM *vm, StringImpl *impl);
Symbol *Symbol_create(JSGlobalObject *ctx, JSString *descriptionOrNull), *Symbol_for(JSGlobalObject *ctx, JSString *key);
/// A text of its own, NULL without a description or, with an exception, without memory.
JSString *Symbol_description(JSGlobalObject *ctx, Symbol *symbol), *Symbol_keyFor(JSGlobalObject *ctx, Symbol *symbol), *Symbol_descriptiveString(JSGlobalObject *ctx, Symbol *symbol);
void Symbol_visitChildren(JSCell *cell, SlotVisitor *v), Symbol_destroy(VM *vm, JSCell *cell);
bool SymbolCells_initialize(VM *vm, VMTexts *texts);

/// SmallStrings.c and NumericStrings.c.
void SmallStrings_initializeCommonStrings(VM *vm, SmallStrings *s), SmallStrings_visitStrongReferences(SmallStrings *s, SlotVisitor *v);
JSString *SmallStrings_typeString(const SmallStrings *s, const char *typeOf);
/// Not counted; NULL without memory.
StringImpl *NumericStrings_addInt(VM *vm, NumericStrings *n, int32_t i), *NumericStrings_addUnsigned(VM *vm, NumericStrings *n, uint32_t i), *NumericStrings_addDouble(VM *vm, NumericStrings *n, double d);
JSString *NumericStrings_addJSStringInt(VM *vm, NumericStrings *n, int32_t i), *NumericStrings_addJSStringDouble(VM *vm, NumericStrings *n, double d);
void NumericStrings_visitAggregate(const NumericStrings *n, SlotVisitor *v);
void NumericStrings_initializeSmallIntCache(VM *vm, NumericStrings *n), NumericStrings_clearOnGarbageCollection(NumericStrings *n), NumericStrings_end(VM *vm, NumericStrings *n);
/// ConcatKeyAtomStringCache.c. `make` puts the three together; what it gives is kept for the letters of the one that varies.
ConcatKeyAtomStringCache *ConcatKeyAtomStringCache_new(CodeBlock *owner, uint8_t mode);
JSString *ConcatKeyAtomStringCache_getOrInsert(JSGlobalObject *ctx, ConcatKeyAtomStringCache *c, JSString *s0, JSString *s1, JSString *s2);
void ConcatKeyAtomStringCache_visitAggregate(ConcatKeyAtomStringCache *c, SlotVisitor *v), ConcatKeyAtomStringCache_destroy(ConcatKeyAtomStringCache *c);

/// Of the runtime and of quickjs.h.
extern VM *JS_GetRuntime(JSGlobalObject *ctx);
extern JSValue JS_ThrowOutOfMemory(JSGlobalObject *ctx);
/// The same words, but no memory is missing: the text would be longer than JSString_MaxLength.
extern JSValue JSString_throwTooLong(JSGlobalObject *ctx);
#endif
