#include "ClassTable.c"
#include <assert.h>

static JSDestructibleObject object;
static VM vm;
static unsigned strings, closures;

void JSString_destroy(VM *runtime, JSCell *cell)
{
    assert(runtime == &vm && cell == &object.object.cell);
    strings++;
}

void JSNativeClosure_destroy(VM *runtime, JSCell *cell)
{
    assert(runtime == &vm && cell == &object.object.cell);
    closures++;
}

static void check(const HeapCellType *type, uint8_t destruction, uint8_t kind, Destroy *destroy)
{
    assert(type->destruction == destruction);
    assert(type->cellKind == kind);
    assert(!type->isSweptLast);
    assert(type->destroy == destroy);
    if (type->destroy)
        type->destroy(&vm, &object.object.cell);
}

int main(void)
{
    const ClassInfo info = { .methodTable.destroy = JSNativeClosure_destroy };
    object.classInfo = &info;
    check(&JSDestructibleObject_heapCellType, NeedsDestruction, HeapCell_JSCell, JSDestructibleObject_destroy);
    assert(closures == 1 && strings == 0);
    check(&JSString_heapCellType, MayNeedDestruction, HeapCell_JSCell, JSString_destroy);
    check(&JS_CLASS_C_CLOSURE_heapCellType, NeedsDestruction, HeapCell_JSCell, JSNativeClosure_destroy);
    check(&JSCellButterfly_heapCellType, DoesNotNeedDestruction, HeapCell_JSCellWithIndexingHeader, NULL);
    check(&JS_CLASS_C_FUNCTION_heapCellType, DoesNotNeedDestruction, HeapCell_JSCell, NULL);
    assert(closures == 2 && strings == 1);
}
