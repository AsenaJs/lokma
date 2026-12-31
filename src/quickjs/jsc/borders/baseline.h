/// Border inside of block 1: the class JIT, for all who write instructions of Baseline. From the behaviour of jit/JIT.h, JITInlines.h, JITOpcodes.cpp, JITArithmetic.cpp, JITPropertyAccess.cpp,
/// JITCall.cpp, JITMathIC.h, JIT*Generator.h, BaselineJITRegisters.h (two-clause BSD).
///
/// Three passes over the bytecode. The main pass writes the usual way of each instruction and notes jumps that leave it. The link pass binds jumps between instructions. The slow pass
/// goes through the noted jumps in order and writes, for each instruction that has any, its slow way, at whose end it jumps back behind the instruction.
/// The code depends on the UnlinkedCodeBlock alone. Everything of one CodeBlock is loaded: from the metadata, from the JIT data, from the frame.
#ifndef LOKMA_BASELINE_H
#define LOKMA_BASELINE_H
#include "plan.h"
#include "operations.h"

typedef struct SlowCaseEntry { Jump from; BytecodeIndex to; } SlowCaseEntry;
typedef struct JumpTableEntry { Jump from; uint32_t toBytecodeOffset; } JumpTableEntry;
typedef struct SwitchRecord { enum { SwitchRecord_Immediate, SwitchRecord_Character, SwitchRecord_String } type; uint32_t bytecodeOffset, tableIndex; int32_t defaultOffset; Label ctiDefault; } SwitchRecord;
typedef struct JIT {
    MacroAssembler *masm;
    Arena *arena;
    VM *vm;
    CodeBlock *profiledCodeBlock;
    UnlinkedCodeBlock *unlinkedCodeBlock;
    const uint8_t *instructions;
    BytecodeIndex bytecodeIndex;
    /// By offset in the bytecode; only the first byte of an instruction has one.
    Label *labels;
    Vector(struct { BytecodeIndex index; Label label; }) checkpointLabels, fastPathResumeLabels;
    Vector(struct { Jump from; uint32_t patch; }) farCalls, nearCalls;
    Vector(JumpTableEntry) jmpTable;
    Vector(SlowCaseEntry) slowCases;
    Vector(SwitchRecord) switches;
    Vector(BaselineUnlinkedCallLinkInfo) unlinkedCalls;
    Vector(BaselineUnlinkedPropertyInlineCache) unlinkedPropertyInlineCaches;
    Vector(JITConstant) constantPool;
    Vector(struct { BytecodeIndex index; Label label; }) pcToCodeOriginMap;
    JumpList exceptionChecks;
    uint32_t slowCaseCursor;
    /// noteVirtualRegisterIsInRegister: the last register that was stored, so that the next instruction does not load it. Emptied at each label.
    VirtualRegister cachedVirtualRegister;
    GPRReg cachedGPR;
    bool shouldEmitProfiling, canBeOptimized;
} JIT;

/// One row for each instruction: JIT_emit_op_x for all that have a way of their own, JIT_emitSlow_op_x for those that note jumps. `slowPath`: a function of the interpreter that the shared stub
/// calls. The stub writes the bytecode index into the frame, calls, asks for the exception and goes on BEHIND the instruction; the next pc that the function gives back is thrown away.
/// So only these may use it: JITSlowPathCall_only as the whole instruction (JavaScriptCore's DEFINE_SLOW_OP), JITSlowPathCall_slowCase as its slow way (DEFINE_SLOWCASE_SLOW_OP). An instruction
/// that jumps, calls a script, returns, catches, switches or has checkpoints needs its emitter.
/// A row that is still empty: JIT_canCompile() is false, the plan ends as CompilationFailed and the function stays in the interpreter. No row is empty when Baseline is done.
typedef void JITEmitter(JIT *jit, const JSInstruction *instruction);
typedef struct JITOpcode { JITEmitter *emit, *emitSlow; const void *slowPath; } JITOpcode;
extern JITOpcode jitOpcodes[numOpcodeIDs];
bool JIT_canCompile(const UnlinkedCodeBlock *code);
#define FOR_EACH_JITSlowPathCall_only(V) \
    V(is_callable) V(is_constructor) V(typeof) V(strcat) V(push_with_scope) V(put_by_id_with_this) V(put_by_val_with_this) V(resolve_scope_for_hoisting_func_decl_in_eval) \
    V(define_data_property) V(define_accessor_property) V(unreachable) V(throw_static_error) V(new_array_with_spread) V(new_array_with_species) V(new_array_buffer) V(spread) V(create_rest) \
    V(create_promise) V(new_promise) V(create_generator) V(create_async_generator) V(new_async_function_generator)
#define FOR_EACH_JITSlowPathCall_slowCase(V) \
    V(unsigned) V(inc) V(dec) V(bitnot) V(rshift) V(urshift) V(div) V(create_this) V(to_this) V(to_primitive) V(to_number) V(to_numeric) V(to_string) V(to_object) V(not) V(stricteq) \
    V(nstricteq) V(get_prototype_of) V(check_tdz) V(to_property_key) V(to_property_key_or_number) V(typeof_is_object) V(typeof_is_function)

void JIT_emitGetVirtualRegister(JIT *jit, VirtualRegister src, GPRReg dst), JIT_emitPutVirtualRegister(JIT *jit, VirtualRegister dst, GPRReg src);
void JIT_addSlowCase(JIT *jit, Jump jump), JIT_addSlowCases(JIT *jit, JumpList *jumps), JIT_addJump(JIT *jit, Jump jump, int32_t relativeOffset);
void JIT_linkAllSlowCases(JIT *jit);
void JIT_emitJumpSlowToHot(JIT *jit, Jump jump, int32_t relativeOffset);
void JIT_emitValueProfilingSite(JIT *jit, uint32_t valueProfileOffset, GPRReg value);
void JIT_emitArrayProfilingSiteWithCell(JIT *jit, uint32_t metadataOffsetOfProfile, GPRReg cell, GPRReg scratch);
uint32_t JIT_metadataOffset(JIT *jit, const JSInstruction *instruction, size_t field);
void JIT_loadFromMetadata(JIT *jit, const JSInstruction *instruction, size_t field, uint32_t bytes, GPRReg dst), JIT_storeToMetadata(JIT *jit, const JSInstruction *instruction, size_t field, uint32_t bytes, GPRReg src);
void JIT_loadConstant(JIT *jit, uint32_t constantIndex, GPRReg dst), JIT_loadGlobalObject(JIT *jit, GPRReg dst), JIT_loadPropertyInlineCache(JIT *jit, uint32_t index, GPRReg dst);
/// Stores the CallSiteIndex and the top frame, calls, jumps to the exception thunk if there is an exception. The result is in returnValueGPR.
void JIT_callOperation(JIT *jit, const void *operation, uint32_t count, const EmitArg *arguments);
void JIT_callOperationWithProfile(JIT *jit, uint32_t valueProfileOffset, const void *operation, VirtualRegister result, uint32_t count, const EmitArg *arguments);
/// A place with an inline cache: writes the handler sequence, gives its number.
uint32_t JIT_addPropertyInlineCache(JIT *jit, AccessType type, CacheableIdentifier identifier, const void *slowOperation);
void JIT_generateDataICFastPath(JIT *jit, uint32_t propertyCacheIndex, GPRReg propertyCacheGPR), JIT_generateHandlerICSlowPath(JIT *jit, uint32_t propertyCacheIndex);
/// Snippets that Baseline, DFG and FTL share (JITAddGenerator and its neighbours).
typedef struct SnippetReg { GPRReg gpr; } SnippetReg;
/// SnippetOperand is in operations.h: a register, or a constant whole number or double, and the ResultType. DFG gives the ResultType that follows from its SpeculatedType.
typedef struct SnippetOperand SnippetOperand;
typedef struct JITBinaryGenerator {
    SnippetOperand left, right;
    GPRReg result, leftGPR, rightGPR, scratchGPR;
    FPRReg leftFPR, rightFPR, scratchFPR;
    JumpList endJumpList, slowPathJumpList;
    bool didEmitFastPath;
} JITBinaryGenerator;
typedef enum JITSnippetKind { JITAddGenerator, JITSubGenerator, JITMulGenerator, JITDivGenerator, JITNegGenerator, JITBitAndGenerator, JITBitOrGenerator, JITBitXorGenerator, JITLeftShiftGenerator, JITRightShiftGenerator, JITUnsignedRightShiftGenerator } JITSnippetKind;
void JITSnippet_generateFastPath(MacroAssembler *jit, JITSnippetKind kind, JITBinaryGenerator *gen, ArithProfile *profile, bool shouldEmitProfiling);

/// BaselineJITPlan: compileSync for tests, compileInThreadImpl for JITWorklist.
JITPlan *BaselineJITPlan_create(CodeBlock *codeBlock);
CompilationPath JIT_compileAndLinkWithoutFinalizing(JIT *jit, struct LinkBuffer **result);
#endif
