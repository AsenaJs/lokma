/// After runtime/Symbol.h and Symbol.cpp (BSD): cells of symbols, their description and the registry of Symbol.for().
///
/// A symbol and its description are two things: the letters of a symbol refer to those of its description (SymbolImpl), and a text that is handed out has these, never the symbol's own.
#include "JSString.h"
#include <stdlib.h>

static void reconcile(VM *vm, WeakGCHashTable *table)
{
    (void)table;
    VMTexts *t = VM_texts(vm);
    for (uint32_t i = 0; i < t->symbolCellCapacity; i++)
        if (t->symbolCells[i] && !Heap_isMarked(t->symbolCells[i]))
            t->symbolCells[i] = NULL;
}

bool SymbolCells_initialize(VM *vm, VMTexts *t)
{
    t->symbolTable.reconcile = reconcile;
    Heap_registerWeakGCHashTable(vm, &t->symbolTable);
    return true;
}

Symbol *Symbol_createFromImpl(VM *vm, StringImpl *impl)
{
    VMTexts *t = VM_texts(vm);
    if (impl->atom >= t->symbolCellCapacity) {
        uint32_t capacity = t->names.atomCapacity;
        Symbol **bigger = realloc(t->symbolCells, capacity * sizeof *bigger);
        if (!bigger)
            return NULL;
        memset(bigger + t->symbolCellCapacity, 0, (capacity - t->symbolCellCapacity) * sizeof *bigger);
        t->symbolCells = bigger;
        t->symbolCellCapacity = capacity;
    }
    if (t->symbolCells[impl->atom])
        return t->symbolCells[impl->atom];
    Symbol *s = LocalAllocator_allocate(vm, &t->symbolSpace.localAllocator, sizeof(Symbol), AllocationFailureMode_Assert);
    *s = (Symbol){ t->symbolHead, StringImpl_ref(impl), NULL, NULL };
    t->symbolCells[impl->atom] = s;
    return JSCell_finishCreation(vm, s);
}

static Symbol *takeImpl(JSGlobalObject *ctx, StringImpl *impl)
{
    VM *vm = JS_GetRuntime(ctx);
    Symbol *s = impl ? Symbol_createFromImpl(vm, impl) : NULL;
    if (impl)
        StringImpl_deref(vm, impl);
    if (!s)
        JS_ThrowOutOfMemory(ctx);
    return s;
}

Symbol *Symbol_create(JSGlobalObject *ctx, JSString *description)
{
    VM *vm = JS_GetRuntime(ctx);
    StringImpl *letters = description ? JSString_value(ctx, description) : NULL;
    if (description && !letters)
        return NULL;
    return takeImpl(ctx, SymbolImpl_create(vm, VM_atomStringTable(vm), letters, false));
}

Symbol *Symbol_for(JSGlobalObject *ctx, JSString *key)
{
    VM *vm = JS_GetRuntime(ctx);
    StringImpl *letters = JSString_value(ctx, key);
    return letters ? takeImpl(ctx, SymbolRegistry_symbolForKey(vm, VM_atomStringTable(vm), letters)) : NULL;
}

JSString *Symbol_description(JSGlobalObject *ctx, Symbol *symbol)
{
    VM *vm = JS_GetRuntime(ctx);
    StringImpl *letters = symbol->symbolImpl->owner;
    if (!symbol->description && letters) {
        JSString *s = jsStringFromImpl(vm, StringImpl_ref(letters));
        symbol->description = s;
        Heap_writeBarrier(vm, &symbol->cell, JSValue_fromCell(s));
    }
    return symbol->description;
}

JSString *Symbol_keyFor(JSGlobalObject *ctx, Symbol *symbol)
{
    return (__atomic_load_n(&symbol->symbolImpl->hashAndFlags, __ATOMIC_RELAXED) & StringImpl_flagIsRegistered) ? Symbol_description(ctx, symbol) : NULL;
}

JSString *Symbol_descriptiveString(JSGlobalObject *ctx, Symbol *symbol)
{
    VM *vm = JS_GetRuntime(ctx);
    if (!symbol->string) {
        const StringImpl *description = symbol->symbolImpl->owner;
        uint32_t descriptionLength = description ? description->length : 0;
        if (descriptionLength > JSString_MaxLength - 8) {
            JSString_throwTooLong(ctx);
            return NULL;
        }
        bool is8Bit = !descriptionLength || StringImpl_is8Bit(description);
        void *letters;
        StringImpl *impl = StringImpl_tryCreateUninitialized(descriptionLength + 8, is8Bit, &letters);
        if (!impl) {
            JS_ThrowOutOfMemory(ctx);
            return NULL;
        }
        if (is8Bit) {
            Latin1Character *to = letters;
            memcpy(to, "Symbol(", 7);
            if (descriptionLength)
                memcpy(to + 7, description->data, descriptionLength);
            to[7 + descriptionLength] = ')';
        } else {
            uint16_t *to = letters;
            StringView_getCharacters16((StringView){ "Symbol(", 7, true }, to);
            memcpy(to + 7, description->data, (size_t)descriptionLength * 2);
            to[7 + descriptionLength] = ')';
        }
        JSString *whole = JSString_create(vm, impl);
        symbol->string = whole;
        Heap_writeBarrier(vm, &symbol->cell, JSValue_fromCell(whole));
    }
    return symbol->string;
}

void Symbol_visitChildren(JSCell *cell, SlotVisitor *v)
{
    const Symbol *s = (const Symbol *)cell;
    size_t cost = StringImpl_costDuringGC(s->symbolImpl);
    if (cost)
        SlotVisitor_reportExtraMemoryVisited(v, cost);
    if (s->description)
        SlotVisitor_appendCell(v, s->description);
    if (s->string)
        SlotVisitor_appendCell(v, s->string);
}

void Symbol_destroy(VM *vm, JSCell *cell) { StringImpl_deref(vm, ((Symbol *)cell)->symbolImpl); }
