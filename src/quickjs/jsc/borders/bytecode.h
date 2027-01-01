/// Border of block 1: the bytecode that every tier runs. From the behaviour of bytecode/BytecodeList.rb, Instruction.h, Fits.h, BytecodeIndex.h, VirtualRegister.h, CodeOrigin.h,
/// InlineCallFrame.h, HandlerInfo.h, JumpTable.h (three-clause BSD) and BytecodeUseDef.h (two-clause BSD).
///
/// The parser of quickjs-ng goes on writing stack code up to resolve_variables(). Behind it bytecompiler/BytecodeGenerator.c writes these instructions in place of
/// resolve_labels(). They are the instructions of JavaScriptCore by name and operands, so the parser of DFG meets what it expects.
#ifndef LOKMA_BYTECODE_H
#define LOKMA_BYTECODE_H
#include "frame.h"

enum { FirstConstantRegisterIndex8 = 16, FirstConstantRegisterIndex16 = 64 };
static inline bool VirtualRegister_isConstant(VirtualRegister r) { return r >= FirstConstantRegisterIndex; }
static inline bool VirtualRegister_isLocal(VirtualRegister r) { return r < 0; }
static inline bool VirtualRegister_isArgument(VirtualRegister r) { return r >= CallFrameSlot_thisArgument && r < InvalidVirtualRegister; }
static inline uint32_t VirtualRegister_toLocal(VirtualRegister r) { return (uint32_t)(-1 - r); }
static inline uint32_t VirtualRegister_toArgument(VirtualRegister r) { return (uint32_t)(r - CallFrameSlot_thisArgument); }
static inline uint32_t VirtualRegister_toConstantIndex(VirtualRegister r) { return (uint32_t)(r - FirstConstantRegisterIndex); }

/// The distance of the instruction from the beginning, and which step of it: some have more than one, with a way out between two of them (checkpoints).
typedef uint32_t BytecodeIndex;
struct UnlinkedCodeBlock;
enum { numberOfCheckpointBits = 2 };
#define invalidBytecodeIndex UINT32_C(0xffffffff)
static inline BytecodeIndex BytecodeIndex_make(uint32_t offset, uint32_t checkpoint)
{
    if (offset > (UINT32_MAX >> numberOfCheckpointBits) || checkpoint >= (1u << numberOfCheckpointBits))
        __builtin_trap();
    BytecodeIndex result = offset << numberOfCheckpointBits | checkpoint;
    if (result == invalidBytecodeIndex)
        __builtin_trap();
    return result;
}
static inline uint32_t BytecodeIndex_offset(BytecodeIndex i) { return i >> numberOfCheckpointBits; }
static inline uint32_t BytecodeIndex_checkpoint(BytecodeIndex i) { return i & ((1u << numberOfCheckpointBits) - 1); }

/// In memory: the number of the instruction in one byte, then its operands, one byte each. In front of an instruction with an operand that does not fit stands `wide16` or
/// `wide32`: then each has two or four bytes. No alignment. The constant n is 16 + n in one byte and 64 + n in two.
///
/// OP(name, operands, metadata, checkpoints, temporaries of the checkpoints). One letter for each operand:
///   r register, read          w register, written       x register, read and written
///   u number without a sign   i number with a sign      j jump: distance from this instruction, 0: ask outOfLineJumpTargets
///   a number of an identifier f number of a function    t number of a jump table
///   v number of a value profile                         p number of an arithmetic profile
///   s register that only says where a row of registers begins. Which of the row are read says computeUsesForBytecodeIndex(); `firstFree` of the varargs calls is never read
/// The letters r, w and x are the whole truth for an instruction without checkpoints but for: the calls with argc and argv, new_array, new_array_with_spread, strcat,
/// async_iterator_next (its resume value), enter (writes all variables), save_generator_locals and restore_generator_locals (the registers of the bit vector).
/// Behind them an instruction with metadata has one more operand: the number of its record.
#define FOR_EACH_BYTECODE_ID(OP) \
    OP(tail_call_varargs, "wrrrsi", OpCallVarargs_Metadata, 2, 1) \
    OP(call_varargs, "wrrrsiv", OpCallVarargs_Metadata, 2, 1) \
    OP(call_varargs_with_spread, "wrrssuuv", OpCallVarargs_Metadata, 2, 1) \
    OP(iterator_next, "wwrrruvvv", OpIteratorNext_Metadata, 3, 1) \
    OP(construct_varargs, "wrrrsiv", OpCallVarargs_Metadata, 2, 1) \
    OP(super_construct_varargs, "wrrrsiv", OpSuperConstruct_Metadata, 2, 1) \
    OP(iterator_open, "wwrruvvvu", OpIteratorOpen_Metadata, 2, 0) \
    OP(async_iterator_open, "wwrruvvv", OpAsyncIteratorOpen_Metadata, 2, 0) \
    OP(instanceof, "wrrwvv", OpInstanceof_Metadata, 3, 0) \
    OP(set_private_brand, "rr", OpSetPrivateBrand_Metadata, 0, 0) \
    OP(check_private_brand, "rr", OpCheckPrivateBrand_Metadata, 0, 0) \
    OP(put_by_id, "raru", OpPutById_Metadata, 0, 0) \
    OP(construct, "wruuv", OpCallVarargs_Metadata, 0, 0) \
    OP(super_construct, "wruuv", OpSuperConstruct_Metadata, 0, 0) \
    OP(tail_call, "wruu", OpCall_Metadata, 0, 0) \
    OP(call_direct_eval, "wruurruv", OpCallVarargs_Metadata, 0, 0) \
    OP(create_generator, "wru", CachedCallee_Metadata, 0, 0) \
    OP(create_async_generator, "wru", CachedCallee_Metadata, 0, 0) \
    OP(create_promise, "wr", CachedCallee_Metadata, 0, 0) \
    OP(catch, "ww", OpCatch_Metadata, 0, 0) \
    OP(new_array_with_size, "wr", ArrayAllocationProfile, 0, 0) \
    OP(new_array_buffer, "wru", ArrayAllocationProfile, 0, 0) \
    OP(get_by_id, "wrav", OpGetById_Metadata, 0, 0) \
    OP(get_length, "wrv", OpGetLength_Metadata, 0, 0) \
    OP(new_array_with_species, "wrrv", OpNewArrayWithSpecies_Metadata, 0, 0) \
    OP(call, "wruuv", OpCall_Metadata, 0, 0) \
    OP(call_ignore_result, "ruu", OpCall_Metadata, 0, 0) \
    OP(async_iterator_next, "wrrruuv", OpAsyncIteratorNext_Metadata, 0, 0) \
    OP(resolve_scope, "wrauu", OpResolveScope_Metadata, 0, 0) \
    OP(get_from_scope, "wrauuuv", OpGetFromScope_Metadata, 0, 0) \
    OP(put_to_scope, "raruuu", OpPutToScope_Metadata, 0, 0) \
    OP(create_this, "wru", CachedCallee_Metadata, 0, 0) \
    OP(new_object, "wu", ObjectAllocationProfile, 0, 0) \
    OP(new_array, "wsuu", ArrayAllocationProfile, 0, 0) \
    OP(put_private_name, "rrru", OpPutPrivateName_Metadata, 0, 0) \
    OP(get_private_name, "wrrv", OpGetPrivateName_Metadata, 0, 0) \
    OP(get_by_val_with_this, "wrrrv", ArrayProfile, 0, 0) \
    OP(get_by_val, "wrrv", ArrayProfile, 0, 0) \
    OP(put_by_val, "rrru", ArrayProfile, 0, 0) \
    OP(put_by_val_direct, "rrru", ArrayProfile, 0, 0) \
    OP(in_by_val, "wrr", ArrayProfile, 0, 0) \
    OP(enumerator_next, "wxxrr", OpEnumerator_Metadata, 0, 0) \
    OP(enumerator_in_by_val, "wrrrrr", OpEnumerator_Metadata, 0, 0) \
    OP(enumerator_has_own_property, "wrrrrr", OpEnumerator_Metadata, 0, 0) \
    OP(enumerator_put_by_val, "rrrrrru", OpEnumerator_Metadata, 0, 0) \
    OP(to_this, "xuv", OpToThis_Metadata, 0, 0) \
    OP(enumerator_get_by_val, "wrrrrrv", OpEnumerator_Metadata, 0, 0) \
    OP(get_by_id_direct, "wrav", OpGetByIdDirect_Metadata, 0, 0) \
    OP(jneq_ptr, "rrj", OpJneqPtr_Metadata, 0, 0) \
    OP(iterator_close_check, "xrrj", OpIteratorCloseCheck_Metadata, 0, 0) \
    OP(get_argument, "wiv", none, 0, 0) \
    OP(get_from_arguments, "wruv", none, 0, 0) \
    OP(get_prototype_of, "wrv", none, 0, 0) \
    OP(get_internal_field, "wruv", none, 0, 0) \
    OP(get_by_id_with_this, "wrrav", none, 0, 0) \
    OP(to_object, "wruv", none, 0, 0) \
    OP(in_by_id, "wra", none, 0, 0) \
    OP(has_private_name, "wrr", none, 0, 0) \
    OP(has_private_brand, "wrr", none, 0, 0) \
    OP(put_by_id_with_this, "rraru", none, 0, 0) \
    OP(del_by_id, "wrau", none, 0, 0) \
    OP(put_by_val_with_this, "rrrru", none, 0, 0) \
    OP(del_by_val, "wrru", none, 0, 0) \
    OP(put_getter_by_id, "raur", none, 0, 0) \
    OP(put_setter_by_id, "raur", none, 0, 0) \
    OP(put_getter_setter_by_id, "raurr", none, 0, 0) \
    OP(put_getter_by_val, "rrur", none, 0, 0) \
    OP(put_setter_by_val, "rrur", none, 0, 0) \
    OP(define_data_property, "rrrr", none, 0, 0) \
    OP(define_accessor_property, "rrrrr", none, 0, 0) \
    OP(jmp, "j", none, 0, 0) OP(jtrue, "rj", none, 0, 0) OP(jfalse, "rj", none, 0, 0) \
    OP(jeq_null, "rj", none, 0, 0) OP(jneq_null, "rj", none, 0, 0) OP(jundefined_or_null, "rj", none, 0, 0) OP(jnundefined_or_null, "rj", none, 0, 0) \
    OP(jeq_ptr, "rrj", none, 0, 0) \
    OP(jeq, "rrj", none, 0, 0) OP(jstricteq, "rrj", none, 0, 0) OP(jneq, "rrj", none, 0, 0) OP(jnstricteq, "rrj", none, 0, 0) \
    OP(jless, "rrj", none, 0, 0) OP(jlesseq, "rrj", none, 0, 0) OP(jgreater, "rrj", none, 0, 0) OP(jgreatereq, "rrj", none, 0, 0) \
    OP(jnless, "rrj", none, 0, 0) OP(jnlesseq, "rrj", none, 0, 0) OP(jngreater, "rrj", none, 0, 0) OP(jngreatereq, "rrj", none, 0, 0) \
    OP(jbelow, "rrj", none, 0, 0) OP(jbeloweq, "rrj", none, 0, 0) \
    OP(loop_hint, "", none, 0, 0) \
    OP(switch_imm, "tr", none, 0, 0) OP(switch_char, "tr", none, 0, 0) OP(switch_string, "tr", none, 0, 0) \
    OP(new_func, "wrf", none, 0, 0) OP(new_func_exp, "wrf", none, 0, 0) \
    OP(new_generator_func, "wrf", none, 0, 0) OP(new_generator_func_exp, "wrf", none, 0, 0) \
    OP(new_async_func, "wrf", none, 0, 0) OP(new_async_func_exp, "wrf", none, 0, 0) \
    OP(new_async_generator_func, "wrf", none, 0, 0) OP(new_async_generator_func_exp, "wrf", none, 0, 0) \
    OP(set_function_name, "rr", none, 0, 0) \
    OP(ret, "r", none, 0, 0) \
    OP(strcat, "wsi", none, 0, 0) \
    OP(to_primitive, "wr", none, 0, 0) \
    OP(to_property_key, "wr", none, 0, 0) \
    OP(to_property_key_or_number, "wr", none, 0, 0) \
    OP(put_to_arguments, "rur", none, 0, 0) \
    OP(push_with_scope, "wrr", none, 0, 0) \
    OP(create_lexical_environment, "wrrr", none, 0, 0) \
    OP(get_parent_scope, "wr", none, 0, 0) \
    OP(throw, "r", none, 0, 0) \
    OP(throw_static_error, "ru", none, 0, 0) \
    OP(get_property_enumerator, "wr", none, 0, 0) \
    OP(unreachable, "", none, 0, 0) \
    OP(create_rest, "wu", none, 0, 0) \
    OP(yield, "ur", none, 0, 0) \
    OP(save_generator_locals, "ruuu", none, 0, 0) \
    OP(restore_generator_locals, "ruuv", none, 0, 0) \
    OP(check_traps, "", none, 0, 0) \
    OP(resolve_scope_for_hoisting_func_decl_in_eval, "wra", none, 0, 0) \
    OP(put_internal_field, "rur", none, 0, 0) \
    OP(nop, "", none, 0, 0) \
    OP(wide16, "", none, 0, 0) OP(wide32, "", none, 0, 0) \
    OP(enter, "", none, 0, 0) \
    OP(get_scope, "w", none, 0, 0) \
    OP(create_direct_arguments, "w", none, 0, 0) \
    OP(create_scoped_arguments, "wr", none, 0, 0) \
    OP(create_cloned_arguments, "w", none, 0, 0) \
    OP(new_promise, "w", none, 0, 0) \
    OP(new_async_function_generator, "wu", none, 0, 0) \
    OP(argument_count, "w", none, 0, 0) \
    OP(check_tdz, "rr", none, 0, 0) \
    OP(new_array_with_spread, "wsuu", none, 0, 0) \
    OP(spread, "wr", none, 0, 0) \
    OP(new_reg_exp, "wr", none, 0, 0) \
    OP(mov, "wr", none, 0, 0) \
    OP(eq, "wrr", none, 0, 0) OP(neq, "wrr", none, 0, 0) OP(stricteq, "wrr", none, 0, 0) OP(nstricteq, "wrr", none, 0, 0) \
    OP(less, "wrr", none, 0, 0) OP(lesseq, "wrr", none, 0, 0) OP(greater, "wrr", none, 0, 0) OP(greatereq, "wrr", none, 0, 0) \
    OP(below, "wrr", none, 0, 0) OP(beloweq, "wrr", none, 0, 0) \
    OP(mod, "wrr", none, 0, 0) OP(pow, "wrr", none, 0, 0) OP(urshift, "wrr", none, 0, 0) \
    OP(add, "wrrpu", none, 0, 0) OP(mul, "wrrpu", none, 0, 0) OP(div, "wrrpu", none, 0, 0) OP(sub, "wrrpu", none, 0, 0) \
    OP(bitand, "wrrpu", none, 0, 0) OP(bitor, "wrrpu", none, 0, 0) OP(bitxor, "wrrpu", none, 0, 0) \
    OP(lshift, "wrrp", none, 0, 0) OP(rshift, "wrrp", none, 0, 0) \
    OP(eq_null, "wr", none, 0, 0) OP(neq_null, "wr", none, 0, 0) OP(to_string, "wr", none, 0, 0) OP(is_empty, "wr", none, 0, 0) OP(typeof_is_undefined, "wr", none, 0, 0) \
    OP(typeof_is_object, "wr", none, 0, 0) OP(typeof_is_function, "wr", none, 0, 0) OP(is_undefined_or_null, "wr", none, 0, 0) OP(is_boolean, "wr", none, 0, 0) \
    OP(is_number, "wr", none, 0, 0) OP(is_object, "wr", none, 0, 0) OP(is_callable, "wr", none, 0, 0) OP(is_constructor, "wr", none, 0, 0) OP(inc, "xp", none, 0, 0) \
    OP(dec, "xp", none, 0, 0) OP(negate, "wrpu", none, 0, 0) OP(not, "wr", none, 0, 0) OP(identity_with_profile, "xuu", none, 0, 0) OP(typeof, "wr", none, 0, 0) \
    OP(is_cell_with_type, "wru", none, 0, 0) OP(has_structure_with_flags, "wru", none, 0, 0) OP(to_number, "wrp", none, 0, 0) OP(to_numeric, "wrp", none, 0, 0) \
    OP(bitnot, "wrp", none, 0, 0) OP(unsigned, "wrp", none, 0, 0)

/// `check_tdz` has a second operand as in Bun's fork: a constant with the name of the variable for the text of the error, or `undefined`.
/// The order is JavaScriptCore's: hasCheckpoints() and hasMetadata() are comparisons with a number, so the instructions with checkpoints stand first, then those with metadata in
/// falling alignment. A prefix has neither and stands behind them.
typedef enum OpcodeID {
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) op_##name,
    FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE
    numOpcodeIDs,
    numberOfBytecodesWithCheckpoints = op_instanceof + 1,
    numberOfBytecodesWithMetadata = op_iterator_close_check + 1
} OpcodeID;
typedef struct JSOpcodeTraits { const char *name, *operands; uint16_t metadataSize, metadataAlignment; uint8_t checkpointCount, tmpCount; } JSOpcodeTraits;
extern const JSOpcodeTraits opcodeTraits[numOpcodeIDs];

enum { maxOpcodeOperands = 10 };
/// An instruction, decoded. The interpreter decodes for itself, everybody else through this.
typedef struct JSInstruction {
    uint8_t opcodeID, width, size, operandCount;
    /// In the order of the letters. A register is a VirtualRegister, whatever its width was.
    int32_t operands[maxOpcodeOperands];
    int32_t metadataID;
} JSInstruction;
JSInstruction JSInstructionStream_at(const uint8_t *instructions, uint32_t offset);
/// InstructionStreamWriter. The buffer lies on the arena of the generator. An operand of emit() is in the decoded form of JSInstruction, in the order of the letters, and for an
/// instruction with metadata the number of its record follows as the last one: `operandCount` counts it. A GetPutInfo is the 32 bits of profile.h, OperandTypes is
/// first | second << 8 of two ResultType bytes; both are packed shorter in the stream, as JavaScriptCore's Fits does. PutByIdFlags is isStrict << 1 | isDirect.
typedef struct JSInstructionStreamWriter { Arena *arena; uint8_t *buffer; uint32_t position, size, capacity; bool finalized; } JSInstructionStreamWriter;
void JSInstructionStreamWriter_begin(JSInstructionStreamWriter *w, Arena *arena);
/// The narrowest width in which the whole instruction fits. Returns the offset of the instruction: the one that a jump counts its distance from.
uint32_t JSInstructionStreamWriter_emit(JSInstructionStreamWriter *w, OpcodeID op, uint32_t operandCount, const int32_t *operands);
/// The same, but not narrower than `width` (1, 2 or 4). JavaScriptCore writes jneq_ptr of a for-in loop, enumerator_get_by_val, enumerator_in_by_val and enumerator_put_by_val with 4,
/// because it writes another instruction over them when the loop turns out not to keep to its names.
uint32_t JSInstructionStreamWriter_emitWithSmallestSizeRequirement(JSInstructionStreamWriter *w, uint32_t width, OpcodeID op, uint32_t operandCount, const int32_t *operands);
void JSInstructionStreamWriter_rewind(JSInstructionStreamWriter *w, uint32_t offset);
/// Writes into an instruction that stands already, in its width. False if the value does not fit: nothing is written then, and a jump goes into outOfLineJumpTargets.
bool JSInstructionStreamWriter_setOperand(JSInstructionStreamWriter *w, uint32_t offset, uint32_t operand, int32_t value);
/// An exact copy from the system's memory, which the owner gives back with free(); the writer takes no instruction after it.
uint8_t *JSInstructionStreamWriter_finalize(JSInstructionStreamWriter *w, uint32_t *size);
/// Opcode.h. A `switch` is a branch too; a throw is neither a branch nor terminal.
bool isBranch(OpcodeID op), isUnconditionalBranch(OpcodeID op), isTerminal(OpcodeID op), isThrow(OpcodeID op);
/// The distance of the jump at `offset`, from the operand or from outOfLineJumpTargets. 0: it has no target.
int32_t UnlinkedCodeBlock_jumpOffset(const struct UnlinkedCodeBlock *code, uint32_t offset, const JSInstruction *i);
/// What an instruction reads and writes, the window of a call and the registers of its checkpoints too.
typedef struct UseDefVisitor { void *opaque; void (*use)(void *opaque, VirtualRegister r); void (*def)(void *opaque, VirtualRegister r); } UseDefVisitor;
void computeUsesForBytecodeIndex(const struct UnlinkedCodeBlock *code, const JSInstruction *i, uint32_t checkpoint, const UseDefVisitor *visitor);
void computeDefsForBytecodeIndex(const struct UnlinkedCodeBlock *code, const JSInstruction *i, uint32_t checkpoint, const UseDefVisitor *visitor);

/// A distance of 0 means the default. `isList`: `branchOffsets` has pairs, value and distance, in the order of the program (`size` is the number of words); the first one that fits wins. Compilers write a BinarySwitch.
typedef struct UnlinkedSimpleJumpTable { int32_t min, defaultOffset; uint32_t size; bool isList; int32_t *branchOffsets; } UnlinkedSimpleJumpTable;
typedef struct UnlinkedStringJumpTable { int32_t defaultOffset; uint32_t size, minLength, maxLength; struct { StringImpl *key; int32_t branchOffset; uint32_t indexInTable; } *offsetTable; } UnlinkedStringJumpTable;

/// In the order of the search: the first one with start <= offset < end. At `target` stands a `catch`. HandlerInfo in frame.h is the same with its machine code.
typedef struct UnlinkedHandlerInfo { uint32_t start, end, target; uint8_t type; } UnlinkedHandlerInfo;

/// ExpressionInfo: which place of the text an instruction comes from, packed into words of 32 bits. The scheme is JavaScriptCore's (differences to the entry before, wide words in front
/// of a basic one, chapters, extensions after a remap). In place of its divot stand line and column, which is what the parser of quickjs-ng knows; both count as the parser does.
/// startOffset and endOffset are distances from that place to both ends of the expression, 0 if nobody knows them.
typedef uint32_t InstPC;
typedef struct ExpressionInfoEntry { InstPC instPC; uint32_t line, column, startOffset, endOffset; } ExpressionInfoEntry;
typedef struct ExpressionInfoChapter { InstPC startInstPC; uint32_t startEncodedInfoIndex; } ExpressionInfoChapter;
/// Chapters, encoded words and extensions follow in one piece. `cachedEntries`: what was decoded already, by the instPC that was asked for. A lookup fills it, so the struct itself has
/// to lie in memory that can be written; in an image it is NULL. The lock is the one of the UnlinkedCodeBlock.
typedef struct ExpressionInfo { struct ExpressionInfoCache *cachedEntries; uint32_t numberOfChapters, numberOfEncodedInfo, numberOfEncodedInfoExtensions; } ExpressionInfo;
typedef struct ExpressionInfoEncoder {
    Arena *arena;
    ExpressionInfoEntry entry;
    uint32_t currentChapterStartIndex, numberOfEncodedInfoExtensions;
    Vector(ExpressionInfoChapter) chapters;
    Vector(uint32_t) encodedInfo;
} ExpressionInfoEncoder;
void ExpressionInfoEncoder_begin(ExpressionInfoEncoder *e, Arena *arena);
/// instPC never goes down.
void ExpressionInfoEncoder_encode(ExpressionInfoEncoder *e, InstPC instPC, uint32_t line, uint32_t column, uint32_t startOffset, uint32_t endOffset);
/// After instructions were put in or taken out: `labels` are the offsets where that happened, rising. `remap` gives the new offset of an old one. Once only.
void ExpressionInfoEncoder_remap(ExpressionInfoEncoder *e, uint32_t labelCount, const InstPC *labels, InstPC (*remap)(void *opaque, InstPC old), void *opaque);
/// From the system's memory, given back with ExpressionInfo_destroy().
ExpressionInfo *ExpressionInfoEncoder_createExpressionInfo(const ExpressionInfoEncoder *e);
void ExpressionInfo_destroy(ExpressionInfo *info);
/// The last entry at or in front of `instPC`; for instructions in front of the first entry the first one. The caller holds `lock`, the one of the UnlinkedCodeBlock: compiler threads look
/// up entries too, and a lookup fills the cache.
ExpressionInfoEntry ExpressionInfo_entryForInstPC(ExpressionInfo *info, const Lock *lock, InstPC instPC);
size_t ExpressionInfo_byteSize(const ExpressionInfo *info);

/// Where the printer writes to. Names of the engine that it cannot know itself come through BytecodeDumperNames; without it an identifier is `atom<n>` and a cell its address.
typedef struct PrintStream { void *opaque; void (*write)(void *opaque, const char *text, size_t length); } PrintStream;
typedef struct BytecodeDumperNames {
    void *opaque;
    void (*dumpIdentifier)(void *opaque, PrintStream *out, JSAtom name);
    void (*dumpCell)(void *opaque, PrintStream *out, JSValue cell);
} BytecodeDumperNames;
/// The dump that the stock bun prints for code that runs: the same with blocks, their predecessors and successors. No identifiers and constants.
struct BytecodeGraph;
void CodeBlockBytecodeDumper_dumpGraph(const struct UnlinkedCodeBlock *code, const struct BytecodeGraph *graph, const char *title, const BytecodeDumperNames *names, PrintStream *out);
/// One line, with the text of JavaScriptCore's: `[  19] iterator_open      iterator:loc9, next:loc8, ...`.
void BytecodeDumper_dumpBytecode(const struct UnlinkedCodeBlock *code, const BytecodeDumperNames *names, PrintStream *out, uint32_t offset);
/// Head, all instructions, identifiers, constants, handlers, tables of the switches. `title` stands in front of the head.
void CodeBlockBytecodeDumper_dumpBlock(const struct UnlinkedCodeBlock *code, const char *title, const BytecodeDumperNames *names, PrintStream *out);
/// Options.validateBytecode. Every jump ends on an instruction, every number of a register, constant, profile, name or table exists, every handler points at a `catch`, no way runs off
/// the end, and no `catch` or `enter` lies inside of a handler's range. Writes each fault to `out` (may be NULL) and says whether there was none.
bool validateBytecode(const struct UnlinkedCodeBlock *code, PrintStream *out);

/// Where merged code comes from. `inlineCallFrame` is NULL for the function that is compiled.
typedef struct InlineCallFrame InlineCallFrame;
typedef struct CodeOrigin { InlineCallFrame *inlineCallFrame; BytecodeIndex bytecodeIndex; } CodeOrigin;
/// The number of a CodeOrigin in CommonData.codeOrigins for DFG and FTL, a BytecodeIndex without checkpoint for the interpreter and Baseline. It lies in the frame beside the
/// number of arguments.
typedef uint32_t CallSiteIndex;
typedef enum InlineCallFrameKind {
    InlineCallFrame_Call, InlineCallFrame_Construct, InlineCallFrame_TailCall, InlineCallFrame_CallVarargs, InlineCallFrame_ConstructVarargs, InlineCallFrame_TailCallVarargs,
    InlineCallFrame_GetterCall, InlineCallFrame_SetterCall, InlineCallFrame_ProxyObjectLoadCall, InlineCallFrame_ProxyObjectStoreCall, InlineCallFrame_ProxyObjectInCall,
    InlineCallFrame_ArraySortComparatorCall
} InlineCallFrameKind;
typedef struct ValueRecovery ValueRecovery;
struct InlineCallFrame {
    /// `this`, the arguments, and the ones that were missing.
    ValueRecovery *argumentsWithFixup;
    uint32_t argumentsWithFixupCount;
    struct CodeBlock *baselineCodeBlock;
    CodeOrigin directCaller;
    uint32_t argumentCountIncludingThis;
    uint32_t tmpOffset;
    /// Where its frame would lie, in registers from the frame pointer of the code.
    int32_t stackOffset;
    uint8_t kind;
    /// Only the text of the function is known: `calleeRecovery` says where the function object is.
    bool isClosureCall;
    VirtualRegister argumentCountRegister;
    ValueRecovery *calleeRecovery;
};
CodeOrigin *InlineCallFrame_getCallerSkippingTailCalls(InlineCallFrame *frame, InlineCallFrameKind *callerCallKind);
static inline bool InlineCallFrame_isTail(const InlineCallFrame *f) { return f->kind == InlineCallFrame_TailCall || f->kind == InlineCallFrame_TailCallVarargs; }
static inline bool InlineCallFrame_isVarargs(const InlineCallFrame *f) { return f->kind == InlineCallFrame_CallVarargs || f->kind == InlineCallFrame_ConstructVarargs || f->kind == InlineCallFrame_TailCallVarargs; }
#endif
