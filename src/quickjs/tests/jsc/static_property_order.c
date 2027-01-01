#include <stdio.h>
#include "JSObjectProperties.c"
#include "PropertyTable.c"
#include <assert.h>

struct JSRuntime {
    const PropertyTable *source, *ordered;
    Lock sourceLock, orderedLock;
    unsigned refs[5];
    size_t allocated;
};

Lock *VM_propertyTableMetadataLock(VM *vm, const PropertyTable *table)
{
    assert(table == vm->source || table == vm->ordered);
    return table == vm->source ? &vm->sourceLock : &vm->orderedLock;
}

JSAtom JS_DupAtomRT(VM *vm, JSAtom name)
{
    assert(name < 5);
    vm->refs[name]++;
    return name;
}

void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes)
{
    assert(owner == &vm->source->cell || owner == &vm->ordered->cell);
    vm->allocated += bytes;
}

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    fprintf(stderr, "%s\n", what);
    abort();
}

int main(void)
{
    PropertyTable source = { 0 }, ordered = { 0 };
    PropertyTable_allocateIndexVector(&source, false, 4);
    PropertyTable_allocateIndexVector(&ordered, true, 4);
    PropertyTable_reinsert(&source, (PropertyTableEntry){ 2, 0, ReadOnly });
    PropertyTable_reinsert(&source, (PropertyTableEntry){ 3, 1, DontEnum });
    PropertyTable_reinsert(&source, (PropertyTableEntry){ 1, 300, DontDelete });
    PropertyTable_reinsert(&source, (PropertyTableEntry){ 4, 2, 0 });
    VM vm = { .source = &source, .ordered = &ordered };
    PropertyTable_addDeletedOffset(&vm, &source, 3);
    StaticOrder order = { &vm, &source, &ordered };
    NamedProperties_appendStaticKey(&order, 1, NULL);
    NamedProperties_appendStaticKey(&order, 2, NULL);
    NamedProperties_appendRemainingKeys(&order);
    assert(PropertyTable_size(&ordered) == 4);
    for (JSAtom name = 1; name <= 4; name++) {
        PropertyTableEntry entry = PropertyTable_entryAt(&ordered, name - 1);
        uint8_t attributes;
        assert(entry.key == name && vm.refs[name] == 1);
        assert(PropertyTable_get(&source, name, &attributes) == entry.offset);
        assert(attributes == entry.attributes);
    }
    assert(vm.allocated >= (source.deletedOffsetCapacity + ordered.deletedOffsetCapacity) * sizeof(PropertyOffset));
    assert(PropertyTable_nextOffset(&ordered, 0) == 3);
    free(source.deletedOffsets);
    free(ordered.deletedOffsets);
    free(PropertyTable_indexOf(&source));
    free(PropertyTable_indexOf(&ordered));
}
