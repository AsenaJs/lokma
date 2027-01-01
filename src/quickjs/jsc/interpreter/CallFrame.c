/// Questions about one frame. After interpreter/CallFrame.cpp (two-clause BSD); CallFrame.h is LGPL and was not opened: the frame is that of borders/frame.h.
#include "Interpreter.h"
#include "HeapInternals.h"

static JSCell *calleeCell(const CallFrame *frame) { return JSValue_isCell(frame->callee) ? JSValue_asCell(frame->callee) : NULL; }

/// A frame with a CodeBlock says it, any other one by its callee.
VM *CallFrame_vm(const CallFrame *frame)
{
    if (frame->codeBlock)
        return frame->codeBlock->vm;
    RELEASE_ASSERT(calleeCell(frame));
    return HeapCell_vm(calleeCell(frame));
}

uint32_t CallFrame_bytecodeIndex(const CallFrame *frame)
{
    CodeBlock *codeBlock = frame->codeBlock;
    if (!codeBlock)
        return 0;
    if (!JITCode_isOptimizingJIT(CodeBlock_jitType(codeBlock)))
        return frame->callSiteIndex;
    CodeOrigin origin = CodeBlock_codeOrigin(codeBlock, frame->callSiteIndex);
    while (origin.inlineCallFrame)
        origin = origin.inlineCallFrame->directCaller;
    return BytecodeIndex_offset(origin.bytecodeIndex);
}

CallFrame *CallFrame_callerFrame(const CallFrame *frame, struct EntryFrame **entryFrame)
{
    if ((void *)frame->callerFrame != (void *)*entryFrame)
        return frame->callerFrame;
    const VMEntryRecord *record = vmEntryRecord(*entryFrame);
    *entryFrame = record->prevTopEntryFrame;
    return record->prevTopCallFrame;
}

bool CallFrame_isZombieFrame(const CallFrame *frame, VM *vm)
{
    const JSCell *callee = calleeCell(frame);
    (void)vm;
    return callee && callee->type == JSCalleeType && (const JSCell *)JSGlobalObject_zombieFrameCallee(JSCell_structure(callee)->realm) == callee;
}

/// The realm is that of the caller, or, if the frame is the first one, that of the CodeBlock.
void CallFrame_convertToZombieFrame(CallFrame *frame, VM *vm, CodeBlock *codeBlock)
{
    struct EntryFrame *entryFrame = VM_fields(vm)->topEntryFrame;
    const CallFrame *throwOrigin = CallFrame_callerFrame(frame, &entryFrame);
    const JSCell *callee = throwOrigin ? calleeCell(throwOrigin) : NULL;
    JSGlobalObject *realm = callee ? JSCell_structure(callee)->realm : codeBlock->globalObject;
    frame->codeBlock = codeBlock;
    frame->callee = JSValue_fromCell(JSGlobalObject_zombieFrameCallee(realm));
    frame->argumentCountIncludingThis = 0;
}

JSGlobalObject *CallFrame_globalObjectOfClosestCodeBlock(VM *vm, CallFrame *frame, JSGlobalObject *ctx)
{
    StackVisitor visitor;
    StackVisitor_begin(&visitor, vm, frame);
    for (bool isThere = visitor.callFrame != NULL; isThere; isThere = StackVisitor_next(&visitor)) {
        const CodeBlock *codeBlock = visitor.codeBlock;
        if (!codeBlock)
            continue;
        const UnlinkedFunctionExecutable *u = codeBlock->ownerExecutable ? codeBlock->ownerExecutable->unlinkedExecutable : NULL;
        if (!u || !u->isBuiltinFunction)
            return codeBlock->globalObject;
    }
    return ctx;
}
