/// The nodes that make `arguments` out of a frame, and those of accessors in literals and classes, in FTL's lowering. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "ftl.h"
#include "FTLLowerSupport.h"
#include "executable.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

typedef FTLLowerDFGToB3 L;
#define HEAP(name) (&l->heaps->name)
#define OUT(name, ...) FTLOutput_##name(&l->out __VA_OPT__(,) __VA_ARGS__)
#define SELF(name, ...) FTLLowerDFGToB3_##name(l __VA_OPT__(,) __VA_ARGS__)
#define NUM(n) OUT(constInt32, (int32_t)(n))
#define NUM64(n) OUT(constInt64, (int64_t)(n))
#define USUALLY(b) FTLWeightedTarget_usually(b)
#define RARELY(b) FTLWeightedTarget_rarely(b)
#define UNSURE(b) FTLWeightedTarget_unsure(b)
#define PHI(type, ...) OUT(phi, type, (uint32_t)(sizeof((FTLValueFromBlock[]){ __VA_ARGS__ }) / sizeof(FTLValueFromBlock)), (FTLValueFromBlock[]){ __VA_ARGS__ })

Structure *JSGlobalObject_directArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_scopedArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_clonedArgumentsStructure(JSGlobalObject *ctx);
static const CellAttributes auxiliaryKind = { DoesNotNeedDestruction, HeapCell_Auxiliary };
/// JSFunction::rareDataTag, and the place of `length` in the butterfly of a list of arguments (offsetRelativeToBase).
enum { rareDataTag = 1, lengthInButterfly = -(int)(sizeof(IndexingHeader) + (clonedArgumentsLengthPropertyOffset - firstOutOfLineOffset + 1) * sizeof(JSValue)) };
enum { maxStorageVectorLength = IndexingHeader_maximumLength - (int)(sizeof(ArrayStorage) / sizeof(JSValue)) };

static LValue realmOf(L *l) { return SELF(weakPointer, (JSCell *)(void *)SELF(globalObject)); }
static LBasicBlock block(L *l) { return OUT(newBlock); }

/// AssemblyHelpers::argumentsStart: the argument behind `this`.
static VirtualRegister argumentsStart(const InlineCallFrame *frame)
{
    if (!frame)
        return CallFrameSlot_firstArgument;
    return frame->argumentsWithFixupCount <= 1 ? virtualRegisterForLocal(0) : frame->argumentsWithFixup[1].source.virtualReg;
}
static LValue getArgumentsStart(L *l) { return SELF(addressFor, argumentsStart(l->origin.semantic.inlineCallFrame)).value; }
/// The arguments without `this`.
typedef struct ArgumentsLength { bool isKnown; uint32_t known; LValue value; } ArgumentsLength;
static ArgumentsLength getArgumentsLength(L *l)
{
    const InlineCallFrame *frame = l->origin.semantic.inlineCallFrame;
    if (frame && !InlineCallFrame_isVarargs(frame))
        return (ArgumentsLength){ true, frame->argumentCountIncludingThis - 1, NUM(frame->argumentCountIncludingThis - 1) };
    const VirtualRegister counter = frame ? frame->argumentCountRegister : (VirtualRegister)CallFrameSlot_argumentCountIncludingThis;
    return (ArgumentsLength){ false, UINT32_MAX, OUT(sub, OUT(load32, SELF(lowWordFor, counter)), l->out.int32One) };
}
static LValue getCurrentCallee(L *l)
{
    const InlineCallFrame *frame = l->origin.semantic.inlineCallFrame;
    if (!frame)
        return OUT(loadPtr, SELF(addressFor, CallFrameSlot_callee));
    if (frame->isClosureCall)
        return OUT(loadPtr, SELF(addressFor, frame->calleeRecovery->source.virtualReg));
    return SELF(weakPointer, (JSCell *)(uintptr_t)frame->calleeRecovery->source.constant);
}

FTL_NODE(CreateDirectArguments)
{
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_directArgumentsStructure(SELF(globalObject)));
    const uint32_t minCapacity = DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->numParameters - 1;
    LBasicBlock slowPath = block(l), continuation = block(l), lastNext = OUT(insertNewBlocksBefore, slowPath);
    const ArgumentsLength length = getArgumentsLength(l);
    const uint32_t capacity = length.isKnown && length.known > minCapacity ? length.known : minCapacity;
    LValue fastObject;
    if (length.isKnown)
        fastObject = SELF(allocateObjectOfSize, sizeof(DirectArguments) + capacity * sizeof(JSValue), SELF(weakStructure, structure), l->out.intPtrZero, slowPath);
    else {
        LValue size = OUT(add, OUT(shl, length.value, NUM(3)), NUM(sizeof(DirectArguments)));
        size = OUT(select, OUT(aboveOrEqual, length.value, NUM(minCapacity)), size, NUM(sizeof(DirectArguments) + minCapacity * sizeof(JSValue)));
        fastObject = SELF(allocateVariableSizedObject, OUT(zeroExtPtr, size), structure, l->out.intPtrZero, slowPath);
    }
    OUT(store32At, length.value, fastObject, HEAP(DirectArguments_length));
    OUT(store32At, NUM(minCapacity), fastObject, HEAP(DirectArguments_minCapacity));
    OUT(storePtrAt, l->out.intPtrZero, fastObject, HEAP(DirectArguments_mappedArguments));
    OUT(storePtrAt, l->out.intPtrZero, fastObject, HEAP(DirectArguments_modifiedArgumentsDescriptor));
    FTLValueFromBlock fastResult = OUT(anchor, fastObject);
    OUT(jump, continuation);

    OUT(appendTo, slowPath, continuation);
    FTLValueFromBlock slowResult = OUT(anchor, FTL_LAZY_CALL(l, CreateDirectArguments, FTL_lazyPointer(l->graph->vm), FTL_lazyPointer(structure), FTL_lazyValue(length.value), FTL_lazyImmediate(minCapacity)));
    OUT(jump, continuation);

    OUT(appendTo, continuation, lastNext);
    LValue result = PHI(B3_Int64, fastResult, slowResult);
    OUT(storePtrAt, getCurrentCallee(l), result, HEAP(DirectArguments_callee));
    if (length.isKnown) {
        const VirtualRegister start = argumentsStart(l->origin.semantic.inlineCallFrame);
        for (uint32_t i = 0; i < capacity; i++)
            OUT(store64At, OUT(load64, SELF(addressFor, start + (int32_t)i)), result, B3IndexedAbstractHeap_at(HEAP(DirectArguments_storage), i));
    } else {
        LValue stackBase = getArgumentsStart(l);
        LBasicBlock loop = block(l), end = block(l);
        LValue count = OUT(zeroExtPtr, minCapacity ? OUT(select, OUT(aboveOrEqual, length.value, NUM(minCapacity)), length.value, NUM(minCapacity)) : length.value);
        FTLValueFromBlock originalLength = OUT(anchor, count);
        if (minCapacity)
            OUT(jump, loop);
        else
            OUT(branch, OUT(isNull, count), UNSURE(end), UNSURE(loop));
        lastNext = OUT(appendTo, loop, end);
        LValue previousIndex = PHI(B3_Int64, originalLength), index = OUT(sub, previousIndex, l->out.intPtrOne);
        OUT(store64, OUT(load64, OUT(baseIndex, HEAP(variables), stackBase, index, ValueEmpty, 0)), OUT(baseIndex, HEAP(DirectArguments_storage), result, index, ValueEmpty, 0));
        FTLOutput_addIncomingToPhi(previousIndex, OUT(anchor, index));
        OUT(branch, OUT(isNull, index), UNSURE(end), UNSURE(loop));
        OUT(appendTo, end, lastNext);
    }
    SELF(mutatorFence);
    SELF(setJSValue, result);
}

FTL_NODE(CreateScopedArguments)
{
    LValue scope = SELF(lowCell, FTL_CHILD1);
    Structure *structure = JSGlobalObject_scopedArgumentsStructure(SELF(globalObject));
    SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, CreateScopedArguments, realmOf(l), SELF(weakPointer, (JSCell *)structure), getArgumentsStart(l), getArgumentsLength(l).value, getCurrentCallee(l), scope));
}

FTL_NODE(CreateClonedArguments)
{
    JSGlobalObject *realm = SELF(globalObject);
    Structure *structure = JSGlobalObject_clonedArgumentsStructure(realm);
    if (!DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, realm, &JSGlobalObject_watchpoints(realm)->havingABadTimeWatchpointSet)) {
        SELF(setJSValue, FTL_VM_CALL(l, B3_Int64, CreateClonedArguments, realmOf(l), SELF(weakPointer, (JSCell *)structure), getArgumentsStart(l), getArgumentsLength(l).value, getCurrentCallee(l), l->out.intPtrZero));
        return;
    }
    LBasicBlock slowCase = block(l), allocateButterfly = block(l), loopStart = block(l), finish = block(l), continuation = block(l);
    FTLValueFromBlock nullButterfly = OUT(anchor, l->out.intPtrZero);
    const size_t outOfLineCapacity = Structure_outOfLineCapacity(Structure_maxOffset(structure)), head = sizeof(IndexingHeader) + outOfLineCapacity * sizeof(JSValue);
    const ArgumentsLength argumentsLength = getArgumentsLength(l);
    LValue length = argumentsLength.value, argumentRegion = getArgumentsStart(l), callee = getCurrentCallee(l);
    OUT(branch, OUT(aboveOrEqual, length, NUM(maxStorageVectorLength)), RARELY(slowCase), USUALLY(allocateButterfly));

    LBasicBlock lastNext = OUT(appendTo, allocateButterfly, loopStart);
    LValue byteSize = argumentsLength.isKnown ? NUM64(head + argumentsLength.known * sizeof(JSValue)) : OUT(add, NUM64(head), OUT(shl, OUT(zeroExtPtr, length), NUM(3)));
    LValue storage = SELF(allocateHeapCell, SELF(allocatorForSize, auxiliaryKind, byteSize, slowCase), slowCase);
    for (size_t i = 0; i < outOfLineCapacity; i++)
        OUT(store64, l->out.int64Zero, OUT(addressIn, &HEAP(properties)->atAnyIndex, storage, (intptr_t)(i * sizeof(JSValue))));
    LValue butterfly = OUT(add, NUM64(head), storage);
    OUT(store32At, length, butterfly, HEAP(Butterfly_publicLength));
    OUT(store32At, length, butterfly, HEAP(Butterfly_vectorLength));
    OUT(store64, SELF(boxInt32, length), OUT(addressIn, &HEAP(properties)->atAnyIndex, butterfly, lengthInButterfly));
    FTLValueFromBlock fastButterfly = OUT(anchor, butterfly);
    LValue arguments = SELF(allocateObjectOfSize, sizeof(ClonedArguments), SELF(weakStructure, DFGGraph_registerStructure(l->graph, structure)), butterfly, slowCase);
    OUT(storePtrAt, callee, arguments, HEAP(ClonedArguments_callee));
    FTLValueFromBlock startLength = OUT(anchor, OUT(zeroExtPtr, length));
    OUT(branch, OUT(isZero32, length), UNSURE(finish), UNSURE(loopStart));

    OUT(appendTo, loopStart, finish);
    LValue phiOffset = PHI(B3_Int64, startLength), currentOffset = OUT(sub, phiOffset, l->out.intPtrOne);
    FTLOutput_addIncomingToPhi(phiOffset, OUT(anchor, currentOffset));
    OUT(store64, OUT(load64, OUT(baseIndex, HEAP(variables), argumentRegion, currentOffset, ValueEmpty, 0)), OUT(baseIndex, HEAP(indexedContiguousProperties), butterfly, currentOffset, ValueEmpty, 0));
    OUT(branch, OUT(isZero64, currentOffset), UNSURE(finish), UNSURE(loopStart));

    OUT(appendTo, finish, slowCase);
    FTLValueFromBlock fastResult = OUT(anchor, arguments);
    SELF(mutatorFence);
    OUT(jump, continuation);

    OUT(appendTo, slowCase, continuation);
    LValue given = PHI(B3_Int64, nullButterfly, fastButterfly);
    FTLValueFromBlock slowResult = OUT(anchor, FTL_VM_CALL(l, B3_Int64, CreateClonedArguments, realmOf(l), SELF(weakPointer, (JSCell *)structure), argumentRegion, length, callee, given));
    OUT(jump, continuation);

    OUT(appendTo, continuation, lastNext);
    SELF(setJSValue, PHI(B3_Int64, fastResult, slowResult));
}


static LValue nameOf(L *l, const DFGNode *node) { return NUM64((int64_t)l->graph->identifiers.data[DFGNode_identifierNumber(node)]); }
