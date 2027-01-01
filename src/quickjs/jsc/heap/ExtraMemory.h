/// Native memory as the host says it (part 4.G23): what a cell of the host holds outside of the heap. The bodies of today's core stand in `engine/doors_memory_today.h`.
///
/// Three ways, and every caller takes exactly one:
/// - a cell that knows its size: js_native_born() at the birth and for each growth, js_visit_extra() with all of it in every marking;
/// - native memory that no cell names (a body on the way, the write queue of a socket): js_native_unowned(), which counts until the next full collection;
/// - buffers and views of the library: neither, runtime/ArrayBuffer.c counts them with a step of their own.
#ifndef JSC_ExtraMemory_h
#define JSC_ExtraMemory_h
#include "heap.h"

/// `owner` is the cell that holds the bytes, whole and held by the caller: this can collect. NULL is right for a cell that was born in the same breath.
void js_native_born(VM *vm, const void *owner, size_t bytes);
/// Heap::deprecatedReportExtraMemory. Can collect.
void js_native_unowned(VM *vm, size_t bytes);
/// Out of a mark function: what the cell that is being visited holds now.
void js_visit_extra(VM *vm, size_t bytes);
/// The body of an object of the host stands beside its cell, and JavaScriptCore's stands in it: so its bytes count as those of the cell, however few they are, and the host shows them as heap and
/// not as external memory. js_body_born() collects nothing by itself, the next birth does.
void js_body_born(VM *vm, size_t bytes), js_visit_body(VM *vm, size_t bytes);

/// Something that takes a file of the process was opened, and its object may be forgotten without closing it: a file, a socket, a process, a database. A full collection when as many were opened
/// since the last one as half of what the process may have open, at least 32 and at most 4,096. The stock Bun has no such rule and fails with EMFILE.
void js_handle_opened(VM *vm);

/// What the host shows of the heap (Heap::size, capacity, blockBytesAllocated, extraMemorySize, sizeAfterLastCollection), all in bytes. `extra` contains the buffers.
typedef struct JSHeapSizes { size_t size, capacity, blocks, extra, afterLast, afterLastFull, sinceLast; } JSHeapSizes;
JSHeapSizes js_heap_sizes(VM *vm);
/// Does nothing where no collection may begin: then it comes later. `isSync` sweeps everything before it returns.
void js_collect(VM *vm, bool isFull, bool isSync);
/// The first cycle holds at least so much before anything is collected.
void js_heap_first_cycle(VM *vm, size_t bytes);
#endif
