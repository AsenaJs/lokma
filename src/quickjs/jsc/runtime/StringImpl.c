/// The letters of texts: written from our own description, and layout.h.
#include "StringImpl.h"
#include "cutils.h"
#include "dtoa.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#if defined(__linux__)
#include <sys/random.h>
#endif

typedef struct ExternalOwner { ExternalStringFree *release; void *context; } ExternalOwner;

static uint64_t hashKey[WYHASH_KEY_WORDS];
static pthread_once_t hashKeyOnce = PTHREAD_ONCE_INIT;
static void makeHashKey(void)
{
#if defined(__linux__)
    if (getrandom(hashKey, sizeof hashKey, GRND_NONBLOCK) != sizeof hashKey)
#endif
        for (int i = 0; i < WYHASH_KEY_WORDS; i++)
            hashKey[i] = (uint64_t)(uintptr_t)&hashKey[i] * UINT64_C(0x9e3779b97f4a7c15) ^ js__hrtime_ns();
    for (int i = 0; i < WYHASH_KEY_WORDS; i++)
        hashKey[i] |= 1;
}

void StringView_getCharacters8(StringView v, Latin1Character *to)
{
    if (!v.length)
        return;
    if (v.is8Bit) {
        memcpy(to, v.data, v.length);
        return;
    }
    const uint16_t *from = v.data;
    for (uint32_t i = 0; i < v.length; i++)
        to[i] = (Latin1Character)from[i];
}

void StringView_getCharacters16(StringView v, uint16_t *to)
{
    if (!v.length)
        return;
    if (!v.is8Bit) {
        memcpy(to, v.data, (size_t)v.length * 2);
        return;
    }
    const Latin1Character *from = v.data;
    for (uint32_t i = 0; i < v.length; i++)
        to[i] = from[i];
}

bool StringView_equal(StringView a, StringView b)
{
    if (a.length != b.length)
        return false;
    if (!a.length)
        return true;
    if (a.is8Bit == b.is8Bit)
        return !memcmp(a.data, b.data, (size_t)a.length << !a.is8Bit);
    const Latin1Character *narrow = a.is8Bit ? a.data : b.data;
    const uint16_t *wide = a.is8Bit ? b.data : a.data;
    for (uint32_t i = 0; i < a.length; i++)
        if (narrow[i] != wide[i])
            return false;
    return true;
}

int StringView_compare(StringView a, StringView b)
{
    uint32_t shorter = a.length < b.length ? a.length : b.length;
    if (a.is8Bit && b.is8Bit) {
        int c = shorter ? memcmp(a.data, b.data, shorter) : 0;
        if (c)
            return c;
    } else {
        for (uint32_t i = 0; i < shorter; i++) {
            int c = (int)StringView_at(a, i) - (int)StringView_at(b, i);
            if (c)
                return c;
        }
    }
    return a.length == b.length ? 0 : a.length < b.length ? -1 : 1;
}

size_t StringView_find(StringView v, uint16_t c, uint32_t start)
{
    if (start >= v.length)
        return WTF_notFound;
    if (v.is8Bit) {
        const char *letters = v.data, *at = c > 0xff ? NULL : memchr(letters + start, c, v.length - start);
        return at ? (size_t)(at - letters) : WTF_notFound;
    }
    const uint16_t *letters = v.data;
    for (uint32_t i = start; i < v.length; i++)
        if (letters[i] == c)
            return i;
    return WTF_notFound;
}

size_t StringView_reverseFind(StringView v, uint16_t c, uint32_t start)
{
    if (!v.length)
        return WTF_notFound;
    for (size_t i = (start < v.length ? start : v.length - 1) + (size_t)1; i-- > 0;)
        if (StringView_at(v, (uint32_t)i) == c)
            return i;
    return WTF_notFound;
}

const uint64_t *StringView_hashKey(void)
{
    pthread_once(&hashKeyOnce, makeHashKey);
    return hashKey;
}

uint32_t StringView_hash(StringView v)
{
    pthread_once(&hashKeyOnce, makeHashKey);
    uint32_t h;
    if (v.is8Bit) {
        h = wyhash(hashKey, 0, v.length ? v.data : "", v.length);
    } else {
        const uint16_t *letters = v.data;
        bool isWide = false;
        for (uint32_t i = 0; i < v.length; i++) {
            if (letters[i] > 0xff) {
                isWide = true;
                break;
            }
        }
        if (isWide) {
            h = wyhash(hashKey, 1, v.data, (size_t)v.length * 2);
        } else {
            WyHash s;
            uint8_t piece[64];
            wyhash_init(&s, hashKey, 0, v.length);
            for (uint32_t i = 0; i < v.length;) {
                uint32_t n = v.length - i < sizeof piece ? v.length - i : (uint32_t)sizeof piece;
                for (uint32_t j = 0; j < n; j++)
                    piece[j] = (uint8_t)letters[i + j];
                wyhash_update(&s, piece, n);
                i += n;
            }
            h = wyhash_fini(&s);
        }
    }
    h &= StringImpl_hashMask;
    return h ? h : 1;
}

uint32_t StringImpl_hash(StringImpl *s)
{
    uint32_t h = __atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) >> StringImpl_flagCount;
    if (h)
        return h;
    h = StringView_hash(StringImpl_view(s));
    __atomic_fetch_or(&s->hashAndFlags, h << StringImpl_flagCount, __ATOMIC_RELAXED);
    return h;
}

static StringImpl *newImpl(size_t room, const void *data, uint32_t length, bool is8Bit, uint32_t ownership, void *owner)
{
    if (length > JSString_MaxLength)
        return NULL;
    StringImpl *s = malloc(sizeof(StringImpl) + room);
    if (s)
        *s = (StringImpl){ StringImpl_refCountIncrement, length, room ? s + 1 : data, ownership | (is8Bit ? StringImpl_flagIs8Bit : 0), 0, owner };
    return s;
}

StringImpl *StringImpl_tryCreateUninitialized(uint32_t length, bool is8Bit, void **letters)
{
    size_t bytes = (size_t)length << !is8Bit;
    StringImpl *s = newImpl(bytes ? bytes : 1, NULL, length, is8Bit, StringImpl_BufferInternal, NULL);
    if (s)
        *letters = s + 1;
    return s;
}

enum { StringImpl_flagIsTerminated = 1 << 6 };

StringImpl *StringImpl_tryCreateTerminated(uint32_t length, bool is8Bit, void **letters)
{
    StringImpl *s = newImpl(((size_t)length + 1) << !is8Bit, NULL, length, is8Bit, StringImpl_BufferInternal, NULL);
    if (!s)
        return NULL;
    s->hashAndFlags |= StringImpl_flagIsTerminated;
    *letters = s + 1;
    memset((char *)*letters + ((size_t)length << !is8Bit), 0, is8Bit ? 1 : 2);
    return s;
}

StringImpl *StringImpl_shrink(StringImpl *s, uint32_t length)
{
    bool is8Bit = StringImpl_is8Bit(s);
    s->length = length;
    StringImpl *smaller = realloc(s, sizeof(StringImpl) + (((size_t)length + 1) << !is8Bit));
    if (smaller)
        s = smaller;
    s->data = s + 1;
    memset((char *)(s + 1) + ((size_t)length << !is8Bit), 0, is8Bit ? 1 : 2);
    return s;
}

void *StringLetters_reallocate(void *letters, uint32_t length, bool is8Bit)
{
    size_t bytes = (size_t)length << !is8Bit;
    return realloc(letters, bytes ? bytes : 1);
}
void StringLetters_free(void *letters) { free(letters); }

StringImpl *StringImpl_create8(const Latin1Character *letters, uint32_t length)
{
    void *to;
    StringImpl *s = StringImpl_tryCreateUninitialized(length, true, &to);
    if (s && length)
        memcpy(to, letters, length);
    return s;
}

StringImpl *StringImpl_create16(const uint16_t *letters, uint32_t length)
{
    void *to;
    StringImpl *s = StringImpl_tryCreateUninitialized(length, false, &to);
    if (s && length)
        memcpy(to, letters, (size_t)length * 2);
    return s;
}

StringImpl *StringImpl_create8BitIfPossible(const uint16_t *letters, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++)
        if (letters[i] > 0xff)
            return StringImpl_create16(letters, length);
    void *to;
    StringImpl *s = StringImpl_tryCreateUninitialized(length, true, &to);
    if (s)
        for (uint32_t i = 0; i < length; i++)
            ((Latin1Character *)to)[i] = (Latin1Character)letters[i];
    return s;
}

StringImpl *StringImpl_adopt(void *letters, uint32_t length, bool is8Bit)
{
    StringImpl *s = newImpl(0, letters, length, is8Bit, StringImpl_BufferOwned, NULL);
    if (!s)
        free(letters);
    return s;
}

StringImpl *StringImpl_createExternal(const void *letters, uint32_t length, bool is8Bit, ExternalStringFree *release, void *context)
{
    ExternalOwner *owner = malloc(sizeof *owner);
    if (!owner)
        return NULL;
    *owner = (ExternalOwner){ release, context };
    StringImpl *s = newImpl(0, letters, length, is8Bit, StringImpl_BufferExternal, owner);
    if (!s)
        free(owner);
    return s;
}

StringImpl *StringImpl_createSubstringSharingImpl(StringImpl *s, uint32_t offset, uint32_t length)
{
    if (!offset && length == s->length && !StringImpl_isSymbol(s))
        return StringImpl_ref(s);
    StringView v = StringView_substring(StringImpl_view(s), offset, length);
    if (((size_t)length << !v.is8Bit) <= StringImpl_mostBytesCopiedOfSubstring)
        return v.is8Bit ? StringImpl_create8(v.data, length) : StringImpl_create16(v.data, length);
    StringImpl *owner = (__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_bufferOwnershipMask) == StringImpl_BufferSubstring ? s->owner : s;
    StringImpl *piece = newImpl(0, v.data, length, v.is8Bit, StringImpl_BufferSubstring, owner);
    if (piece)
        StringImpl_ref(owner);
    return piece;
}

void StringImpl_destroy(VM *vm, StringImpl *s)
{
    uint32_t flags = __atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED);
    if (flags & (StringImpl_flagIsAtom | StringImpl_flagIsSymbol))
        AtomStringTable_remove(VM_atomStringTable(vm), s);
    switch (flags & StringImpl_bufferOwnershipMask) {
    case StringImpl_BufferInternal:
        break;
    case StringImpl_BufferOwned:
        free((void *)s->data);
        break;
    case StringImpl_BufferSubstring:
        if (s->owner)
            StringImpl_deref(vm, s->owner);
        break;
    case StringImpl_BufferExternal: {
        ExternalOwner *owner = s->owner;
        if (owner->release)
            owner->release(owner->context, s->data, s->length);
        free(owner);
        break;
    }
    }
    free(s);
}

size_t StringImpl_cost(StringImpl *s)
{
    while ((__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_bufferOwnershipMask) == StringImpl_BufferSubstring && s->owner)
        s = s->owner;
    if (StringImpl_isStatic(s) || (__atomic_fetch_or(&s->hashAndFlags, StringImpl_flagDidReportCost, __ATOMIC_RELAXED) & StringImpl_flagDidReportCost))
        return 0;
    return (size_t)s->length << !StringImpl_is8Bit(s);
}

size_t StringImpl_costDuringGC(const StringImpl *s)
{
    if (StringImpl_isStatic(s))
        return 0;
    if ((__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_bufferOwnershipMask) == StringImpl_BufferSubstring)
        return s->owner ? StringImpl_costDuringGC(s->owner) : 0;
    size_t bytes = (size_t)s->length << !StringImpl_is8Bit(s), holders = s->refCount / StringImpl_refCountIncrement;
    return (bytes + holders - 1) / holders;
}

bool StringView_isCanonicalNumericIndexString(StringView v)
{
    double number;
    return StringView_toCanonicalNumber(v, &number);
}

bool StringView_toCanonicalNumber(StringView v, double *number)
{
    char text[64], again[JS_DTOA_MAX_DIGITS + 64];
    uint16_t first = v.length ? StringView_at(v, 0) : 0;
    if (!v.length || v.length >= sizeof text || !((first >= '0' && first <= '9') || first == '-' || first == 'I' || first == 'N'))
        return false;
    for (uint32_t i = 0; i < v.length; i++) {
        uint16_t c = StringView_at(v, i);
        if (c < ' ' || c > '~')
            return false;
        text[i] = (char)c;
    }
    text[v.length] = 0;
    *number = !strcmp(text, "-0") ? -0.0 : !strcmp(text, "Infinity") ? INFINITY : !strcmp(text, "-Infinity") ? -INFINITY : NAN;
    if (!isnan(*number) || !strcmp(text, "NaN"))
        return true;
    if (first == 'I' || first == 'N')
        return false;
    JSATODTempMem parse;
    JSDTOATempMem print;
    const char *end;
    double d = *number = js_atod(text, &end, 10, 0, &parse);
    if (end != text + v.length || !isfinite(d))
        return false;
    js_dtoa(again, d, 10, 0, JS_DTOA_FORMAT_FREE, &print);
    return !strcmp(text, again);
}
