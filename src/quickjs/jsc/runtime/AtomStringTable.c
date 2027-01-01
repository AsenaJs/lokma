/// The names of a runtime: JavaScriptCore's AtomStringTable (by letters; LGPL, not opened, written from our own description) and the numbers of quickjs-ng (JSAtom) in one place. Symbols and
/// their registry after WTF's SymbolImpl.cpp and SymbolRegistry.h (BSD).
#include "StringImpl.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

enum {
    BuiltinAtom_none,
#define DEF(name, text) BuiltinAtom_##name,
#include "quickjs-atom.h"
#undef DEF
    BuiltinAtom_end
};
static const char *const builtinTexts[BuiltinAtom_end] = {
    "",
#define DEF(name, text) text,
#include "quickjs-atom.h"
#undef DEF
};
/// As in the enum of quickjs.c, whose first is JS_ATOM_NULL.
_Static_assert(BuiltinAtom_null == 1, "the numbers are those of quickjs.c");

/// One for all runtimes of the process. `builtins[i]`: the letters of name i. The description of a symbol is `described[i]`.
static StringImpl builtins[BuiltinAtom_end], described[BuiltinAtom_end];
static pthread_once_t builtinsOnce = PTHREAD_ONCE_INIT;
static bool isBuiltinSymbol(uint32_t i) { return i == BuiltinAtom_Private_brand || i >= BuiltinAtom_Symbol_toPrimitive; }

static uint32_t mixSymbolHash(uint32_t seed)
{
    uint32_t h = seed * 0x9e3779b1U;
    h = (h ^ h >> 15) * 0x85ebca6bU;
    h = (h ^ h >> 13) & StringImpl_hashMask;
    return h ? h : 1;
}

static StringImpl staticImpl(const char *text, uint32_t flags, JSAtom atom, void *owner)
{
    StringView v = { text, (uint32_t)strlen(text), true };
    uint32_t hash = flags & StringImpl_flagIsSymbol ? mixSymbolHash(atom) : StringView_hash(v);
    return (StringImpl){ StringImpl_refCountIncrement | StringImpl_refCountFlagIsStatic, v.length, text, hash << StringImpl_flagCount | flags | StringImpl_flagIs8Bit, atom, owner };
}

static void makeBuiltins(void)
{
    for (uint32_t i = 1; i < BuiltinAtom_end; i++) {
        if (isBuiltinSymbol(i)) {
            described[i] = staticImpl(builtinTexts[i], StringImpl_BufferExternal, 0, NULL);
            builtins[i] = staticImpl(builtinTexts[i], StringImpl_BufferSubstring | StringImpl_flagIsSymbol | (i == BuiltinAtom_Private_brand ? StringImpl_flagIsPrivate : 0), i, &described[i]);
        } else {
            builtins[i] = staticImpl(builtinTexts[i], StringImpl_BufferExternal | StringImpl_flagIsAtom, i, NULL);
        }
    }
}

extern uint32_t StringView_hashFull(StringView v);

static uint32_t tableHome(StringView letters, uint32_t hash, uint32_t mask)
{
    return (mask <= StringImpl_hashMask ? hash : StringView_hashFull(letters)) & mask;
}

static uint32_t placeOf(StringImpl *const *table, uint32_t mask, StringView letters, uint32_t hash)
{
    uint32_t i = tableHome(letters, hash, mask);
    while (table[i] && !((__atomic_load_n(&table[i]->hashAndFlags, __ATOMIC_RELAXED) >> StringImpl_flagCount) == hash && StringView_equal(StringImpl_view(table[i]), letters)))
        i = (i + 1) & mask;
    return i;
}

/// Room for one more; at most half of the places are taken.
static bool reserveOne(StringImpl ***table, uint32_t *mask, uint32_t count)
{
    uint32_t size = *table ? *mask + 1 : 0;
    if ((count + 1) * 2 <= size)
        return true;
    if (size >= (UINT32_C(1) << 31))
        return false;
    uint32_t newSize = size ? size * 2 : 16;
    StringImpl **bigger = calloc(newSize, sizeof *bigger);
    if (!bigger)
        return false;
    for (uint32_t i = 0; i < size; i++) {
        StringImpl *s = (*table)[i];
        if (!s)
            continue;
        uint32_t to = tableHome(StringImpl_view(s), StringImpl_hash(s), newSize - 1);
        while (bigger[to])
            to = (to + 1) & (newSize - 1);
        bigger[to] = s;
    }
    free(*table);
    *table = bigger;
    *mask = newSize - 1;
    return true;
}

/// Takes out what stands at `hole` and closes the gap.
static void removeAt(StringImpl **table, uint32_t mask, uint32_t hole)
{
    for (uint32_t i = (hole + 1) & mask; table[i]; i = (i + 1) & mask) {
        uint32_t home = tableHome(StringImpl_view(table[i]), StringImpl_hash(table[i]), mask);
        if (((i - home) & mask) >= ((i - hole) & mask)) {
            table[hole] = table[i];
            hole = i;
        }
    }
    table[hole] = NULL;
}

/// The hash of a registered symbol is that of its key, so that the registry finds it; other symbols have one of their own.
static uint32_t registryPlace(const AtomStringTable *t, StringView key, uint32_t hash)
{
    return placeOf(t->registry, t->registryMask, key, hash);
}

/// `atoms` with a word in front of it: the array that it took the place of. A compiler thread that asks for the letters of a name may still be reading that one, so it stays until the end of the next collection, as the
/// letters of swapToAtomString() do.
static StringImpl **allocateAtoms(uint32_t capacity, StringImpl **before)
{
    StringImpl **block = malloc((capacity + (size_t)1) * sizeof *block);
    if (!block)
        return NULL;
    block[0] = (StringImpl *)(void *)before;
    return block + 1;
}
static void freeAtoms(StringImpl **atoms)
{
    for (StringImpl **before; atoms; atoms = before) {
        before = (StringImpl **)(void *)atoms[-1];
        free(atoms - 1);
    }
}
void AtomStringTable_freeAtomsOfBefore(AtomStringTable *t)
{
    if (!t->atoms)
        return;
    freeAtoms((StringImpl **)(void *)t->atoms[-1]);
    t->atoms[-1] = NULL;
}

static bool takeNumber(AtomStringTable *t, StringImpl *s)
{
    if (!t->firstFree) {
        uint32_t capacity = t->atomCapacity + t->atomCapacity / 2;
        if (capacity >= UINT32_C(1) << 30)
            return false;
        StringImpl **atoms = allocateAtoms(capacity, t->atoms);
        if (!atoms)
            return false;
        memcpy(atoms, t->atoms, t->atomCapacity * sizeof *atoms);
        for (uint32_t i = t->atomCapacity; i < capacity; i++)
            atoms[i] = (StringImpl *)((uintptr_t)(i + 1 < capacity ? i + 1 : 0) * 2 + 1);
        __atomic_store_n(&t->atoms, atoms, __ATOMIC_RELEASE);
        t->firstFree = t->atomCapacity;
        t->atomCapacity = capacity;
    }
    uint32_t i = t->firstFree;
    t->firstFree = (uint32_t)((uintptr_t)t->atoms[i] >> 1);
    t->atoms[i] = s;
    t->atomCount++;
    s->atom = i;
    return true;
}

static void giveNumberBack(AtomStringTable *t, JSAtom i)
{
    t->atoms[i] = (StringImpl *)((uintptr_t)t->firstFree * 2 + 1);
    t->firstFree = i;
    t->atomCount--;
}

/// 0 for a text that is no index up to 2^31 - 1.
static JSAtom parseIndex(StringView v)
{
    if (!v.length || v.length > 10)
        return 0;
    uint64_t n = 0;
    for (uint32_t i = 0; i < v.length; i++) {
        uint32_t digit = (uint32_t)StringView_at(v, i) - '0';
        if (digit > 9 || (!i && !digit && v.length > 1))
            return 0;
        n = n * 10 + digit;
    }
    return n < JSAtom_tagInt ? (JSAtom)n | JSAtom_tagInt : 0;
}

bool AtomStringTable_initialize(AtomStringTable *t)
{
    pthread_once(&builtinsOnce, makeBuiltins);
    *t = (AtomStringTable){ .atomCapacity = BuiltinAtom_end + BuiltinAtom_end / 4 };
    uint32_t size = 16;
    while (size < BuiltinAtom_end * 2 + 2)
        size *= 2;
    t->table = calloc(size, sizeof *t->table);
    t->atoms = allocateAtoms(t->atomCapacity, NULL);
    if (!t->table || !t->atoms) {
        AtomStringTable_end(t);
        return false;
    }
    t->tableMask = size - 1;
    t->atoms[0] = (StringImpl *)1;
    for (uint32_t i = 1; i < BuiltinAtom_end; i++) {
        t->atoms[i] = &builtins[i];
        if (isBuiltinSymbol(i))
            continue;
        t->table[placeOf(t->table, t->tableMask, StringImpl_view(&builtins[i]), StringImpl_hash(&builtins[i]))] = &builtins[i];
        t->count++;
    }
    for (uint32_t i = BuiltinAtom_end; i < t->atomCapacity; i++)
        t->atoms[i] = (StringImpl *)((uintptr_t)(i + 1 < t->atomCapacity ? i + 1 : 0) * 2 + 1);
    t->firstFree = BuiltinAtom_end;
    t->emptyString = &builtins[BuiltinAtom_empty_string];
    t->propertyNames = (CommonIdentifiers){ BuiltinAtom___proto__, BuiltinAtom_then, BuiltinAtom_toString, BuiltinAtom_valueOf, BuiltinAtom_Symbol_toStringTag, BuiltinAtom_Symbol_toPrimitive,
        BuiltinAtom_toJSON, 0 };
    StringImpl *polyProto = SymbolImpl_create(NULL, t, NULL, true);
    if (!polyProto) {
        AtomStringTable_end(t);
        return false;
    }
    t->propertyNames.polyProtoPrivateName = polyProto->atom;
    return true;
}

void AtomStringTable_end(AtomStringTable *t)
{
    JSAtom polyProto = t->propertyNames.polyProtoPrivateName;
    if (polyProto)
        free(t->atoms[polyProto]);
    free(t->table);
    freeAtoms(t->atoms);
    free(t->registry);
    *t = (AtomStringTable){ 0 };
}

static StringImpl *addNewAt(AtomStringTable *t, StringImpl *s, uint32_t place)
{
    JSAtom index = parseIndex(StringImpl_view(s));
    if (index)
        s->atom = index;
    else if (!takeNumber(t, s))
        return NULL;
    t->table[place] = s;
    t->count++;
    __atomic_fetch_or(&s->hashAndFlags, StringImpl_flagIsAtom, __ATOMIC_RELEASE);
    return s;
}

static StringImpl *addMiss(AtomStringTable *t, StringView letters, uint32_t hash, uint32_t place)
{
    uint32_t mask = t->tableMask;
    if (!reserveOne(&t->table, &t->tableMask, t->count))
        return NULL;
    StringImpl *s = letters.is8Bit ? StringImpl_create8(letters.data, letters.length) : StringImpl_create8BitIfPossible(letters.data, letters.length);
    if (!s)
        return NULL;
    s->hashAndFlags |= hash << StringImpl_flagCount;
    if (t->tableMask != mask)
        place = placeOf(t->table, t->tableMask, StringImpl_view(s), hash);
    if (addNewAt(t, s, place))
        return s;
    free(s);
    return NULL;
}

StringImpl *AtomStringImpl_lookUpWithHash(const AtomStringTable *t, StringView letters, uint32_t hash)
{
    return t->table[placeOf(t->table, t->tableMask, letters, hash)];
}

StringImpl *AtomStringImpl_lookUp(const AtomStringTable *t, StringView letters)
{
    return AtomStringImpl_lookUpWithHash(t, letters, StringView_hash(letters));
}

StringImpl *AtomStringImpl_addWithHash(AtomStringTable *t, StringView letters, uint32_t hash)
{
    uint32_t place = placeOf(t->table, t->tableMask, letters, hash);
    StringImpl *s = t->table[place];
    if (s)
        return StringImpl_ref(s);
    return addMiss(t, letters, hash, place);
}

StringImpl *AtomStringImpl_add(AtomStringTable *t, StringView letters)
{
    return AtomStringImpl_addWithHash(t, letters, StringView_hash(letters));
}

StringImpl *AtomStringImpl_addImplWithHash(VM *vm, AtomStringTable *t, StringImpl *s, uint32_t hash)
{
    if (StringImpl_isAtom(s))
        return s;
    uint32_t place = placeOf(t->table, t->tableMask, StringImpl_view(s), hash);
    StringImpl *known = t->table[place];
    if (known) {
        StringImpl_ref(known);
    } else if (StringImpl_isStatic(s) || StringImpl_isSymbol(s) || (__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_bufferOwnershipMask) == StringImpl_BufferSubstring) {
        known = addMiss(t, StringImpl_view(s), hash, place);
    } else {
        if (!(__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) >> StringImpl_flagCount))
            __atomic_fetch_or(&s->hashAndFlags, hash << StringImpl_flagCount, __ATOMIC_RELAXED);
        uint32_t mask = t->tableMask;
        if (reserveOne(&t->table, &t->tableMask, t->count)) {
            if (t->tableMask != mask)
                place = placeOf(t->table, t->tableMask, StringImpl_view(s), hash);
            if (addNewAt(t, s, place))
                return s;
        }
    }
    StringImpl_deref(vm, s);
    return known;
}

StringImpl *AtomStringImpl_addImpl(VM *vm, AtomStringTable *t, StringImpl *s)
{
    if (StringImpl_isAtom(s))
        return s;
    uint32_t hash = StringImpl_isSymbol(s) ? StringView_hash(StringImpl_view(s)) : StringImpl_hash(s);
    return AtomStringImpl_addImplWithHash(vm, t, s, hash);
}

void AtomStringTable_remove(AtomStringTable *t, StringImpl *s)
{
    uint32_t flags = __atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED);
    uint32_t hash = flags >> StringImpl_flagCount;
    if (StringImpl_isSymbol(s)) {
        if (flags & StringImpl_flagIsRegistered) {
            uint32_t place = registryPlace(t, StringImpl_view(s), hash);
            if (t->registry[place] == s) {
                removeAt(t->registry, t->registryMask, place);
                t->registryCount--;
            }
        }
        giveNumberBack(t, s->atom);
        return;
    }
    removeAt(t->table, t->tableMask, placeOf(t->table, t->tableMask, StringImpl_view(s), hash));
    t->count--;
    if (!JSAtom_isInt(s->atom))
        giveNumberBack(t, s->atom);
}

StringImpl *SymbolImpl_create(VM *vm, AtomStringTable *t, StringImpl *description, bool isPrivate)
{
    (void)vm;
    StringImpl *s = malloc(sizeof *s);
    if (!s)
        return NULL;
    StringView v = description ? StringImpl_view(description) : (StringView){ "", 0, true };
    *s = (StringImpl){ StringImpl_refCountIncrement, v.length, v.data,
        StringImpl_BufferSubstring | StringImpl_flagIsSymbol | (v.is8Bit ? StringImpl_flagIs8Bit : 0) | (isPrivate ? StringImpl_flagIsPrivate : 0), 0,
        description };
    if (!takeNumber(t, s)) {
        free(s);
        return NULL;
    }
    s->hashAndFlags |= mixSymbolHash(s->atom ^ (uint32_t)((uintptr_t)s >> 4)) << StringImpl_flagCount;
    if (description)
        StringImpl_ref(description);
    return s;
}

StringImpl *SymbolRegistry_symbolForKey(VM *vm, AtomStringTable *t, StringImpl *key)
{
    StringView view = StringImpl_view(key);
    uint32_t hash = StringImpl_isSymbol(key) ? StringView_hash(view) : StringImpl_hash(key);
    uint32_t place = 0;
    bool hadRegistry = t->registry != NULL;
    if (hadRegistry) {
        place = registryPlace(t, view, hash);
        if (t->registry[place])
            return StringImpl_ref(t->registry[place]);
    }
    uint32_t mask = t->registryMask;
    if (!reserveOne(&t->registry, &t->registryMask, t->registryCount))
        return NULL;
    if (!hadRegistry || t->registryMask != mask)
        place = registryPlace(t, view, hash);
    StringImpl *s = SymbolImpl_create(vm, t, key, false);
    if (!s)
        return NULL;
    s->hashAndFlags = hash << StringImpl_flagCount | (s->hashAndFlags & (StringImpl_flagIs8Bit | StringImpl_bufferOwnershipMask)) | StringImpl_flagIsSymbol | StringImpl_flagIsRegistered;
    t->registry[place] = s;
    t->registryCount++;
    return s;
}

/// Any thread may ask, for a name that somebody holds.
StringImpl *JSAtom_impl(VM *vm, JSAtom name) { return JSAtom_isInt(name) || !name ? NULL : __atomic_load_n(&VM_atomStringTable(vm)->atoms, __ATOMIC_ACQUIRE)[name]; }

StringImpl *JSAtom_string(VM *vm, JSAtom name)
{
    if (JSAtom_isInt(name)) {
        char digits[12];
        int length = snprintf(digits, sizeof digits, "%u", name & ~JSAtom_tagInt);
        return StringImpl_create8((const Latin1Character *)digits, (uint32_t)length);
    }
    StringImpl *s = JSAtom_impl(vm, name);
    if (s && StringImpl_isSymbol(s))
        s = s->owner;
    return s ? StringImpl_ref(s) : NULL;
}

JSAtom StringImpl_toAtom(VM *vm, StringImpl *s)
{
    if (StringImpl_isSymbol(s))
        return JS_DupAtomRT(vm, s->atom);
    JSAtom index = StringImpl_isAtom(s) ? 0 : parseIndex(StringImpl_view(s));
    if (index)
        return index;
    StringImpl *name = AtomStringImpl_addImpl(vm, VM_atomStringTable(vm), StringImpl_ref(s));
    if (!name)
        return 0;
    JSAtom atom = name->atom;
    if (JSAtom_isInt(atom))
        StringImpl_deref(vm, name);
    return atom;
}

JSAtom StringView_toAtom(VM *vm, StringView v)
{
    JSAtom index = parseIndex(v);
    if (index)
        return index;
    StringImpl *name = AtomStringImpl_add(VM_atomStringTable(vm), v);
    return name ? name->atom : 0;
}

JSAtom JS_DupAtomRT(VM *vm, JSAtom name)
{
    StringImpl *s = JSAtom_impl(vm, name);
    if (s)
        StringImpl_ref(s);
    return name;
}

void JS_FreeAtomRT(VM *vm, JSAtom name)
{
    StringImpl *s = JSAtom_impl(vm, name);
    if (s)
        StringImpl_deref(vm, s);
}

bool JSAtom_isSymbol(VM *vm, JSAtom name)
{
    StringImpl *s = JSAtom_impl(vm, name);
    return s && StringImpl_isSymbol(s);
}

bool JSAtom_isPrivateName(VM *vm, JSAtom name)
{
    StringImpl *s = JSAtom_impl(vm, name);
    return s && (__atomic_load_n(&s->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsPrivate);
}

const CommonIdentifiers *VM_propertyNames(VM *vm) { return &VM_atomStringTable(vm)->propertyNames; }

bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name)
{
    StringImpl *s = JSAtom_impl(vm, name);
    return JSAtom_isInt(name) || (s && !StringImpl_isSymbol(s) && StringView_isCanonicalNumericIndexString(StringImpl_view(s)));
}
