#include <stdio.h>
#include "JSObjectProperties.c"
#include "PropertyTable.c"
#include <assert.h>

static unsigned refs[5];

JSAtom JS_DupAtomRT(VM *vm, JSAtom name)
{
    assert(!vm && name < 5);
    refs[name]++;
    return name;
}

void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes)
{
    assert(!vm && owner && bytes);
}

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    fprintf(stderr, "%s\n", what);
    abort();
}

int main(void)
{
    PropertyTable source = { 0 }, ordered = { 0 };
    allocateIndexVector(&source, false, 4);
    allocateIndexVector(&ordered, true, 4);
    reinsert(&source, (PropertyTableEntry){ 2, 0, ReadOnly });
    reinsert(&source, (PropertyTableEntry){ 3, 1, DontEnum });
    reinsert(&source, (PropertyTableEntry){ 1, 300, DontDelete });
    reinsert(&source, (PropertyTableEntry){ 4, 2, 0 });
    PropertyTable_addDeletedOffset(&source, 3);
    StaticOrder order = { NULL, &source, &ordered };
    appendStaticKey(&order, 1, NULL);
    appendStaticKey(&order, 2, NULL);
    appendRemainingKeys(&order);
    assert(PropertyTable_size(&ordered) == 4);
    for (JSAtom name = 1; name <= 4; name++) {
        PropertyTableEntry entry = PropertyTable_entryAt(&ordered, name - 1);
        uint8_t attributes;
        assert(entry.key == name && refs[name] == 1);
        assert(PropertyTable_get(&source, name, &attributes) == entry.offset);
        assert(attributes == entry.attributes);
    }
    assert(PropertyTable_nextOffset(&ordered, 0) == 3);
    free(source.deletedOffsets);
    free(ordered.deletedOffsets);
    free(indexOf(&source));
    free(indexOf(&ordered));
}
