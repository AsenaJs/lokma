/// Texts as cells, ropes, slices and the names made out of them. JSString.h and JSString.cpp are LGPL and were not opened: written from our own description. Resolving, names out of ropes, slices
/// and the search in ropes follow JSStringInlines.h and KeyAtomStringCacheInlines.h (BSD).
#include "JSStringJoiner.h"
#include <stdlib.h>

#define MUST_TAIL_CALL __attribute__((musttail))
enum { workQueueInline = 32 };

static JSString *throwOutOfMemoryError(JSGlobalObject *ctx)
{
    JS_ThrowOutOfMemory(ctx);
    return NULL;
}

static JSString *throwTooLong(JSGlobalObject *ctx)
{
    JSString_throwTooLong(ctx);
    return NULL;
}

static JSString *newCell(VM *vm, IsoSubspace *space, size_t size)
{
    JSString *s = LocalAllocator_allocate(vm, &space->localAllocator, size, AllocationFailureMode_Assert);
    s->cell = VM_texts(vm)->stringHead;
    return s;
}

static void markAsAtom(JSString *s) { __atomic_fetch_or(&s->cell.flags, TypeInfoPerCellBit, __ATOMIC_RELEASE); }

static void setValue(JSString *s, StringImpl *impl)
{
    storeStoreFence();
    __atomic_store_n(&s->fiber, (uintptr_t)impl, __ATOMIC_RELEASE);
    if (StringImpl_isAtom(impl))
        markAsAtom(s);
}

static JSString *createWithoutCost(VM *vm, StringImpl *impl)
{
    JSString *s = newCell(vm, &VM_texts(vm)->stringSpace, sizeof(JSString));
    setValue(s, impl);
    HeapCell_notifyNeedsDestruction(s);
    return JSCell_finishCreation(vm, s);
}

JSString *JSString_create(VM *vm, StringImpl *impl)
{
    if (!impl)
        return NULL;
    size_t cost = StringImpl_cost(impl);
    JSString *s = createWithoutCost(vm, impl);
    if (cost)
        Heap_reportExtraMemoryAllocated(vm, &s->cell, cost);
    return s;
}

JSString *jsSingleCharacterString(VM *vm, uint16_t c)
{
    if (c <= maxSingleCharacterString)
        return VM_texts(vm)->smallStrings.singleCharacterStrings[c];
    StringImpl *impl = StringImpl_create16(&c, 1);
    return impl ? JSString_create(vm, impl) : NULL;
}

JSString *jsStringFromImpl(VM *vm, StringImpl *impl)
{
    if (!impl)
        return NULL;
    VMTexts *t = VM_texts(vm);
    JSString *known = NULL;
    if (!impl->length)
        known = t->smallStrings.emptyString;
    else if (impl->length == 1 && StringView_at(StringImpl_view(impl), 0) <= maxSingleCharacterString)
        known = t->smallStrings.singleCharacterStrings[StringView_at(StringImpl_view(impl), 0)];
    else if (StringImpl_isAtom(impl)) {
        JSString **slot = &t->keyAtomStringCache[StringImpl_hash(impl) % KeyAtomStringCache_capacity];
        if (*slot && JSString_valueInternal(*slot) == impl) {
            known = *slot;
        } else {
            JSString *s = JSString_create(vm, impl);
            *slot = s;
            return s;
        }
    }
    if (!known)
        return JSString_create(vm, impl);
    StringImpl_deref(vm, impl);
    return known;
}

JSString *jsStringOrThrow(JSGlobalObject *ctx, StringImpl *impl)
{
    return impl ? jsStringFromImpl(JS_GetRuntime(ctx), impl) : throwOutOfMemoryError(ctx);
}

static void setFibers12(JSRopeString *r, uintptr_t fiber1, uintptr_t fiber2)
{
    r->fiber1Lower = (uint32_t)fiber1;
    r->fiber1Upper = (uint16_t)(fiber1 >> 32);
    r->fiber2Lower = (uint16_t)fiber2;
    r->fiber2Upper = (uint32_t)(fiber2 >> 16);
}

static JSString *createRope(VM *vm, uint32_t length, bool is8Bit, JSString *s1, JSString *s2, JSString *s3)
{
    JSRopeString *r = (JSRopeString *)newCell(vm, &VM_texts(vm)->ropeStringSpace, sizeof(JSRopeString));
    r->length = length;
    setFibers12(r, (uintptr_t)s2, (uintptr_t)s3);
    storeStoreFence();
    r->string.fiber = (uintptr_t)s1 | isRopeInPointer | (is8Bit ? is8BitInPointer : 0);
    ensureStillAlive(s1);
    ensureStillAlive(s2);
    ensureStillAlive(s3);
    return JSCell_finishCreation(vm, &r->string);
}

static JSString *createSubstringOfResolved(VM *vm, JSString *base, uint32_t offset, uint32_t length, bool is8Bit)
{
    JSRopeString *r = (JSRopeString *)newCell(vm, &VM_texts(vm)->ropeStringSpace, sizeof(JSRopeString));
    r->length = length;
    setFibers12(r, (uintptr_t)base, offset);
    storeStoreFence();
    r->string.fiber = isRopeInPointer | isSubstringInPointer | (is8Bit ? is8BitInPointer : 0);
    ensureStillAlive(base);
    return JSCell_finishCreation(vm, &r->string);
}

JSString *jsString2(JSGlobalObject *ctx, JSString *s1, JSString *s2)
{
    uint32_t length1 = JSString_length(s1), length2 = JSString_length(s2);
    if (!length1)
        return s2;
    if (!length2)
        return s1;
    if ((uint64_t)length1 + length2 > JSString_MaxLength)
        return throwTooLong(ctx);
    return createRope(JS_GetRuntime(ctx), length1 + length2, JSString_is8Bit(s1) && JSString_is8Bit(s2), s1, s2, NULL);
}

JSString *jsString3(JSGlobalObject *ctx, JSString *s1, JSString *s2, JSString *s3)
{
    uint32_t length1 = JSString_length(s1), length2 = JSString_length(s2), length3 = JSString_length(s3);
    if (!length1)
        return jsString2(ctx, s2, s3);
    if (!length2)
        return jsString2(ctx, s1, s3);
    if (!length3)
        return jsString2(ctx, s1, s2);
    if ((uint64_t)length1 + length2 + length3 > JSString_MaxLength)
        return throwTooLong(ctx);
    return createRope(JS_GetRuntime(ctx), length1 + length2 + length3, JSString_is8Bit(s1) && JSString_is8Bit(s2) && JSString_is8Bit(s3), s1, s2, s3);
}

JSString *jsStringFromPieces(JSGlobalObject *ctx, JSString *const *pieces, uint32_t count)
{
    JSString *result = NULL, *waiting = NULL;
    for (uint32_t i = 0; i < count; i++) {
        if (!JSString_length(pieces[i]))
            continue;
        if (!result) {
            result = pieces[i];
            continue;
        }
        if (!waiting) {
            waiting = pieces[i];
            continue;
        }
        result = jsString3(ctx, result, waiting, pieces[i]);
        if (!result)
            return NULL;
        waiting = NULL;
    }
    if (!result)
        return VM_texts(JS_GetRuntime(ctx))->smallStrings.emptyString;
    return waiting ? jsString2(ctx, result, waiting) : result;
}

/// The letters of a plain text or of a slice.
static StringView viewOfResolved(const JSString *s)
{
    if (!JSString_isRope(s))
        return StringImpl_view(JSString_valueInternal(s));
    const JSRopeString *r = (const JSRopeString *)s;
    return StringView_substring(StringImpl_view(JSString_valueInternal(JSRopeString_substringBase(r))), JSRopeString_substringOffset(r), r->length);
}

#define RESOLVE(Character, getCharacters, name)                                                                                                                \
    static __attribute__((noinline)) bool name##Slow(JSString *fiber0, JSString *fiber1, JSString *fiber2, Character *buffer, uint32_t length, uint8_t *limit) \
    {                                                                                                                                                          \
        (void)limit;                                                                                                                                           \
        JSString *inlineQueue[workQueueInline], **queue = inlineQueue;                                                                                         \
        size_t size = 0, capacity = workQueueInline;                                                                                                           \
        Character *position = buffer + length;                                                                                                                 \
        queue[size++] = fiber0;                                                                                                                                \
        if (fiber1)                                                                                                                                            \
            queue[size++] = fiber1;                                                                                                                            \
        if (fiber1 && fiber2)                                                                                                                                  \
            queue[size++] = fiber2;                                                                                                                            \
        while (size) {                                                                                                                                         \
            JSString *current = queue[--size];                                                                                                                 \
            if (!JSString_isNonSubstringRope(current)) {                                                                                                       \
                StringView v = viewOfResolved(current);                                                                                                        \
                position -= v.length;                                                                                                                          \
                getCharacters(v, position);                                                                                                                    \
                continue;                                                                                                                                      \
            }                                                                                                                                                  \
            if (size + s_maxInternalRopeLength > capacity) {                                                                                                   \
                JSString **bigger = malloc(capacity * 2 * sizeof *bigger);                                                                                     \
                if (!bigger) {                                                                                                                                 \
                    if (queue != inlineQueue)                                                                                                                  \
                        free(queue);                                                                                                                           \
                    return false;                                                                                                                              \
                }                                                                                                                                              \
                memcpy(bigger, queue, size * sizeof *bigger);                                                                                                  \
                if (queue != inlineQueue)                                                                                                                      \
                    free(queue);                                                                                                                               \
                queue = bigger;                                                                                                                                \
                capacity *= 2;                                                                                                                                 \
            }                                                                                                                                                  \
            const JSRopeString *r = (const JSRopeString *)current;                                                                                             \
            queue[size++] = JSRopeString_fiber0(r);                                                                                                            \
            if (JSRopeString_fiber1(r))                                                                                                                        \
                queue[size++] = JSRopeString_fiber1(r);                                                                                                        \
            if (JSRopeString_fiber1(r) && JSRopeString_fiber2(r))                                                                                              \
                queue[size++] = JSRopeString_fiber2(r);                                                                                                        \
        }                                                                                                                                                      \
        if (queue != inlineQueue)                                                                                                                              \
            free(queue);                                                                                                                                       \
        return true;                                                                                                                                           \
    }                                                                                                                                                          \
    static bool name(JSString *fiber0, JSString *fiber1, JSString *fiber2, Character *buffer, uint32_t length, uint8_t *limit)                                 \
    {                                                                                                                                                          \
        if ((uint8_t *)__builtin_frame_address(0) < limit)                                                                                                     \
            MUST_TAIL_CALL return name##Slow(fiber0, fiber1, fiber2, buffer, length, limit);                                                                   \
        const JSRopeString *rope0 = (const JSRopeString *)fiber0;                                                                                              \
        uint32_t length0 = JSString_length(fiber0);                                                                                                            \
        if (fiber2) {                                                                                                                                          \
            if (JSString_isNonSubstringRope(fiber0)) {                                                                                                          \
                if (!name(JSRopeString_fiber0(rope0), JSRopeString_fiber1(rope0), JSRopeString_fiber2(rope0), buffer, length0, limit))                         \
                    return false;                                                                                                                              \
            } else                                                                                                                                             \
                getCharacters(viewOfResolved(fiber0), buffer);                                                                                                 \
            MUST_TAIL_CALL return name(fiber1, fiber2, NULL, buffer + length0, length - length0, limit);                                                       \
        }                                                                                                                                                      \
        if (!fiber1) {                                                                                                                                         \
            if (JSString_isNonSubstringRope(fiber0))                                                                                                           \
                MUST_TAIL_CALL return name(JSRopeString_fiber0(rope0), JSRopeString_fiber1(rope0), JSRopeString_fiber2(rope0), buffer, length0, limit);        \
            getCharacters(viewOfResolved(fiber0), buffer);                                                                                                     \
            return true;                                                                                                                                       \
        }                                                                                                                                                      \
        const JSRopeString *rope1 = (const JSRopeString *)fiber1;                                                                                              \
        uint32_t length1 = length - length0;                                                                                                                   \
        Character *buffer1 = buffer + length0;                                                                                                                 \
        if (!JSString_isNonSubstringRope(fiber1)) {                                                                                                            \
            getCharacters(viewOfResolved(fiber1), buffer1);                                                                                                    \
            if (JSString_isNonSubstringRope(fiber0))                                                                                                           \
                MUST_TAIL_CALL return name(JSRopeString_fiber0(rope0), JSRopeString_fiber1(rope0), JSRopeString_fiber2(rope0), buffer, length0, limit);        \
            getCharacters(viewOfResolved(fiber0), buffer);                                                                                                     \
            return true;                                                                                                                                       \
        }                                                                                                                                                      \
        if (!JSString_isNonSubstringRope(fiber0)) {                                                                                                            \
            getCharacters(viewOfResolved(fiber0), buffer);                                                                                                     \
            MUST_TAIL_CALL return name(JSRopeString_fiber0(rope1), JSRopeString_fiber1(rope1), JSRopeString_fiber2(rope1), buffer1, length1, limit);           \
        }                                                                                                                                                      \
        const JSRopeString *shortRope = length0 < length1 ? rope0 : rope1, *longRope = length0 < length1 ? rope1 : rope0;                                      \
        Character *shortBuffer = length0 < length1 ? buffer : buffer1, *longBuffer = length0 < length1 ? buffer1 : buffer;                                     \
        if (!name(JSRopeString_fiber0(shortRope), JSRopeString_fiber1(shortRope), JSRopeString_fiber2(shortRope), shortBuffer, shortRope->length, limit))      \
            return false;                                                                                                                                      \
        if (rope0 == rope1) {                                                                                                                                  \
            memcpy(longBuffer, shortBuffer, (size_t)length0 * sizeof(Character));                                                                              \
            return true;                                                                                                                                       \
        }                                                                                                                                                      \
        MUST_TAIL_CALL return name(JSRopeString_fiber0(longRope), JSRopeString_fiber1(longRope), JSRopeString_fiber2(longRope), longBuffer, longRope->length, limit);\
    }
RESOLVE(Latin1Character, StringView_getCharacters8, resolveToBuffer8)
RESOLVE(uint16_t, StringView_getCharacters16, resolveToBuffer16)

/// The letters of a rope that is no slice, in its own width.
static bool resolveToBuffer(VM *vm, const JSRopeString *r, void *buffer)
{
    uint8_t *limit = VM_fields(vm)->softStackLimit;
    if (r->string.fiber & is8BitInPointer)
        return resolveToBuffer8(JSRopeString_fiber0(r), JSRopeString_fiber1(r), JSRopeString_fiber2(r), buffer, r->length, limit);
    else
        return resolveToBuffer16(JSRopeString_fiber0(r), JSRopeString_fiber1(r), JSRopeString_fiber2(r), buffer, r->length, limit);
}

bool JSString_resolveToBuffer(JSGlobalObject *ctx, const JSString *s, void *buffer, bool is8Bit)
{
    uint32_t length = JSString_length(s);
    if (!length)
        return true;
    if (!JSString_isNonSubstringRope(s)) {
        StringView v = viewOfResolved(s);
        if (is8Bit)
            StringView_getCharacters8(v, buffer);
        else
            StringView_getCharacters16(v, buffer);
        return true;
    }
    const JSRopeString *r = (const JSRopeString *)s;
    uint8_t *limit = VM_fields(JS_GetRuntime(ctx))->softStackLimit;
    bool ok = is8Bit ? resolveToBuffer8(JSRopeString_fiber0(r), JSRopeString_fiber1(r), JSRopeString_fiber2(r), buffer, r->length, limit)
                     : resolveToBuffer16(JSRopeString_fiber0(r), JSRopeString_fiber1(r), JSRopeString_fiber2(r), buffer, r->length, limit);
    if (!ok)
        throwOutOfMemoryError(ctx);
    return ok;
}

/// Takes over the count. The pieces and the length stay where they are: another thread may be reading the length.
static void convertToNonRope(JSString *s, StringImpl *impl)
{
    setValue(s, impl);
    HeapCell_notifyNeedsDestruction(s);
}

StringImpl *JSString_resolveRope(JSGlobalObject *ctx, JSString *s)
{
    StringImpl *impl = JSString_tryResolve(JS_GetRuntime(ctx), s);
    if (!impl)
        throwOutOfMemoryError(ctx);
    return impl;
}

StringImpl *JSString_tryResolve(VM *vm, JSString *s)
{
    if (!JSString_isRope(s))
        return JSString_valueInternal(s);
    const JSRopeString *r = (const JSRopeString *)s;
    StringImpl *impl;
    size_t cost = 0;
    if (JSString_isSubstring(s)) {
        impl = StringImpl_createSubstringSharingImpl(JSString_valueInternal(JSRopeString_substringBase(r)), JSRopeString_substringOffset(r), r->length);
    } else {
        void *buffer;
        bool is8Bit = JSString_is8Bit(s);
        impl = is8Bit ? StringImpl_tryCreateTerminated(r->length, true, &buffer) : StringImpl_tryCreateUninitialized(r->length, false, &buffer);
        if (impl && !resolveToBuffer(vm, r, buffer)) {
            StringImpl_deref(vm, impl);
            return NULL;
        }
    }
    if (!impl)
        return NULL;
    cost = StringImpl_cost(impl);
    convertToNonRope(s, impl);
    if (cost)
        Heap_reportExtraMemoryAllocated(vm, &s->cell, cost);
    ensureStillAlive(s);
    return impl;
}

StringImpl *JSString_value(JSGlobalObject *ctx, JSString *s) { return JSString_isRope(s) ? JSString_resolveRope(ctx, s) : JSString_valueInternal(s); }

bool JSString_view(JSGlobalObject *ctx, JSString *s, StringView *view)
{
    if (JSString_isNonSubstringRope(s) && !JSString_resolveRope(ctx, s))
        return false;
    *view = viewOfResolved(s);
    return true;
}

JSString *jsSubstringOfResolved(VM *vm, JSString *s, uint32_t offset, uint32_t length)
{
    VMTexts *t = VM_texts(vm);
    if (!length)
        return t->smallStrings.emptyString;
    if (JSString_isSubstring(s)) {
        const JSRopeString *r = (const JSRopeString *)s;
        offset += JSRopeString_substringOffset(r);
        s = JSRopeString_substringBase(r);
    }
    StringView base = StringImpl_view(JSString_valueInternal(s));
    if (!offset && length == base.length)
        return s;
    if (length == 1) {
        JSString *one = jsSingleCharacterString(vm, StringView_at(base, offset));
        if (one)
            return one;
    }
    if (length == 2) {
        uint16_t first = StringView_at(base, offset), second = StringView_at(base, offset + 1);
        if ((first | second) < 0x80) {
            Latin1Character both[2] = { (Latin1Character)first, (Latin1Character)second };
            StringView v = { both, 2, true };
            uint32_t hash = StringView_hash(v);
            JSString **slot = &t->keyAtomStringCache[hash % KeyAtomStringCache_capacity];
            if (*slot && StringView_equal(StringImpl_view(JSString_valueInternal(*slot)), v))
                return *slot;
            StringImpl *AtomStringImpl_addWithHash(AtomStringTable *t, StringView letters, uint32_t hash);
            StringImpl *impl = AtomStringImpl_addWithHash(&t->names, v, hash);
            if (impl) {
                JSString *made = JSString_create(vm, impl);
                *slot = made;
                return made;
            }
        }
    }
    return createSubstringOfResolved(vm, s, offset, length, base.is8Bit);
}

JSString *jsSubstring(JSGlobalObject *ctx, JSString *s, uint32_t offset, uint32_t length)
{
    if (!offset && length == JSString_length(s))
        return s;
    if (!length)
        return VM_texts(JS_GetRuntime(ctx))->smallStrings.emptyString;
    JSString *orig = s;
    uint32_t origOffset = offset;
    int depth = 0;
    while (JSString_isNonSubstringRope(s) && depth < 16) {
        const JSRopeString *r = (const JSRopeString *)s;
        JSString *f0 = JSRopeString_fiber0(r);
        uint32_t len0 = JSString_length(f0);
        if (offset < len0 && length <= len0 - offset) {
            s = f0;
            depth++;
            if (!offset && length == len0)
                return s;
            continue;
        }
        if (offset >= len0) {
            uint32_t offset1 = offset - len0;
            JSString *f1 = JSRopeString_fiber1(r);
            uint32_t len1 = JSString_length(f1);
            if (offset1 < len1 && length <= len1 - offset1) {
                s = f1;
                offset = offset1;
                depth++;
                if (!offset && length == len1)
                    return s;
                continue;
            }
            if (offset1 >= len1) {
                JSString *f2 = JSRopeString_fiber2(r);
                if (f2) {
                    s = f2;
                    offset = offset1 - len1;
                    depth++;
                    if (!offset && length == JSString_length(s))
                        return s;
                    continue;
                }
            }
        }
        break;
    }
    if (JSString_isNonSubstringRope(s)) {
        if (depth >= 16) {
            s = orig;
            offset = origOffset;
        }
        if (!JSString_resolveRope(ctx, s))
            return NULL;
    }
    return jsSubstringOfResolved(JS_GetRuntime(ctx), s, offset, length);
}

JSString *repeatCharacter(JSGlobalObject *ctx, uint16_t c, uint32_t count)
{
    if (!count)
        return VM_texts(JS_GetRuntime(ctx))->smallStrings.emptyString;
    if (count == 1) {
        JSString *one = jsSingleCharacterString(JS_GetRuntime(ctx), c);
        return one ? one : throwOutOfMemoryError(ctx);
    }
    void *letters;
    if (count > JSString_MaxLength)
        return throwTooLong(ctx);
    StringImpl *impl = StringImpl_tryCreateUninitialized(count, c <= 0xff, &letters);
    if (impl && c <= 0xff)
        memset(letters, c, count);
    else if (impl)
        for (uint32_t i = 0; i < count; i++)
            ((uint16_t *)letters)[i] = c;
    return jsStringOrThrow(ctx, impl);
}

/// The letters that a compiler thread may be reading live until the end of the next collection.
static bool swapToAtomString(VM *vm, JSString *s, StringImpl *atom)
{
    VMTexts *t = VM_texts(vm);
    if (t->retainedCount == t->retainedCapacity) {
        uint32_t capacity = t->retainedCapacity ? t->retainedCapacity * 2 : 16;
        StringImpl **bigger = realloc(t->retained, capacity * sizeof *bigger);
        if (!bigger)
            return false;
        t->retained = bigger;
        t->retainedCapacity = capacity;
    }
    t->retained[t->retainedCount++] = JSString_valueInternal(s);
    size_t cost = StringImpl_cost(atom);
    setValue(s, atom);
    if (cost)
        Heap_reportExtraMemoryAllocated(vm, &s->cell, cost);
    ensureStillAlive(s);
    return true;
}

static StringImpl *resolveToAtom(JSGlobalObject *ctx, JSString *s)
{
    StringImpl *atom = JSString_tryResolveToAtom(JS_GetRuntime(ctx), s);
    if (!atom)
        throwOutOfMemoryError(ctx);
    return atom;
}

StringImpl *AtomStringImpl_lookUpWithHash(const AtomStringTable *t, StringView letters, uint32_t hash);
StringImpl *AtomStringImpl_addWithHash(AtomStringTable *t, StringView letters, uint32_t hash);
StringImpl *AtomStringImpl_addImplWithHash(VM *vm, AtomStringTable *t, StringImpl *s, uint32_t hash);

static StringImpl *installAtomOnRope(VM *vm, JSString *s, StringView v, uint32_t hash)
{
    StringImpl *atom = AtomStringImpl_addWithHash(&VM_texts(vm)->names, v, hash);
    if (!atom)
        return NULL;
    size_t cost = atom->refCount == StringImpl_refCountIncrement ? StringImpl_cost(atom) : 0;
    convertToNonRope(s, atom);
    if (cost)
        Heap_reportExtraMemoryAllocated(vm, &s->cell, cost);
    ensureStillAlive(s);
    return atom;
}

static StringImpl *resolveFlatToAtomWithHash(JSGlobalObject *ctx, JSString *s, uint32_t hash)
{
    VM *vm = JS_GetRuntime(ctx);
    StringImpl *own = JSString_valueInternal(s);
    StringImpl *atom = AtomStringImpl_addImplWithHash(vm, &VM_texts(vm)->names, StringImpl_ref(own), hash);
    if (atom == own) {
        StringImpl_deref(vm, own);
        markAsAtom(s);
        return atom;
    }
    if (atom && swapToAtomString(vm, s, atom))
        return atom;
    if (atom)
        StringImpl_deref(vm, atom);
    return throwOutOfMemoryError(ctx), NULL;
}

StringImpl *JSString_tryResolveToAtom(VM *vm, JSString *s)
{
    AtomStringTable *names = &VM_texts(vm)->names;
    StringImpl *atom;
    if (JSString_isDefinitelyAtom(s))
        return JSString_valueInternal(s);
    if (JSString_isNonSubstringRope(s) && JSString_length(s) > maxLengthForOnStackResolve && !JSString_tryResolve(vm, s))
        return NULL;
    if (JSString_isRope(s)) {
        uint16_t room[maxLengthForOnStackResolve];
        StringView v = { room, JSString_length(s), JSString_is8Bit(s) };
        if (JSString_isSubstring(s))
            v = viewOfResolved(s);
        else if (!resolveToBuffer(vm, (const JSRopeString *)s, room))
            return NULL;
        return installAtomOnRope(vm, s, v, StringView_hash(v));
    }
    StringImpl *own = JSString_valueInternal(s);
    atom = AtomStringImpl_addImpl(vm, names, StringImpl_ref(own));
    if (atom == own) {
        StringImpl_deref(vm, own);
        markAsAtom(s);
        return atom;
    }
    if (atom && swapToAtomString(vm, s, atom))
        return atom;
    if (atom)
        StringImpl_deref(vm, atom);
    return NULL;
}

JSAtom JSString_toIdentifier(JSGlobalObject *ctx, JSString *s)
{
    StringImpl *atom = resolveToAtom(ctx, s);
    return atom ? JS_DupAtomRT(JS_GetRuntime(ctx), atom->atom) : 0;
}

bool JSString_toExistingAtom(JSGlobalObject *ctx, JSString *s, StringImpl **atom)
{
    VM *vm = JS_GetRuntime(ctx);
    if (JSString_isNonSubstringRope(s) && JSString_length(s) > maxLengthForOnStackResolve && !JSString_resolveRope(ctx, s))
        return false;
    uint16_t room[maxLengthForOnStackResolve];
    StringView v = { room, JSString_length(s), JSString_is8Bit(s) };
    if (JSString_isNonSubstringRope(s)) {
        if (!resolveToBuffer(vm, (const JSRopeString *)s, room)) {
            throwOutOfMemoryError(ctx);
            return false;
        }
    } else
        v = viewOfResolved(s);
    StringImpl *own = JSString_isRope(s) ? NULL : JSString_valueInternal(s);
    *atom = own && StringImpl_isAtom(own) ? own
        : own ? AtomStringImpl_lookUpWithHash(&VM_texts(vm)->names, v, StringImpl_hash(own))
        : AtomStringImpl_lookUp(&VM_texts(vm)->names, v);
    if (*atom && *atom != own) {
        StringImpl_ref(*atom);
        if (!own) {
            convertToNonRope(s, *atom);
        } else if (!swapToAtomString(vm, s, *atom)) {
            StringImpl_deref(vm, *atom);
            *atom = NULL;
            throwOutOfMemoryError(ctx);
            return false;
        }
    }
    return true;
}

JSAtom JSString_tryGetAtomConcurrently(const JSString *s)
{
    StringImpl *impl = JSString_tryGetValueImpl(s);
    return impl && StringImpl_isAtom(impl) ? impl->atom : 0;
}

/// KeyAtomStringCache::make, for letters that stand in `v`. `s` is the text to turn into a name, or NULL for a new one.
static JSString *makeKeyAtomString(JSGlobalObject *ctx, StringView v, JSString *s)
{
    VM *vm = JS_GetRuntime(ctx);
    VMTexts *t = VM_texts(vm);
    if (!v.length)
        return t->smallStrings.emptyString;
    if (v.length == 1 && StringView_at(v, 0) <= maxSingleCharacterString)
        return t->smallStrings.singleCharacterStrings[StringView_at(v, 0)];
    uint32_t hash = s && !JSString_isRope(s) ? StringImpl_hash(JSString_valueInternal(s)) : StringView_hash(v);
    JSString **slot = &t->keyAtomStringCache[hash % KeyAtomStringCache_capacity];
    if (*slot) {
        StringImpl *known = JSString_valueInternal(*slot);
        if (StringImpl_hash(known) == hash && StringView_equal(StringImpl_view(known), v))
            return *slot;
    }
    if (s) {
        if (JSString_isRope(s)) {
            if (!installAtomOnRope(vm, s, v, hash))
                return throwOutOfMemoryError(ctx);
        } else if (!resolveFlatToAtomWithHash(ctx, s, hash)) {
            return NULL;
        }
    } else {
        StringImpl *atom = AtomStringImpl_addWithHash(&t->names, v, hash);
        if (!atom)
            return throwOutOfMemoryError(ctx);
        s = JSString_create(vm, atom);
    }
    *slot = s;
    return s;
}

JSString *jsAtomString(JSGlobalObject *ctx, JSString *s)
{
    if (JSString_isDefinitelyAtom(s))
        return s;
    uint32_t length = JSString_length(s);
    if (length > KeyAtomStringCache_maxStringLengthForCache)
        return resolveToAtom(ctx, s) ? s : NULL;
    uint16_t room[KeyAtomStringCache_maxStringLengthForCache];
    StringView v = { room, length, JSString_is8Bit(s) };
    if (JSString_isNonSubstringRope(s)) {
        if (!resolveToBuffer(JS_GetRuntime(ctx), (const JSRopeString *)s, room))
            return throwOutOfMemoryError(ctx);
    } else
        v = viewOfResolved(s);
    return makeKeyAtomString(ctx, v, s);
}

JSString *jsAtomString3(JSGlobalObject *ctx, JSString *s1, JSString *s2, JSString *s3)
{
    uint32_t length1 = JSString_length(s1), length2 = JSString_length(s2), length3 = s3 ? JSString_length(s3) : 0;
    if (!length1)
        return s3 ? jsAtomString3(ctx, s2, s3, NULL) : jsAtomString(ctx, s2);
    if (!length2)
        return s3 ? jsAtomString3(ctx, s1, s3, NULL) : jsAtomString(ctx, s1);
    if (!length3)
        s3 = NULL;
    uint64_t length = (uint64_t)length1 + length2 + length3;
    if (length > KeyAtomStringCache_maxStringLengthForCache) {
        JSString *rope = s3 ? jsString3(ctx, s1, s2, s3) : jsString2(ctx, s1, s2);
        return rope && resolveToAtom(ctx, rope) ? rope : NULL;
    }
    uint16_t room[KeyAtomStringCache_maxStringLengthForCache];
    uint8_t *limit = VM_fields(JS_GetRuntime(ctx))->softStackLimit;
    bool is8Bit = JSString_is8Bit(s1) && JSString_is8Bit(s2) && (!s3 || JSString_is8Bit(s3));
    bool ok = is8Bit ? resolveToBuffer8(s1, s2, s3, (Latin1Character *)room, (uint32_t)length, limit)
                     : resolveToBuffer16(s1, s2, s3, room, (uint32_t)length, limit);
    if (!ok)
        return throwOutOfMemoryError(ctx);
    return makeKeyAtomString(ctx, (StringView){ room, (uint32_t)length, is8Bit }, NULL);
}

JSString *jsAtomString2(JSGlobalObject *ctx, JSString *s1, JSString *s2) { return jsAtomString3(ctx, s1, s2, NULL); }

JSString *JSAtom_toJSString(JSGlobalObject *ctx, JSAtom name)
{
    VM *vm = JS_GetRuntime(ctx);
    if (JSAtom_isInt(name) && name != UINT32_MAX) {
        JSString *s = NumericStrings_addJSStringInt(vm, &VM_texts(vm)->numericStrings, (int32_t)(name & ~JSAtom_tagInt));
        return s ? s : throwOutOfMemoryError(ctx);
    }
    VMTexts *t = VM_texts(vm);
    if (JSAtom_isSymbol(vm, name) && name < t->symbolCellCapacity && t->symbolCells[name])
        return Symbol_description(ctx, t->symbolCells[name]);
    StringImpl *impl = JSAtom_string(vm, name);
    if (impl || JSAtom_isSymbol(vm, name))
        return jsStringFromImpl(vm, impl);
    return throwOutOfMemoryError(ctx);
}

JSValue JSString_getIndex(JSGlobalObject *ctx, JSString *s, uint32_t index)
{
    int32_t c = JSString_tryGetCharAt(s, index);
    if (c < 0) {
        StringView v;
        if (!JSString_view(ctx, s, &v))
            return ValueEmpty;
        c = StringView_at(v, index);
    }
    JSString *one = jsSingleCharacterString(JS_GetRuntime(ctx), (uint16_t)c);
    ensureStillAlive(s);
    if (!one)
        throwOutOfMemoryError(ctx);
    return one ? JSValue_fromCell(one) : ValueEmpty;
}

static StringView leafAtOffset(const JSString *s, uint32_t offset)
{
    while (JSString_isNonSubstringRope(s)) {
        const JSRopeString *r = (const JSRopeString *)s;
        JSString *f0 = JSRopeString_fiber0(r);
        uint32_t len0 = JSString_length(f0);
        if (offset < len0) {
            s = f0;
            continue;
        }
        offset -= len0;
        JSString *f1 = JSRopeString_fiber1(r);
        uint32_t len1 = JSString_length(f1);
        if (offset < len1) {
            s = f1;
            continue;
        }
        offset -= len1;
        s = JSRopeString_fiber2(r);
    }
    StringView v = viewOfResolved(s);
    return StringView_substring(v, offset, v.length - offset);
}

static bool sameRopeSegments(const JSString *a, const JSString *b)
{
    uint32_t pos = 0, length = JSString_length(a);
    while (pos < length) {
        StringView va = leafAtOffset(a, pos);
        StringView vb = leafAtOffset(b, pos);
        uint32_t chunk = va.length < vb.length ? va.length : vb.length;
        if (!StringView_equal(StringView_substring(va, 0, chunk), StringView_substring(vb, 0, chunk)))
            return false;
        pos += chunk;
    }
    return true;
}

bool JSCell_sameText(const JSCell *a, const JSCell *b)
{
    if (a->type != StringType || b->type != StringType)
        return false;
    if (a == b)
        return true;
    JSString *s = (JSString *)(uintptr_t)a, *t = (JSString *)(uintptr_t)b;
    if (JSString_length(s) != JSString_length(t))
        return false;
    if (JSString_isDefinitelyAtom(s) && JSString_isDefinitelyAtom(t))
        return JSString_valueInternal(s) == JSString_valueInternal(t);
    VM *vm = HeapCell_vm(a);
    bool equal;
    if ((JSString_isNonSubstringRope(s) && !JSString_tryResolve(vm, s)) || (JSString_isNonSubstringRope(t) && !JSString_tryResolve(vm, t)))
        equal = sameRopeSegments(s, t);
    else
        equal = StringView_equal(viewOfResolved(s), viewOfResolved(t));
    ensureStillAlive(s);
    ensureStillAlive(t);
    return equal;
}

bool JSString_equal(JSGlobalObject *ctx, JSString *a, JSString *b)
{
    StringView va, vb;
    if (a == b)
        return true;
    if (JSString_length(a) != JSString_length(b))
        return false;
    if (JSString_isDefinitelyAtom(a) && JSString_isDefinitelyAtom(b))
        return JSString_valueInternal(a) == JSString_valueInternal(b);
    bool result = JSString_view(ctx, a, &va) && JSString_view(ctx, b, &vb) && StringView_equal(va, vb);
    ensureStillAlive(a);
    ensureStillAlive(b);
    return result;
}

int JSString_compare(JSGlobalObject *ctx, JSString *a, JSString *b)
{
    StringView va, vb;
    int result = a != b && JSString_view(ctx, a, &va) && JSString_view(ctx, b, &vb) ? StringView_compare(va, vb) : 0;
    ensureStillAlive(a);
    ensureStillAlive(b);
    return result;
}

static uint32_t fibersOf(const JSString *s, const JSString *fibers[s_maxInternalRopeLength])
{
    if (!JSString_isNonSubstringRope(s)) {
        fibers[0] = s;
        return 1;
    }
    const JSRopeString *r = (const JSRopeString *)s;
    fibers[0] = JSRopeString_fiber0(r);
    fibers[1] = JSRopeString_fiber1(r);
    fibers[2] = JSRopeString_fiber2(r);
    return !fibers[1] ? 1 : !fibers[2] ? 2 : 3;
}

int32_t JSString_tryGetCharAt(const JSString *s, uint32_t index)
{
    const JSString *fibers[s_maxInternalRopeLength];
    uint32_t count = fibersOf(s, fibers);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t length = JSString_length(fibers[i]);
        if (index < length)
            return JSString_isNonSubstringRope(fibers[i]) ? -1 : StringView_at(viewOfResolved(fibers[i]), index);
        index -= length;
    }
    abort();
}

int64_t JSString_tryFindOneChar(const JSString *s, uint16_t c, uint32_t *start)
{
    const JSString *fibers[s_maxInternalRopeLength];
    uint32_t count = fibersOf(s, fibers), offset = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t length = JSString_length(fibers[i]);
        if (*start < offset + (uint64_t)length) {
            if (JSString_isNonSubstringRope(fibers[i])) {
                if (*start < offset)
                    *start = offset;
                return JSString_tooComplex;
            }
            size_t found = StringView_find(viewOfResolved(fibers[i]), c, *start > offset ? *start - offset : 0);
            if (found != WTF_notFound)
                return (int64_t)(offset + found);
        }
        offset += length;
    }
    return JSString_notFound;
}

int64_t JSString_tryFindLastOneChar(const JSString *s, uint16_t c, uint32_t *start)
{
    const JSString *fibers[s_maxInternalRopeLength];
    uint32_t offset = JSString_length(s);
    for (uint32_t i = fibersOf(s, fibers); i-- > 0;) {
        uint32_t length = JSString_length(fibers[i]);
        offset -= length;
        if (!length || offset > *start)
            continue;
        if (JSString_isNonSubstringRope(fibers[i])) {
            if (*start > offset + length - 1)
                *start = offset + length - 1;
            return JSString_tooComplex;
        }
        size_t found = StringView_reverseFind(viewOfResolved(fibers[i]), c, *start - offset);
        if (found != WTF_notFound)
            return (int64_t)(offset + found);
    }
    return JSString_notFound;
}

static JSString *tryReplaceOneCharImpl(JSGlobalObject *ctx, JSString *s, uint16_t search, JSString *replacement, uint8_t *limit, bool *found)
{
    if ((uint8_t *)__builtin_frame_address(0) < limit)
        return NULL;
    if (JSString_isNonSubstringRope(s)) {
        const JSRopeString *r = (const JSRopeString *)s;
        JSString *empty = VM_texts(JS_GetRuntime(ctx))->smallStrings.emptyString;
        JSString *fibers[s_maxInternalRopeLength] = { JSRopeString_fiber0(r), JSRopeString_fiber1(r), JSRopeString_fiber2(r) };
        for (int i = 0; i < s_maxInternalRopeLength && fibers[i]; i++) {
            JSString *changed = tryReplaceOneCharImpl(ctx, fibers[i], search, replacement, limit, found);
            if (!changed)
                return NULL;
            if (!*found)
                continue;
            fibers[i] = changed;
            return jsString3(ctx, fibers[0], fibers[1] ? fibers[1] : empty, fibers[2] ? fibers[2] : empty);
        }
        return s;
    }
    StringView v = viewOfResolved(s);
    size_t index = StringView_find(v, search, 0);
    if (index == WTF_notFound)
        return s;
    *found = true;
    JSString *left = jsSubstring(ctx, s, 0, (uint32_t)index);
    JSString *right = left ? jsSubstring(ctx, s, (uint32_t)index + 1, v.length - (uint32_t)index - 1) : NULL;
    return right ? jsString3(ctx, left, replacement, right) : NULL;
}

JSString *JSString_tryReplaceOneChar(JSGlobalObject *ctx, JSString *s, uint16_t search, JSString *replacement)
{
    bool found = false;
    JSString *result = tryReplaceOneCharImpl(ctx, s, search, replacement, VM_fields(JS_GetRuntime(ctx))->softStackLimit, &found);
    return found ? result : NULL;
}

void JSString_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSString *s = (JSString *)cell;
    uintptr_t fiber = JSString_fiberConcurrently(s);
    const JSRopeString *r = (const JSRopeString *)s;
    if (!(fiber & isRopeInPointer)) {
        size_t cost = StringImpl_costDuringGC((const StringImpl *)fiber);
        if (cost)
            SlotVisitor_reportExtraMemoryVisited(v, cost);
        return;
    }
    if (fiber & isSubstringInPointer) {
        SlotVisitor_appendCell(v, JSRopeString_fiber1(r));
        return;
    }
    const JSString *fibers[s_maxInternalRopeLength] = { (const JSString *)(fiber & ~(uintptr_t)ropeFlagsMask), JSRopeString_fiber1(r), JSRopeString_fiber2(r) };
    for (int i = 0; i < s_maxInternalRopeLength && fibers[i]; i++)
        SlotVisitor_appendCell(v, fibers[i]);
}

void JSString_destroy(VM *vm, JSCell *cell)
{
    JSString *s = (JSString *)cell;
    if (!JSString_isRope(s))
        StringImpl_deref(vm, JSString_valueInternal(s));
}

size_t JSString_estimatedSize(JSCell *cell)
{
    const JSString *s = (const JSString *)cell;
    return JSString_isRope(s) ? sizeof(JSRopeString) : sizeof(JSString) + StringImpl_costDuringGC(JSString_valueInternal(s));
}

static void visitTexts(void *opaque, SlotVisitor *v)
{
    VMTexts *t = opaque;
    if (t->stringStructure)
        SlotVisitor_appendCell(v, t->stringStructure);
    if (t->symbolStructure)
        SlotVisitor_appendCell(v, t->symbolStructure);
    if (t->smallStrings.needsToBeVisited || SlotVisitor_collectionScope(v) == CollectionScope_Full)
        SmallStrings_visitStrongReferences(&t->smallStrings, v);
    if (SlotVisitor_collectionScope(v) == CollectionScope_Eden)
        NumericStrings_visitAggregate(&t->numericStrings, v);
}

/// KeyAtomStringCache holds nothing and is emptied behind every collection; NumericStrings holds its cells in an eden collection and loses them in a full one, as in JavaScriptCore.
static void finalizeTexts(VM *vm, CollectionScope scope)
{
    VMTexts *t = VM_texts(vm);
    memset(t->keyAtomStringCache, 0, sizeof t->keyAtomStringCache);
    if (scope == CollectionScope_Full)
        NumericStrings_clearOnGarbageCollection(&t->numericStrings);
}

static void destroyRetainedStrings(VM *vm, CollectionScope scope)
{
    (void)scope;
    VMTexts *t = VM_texts(vm);
    while (t->retainedCount)
        StringImpl_deref(vm, t->retained[--t->retainedCount]);
    AtomStringTable_freeAtomsOfBefore(&t->names);
}

bool VMTexts_initialize(VM *vm, VMTexts *t, const Structure *stringStructure, const Structure *symbolStructure)
{
    *t = (VMTexts){ .stringStructure = stringStructure, .symbolStructure = symbolStructure };
    if (!AtomStringTable_initialize(&t->names))
        return false;
    t->stringHead = (JSCell){ .structureID = 0x40, .type = StringType, .cellState = DefinitelyWhite };
    t->symbolHead = (JSCell){ .structureID = 0x80, .type = SymbolType, .cellState = DefinitelyWhite };
    if (stringStructure)
        t->stringHead = (JSCell){ StructureID_encode(stringStructure), 0, 0, 0, 0 };
    if (stringStructure)
        memcpy((char *)&t->stringHead + 4, &stringStructure->typeInfoBlob, 4);
    if (symbolStructure)
        t->symbolHead = (JSCell){ StructureID_encode(symbolStructure), 0, 0, 0, 0 };
    if (symbolStructure)
        memcpy((char *)&t->symbolHead + 4, &symbolStructure->typeInfoBlob, 4);
    t->stringType = (HeapCellType){ .destruction = MayNeedDestruction, .cellKind = HeapCell_JSCell, .destroy = JSString_destroy };
    t->symbolType = (HeapCellType){ .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .destroy = Symbol_destroy };
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&t->stringSpace, space, "JSString", &t->stringType, sizeof(JSString), &space->defaultAllocator);
    IsoSubspace_initialize(&t->ropeStringSpace, space, "JSRopeString", &t->stringType, sizeof(JSRopeString), &space->defaultAllocator);
    IsoSubspace_initialize(&t->symbolSpace, space, "Symbol", &t->symbolType, sizeof(Symbol), &space->defaultAllocator);
    MarkingConstraint own = { .abbreviatedName = "Tx", .name = "Texts", .execute = visitTexts, .volatility = GreyedByExecution, .opaque_ = t };
    Heap_addMarkingConstraint(vm, &own);
    Heap_registerEndOfCollectionPass(End_vm, finalizeTexts);
    Heap_registerEndOfCollectionPass(End_destroyRetainedStrings, destroyRetainedStrings);
    if (!SymbolCells_initialize(vm, t))
        return false;
    bool SmallStrings_tryInitializeCommonStrings(VM *vm, SmallStrings *s);
    if (!SmallStrings_tryInitializeCommonStrings(vm, &t->smallStrings))
        return false;
    NumericStrings_initializeSmallIntCache(vm, &t->numericStrings);
    return true;
}

void VMTexts_end(VM *vm, VMTexts *t)
{
    destroyRetainedStrings(vm, CollectionScope_Full);
    NumericStrings_end(vm, &t->numericStrings);
    AtomStringTable_end(&t->names);
    free(t->retained);
    free(t->symbolCells);
}

AtomStringTable *VM_atomStringTable(VM *vm) { return &VM_texts(vm)->names; }
NumericStrings *VM_numericStrings(VM *vm) { return &VM_texts(vm)->numericStrings; }
JSString *const *VM_singleCharacterStrings(VM *vm) { return VM_texts(vm)->smallStrings.singleCharacterStrings; }
LocalAllocator *JSRopeString_allocator(VM *vm) { return &VM_texts(vm)->ropeStringSpace.localAllocator; }
JSString *jsEmptyString(VM *vm) { return VM_texts(vm)->smallStrings.emptyString; }
JSString *jsUndefinedString(VM *vm) { return VM_texts(vm)->smallStrings.undefinedString; }
JSString *jsNullString(VM *vm) { return VM_texts(vm)->smallStrings.nullString; }
