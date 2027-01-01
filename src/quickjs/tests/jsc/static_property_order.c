#include <stdio.h>
#include "JSObjectProperties.c"
#include "PropertyTable.c"
#include "PropertySlot.c"
#include <assert.h>

struct JSRuntime {
    const PropertyTable *source, *ordered;
    Lock sourceLock, orderedLock;
    unsigned refs[5];
    size_t allocated;
    VMStructures structures;
};

VMStructures *VM_structures(VM *vm) { return &vm->structures; }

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
    const JSCFunctionListEntry values[2] = { 0 };
    const HashTable table = { .values = values, .numberOfValues = 2 };
    const ClassInfo parent = { .staticPropHashTable = &table };
    const ClassInfo child = { .staticPropHashTable = &table, .parentClass = &parent };
    alignas(blockSize) struct { MarkedBlockHeader header; Structure structure; } block = {
        .header.vm = &vm, .structure.classInfo = &child,
    };
    assert(NamedProperties_canAdd(&block.structure, PutMode_Put));
    block.structure.bitField |= Structure_didPreventExtensions;
    assert(!NamedProperties_canAdd(&block.structure, PutMode_Put));
    assert(NamedProperties_canAdd(&block.structure, PutMode_Define));
    JSAtom names[] = { 1, 2 };
    uint16_t index[4] = { 0 };
    for (uint16_t i = 0; i < 2; i++) {
        uint32_t at = JSAtom_hash(names[i]) & 3;
        while (index[at])
            at = (at + 1) & 3;
        index[at] = i + 1;
    }
    ResolvedTable resolved = { .table = &table, .names = names, .index = index, .mask = 3 };
    StaticTables *tables = newTables(NULL, 4);
    insertTable(tables, &resolved);
    vm.structures.staticTables = tables;
    Structure_forEachStaticEntry(&block.structure, NamedProperties_appendStaticKey, &order);
    vm.structures.staticTables = NULL;
    free(tables);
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
