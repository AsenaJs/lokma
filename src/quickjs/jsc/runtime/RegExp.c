/// RegExp: a pattern with its flags, and the ways to match it; RegExpCache, the table of all of them. RegExpCache.cpp of JavaScriptCore (two-clause BSD) was read, RegExp.cpp and RegExpInlines.h (LGPL)
/// were not read: written from our own description and 7.5.
#include "RegExpInternals.h"
#include "ScopeInternals.h"
#include "../yarr/YarrInternal.h"
#include "assembler.h"
#include <stdlib.h>

extern const ClassInfo RegExp_info;
extern const TypeInfo RegExp_typeInfo;
/// The compiler of expressions. Without them every expression stays with its bytecode.
extern __typeof__(Yarr_jitCompile) Yarr_jitCompile __attribute__((weak));
void YarrCodeBlock_clear(VM *vm, YarrCodeBlock *code) __attribute__((weak));

enum { maxStrongCacheablePatternLength = 256, maxStrongCacheableEntries = 64 };
typedef struct RegExpSlot { RegExp *regExp; uint32_t hash; } RegExpSlot;
struct RegExpCache {
    WeakGCHashTable table;
    IsoSubspace space;
    Structure *structure;
    Lock lock;
    RegExpSlot *slots;
    uint32_t capacity, count, nextEntryInStrongCache;
    RegExp *strongCache[maxStrongCacheableEntries], *emptyRegExp;
    JSGlobalObject *realm;
};
static const HeapCellType regExpCells = { .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .destroy = RegExp_destroy };

static uint32_t hashOf(StringImpl *pattern, uint8_t flags) { return StringImpl_hash(pattern) * 31 + flags; }
static void insert(RegExpCache *c, RegExp *r, uint32_t hash)
{
    uint32_t i = hash & (c->capacity - 1);
    while (c->slots[i].regExp)
        i = (i + 1) & (c->capacity - 1);
    c->slots[i] = (RegExpSlot){ r, hash };
    c->count++;
}
static void rebuild(RegExpCache *c, uint32_t capacity, bool onlyMarked)
{
    RegExpSlot *old = c->slots;
    const uint32_t oldCapacity = c->capacity;
    c->slots = zeroedMalloc(capacity * sizeof *c->slots);
    c->capacity = capacity;
    c->count = 0;
    for (uint32_t i = 0; i < oldCapacity; i++)
        if (old[i].regExp && (!onlyMarked || Heap_isMarked(old[i].regExp)))
            insert(c, old[i].regExp, old[i].hash);
    free(old);
}
static void forgetDead(VM *vm, WeakGCHashTable *table)
{
    (void)vm;
    RegExpCache *c = (RegExpCache *)(void *)table;
    for (uint32_t i = 0; i < c->capacity; i++)
        if (c->slots[i].regExp && !Heap_isMarked(c->slots[i].regExp)) {
            Lock_lock(&c->lock);
            rebuild(c, c->capacity, true);
            Lock_unlock(&c->lock);
            return;
        }
}
static RegExpCache *cacheOf(VM *vm)
{
    if (vm->regExpCache)
        return vm->regExpCache;
    RegExpCache *c = zeroedMalloc(sizeof *c);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&c->space, space, "RegExp", &regExpCells, sizeof(RegExp), &space->defaultAllocator);
    c->table.reconcile = forgetDead;
    Heap_registerWeakGCHashTable(vm, &c->table);
    vm->regExpCache = c;
    c->structure = Structure_create(vm, NULL, ValueNull, RegExp_typeInfo, &RegExp_info, 0, 0);
    return c;
}
void RegExpCache_visit(VM *vm, SlotVisitor *v)
{
    const RegExpCache *c = vm->regExpCache;
    if (!c)
        return;
    SlotVisitor_appendCell(v, c->structure);
    SlotVisitor_appendCell(v, c->emptyRegExp);
    for (uint32_t i = 0; i < maxStrongCacheableEntries; i++)
        SlotVisitor_appendCell(v, c->strongCache[i]);
}
void RegExpCache_end(VM *vm)
{
    RegExpCache *c = vm->regExpCache;
    if (!c)
        return;
    free(c->slots);
    free(c);
    vm->regExpCache = NULL;
}
uint32_t RegExpCache_count(VM *vm) { return vm->regExpCache ? vm->regExpCache->count : 0; }
RegExp *RegExpCache_lookup(VM *vm, StringImpl *pattern, uint8_t flags)
{
    RegExpCache *c = cacheOf(vm);
    const uint32_t hash = hashOf(pattern, flags);
    RegExp *found = NULL;
    Lock_lock(&c->lock);
    for (uint32_t i = hash; c->capacity && c->slots[i & (c->capacity - 1)].regExp; i++) {
        const RegExpSlot *slot = &c->slots[i & (c->capacity - 1)];
        if (slot->hash == hash && slot->regExp->flags == flags && StringImpl_equal(JSString_valueInternal(slot->regExp->pattern), pattern)) {
            found = slot->regExp;
            break;
        }
    }
    Lock_unlock(&c->lock);
    return found;
}
static void addToStrongCache(VM *vm, RegExp *r)
{
    RegExpCache *c = cacheOf(vm);
    if (JSString_length(r->pattern) > maxStrongCacheablePatternLength)
        return;
    c->strongCache[c->nextEntryInStrongCache] = r;
    c->nextEntryInStrongCache = (c->nextEntryInStrongCache + 1) % maxStrongCacheableEntries;
}
void RegExpCache_deleteAllCode(VM *vm)
{
    RegExpCache *c = cacheOf(vm);
    memset(c->strongCache, 0, sizeof c->strongCache);
    c->nextEntryInStrongCache = 0;
    for (uint32_t i = 0; i < c->capacity; i++)
        if (c->slots[i].regExp)
            RegExp_deleteCode(vm, c->slots[i].regExp);
}
RegExp *RegExpCache_ensureEmptyRegExp(JSGlobalObject *ctx)
{
    RegExpCache *c = cacheOf(ctx->rt);
    if (!c->emptyRegExp)
        c->emptyRegExp = RegExp_create(ctx, jsEmptyString(ctx->rt), 0, false);
    return c->emptyRegExp;
}

static void freeRareData(VM *vm, RegExp *r)
{
    if (!r->rareData)
        return;
    for (uint32_t i = 0; i < r->rareData->numberOfNames; i++) {
        JS_FreeAtomRT(vm, r->rareData->namedGroupToParenIndices[i].name);
        free((void *)(uintptr_t)r->rareData->namedGroupToParenIndices[i].parenIndices);
    }
    free(r->rareData->namedGroupToParenIndices);
    free(r->rareData);
    r->rareData = NULL;
}
static void freeCode(VM *vm, RegExp *r)
{
    r->directMatchOnly8BitJITCode = NULL;
    if (r->bytecode)
        BytecodePattern_free(vm, r->bytecode);
    r->bytecode = NULL;
    if (r->jitCode) {
        if (YarrCodeBlock_clear)
            YarrCodeBlock_clear(vm, r->jitCode);
        free(r->jitCode);
    }
    r->jitCode = NULL;
}
void RegExp_deleteCode(VM *vm, RegExp *r)
{
    if (r->state != RegExp_JITCode && r->state != RegExp_ByteCode)
        return;
    Lock_lock(&r->lock);
    r->state = RegExp_NotCompiled;
    freeCode(vm, r);
    Lock_unlock(&r->lock);
}
void RegExp_destroy(VM *vm, JSCell *cell)
{
    RegExp *r = (RegExp *)(void *)cell;
    freeCode(vm, r);
    freeRareData(vm, r);
    free(r->ovector);
}
void RegExp_visitChildren(JSCell *cell, SlotVisitor *v)
{
    RegExp *r = (RegExp *)(void *)cell;
    SlotVisitor_appendCell(v, r->pattern);
    SlotVisitor_appendCell(v, r->atom);
    if (r->rareData)
        SlotVisitor_appendCell(v, r->rareData->cachedGroupsStructure);
    SlotVisitor_reportExtraMemoryVisited(v, r->offsetVectorSize * sizeof(int32_t));
}

static YarrErrorCode readPattern(JSGlobalObject *ctx, RegExp *r, Arena *arena, YarrPattern *out, YarrExecutionMode mode)
{
    const StringImpl *text = JSString_valueInternal(r->pattern);
    return YarrPattern_new(ctx, out, arena, text->data, text->length, StringImpl_is8Bit(text) ? Char8 : Char16, r->flags, mode, ctx->rt->fields.softStackLimit);
}
static void throwYarrError(JSGlobalObject *ctx, YarrErrorCode error)
{
    if (error == YarrError_Interrupted)
        return;
    if (error == YarrError_NoError || error == YarrError_TooManyDisjunctions)
        JS_ThrowOutOfMemory(ctx);
    else
        JS_ThrowSyntaxError(ctx, "Invalid regular expression: %s", Yarr_errorMessage(error));
}

static JSString *textOfLetters(VM *vm, const uint32_t *letters, uint32_t length)
{
    bool is8Bit = true;
    void *to;
    for (uint32_t i = 0; i < length; i++)
        is8Bit &= letters[i] <= 0xff;
    StringImpl *impl = StringImpl_tryCreateUninitialized(length, is8Bit, &to);
    if (!impl)
        return NULL;
    for (uint32_t i = 0; i < length; i++)
        if (is8Bit)
            ((uint8_t *)to)[i] = (uint8_t)letters[i];
        else
            ((uint16_t *)to)[i] = (uint16_t)letters[i];
    return jsStringFromImpl(vm, impl);
}
static void takeNames(RegExp *r, YarrPattern *p)
{
    if (!p->numberOfNames)
        return;
    r->rareData = zeroedMalloc(sizeof *r->rareData);
    r->rareData->namedGroupToParenIndices = zeroedMalloc(p->numberOfNames * sizeof *p->namedGroupToParenIndices);
    r->rareData->numberOfNames = p->numberOfNames;
    r->rareData->numDuplicateNamedCaptureGroups = p->numDuplicateNamedCaptureGroups;
    for (uint32_t i = 0; i < p->numberOfNames; i++) {
        const struct YarrNamedGroup *from = &p->namedGroupToParenIndices[i];
        uint32_t *indices = zeroedMalloc(from->count * sizeof *indices);
        memcpy(indices, from->parenIndices, from->count * sizeof *indices);
        r->rareData->namedGroupToParenIndices[i] = (struct YarrNamedGroup){ from->name, from->count, indices };
    }
    p->numberOfNames = 0;
}

RegExp *RegExp_create(JSGlobalObject *ctx, JSString *pattern, uint8_t flags, bool isLiteral)
{
    VM *vm = ctx->rt;
    StringImpl *letters = JSString_value(ctx, pattern);
    if (!letters)
        return NULL;
    RegExp *r = RegExpCache_lookup(vm, letters, flags);
    if (r) {
        r->isComingFromLiteral |= isLiteral;
        return r;
    }
    RegExpCache *c = cacheOf(vm);
    r = LocalAllocator_allocate(vm, &c->space.localAllocator, c->space.localAllocator.freeList.cellSize, AllocationFailureMode_Assert);
    memset(r, 0, sizeof *r);
    r->pattern = pattern;
    r->flags = flags;
    r->state = RegExp_NotCompiled;
    r->isComingFromLiteral = isLiteral;
    JSCell_initialize(&r->cell, c->structure);
    Arena arena;
    Arena_begin(&arena);
    YarrPattern p;
    YarrErrorCode error = readPattern(ctx, r, &arena, &p, IncludeSubpatterns);
    if (!error) {
        r->numSubpatterns = p.numSubpatterns;
        r->minimumSize = p.body->minimumSize;
        r->specificPattern = p.specificPattern;
        r->offsetVectorSize = (p.numSubpatterns + 1) * 2 + p.numDuplicateNamedCaptureGroups;
        r->ovector = zeroedMalloc(r->offsetVectorSize * sizeof *r->ovector);
        takeNames(r, &p);
        if (p.specificPattern == Specific_Atom && !(flags & (YarrFlag_IgnoreCase | YarrFlag_Sticky))) {
            r->atom = textOfLetters(vm, p.atom.letters, p.atom.length);
            Heap_writeBarrierOwner(vm, &r->cell);
        }
        r->hasMetadata = true;
        YarrPattern_end(ctx, &p);
    } else {
        r->state = RegExp_ParseError;
        r->constructionErrorCode = error;
    }
    Arena_end(&arena);
    if (error) {
        throwYarrError(ctx, error);
        return NULL;
    }
    Heap_reportExtraMemoryAllocated(vm, &r->cell, r->offsetVectorSize * sizeof(int32_t));
    Lock_lock(&c->lock);
    if ((c->count + 1) * 4 > c->capacity * 3)
        rebuild(c, c->capacity ? c->capacity * 2 : 64, false);
    insert(c, r, hashOf(letters, flags));
    Lock_unlock(&c->lock);
    return JSCell_finishCreation(vm, r);
}

static bool compileBytecode(JSGlobalObject *ctx, RegExp *r, bool isBesideCode)
{
    Arena arena;
    Arena_begin(&arena);
    YarrPattern p;
    YarrErrorCode error = readPattern(ctx, r, &arena, &p, IncludeSubpatterns);
    BytecodePattern *made = NULL;
    if (!error) {
        made = Yarr_byteCompileWith(ctx->rt, ctx->rt->fields.softStackLimit, &p, &error);
        YarrPattern_end(ctx, &p);
    }
    Arena_end(&arena);
    if (!made) {
        throwYarrError(ctx, error);
        return false;
    }
    Lock_lock(&r->lock);
    r->bytecode = made;
    if (!isBesideCode)
        r->state = RegExp_ByteCode;
    Lock_unlock(&r->lock);
    return true;
}
static const ExecutableMemoryHandle *codeFor(const RegExp *r, YarrCharSize size, bool withGroups) { return r->jitCode ? withGroups ? r->jitCode->code[size] : r->jitCode->matchOnly[size] : NULL; }
static bool compile(JSGlobalObject *ctx, RegExp *r, const void *sample, uint32_t length, YarrCharSize size, bool withGroups)
{
    VM *vm = ctx->rt;
    if (r->state == RegExp_NotCompiled && !r->isComingFromLiteral)
        addToStrongCache(vm, r);
    if (!Yarr_jitCompile || !Options.useJIT || !Options.useRegExpJIT)
        return compileBytecode(ctx, r, false);
    Arena arena;
    Arena_begin(&arena);
    YarrPattern p;
    YarrExecutionMode mode = withGroups ? IncludeSubpatterns : MatchOnly;
    YarrErrorCode error = readPattern(ctx, r, &arena, &p, mode);
    if (error) {
        Arena_end(&arena);
        throwYarrError(ctx, error);
        return false;
    }
    Lock_lock(&r->lock);
    if (!r->jitCode) {
        r->jitCode = zeroedMalloc(sizeof *r->jitCode);
        r->jitCode->regExp = r;
    }
    Yarr_jitCompile(vm, &p, size, sample, length, r->jitCode, mode);
    const ExecutableMemoryHandle *made = codeFor(r, size, withGroups);
    if (made)
        r->state = RegExp_JITCode;
    if (made && !withGroups && size == Char8)
        r->directMatchOnly8BitJITCode = made->start;
    Lock_unlock(&r->lock);
    YarrPattern_end(ctx, &p);
    Arena_end(&arena);
    return made || compileBytecode(ctx, r, false);
}

static uint64_t findAtom(const void *text, uint32_t length, bool wide, const StringImpl *word, uint32_t start)
{
    const uint32_t n = word->length;
    if (!wide && !StringImpl_is8Bit(word))
        return JSRegExpNoMatch;
    if (!wide) {
        const uint8_t *letters = text, *found = memmem(letters + start, length - start, word->data, n);
        return found ? (uint64_t)(found - letters) : JSRegExpNoMatch;
    }
    const uint16_t *letters = text;
    for (uint32_t i = start; i + n <= length; i++) {
        uint32_t k = 0;
        while (k < n && letters[i + k] == (StringImpl_is8Bit(word) ? ((const uint8_t *)word->data)[k] : ((const uint16_t *)word->data)[k]))
            k++;
        if (k == n)
            return i;
    }
    return JSRegExpNoMatch;
}

static const MatchResult noMatch = { JSRegExpNoMatch, 0 };
JSRegExpResult RegExp_interpret(JSGlobalObject *ctx, const BytecodePattern *bytecode, const void *letters, YarrCharSize size, uint32_t length, uint32_t start, int32_t *ovector, MatchResult *result)
{
    VM *vm = ctx->rt;
    MatchingContextHolder holder = { .vm = vm, .stackLimit = vm->fields.softStackLimit, .matchFrom = MatchFrom_VMThread };
    RegExpCache *c = cacheOf(vm);
    JSGlobalObject *outer = c->realm;
    JSRegExpResult error;
    c->realm = ctx;
    *result = Yarr_interpretWith(&holder, bytecode, letters, size, length, start, ovector, &error);
    c->realm = outer;
    return error;
}
MatchResult RegExp_matchLetters(JSGlobalObject *ctx, RegExp *r, const void *letters, YarrCharSize size, uint32_t length, uint32_t start, int32_t *ovector)
{
    VM *vm = ctx->rt;
    if (start > length || r->minimumSize > length - start)
        return noMatch;
    if (r->atom) {
        const StringImpl *word = JSString_valueInternal(r->atom);
        MatchResult found = { findAtom(letters, length, size == Char16, word, start), 0 };
        if (found.start == JSRegExpNoMatch)
            return noMatch;
        found.end = found.start + word->length;
        if (ovector)
            ovector[0] = (int32_t)found.start, ovector[1] = (int32_t)found.end;
        return found;
    }
    if (r->state == RegExp_NotCompiled || (r->state == RegExp_JITCode && !codeFor(r, size, ovector)))
        if (!compile(ctx, r, letters, length, size, ovector))
            return noMatch;
    if (size == Char16)
        start = Yarr_startOfWholeLetter(letters, length, start, r->flags);
    MatchingContextHolder holder = { .vm = vm, .stackLimit = vm->fields.softStackLimit, .matchFrom = MatchFrom_VMThread };
    MatchResult result = { JSRegExpJITCodeFailure, 0 };
    if (r->state == RegExp_JITCode) {
        const ExecutableMemoryHandle *code = codeFor(r, size, ovector);
        if (code)
            result = ((YarrJITCode *)(uintptr_t)code->start)(letters, start, length, ovector, &holder);
        if (result.start == JSRegExpJITCodeFailure && VMTraps_needHandling(vm, YarrTrapMask)) {
            VMTraps_handleTraps(ctx, vm->fields.topCallFrame);
            if (JS_HasException(ctx))
                return noMatch;
        }
    }
    if (result.start == JSRegExpJITCodeFailure) {
        if (!r->bytecode && !compileBytecode(ctx, r, true))
            return noMatch;
        const JSRegExpResult error = RegExp_interpret(ctx, r->bytecode, letters, size, length, start, ovector, &result);
        if (error) {
            if (error != JSRegExpResult_ErrorInternal)
                JS_ThrowOutOfMemory(ctx);
            return noMatch;
        }
    }
    ensureStillAlive(r);
    return result;
}
static MatchResult matchWith(JSGlobalObject *ctx, RegExp *r, JSString *flat, uint32_t start, int32_t *ovector)
{
    const StringImpl *text = JSString_valueInternal(flat);
    MatchResult result = RegExp_matchLetters(ctx, r, text->data, StringImpl_is8Bit(text) ? Char8 : Char16, text->length, start, ovector);
    ensureStillAlive(flat);
    return result;
}
MatchResult RegExp_match(JSGlobalObject *ctx, RegExp *r, JSString *flat, uint32_t start) { return matchWith(ctx, r, flat, start, NULL); }
MatchResult RegExp_matchWithGroups(JSGlobalObject *ctx, RegExp *r, JSString *flat, uint32_t start, int32_t *ovector) { return matchWith(ctx, r, flat, start, ovector); }

bool RegExp_matchLettersConcurrently(VM *vm, RegExp *r, const StringImpl *text, uint32_t start, int32_t *ovector, MatchResult *result)
{
    const YarrCharSize size = StringImpl_is8Bit(text) ? Char8 : Char16;
    MatchingContextHolder holder = { .vm = vm, .stackLimit = (char *)__builtin_frame_address(0) - (128 << 10), .matchFrom = MatchFrom_CompilerThread };
    *result = noMatch;
    if (start > text->length || r->minimumSize > text->length - start)
        return true;
    if (r->atom) {
        const StringImpl *word = JSString_valueInternal(r->atom);
        const uint64_t found = findAtom(text->data, text->length, size == Char16, word, start);
        if (found != JSRegExpNoMatch)
            *result = (MatchResult){ found, found + word->length };
        if (found != JSRegExpNoMatch && ovector)
            ovector[0] = (int32_t)found, ovector[1] = (int32_t)(found + word->length);
        return true;
    }
    if (size == Char16)
        start = Yarr_startOfWholeLetter(text->data, text->length, start, r->flags);
    bool answered = false;
    Lock_lock(&r->lock);
    const ExecutableMemoryHandle *code = r->state == RegExp_JITCode ? codeFor(r, size, ovector) : NULL;
    if (code) {
        *result = ((YarrJITCode *)(uintptr_t)code->start)(text->data, start, text->length, ovector, &holder);
        answered = result->start != JSRegExpJITCodeFailure;
    } else if (r->state == RegExp_ByteCode && r->bytecode) {
        JSRegExpResult error;
        holder.vm = NULL;
        *result = Yarr_interpretWith(&holder, r->bytecode, text->data, size, text->length, start, ovector, &error);
        answered = !error;
    }
    Lock_unlock(&r->lock);
    return answered;
}
bool RegExp_matchConcurrently(VM *vm, RegExp *r, const JSString *flat, uint32_t start, MatchResult *result) { return RegExp_matchLettersConcurrently(vm, r, JSString_valueInternal(flat), start, NULL, result); }

void *Yarr_allocateNative(VM *vm, size_t size) { return vm ? js_malloc_rt(vm, size) : malloc(size); }
void Yarr_freeNative(VM *vm, void *data)
{
    if (vm) js_free_rt(vm, data);
    else free(data);
}
bool Yarr_serveStop(VM *vm) { return vm && vm->regExpCache->realm && RegExp_askHost(vm->regExpCache->realm); }
bool Yarr_isInterrupted(JSGlobalObject *ctx) { return RegExp_askHost(ctx); }
JSAtom Yarr_newAtom(JSGlobalObject *ctx, const uint32_t *letters, uint32_t length)
{
    uint16_t small[64], *units = 2 * length <= 64 ? small : malloc(4 * (size_t)length);
    uint32_t n = 0;
    if (!units)
        return JS_ATOM_NULL;
    for (uint32_t i = 0; i < length; i++) {
        uint32_t c = letters[i];
        if (c > 0xffff)
            units[n++] = (uint16_t)(0xd7c0 + (c >> 10)), c = 0xdc00 | (c & 0x3ff);
        units[n++] = (uint16_t)c;
    }
    JSValue text = JS_NewStringUTF16(ctx, units, n);
    if (units != small)
        free(units);
    JSAtom atom = JS_IsException(text) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    return atom;
}
void Yarr_freeAtom(JSGlobalObject *ctx, JSAtom atom) { JS_FreeAtom(ctx, atom); }
