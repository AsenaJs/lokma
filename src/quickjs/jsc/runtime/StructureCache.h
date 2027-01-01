/// Our own declarations for the port.
/// StructureCache.c: for the births of the library and for `new`.
#ifndef LOKMA_STRUCTURE_CACHE_H
#define LOKMA_STRUCTURE_CACHE_H
#include "layout.h"
#include "executable.h"
typedef struct StructureCache StructureCache;
/// The VM has the pointer, NULL at first.
StructureCache **VM_structureCache(VM *vm);
/// Behind Heap_destroy().
void StructureCache_end(VM *vm);
/// `prototype` may be NULL. With `polyProtoExecutable` the structure has its prototype in each object.
Structure *StructureCache_structureFor(VM *vm, JSGlobalObject *ctx, JSObject *prototype, TypeInfo typeInfo, const ClassInfo *classInfo, uint8_t indexingType, uint32_t inlineCapacity, FunctionExecutable *polyProtoExecutable);
/// On any thread, NULL if there is none yet.
Structure *StructureCache_emptyObjectStructureConcurrently(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity);
/// The lists's declarations. The first fires structureCacheClearedWatchpointSet; `*cursor` is 0 at first.
void JSGlobalObject_clearStructureCache(VM *vm, JSGlobalObject *ctx);
Structure *JSGlobalObject_nextCachedStructure(JSGlobalObject *ctx, uint32_t *cursor);
#endif
