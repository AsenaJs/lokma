#include "cache_judge.c"
#include <assert.h>

uintptr_t structureIDBase;
static JSObject live, dead;

bool Heap_isMarked(const void *cell)
{
    assert(cell == &live || cell == &dead);
    return cell == &live;
}

int main(int argc, char **argv)
{
    UnlinkedMetadataTable *unlinked = UnlinkedMetadataTable_create();
    assert(unlinked);
    uint32_t index = UnlinkedMetadataTable_addEntry(unlinked, op_new_array_with_species);
    assert(UnlinkedMetadataTable_finalize(unlinked));
    MetadataTable *table = UnlinkedMetadataTable_link(unlinked);
    assert(table);
    JITCode jit = { .jitType = JITType_InterpreterThunk };
    CodeBlock code = { .jitCode = &jit, .metadata = table };
    OpNewArrayWithSpecies_Metadata *record = MetadataTable_get(table, op_new_array_with_species, index);
    record->arrayAllocationProfile.storage = (uintptr_t)&dead;
    lookAtCode(NULL, &code, 0);
    assert(dying[Kind_last_array] == 1);
    isBehind = true;
    if (argc == 1)
        record->arrayAllocationProfile.storage = (uintptr_t)&live;
    lookAtCode(NULL, &code, 0);
    assert(full[Kind_last_array] == 1);
    MetadataTable_deref(table);
    UnlinkedMetadataTable_deref(unlinked);
    return 0;
}
