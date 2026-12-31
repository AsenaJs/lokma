#include "CodeLife.h"

static uint32_t codeBlockLowerBound(const CodeLife *life, uintptr_t address)
{
    uint32_t first = 0, end = life->codeBlocks.count;
    while (first < end) {
        uint32_t mid = first + (end - first) / 2;
        if ((uintptr_t)life->codeBlocks.data[mid] < address)
            first = mid + 1;
        else
            end = mid;
    }
    return first;
}

bool CodeBlockSet_contains(const CodeLife *life, const CodeBlock *candidate)
{
    uint32_t i = codeBlockLowerBound(life, (uintptr_t)candidate);
    return i < life->codeBlocks.count && life->codeBlocks.data[i] == candidate;
}

void CodeBlockSet_add(VM *vm, CodeBlock *code)
{
    CodeLife_initialize(vm);
    CodeLife *life = *VM_codeLife(vm);
    Lock_lock(&life->codeBlocksLock);
    uint32_t count = life->codeBlocks.count;
    uint32_t index = codeBlockLowerBound(life, (uintptr_t)code);
    if (index == count || life->codeBlocks.data[index] != code) {
        CodeBlock **data = CodeLife_grown(life->codeBlocks.data, &life->codeBlocks.capacity, count, sizeof *data);
        life->codeBlocks.data = data;
        for (uint32_t i = count; i > index; i--) {
            data[i] = data[i - 1];
            data[i]->indexInCodeBlockSet = i;
        }
        data[index] = code;
        code->indexInCodeBlockSet = index;
        life->codeBlocks.count++;
    }
    Lock_unlock(&life->codeBlocksLock);
}

static void forgetCodeBlock(CodeBlock **data, uint32_t *count, CodeBlock *code)
{
    for (uint32_t i = 0; i < *count; i++) {
        if (data[i] == code) {
            data[i] = data[--*count];
            return;
        }
    }
}

void CodeBlockSet_remove(VM *vm, CodeBlock *code)
{
    CodeLife *life = *VM_codeLife(vm);
    Lock_lock(&life->codeBlocksLock);
    CodeBlock **data = life->codeBlocks.data;
    uint32_t index = code->indexInCodeBlockSet;
    if (index < life->codeBlocks.count && data[index] == code) {
        life->codeBlocks.count--;
        for (uint32_t i = index; i < life->codeBlocks.count; i++) {
            data[i] = data[i + 1];
            data[i]->indexInCodeBlockSet = i;
        }
        code->indexInCodeBlockSet = UINT32_MAX;
        forgetCodeBlock(life->executing.data, &life->executing.count, code);
        if (code->isInCodeBlockSpaceSet) {
            forgetCodeBlock(life->visited.data, &life->visited.count, code);
            code->isInCodeBlockSpaceSet = false;
        }
    }
    Lock_unlock(&life->codeBlocksLock);
}

bool CodeBlockSet_isCurrentlyExecuting(VM *vm, CodeBlock *code)
{
    CodeLife *life = *VM_codeLife(vm);
    if (!life)
        return false;
    for (uint32_t i = 0; i < life->executing.count; i++) {
        if (life->executing.data[i] == code)
            return true;
    }
    return false;
}

void CodeBlockSet_mark(VM *vm, void *candidate)
{
    CodeLife *life = *VM_codeLife(vm);
    if (!life || !CodeBlockSet_contains(life, candidate) || CodeBlockSet_isCurrentlyExecuting(vm, candidate))
        return;
    life->executing.data = CodeLife_grown(life->executing.data, &life->executing.capacity, life->executing.count, sizeof *life->executing.data);
    life->executing.data[life->executing.count++] = candidate;
}

void CodeBlockSet_didVisit(VM *vm, CodeBlock *code)
{
    if (code->isInCodeBlockSpaceSet)
        return;
    CodeLife *life = *VM_codeLife(vm);
    life->visited.data = CodeLife_grown(life->visited.data, &life->visited.capacity, life->visited.count, sizeof *life->visited.data);
    life->visited.data[life->visited.count++] = code;
    code->isInCodeBlockSpaceSet = true;
    code->ownDataReconciledAtGCEnd = false;
    code->callLinkInfosNeedReconciliationAtGCEnd = true;
    code->jitInlineCachesNeedReconciliationAtGCEnd = true;
}

static void reconcileVisitedCode(VM *vm, CollectionScope scope)
{
    (void)scope;
    CodeLife *life = *VM_codeLife(vm);
    if (!life)
        return;
    for (uint32_t i = 0; i < life->visited.count; i++)
        CodeBlock_reconcileOwnDataAtGCEnd(vm, life->visited.data[i]);
}

static void finalizeVisitedCode(VM *vm, CollectionScope scope)
{
    CodeLife *life = *VM_codeLife(vm);
    if (!life)
        return;
    for (uint32_t i = 0; i < life->visited.count; i++) {
        CodeBlock *code = life->visited.data[i];
        CodeBlock_finalizeUnconditionally(vm, code, scope);
        code->isInCodeBlockSpaceSet = false;
    }
    life->visited.count = 0;
}

static void barrierExecutingCode(VM *vm, CollectionScope scope)
{
    (void)scope;
    CodeLife *life = *VM_codeLife(vm);
    if (!life)
        return;
    for (uint32_t i = 0; i < life->executing.count; i++) {
        if (Heap_isMarked(life->executing.data[i]))
            Heap_writeBarrierOwner(vm, life->executing.data[i]);
    }
    life->executing.count = 0;
}

void CodeBlockSet_registerPasses(void)
{
    Heap_registerEndOfCollectionPass(End_reconcileCodeBlockOwnData, reconcileVisitedCode);
    Heap_registerEndOfCollectionPass(End_codeBlocks, finalizeVisitedCode);
    Heap_registerEndOfCollectionPass(End_barrierForExecutingCodeBlocks, barrierExecutingCode);
}
