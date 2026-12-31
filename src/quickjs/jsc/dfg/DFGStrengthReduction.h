/// Inside of StrengthReduction: what the file of the phase and the one that will hold regular expressions (5.Y) share. After dfg/DFGStrengthReductionPhase.cpp of JavaScriptCore (two-clause BSD).
#ifndef DFG_STRENGTH_REDUCTION_H
#define DFG_STRENGTH_REDUCTION_H
#include "DFGPhase.h"
#include "jsc/runtime/StringImpl.h"

typedef struct DFGStrengthReduction { DFGGraph *graph; DFGInsertionSet insertions; DFGBasicBlock *block; uint32_t index; DFGNode *node; bool changed; } DFGStrengthReduction;

/// LazyJSValue::ginormousStringLength.
enum { DFG_ginormousStringLength = 10000 };
/// Node::tryGetString: the letters of a constant text or of one that the graph made; NULL for a rope and for everything else, and for a constant text above `limit`.
const StringImpl *DFGNode_tryGetString(const DFGNode *node, uint32_t limit);
/// LazyJSValue::newString. Takes over the count of `letters`: the graph holds it until the plan ends. Never letters of the program: a text belongs to one thread.
DFGLazyJSValue DFGLazyJSValue_newString(DFGGraph *g, StringImpl *letters);

/// RegExpSearch, RegExpExec, RegExpTest, RegExpMatchFast, RegExpExecNonGlobalOrSticky, StringReplace, StringReplaceAll, StringReplaceRegExp and NewRegExpUntyped, whose rewrites run or parse a regular
/// expression while compiling. The weak body says "not now": the node stays as it is, which is always right. The regular expressions brings the body. True: the node was rewritten, or left on purpose.
bool DFG_reduceRegExp(DFGStrengthReduction *p);

/// Wanted from the driver: JSGlobalObject::functionProtoHasInstanceSymbolFunction(), the function that Function.prototype[Symbol.hasInstance] has at the birth of the realm. Asked on a compiler thread.
JSObject *JSGlobalObject_functionProtoHasInstanceSymbolFunction(JSGlobalObject *realm);
#endif
