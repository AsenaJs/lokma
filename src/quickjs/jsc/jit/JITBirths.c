/// Baseline: births of objects, lists, functions and scopes, `this`, generators. After jit/JITOpcodes.cpp and jit/JITPropertyAccess.cpp of JavaScriptCore (two-clause BSD).
#include "JITEmitters.h"
#include "executable.h"

static void emitCallAndPut(JIT *jit, VirtualRegister dst) { JIT_emitPutVirtualRegister(jit, dst, returnValueGPR); }

/// emitInitializeInlineStorage(base, capacity in a register). 0 is JSValue().
static void emitInitializeInlineStorageOf(JIT *jit, GPRReg base, GPRReg inlineCapacity)
{
    MacroAssembler *masm = jit->masm;
    Label loop = MacroAssembler_label(masm);
    jit->linkedJumps++;
    Jump done = branchTest32_crr(masm, Zero, inlineCapacity, inlineCapacity);
    sub32_ir(masm, imm(1), inlineCapacity);
    store64_ix(masm, imm(0), (BaseIndex){ .base = base, .index = inlineCapacity, .scale = TimesEight, .offset = sizeof(JSObject) });
    Jump_linkTo(masm, MacroAssembler_jump(masm), loop);
    JIT_link(jit, done);
}
/// emitAllocateJSObject with the structure in a register.
static void emitAllocateObjectOf(JIT *jit, GPRReg result, GPRReg allocator, GPRReg structure, GPRReg scratch, JumpList *slow)
{
    emitAllocate(jit->masm, result, (JITAllocator){ .kind = JITAllocator_Variable }, allocator, scratch, slow, SlowAllocationResult_UndefinedBehavior);
    emitStoreStructureWithTypeInfo_r(jit->masm, structure, result, scratch);
    store64_im(jit->masm, imm(0), (Address){ result, offsetof(JSObject, butterfly) });
    load8_mr(jit->masm, (Address){ structure, offsetof(Structure, inlineCapacity) }, scratch);
    emitInitializeInlineStorageOf(jit, result, scratch);
}
EMIT(new_object)
{
    JumpList slow = { 0 };
    load64_mr(jit->masm, JIT_metadataAddress(jit, i, offsetof(ObjectAllocationProfile, allocator)), regT1);
    load64_mr(jit->masm, JIT_metadataAddress(jit, i, offsetof(ObjectAllocationProfile, structure)), regT3);
    emitAllocateObjectOf(jit, regT0, regT1, regT3, regT2, &slow);
    mutatorFence(jit->masm, jit->vm);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    JIT_addSlowCases(jit, &slow);
}
EMIT_SLOW(new_object)
{
    JIT_linkAllSlowCases(jit);
    JIT_callOperationNoExceptionCheck(jit, operationNewObject, JIT_argumentPtr(jit->vm), JIT_argument(regT3));
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(create_this)
{
    enum { rareDataTag = 1 };
    enum { profile = (int32_t)offsetof(FunctionRareData, objectAllocationProfile) - rareDataTag };
    MacroAssembler *masm = jit->masm;
    JumpList slow = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addSlowCase(jit, branchIfNotType(masm, regT0, JSFunctionType, JSFunctionType));
    load64_mr(masm, (Address){ regT0, offsetof(JSFunction, executableOrRareData) }, regT4);
    JIT_addSlowCase(jit, branchTest64_cri(masm, Zero, regT4, imm(rareDataTag)));
    load64_mr(masm, (Address){ regT4, profile }, regT1);
    load64_mr(masm, (Address){ regT4, profile + (int32_t)sizeof(void *) }, regT2);
    load64_mr(masm, JIT_metadataAddress(jit, i, offsetof(CachedCallee_Metadata, cachedCallee)), regT4);
    Jump hasSeenMultipleCallees = branch64_cri(masm, Equal, regT4, imm((int64_t)(intptr_t)JSCell_seenMultipleCalleeObjects));
    JIT_addSlowCase(jit, branch64_crr(masm, NotEqual, regT0, regT4));
    JIT_link(jit, hasSeenMultipleCallees);
    emitAllocateObjectOf(jit, regT0, regT1, regT2, regT3, &slow);
    Jump hasMonoProto = branchTest64_cmi(masm, NonZero, (Address){ regT2, offsetof(Structure, prototype) }, imm(-1));
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT3);
    load64_mr(masm, (Address){ regT3, offsetof(JSFunction, executableOrRareData) }, regT3);
    load64_mr(masm, (Address){ regT3, profile + 2 * (int32_t)sizeof(void *) }, regT3);
    store64_rm(masm, regT3, (Address){ regT0, sizeof(JSObject) + knownPolyProtoOffset * sizeof(JSValue) });
    JIT_link(jit, hasMonoProto);
    mutatorFence(masm, jit->vm);
    JIT_addSlowCases(jit, &slow);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(to_this)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    if (!JIT_isKnownCell(jit, OPERAND(0)))
        JIT_addSlowCase(jit, branchIfNotCell(masm, regT0));
    load32_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpToThis_Metadata, cachedStructureID)), regT2);
    Jump done = branch32_cmr(masm, Equal, (Address){ regT0, offsetof(JSCell, structureID) }, regT2);
    load8_mr(masm, JIT_metadataAddress(jit, i, offsetof(OpToThis_Metadata, toThisStatus)), regT2);
    JIT_addSlowCase(jit, branch32_cri(masm, NotEqual, regT2, imm(ToThisConflicted)));
    JIT_addSlowCase(jit, branchIfNotObject(masm, regT0));
    JIT_addSlowCase(jit, branchIfType(masm, regT0, FirstScopeType, LastScopeType));
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(2), regT0);
    JIT_link(jit, done);
    JIT_noteVirtualRegisterIsInRegister(jit, OPERAND(0), regT0);
}
EMIT(to_object)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, regT0));
    JIT_addSlowCase(jit, branchIfNotObject(jit->masm, regT0));
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(3), regT0);
    if (OPERAND(0) != OPERAND(1))
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    else
        JIT_noteVirtualRegisterIsInRegister(jit, OPERAND(0), regT0);
}
EMIT(get_prototype_of)
{
    JumpList slow = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList_append(jit->masm, &slow, branchIfNotCell(jit->masm, regT0));
    JumpList_append(jit->masm, &slow, branchIfNotObject(jit->masm, regT0));
    emitLoadPrototype(jit->masm, regT0, regT2, &slow);
    JIT_addSlowCases(jit, &slow);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(2), regT2);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT2);
}
EMIT(set_function_name)
{
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), argumentGPR1 }, { OPERAND(1), argumentGPR2 } });
    JIT_callOperation(jit, operationSetFunctionName, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2));
}

/// The constant pool gives the executable, which belongs to the CodeBlock; `operation` was chosen by the text, which belongs to the code.
#define CALL_NEW_FUNCTION(operation, ...) JIT_callOperationNoExceptionCheck(jit, operation, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2) __VA_OPT__(,) __VA_ARGS__)
static void emitNewFunction(JIT *jit, const JSInstruction *i, JITConstantType kind)
{
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    uint32_t index = (uint32_t)OPERAND(2);
    const UnlinkedFunctionExecutable *text = kind == JITConstant_FunctionDecl ? u->functionDecls[index] : u->functionExprs[index];
    JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR1);
    JIT_loadConstant(jit->masm, JIT_addToConstantPool(jit, kind, index), argumentGPR2);
    switch ((OpcodeID)i->opcodeID) {
    case op_new_generator_func:
    case op_new_generator_func_exp: CALL_NEW_FUNCTION(operationNewGeneratorFunction); break;
    case op_new_async_func:
    case op_new_async_func_exp: CALL_NEW_FUNCTION(operationNewAsyncFunction); break;
    case op_new_async_generator_func:
    case op_new_async_generator_func_exp: CALL_NEW_FUNCTION(operationNewAsyncGeneratorFunction); break;
    case op_new_func_exp:
        if (isGeneratorOrAsyncFunctionBodyParseMode(text->parseMode)) {
            load64_mr(jit->masm, addressFor(CallFrameSlot_callee), argumentGPR3);
            CALL_NEW_FUNCTION(operationNewGeneratorBodyFunction, JIT_argument(argumentGPR3));
            break;
        }
        [[fallthrough]];
    case op_new_func:
        if (text->isBuiltinFunction)
            CALL_NEW_FUNCTION(operationNewFunction);
        else if (text->parseMode == SourceParseMode_ArrowFunctionMode)
            CALL_NEW_FUNCTION(operationNewArrowFunction);
        else if (text->isStrict)
            CALL_NEW_FUNCTION(operationNewStrictFunction);
        else
            CALL_NEW_FUNCTION(operationNewSloppyFunction);
        break;
    default: __builtin_unreachable();
    }
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(new_func) { emitNewFunction(jit, i, JITConstant_FunctionDecl); }
EMIT(new_generator_func) { emitNewFunction(jit, i, JITConstant_FunctionDecl); }
EMIT(new_async_func) { emitNewFunction(jit, i, JITConstant_FunctionDecl); }
EMIT(new_async_generator_func) { emitNewFunction(jit, i, JITConstant_FunctionDecl); }
EMIT(new_func_exp) { emitNewFunction(jit, i, JITConstant_FunctionExpr); }
EMIT(new_generator_func_exp) { emitNewFunction(jit, i, JITConstant_FunctionExpr); }
EMIT(new_async_func_exp) { emitNewFunction(jit, i, JITConstant_FunctionExpr); }
EMIT(new_async_generator_func_exp) { emitNewFunction(jit, i, JITConstant_FunctionExpr); }

EMIT(new_reg_exp)
{
    assert(JIT_isConstantOwnedByUnlinkedCodeBlock(jit, OPERAND(1)));
    JIT_callOperation(jit, operationNewRegExp, JIT_argumentGlobalObject(), JIT_argumentImm((int64_t)JIT_getConstantOperand(jit, OPERAND(1))));
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(new_array)
{
    add64_irr(jit->masm, imm(OPERAND(1) * (int64_t)sizeof(JSValue)), callFrameRegister, argumentGPR2);
    JIT_materializePointerIntoMetadata(jit, i, 0, argumentGPR1);
    JIT_callOperation(jit, operationNewArrayWithProfile, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2), JIT_argumentImm(OPERAND(2)));
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(new_array_with_size)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR2);
    JIT_materializePointerIntoMetadata(jit, i, 0, argumentGPR1);
    JIT_callOperation(jit, operationNewArrayWithSizeAndProfile, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2));
    emitCallAndPut(jit, OPERAND(0));
}

EMIT(create_lexical_environment)
{
    assert(JIT_isConstantOwnedByUnlinkedCodeBlock(jit, OPERAND(3)));
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(1), argumentGPR1 }, { OPERAND(2), argumentGPR2 } });
    if (JIT_getConstantOperand(jit, OPERAND(3)) == ValueUndefined)
        CALL_NEW_FUNCTION(operationCreateLexicalEnvironmentUndefined);
    else
        CALL_NEW_FUNCTION(operationCreateLexicalEnvironmentTDZ);
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(create_direct_arguments)
{
    JIT_callOperationNoExceptionCheck(jit, operationCreateDirectArgumentsBaseline, JIT_argumentGlobalObject());
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(create_scoped_arguments)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR1);
    JIT_callOperationNoExceptionCheck(jit, operationCreateScopedArgumentsBaseline, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1));
    emitCallAndPut(jit, OPERAND(0));
}
EMIT(create_cloned_arguments)
{
    JIT_callOperation(jit, operationCreateClonedArgumentsBaseline, JIT_argumentGlobalObject());
    emitCallAndPut(jit, OPERAND(0));
}

EMIT(get_internal_field)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    load64_mr(jit->masm, (Address){ regT0, (int32_t)(offsetof(JSInternalFieldObject, internalFields) + (size_t)OPERAND(2) * sizeof(JSValue)) }, regT0);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(3), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(put_internal_field)
{
    JIT_emitGetVirtualRegisters(jit, 2, (OperandLoad[]){ { OPERAND(0), regT2 }, { OPERAND(2), regT0 } });
    store64_rm(jit->masm, regT0, (Address){ regT2, (int32_t)(offsetof(JSInternalFieldObject, internalFields) + (size_t)OPERAND(1) * sizeof(JSValue)) });
    JIT_emitWriteBarrier(jit, OPERAND(0), OPERAND(2));
}
/// offsetOfGeneratorFrameSlot: a module keeps its variables in its environment.
static Address generatorFrameSlot(const JIT *jit, GPRReg frame, uint32_t slot)
{
    size_t first = jit->unlinkedCodeBlock->codeType == ModuleCode ? offsetof(JSLexicalEnvironment, variables) : offsetof(JSInternalFieldObject, internalFields);
    return (Address){ frame, (int32_t)(first + slot * sizeof(JSValue)) };
}
EMIT(save_generator_locals)
{
    const BitVector *live = &jit->unlinkedCodeBlock->bitVectors[OPERAND(1)];
    uint32_t slot = (uint32_t)OPERAND(2), end = slot + (uint32_t)OPERAND(3);
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT2);
    for (uint32_t local = 0; local < live->bits; local++)
        if (BitVector_get(live, local)) {
            JIT_emitGetVirtualRegister(jit, virtualRegisterForLocal(local), regT0);
            store64_rm(jit->masm, regT0, generatorFrameSlot(jit, regT2, slot++));
        }
    for (; slot < end; slot++)
        store64_im(jit->masm, imm(ValueUndefined), generatorFrameSlot(jit, regT2, slot));
    JIT_emitWriteBarrierForCell(jit, regT2, regT1);
}
EMIT(restore_generator_locals)
{
    const BitVector *live = &jit->unlinkedCodeBlock->bitVectors[OPERAND(1)];
    uint32_t slot = (uint32_t)OPERAND(2), profile = (uint32_t)OPERAND(3);
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT2);
    for (uint32_t local = 0; local < live->bits; local++)
        if (BitVector_get(live, local)) {
            load64_mr(jit->masm, generatorFrameSlot(jit, regT2, slot++), regT0);
            JIT_emitPutVirtualRegister(jit, virtualRegisterForLocal(local), regT0);
            JIT_emitValueProfilingSite(jit, profile++, regT0);
        }
}

extern SlowPathFunction slow_path_get_property_enumerator;
/// The slow way stands in the middle, behind it the instruction ends, as in JavaScriptCore.
EMIT(get_property_enumerator)
{
    MacroAssembler *masm = jit->masm;
    JumpList generic = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList_append(masm, &generic, branchIfNotCell(masm, regT0));
    load8_mr(masm, (Address){ regT0, offsetof(JSCell, indexingTypeAndMisc) }, regT1);
    and32_ir(masm, imm(IsArray | IndexingShapeMask), regT1);
    JumpList_append(masm, &generic, branch32_cri(masm, Above, regT1, imm(IsArray | UndecidedShape)));
    emitLoadStructure(masm, regT0, regT1);
    load64_mr(masm, (Address){ regT1, offsetof(Structure, previousOrRareData) }, regT1);
    JumpList_append(masm, &generic, branchTest64_crr(masm, Zero, regT1, regT1));
    JumpList_append(masm, &generic, branchIfType(masm, regT1, StructureType, StructureType));
    load64_mr(masm, (Address){ regT1, offsetof(StructureRareData, cachedPropertyNameEnumeratorAndFlag) }, regT1);
    JumpList_append(masm, &generic, branchTest64_crr(masm, Zero, regT1, regT1));
    JumpList_append(masm, &generic, branchTest64_cri(masm, NonZero, regT1, imm(1)));
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT1);
    Jump done = MacroAssembler_jump(masm);
    JIT_linkList(jit, &generic);
    JITSlowPathCall_call(masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), slow_path_get_property_enumerator);
    JIT_link(jit, done);
}
