/// Baseline: the walk over the bytecode, the head and the end of the code, linking. After jit/JIT.cpp of JavaScriptCore (two-clause BSD).
#include "baseline.h"
#include "executable.h"
#include "options.h"
#include "thunks.h"
#include "AssemblerBuffer.h"
#include "AssemblyHelpers.h"
#include "JITMathICHolder.h"
#include "JITOpcodeList.h"
#include "RegisterSet.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

_Atomic uint32_t JIT_missingOpcodeCounts[numOpcodeIDs];

#define ONE(name) JITEmitter JIT_emit_op_##name;
FOR_EACH_JIT_EMIT(ONE) FOR_EACH_JIT_EMIT_WITH_SLOW(ONE) FOR_EACH_JIT_EMIT_WITH_SLOW_PATH(ONE)
#undef ONE
#define ONE(name) extern SlowPathFunction slow_path_##name;
FOR_EACH_JIT_EMIT_WITH_SLOW_PATH(ONE) FOR_EACH_JIT_SLOW_PATH_ONLY(ONE)
#undef ONE
#define ONE(name) JITEmitter JIT_emitSlow_op_##name;
FOR_EACH_JIT_EMIT_WITH_SLOW(ONE)
#undef ONE

#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wswitch"
JITOpcode JIT_opcode(OpcodeID opcode)
{
    switch (opcode) {
#define ONE(name) case op_##name: return (JITOpcode){ .emit = JIT_emit_op_##name };
    FOR_EACH_JIT_EMIT(ONE)
#undef ONE
#define ONE(name) case op_##name: return (JITOpcode){ .emit = JIT_emit_op_##name, .emitSlow = JIT_emitSlow_op_##name };
    FOR_EACH_JIT_EMIT_WITH_SLOW(ONE)
#undef ONE
#define ONE(name) case op_##name: return (JITOpcode){ .emit = JIT_emit_op_##name, .slowPath = slow_path_##name };
    FOR_EACH_JIT_EMIT_WITH_SLOW_PATH(ONE)
#undef ONE
#define ONE(name) case op_##name: return (JITOpcode){ .slowPath = slow_path_##name };
    FOR_EACH_JIT_SLOW_PATH_ONLY(ONE)
#undef ONE
#define ONE(name, part) case op_##name:
    FOR_EACH_JIT_MISSING(ONE)
#undef ONE
#define ONE(name) case op_##name:
    FOR_EACH_JIT_NOT_IN_BYTECODE(ONE)
#undef ONE
    case numOpcodeIDs: return (JITOpcode){ 0 };
    }
    __builtin_unreachable();
}
#pragma GCC diagnostic pop

OpcodeID JIT_firstMissingOpcode(const UnlinkedCodeBlock *code)
{
    for (uint32_t offset = 0; offset < code->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(code->instructions, offset);
        JITOpcode row = JIT_opcode((OpcodeID)i.opcodeID);
        if (!row.emit && !row.slowPath) {
            atomic_fetch_add_explicit(&JIT_missingOpcodeCounts[i.opcodeID], 1, memory_order_relaxed);
            return (OpcodeID)i.opcodeID;
        }
        offset += i.size;
    }
    return numOpcodeIDs;
}
bool JIT_canCompile(const UnlinkedCodeBlock *code) { return JIT_firstMissingOpcode(code) == numOpcodeIDs; }

static void noteOrigin(JIT *jit, Label label, BytecodeIndex index) { Vector_append(jit->arena, &jit->pcToCodeOriginMap, (BytecodeLabel){ index, label }); }

static void privateCompileMainPass(JIT *jit)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    uint32_t *jumpTargets, jumpTargetCount, nextJumpTarget = 0;
    computePreciseJumpTargets(jit->arena, u, &jumpTargets, &jumpTargetCount);
    jit->resultInRegister.isSet = false;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        jit->bytecodeIndex = BytecodeIndex_make(offset, 0);
        ResultInRegister previous = jit->resultInRegister;
        jit->resultInRegister.isSet = false;
        if (previous.storeEnd.codeSize != jit->masm->buffer.size || previous.storeEnd.linkedJumps != jit->linkedJumps)
            previous.isSet = false;
        Label start = MacroAssembler_label(jit->masm);
        noteOrigin(jit, start, jit->bytecodeIndex);
        jit->labels[offset] = start;
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        while (nextJumpTarget < jumpTargetCount && jumpTargets[nextJumpTarget] < offset)
            nextJumpTarget++;
        bool isJumpTarget = nextJumpTarget < jumpTargetCount && jumpTargets[nextJumpTarget] == offset;
        if (isJumpTarget || i.opcodeID < numberOfBytecodesWithCheckpoints || previous.storeEnd.codeSize != jit->masm->buffer.size)
            previous.isSet = false;
        jit->reusableResult = previous;
        jit->operandLoadsEnd = (FallThroughPoint){ jit->masm->buffer.size, jit->linkedJumps };
        JITOpcode row = JIT_opcode((OpcodeID)i.opcodeID);
        if (row.emit)
            row.emit(jit, &i);
        else
            JITSlowPathCall_call(jit->masm, jit->vm, offset, row.slowPath);
        jit->reusableResult.isSet = false;
        offset += i.size;
    }
    jit->labels[u->instructionsSize] = MacroAssembler_label(jit->masm);
    Vector_for (&jit->resultReloads, n) {
        ResultReload *reload = &jit->resultReloads.data[n];
        Label stub = MacroAssembler_label(jit->masm);
        noteOrigin(jit, stub, reload->bytecodeIndex);
        load64_mr(jit->masm, addressFor(reload->virtualRegister), reload->gpr);
        Jump_linkTo(jit->masm, MacroAssembler_jump(jit->masm), reload->bytecodeStart);
        jit->labels[BytecodeIndex_offset(reload->bytecodeIndex)] = stub;
    }
}

static void privateCompileLinkPass(JIT *jit)
{
    Vector_for (&jit->jmpTable, i)
        Jump_linkTo(jit->masm, jit->jmpTable.data[i].from, jit->labels[jit->jmpTable.data[i].toBytecodeOffset]);
    jit->jmpTable.size = 0;
}

static void privateCompileSlowCases(JIT *jit)
{
    jit->slowCaseCursor = 0;
    while (jit->slowCaseCursor < jit->slowCases.size) {
        jit->bytecodeIndex = jit->slowCases.data[jit->slowCaseCursor].to;
        uint32_t offset = BytecodeIndex_offset(jit->bytecodeIndex);
        noteOrigin(jit, MacroAssembler_label(jit->masm), jit->bytecodeIndex);
        JSInstruction i = JSInstructionStream_at(jit->unlinkedCodeBlock->instructions, offset);
        JITOpcode row = JIT_opcode((OpcodeID)i.opcodeID);
        if (row.emitSlow)
            row.emitSlow(jit, &i);
        else {
            JIT_linkAllSlowCases(jit);
            JITSlowPathCall_call(jit->masm, jit->vm, offset, row.slowPath);
        }
        if ((jit->slowCaseCursor < jit->slowCases.size && BytecodeIndex_offset(jit->slowCases.data[jit->slowCaseCursor].to) == offset)
            || BytecodeIndex_offset(jit->slowCases.data[jit->slowCaseCursor - 1].to) != offset)
            abort();
        Jump_linkTo(jit->masm, MacroAssembler_jump(jit->masm), JIT_fastPathResumePoint(jit));
    }
}

static void emitArgumentProfiles(JIT *jit)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    if (u->codeType != FunctionCode || !jit->shouldEmitProfiling || (u->isConstructor && u->numParameters <= 1))
        return;
    load64_mr(jit->masm, addressFor(CallFrameSlot_codeBlock), regT2);
    load64_mr(jit->masm, (Address){ regT2, offsetof(CodeBlock, argumentValueProfiles) }, regT2);
    for (uint32_t argument = u->isConstructor; argument < u->numParameters; argument++) {
        load64_mr(jit->masm, addressFor(CallFrame_thisArgumentOffset + (int32_t)argument), regT0);
        store64_rm(jit->masm, regT0, (Address){ regT2, (int32_t)(argument * sizeof(ArgumentValueProfile) + offsetof(ArgumentValueProfile, buckets)) });
    }
}

void BaselineJITCode_destroyMathICs(VM *vm, JITMathIC *add, JITMathIC *mul, JITMathIC *neg, JITMathIC *sub);
static BaselineJITCode *linkCode(JIT *jit, Label arityCheck, JITCompilationEffort effort);

static void emitArityCheck(JIT *jit, Label entry, JumpList *stackOverflowWithEntry)
{
    MacroAssembler *masm = jit->masm;
    uint32_t numberOfParameters = jit->unlinkedCodeBlock->numParameters;
#if defined(__x86_64__) || defined(_M_X64)
    enum { pushedByTheCall = 8 };
#else
    enum { pushedByTheCall = 0 };
#endif
    Address count = calleeFrameSlot(CallFrameSlot_argumentCountIncludingThis);
    count.offset += pushedByTheCall;
    load32_mr(masm, count, argumentGPR2);
    Jump_linkTo(masm, branch32_cri(masm, AboveOrEqual, argumentGPR2, TrustedImm(numberOfParameters)), entry);
    getArityPadding(masm, jit->vm, numberOfParameters, argumentGPR2, argumentGPR0, argumentGPR1, argumentGPR3, stackOverflowWithEntry);
    preserveReturnAddressAfterCall(masm, argumentGPR1);
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, arityFixupGenerator));
    restoreReturnAddressBeforeReturn(masm, argumentGPR1);
    Jump_linkTo(masm, MacroAssembler_jump(masm), entry);
}

/// SimpleJumpTable::ensureCTITable, StringJumpTable::ensureCTITable. The places of all tables of a kind are one block on the heap of C, which the first table has: their address is in the code.
static const void **roomForPlaces(size_t count)
{
    const void **places = calloc(count + 1, sizeof *places);
    if (!places)
        abort();
    return places;
}
static void makeSwitchTables(JIT *jit)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    size_t count = 0;
    for (uint32_t i = 0; i < u->switchJumpTableCount; i++)
        count += u->unlinkedSwitchJumpTables[i].isList ? 0 : u->unlinkedSwitchJumpTables[i].size;
    if (u->switchJumpTableCount) {
        jit->switchJumpTables = Arena_allocate(jit->arena, u->switchJumpTableCount * sizeof *jit->switchJumpTables);
        const void **places = roomForPlaces(count);
        for (uint32_t i = 0; i < u->switchJumpTableCount; i++) {
            const UnlinkedSimpleJumpTable *from = &u->unlinkedSwitchJumpTables[i];
            jit->switchJumpTables[i] = (struct SimpleJumpTable){ .min = from->min, .size = from->isList ? 0 : from->size, .ctiOffsets = places };
            places += jit->switchJumpTables[i].size;
        }
    }
    count = 0;
    for (uint32_t i = 0; i < u->stringSwitchJumpTableCount; i++)
        count += u->unlinkedStringSwitchJumpTables[i].size + 1;
    if (u->stringSwitchJumpTableCount) {
        jit->stringSwitchJumpTables = Arena_allocate(jit->arena, u->stringSwitchJumpTableCount * sizeof *jit->stringSwitchJumpTables);
        const void **places = roomForPlaces(count);
        for (uint32_t i = 0; i < u->stringSwitchJumpTableCount; i++) {
            jit->stringSwitchJumpTables[i] = (struct StringJumpTable){ .size = u->unlinkedStringSwitchJumpTables[i].size + 1, .ctiOffsets = places };
            places += jit->stringSwitchJumpTables[i].size;
        }
    }
}

BaselineJITCode *JIT_compileAndLinkWithoutFinalizing(VM *vm, Arena *arena, CodeBlock *codeBlock, JITCompilationEffort effort)
{
    UnlinkedCodeBlock *u = codeBlock->unlinkedCode;
    if (!JIT_canCompile(u))
        return NULL;
    JIT storage = { .masm = MacroAssembler_new(arena), .arena = arena, .vm = vm, .profiledCodeBlock = codeBlock, .unlinkedCodeBlock = u, .isShareable = true }, *jit = &storage;
    MacroAssembler *masm = jit->masm;
    switch (DFG_capabilityLevel(codeBlock)) {
    case CannotCompile: break;
    case CanCompile:
    case CanCompileAndInline: jit->canBeOptimized = jit->shouldEmitProfiling = true; break;
    case CapabilityLevelNotSet: abort();
    }
    jit->labels = Arena_allocate(arena, (u->instructionsSize + 1) * sizeof *jit->labels);
    makeSwitchTables(jit);

    Label entry = MacroAssembler_label(masm);
    noteOrigin(jit, entry, 0);
    emitFunctionPrologue(masm);
    JumpList stackOverflow = { 0 };
    int32_t frameTopOffset = JIT_stackPointerOffsetFor(u) * (int32_t)sizeof(JSValue);
    emitStackCheck(masm, vm, (uint32_t)-frameTopOffset, regT1, &stackOverflow);
    move_rr(masm, regT1, stackPointerRegister);
    emitSaveCalleeSavesFor(masm, RegisterAtOffsetList_llintBaselineCalleeSaveRegisters());
    emitMaterializeTagCheckRegisters(masm);
    JIT_emitMaterializeMetadataAndConstantPoolRegisters(masm);
    emitArgumentProfiles(jit);

    privateCompileMainPass(jit);
    privateCompileLinkPass(jit);
    privateCompileSlowCases(jit);
    noteOrigin(jit, MacroAssembler_label(masm), UINT32_MAX);

    Label arityCheck = entry;
    JumpList stackOverflowWithEntry = { 0 };
    jit->bytecodeIndex = 0;
    if (u->codeType == FunctionCode && u->numParameters != 1) {
        arityCheck = MacroAssembler_label(masm);
        emitArityCheck(jit, entry, &stackOverflowWithEntry);
    }
    JumpList_link(masm, &stackOverflowWithEntry);
    emitFunctionPrologue(masm);
    JumpList_link(masm, &stackOverflow);
    JIT_jumpThunk(jit, JITThunks_get(vm, ThunkID_ThrowStackOverflowAtPrologue));
    assert(!jit->jmpTable.size);
    noteOrigin(jit, MacroAssembler_label(masm), UINT32_MAX);
    return linkCode(jit, arityCheck, effort);
}

static void *copied(const void *data, size_t size)
{
    if (!size)
        return NULL;
    void *copy = malloc(size);
    if (!copy)
        abort();
    return memcpy(copy, data, size);
}

static void linkSwitches(JIT *jit, LinkBuffer *link)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    Vector_for (&jit->switches, n) {
        const SwitchRecord *record = &jit->switches.data[n];
        const void *defaultTarget = LinkBuffer_locationOf(link, jit->labels[record->bytecodeOffset + (uint32_t)record->defaultOffset]);
        switch (record->type) {
        case SwitchRecord_Immediate:
        case SwitchRecord_Character: {
            const UnlinkedSimpleJumpTable *from = &u->unlinkedSwitchJumpTables[record->tableIndex];
            struct SimpleJumpTable *to = &jit->switchJumpTables[record->tableIndex];
            to->ctiDefault = defaultTarget;
            for (uint32_t i = 0; i < to->size; i++)
                to->ctiOffsets[i] = from->branchOffsets[i] ? LinkBuffer_locationOf(link, jit->labels[record->bytecodeOffset + (uint32_t)from->branchOffsets[i]]) : defaultTarget;
            break;
        }
        case SwitchRecord_String: {
            const UnlinkedStringJumpTable *from = &u->unlinkedStringSwitchJumpTables[record->tableIndex];
            struct StringJumpTable *to = &jit->stringSwitchJumpTables[record->tableIndex];
            to->ctiDefault = defaultTarget;
            for (uint32_t i = 0; i < from->size; i++) {
                int32_t offset = from->offsetTable[i].branchOffset;
                to->ctiOffsets[from->offsetTable[i].indexInTable] = offset ? LinkBuffer_locationOf(link, jit->labels[record->bytecodeOffset + (uint32_t)offset]) : defaultTarget;
            }
            to->ctiOffsets[from->size] = defaultTarget;
            break;
        }
        }
    }
}

static BaselineJITCode *linkCode(JIT *jit, Label arityCheck, JITCompilationEffort effort)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    LinkBuffer *link = LinkBuffer_new(jit->masm, jit->vm, Profile_Baseline, effort);
    if (!link) {
        if (jit->switchJumpTables)
            free(jit->switchJumpTables[0].ctiOffsets);
        if (jit->stringSwitchJumpTables)
            free(jit->stringSwitchJumpTables[0].ctiOffsets);
        BaselineJITCode_destroyMathICs(jit->vm, jit->addICs, jit->mulICs, jit->negICs, jit->subICs);
        return NULL;
    }
    linkSwitches(jit, link);
    JIT_finalizeMathICs(jit, link);
    Vector_for (&jit->nearCalls, i)
        LinkBuffer_link(link, jit->nearCalls.data[i].from, jit->nearCalls.data[i].target);
    Vector_for (&jit->thunkJumps, i)
        LinkBuffer_linkJump(link, jit->thunkJumps.data[i].from, jit->thunkJumps.data[i].target);

    BaselineJITCode *code = calloc(1, sizeof *code);
    if (!code)
        abort();
    uint32_t instructionCount = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize; offset += JSInstructionStream_at(u->instructions, offset).size)
        instructionCount++;
    code->jitCodeMap = (JITCodeMap){ instructionCount, calloc(instructionCount, sizeof(BytecodeIndex)), calloc(instructionCount, sizeof(uint32_t)) };
    if (!code->jitCodeMap.bytecodeIndices || !code->jitCodeMap.codeOffsets)
        abort();
    const uint8_t *entry = LinkBuffer_locationOf(link, jit->pcToCodeOriginMap.data[0].label);
    uint32_t n = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize; offset += JSInstructionStream_at(u->instructions, offset).size, n++) {
        code->jitCodeMap.bytecodeIndices[n] = BytecodeIndex_make(offset, 0);
        code->jitCodeMap.codeOffsets[n] = (uint32_t)((const uint8_t *)LinkBuffer_locationOf(link, jit->labels[offset]) - entry);
    }
    assert(jit->callDoneLabels.size == jit->unlinkedCalls.size && jit->propertyInlineCacheDoneLabels.size == jit->unlinkedPropertyInlineCaches.size);
    Vector_for (&jit->unlinkedCalls, i)
        jit->unlinkedCalls.data[i].doneOffset = (uint32_t)((const uint8_t *)LinkBuffer_locationOf(link, jit->callDoneLabels.data[i]) - entry);
    Vector_for (&jit->unlinkedPropertyInlineCaches, i)
        jit->unlinkedPropertyInlineCaches.data[i].doneOffset = (uint32_t)((const uint8_t *)LinkBuffer_locationOf(link, jit->propertyInlineCacheDoneLabels.data[i]) - entry);
    for (uint32_t i = 1; i < jit->unlinkedCalls.size; i++)
        for (uint32_t k = i; k && jit->unlinkedCalls.data[k].bytecodeIndex < jit->unlinkedCalls.data[k - 1].bytecodeIndex; k--) {
            BaselineUnlinkedCallLinkInfo other = jit->unlinkedCalls.data[k];
            jit->unlinkedCalls.data[k] = jit->unlinkedCalls.data[k - 1];
            jit->unlinkedCalls.data[k - 1] = other;
        }
    void *withArityCheck = LinkBuffer_locationOf(link, arityCheck);
    ExecutableMemoryHandle *handle = LinkBuffer_finalizeCode(link, "Baseline");
    code->base = (JITCode){ .vtable = &baselineJITCodeMethods, .refCount = 1, .jitType = JITType_BaselineJIT, .code = handle };
    code->base.entry = (JITEntryPoints){ handle->start, withArityCheck };
    code->unlinkedCallCount = jit->unlinkedCalls.size;
    code->unlinkedCalls = copied(jit->unlinkedCalls.data, jit->unlinkedCalls.size * sizeof *code->unlinkedCalls);
    code->unlinkedPropertyInlineCacheCount = jit->unlinkedPropertyInlineCaches.size;
    code->unlinkedPropertyInlineCaches = copied(jit->unlinkedPropertyInlineCaches.data, jit->unlinkedPropertyInlineCaches.size * sizeof *code->unlinkedPropertyInlineCaches);
    code->constantPoolSize = jit->constantPool.size;
    code->constantPool = copied(jit->constantPool.data, jit->constantPool.size * sizeof *code->constantPool);
    code->switchJumpTables = copied(jit->switchJumpTables, u->switchJumpTableCount * sizeof *code->switchJumpTables);
    code->stringSwitchJumpTables = copied(jit->stringSwitchJumpTables, u->stringSwitchJumpTableCount * sizeof *code->stringSwitchJumpTables);
    code->isShareable = jit->isShareable;
    code->addICs = jit->addICs;
    code->mulICs = jit->mulICs;
    code->negICs = jit->negICs;
    code->subICs = jit->subICs;
    return code;
}

CompilationResult JIT_finalizeOnMainThread(CodeBlock *codeBlock, BaselineJITCode *jitCode)
{
    if (!jitCode)
        return CompilationFailed;
    CodeBlock_setupWithUnlinkedBaselineCode(codeBlock, jitCode);
    JITCode_deref(codeBlock->vm, &jitCode->base);
    return CompilationSuccessful;
}
CompilationResult JIT_compileSync(CodeBlock *codeBlock, JITCompilationEffort effort)
{
    Arena arena;
    Arena_begin(&arena);
    CodeBlock_updateAllPredictions(codeBlock);
    BaselineJITCode *code = JIT_compileAndLinkWithoutFinalizing(codeBlock->vm, &arena, codeBlock, effort);
    Arena_end(&arena);
    CompilationResult result = JIT_finalizeOnMainThread(codeBlock, code);
    if (result == CompilationSuccessful)
        ScriptExecutable_installCode(codeBlock);
    return result;
}
