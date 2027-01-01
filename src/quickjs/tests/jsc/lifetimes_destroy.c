#include "JSFunction.h"
#include <assert.h>
#include <stdlib.h>

_Static_assert(_Generic(&FunctionRareData_destroy, void (*)(VM *, JSCell *): 1, default: 0), "function destructor");
_Static_assert(_Generic(&ScopedArgumentsTable_destroy, void (*)(VM *, JSCell *): 1, default: 0), "arguments destructor");

int main(void)
{
    InlineWatchpointSet borrowed = { 0 };
    ScopedArgumentsTable table = { .length = 2 };
    table.arguments = malloc(table.length * sizeof *table.arguments);
    table.watchpointSets = calloc(table.length, sizeof *table.watchpointSets);
    assert(table.arguments && table.watchpointSets);
    table.watchpointSets[0] = &borrowed;
    ScopedArgumentsTable_destroy(NULL, &table.cell);
    assert(!table.arguments && !table.watchpointSets && !table.length);
    ScopedArgumentsTable_destroy(NULL, &table.cell);
    return 0;
}
