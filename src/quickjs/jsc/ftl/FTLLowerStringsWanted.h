/// Our own declarations for the port.
/// What the lowering of texts gives to others, and what it needs that no border has yet.
#ifndef LOKMA_FTL_LOWER_STRINGS_WANTED_H
#define LOKMA_FTL_LOWER_STRINGS_WANTED_H
#include "ftl.h"
#include "layout.h"
/// For the lowering of lists: GetByVal and GetArrayLength with Array_String. Both give the result of the node.
void FTLLowerDFGToB3_getByValOfString(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_getArrayLengthOfString(FTLLowerDFGToB3 *l, DFGNode *node);
/// The value of it, Int64.
LValue FTLLowerDFGToB3_stringCharAt(FTLLowerDFGToB3 *l, DFGNode *node);
/// Graph::isWatchingStringPrototypeChainIsSaneWatchpoint. False only makes the way out of the text slower.
bool FTLLowerDFGToB3_isWatchingStringPrototypeChain(FTLLowerDFGToB3 *l, DFGNode *node);
/// From the heap, as in the generator of the library's patch for the texts.
JSString *jsEmptyString(VM *vm), *jsUndefinedString(VM *vm), *jsNullString(VM *vm);
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
JSString *JSString_create(VM *vm, StringImpl *impl);
void CodeBlock_addConstantForCode(CodeBlock *codeBlock, JSValue value);
LocalAllocator *JSRopeString_allocator(VM *vm);
/// Graph::tryAddConcatKeyAtomStringCache, in the generator of the library's DFGSpeculativeJITLibrary.c. NULL if the known letters are too long.
ConcatKeyAtomStringCache *DFGGraph_tryAddConcatKeyAtomStringCache(DFGGraph *g, const StringImpl *s0, const StringImpl *s1, uint8_t mode);
#endif
