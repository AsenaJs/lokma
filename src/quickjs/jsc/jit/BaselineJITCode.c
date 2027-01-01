/// Code of Baseline, and what one CodeBlock adds to it. After jit/BaselineJITCode.cpp and .h, jit/JITCodeMap.h of JavaScriptCore (two-clause BSD).
#include "baseline.h"
#include "JITMathICHolder.h"
#include "RegisterSet.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

const void *JITCodeMap_find(const JITCodeMap *m, const uint8_t *codeStart, BytecodeIndex index)
{
    uint32_t low = 0, high = m->size;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (m->bytecodeIndices[middle] < index)
            low = middle + 1;
        else
            high = middle;
    }
    return low < m->size && m->bytecodeIndices[low] == index ? codeStart + m->codeOffsets[low] : NULL;
}

static const uint8_t *codeStart(const BaselineJITCode *code) { return code->base.code->start; }
const void *BaselineJITCode_getCallLinkDoneLocationForBytecodeIndex(const BaselineJITCode *code, BytecodeIndex index)
{
    uint32_t low = 0, high = code->unlinkedCallCount;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (code->unlinkedCalls[middle].bytecodeIndex < index)
            low = middle + 1;
        else
            high = middle;
    }
    return low < code->unlinkedCallCount && code->unlinkedCalls[low].bytecodeIndex == index ? codeStart(code) + code->unlinkedCalls[low].doneOffset : NULL;
}
const void *BaselineJITCode_getPropertyInlineCacheDoneLocationForBytecodeIndex(const BaselineJITCode *code, BytecodeIndex index)
{
    for (uint32_t i = 0; i < code->unlinkedPropertyInlineCacheCount; i++)
        if (code->unlinkedPropertyInlineCaches[i].bytecodeIndex == index)
            return codeStart(code) + code->unlinkedPropertyInlineCaches[i].doneOffset;
    return NULL;
}

BaselineJITData *BaselineJITData_create(CodeBlock *codeBlock, uint32_t propertyCacheCount, uint32_t constantCount)
{
    size_t front = propertyCacheCount * sizeof(HandlerPropertyInlineCache);
    char *memory = calloc(1, front + sizeof(BaselineJITData) + constantCount * sizeof(void *));
    if (!memory)
        abort();
    BaselineJITData *data = (BaselineJITData *)(void *)(memory + front);
    data->globalObject = codeBlock->globalObject;
    data->stackOffset = JIT_stackPointerOffsetFor(codeBlock->unlinkedCode) * (intptr_t)sizeof(JSValue);
    data->propertyCacheCount = propertyCacheCount;
    data->constantCount = constantCount;
    return data;
}
void BaselineJITData_destroyPropertyInlineCaches(BaselineJITData *data);
void BaselineJITCode_forEachPropertyInlineCache(JITCode *jitCode, CodeBlock *code, void (*each)(void *opaque, PropertyInlineCache *cache), void *opaque);
void BaselineJITData_destroy(BaselineJITData *data)
{
    if (!data)
        return;
    BaselineJITData_destroyPropertyInlineCaches(data);
    free((char *)data - data->propertyCacheCount * sizeof(HandlerPropertyInlineCache));
}

void BaselineJITCode_destroyMathICs(VM *vm, JITMathIC *add, JITMathIC *mul, JITMathIC *neg, JITMathIC *sub)
{
    MathICHolder_destroy(vm, add);
    MathICHolder_destroy(vm, mul);
    MathICHolder_destroy(vm, neg);
    MathICHolder_destroy(vm, sub);
}
static void destroy(VM *vm, JITCode *base)
{
    BaselineJITCode *code = (BaselineJITCode *)base;
    BaselineJITCode_destroyMathICs(vm, code->addICs, code->mulICs, code->negICs, code->subICs);
    if (base->code)
        ExecutableMemoryHandle_deref(vm, base->code);
    free(code->jitCodeMap.bytecodeIndices);
    free(code->jitCodeMap.codeOffsets);
    free(code->unlinkedCalls);
    free(code->unlinkedPropertyInlineCaches);
    free(code->constantPool);
    if (code->switchJumpTables)
        free(code->switchJumpTables[0].ctiOffsets);
    if (code->stringSwitchJumpTables)
        free(code->stringSwitchJumpTables[0].ctiOffsets);
    free(code->switchJumpTables);
    free(code->stringSwitchJumpTables);
    free(code);
}
static CodeOrigin codeOriginFor(JITCode *code, CallSiteIndex index)
{
    (void)code;
    return (CodeOrigin){ .bytecodeIndex = BytecodeIndex_make(index, 0) };
}
static size_t sizeInBytes(const JITCode *base)
{
    const BaselineJITCode *code = (const BaselineJITCode *)base;
    return code->constantPoolSize * sizeof(void *) + code->unlinkedPropertyInlineCacheCount * sizeof(HandlerPropertyInlineCache) + sizeof(BaselineJITData);
}
/// The caches and links of a place are Baseline's access's: forEachPropertyInlineCache and forEachCallLinkInfo come with them.
const JITCodeMethods baselineJITCodeMethods = { .destroy = destroy, .codeOriginFor = codeOriginFor, .sizeInBytes = sizeInBytes, .forEachPropertyInlineCache = BaselineJITCode_forEachPropertyInlineCache };

CodeOrigin CodeBlock_codeOrigin(CodeBlock *code, CallSiteIndex index) { return code->jitCode->vtable->codeOriginFor(code->jitCode, index); }
int32_t stackPointerOffsetFor(const UnlinkedCodeBlock *unlinkedCode) { return JIT_stackPointerOffsetFor(unlinkedCode); }

#include "ftl.h"
/// UnwindFunctor::copyCalleeSavesToEntryFrameCalleeSavesBuffer (interpreter/Interpreter.cpp, two-clause BSD). FTL has a list for each code, in its JITCode.
void CodeBlock_copyCalleeSavesToBuffer(const CodeBlock *codeBlock, const CallFrame *frame, uint64_t *calleeSaveRegistersBuffer)
{
    const RegisterAtOffsetList *saved = CodeBlock_jitType(codeBlock) == JITType_DFGJIT ? RegisterAtOffsetList_dfgCalleeSaveRegisters() : RegisterAtOffsetList_llintBaselineCalleeSaveRegisters();
    const RegisterAtOffsetList *all = RegisterSet_vmCalleeSaveRegisterOffsets();
    const RegisterAtOffset *registers = saved->registers;
    uint32_t count = saved->count;
    if (CodeBlock_jitType(codeBlock) == JITType_FTLJIT) {
        const FTLJITCode *code = (const FTLJITCode *)(const void *)codeBlock->jitCode;
        registers = code->calleeSaves, count = code->calleeSaveCount;
    }
    for (uint32_t i = 0; i < count; i++) {
        const RegisterAtOffset *place = RegisterAtOffsetList_find(all, registers[i].reg);
        if (place)
            memcpy((char *)calleeSaveRegistersBuffer + place->offset, (const char *)frame + registers[i].offset, sizeof(uint64_t));
    }
}
