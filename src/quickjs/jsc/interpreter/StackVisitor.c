/// The walk over the functions that run. Written from our own description, from borders/frame.h and from InlineCallFrame of borders/bytecode.h; StackVisitor.h and .cpp were not
/// opened.
///
/// A frame of the interpreter, of Baseline or of a function in C is one function. A frame of DFG or FTL is as many as the CodeOrigin of its call site names, the innermost first. One that made a
/// tail call is not there any more, so the walk goes from a merged function to the caller that is left, and that may lie beyond the machine frame.
#include "Interpreter.h"
#include "HeapInternals.h"

static EncodedJSValue recoverCallee(const CallFrame *frame, const ValueRecovery *r)
{
    switch ((ValueRecoveryTechnique)r->technique) {
    case ValueRecovery_Constant: return r->source.constant;
    case DisplacedInJSStack:
    case CellDisplacedInJSStack: return *CallFrame_r((CallFrame *)(uintptr_t)frame, r->source.virtualReg);
    case InGPR: case UnboxedInt32InGPR: case UnboxedInt52InGPR: case UnboxedStrictInt52InGPR: case UnboxedCellInGPR: case InFPR: case UnboxedDoubleInFPR: case Int32DisplacedInJSStack:
    case Int52DisplacedInJSStack: case StrictInt52DisplacedInJSStack: case DoubleDisplacedInJSStack: case BooleanDisplacedInJSStack: case DirectArgumentsThatWereNotCreated:
    case ClonedArgumentsThatWereNotCreated: case DontKnow: break;
    }
    Heap_crash(__FILE__, __LINE__, "a merged function whose callee is neither a constant nor on the stack");
}

/// The machine function itself, at the instruction with this distance.
static void readFrameItself(StackVisitor *v, uint32_t bytecodeIndex)
{
    const CallFrame *frame = v->callFrame;
    v->codeBlock = frame->codeBlock;
    v->callee = frame->callee;
    v->bytecodeIndex = bytecodeIndex;
    v->argumentCountIncludingThis = frame->argumentCountIncludingThis;
    v->inlineCallFrame = NULL;
}

static void readOrigin(StackVisitor *v, CodeOrigin origin)
{
    const InlineCallFrame *inlined = origin.inlineCallFrame;
    if (!inlined) {
        readFrameItself(v, BytecodeIndex_offset(origin.bytecodeIndex));
        return;
    }
    v->codeBlock = inlined->baselineCodeBlock;
    v->callee = recoverCallee(v->callFrame, inlined->calleeRecovery);
    v->bytecodeIndex = BytecodeIndex_offset(origin.bytecodeIndex);
    v->argumentCountIncludingThis = InlineCallFrame_isVarargs(inlined) && inlined->argumentCountRegister != InvalidVirtualRegister
        ? (uint32_t)*CallFrame_r(v->callFrame, inlined->argumentCountRegister) : inlined->argumentCountIncludingThis;
    v->inlineCallFrame = inlined;
}

static void readFrame(StackVisitor *v, CallFrame *frame)
{
    v->callFrame = frame;
    v->callerIsEntryFrame = false;
    if (!frame) {
        v->codeBlock = NULL;
        v->callee = ValueEmpty;
        v->bytecodeIndex = v->argumentCountIncludingThis = 0;
        v->inlineCallFrame = NULL;
        return;
    }
    v->callerIsEntryFrame = (void *)frame->callerFrame == (void *)v->entryFrame;
    if (frame->codeBlock && JITCode_isOptimizingJIT(CodeBlock_jitType(frame->codeBlock)) && !CallFrame_isZombieFrame(frame, v->vm))
        readOrigin(v, CodeBlock_codeOrigin(frame->codeBlock, frame->callSiteIndex));
    else
        readFrameItself(v, frame->codeBlock ? frame->callSiteIndex : 0);
}

/// `top` is the top one of the VM, or a frame between two entries that the walk goes past.
void StackVisitor_begin(StackVisitor *v, VM *vm, CallFrame *top)
{
    *v = (StackVisitor){ .vm = vm, .entryFrame = VM_fields(vm)->topEntryFrame };
    if (top) {
        while (v->entryFrame && (uintptr_t)v->entryFrame < (uintptr_t)top)
            v->entryFrame = vmEntryRecord(v->entryFrame)->prevTopEntryFrame;
        RELEASE_ASSERT(v->entryFrame);
    }
    readFrame(v, top);
}

bool StackVisitor_next(StackVisitor *v)
{
    if (!v->callFrame)
        return false;
    if (v->inlineCallFrame) {
        const CodeOrigin *caller = InlineCallFrame_getCallerSkippingTailCalls((InlineCallFrame *)(uintptr_t)v->inlineCallFrame, NULL);
        if (caller) {
            readOrigin(v, *caller);
            return true;
        }
    }
    readFrame(v, CallFrame_callerFrame(v->callFrame, &v->entryFrame));
    return v->callFrame != NULL;
}

void StackVisitor_unwindToMachineCodeBlockFrame(StackVisitor *v)
{
    if (!v->inlineCallFrame)
        return;
    CodeOrigin origin = v->inlineCallFrame->directCaller;
    while (origin.inlineCallFrame)
        origin = origin.inlineCallFrame->directCaller;
    readFrameItself(v, BytecodeIndex_offset(origin.bytecodeIndex));
}

bool StackVisitor_isConstructor(const StackVisitor *v)
{
    if (v->inlineCallFrame)
        return v->inlineCallFrame->kind == InlineCallFrame_Construct || v->inlineCallFrame->kind == InlineCallFrame_ConstructVarargs;
    return v->codeBlock && v->codeBlock->specializationKind == CodeForConstruct;
}
