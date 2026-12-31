/// The way into the DFG's code in the middle of a function: at a loop that Baseline runs, and at a `catch`. After dfg/DFGOSREntry.cpp of JavaScriptCore (two-clause BSD). Who writes down what an entrance
/// expects is DFGJITCompiler.c, and osrEntryThunk (thunks.h) copies the buffer that is filled here into the frame.
#include "baseline.h"
#include "AssemblyHelpers.h"
#include "bytecode.h"
#include "code_block.h"
#include "dfg_abstract_value.h"
#include "dfg_codegen.h"
#include "executable.h"
#include "ftl.h"
#include "options.h"
#include "osr.h"
#include "profile.h"
#include "speculation.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

void DFGOSREntryExpectedValues_decode(Arena *a, const LEBBytes *from, DFGAbstractValue *values, uint32_t count);

/// JSValue::int52ShiftAmount.
enum { Int52ShiftAmount = 12 };

static DFGCommonData *dfgCommonOf(const CodeBlock *codeBlock)
{
    return CodeBlock_jitType(codeBlock) == JITType_DFGJIT ? &((DFGJITCode *)(void *)codeBlock->jitCode)->common : ((FTLJITCode *)(void *)codeBlock->jitCode)->dfgCommon;
}
/// VM::ensureJSStackCapacityFor for the frame with `registers` locals.
static bool ensureStackCapacityFor(VM *vm, CallFrame *callFrame, uint32_t registers) { return (uintptr_t)CallFrame_r(callFrame, -(int32_t)registers) > (uintptr_t)VM_fields(vm)->softStackLimit; }
static uint32_t requiredRegisterCountForExecutionAndExit(const DFGCommonData *c) { return c->frameRegisterCount > c->requiredRegisterCountForExit ? c->frameRegisterCount : c->requiredRegisterCountForExit; }

static const DFGOSREntryData *osrEntryDataForBytecodeIndex(const DFGJITCode *code, BytecodeIndex index)
{
    uint32_t low = 0, high = code->osrEntryCount;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        if (code->osrEntry[middle].bytecodeIndex == index)
            return &code->osrEntry[middle];
        if (code->osrEntry[middle].bytecodeIndex < index)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}
/// Register::asanUnsafeJSValue(): the locals of a merged function lie below the frame of Baseline, where C has its own by now. They are dead and what is read there counts for nothing.
__attribute__((noinline, no_sanitize("address"))) static JSValue asanUnsafeJSValue(CallFrame *callFrame, VirtualRegister r) { return *CallFrame_r(callFrame, r); }
static uint64_t bitsOf(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return bits;
}
static double asNumber(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
/// jsDoubleNumber(): a double also where an Int32 would do.
static JSValue doubleValue(double d) { return bitsOf(d) + DoubleEncodeOffset; }
/// A double that is a whole number of 32 bits, where the code wants an Int32: false if it is none.
static bool toInt32IfWanted(JSValue *value, const DFGAbstractValue *expected)
{
    if (!JSValue_isDouble(*value) || !DFGAbstractValue_isType(expected, SpecInt32Only))
        return true;
    if (!JSValue_isAnyInt(*value) || JSValue_asAnyInt(*value) != (int32_t)JSValue_asAnyInt(*value))
        return false;
    *value = NumberTag | (uint32_t)JSValue_asAnyInt(*value);
    return true;
}
static bool fits(CallFrame *callFrame, const DFGOSREntryData *entry, const DFGAbstractValue *expected, uint32_t arguments, uint32_t locals)
{
    for (uint32_t i = 0; i < arguments; i++) {
        if (!DFGAbstractValue_validateOSREntryValue(&expected[i], *CallFrame_r(callFrame, CallFrame_thisArgumentOffset + (int32_t)i), FlushedJSValue))
            return false;
    }
    for (uint32_t i = 0; i < locals; i++) {
        const DFGAbstractValue *wanted = &expected[arguments + i];
        JSValue value = asanUnsafeJSValue(callFrame, -1 - (int32_t)i);
        DFGFlushFormat format = FlushedJSValue;
        if (BitVector_get(&entry->localsForcedAnyInt, i)) {
            if (!JSValue_isAnyInt(value))
                return false;
            value = doubleValue((double)JSValue_asAnyInt(value));
            format = FlushedInt52;
        } else if (BitVector_get(&entry->localsForcedDouble, i)) {
            if (!JSValue_isNumber(value))
                return false;
            value = doubleValue(asNumber(value));
            format = FlushedDouble;
        } else if (!toInt32IfWanted(&value, wanted))
            return false;
        if (!DFGAbstractValue_validateOSREntryValue(wanted, value, format))
            return false;
    }
    return true;
}

/// Word 6 - r of the answer is register r of the new frame. Behind it nothing can fail.
static uint64_t *fillBuffer(VM *vm, CallFrame *callFrame, CodeBlock *codeBlock, const DFGOSREntryData *entry, const DFGAbstractValue *expected, uint32_t arguments, uint32_t locals)
{
    const DFGJITCode *code = (const DFGJITCode *)(const void *)codeBlock->jitCode;
    const uint32_t frameSize = code->common.frameRegisterCount, maxFrameSize = frameSize > locals ? frameSize : locals;
    uint64_t *scratch = VM_scratchBufferForSize(vm, sizeof(uint64_t) * (2 + CallFrame_headerSizeInRegisters + (size_t)maxFrameSize))->values;
    scratch[0] = frameSize;
    const ExecutableMemoryHandle *memory = code->base.code;
    if ((const uint8_t *)entry->machineCode < memory->start || (const uint8_t *)entry->machineCode >= memory->start + memory->size)
        abort();
    scratch[1] = (uintptr_t)entry->machineCode;
    uint64_t *pivot = scratch + 2 + CallFrame_headerSizeInRegisters;
    for (int32_t i = -CallFrame_headerSizeInRegisters; i < (int32_t)locals; i++) {
        JSValue value = asanUnsafeJSValue(callFrame, -1 - i);
        if (i >= 0 && BitVector_get(&entry->localsForcedDouble, (uint32_t)i))
            value = bitsOf(asNumber(value));
        else if (i >= 0 && BitVector_get(&entry->localsForcedAnyInt, (uint32_t)i))
            value = (uint64_t)JSValue_asAnyInt(value) << Int52ShiftAmount;
        else if (i >= 0)
            toInt32IfWanted(&value, &expected[arguments + (uint32_t)i]);
        pivot[i] = value;
    }
    uint64_t *temporaryLocals = calloc((size_t)entry->reshufflings.size + 1, sizeof *temporaryLocals);
    if (!temporaryLocals)
        abort();
    Vector_for(&entry->reshufflings, i)
        temporaryLocals[i] = pivot[-1 - entry->reshufflings.data[i].fromOffset];
    Vector_for(&entry->reshufflings, i)
        pivot[-1 - entry->reshufflings.data[i].toOffset] = temporaryLocals[i];
    free(temporaryLocals);
    for (uint32_t i = 0; i < frameSize; i++) {
        if (!BitVector_get(&entry->machineStackUsed, i))
            pivot[i] = ValueEmpty;
    }
    const RegisterAtOffsetList *saved = RegisterAtOffsetList_dfgCalleeSaveRegisters(), *all = RegisterSet_vmCalleeSaveRegisterOffsets();
    const VMEntryRecord *record = vmEntryRecord(VM_fields(vm)->topEntryFrame);
    for (uint32_t i = 0; i < saved->count; i++) {
        const RegisterAtOffset *place = &saved->registers[i];
        if (RegisterSet_contains(RegisterSet_stackRegisters(), place->reg))
            continue;
        pivot[-1 - place->offset / (int32_t)sizeof(uint64_t)] = record->calleeSaveRegistersBuffer[RegisterAtOffsetList_find(all, place->reg)->offset / (int32_t)sizeof(uint64_t)];
    }
    pivot[-1 - CallFrameSlot_codeBlock] = (uintptr_t)codeBlock;
    return scratch;
}

void *DFG_prepareOSREntry(VM *vm, CallFrame *callFrame, CodeBlock *codeBlock, BytecodeIndex bytecodeIndex)
{
    assert(JITCode_isOptimizingJIT(CodeBlock_jitType(codeBlock)) && codeBlock->alternative && CodeBlock_jitType(codeBlock->alternative) == JITType_BaselineJIT);
    assert(dfgCommonOf(codeBlock)->isStillValid && !codeBlock->isJettisoned);
    if (!Options.useOSREntryToDFG)
        return NULL;
    if (bytecodeIndex)
        codeBlock->ownerExecutable->didTryToEnterInLoop = true;
    if (CodeBlock_jitType(codeBlock) != JITType_DFGJIT)
        return NULL;
    const DFGJITCode *code = (const DFGJITCode *)(const void *)codeBlock->jitCode;
    const DFGOSREntryData *entry = osrEntryDataForBytecodeIndex(code, bytecodeIndex);
    if (!entry)
        return NULL;
    const uint32_t arguments = entry->numberOfArguments, locals = entry->numberOfLocals;
    Arena arena;
    Arena_begin(&arena);
    DFGAbstractValue *expected = Arena_allocate(&arena, (arguments + locals + 1) * sizeof *expected);
    DFGOSREntryExpectedValues_decode(&arena, &entry->expectedValues, expected, arguments + locals);
    void *buffer = NULL;
    if (fits(callFrame, entry, expected, arguments, locals) && ensureStackCapacityFor(vm, callFrame, requiredRegisterCountForExecutionAndExit(&code->common)))
        buffer = fillBuffer(vm, callFrame, codeBlock, entry, expected, arguments, locals);
    Arena_end(&arena);
    return buffer;
}

/// Only the arguments are asked: the locals come through catchOSREntryBuffer, and the code asks them itself.
const void *DFG_prepareCatchOSREntry(VM *vm, CallFrame *callFrame, CodeBlock *baselineCodeBlock, CodeBlock *optimizedCodeBlock, BytecodeIndex bytecodeIndex)
{
    const JITType type = CodeBlock_jitType(optimizedCodeBlock);
    assert(JITCode_isOptimizingJIT(type) && dfgCommonOf(optimizedCodeBlock)->isStillValid && !optimizedCodeBlock->isJettisoned);
    if (!(type == JITType_DFGJIT ? Options.useOSREntryToDFG : Options.useOSREntryToFTL))
        return NULL;
    DFGCommonData *common = dfgCommonOf(optimizedCodeBlock);
    const DFGCatchEntrypointData *entrance = NULL;
    for (uint32_t i = 0; i < common->catchEntrypointCount && !entrance; i++)
        entrance = common->catchEntrypoints[i].bytecodeIndex == bytecodeIndex ? &common->catchEntrypoints[i] : NULL;
    if (!entrance)
        return NULL;
    for (uint32_t i = 0; i < entrance->argumentCount; i++) {
        const JSValue value = *CallFrame_r(callFrame, CallFrame_thisArgumentOffset + (int32_t)i);
        switch ((DFGFlushFormat)entrance->argumentFormats[i]) {
        case FlushedInt32:
            if (!JSValue_isInt32(value))
                return NULL;
            break;
        case FlushedCell:
            if (!JSValue_isCell(value))
                return NULL;
            break;
        case FlushedBoolean:
            if (!JSValue_isBoolean(value))
                return NULL;
            break;
        case DeadFlush:
        case FlushedJSValue:
            break;
        case FlushedInt52:
        case FlushedDouble:
        case ConflictingFlush:
            abort();
        }
    }
    if (!ensureStackCapacityFor(vm, callFrame, requiredRegisterCountForExecutionAndExit(common) + 1))
        return NULL;
    const JSInstruction instruction = JSInstructionStream_at(baselineCodeBlock->instructionsRawPointer, BytecodeIndex_offset(bytecodeIndex));
    assert(instruction.opcodeID == op_catch);
    OpCatch_Metadata *metadata = MetadataTable_get(baselineCodeBlock->metadata, op_catch, (uint32_t)instruction.metadataID);
    const ValueProfileAndVirtualRegisterBuffer *live = atomic_load_explicit(&metadata->buffer, memory_order_acquire);
    uint32_t count = 0;
    for (uint32_t i = 0; live && i < live->size; i++) {
        if (live->data[i].operand < 0)
            common->catchOSREntryBuffer->values[count++] = *CallFrame_r(callFrame, live->data[i].operand);
    }
    common->catchOSREntryBuffer->activeLength = sizeof(JSValue) * count;
    callFrame->codeBlock = optimizedCodeBlock;
    return entrance->machineCode;
}
