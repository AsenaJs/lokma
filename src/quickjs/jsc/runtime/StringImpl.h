/// The letters of texts and the names. Written from our own description, and layout.h; the files of WTF that do this (StringImpl, AtomStringImpl, AtomStringTable) are LGPL and were not opened.
/// Symbols after WTF's SymbolImpl.h and SymbolRegistry.h (BSD).
///
/// Counts are the thread of the runtime's alone. The names that are built in are static and one for all runtimes of the process: nobody counts them.
///
/// A name that is an index ("7", up to 2^31 - 1) is an atom like any other, unique among all letters, but it has no place in the table of numbers: its JSAtom is the index with
/// JSAtom_tagInt, as in quickjs-ng. So two texts that are atoms are equal exactly if their letters have the same address, and JavaScriptCore's parseIndex(uid) is JSAtom_isInt().
#ifndef LOKMA_STRINGIMPL_H
#define LOKMA_STRINGIMPL_H
#include "layout.h"

typedef uint8_t Latin1Character;
enum {
    /// Of a symbol only: Symbol.for() made it; it is the private name of a class.
    StringImpl_flagIsRegistered = 1 << 6, StringImpl_flagIsPrivate = 1 << 7,
    StringImpl_hashMask = 0xffffff,
    /// Pieces of so few bytes are copied and do not hold on to the letters they come from.
    StringImpl_mostBytesCopiedOfSubstring = 8,
};
/// quickjs-ng's 2^30 - 1, not JavaScriptCore's 2^31 - 1: the shared half counts letters in an int and doubles it for 16 bits. The sum of two lengths never overflows an int32, so whoever joins compares.
#define JSString_MaxLength ((UINT32_C(1) << 30) - 1)
#define JSAtom_tagInt (UINT32_C(1) << 31)
static inline bool JSAtom_isInt(JSAtom name) { return name & JSAtom_tagInt; }

/// StringView: letters that somebody else holds.
typedef struct StringView { const void *data; uint32_t length; bool is8Bit; } StringView;
/// A compiler thread asks these three while the program writes the hash into the same word.
static inline bool StringImpl_is8Bit(const StringImpl *s) { return __atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIs8Bit; }
static inline bool StringImpl_isAtom(const StringImpl *s) { return __atomic_load_n(&s->hashAndFlags, __ATOMIC_ACQUIRE) & StringImpl_flagIsAtom; }
static inline bool StringImpl_isSymbol(const StringImpl *s) { return __atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsSymbol; }
static inline bool StringImpl_isStatic(const StringImpl *s) { return s->refCount & StringImpl_refCountFlagIsStatic; }
static inline StringView StringImpl_view(const StringImpl *s) { return (StringView){ s->data, s->length, StringImpl_is8Bit(s) }; }
static inline uint16_t StringView_at(StringView v, uint32_t i) { return v.is8Bit ? ((const Latin1Character *)v.data)[i] : ((const uint16_t *)v.data)[i]; }
static inline StringView StringView_substring(StringView v, uint32_t offset, uint32_t length)
{
    return (StringView){ (const char *)v.data + ((size_t)offset << !v.is8Bit), length, v.is8Bit };
}
void StringView_getCharacters8(StringView v, Latin1Character *to), StringView_getCharacters16(StringView v, uint16_t *to);
bool StringView_equal(StringView a, StringView b);
/// By code units: below 0, 0, above 0.
int StringView_compare(StringView a, StringView b);
/// The first place from `start` on, the last one up to `start`; WTF_notFound.
#define WTF_notFound SIZE_MAX
size_t StringView_find(StringView v, uint16_t c, uint32_t start), StringView_reverseFind(StringView v, uint16_t c, uint32_t start);
/// 24 bits, never 0, keyed with a number of this process. The same letters have the same hash in both widths.
uint32_t StringView_hash(StringView v);
uint32_t StringImpl_hash(StringImpl *s);
static inline bool StringImpl_equal(const StringImpl *a, const StringImpl *b)
{
    return a == b || (!(StringImpl_isAtom(a) && StringImpl_isAtom(b)) && StringView_equal(StringImpl_view(a), StringImpl_view(b)));
}

/// All that make one give it with one count, or NULL without memory. The letters of an uninitialized one are to be written before anybody else sees it.
StringImpl *StringImpl_tryCreateUninitialized(uint32_t length, bool is8Bit, void **letters);
/// With a zero behind the letters that `length` does not count: for whoever hands them out as a text of C.
StringImpl *StringImpl_tryCreateTerminated(uint32_t length, bool is8Bit, void **letters);
/// Letters that lie in the block of their StringImpl, back to it.
static inline StringImpl *StringImpl_ofInternalLetters(const void *letters) { return (StringImpl *)(uintptr_t)letters - 1; }
static inline bool StringImpl_hasInternalLetters(const StringImpl *s) { return s->data == s + 1; }
/// Fewer letters, for one with internal letters that nobody but the caller has seen. The address may change; it cannot fail.
StringImpl *StringImpl_shrink(StringImpl *s, uint32_t length);
/// StringBuilder's block of letters, as StringImpl_adopt() wants it. NULL without memory, then the old one stays.
void *StringLetters_reallocate(void *letters, uint32_t length, bool is8Bit);
void StringLetters_free(void *letters);
StringImpl *StringImpl_create8(const Latin1Character *letters, uint32_t length), *StringImpl_create16(const uint16_t *letters, uint32_t length);
/// Of 8 bits if every letter fits.
StringImpl *StringImpl_create8BitIfPossible(const uint16_t *letters, uint32_t length);
/// Takes over letters of malloc(). They go back with free(), also when this fails.
StringImpl *StringImpl_adopt(void *letters, uint32_t length, bool is8Bit);
/// Letters of the host: `release` is called once, when nobody has them any more; not when this fails.
typedef void ExternalStringFree(void *context, const void *letters, uint32_t length);
StringImpl *StringImpl_createExternal(const void *letters, uint32_t length, bool is8Bit, ExternalStringFree *release, void *context);
StringImpl *StringImpl_createSubstringSharingImpl(StringImpl *s, uint32_t offset, uint32_t length);
static inline StringImpl *StringImpl_ref(StringImpl *s)
{
    if (!StringImpl_isStatic(s))
        s->refCount += StringImpl_refCountIncrement;
    return s;
}
void StringImpl_destroy(VM *vm, StringImpl *s);
static inline void StringImpl_deref(VM *vm, StringImpl *s)
{
    if (StringImpl_isStatic(s))
        return;
    if (s->refCount == StringImpl_refCountIncrement)
        StringImpl_destroy(vm, s);
    else
        s->refCount -= StringImpl_refCountIncrement;
}
/// Bytes outside of the heap: once for all who share the letters, and a share for each of them while marking.
size_t StringImpl_cost(StringImpl *s), StringImpl_costDuringGC(const StringImpl *s);

/// AtomStringTable, and beside it the numbers of the names. `atoms[i]`: the letters of name i, or an odd word, the next free number * 2 + 1.
typedef struct AtomStringTable {
    StringImpl **table;
    uint32_t tableMask, count;
    StringImpl **atoms;
    uint32_t atomCapacity, firstFree, atomCount;
    /// SymbolRegistry: symbols of Symbol.for() by their letters, not counted.
    StringImpl **registry;
    uint32_t registryMask, registryCount;
    CommonIdentifiers propertyNames;
    StringImpl *emptyString;
} AtomStringTable;
bool AtomStringTable_initialize(AtomStringTable *t);
/// After the heap has ended: whoever kept a name has let go of it.
void AtomStringTable_end(AtomStringTable *t);
/// At the end of a collection, when no compiler thread is reading: gives back what the numbers of the names lay in before they grew.
void AtomStringTable_freeAtomsOfBefore(AtomStringTable *t);
/// The letters of the name with this text, with one count for the caller. NULL without memory.
StringImpl *AtomStringImpl_add(AtomStringTable *t, StringView letters);
/// The same; `s` itself becomes the name if there is none yet. Takes over the count of `s`.
StringImpl *AtomStringImpl_addImpl(VM *vm, AtomStringTable *t, StringImpl *s);
/// Without a count. NULL if there is no such name.
StringImpl *AtomStringImpl_lookUp(const AtomStringTable *t, StringView letters);
void AtomStringTable_remove(AtomStringTable *t, StringImpl *s);
/// `description` may be NULL: Symbol(). Its count stays with the caller; the symbol has one of its own.
StringImpl *SymbolImpl_create(VM *vm, AtomStringTable *t, StringImpl *description, bool isPrivate);
StringImpl *SymbolRegistry_symbolForKey(VM *vm, AtomStringTable *t, StringImpl *key);
/// The letters of a name, without a count; NULL for an index, which may have none.
StringImpl *JSAtom_impl(VM *vm, JSAtom name);
/// The letters of a name of any kind with a count: of an index they are made, of a symbol they are the description (NULL without one).
StringImpl *JSAtom_string(VM *vm, JSAtom name);
/// A number of the caller's own.
JSAtom StringImpl_toAtom(VM *vm, StringImpl *s);
/// The same for letters that somebody else holds. 0 without memory.
JSAtom StringView_toAtom(VM *vm, StringView v);
AtomStringTable *VM_atomStringTable(VM *vm);
/// CanonicalNumericIndexString: a text that a number gives and that gives the number. Such a name ends at a typed array.
bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name);
bool StringView_isCanonicalNumericIndexString(StringView v), StringView_toCanonicalNumber(StringView v, double *number);
#endif
