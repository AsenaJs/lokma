#include "CodeLife.h"

void *CodeLife_grown(void *data, uint32_t *capacity, uint32_t count, size_t size)
{
    if (count < *capacity)
        return data;
    uint32_t next = count > UINT32_MAX / 2 ? UINT32_MAX : count ? count * 2 : 8;
    if (next <= count || size > SIZE_MAX / next)
        crashBecauseMemoryIsExhausted("code lifetime list capacity");
    void *result = realloc(data, next * size);
    if (!result)
        crashBecauseMemoryIsExhausted("code lifetime list");
    *capacity = next;
    return result;
}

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

static void registerCodeBlockPasses(void);

void CodeBlockSet_add(CodeLife *life, CodeBlock *code)
{
    Lock_lock(&life->codeBlocksLock);
    uint32_t count = life->codeBlocks.count;
    if (!life->codeBlocks.capacity)
        registerCodeBlockPasses();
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

static void forgetCodeBlock(CodeBlockList *list, CodeBlock *code)
{
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->data[i] == code) {
            list->data[i] = list->data[--list->count];
            return;
        }
    }
}

void CodeBlockSet_remove(CodeLife *life, CodeBlock *code)
{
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
        forgetCodeBlock(&life->currentlyExecuting, code);
        if (code->isInCodeBlockSpaceSet) {
            forgetCodeBlock(&life->visited, code);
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
    for (uint32_t i = 0; i < life->currentlyExecuting.count; i++) {
        if (life->currentlyExecuting.data[i] == code)
            return true;
    }
    return false;
}

static void appendCodeBlock(CodeBlockList *list, CodeBlock *code)
{
    list->data = CodeLife_grown(list->data, &list->capacity, list->count, sizeof *list->data);
    list->data[list->count++] = code;
}

void CodeBlockSet_mark(VM *vm, void *candidate)
{
    CodeLife *life = *VM_codeLife(vm);
    if (!life || !CodeBlockSet_contains(life, candidate) || CodeBlockSet_isCurrentlyExecuting(vm, candidate))
        return;
    appendCodeBlock(&life->currentlyExecuting, candidate);
}

void CodeBlockSet_didVisit(VM *vm, CodeBlock *code)
{
    if (code->isInCodeBlockSpaceSet)
        return;
    CodeLife *life = *VM_codeLife(vm);
    appendCodeBlock(&life->visited, code);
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
    for (uint32_t i = 0; i < life->currentlyExecuting.count; i++) {
        if (Heap_isMarked(life->currentlyExecuting.data[i]))
            Heap_writeBarrierOwner(vm, life->currentlyExecuting.data[i]);
    }
    life->currentlyExecuting.count = 0;
}

static void registerCodeBlockPasses(void)
{
    Heap_registerEndOfCollectionPass(End_reconcileCodeBlockOwnData, reconcileVisitedCode);
    Heap_registerEndOfCollectionPass(End_codeBlocks, finalizeVisitedCode);
    Heap_registerEndOfCollectionPass(End_barrierForExecutingCodeBlocks, barrierExecutingCode);
}
