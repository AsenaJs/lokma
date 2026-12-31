/// What CallLinkInfo.c and PolymorphicCallStubRoutine.c know of each other.
#ifndef LOKMA_CALL_LINKS_H
#define LOKMA_CALL_LINKS_H
#include "HeapInternals.h"
#include "call_link.h"

/// Takes over the reference of `stub`.
void CallLinkInfo_setStub(VM *vm, CallLinkInfo *info, PolymorphicCallStubRoutine *stub, const void *thunk);
/// With which question for missing arguments the link was made: its target says it.
ArityCheckMode CallLinkInfo_arityCheckOf(const CodeBlock *codeBlock, const void *target);
const void *CallLinkInfo_addressForCall(const CodeBlock *codeBlock, ArityCheckMode arity);
void PolymorphicCallNode_unlinkOrUpgrade(VM *vm, PolymorphicCallNode *node, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock);
void DirectCallLinkInfo_unlinkOrUpgrade(VM *vm, DirectCallLinkInfo *info, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock);
#endif
