/// JavaScriptCore: b3/B3AbstractHeap.cpp, B3AbstractHeap.h, B3AbstractHeapRepository.cpp, B3AbstractHeapRepository.h (BSD, two clauses). The tree of the places in memory that code of FTL
/// names, written anew in C. The rows are those of borders/abstract_heaps.def.
#include "B3Internal.h"
#include "inline_cache.h"
#include "executable.h"
#include "ftl.h"
#include "thunks.h"
#include "yarr.h"

void B3AbstractHeap_changeParent(Arena *arena, B3AbstractHeap *heap, B3AbstractHeap *parent)
{
    if (heap->parent) {
        typeof(heap->parent->children) *siblings = &heap->parent->children;
        uint32_t at = 0;
        while (at < siblings->size && siblings->data[at] != heap)
            at++;
        B3_check(at < siblings->size, "a heap that its parent does not know");
        memmove(siblings->data + at, siblings->data + at + 1, (siblings->size - at - 1) * sizeof *siblings->data);
        siblings->size--;
    }
    heap->parent = parent;
    if (parent)
        Vector_append(arena, &parent->children, heap);
}

void B3AbstractHeap_initialize(Arena *arena, B3AbstractHeap *heap, B3AbstractHeap *parent, const char *name, intptr_t offset, bool isImmutable)
{
    B3AbstractHeap_changeParent(arena, heap, parent);
    heap->name = name;
    heap->offset = offset;
    heap->isImmutable = isImmutable;
}

void B3AbstractHeap_compute(B3AbstractHeap *heap, uint64_t begin)
{
    if (!heap->children.size) {
        heap->range = (B3HeapRange){ begin, begin + 1 };
        return;
    }
    uint64_t current = begin;
    Vector_for(&heap->children, i) {
        B3AbstractHeap_compute(heap->children.data[i], current);
        current = heap->children.data[i]->range.end;
    }
    heap->range = (B3HeapRange){ begin, current };
}

B3HeapRange B3AbstractHeap_range(const B3AbstractHeap *heap)
{
    if (heap->range.begin == heap->range.end) {
        fprintf(stderr, "Heap does not have range: %s\n", heap->name ? heap->name : "(not initialized)");
        abort();
    }
    return heap->range;
}

static void shallowDump(const B3AbstractHeap *heap, const B3Printer *out)
{
    B3Printer_format(out, "%s(%td)", heap->name, (ptrdiff_t)heap->offset);
    if (heap->range.begin != heap->range.end) {
        B3Printer_put(out, "<");
        B3Printer_putRange(out, heap->range);
        B3Printer_put(out, ">");
    }
    if (heap->isImmutable)
        B3Printer_put(out, "[immutable]");
}

void B3AbstractHeap_dump(const B3AbstractHeap *heap, void (*print)(void *, const char *), void *data)
{
    B3Printer out = { print, data };
    for (; heap; heap = heap->parent) {
        shallowDump(heap, &out);
        if (heap->parent)
            B3Printer_put(&out, "->");
    }
}

static void deepDump(const B3AbstractHeap *heap, const B3Printer *out, uint32_t indent)
{
    for (uint32_t i = 0; i < indent; i++)
        B3Printer_put(out, "    ");
    shallowDump(heap, out);
    B3Printer_put(out, heap->children.size ? ":\n" : "\n");
    Vector_for(&heap->children, i)
        deepDump(heap->children.data[i], out, indent + 1);
}

void B3AbstractHeap_deepDump(const B3AbstractHeap *heap, void (*print)(void *, const char *), void *data)
{
    B3Printer out = { print, data };
    deepDump(heap, &out, 0);
}

void B3IndexedAbstractHeap_init(Arena *arena, B3IndexedAbstractHeap *heap, B3AbstractHeap *parent, const char *name, intptr_t offset, size_t elementSize)
{
    B3AbstractHeap_initialize(arena, &heap->atAnyIndex, parent, name, 0, false);
    heap->arena = arena;
    heap->offset = offset;
    heap->elementSize = elementSize;
}

/// The name is that of the heap, `_` or `_neg_`, and the number in hexadecimal digits.
static const char *nameOfElement(Arena *arena, const char *name, intptr_t index)
{
    const char *split = index < 0 ? "_neg_" : "_";
    size_t number = index < 0 ? 0 - (size_t)index : (size_t)index, length = (size_t)snprintf(NULL, 0, "%s%s%zX", name, split, number) + 1;
    char *result = Arena_allocate(arena, length);
    snprintf(result, length, "%s%s%zX", name, split, number);
    return result;
}

const B3AbstractHeap *B3IndexedAbstractHeap_at(B3IndexedAbstractHeap *heap, intptr_t index)
{
    bool isNew;
    uint64_t *place = HashMap_add(heap->arena, &heap->children, (uint64_t)index, 0, &isNew);
    if (isNew) {
        B3AbstractHeap *element = Arena_allocate(heap->arena, sizeof *element);
        *place = (uintptr_t)element;
        B3AbstractHeap_initialize(heap->arena, element, &heap->atAnyIndex, nameOfElement(heap->arena, heap->atAnyIndex.name, index),
            (intptr_t)((size_t)heap->offset + (size_t)index * heap->elementSize), false);
    }
    return (const B3AbstractHeap *)(uintptr_t)*place;
}

static B3AbstractHeap *secondNameOfHeap(B3AbstractHeap *heap)
{
    return heap;
}

/// JSWrapperObject has its value in the first of the internal fields.
static B3AbstractHeap *secondNameOfFirstElement(B3IndexedAbstractHeap *heap)
{
    return (B3AbstractHeap *)B3IndexedAbstractHeap_at(heap, 0);
}

enum { Mutable = false, Immutable = true };

B3AbstractHeapRepository *B3AbstractHeapRepository_new(Arena *arena)
{
    B3AbstractHeapRepository *r = Arena_allocate(arena, sizeof *r);
    r->arena = arena;
    B3AbstractHeap_initialize(arena, &r->root, NULL, "jscRoot", 0, false);
#define ABSTRACT_HEAP(name) B3AbstractHeap_initialize(arena, &r->name, &r->root, #name, 0, false);
#define ABSTRACT_FIELD(name, type, path, mutability) B3AbstractHeap_initialize(arena, &r->name, &r->root, #name, (intptr_t)offsetof(type, path), mutability);
#define ABSTRACT_OFFSET(name, type, at, size, mutability) B3AbstractHeap_initialize(arena, &r->name, &r->root, #name, (intptr_t)(at), mutability);
#define INDEXED_ABSTRACT_HEAP(name, first, size) B3IndexedAbstractHeap_init(arena, &r->name, &r->root, #name, (intptr_t)(first), size);
#define NUMBERED_ABSTRACT_HEAP(name) B3IndexedAbstractHeap_init(arena, &r->name, &r->root, #name, 0, 1);
#define ABSTRACT_PARENT(child, parent)
#define ABSTRACT_ALIAS(name, heap)
#include "abstract_heaps.def"
#undef ABSTRACT_HEAP
#undef ABSTRACT_FIELD
#undef ABSTRACT_OFFSET
#undef INDEXED_ABSTRACT_HEAP
#undef NUMBERED_ABSTRACT_HEAP
#undef ABSTRACT_PARENT
#undef ABSTRACT_ALIAS
    B3IndexedAbstractHeap_init(arena, &r->absolute, &r->root, "absolute", 0, 1);
#define ABSTRACT_HEAP(name)
#define ABSTRACT_FIELD(name, type, path, mutability)
#define ABSTRACT_OFFSET(name, type, at, size, mutability)
#define INDEXED_ABSTRACT_HEAP(name, first, size)
#define NUMBERED_ABSTRACT_HEAP(name)
#define ABSTRACT_PARENT(child, parent) B3AbstractHeap_changeParent(arena, (B3AbstractHeap *)&r->child, &r->parent);
#define ABSTRACT_ALIAS(name, heap) r->name = _Generic(r->heap, B3AbstractHeap: secondNameOfHeap, B3IndexedAbstractHeap: secondNameOfFirstElement)(&r->heap);
#include "abstract_heaps.def"
#undef ABSTRACT_HEAP
#undef ABSTRACT_FIELD
#undef ABSTRACT_OFFSET
#undef INDEXED_ABSTRACT_HEAP
#undef NUMBERED_ABSTRACT_HEAP
#undef ABSTRACT_PARENT
#undef ABSTRACT_ALIAS
    intptr_t usefulBytes = r->JSCell_indexingTypeAndMisc.offset;
    B3_check(!(usefulBytes & 3) && usefulBytes + 1 == r->JSCell_typeInfoType.offset && usefulBytes + 2 == r->JSCell_typeInfoFlags.offset && usefulBytes + 3 == r->JSCell_cellState.offset,
        "the head of a cell is not as TypeInfoBlob has it");
    B3_check(!r->JSCell_freeListNext->offset, "the next free cell does not stand in the first word");
    return r;
}

B3IndexedAbstractHeap *B3AbstractHeapRepository_forIndexingType(B3AbstractHeapRepository *r, uint8_t indexingMode)
{
    B3_check(!(indexingMode & ~IndexingModeMask), "a mode of a list with bits that are none");
    bool isCopyOnWrite = indexingMode & CopyOnWrite;
    switch (indexingMode & IndexingShapeMask) {
    case NoIndexingShape:
    case UndecidedShape:
        B3_check(!isCopyOnWrite, "a copy on write list without elements");
        return NULL;
    case Int32Shape:
        return &r->indexedInt32Properties;
    case DoubleShape:
        return &r->indexedDoubleProperties;
    case ContiguousShape:
        return &r->indexedContiguousProperties;
    case ArrayStorageShape:
    case SlowPutArrayStorageShape:
        B3_check(!isCopyOnWrite, "a copy on write list with an ArrayStorage");
        return &r->ArrayStorage_vector;
    }
    B3_unreachable("forIndexingType");
}

B3IndexedAbstractHeap *B3AbstractHeapRepository_forArrayType(B3AbstractHeapRepository *r, DFGArrayType type)
{
    switch (type) {
    case Array_Int32:
        return &r->indexedInt32Properties;
    case Array_Double:
        return &r->indexedDoubleProperties;
    case Array_Contiguous:
        return &r->indexedContiguousProperties;
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
        return &r->ArrayStorage_vector;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided:
    case Array_DirectArguments: case Array_ScopedArguments: case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray:
    case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array: case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array:
    case Array_AnyTypedArray:
        break;
    }
    B3_unreachable("forArrayType");
}

void B3AbstractHeapRepository_decorate(B3AbstractHeapRepository *r, B3HeapDecoration what, const B3AbstractHeap *heap, B3Value *value)
{
    typeof(*r->decorations.data) entry = { heap, value, what };
    Vector_append(r->arena, &r->decorations, entry);
}

static void decorate(const B3AbstractHeap *heap, B3Value *v, B3HeapDecoration what)
{
    B3HeapRange range = heap ? B3AbstractHeap_range(heap) : B3_HEAP_BOTTOM;
    B3Opcode opcode = v->kind.opcode;
    switch (what) {
    case B3HeapDecoration_Memory:
        B3_check(heap && B3Opcode_isMemory(opcode), "decorateMemory");
        ((B3MemoryValue *)v)->range = range;
        if (B3Opcode_isLoad(opcode) && heap->isImmutable)
            ((B3MemoryValue *)v)->isImmutable = true;
        return;
    case B3HeapDecoration_CCallRead:
        B3_check(opcode == B3_CCall, "decorateCCallRead");
        ((B3CCallValue *)v)->effects.reads = range;
        return;
    case B3HeapDecoration_CCallWrite:
        B3_check(opcode == B3_CCall, "decorateCCallWrite");
        ((B3CCallValue *)v)->effects.writes = range;
        return;
    case B3HeapDecoration_PatchpointRead:
        B3_check(opcode == B3_Patchpoint, "decoratePatchpointRead");
        ((B3PatchpointValue *)v)->effects.reads = range;
        return;
    case B3HeapDecoration_PatchpointWrite:
        B3_check(opcode == B3_Patchpoint, "decoratePatchpointWrite");
        ((B3PatchpointValue *)v)->effects.writes = range;
        return;
    case B3HeapDecoration_FenceRead:
        B3_check(opcode == B3_Fence, "decorateFenceRead");
        ((B3FenceValue *)v)->read = range;
        return;
    case B3HeapDecoration_FenceWrite:
        B3_check(opcode == B3_Fence, "decorateFenceWrite");
        ((B3FenceValue *)v)->write = range;
        return;
    case B3HeapDecoration_FencedAccess:
        B3_check(B3Opcode_isMemory(opcode), "decorateFencedAccess");
        ((B3MemoryValue *)v)->fenceRange = range;
        return;
    case B3HeapDecoration_BulkMemoryRead:
        B3_check(opcode == B3_MemoryMove, "decorateBulkMemoryRead");
        ((B3BulkMemoryValue *)v)->readRange = range;
        return;
    case B3HeapDecoration_BulkMemoryWrite:
        B3_check(opcode >= B3_MemoryMove && opcode <= B3_MemoryFill128, "decorateBulkMemoryWrite");
        ((B3BulkMemoryValue *)v)->writeRange = range;
        return;
    }
    B3_unreachable("decorate");
}

void B3AbstractHeapRepository_computeRangesAndDecorateInstructions(B3AbstractHeapRepository *r)
{
    B3AbstractHeap_compute(&r->root, 0);
    Vector_for(&r->decorations, i)
        decorate(r->decorations.data[i].heap, r->decorations.data[i].value, r->decorations.data[i].what);
}
