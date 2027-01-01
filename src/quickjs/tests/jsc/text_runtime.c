#include "VM.h"
#include "JSStringJoiner.h"
#include <assert.h>
#include <stdio.h>

static StringView view(const char *s)
{
    return (StringView){ s, (uint32_t)strlen(s), true };
}

static void checkNames(VM *vm)
{
    AtomStringTable *t = VM_atomStringTable(vm);
    AtomStringTable_freeAtomsOfBefore(t);
    assert(AtomStringTable_initialize(t));
    assert(!JSAtom_string(vm, 0));
    StringImpl *builtin = JSAtom_string(vm, t->propertyNames.toPrimitiveSymbol);
    assert(builtin && StringImpl_isStatic(builtin) && !builtin->atom);
    StringImpl *local = AtomStringImpl_addImpl(vm, t, builtin);
    assert(local && local != builtin && !builtin->atom && !StringImpl_isAtom(builtin));
    assert(JSAtom_impl(vm, local->atom) == local);
    StringImpl_deref(vm, local);
    assert(StringView_toAtom(vm, view("2147483647")) == UINT32_MAX);
    JSAtom large = StringView_toAtom(vm, view("2147483648"));
    assert(large && !JSAtom_isInt(large));
    JS_FreeAtomRT(vm, large);
    JSAtom padded = StringView_toAtom(vm, view("01"));
    assert(padded && !JSAtom_isInt(padded));
    JS_FreeAtomRT(vm, padded);
    uint16_t wide[] = { 'a', 0, 0xe9 };
    Latin1Character narrow[3];
    StringView_getCharacters8((StringView){ wide, 3, false }, narrow);
    assert(!memcmp(narrow, "a\0\xe9", 3));
    StringView key = { "a\0\xe9", 3, true };
    StringImpl *a = AtomStringImpl_add(t, key);
    assert(a && (a->hashAndFlags >> StringImpl_flagCount) == StringView_hash(key));
    StringImpl *b = AtomStringImpl_add(t, (StringView){ wide, 3, false });
    assert(a && a == b && JSAtom_impl(vm, a->atom) == a);
    StringImpl *sym = SymbolRegistry_symbolForKey(vm, t, a);
    StringImpl *same = SymbolRegistry_symbolForKey(vm, t, b);
    assert(sym && sym == same && JSAtom_isSymbol(vm, sym->atom));
    StringImpl *description = JSAtom_string(vm, sym->atom);
    assert(description == a);
    StringImpl_deref(vm, description);
    StringImpl_deref(vm, same);
    StringImpl_deref(vm, sym);
    assert(!t->registryCount);
    StringImpl_deref(vm, a);
    StringImpl_deref(vm, b);
    assert(!AtomStringImpl_lookUp(t, key));

    StringImpl *keys[9], *syms[9];
    char symName[32];
    for (int i = 0; i < 8; ++i) {
        snprintf(symName, sizeof symName, "reg-key-%d", i);
        keys[i] = StringImpl_create8((const Latin1Character *)symName, (uint32_t)strlen(symName));
        assert(!(keys[i]->hashAndFlags >> StringImpl_flagCount));
        syms[i] = SymbolRegistry_symbolForKey(vm, t, keys[i]);
        assert(syms[i] && (keys[i]->hashAndFlags >> StringImpl_flagCount) == StringView_hash(StringImpl_view(keys[i])));
    }
    uint32_t maskAtHalf = t->registryMask;
    assert(maskAtHalf == 15);
    for (int i = 0; i < 8; ++i) {
        StringImpl *hit = SymbolRegistry_symbolForKey(vm, t, keys[i]);
        assert(hit == syms[i] && t->registryMask == maskAtHalf);
        StringImpl_deref(vm, hit);
    }
    keys[8] = StringImpl_create8((const Latin1Character *)"reg-key-8", 9);
    syms[8] = SymbolRegistry_symbolForKey(vm, t, keys[8]);
    assert(syms[8] && t->registryMask == 31);
    for (int i = 0; i < 9; ++i) {
        StringImpl_deref(vm, syms[i]);
        StringImpl_deref(vm, keys[i]);
    }
    assert(!t->registryCount);

    enum { count = 2048 };
    JSAtom atoms[count];
    char name[32];
    uint32_t before = t->atomCount;
    for (int i = 0; i < count; ++i) {
        snprintf(name, sizeof name, "test-name-%d", i);
        atoms[i] = StringView_toAtom(vm, view(name));
        assert(atoms[i]);
    }
    AtomStringTable_freeAtomsOfBefore(t);
    for (int i = 0; i < count; i += 2)
        JS_FreeAtomRT(vm, atoms[i]);
    for (int i = 1; i < count; i += 2) {
        snprintf(name, sizeof name, "test-name-%d", i);
        assert(AtomStringImpl_lookUp(t, view(name)) == JSAtom_impl(vm, atoms[i]));
        JS_FreeAtomRT(vm, atoms[i]);
    }
    assert(t->atomCount == before);
    AtomStringTable_end(t);
}

int main(void)
{
    static VM vm;
    checkNames(&vm);
    uint16_t wide[] = { 0x100, 'x', 0 };
    StringImpl *s = StringImpl_create8BitIfPossible(wide, 3);
    assert(s && !StringImpl_is8Bit(s));
    assert(StringImpl_cost(s) == 6 && !StringImpl_cost(s));
    assert(StringImpl_hash(s) == StringView_hash(StringImpl_view(s)));
    StringImpl_ref(s);
    assert(StringImpl_costDuringGC(s) == 3);
    StringImpl_deref(&vm, s);
    JSString cell = { .fiber = (uintptr_t)s };
    JSString_destroy(&vm, &cell.cell);
    JSStringJoiner joiner;
    JSStringJoiner_begin(&joiner, &vm, view(","));
    for (int i = 0; i < 40; ++i)
        JSStringJoiner_appendEmptyString(&joiner);
    assert(joiner.size == 40 && joiner.stringsCount == 40 && !joiner.hasOverflowed);
    JSStringJoiner_end(&joiner);
    return 0;
}
