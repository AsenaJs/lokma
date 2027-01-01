/// What Profiles.c asks of the realm and of functions and no border declares yet. Each goes to the header of its part when that part has it; then this file goes.
#ifndef LOKMA_PROFILES_WANTED_H
#define LOKMA_PROFILES_WANTED_H
#include "code_block.h"
#include "executable.h"
#include "profile.h"

/// JSGlobalObject::regExpMatchesArrayStructure(), regExpMatchesArrayWithIndicesStructure(), objectPrototype(). NULL if nobody has made the structure yet.
Structure *JSGlobalObject_regExpMatchesArrayStructure(JSGlobalObject *ctx), *JSGlobalObject_regExpMatchesArrayWithIndicesStructure(JSGlobalObject *ctx);
JSObject *JSGlobalObject_objectPrototype(JSGlobalObject *ctx);
/// StructureCache of the realm: the structure of an empty object for a prototype, a room and, with `makePolyProto`, a text.
Structure *StructureCache_emptyObjectStructureForPrototype(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity, bool makePolyProto, FunctionExecutable *executable);
Structure *StructureCache_emptyStructureForPrototypeFromBaseStructure(JSGlobalObject *ctx, JSObject *prototype, Structure *base, bool shouldCacheStructure);
/// A watchpoint of its own, kept by the FunctionRareData, that clears its profile when it fires.
Watchpoint *FunctionRareData_createAllocationProfileClearingWatchpoint(FunctionRareData *rareData);
bool JSArrayBufferView_inBounds(const JSArrayBufferView *a, uint64_t index);
/// JSString::length(), of a rope too.
uint32_t JSString_length(const JSString *s);
/// ExitProfile::add(), written in Profiles.c; its place is code_block.h, beside UnlinkedCodeBlock_hasExitSite. False if the site was known. Both take the lock of the UnlinkedCodeBlock.
bool UnlinkedCodeBlock_addExitSite(UnlinkedCodeBlock *u, FrequentExitSite site);
#endif
