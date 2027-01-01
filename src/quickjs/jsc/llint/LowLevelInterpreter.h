/// The macros of the interpreter, after llint/LowLevelInterpreter.asm and LowLevelInterpreter64.asm (two-clause BSD). The frame is that of frame.h.
///
/// An instruction is a function that ends in a jump to the next one. It follows the ordinary convention of C, so whatever a caller of the script keeps in callee-save registers is kept by the
/// compiler, but for the four that the prologue has put into locals 0 to 3. Its registers:
///
///                x64                        arm64
///     metadata   r12                        x5, and x25
///     PB         r13                        x6, and x26
///     numberTag  r14                        x7, and x27
///     mask       r15                        numberTag | 3, and x28
///     cfr        rdi, and rbp               x0, and x29
///     PC         rsi                        x1
///     t0 to t2   rdx, rcx, r8               x2, x3, x4: live only between a body and a piece of LLIntStubs.c
///
/// On x64 there are too few registers for arguments, so the four are registers with a name, and the compiler has to leave them alone: `-ffixed-r12 -ffixed-r13 -ffixed-r14 -ffixed-r15`. Without
/// these flags this header does not compile. `tests/jsc/llint/registers.sh` looks at each object file for what the convention does not forbid: a call, and a write to one of the four.
///
/// **A body calls nothing.** It jumps: to the next instruction, or into a piece of LLIntStubs.c that calls for it.
///
/// Flags of every file of instructions, beside those four: `-O2 -fomit-frame-pointer -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -fno-stack-protector`. Loops here are short, and one
/// that is unrolled pushes registers at the head of the body.
///
/// A file of instructions is read once more for each width:
///
///     #include "LowLevelInterpreter.h"
///     #ifndef LLINT_WIDTH
///     #define LLINT_FILE "LowLevelInterpreter1.c"
///     #include "LLIntWidths.h"
///     #else
///     LLINT_OP(mov) { LLINT_RETURN(mov, 0, LLINT_VALUE(1)); }
///     #endif
#ifndef LOKMA_LOW_LEVEL_INTERPRETER_H
#define LOKMA_LOW_LEVEL_INTERPRETER_H
#include "code_block.h"
#include "operations.h"
#include "osr.h"
#pragma GCC visibility push(hidden)

#if defined(__x86_64__)
register const MetadataTable *metadataTable __asm__("r12");
register const uint8_t *PB __asm__("r13");
register uint64_t numberTag __asm__("r14");
register uint64_t notCellMask __asm__("r15");
#define LLINT_PARAMS CallFrame *cfr, uint64_t PC, uint64_t t0, uint64_t t1, uint64_t t2
#define LLINT_ARGS cfr, PC, t0, t1, t2
#define LLINT_UNUSED() ((void)cfr, (void)PC, (void)t0, (void)t1, (void)t2)
#define LLINT_NOT_CELL_MASK notCellMask
#elif defined(__aarch64__)
#define LLINT_PARAMS CallFrame *cfr, uint64_t PC, uint64_t t0, uint64_t t1, uint64_t t2, const MetadataTable *metadataTable, const uint8_t *PB, uint64_t numberTag
#define LLINT_ARGS cfr, PC, t0, t1, t2, metadataTable, PB, numberTag
#define LLINT_UNUSED() ((void)metadataTable, (void)PB, (void)numberTag, (void)cfr, (void)PC, (void)t0, (void)t1, (void)t2)
#define LLINT_NOT_CELL_MASK (numberTag | 3)
#endif
_Static_assert(NotCellMask == (NumberTag | 3), "one instruction from numberTag");
typedef void LLIntHandler(LLINT_PARAMS);
/// By width, then by the byte in the bytecode. A byte without an instruction leads to a stop.
extern LLIntHandler *const LLInt_opcodeMap[3][256];

/// How many operands an instruction has, the number of its record of metadata too.
enum {
#define LLINT_LENGTH(name, operands, metadata, checkpoints, tmps) op_##name##_length = sizeof(operands) - 1 + (op_##name < numberOfBytecodesWithMetadata),
    FOR_EACH_BYTECODE_ID(LLINT_LENGTH)
#undef LLINT_LENGTH
};
/// Width 1, 2 or 4: where operand `index` begins behind PC, and the distance to the next instruction. PC of a wide one is that of its prefix.
#define LLINT_OPERAND_OFFSET(width, index) ((width) == 1 ? 1 + (index) : 2 + (width) * (index))
#define LLINT_ADVANCE(width, name) LLINT_OPERAND_OFFSET(width, op_##name##_length)

#define LLINT_JOIN2(a, b) a##b
#define LLINT_JOIN(a, b) LLINT_JOIN2(a, b)
#define LLINT_SYMBOL(name) LLINT_JOIN(name, LLINT_SUFFIX)
#define LLINT_OP(name) void LLINT_SYMBOL(llint_op_##name)(LLINT_PARAMS)
#define LLINT_INLINE static inline __attribute__((always_inline))

LLINT_INLINE int32_t LLInt_get(const uint8_t *PB, uint64_t PC, uint32_t width, uint32_t index)
{
    const uint8_t *at = PB + PC + LLINT_OPERAND_OFFSET(width, index);
    if (width == 1)
        return *(const int8_t *)at;
    if (width == 2) {
        int16_t half;
        __builtin_memcpy(&half, at, sizeof(half));
        return half;
    }
    int32_t word;
    __builtin_memcpy(&word, at, sizeof(word));
    return word;
}
LLINT_INLINE uint32_t LLInt_getu(const uint8_t *PB, uint64_t PC, uint32_t width, uint32_t index)
{
    uint32_t value = (uint32_t)LLInt_get(PB, PC, width, index);
    return width == 1 ? (uint8_t)value : width == 2 ? (uint16_t)value : value;
}
LLINT_INLINE EncodedJSValue LLInt_loadConstantOrVariable(const CallFrame *cfr, uint32_t width, int32_t index)
{
    int32_t first = width == 1 ? FirstConstantRegisterIndex8 : width == 2 ? FirstConstantRegisterIndex16 : FirstConstantRegisterIndex;
    if (__builtin_expect(index >= first, 0))
        return cfr->codeBlock->constantRegisters[index - first];
    return ((const EncodedJSValue *)(const void *)cfr)[index];
}
LLINT_INLINE void *LLInt_metadata(const MetadataTable *table, uint32_t opcode, uint32_t id, size_t size, size_t alignment)
{
    enum { table32 = ((numberOfBytecodesWithMetadata + 1) * 2 + 3) & ~3 };
    uint32_t offset = table[opcode];
    if (__builtin_expect(!offset, 0))
        offset = *(const uint32_t *)(const void *)((const char *)table + table32 + opcode * 4);
    uintptr_t at = (uintptr_t)table + offset + id * (uint32_t)size;
    return (void *)((at + alignment - 1) & ~(uintptr_t)(alignment - 1));
}
LLINT_INLINE void LLInt_valueProfile(const MetadataTable *table, uint32_t id, EncodedJSValue value)
{
    __atomic_store_n((EncodedJSValue *)(void *)((char *)(uintptr_t)table + valueProfileOffsetFor(id)), value, __ATOMIC_RELAXED);
}

/// In a body. An operand is named by its place in the letters of FOR_EACH_BYTECODE_ID, from 0.
#define LLINT_GET(index) LLInt_get(PB, PC, LLINT_WIDTH, index)
#define LLINT_GETU(index) LLInt_getu(PB, PC, LLINT_WIDTH, index)
#define LLINT_REGISTER(index) (((EncodedJSValue *)(void *)cfr)[LLINT_GET(index)])
#define LLINT_VALUE(index) LLInt_loadConstantOrVariable(cfr, LLINT_WIDTH, LLINT_GET(index))
#define LLINT_METADATA(name, Type) ((Type *)LLInt_metadata(metadataTable, op_##name, LLINT_GETU(op_##name##_length - 1), sizeof(Type), _Alignof(Type)))
#define LLINT_PROFILE(index, value) LLInt_valueProfile(metadataTable, LLINT_GETU(index), (value))

/// t0 to t2 carry nothing over a dispatch: an empty piece of assembly says so and costs no instruction.
#define LLINT_FORGET() __asm__("" : "=r"(t0), "=r"(t1), "=r"(t2))
#define LLINT_JUMP(handler) do { __attribute__((musttail)) return (handler)(LLINT_ARGS); } while (0)
#define LLINT_NEXT_INSTRUCTION() do { LLINT_FORGET(); LLINT_JUMP(LLInt_opcodeMap[0][PB[PC]]); } while (0)
#define LLINT_DISPATCH(name) do { PC += LLINT_ADVANCE(LLINT_WIDTH, name); LLINT_NEXT_INSTRUCTION(); } while (0)
#define LLINT_RETURN(name, dst, value) do { LLINT_REGISTER(dst) = (value); LLINT_DISPATCH(name); } while (0)
#define LLINT_RETURN_PROFILED(name, dst, profile, value) \
    do { EncodedJSValue llintResult = (value); LLINT_PROFILE(profile, llintResult); LLINT_REGISTER(dst) = llintResult; LLINT_DISPATCH(name); } while (0)
/// Operand `index` is the distance of a jump. 0: it stands in outOfLineJumpTargets.
#define LLINT_JUMP_TARGET(index) \
    do { \
        int32_t llintTarget = LLINT_GET(index); \
        if (__builtin_expect(!llintTarget, 0)) \
            LLINT_SLOW_JUMP(llint_slow_path_out_of_line_jump_target); \
        PC += (uint64_t)(int64_t)llintTarget; \
        LLINT_NEXT_INSTRUCTION(); \
    } while (0)

/// The slow ways. The function gets the frame and the address of the instruction, and gives an address in the bytecode and a second word; LLInt_exceptionSignal there throws.
///   LLINT_SLOW(name, function)            goes on behind the instruction that the address names, which is `name`
///   LLINT_SLOW_JUMP(function)             goes on at the address
///   LLINT_SLOW_THEN(function, handler)    goes on in `handler`, a body, with the second word in t0 and PC from the address
/// All run with the frame pointer = cfr and one return address below it, so the function may call an operation with JIT_OPERATION_PROLOGUE.
#define LLINT_SLOW_AT(function, advance) \
    do { t0 = (uintptr_t)(function); t1 = (uint64_t)(advance); __asm__("" : "=r"(t2)); LLINT_JUMP(llint_call_slow_path); } while (0)
#define LLINT_SLOW(name, function) LLINT_SLOW_AT(function, LLINT_ADVANCE(LLINT_WIDTH, name))
#define LLINT_SLOW_JUMP(function) LLINT_SLOW_AT(function, 0)
#define LLINT_SLOW_THEN(function, handler) \
    do { t0 = (uintptr_t)(function); t1 = (uintptr_t)(handler); __asm__("" : "=r"(t2)); LLINT_JUMP(llint_call_slow_path_then); } while (0)
/// The varargs calls. `size` gives the place of the new frame in its second word; the stack pointer goes there, then `fill` writes it, and `handler` finds it in t0.
#define LLINT_SLOW_FRAME(size, fill, handler) \
    do { cfr->callSiteIndex = (uint32_t)PC; t0 = (uintptr_t)(size); t1 = (uintptr_t)(fill); t2 = (uintptr_t)(handler); LLINT_JUMP(llint_call_varargs_frame); } while (0)
#define LLINT_THROW() LLINT_JUMP(llint_throw_from_slow_path_trampoline)
/// A body of the same file that another one jumps to.
#define LLINT_STEP(name) LLINT_SYMBOL(llint_step_##name)
#define LLINT_DECLARE_STEP(name) static LLIntHandler LLINT_STEP(name)
#define LLINT_DEFINE_STEP(name) static void LLINT_STEP(name)(LLINT_PARAMS)

/// callHelper. `piece`: `tail_call`, or a name of FOR_EACH_LLINT_CALL. That one goes on in LLINT_AFTER_CALL(piece), a body, with the result in t0 and PC out of callSiteIndex; nothing else
/// lives over a call.
#define LLINT_CALL(piece, info, calleeValue, argv, argc) \
    do { \
        CallFrame *llintFrame = (CallFrame *)(void *)((EncodedJSValue *)(void *)cfr - (argv)); \
        llintFrame->argumentCountIncludingThis = (argc); \
        cfr->callSiteIndex = (uint32_t)PC; \
        llintFrame->callee = (calleeValue); \
        LLINT_INVOKE(piece, info, llintFrame); \
    } while (0)
/// The same with a frame that has its arguments, their number and the callee.
#define LLINT_INVOKE(piece, info, frame) \
    do { \
        CallLinkInfo *llintInfo = (info); \
        CallFrame *llintNew = (frame); \
        const void *llintTarget = LLInt_defaultCallThunk; \
        CodeBlock *llintCodeBlock = NULL; \
        if (__builtin_expect(llintInfo->callee == llintNew->callee || (llintInfo->callee & CallLinkInfo_polymorphicCalleeMask), 1)) \
            llintTarget = llintInfo->monomorphicCallDestination, llintCodeBlock = llintInfo->codeBlock; \
        llintNew->codeBlock = llintCodeBlock; \
        t0 = (uintptr_t)llintInfo, t1 = (uintptr_t)llintNew, t2 = (uintptr_t)llintTarget; \
        LLINT_JUMP(LLINT_SYMBOL(llint_piece_##piece)); \
    } while (0)
#define LLINT_AFTER_CALL(piece) void LLINT_SYMBOL(llint_after_##piece)(LLINT_PARAMS)

/// The places that call. Merged code of DFG and FTL returns to them as if they had.
#define FOR_EACH_LLINT_CALL(OP) \
    OP(call) OP(call_ignore_result) OP(construct) OP(super_construct) OP(call_direct_eval) OP(call_varargs) OP(call_varargs_with_spread) OP(construct_varargs) \
    OP(super_construct_varargs) OP(iterator_open) OP(async_iterator_open) OP(iterator_next) OP(async_iterator_next)
/// Accessors: the interpreter calls them out of C. Only an exit goes to these places.
#define FOR_EACH_LLINT_ACCESSOR(OP) \
    OP(get_by_id) OP(get_by_id_direct) OP(get_length) OP(get_by_val) OP(get_private_name) OP(put_by_id) OP(put_by_val) OP(put_by_val_direct) OP(in_by_id) OP(in_by_val) \
    OP(instanceof) OP(enumerator_get_by_val) OP(enumerator_put_by_val) OP(enumerator_in_by_val)
#define LLINT_DECLARE_RETURN(name) \
    LLIntHandler llint_after_##name##_narrow, llint_after_##name##_wide16, llint_after_##name##_wide32; \
    extern const char llint_op_##name##_return_location_narrow[], llint_op_##name##_return_location_wide16[], llint_op_##name##_return_location_wide32[];
#define LLINT_DECLARE_PIECE(name) LLINT_DECLARE_RETURN(name) LLIntHandler llint_piece_##name##_narrow, llint_piece_##name##_wide16, llint_piece_##name##_wide32;
FOR_EACH_LLINT_CALL(LLINT_DECLARE_PIECE)
FOR_EACH_LLINT_ACCESSOR(LLINT_DECLARE_RETURN)
#undef LLINT_DECLARE_PIECE
#undef LLINT_DECLARE_RETURN

LLIntHandler llint_piece_tail_call_narrow, llint_piece_tail_call_wide16, llint_piece_tail_call_wide32;
LLIntHandler llint_call_slow_path, llint_call_slow_path_then, llint_call_varargs_frame, llint_call_loop_osr, llint_throw_from_slow_path_trampoline;
/// Back to the caller with t0.
LLIntHandler llint_do_return;
/// The end of each prologue. t0: how many arguments get no profile, 1 for `new`, or -1 for code that has none.
LLIntHandler llint_function_initialization;
LLIntHandler llint_catch_body_narrow, llint_catch_body_wide16, llint_catch_body_wide32;

/// Addresses of machine code that no C calls. Entries begin where the caller has pushed the return address (x64) or put it into the link register.
void llint_program_prologue(void), llint_module_program_prologue(void), llint_eval_prologue(void), llint_function_for_call_prologue(void), llint_function_for_construct_prologue(void),
    llint_function_for_call_arity_check(void), llint_function_for_construct_arity_check(void);
/// These two and the one above are what targetMachinePCForThrow may be. They need the frame pointer of a frame that has a CodeBlock or a callee, and nothing else.
void llint_handle_uncaught_exception(void);
LLIntHandler llint_op_catch_narrow, llint_op_catch_wide16, llint_op_catch_wide32;
/// Exits jump here with points 1 to 6 of osr.h, the first one with the offset of the instruction in regT4.
void llint_normal_osr_exit_trampoline(void), llint_checkpoint_osr_exit_trampoline(void), llint_checkpoint_osr_exit_from_inlined_call_trampoline(void);
/// Where a merged comparator of `sort` returns to after an exit: the call of `sort` runs again.
void llint_array_sort_comparator_return_trampoline(void);
/// What monomorphicCallDestination may be without a thunk of the JIT. The callee is in regT0, the CallLinkInfo in regT2.
void llint_default_call_trampoline(void), llint_virtual_call_trampoline(void), llint_virtual_construct_trampoline(void), llint_virtual_tail_call_trampoline(void),
    llint_polymorphic_normal_call_trampoline(void), llint_polymorphic_closure_call_trampoline(void);
/// The entries of a NativeExecutable without a thunk of the JIT. They write the head of the frame, `codeBlock` too.
void llint_native_call_trampoline(void), llint_native_construct_trampoline(void);
/// handleHostCall: the target of a call whose callee was no JSFunction and has run already. It gives back VMFields.encodedHostCallReturnValue, not protected. The callee in the frame is a cell.
void llint_get_host_call_return_value(void);
/// The target of a call that has thrown while it looked for its target: the exception belongs to the caller, whose frame pointer is still there.
void llint_throw_during_call_trampoline(void);
/// The destination of a link that is not made: the trampoline above, or the thunk of the JIT.
extern const void *LLInt_defaultCallThunk;

/// Only a place for the labels of the accessors, never entered from the top.
#define LLINT_DECLARE_UNREACHABLE(name) void llint_unreachable_##name##_narrow(void), llint_unreachable_##name##_wide16(void), llint_unreachable_##name##_wide32(void);
FOR_EACH_LLINT_ACCESSOR(LLINT_DECLARE_UNREACHABLE)
#undef LLINT_DECLARE_UNREACHABLE

/// VMFields are the first member of JSRuntime on the new core, HeapBarrierState the second.
enum { LLInt_VMFieldsOffset = 0, LLInt_barrierStateOffset = sizeof(VMFields) };
/// The value of an Exception stands behind the head of its cell.
enum { LLInt_exceptionValueOffset = sizeof(JSCell) };
/// Way 1. ValueException if VM.exception is set.
EncodedJSValue llint_vm_entry_to_javascript(const void *entry, VM *vm, const ProtoCallFrame *protoCallFrame);
/// The same with a NativeFunction in the place of the entry. Its frame is topCallFrame, and not the frame pointer of whoever called it. Its result comes back as it gave it, protected.
EncodedJSValue llint_vm_entry_to_native(const void *function, VM *vm, const ProtoCallFrame *protoCallFrame);

/// The functions in C behind the frame of the interpreter. `llint_entry_osr...` and `llint_replace` give machine code or NULL first.
SlowPathFunction llint_entry_osr, llint_entry_osr_function_for_call, llint_entry_osr_function_for_construct, llint_entry_osr_function_for_call_arityCheck,
    llint_entry_osr_function_for_construct_arityCheck, llint_replace, llint_loop_osr, llint_slow_path_handle_exception, llint_slow_path_retrieve_and_clear_exception_if_catchable,
    llint_slow_path_profile_catch, llint_slow_path_out_of_line_jump_target, llint_slow_path_handle_traps, llint_slow_path_enter;
/// Second word: 0, or the frame that throws.
UGPRPair llint_check_stack_and_vm_traps(CallFrame *frame, const uint8_t *instruction, void *newStackPointer);
/// 0 and the number of arguments that are missing, or 1 and the frame that throws.
UGPRPair llint_slow_path_arityCheck(CallFrame *frame, const uint8_t *instruction);
/// The address of the instruction, or 1 for Baseline, and where to jump. An exception is in VM.exception alone.
UGPRPair llint_slow_path_checkpoint_osr_exit(CallFrame *frame, EncodedJSValue unused), llint_slow_path_checkpoint_osr_exit_from_inlined_call(CallFrame *frame, EncodedJSValue result);
/// After an exit whose merged comparator has returned: the address of the call of `sort`, or 1 for Baseline, and where to jump.
UGPRPair llint_slow_path_array_sort_comparator_return(CallFrame *frame, EncodedJSValue unused);
/// The target, and 0 or an exception. They write the CodeBlock into the new frame.
UGPRPair llint_default_call(CallFrame *calleeFrame, CallLinkInfo *info), llint_virtual_call(CallFrame *calleeFrame, CallLinkInfo *info), llint_polymorphic_call(CallFrame *calleeFrame, CallLinkInfo *info);
void llint_throw_stack_overflow_error(VM *vm, const ProtoCallFrame *protoCallFrame);
#pragma GCC visibility pop
#endif
