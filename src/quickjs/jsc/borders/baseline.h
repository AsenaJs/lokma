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
typedef struct SwitchRecord { enum { SwitchRecord_Immediate, SwitchRecord_Character, SwitchRecord_String } type; uint32_t bytecodeOffset, tableIndex; int32_t defaultOffset; } SwitchRecord;
/// A place in the code and how many jumps were bound so far: equal only if nothing was written between two questions and nobody can jump in between.
typedef struct FallThroughPoint { uint32_t codeSize, linkedJumps; } FallThroughPoint;
typedef struct ResultInRegister { VirtualRegister virtualRegister; GPRReg gpr; bool isSet; FallThroughPoint storeEnd; } ResultInRegister;
/// Who jumps to the instruction has no value in the register, so its label is a stub that loads it and goes to `bytecodeStart`.
typedef struct ResultReload { BytecodeIndex bytecodeIndex; VirtualRegister virtualRegister; GPRReg gpr; Label bytecodeStart; } ResultReload;
typedef struct BytecodeLabel { BytecodeIndex index; Label label; } BytecodeLabel;
typedef struct JIT {
    MacroAssembler *masm;
    Arena *arena;
    VM *vm;
    CodeBlock *profiledCodeBlock;
    UnlinkedCodeBlock *unlinkedCodeBlock;
    BytecodeIndex bytecodeIndex;
    /// By offset in the bytecode; only the first byte of an instruction has one.
    Label *labels;
    Vector(BytecodeLabel) checkpointLabels, fastPathResumeLabels, pcToCodeOriginMap;
    Vector(struct { Call from; const void *target; }) nearCalls;
    Vector(struct { Jump from; const void *target; }) thunkJumps;
    Vector(JumpTableEntry) jmpTable;
    Vector(SlowCaseEntry) slowCases;
    Vector(SwitchRecord) switches;
    Vector(BaselineUnlinkedCallLinkInfo) unlinkedCalls;
    Vector(BaselineUnlinkedPropertyInlineCache) unlinkedPropertyInlineCaches;
    /// Bound when the usual way of the cache or call n is behind it; the link writes doneOffset from here.
    Vector(Label) callDoneLabels, propertyInlineCacheDoneLabels;
    Vector(JITConstant) constantPool;
    Vector(ResultReload) resultReloads;
    struct SimpleJumpTable *switchJumpTables;
    struct StringJumpTable *stringSwitchJumpTables;
    /// The next one that nobody has bound; an emitSlow binds all of its instruction.
    uint32_t slowCaseCursor, linkedJumps;
    ResultInRegister resultInRegister, reusableResult;
    FallThroughPoint operandLoadsEnd;
    bool shouldEmitProfiling, canBeOptimized, isShareable;
    /// MathICHolder, Baseline's arithmetic.
    struct JITMathIC *addICs, *mulICs, *negICs, *subICs;
} JIT;

/// One row for each instruction: JIT_emit_op_x for all that have a way of their own, JIT_emitSlow_op_x for those that note jumps. `slowPath`: a function of the interpreter that the shared stub
/// calls. The stub writes the bytecode index into the frame, calls, asks for the exception and goes on BEHIND the instruction; the next pc that the function gives back is thrown away.
/// So only these may use it: JITSlowPathCall_only as the whole instruction (JavaScriptCore's DEFINE_SLOW_OP), JITSlowPathCall_slowCase as its slow way (DEFINE_SLOWCASE_SLOW_OP). An instruction
/// that jumps, calls a script, returns, catches, switches or has checkpoints needs its emitter.
/// A row that is still empty: JIT_canCompile() is false, the plan ends as CompilationFailed and the function stays in the interpreter. No row is empty when Baseline is done.
typedef void JITEmitter(JIT *jit, const JSInstruction *instruction);
typedef struct JITOpcode { JITEmitter *emit, *emitSlow; SlowPathFunction *slowPath; } JITOpcode;
/// The rows are the switch in jsc/jit/JIT.c over the lists of jsc/jit/JITOpcodeList.h, without `default:`. An instruction that is not written stands in FOR_EACH_JIT_MISSING.
JITOpcode JIT_opcode(OpcodeID opcode);
/// numOpcodeIDs: all are there. Else the first one that is not, and JIT_missingOpcodeCounts counts it.
OpcodeID JIT_firstMissingOpcode(const UnlinkedCodeBlock *code);
extern _Atomic uint32_t JIT_missingOpcodeCounts[numOpcodeIDs];
bool JIT_canCompile(const UnlinkedCodeBlock *code);
#define FOR_EACH_JITSlowPathCall_only(V) \
    V(is_callable) V(is_constructor) V(typeof) V(strcat) V(push_with_scope) V(put_by_id_with_this) V(put_by_val_with_this) V(resolve_scope_for_hoisting_func_decl_in_eval) \
    V(define_data_property) V(define_accessor_property) V(unreachable) V(throw_static_error) V(new_array_with_spread) V(new_array_with_species) V(new_array_buffer) V(spread) V(create_rest) \
    V(create_promise) V(new_promise) V(create_generator) V(create_async_generator) V(new_async_function_generator)
#define FOR_EACH_JITSlowPathCall_slowCase(V) \
    V(unsigned) V(inc) V(dec) V(bitnot) V(rshift) V(urshift) V(div) V(create_this) V(to_this) V(to_primitive) V(to_number) V(to_numeric) V(to_string) V(to_object) V(not) V(stricteq) \
    V(nstricteq) V(get_prototype_of) V(check_tdz) V(to_property_key) V(to_property_key_or_number) V(typeof_is_object) V(typeof_is_function)

typedef struct OperandLoad { VirtualRegister src; GPRReg dst; } OperandLoad;
/// The second loads several at once: the value that the instruction before has left in a register is copied first, before another load overwrites it. Never two loads one after the other instead.
void JIT_emitGetVirtualRegister(JIT *jit, VirtualRegister src, GPRReg dst), JIT_emitGetVirtualRegisters(JIT *jit, uint32_t count, const OperandLoad *operands);
void JIT_emitPutVirtualRegister(JIT *jit, VirtualRegister dst, GPRReg src), JIT_noteVirtualRegisterIsInRegister(JIT *jit, VirtualRegister r, GPRReg gpr);
/// Binding a jump inside of an instruction goes through these two, never through Jump_link: they tell the frame that somebody may come in here.
void JIT_link(JIT *jit, Jump jump), JIT_linkList(JIT *jit, JumpList *jumps);
bool JIT_isConstantOwnedByUnlinkedCodeBlock(JIT *jit, VirtualRegister r), JIT_isOperandConstantInt(JIT *jit, VirtualRegister r), JIT_isKnownCell(JIT *jit, VirtualRegister r);
/// Only for a constant that the text owns.
JSValue JIT_getConstantOperand(JIT *jit, VirtualRegister r);
void JIT_addSlowCase(JIT *jit, Jump jump), JIT_addSlowCases(JIT *jit, JumpList *jumps), JIT_addJump(JIT *jit, Jump jump, int32_t relativeOffset), JIT_addJumps(JIT *jit, JumpList *jumps, int32_t relativeOffset);
/// The first binds one, in the order in which they were noted.
void JIT_linkSlowCase(JIT *jit), JIT_linkAllSlowCases(JIT *jit);
void JIT_emitJumpSlowToHot(JIT *jit, Jump jump, int32_t relativeOffset);
int32_t JIT_jumpTarget(JIT *jit, const JSInstruction *instruction);
/// Instructions with steps: the main pass goes to the next step and names the place, the slow pass goes to the next step and jumps there.
void JIT_advanceToNextCheckpoint(JIT *jit), JIT_emitJumpSlowToHotForCheckpoint(JIT *jit, Jump jump), JIT_setFastPathResumePoint(JIT *jit);
Label JIT_fastPathResumePoint(JIT *jit);
/// `valueProfile`: the operand v of the instruction.
void JIT_emitValueProfilingSite(JIT *jit, uint32_t valueProfile, GPRReg value);
void JIT_emitArrayProfilingSiteWithCell(JIT *jit, const JSInstruction *instruction, size_t offsetOfArrayProfile, GPRReg cell, GPRReg scratch);
/// The distance of a field of the instruction's record from metadataTableRegister, and the address of it.
int32_t JIT_metadataOffset(JIT *jit, const JSInstruction *instruction, size_t field);
Address JIT_metadataAddress(JIT *jit, const JSInstruction *instruction, size_t field);
void JIT_materializePointerIntoMetadata(JIT *jit, const JSInstruction *instruction, size_t field, GPRReg dst);
uint32_t JIT_addToConstantPool(JIT *jit, JITConstantType type, uint32_t index);
void JIT_loadConstant(MacroAssembler *masm, uint32_t constantIndex, GPRReg dst), JIT_loadGlobalObject(MacroAssembler *masm, GPRReg dst), JIT_loadPropertyInlineCache(MacroAssembler *masm, uint32_t index, GPRReg dst);
void JIT_emitMaterializeMetadataAndConstantPoolRegisters(MacroAssembler *masm);
void JIT_loadCodeBlockConstant(JIT *jit, VirtualRegister constant, GPRReg dst);
void JIT_nearCallThunk(JIT *jit, const void *thunk), JIT_jumpThunk(JIT *jit, const void *thunk), JIT_exceptionCheckAt(JIT *jit, Jump jump);
/// emitWriteBarrier with ShouldFilterValue, which overwrites regT0 and regT1, and the one for a cell in a register.
void JIT_emitWriteBarrier(JIT *jit, VirtualRegister owner, VirtualRegister value), JIT_emitWriteBarrierForCell(JIT *jit, GPRReg owner, GPRReg scratch);
void JIT_resetSP(JIT *jit), JIT_emitRestoreCalleeSaves(JIT *jit);
int32_t JIT_stackPointerOffsetFor(const UnlinkedCodeBlock *code);
/// Where the exception of an operation is: the table of operations.h.
typedef enum ExceptionPlace {
    ExceptionPlace_InVM, ExceptionPlace_InFirst, ExceptionPlace_InSecond,
#define JIT_WHERE_1_VOID ExceptionPlace_InFirst
#define JIT_WHERE_1_VALUE ExceptionPlace_InSecond
#define JIT_WHERE_1_WORD ExceptionPlace_InSecond
#define JIT_WHERE_1_POINTER ExceptionPlace_InSecond
#define JIT_WHERE_1_PAIR ExceptionPlace_InVM
#if defined(__x86_64__) || defined(_M_X64)
#define JIT_WHERE_1_DOUBLE ExceptionPlace_InFirst
#else
#define JIT_WHERE_1_DOUBLE ExceptionPlace_InVM
#endif
#define JIT_WHERE_0_VOID ExceptionPlace_InVM
#define JIT_WHERE_0_VALUE ExceptionPlace_InVM
#define JIT_WHERE_0_WORD ExceptionPlace_InVM
#define JIT_WHERE_0_POINTER ExceptionPlace_InVM
#define JIT_WHERE_0_PAIR ExceptionPlace_InVM
#define JIT_WHERE_0_DOUBLE ExceptionPlace_InVM
#define JIT_WHERE_0_FLOAT ExceptionPlace_InVM
#define JIT_OPERATION(name, declaredThrowing, result, arguments) operation##name##_exception = JIT_WHERE_##declaredThrowing##_##result,
#include "operations.def"
#undef JIT_OPERATION
} ExceptionPlace;
/// updateTopCallFrame(): the number of the instruction into the frame, the frame into VMFields.topCallFrame. The macros do it first, then set the arguments, call and look for the exception.
/// The result is in returnValueGPR. JIT_callOperation(jit, operationCompareEq, argument, …): the arguments are EmitArg, all set at once.
void JIT_updateTopCallFrame(JIT *jit);
void JIT_callOperationAt(JIT *jit, const void *operation, bool checksException, ExceptionPlace where, uint32_t count, const EmitArg *arguments);
#define JIT_ARGUMENTS(...) (uint32_t)(sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg)), (const EmitArg[]){ __VA_ARGS__ }
#define JIT_callOperation(jit, operation, ...) JIT_callOperationAt((jit), (const void *)(uintptr_t)operation, true, operation##_exception, JIT_ARGUMENTS(__VA_ARGS__))
#define JIT_callOperationNoExceptionCheck(jit, operation, ...) JIT_callOperationAt((jit), (const void *)(uintptr_t)operation, false, ExceptionPlace_InVM, JIT_ARGUMENTS(__VA_ARGS__))
static inline EmitArg JIT_argument(GPRReg reg) { return (EmitArg){ .kind = Arg_Reg, .reg = reg }; }
static inline EmitArg JIT_argumentImm(int64_t value) { return (EmitArg){ .kind = Arg_BigImm, .value = value }; }
static inline EmitArg JIT_argumentPtr(const void *pointer) { return JIT_argumentImm((int64_t)(intptr_t)pointer); }
/// GlobalObjectArgument: loaded by the parallel move itself.
static inline EmitArg JIT_argumentGlobalObject(void) { return (EmitArg){ .kind = Arg_Addr, .reg = jitDataRegister, .offset = offsetof(BaselineJITData, globalObject) }; }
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
/// NULL: an instruction is missing, or there is no room for the code. With one count for the caller.
BaselineJITCode *JIT_compileAndLinkWithoutFinalizing(VM *vm, Arena *arena, CodeBlock *codeBlock, JITCompilationEffort effort);
/// On the thread of the runtime. Takes the count over.
CompilationResult JIT_finalizeOnMainThread(CodeBlock *codeBlock, BaselineJITCode *jitCode);
CompilationResult JIT_compileSync(CodeBlock *codeBlock, JITCompilationEffort effort);
extern const JITCodeMethods baselineJITCodeMethods;
const void *BaselineJITCode_getCallLinkDoneLocationForBytecodeIndex(const BaselineJITCode *code, BytecodeIndex index);
const void *BaselineJITCode_getPropertyInlineCacheDoneLocationForBytecodeIndex(const BaselineJITCode *code, BytecodeIndex index);
BaselineJITData *BaselineJITData_create(CodeBlock *codeBlock, uint32_t propertyCacheCount, uint32_t constantCount);
void BaselineJITData_destroy(BaselineJITData *data);
#endif
