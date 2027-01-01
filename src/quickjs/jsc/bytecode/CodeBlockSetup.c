/// A CodeBlock gets the code of Baseline, and what it owns beside it. After CodeBlock::setupWithUnlinkedBaselineCode of bytecode/CodeBlock.cpp of JavaScriptCore (three-clause BSD).
#include "baseline.h"
#include "executable.h"
#include "inline_cache.h"
#include "options.h"
#include <assert.h>

/// Tier-supplied hooks: weak references so core builds without JIT/DFG tiers link cleanly.
__attribute__((weak)) void DFGJITData_destroy(VM *vm, void *data);
__attribute__((weak)) BaselineJITData *BaselineJITData_create(CodeBlock *codeBlock, uint32_t propertyCacheCount, uint32_t constantCount);
__attribute__((weak)) void BaselineJITData_destroy(BaselineJITData *data);
__attribute__((weak)) const void *JITCodeMap_find(const JITCodeMap *m, const uint8_t *codeStart, BytecodeIndex index);
__attribute__((weak)) void HandlerPropertyInlineCache_initializeFromUnlinked(HandlerPropertyInlineCache *cache, VM *vm, CodeBlock *code, const BaselineUnlinkedPropertyInlineCache *unlinked);

void CodeBlock_destroyJITData(VM *vm, CodeBlock *code)
{
    if (CodeBlock_jitType(code) == JITType_DFGJIT) {
        if (code->jitData) {
            if (!DFGJITData_destroy)
                __builtin_trap();
            DFGJITData_destroy(vm, code->jitData);
        }
        code->jitData = NULL;
        return;
    }
    assert(CodeBlock_jitType(code) == JITType_BaselineJIT);
    if (!BaselineJITData_destroy)
        __builtin_trap();
    BaselineJITData_destroy(code->jitData);
    code->jitData = NULL;
}

static void setJITCode(CodeBlock *code, JITCode *jitCode)
{
    JITCode *old = code->jitCode;
    JITCode_ref(jitCode);
    __atomic_store_n(&code->jitCode, jitCode, __ATOMIC_RELEASE);
    if (old)
        JITCode_deref(code->vm, old);
}

/// Takes a count of its own for the CodeBlock, and one for the text if the code can be shared.
void CodeBlock_setupWithUnlinkedBaselineCode(CodeBlock *code, BaselineJITCode *jitCode)
{
    setJITCode(code, &jitCode->base);
    if (code->exceptionHandlerCount && !JITCodeMap_find)
        __builtin_trap();
    for (uint32_t i = 0; i < code->exceptionHandlerCount; i++)
        code->exceptionHandlers[i].nativeCode = JITCodeMap_find(&jitCode->jitCodeMap, jitCode->base.code->start, BytecodeIndex_make(code->exceptionHandlers[i].target, 0));

    assert(!code->jitData);
    if (!BaselineJITData_create)
        __builtin_trap();
    BaselineJITData *data = BaselineJITData_create(code, jitCode->unlinkedPropertyInlineCacheCount, jitCode->constantPoolSize);
    if (jitCode->unlinkedPropertyInlineCacheCount && !HandlerPropertyInlineCache_initializeFromUnlinked)
        __builtin_trap();
    for (uint32_t i = 0; i < jitCode->unlinkedPropertyInlineCacheCount; i++)
        HandlerPropertyInlineCache_initializeFromUnlinked(BaselineJITData_propertyCache(data, i), code->vm, code, &jitCode->unlinkedPropertyInlineCaches[i]);
    for (uint32_t i = 0; i < jitCode->constantPoolSize; i++) {
        const JITConstant *entry = &jitCode->constantPool[i];
        switch ((JITConstantType)entry->type) {
        case JITConstant_FunctionDecl: data->constants[i] = code->functionDecls[entry->index]; break;
        case JITConstant_FunctionExpr: data->constants[i] = code->functionExprs[entry->index]; break;
        }
    }
    __atomic_store_n(&code->jitData, data, __ATOMIC_RELEASE);
    CodeBlock_optimizeAfterWarmUp(code);

    UnlinkedCodeBlock *text = code->unlinkedCode;
    if (jitCode->isShareable && Options.useBaselineJITCodeSharing) {
        Lock_lock(&text->lock);
        if (!text->unlinkedBaselineCode) {
            JITCode_ref(&jitCode->base);
            text->unlinkedBaselineCode = jitCode;
        }
        Lock_unlock(&text->lock);
    }
}
