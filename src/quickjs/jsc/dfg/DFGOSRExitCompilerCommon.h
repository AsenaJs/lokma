/// The half of an exit that DFG and FTL share, beside what osr.h names. After dfg/DFGOSRExitCompilerCommon.h of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_DFG_OSR_EXIT_COMPILER_COMMON_H
#define LOKMA_DFG_OSR_EXIT_COMPILER_COMMON_H
#include "AssemblyHelpers.h"
#include "code_block.h"
#include "osr.h"

/// `baseline` for the function itself, else the CodeBlock of the merged one.
static inline CodeBlock *baselineCodeBlockForOriginAndBaselineCodeBlock(CodeOrigin origin, CodeBlock *baseline) { return origin.inlineCallFrame ? origin.inlineCallFrame->baselineCodeBlock : baseline; }
/// Where the merged frame has saved `calleeSave` of the code that it returns to.
Address calleeSaveSlot(const InlineCallFrame *inlineCallFrame, GPRReg calleeSave);
/// The start of the thunk that compiles an exit when it is taken first: the frame pointer after an exception, and a stack pointer below the whole frame. All registers stay.
void adjustFrameAndStackInOSRExitCompilerThunk(MacroAssembler *jit, VM *vm, JITType jitType);
/// The step in front of the three of osr.h, for an exit at a checkpoint or with one among its callers: `tmpScratch` has all temporaries, boxed.
void emitMaterializeOSRExitSideState(MacroAssembler *jit, VM *vm, const OSRExitBase *exit, EncodedJSValue *tmpScratch);
void MethodOfGettingAValueProfile_emitReportGeneratorLocals(MacroAssembler *jit, VM *vm, const MethodOfGettingAValueProfile *m, CodeBlock *optimizedCodeBlock, CodeOrigin exitOrigin);
#endif
