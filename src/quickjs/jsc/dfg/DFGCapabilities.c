/// After dfg/DFGCapabilities.cpp and DFGCapabilities.h, and CodeBlock::computeCapabilityLevel of bytecode/CodeBlock.cpp, of JavaScriptCore (two-clause and three-clause BSD): how large a function may be for DFG, and how
/// large for being merged into another. A level says nothing of single instructions: the parser knows all of them.
///
/// JavaScriptCore passes the size limits by for builtins marked @alwaysInline (InlineAttribute). No text here has such a mark.
#include "dfg_phases.h"
#include "executable.h"
#include "options.h"
#include <assert.h>
#include <stdlib.h>

static bool mightCompile(const CodeBlock *codeBlock) { return Options.useDFGJIT && CodeBlock_bytecodeCost(codeBlock) <= Options.maximumOptimizationCandidateBytecodeCost && !codeBlock->ownerExecutable->neverOptimize; }

static bool mightInline(const CodeBlock *codeBlock, bool forFTL, uint32_t limitForDFG, uint32_t limitForFTL)
{
    const UnlinkedFunctionExecutable *unlinked = codeBlock->ownerExecutable->unlinkedExecutable;
    if (!(unlinked && unlinked->isAlwaysInline) && (forFTL ? CodeBlock_bytecodeCostForFTLInlining(codeBlock) > limitForFTL : CodeBlock_bytecodeCost(codeBlock) > limitForDFG))
        return false;
    return !codeBlock->ownerExecutable->neverInline;
}

bool DFG_mightInlineFunctionForCall(CodeBlock *codeBlock, bool forFTL)
{
    return mightInline(codeBlock, forFTL, Options.maximumFunctionForCallInlineCandidateBytecodeCostForDFG, Options.maximumFunctionForCallInlineCandidateBytecodeCostForFTL);
}
bool DFG_mightInlineFunctionForClosureCall(CodeBlock *codeBlock, bool forFTL)
{
    return mightInline(codeBlock, forFTL, Options.maximumFunctionForClosureCallInlineCandidateBytecodeCostForDFG, Options.maximumFunctionForClosureCallInlineCandidateBytecodeCostForFTL);
}
bool DFG_mightInlineFunctionForConstruct(CodeBlock *codeBlock, bool forFTL)
{
    return mightInline(codeBlock, forFTL, Options.maximumFunctionForConstructInlineCandidateBytecodeCostForDFG, Options.maximumFunctionForConstructInlineCandidateBytecodeCostForFTL);
}

/// computeCapabilityLevel asks with the limits of FTL, whatever tier comes next.
CapabilityLevel DFG_capabilityLevel(CodeBlock *codeBlock)
{
    if (!mightCompile(codeBlock))
        return CannotCompile;
    if (codeBlock->unlinkedCode->codeType != FunctionCode)
        return CanCompileAndInline;
    bool inlines = codeBlock->specializationKind == CodeForConstruct ? DFG_mightInlineFunctionForConstruct(codeBlock, true) : DFG_mightInlineFunctionForCall(codeBlock, true);
    return inlines ? CanCompileAndInline : CanCompile;
}
