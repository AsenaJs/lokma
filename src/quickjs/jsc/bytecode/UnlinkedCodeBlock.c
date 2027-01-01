/// The text of a function as bytecode, without a realm: birth, marking, end. After bytecode/UnlinkedCodeBlock.cpp and UnlinkedCodeBlockGenerator.cpp of JavaScriptCore (two-clause BSD).
#include "CodeBlockWanted.h"
#include "heap.h"
#include "layout.h"
#include "OpcodesWithProfiles.h"
#include "StringImpl.h"
#include "jsc/runtime/JSCell.h"
#include <stdlib.h>
#include <string.h>

enum { maxAge = 7 };

static void *copyOf(const void *from, size_t count, size_t size, bool *failed)
{
    if (!count || !from)
        return NULL;
    void *result = malloc(count * size);
    if (!result)
        *failed = true;
    else
        memcpy(result, from, count * size);
    return result;
}

static JSType cellTypeOf(uint8_t codeType)
{
    switch ((CodeType)codeType) {
    case GlobalCode: return UnlinkedProgramCodeBlockType;
    case EvalCode: return UnlinkedEvalCodeBlockType;
    case ModuleCode: return UnlinkedModuleProgramCodeBlockType;
    case FunctionCode: return UnlinkedFunctionCodeBlockType;
    }
    __builtin_trap();
}

static void freeTables(UnlinkedCodeBlock *u)
{
    for (uint32_t i = 0; u->unlinkedSwitchJumpTables && i < u->switchJumpTableCount; i++)
        free(u->unlinkedSwitchJumpTables[i].branchOffsets);
    for (uint32_t i = 0; u->unlinkedStringSwitchJumpTables && i < u->stringSwitchJumpTableCount; i++)
        free(u->unlinkedStringSwitchJumpTables[i].offsetTable);
    for (uint32_t i = 0; u->bitVectors && i < u->bitVectorCount; i++)
        free(u->bitVectors[i].words);
    free(u->unlinkedSwitchJumpTables);
    free(u->unlinkedStringSwitchJumpTables);
    free(u->bitVectors);
    free(u->instructions);
    free(u->constantRegisters);
    free(u->constantsSourceCodeRepresentation);
    free(u->identifiers);
    free(u->functionDecls);
    free(u->functionExprs);
    free(u->exceptionHandlers);
    free(u->outOfLineJumpTargets);
    free(u->opProfileControlFlowBytecodeOffsets);
    free(u->loopHints);
    free(u->declarations);
    for (uint32_t i = 0; u->constantIdentifierSets && i < u->constantIdentifierSetCount; i++)
        free(u->constantIdentifierSets[i].names);
    free(u->constantIdentifierSets);
    free(u->binaryArithProfiles);
    free(u->unaryArithProfiles);
    free(u->valueProfiles);
    free(u->arrayProfiles);
    free(u->exitProfile);
}

/// UnlinkedCode.c.
void UnlinkedCodeBlock_retainSource(VM *vm, UnlinkedCodeBlock *u);
void UnlinkedCodeBlock_releaseSource(VM *vm, UnlinkedCodeBlock *u);
static void refName(VM *vm, JSAtom name) { JS_DupAtomRT(vm, name); }
static void countNames(VM *vm, const UnlinkedCodeBlock *u, bool isRef)
{
    void (*each)(VM *vm, JSAtom name) = isRef ? refName : JS_FreeAtomRT;
    for (uint32_t i = 0; u->identifiers && i < u->identifierCount; i++)
        each(vm, u->identifiers[i]);
    for (uint32_t i = 0; u->declarations && i < u->declarationCount; i++)
        each(vm, u->declarations[i].name);
    for (uint32_t i = 0; u->constantIdentifierSets && i < u->constantIdentifierSetCount; i++) {
        for (uint32_t k = 0; u->constantIdentifierSets[i].names && k < u->constantIdentifierSets[i].count; k++)
            each(vm, u->constantIdentifierSets[i].names[k]);
    }
    for (uint32_t i = 0; u->unlinkedStringSwitchJumpTables && i < u->stringSwitchJumpTableCount; i++) {
        for (uint32_t k = 0; u->unlinkedStringSwitchJumpTables[i].offsetTable && k < u->unlinkedStringSwitchJumpTables[i].size; k++)
            isRef ? (void)StringImpl_ref(u->unlinkedStringSwitchJumpTables[i].offsetTable[k].key) : StringImpl_deref(vm, u->unlinkedStringSwitchJumpTables[i].offsetTable[k].key);
    }
}

static size_t sizeInBytes(const UnlinkedCodeBlock *u)
{
    size_t size = u->instructionsSize + (size_t)u->constantRegisterCount * sizeof *u->constantRegisters + (size_t)u->identifierCount * sizeof *u->identifiers;
    if (u->constantsSourceCodeRepresentation)
        size += u->constantRegisterCount;
    if (u->metadata)
        size += UnlinkedMetadataTable_sizeInBytesForGC(u->metadata);
    if (u->expressionInfo)
        size += ExpressionInfo_byteSize(u->expressionInfo);
    size += ((size_t)u->functionDeclCount + u->functionExprCount) * sizeof *u->functionDecls + (size_t)u->exceptionHandlerCount * sizeof *u->exceptionHandlers;
    size += (size_t)u->switchJumpTableCount * sizeof *u->unlinkedSwitchJumpTables + (size_t)u->stringSwitchJumpTableCount * sizeof *u->unlinkedStringSwitchJumpTables;
    for (uint32_t i = 0; u->unlinkedSwitchJumpTables && i < u->switchJumpTableCount; i++) {
        if (u->unlinkedSwitchJumpTables[i].branchOffsets)
            size += (size_t)u->unlinkedSwitchJumpTables[i].size * sizeof(int32_t);
    }
    for (uint32_t i = 0; u->unlinkedStringSwitchJumpTables && i < u->stringSwitchJumpTableCount; i++) {
        if (u->unlinkedStringSwitchJumpTables[i].offsetTable)
            size += (size_t)u->unlinkedStringSwitchJumpTables[i].size * sizeof *u->unlinkedStringSwitchJumpTables[i].offsetTable;
    }
    size += (size_t)u->bitVectorCount * sizeof *u->bitVectors;
    for (uint32_t i = 0; u->bitVectors && i < u->bitVectorCount; i++) {
        if (u->bitVectors[i].words)
            size += (size_t)((u->bitVectors[i].bits + 63) / 64) * sizeof(uint64_t);
    }
    size += (size_t)u->constantIdentifierSetCount * sizeof *u->constantIdentifierSets;
    for (uint32_t i = 0; u->constantIdentifierSets && i < u->constantIdentifierSetCount; i++) {
        if (u->constantIdentifierSets[i].names)
            size += (size_t)u->constantIdentifierSets[i].count * sizeof(JSAtom);
    }
    size += (size_t)u->declarationCount * sizeof *u->declarations;
    size += (size_t)u->opProfileControlFlowBytecodeOffsetCount * sizeof *u->opProfileControlFlowBytecodeOffsets + (size_t)u->loopHintCount * sizeof *u->loopHints;
    size += (size_t)u->outOfLineJumpTargetCount * sizeof *u->outOfLineJumpTargets;
    if (u->binaryArithProfiles)
        size += (size_t)u->binaryArithProfileCount * sizeof *u->binaryArithProfiles;
    if (u->unaryArithProfiles)
        size += (size_t)u->unaryArithProfileCount * sizeof *u->unaryArithProfiles;
    if (u->arrayProfiles)
        size += (size_t)u->arrayProfileCount * sizeof *u->arrayProfiles;
    if (u->exitProfile)
        size += (size_t)u->exitProfileCount * sizeof *u->exitProfile;
    return size;
}

static int byText(const void *a, const void *b)
{
    typedef __typeof__(*(((UnlinkedStringJumpTable *)0)->offsetTable)) StringJumpCase;
    return StringView_compare(StringImpl_view(((const StringJumpCase *)a)->key), StringImpl_view(((const StringJumpCase *)b)->key));
}

UnlinkedCodeBlock *UnlinkedCodeBlock_create(VM *vm, const UnlinkedCodeBlock *from)
{
    bool failed = false;
    UnlinkedCodeBlock copy = *from;
#define COPY(field, count) copy.field = copyOf(from->field, from->count, sizeof *from->field, &failed)
    COPY(instructions, instructionsSize);
    COPY(constantRegisters, constantRegisterCount);
    COPY(constantsSourceCodeRepresentation, constantRegisterCount);
    COPY(identifiers, identifierCount);
    COPY(functionDecls, functionDeclCount);
    COPY(functionExprs, functionExprCount);
    COPY(exceptionHandlers, exceptionHandlerCount);
    COPY(unlinkedSwitchJumpTables, switchJumpTableCount);
    COPY(unlinkedStringSwitchJumpTables, stringSwitchJumpTableCount);
    COPY(outOfLineJumpTargets, outOfLineJumpTargetCount);
    COPY(bitVectors, bitVectorCount);
    COPY(opProfileControlFlowBytecodeOffsets, opProfileControlFlowBytecodeOffsetCount);
    COPY(loopHints, loopHintCount);
    COPY(declarations, declarationCount);
    COPY(constantIdentifierSets, constantIdentifierSetCount);
    COPY(binaryArithProfiles, binaryArithProfileCount);
    COPY(unaryArithProfiles, unaryArithProfileCount);
    copy.arrayProfiles = NULL;
#undef COPY
    copy.valueProfiles = NULL;
    copy.exitProfile = NULL;
    copy.exitProfileCount = 0;
    copy.unlinkedBaselineCode = NULL;
    copy.age = 0;
    copy.quickFTLTierUp = 0;
    copy.lock = (Lock){ 0 };
    for (uint32_t i = 0; copy.unlinkedSwitchJumpTables && i < copy.switchJumpTableCount; i++)
        copy.unlinkedSwitchJumpTables[i].branchOffsets = NULL;
    for (uint32_t i = 0; copy.unlinkedStringSwitchJumpTables && i < copy.stringSwitchJumpTableCount; i++)
        copy.unlinkedStringSwitchJumpTables[i].offsetTable = NULL;
    for (uint32_t i = 0; copy.bitVectors && i < copy.bitVectorCount; i++)
        copy.bitVectors[i].words = NULL;
    for (uint32_t i = 0; copy.constantIdentifierSets && i < copy.constantIdentifierSetCount; i++)
        copy.constantIdentifierSets[i].names = NULL;
    for (uint32_t i = 0; !failed && copy.unlinkedSwitchJumpTables && i < copy.switchJumpTableCount; i++)
        copy.unlinkedSwitchJumpTables[i].branchOffsets = copyOf(from->unlinkedSwitchJumpTables[i].branchOffsets, from->unlinkedSwitchJumpTables[i].size, sizeof(int32_t), &failed);
    for (uint32_t i = 0; !failed && copy.unlinkedStringSwitchJumpTables && i < copy.stringSwitchJumpTableCount; i++) {
        UnlinkedStringJumpTable *table = &copy.unlinkedStringSwitchJumpTables[i];
        table->offsetTable = copyOf(from->unlinkedStringSwitchJumpTables[i].offsetTable, table->size, sizeof *table->offsetTable, &failed);
        if (table->offsetTable && table->size)
            qsort(table->offsetTable, table->size, sizeof *table->offsetTable, byText);
    }
    for (uint32_t i = 0; !failed && copy.bitVectors && i < copy.bitVectorCount; i++)
        copy.bitVectors[i].words = copyOf(from->bitVectors[i].words, (from->bitVectors[i].bits + 63) / 64, sizeof(uint64_t), &failed);
    for (uint32_t i = 0; !failed && copy.constantIdentifierSets && i < copy.constantIdentifierSetCount; i++)
        copy.constantIdentifierSets[i].names = copyOf(from->constantIdentifierSets[i].names, from->constantIdentifierSets[i].count, sizeof(JSAtom), &failed);
    if (failed) {
        freeTables(&copy);
        return NULL;
    }
    countNames(vm, &copy, true);
    if (copy.sourceURL || copy.sourceText)
        UnlinkedCodeBlock_retainSource(vm, &copy);
    Structure *structure = VM_structureForCellType(vm, cellTypeOf(from->codeType));
    UnlinkedCodeBlock *u = VM_allocateCellFor(vm, structure);
    memcpy((char *)u + sizeof u->cell, (char *)&copy + sizeof u->cell, sizeof *u - sizeof u->cell);
    JSCell_initialize(&u->cell, structure);
    u->quickDFGTierUp = TriState_Indeterminate;
    ExecutionCounter_setNewThreshold(&u->llintExecuteCounter, CountingForBaseline, UnlinkedCodeBlock_thresholdForJIT(u, Options.thresholdForJITAfterWarmUp), NULL);
    Heap_reportExtraMemoryAllocated(vm, &u->cell, sizeInBytes(u));
    return JSCell_finishCreation(vm, u);
}

bool UnlinkedCodeBlock_readyProfiles(UnlinkedCodeBlock *u)
{
    const size_t values = (size_t)u->numParameters + (u->metadata ? u->metadata->numValueProfiles : 0);
    if (values && !u->valueProfiles && !(u->valueProfiles = calloc(values, sizeof *u->valueProfiles)))
        return false;
    return !u->arrayProfileCount || u->arrayProfiles || (u->arrayProfiles = calloc(u->arrayProfileCount, sizeof *u->arrayProfiles));
}

bool UnlinkedCodeBlock_allocateSharedProfiles(UnlinkedCodeBlock *u, uint32_t numBinaryArithProfiles, uint32_t numUnaryArithProfiles)
{
    uint32_t arrays = 0;
    if (u->metadata && u->metadata->hasMetadata) {
#define COUNT(op, Metadata, field) arrays += UnlinkedMetadataTable_numEntries(u->metadata, op_##op);
        FOR_EACH_OPCODE_WITH_ARRAY_PROFILE_IN(COUNT)
#undef COUNT
    }
    free(u->arrayProfiles);
    free(u->binaryArithProfiles);
    free(u->unaryArithProfiles);
    u->arrayProfiles = arrays ? calloc(arrays, sizeof *u->arrayProfiles) : NULL;
    u->binaryArithProfiles = numBinaryArithProfiles ? calloc(numBinaryArithProfiles, sizeof *u->binaryArithProfiles) : NULL;
    u->unaryArithProfiles = numUnaryArithProfiles ? calloc(numUnaryArithProfiles, sizeof *u->unaryArithProfiles) : NULL;
    u->arrayProfileCount = u->arrayProfiles ? arrays : 0;
    u->binaryArithProfileCount = u->binaryArithProfiles ? numBinaryArithProfiles : 0;
    u->unaryArithProfileCount = u->unaryArithProfiles ? numUnaryArithProfiles : 0;
    return u->arrayProfileCount == arrays && u->binaryArithProfileCount == numBinaryArithProfiles && u->unaryArithProfileCount == numUnaryArithProfiles;
}

int32_t UnlinkedCodeBlock_thresholdForJIT(const UnlinkedCodeBlock *u, int32_t threshold)
{
    switch (u->metadata ? (TriState)u->metadata->didOptimize : TriState_Indeterminate) {
    case TriState_Indeterminate: return threshold;
    case TriState_False: return threshold * 4;
    case TriState_True: return threshold / 2;
    }
    __builtin_trap();
}

void UnlinkedCodeBlock_visitChildren(JSCell *cell, SlotVisitor *v)
{
    UnlinkedCodeBlock *u = (UnlinkedCodeBlock *)cell;
    JSCell_visitChildren(cell, v);
    Lock_lock(&u->lock);
    if (u->age < maxAge)
        u->age++;
    for (uint32_t i = 0; i < u->functionDeclCount; i++) {
        if (u->functionDecls[i])
            SlotVisitor_appendCell(v, u->functionDecls[i]);
    }
    for (uint32_t i = 0; i < u->functionExprCount; i++) {
        if (u->functionExprs[i])
            SlotVisitor_appendCell(v, u->functionExprs[i]);
    }
    for (uint32_t i = 0; i < u->constantRegisterCount; i++)
        SlotVisitor_append(v, u->constantRegisters[i]);
    SlotVisitor_reportExtraMemoryVisited(v, sizeInBytes(u));
    Lock_unlock(&u->lock);
}

void UnlinkedCodeBlock_destroy(VM *vm, JSCell *cell)
{
    UnlinkedCodeBlock *u = (UnlinkedCodeBlock *)cell;
    if (u->sourceURL || u->sourceText)
        UnlinkedCodeBlock_releaseSource(vm, u);
    if (u->unlinkedBaselineCode)
        JITCode_deref(vm, &u->unlinkedBaselineCode->base);
    BytecodeLivenessAnalysis *liveness = atomic_load_explicit(&u->liveness, memory_order_acquire);
    if (liveness)
        BytecodeLivenessAnalysis_destroy(liveness);
    if (u->expressionInfo)
        ExpressionInfo_destroy(u->expressionInfo);
    if (u->metadata)
        UnlinkedMetadataTable_deref(u->metadata);
    countNames(vm, u, false);
    freeTables(u);
}
