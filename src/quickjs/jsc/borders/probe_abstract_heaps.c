/// The check of abstract_heaps.def, a program of its own: every row becomes a number, two rows over the same bytes need a line of parents, and the literals below come from reading
/// JavaScriptCore's B3AbstractHeapRepository.h (two-clause BSD) and layouts, not from the rows. Run it for x64 and arm64: `clang -std=c23 -I. probe_abstract_heaps.c`. Part F1.1 takes it into the tests.
#include "inline_cache.h"
#include "executable.h"
#include "ftl.h"
#include "thunks.h"
#include "yarr.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct Row { const char *name, *of; ptrdiff_t offset; size_t size; const char *parent; } Row;
static Row rows[] = {
#define ABSTRACT_HEAP(n) { #n, NULL, 0, 0, NULL },
#define ABSTRACT_FIELD(n, s, p, m) { #n, #s, (ptrdiff_t)offsetof(s, p), sizeof(((s *)0)->p), NULL },
#define ABSTRACT_OFFSET(n, s, o, z, m) { #n, #s, (ptrdiff_t)(o), z, NULL },
#define ABSTRACT_PENDING(n, w, m) { #n, NULL, 0, 0, NULL },
#define INDEXED_ABSTRACT_HEAP(n, f, z) { #n, NULL, (ptrdiff_t)(f), z, NULL },
#define NUMBERED_ABSTRACT_HEAP(n) { #n, NULL, 0, 0, NULL },
#define ABSTRACT_PARENT(c, p)
#define ABSTRACT_ALIAS(n, h)
#include "abstract_heaps.def"
#undef ABSTRACT_HEAP
#undef ABSTRACT_FIELD
#undef ABSTRACT_OFFSET
#undef ABSTRACT_PENDING
#undef INDEXED_ABSTRACT_HEAP
#undef NUMBERED_ABSTRACT_HEAP
#undef ABSTRACT_PARENT
#undef ABSTRACT_ALIAS
};
enum { count = sizeof rows / sizeof *rows };
static int bad, pending;

static Row *find(const char *name)
{
    for (int i = 0; i < count; i++)
        if (!strcmp(rows[i].name, name))
            return &rows[i];
    printf("no row %s\n", name);
    bad++;
    return &rows[0];
}
static bool isAbove(const Row *above, const Row *r)
{
    for (int depth = 0; r && depth < count; depth++, r = r->parent ? find(r->parent) : NULL)
        if (r == above)
            return true;
    return false;
}
static void expect(const char *name, ptrdiff_t offset, size_t size)
{
    Row *r = find(name);
    if (r->offset != offset || r->size != size) {
        printf("%s: %td/%zu, the source says %td/%zu\n", name, r->offset, r->size, offset, size);
        bad++;
    }
}
static bool isButterflyException(const Row *a, const Row *b)
{
    return !strcmp(a->name, "Butterfly_arrayBuffer") && (!strcmp(b->name, "Butterfly_publicLength") || !strcmp(b->name, "Butterfly_vectorLength"));
}

int main(void)
{
#define ABSTRACT_HEAP(n)
#define ABSTRACT_FIELD(n, s, p, m)
#define ABSTRACT_OFFSET(n, s, o, z, m)
#define ABSTRACT_PENDING(n, w, m) printf("pending  %s: %s\n", #n, w), pending++;
#define INDEXED_ABSTRACT_HEAP(n, f, z)
#define NUMBERED_ABSTRACT_HEAP(n)
#define ABSTRACT_PARENT(c, p) find(#c)->parent = #p, find(#p);
#define ABSTRACT_ALIAS(n, h) find(#h);
#include "abstract_heaps.def"
    find("ArrayStorage_vector")->of = "ArrayStorage";
    find("DirectArguments_storage")->of = "DirectArguments";
    find("JSLexicalEnvironment_variables")->of = "JSLexicalEnvironment";
    find("JSInternalFieldObjectImpl_internalFields")->of = "JSInternalFieldObject";
    for (int i = 0; i < count; i++)
        if (rows[i].parent && isAbove(&rows[i], find(rows[i].parent)))
            printf("parent cycle: %s\n", rows[i].name), bad++;
    for (int i = 0; i < count; i++)
        for (int j = 0; j < i; j++) {
            Row *a = &rows[i], *b = &rows[j];
            if (!strcmp(a->name, b->name))
                printf("twice: %s\n", a->name), bad++;
            if (!a->of || !b->of || strcmp(a->of, b->of) || a->offset >= b->offset + (ptrdiff_t)b->size || b->offset >= a->offset + (ptrdiff_t)a->size)
                continue;
            if (isAbove(a, b) || isAbove(b, a) || isButterflyException(a, b) || isButterflyException(b, a))
                continue;
            printf("%s and %s name the same bytes and no line of parents joins them\n", a->name, b->name);
            bad++;
        }
    expect("JSCell_structureID", 0, 4);
    expect("JSCell_indexingTypeAndMisc", 4, 1);
    expect("JSCell_typeInfoType", 5, 1);
    expect("JSCell_typeInfoFlags", 6, 1);
    expect("JSCell_cellState", 7, 1);
    expect("JSObject_butterfly", 8, 8);
    expect("Butterfly_publicLength", -8, 4);
    expect("Butterfly_vectorLength", -4, 4);
    expect("JSRopeString_fiber0", 8, 8);
    expect("JSRopeString_length", 16, 4);
    expect("JSRopeString_fiber1", 16, 8);
    expect("JSRopeString_fiber2", 24, 8);
    expect("JSCallee_scope", 16, 8);
    expect("JSFunction_executableOrRareData", 24, 8);
    expect("JSBoundFunction_boundArg1", find("JSBoundFunction_boundArg0")->offset + 8, 8);
    expect("JSBoundFunction_boundArg2", find("JSBoundFunction_boundArg0")->offset + 16, 8);
    expect("ArrayStorage_numValuesInVector", 12, 4);
    expect("ArrayStorage_vector", 16, 8);
    expect("JSLexicalEnvironment_variables", 32, 8);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_result_start", 0, 8);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_result_end", 8, 8);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_reified", 16, 1);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_oneCharacterMatch", 17, 1);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_lastInput", 24, 8);
    expect("JSGlobalObject_regExpGlobalData_cachedResult_lastRegExp", 32, 8);
    printf("%d rows, %d pending, %d wrong\n", count, pending, bad);
    return bad != 0 || pending != 0;
}
